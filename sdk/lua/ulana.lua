-- SPDX-License-Identifier: MIT
-- Copyright (c) ULANA SDK contributors
--
-- ULANA game mod SDK for Lua 5.3 (file bridge). Written from the published Game Protocol v1 contract
-- (messages, transports, SDK behaviour, message schemas) only.
--
-- The module does no I/O of its own: every read, write, clock and JSON call goes through the `io` table the
-- mod passes to Ulana.new (cfg.io). It uses no network, no `math.random` and no `os` calls, so it runs in
-- sandboxed script hosts (for example the Baldur's Gate 3 Script Extender).

local Ulana = {}
Ulana.__index = Ulana

Ulana.PROTOCOL = 1
Ulana.VERSION = "1.0.0"

-- Defaults until `welcome` gives the real values.
local DEFAULTS = {
  heartbeat_s = 2,
  timeout_s = 6,
  poll_active_ms = 50,
  poll_idle_ms = 500,
  batch_ms = 100,
}

local RECONNECT_S = { 1, 2, 4, 8, 10 }   -- then 10 s forever
local MAX_FILES_PER_POLL = 16             -- from_ulana files read in one poll at most
local MAX_HELD_REPLIES = 256              -- awaited request ids remembered at most

-- Placeholder for an empty JSON object: many encoders write an empty Lua table as `[]`, the protocol wants `{}`.
local EMPTY_OBJECT_TOKEN = "__ulana_empty_object_7f3a__"

local function seq6(n)
  return string.format("%06d", n)
end

local function to_int(x)
  local f = math.floor(tonumber(x) or 0)
  return math.tointeger(f) or 0
end

local function is_empty(t)
  return type(t) == "table" and next(t) == nil
end

-- Calls a mod hook; an error in the mod never breaks the SDK.
local function call(fn, ...)
  if type(fn) == "function" then
    local ok = pcall(fn, ...)
    return ok
  end
  return false
end

local function shallow_copy(t)
  local r = {}
  if type(t) == "table" then
    for k, v in pairs(t) do r[k] = v end
  end
  return r
end

---------------------------------------------------------------------------------------------------------------
-- Construction
---------------------------------------------------------------------------------------------------------------

--- Creates the client. Required: game_id, game_session, folder, io = {load, save, now_ms, encode, decode}.
function Ulana.new(cfg)
  assert(type(cfg) == "table", "Ulana.new: config table expected")
  local fio = cfg.io
  assert(type(fio) == "table", "Ulana.new: cfg.io table expected")
  for _, k in ipairs({ "load", "save", "now_ms", "encode", "decode" }) do
    assert(type(fio[k]) == "function", "Ulana.new: cfg.io." .. k .. " must be a function")
  end
  assert(type(cfg.game_id) == "string" and cfg.game_id ~= "", "Ulana.new: game_id expected")
  assert(type(cfg.game_session) == "string" and cfg.game_session ~= "", "Ulana.new: game_session expected")
  assert(not cfg.game_session:find("[\\/:*?\"<>|%c]"), "Ulana.new: game_session must be usable in a file name")

  local self = setmetatable({}, Ulana)
  self.cfg = cfg
  self.fio = fio
  self.session = cfg.game_session
  self.folder = (cfg.folder or "ulana"):gsub("[/\\]+$", "")
  self.capabilities = cfg.capabilities or {}

  self.heartbeat_s = DEFAULTS.heartbeat_s
  self.timeout_s = DEFAULTS.timeout_s
  self.poll_active_ms = DEFAULTS.poll_active_ms
  self.poll_idle_ms = DEFAULTS.poll_idle_ms
  self.batch_ms = DEFAULTS.batch_ms
  self.welcome = nil

  self.msg_seq = 0        -- envelope ids  <session>_<seq6>
  self.file_seq = 0       -- to_ulana file names <session>_<seq6>.json (own counter)
  self.read_seq = 0       -- last from_ulana file read (sent as heartbeat.last_read)

  self.queue = {}         -- envelopes waiting for the next to_ulana file
  self.batch_start = nil
  self.urgent = false
  self.positions_data = nil

  self.state = "new"      -- new | connecting | connected | refused | stopped
  self.hello_id = nil
  self.hello_ids = {}     -- hellos sent since the last welcome
  self.next_hello_ms = nil
  self.backoff_i = 0
  self.last_heard_ms = nil
  self.last_heartbeat_ms = nil
  self.last_read_try_ms = nil

  self.awaiting = {}      -- request id -> time sent
  self.awaiting_n = 0
  self.in_conversation = false

  self.pause_on = false
  self.pause_since = nil
  self.block_on = false
  self.block_since = nil
  return self
end

---------------------------------------------------------------------------------------------------------------
-- Small helpers
---------------------------------------------------------------------------------------------------------------

function Ulana:now()
  local ok, t = pcall(self.fio.now_ms)
  if ok and tonumber(t) then return tonumber(t) end
  return self.last_now or 0
end

function Ulana:is_connected()
  return self.state == "connected"
end

function Ulana:next_id()
  self.msg_seq = self.msg_seq + 1
  return self.session .. "_" .. seq6(self.msg_seq)
end

function Ulana:envelope(type_, data, reply_to)
  return {
    type = type_,
    id = self:next_id(),
    reply_to = reply_to,
    session = self.session,
    time = to_int(self:now()),
    data = data or {},
  }
end

function Ulana:enqueue(env, urgent)
  if #self.queue == 0 then self.batch_start = self:now() end
  self.queue[#self.queue + 1] = env
  if urgent then self.urgent = true end
  return env.id
end

function Ulana:remember_request(id)
  if self.awaiting[id] == nil then
    if self.awaiting_n >= MAX_HELD_REPLIES then return end
    self.awaiting_n = self.awaiting_n + 1
  end
  self.awaiting[id] = self:now()
end

function Ulana:forget_request(id)
  if id ~= nil and self.awaiting[id] ~= nil then
    self.awaiting[id] = nil
    self.awaiting_n = self.awaiting_n - 1
  end
end

function Ulana:expire_requests(now)
  local limit = self.timeout_s * 1000
  for id, t in pairs(self.awaiting) do
    if now - t > limit then self:forget_request(id) end
  end
end

-- Encodes one batch with the injected encoder; empty objects are written as {} whatever the encoder does.
function Ulana:encode_batch(batch)
  local out = {}
  for i, env in ipairs(batch) do
    local e = shallow_copy(env)
    if is_empty(e.data) then
      e.data = EMPTY_OBJECT_TOKEN
    elseif type(e.data) == "table" and is_empty(e.data.capabilities) then
      e.data = shallow_copy(e.data)
      e.data.capabilities = EMPTY_OBJECT_TOKEN
    end
    out[i] = e
  end
  local ok, text = pcall(self.fio.encode, out)
  if not ok or type(text) ~= "string" then return nil end
  text = text:gsub('"' .. EMPTY_OBJECT_TOKEN .. '"', "{}")
  return text
end

-- Writes the queued envelopes as one to_ulana file. The game cannot rename, so the file is saved once complete.
function Ulana:flush()
  if self.positions_data then
    -- The id is given now, so ids keep the sending order: the latest positions go last in the batch.
    self:enqueue(self:envelope("positions", self.positions_data))
    self.positions_data = nil
  end
  if #self.queue == 0 then
    self.urgent = false
    return true
  end
  local text = self:encode_batch(self.queue)
  if not text then return false end
  local name = self.folder .. "/to_ulana/" .. self.session .. "_" .. seq6(self.file_seq + 1) .. ".json"
  local ok, saved = pcall(self.fio.save, name, text)
  if not ok or saved == false then return false end   -- kept; retried on the next poll with the same name
  self.file_seq = self.file_seq + 1
  self.queue = {}
  self.batch_start = nil
  self.urgent = false
  return true
end

---------------------------------------------------------------------------------------------------------------
-- Safety: the game is never left paused or with its keys blocked
---------------------------------------------------------------------------------------------------------------

function Ulana:undo_pause(reason)
  if self.pause_on then
    self.pause_on = false
    self.pause_since = nil
    call(self.cfg.on_pause, false, reason)
  end
end

function Ulana:undo_block(reason)
  if self.block_on then
    self.block_on = false
    self.block_since = nil
    call(self.cfg.on_block_keys, false, reason, nil)
  end
end

function Ulana:undo_all(reason)
  self:undo_pause(reason)
  self:undo_block(reason)
end

local function max_ms(cap)
  if type(cap) == "table" and tonumber(cap.max_s) then return tonumber(cap.max_s) * 1000 end
  return nil
end

function Ulana:check_safety(now)
  local pm = max_ms(self.capabilities.pause)
  if self.pause_on and pm and now - self.pause_since > pm then self:undo_pause("max_s") end
  local bm = max_ms(self.capabilities.block_keys)
  if self.block_on and bm and now - self.block_since > bm then self:undo_block("max_s") end
end

---------------------------------------------------------------------------------------------------------------
-- Handshake and connection
---------------------------------------------------------------------------------------------------------------

function Ulana:send_hello(now)
  local data = {
    protocol = Ulana.PROTOCOL,
    game_id = self.cfg.game_id,
    mod_version = self.cfg.mod_version or "",
    game_session = self.session,
    capabilities = self.capabilities,
  }
  if self.cfg.process_id then data.process_id = to_int(self.cfg.process_id) end
  local env = self:envelope("hello_ULANA", data)
  self.hello_id = env.id
  self.hello_ids[env.id] = true
  self:enqueue(env, true)
  self.backoff_i = math.min(self.backoff_i + 1, #RECONNECT_S)
  self.next_hello_ms = now + RECONNECT_S[self.backoff_i] * 1000
end

function Ulana:lost(now, detail)
  local was = self.state == "connected"
  self.state = "connecting"
  self.in_conversation = false
  self.awaiting = {}
  self.awaiting_n = 0
  self.positions_data = nil
  -- Requests queued for a ULANA that is gone are dropped; only the new hello goes out.
  self.queue = {}
  self.batch_start = nil
  self.urgent = false
  self:undo_all(detail)
  if was then call(self.cfg.on_state, false, detail) end
  -- hello again after 1 s, then 2, 4, 8, 10, 10 ... s
  self.backoff_i = 1
  self.next_hello_ms = now + RECONNECT_S[1] * 1000
end

function Ulana:on_welcome(env, now)
  local d = env.data or {}
  if d.server ~= "ULANA" then return end
  if to_int(d.protocol) ~= Ulana.PROTOCOL then
    -- The SDK refuses to run with a protocol it does not know.
    self.state = "refused"
    self:undo_all("protocol")
    call(self.cfg.on_state, false, "refused:protocol")
    return
  end
  self.welcome = d
  self.heartbeat_s = tonumber(d.heartbeat_s) or self.heartbeat_s
  self.timeout_s = tonumber(d.timeout_s) or self.timeout_s
  if type(d.poll_ms) == "table" then
    self.poll_active_ms = tonumber(d.poll_ms.active) or self.poll_active_ms
    self.poll_idle_ms = tonumber(d.poll_ms.idle) or self.poll_idle_ms
  end
  self.batch_ms = tonumber(d.batch_ms) or self.batch_ms
  local was = self.state == "connected"
  self.state = "connected"
  self.backoff_i = 0
  self.next_hello_ms = nil
  self.hello_ids = {}
  self.last_heartbeat_ms = now
  if not was then call(self.cfg.on_state, true, d.ulana_version or "") end
end

function Ulana:on_refused(env)
  local d = env.data or {}
  self:undo_all("refused")
  if d.reason == "busy" then
    self.state = "connecting"     -- another game holds ULANA: keep saying hello with the back-off
  else
    self.state = "refused"        -- version / invalid: retrying would not help
    self.next_hello_ms = nil
  end
  call(self.cfg.on_state, false, "refused:" .. tostring(d.reason or ""))
  call(self.cfg.on_message, "refused", d, env)
end

---------------------------------------------------------------------------------------------------------------
-- Reading from_ulana
---------------------------------------------------------------------------------------------------------------

function Ulana:read_file(seq)
  local name = self.folder .. "/from_ulana/" .. self.session .. "_" .. seq6(seq) .. ".json"
  local ok, text = pcall(self.fio.load, name)
  if not ok or type(text) ~= "string" or not text:find("%S") then return nil end
  local ok2, value = pcall(self.fio.decode, text)
  if not ok2 or type(value) ~= "table" then return nil end
  if value.type ~= nil then value = { value } end    -- a single envelope is accepted too
  return value
end

function Ulana:read_available(now)
  local got = false
  for _ = 1, MAX_FILES_PER_POLL do
    if self.state == "stopped" then break end
    local batch = self:read_file(self.read_seq + 1)
    if not batch and self.state == "connecting" and self.read_seq > 0 then
      -- A restarted ULANA numbers its files from 1 again: accept its file 1 only when it welcomes our hello.
      local first = self:read_file(1)
      local w = first and first[1]
      if type(w) == "table" and w.type == "welcome" and w.reply_to ~= nil and self.hello_ids[w.reply_to] then
        self.read_seq = 0
        batch = first
      end
    end
    if not batch then break end
    self.read_seq = self.read_seq + 1
    got = true
    for _, env in ipairs(batch) do
      if type(env) == "table" then self:dispatch(env, now) end
    end
  end
  return got
end

function Ulana:dispatch(env, now)
  if type(env.type) ~= "string" then return end
  if env.session ~= nil and env.session ~= self.session then return end   -- another session's message
  local d = env.data
  if type(d) ~= "table" then d = {} end
  self.last_heard_ms = now
  local t = env.type

  if t == "welcome" then
    self:on_welcome(env, now)
    return
  elseif t == "refused" then
    self:on_refused(env)
    return
  end
  if self.state ~= "connected" then return end     -- nothing but welcome / refused before the handshake

  if t == "heartbeat" then
    return
  elseif t == "result" then
    self:forget_request(env.reply_to)
  elseif t == "pause" then
    if d.on == true then
      if not self.pause_on then self.pause_since = now end
      self.pause_on = true
      call(self.cfg.on_pause, true, d.reason)
    else
      self:undo_pause(d.reason)
    end
    return
  elseif t == "block_keys" then
    if d.on == true then
      if not self.block_on then self.block_since = now end
      self.block_on = true
      call(self.cfg.on_block_keys, true, d.reason, d.except)
    else
      self:undo_block(d.reason)
    end
    return
  elseif t == "conversation_started" then
    self.in_conversation = true
  elseif t == "conversation_ended" then
    self.in_conversation = false
  elseif t == "settings_changed" and self.welcome then
    for k, v in pairs(d) do self.welcome[k] = v end
  end
  call(self.cfg.on_message, t, d, env)
end

---------------------------------------------------------------------------------------------------------------
-- The tick
---------------------------------------------------------------------------------------------------------------

function Ulana:poll_interval()
  if self.state ~= "connected" or self.in_conversation or self.awaiting_n > 0 then
    return self.poll_active_ms
  end
  return self.poll_idle_ms
end

--- Call every game tick. Reads ULANA's files when it is time, delivers hooks, sends heartbeats and batches.
function Ulana:poll()
  if self.state == "stopped" then return end
  local now = self:now()
  self.last_now = now

  if self.state == "new" then
    self.state = "connecting"
    self:send_hello(now)
  end

  -- Read ULANA's files at the adaptive interval.
  if self.state ~= "refused" and
     (self.last_read_try_ms == nil or now - self.last_read_try_ms >= self:poll_interval()) then
    self.last_read_try_ms = now
    self:read_available(now)
  end

  if self.state == "connected" then
    self:expire_requests(now)
    if self.last_heard_ms and now - self.last_heard_ms > self.timeout_s * 1000 then
      self:lost(now, "timeout")
    elseif now - (self.last_heartbeat_ms or now) >= self.heartbeat_s * 1000 then
      self.last_heartbeat_ms = now
      self:enqueue(self:envelope("heartbeat", { last_read = self.read_seq }))
    end
  end

  if self.state == "connecting" and self.next_hello_ms and now >= self.next_hello_ms then
    self:send_hello(now)
  end

  self:check_safety(now)

  local have = #self.queue > 0 or self.positions_data ~= nil
  if have and (self.urgent or now - (self.batch_start or now) >= self.batch_ms) then
    self:flush()
  end
end

---------------------------------------------------------------------------------------------------------------
-- Requests (return the request id, or nil while ULANA is not connected)
---------------------------------------------------------------------------------------------------------------

function Ulana:request(type_, data, reply_to, urgent)
  if self.state ~= "connected" then return nil end
  local env = self:envelope(type_, data, reply_to)
  self:remember_request(env.id)
  return self:enqueue(env, urgent or reply_to ~= nil)
end

--- Adds 1..n characters as one step (one add_character with characters[n]).
function Ulana:add(chars, reason)
  assert(type(chars) == "table" and #chars > 0, "Ulana:add: list of characters expected")
  return self:request("add_character", { characters = chars, reason = reason })
end

--- Removes 1..n characters (ids or names) as one step. A single string is accepted.
function Ulana:remove(who, reason)
  if type(who) == "string" then who = { who } end
  assert(type(who) == "table" and #who > 0, "Ulana:remove: list of ids or names expected")
  return self:request("remove_character", { who = who, reason = reason })
end

function Ulana:end_conversation(reason)
  return self:request("end_conversation", { reason = reason })
end

--- Any other game -> ULANA message. reply_to (optional) answers a ULANA message (sent at once).
function Ulana:send(type_, data, reply_to)
  assert(type(type_) == "string" and type_ ~= "", "Ulana:send: message type expected")
  return self:request(type_, data or {}, reply_to)
end

--- Whether ULANA wants the character context kind `key` for the player character (for_player true) or for NPCs,
--- from the latest welcome / settings_changed character_context. True when none was received yet or the key is
--- not in it; false when the user switched it off: then do not gather or send it.
function Ulana:context_enabled(key, for_player)
  local cc = self.welcome and self.welcome.character_context
  local side = type(cc) == "table" and cc[for_player and "player" or "npcs"] or nil
  if type(side) ~= "table" then return true end
  return side[key] ~= false
end

--- Whether ULANA wants the world context kind `key` (location, time, weather), from the latest welcome /
--- settings_changed world_context. True when none was received yet or the key is not in it; false when the user
--- switched it off: then do not gather or send it.
function Ulana:world_context_enabled(key)
  local wc = self.welcome and self.welcome.world_context
  if type(wc) ~= "table" then return true end
  return wc[key] ~= false
end

function Ulana:update_characters(chars)
  assert(type(chars) == "table" and #chars > 0, "Ulana:update_characters: list of characters expected")
  return self:request("characters_update", { characters = chars })
end

--- Positions are replaced, never queued: the latest call per batch is sent.
--- `entries` is the entries[] list, or a full data table { entries = ..., reference = ... }.
function Ulana:positions(entries, reference)
  if self.state ~= "connected" then return end
  local data
  if type(entries) == "table" and entries.entries ~= nil then
    data = entries
  else
    data = { entries = entries or {}, reference = reference }
  end
  if #self.queue == 0 and self.positions_data == nil then self.batch_start = self:now() end
  self.positions_data = data
end

--- Sends goodbye, undoes pause / block and stops. poll() does nothing afterwards.
function Ulana:stop(reason)
  if self.state == "stopped" then return end
  if self.state ~= "new" and self.state ~= "refused" then
    self:enqueue(self:envelope("goodbye_ULANA", { reason = reason }), true)
    self:flush()
  end
  self:undo_all(reason or "stop")
  local was = self.state == "connected"
  self.state = "stopped"
  if was then call(self.cfg.on_state, false, "stopped") end
end

---------------------------------------------------------------------------------------------------------------
-- Phoneme timing files (.ulana.ls, version 1): the "phonemes" lip data format.
-- Declare capabilities.lipsync.formats = { "phonemes" }; line_phonemes { line_id, file | reason } then comes
-- through on_message, and npc_line / player_line carry phonemes = { file = ... } or { reason = ... }.
-- Read the file with your own io, then: local ls, err = Ulana.read_ls(text)
--   ls.header  = { duration_ms, language, phoneset, visemes, audio?, line_id?, text?, ... }
--   ls.entries = { { kind = "s"|"w"|"p", start_ms, end_ms, label, viseme }, ... }
-- nil, reason when the file breaks a rule. Ulana.ls_at(ls, "p", time_ms) -> the phoneme under that time.
---------------------------------------------------------------------------------------------------------------

Ulana.LS_VISEMES = { "sil", "PP", "FF", "TH", "DD", "kk", "CH", "SS", "nn", "RR", "aa", "E", "ih", "oh", "ou" }
local LS_VISEME_SET = {}
for _, v in ipairs(Ulana.LS_VISEMES) do LS_VISEME_SET[v] = true end

local function ls_split(s, sep)
  local out, pos = {}, 1
  while true do
    local i = string.find(s, sep, pos, true)
    if not i then
      out[#out + 1] = string.sub(s, pos)
      return out
    end
    out[#out + 1] = string.sub(s, pos, i - 1)
    pos = i + 1
  end
end

local function ls_int(s)
  if s == nil or not string.match(s, "^%-?%d+$") then return nil end
  return math.tointeger(tonumber(s))
end

local function ls_check(duration, entries)
  local tiled, in_word, any, word_end, phone_end = 0, false, false, 0, 0
  for i, e in ipairs(entries) do
    local at = "entry " .. i
    if e.start_ms < 0 or e.end_ms > duration then return at .. " is outside the clip" end
    if e.start_ms >= e.end_ms then return at .. " has start >= end" end
    if e.kind == "s" or e.kind == "w" then
      if in_word and phone_end ~= word_end then return "the phonemes of the word before " .. at .. " do not cover it" end
      if e.start_ms ~= tiled then return at .. " does not start where the previous entry ends" end
      tiled, any, in_word = e.end_ms, true, e.kind == "w"
      if e.kind == "s" and e.viseme ~= "sil" then return at .. ": a silence has viseme sil" end
      if in_word then
        if e.label == "" then return at .. ": a word has a text" end
        word_end, phone_end = e.end_ms, e.start_ms
      end
    else
      if not in_word then return at .. ": a phoneme outside a word" end
      if e.start_ms ~= phone_end then return at .. " does not start where the previous phoneme ends" end
      if e.label == "" then return at .. ": a phoneme has a symbol" end
      if not LS_VISEME_SET[e.viseme] then return at .. ": unknown viseme '" .. tostring(e.viseme) .. "'" end
      phone_end = e.end_ms
    end
  end
  if in_word and phone_end ~= word_end then return "the phonemes of the last word do not cover it" end
  if not any then return "no entries" end
  if tiled ~= duration then return "the entries do not reach duration_ms" end
  return nil
end

--- Parses the text of a .ulana.ls file. Returns the file table, or nil and the reason.
function Ulana.read_ls(text)
  if type(text) ~= "string" then return nil, "no text" end
  if string.sub(text, 1, 3) == "\239\187\191" then text = string.sub(text, 4) end
  local lines = ls_split(text, "\n")
  for i, l in ipairs(lines) do
    if string.sub(l, -1) == "\r" then lines[i] = string.sub(l, 1, -2) end
  end
  local first = ls_split(lines[1] or "", "\t")
  if first[1] ~= "ulana-ls" or ls_int(first[2]) == nil then return nil, "line 1: not a .ulana.ls file" end
  if ls_int(first[2]) ~= 1 then return nil, "unsupported version " .. first[2] end
  local header, i = {}, 2
  while i <= #lines and lines[i] ~= "" do
    local tab = string.find(lines[i], "\t", 1, true)
    if not tab then return nil, "line " .. i .. ": header line without a tab" end
    header[string.sub(lines[i], 1, tab - 1)] = string.sub(lines[i], tab + 1)
    i = i + 1
  end
  for _, k in ipairs({ "duration_ms", "language", "phoneset", "visemes" }) do
    if header[k] == nil then return nil, "header key '" .. k .. "' missing" end
  end
  local duration = ls_int(header.duration_ms)
  if not duration or duration <= 0 then return nil, "duration_ms is not a positive integer" end
  header.duration_ms = duration
  if header.line_id ~= nil then
    local id = ls_int(header.line_id)
    if not id or id < 0 then return nil, "line_id is not a non-negative integer" end
    header.line_id = id
  end
  if header.visemes ~= "ulana15" then return nil, "unknown viseme set '" .. header.visemes .. "'" end
  local entries = {}
  for k = i + 1, #lines do
    local l = lines[k]
    if l ~= "" then
      local c = ls_split(l, "\t")
      if c[1] == "s" or c[1] == "w" or c[1] == "p" then   -- other kinds: skipped (later versions)
        local s, e = ls_int(c[2]), ls_int(c[3])
        if not s or not e then return nil, "line " .. k .. ": bad entry" end
        entries[#entries + 1] = { kind = c[1], start_ms = s, end_ms = e, label = c[4] or "", viseme = c[5] or "" }
      end
    end
  end
  local err = ls_check(duration, entries)
  if err then return nil, err end
  return { header = header, entries = entries }
end

--- The entry of `kind` ("p" phoneme, "w" word) under `time_ms`, or nil (a silence, or outside the clip).
function Ulana.ls_at(ls, kind, time_ms)
  if not ls then return nil end
  for _, e in ipairs(ls.entries) do
    if e.kind == kind and time_ms >= e.start_ms and time_ms < e.end_ms then return e end
  end
  return nil
end

return Ulana
