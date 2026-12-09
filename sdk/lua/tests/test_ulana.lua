-- SPDX-License-Identifier: MIT
-- Copyright (c) ULANA SDK contributors
--
-- Lua SDK tests. Run from the repository root:
--   build/bench/lua53.exe sdk/lua/tests/test_ulana.lua
-- The SDK gets an in-memory io (files table + fake clock); the test plays ULANA's side of the file bridge.
-- The real global io / os are used here only (static check, exit status), never by the SDK.

package.path = "sdk/lua/?.lua;sdk/lua/tests/?.lua;" .. package.path
local Ulana = require("ulana")
local json = require("json")

local SESSION = "s7f2"
local FOLDER = "ulana"

---------------------------------------------------------------------------------------------------------------
-- Fake world
---------------------------------------------------------------------------------------------------------------

local function make_world(opts)
  opts = opts or {}
  local w = { files = {}, t = 1000000, loads = {}, events = {}, u_seq = 0, to_seen = {} }
  w.io = {
    load = function(path)
      w.loads[path] = (w.loads[path] or 0) + 1
      return w.files[path]
    end,
    save = function(path, text)
      w.files[path] = text
      return true
    end,
    now_ms = function() return w.t end,
    encode = json.encode,
    decode = json.decode,
  }
  local function log(...) w.events[#w.events + 1] = { ... } end
  w.u = Ulana.new{
    game_id = "testgame", mod_version = "1.0", game_session = SESSION,
    io = w.io, folder = FOLDER,
    capabilities = opts.capabilities or { pause = { max_s = 30 }, block_keys = { max_s = 30 } },
    on_pause = function(on, reason) log("pause", on, reason) end,
    on_block_keys = function(on, reason, except) log("block", on, reason, except) end,
    on_message = function(t, data, env) log("msg", t, data, env) end,
    on_state = function(c, detail) log("state", c, detail) end,
  }

  -- ULANA writes its next from_ulana file (one JSON array of envelopes).
  function w.ulana_write(envs, raw)
    w.u_seq = w.u_seq + 1
    local name = string.format("%s/from_ulana/%s_%06d.json", FOLDER, SESSION, w.u_seq)
    if raw then
      w.files[name] = raw
      return name
    end
    local list = {}
    for i, e in ipairs(envs) do
      list[i] = { type = e.type, id = string.format("u_%06d", w.u_seq * 100 + i), reply_to = e.reply_to,
                  session = SESSION, time = w.t, data = e.data or { x = 0 } }
    end
    w.files[name] = json.encode(list)
    return name
  end

  -- ULANA reads (then deletes) every to_ulana file, in name order. Returns { {name=, text=, envs=} ... }.
  function w.ulana_read()
    local names = {}
    local prefix = FOLDER .. "/to_ulana/"
    for name in pairs(w.files) do
      if name:sub(1, #prefix) == prefix then names[#names + 1] = name end
    end
    table.sort(names)
    local out = {}
    for _, name in ipairs(names) do
      local text = w.files[name]
      out[#out + 1] = { name = name, text = text, envs = json.decode(text) }
      w.files[name] = nil
    end
    return out
  end

  function w.ulana_envs()
    local all = {}
    for _, f in ipairs(w.ulana_read()) do
      for _, e in ipairs(f.envs) do all[#all + 1] = e end
    end
    return all
  end

  -- Advance the clock by `ms`, polling every `step` ms.
  function w.run(ms, step)
    step = step or 10
    local stop = w.t + ms
    while w.t < stop do
      w.t = w.t + step
      w.u:poll()
    end
  end

  function w.count(kind, a)
    local n = 0
    for _, e in ipairs(w.events) do
      if e[1] == kind and (a == nil or e[2] == a) then n = n + 1 end
    end
    return n
  end

  function w.last(kind, a)
    for i = #w.events, 1, -1 do
      local e = w.events[i]
      if e[1] == kind and (a == nil or e[2] == a) then return e end
    end
  end

  -- Handshake: first poll says hello, ULANA welcomes it.
  function w.connect()
    w.u:poll()
    local envs = w.ulana_envs()
    assert(#envs == 1 and envs[1].type == "hello_ULANA", "hello expected")
    w.ulana_write({ { type = "welcome", reply_to = envs[1].id,
      data = { server = "ULANA", ulana_version = "0.4", protocol = 1, heartbeat_s = 2, timeout_s = 6,
               poll_ms = { active = 50, idle = 500 }, batch_ms = 100 } } })
    w.run(60)
    assert(w.u:is_connected(), "connected expected")
    w.ulana_read()
    return envs[1]
  end

  -- ULANA keeps sending heartbeats so it is not silent.
  function w.run_alive(ms)
    local stop = w.t + ms
    while w.t < stop do
      w.ulana_write({ { type = "heartbeat", data = { last_read = 0 } } })
      w.run(1000)
      w.ulana_read()
    end
  end
  return w
end

---------------------------------------------------------------------------------------------------------------
-- Tests
---------------------------------------------------------------------------------------------------------------

local tests = {}
local function test(name, fn) tests[#tests + 1] = { name = name, fn = fn } end
local function check(cond, msg) if not cond then error(msg or "check failed", 2) end end
local function eq(a, b, msg)
  if a ~= b then error((msg or "values differ") .. ": got " .. tostring(a) .. ", want " .. tostring(b), 2) end
end

test("handshake: hello with capabilities, welcome -> on_state(true)", function()
  local w = make_world()
  w.u:poll()
  local files = w.ulana_read()
  eq(#files, 1, "one to_ulana file")
  eq(files[1].name, FOLDER .. "/to_ulana/" .. SESSION .. "_000001.json", "file name")
  local h = files[1].envs[1]
  eq(h.type, "hello_ULANA"); eq(h.id, SESSION .. "_000001", "first id"); eq(h.session, SESSION)
  eq(h.data.protocol, 1); eq(h.data.game_id, "testgame"); eq(h.data.mod_version, "1.0")
  eq(h.data.game_session, SESSION); eq(h.data.capabilities.pause.max_s, 30)
  check(math.type(h.time) == "integer", "time is an integer")
  w.ulana_write({ { type = "welcome", reply_to = h.id, data = { server = "ULANA", ulana_version = "0.4",
    protocol = 1, heartbeat_s = 2, timeout_s = 6, poll_ms = { active = 50, idle = 500 }, batch_ms = 100 } } })
  w.run(60)
  check(w.u:is_connected(), "connected")
  eq(w.count("state", true), 1, "on_state(true) once")
end)

test("handshake: refused (version) -> on_state(false), no more hello", function()
  local w = make_world()
  w.u:poll()
  local h = w.ulana_envs()[1]
  w.ulana_write({ { type = "refused", reply_to = h.id, data = { reason = "version", supported = { 1, 1 } } } })
  w.run(60)
  local s = w.last("state")
  check(s and s[2] == false and s[3] == "refused:version", "refused state")
  w.run(30000, 100)
  eq(#w.ulana_envs(), 0, "no hello after a version refusal")
end)

test("hello retried 1, 2, 4 s while ULANA does not answer", function()
  local w = make_world()
  w.u:poll()
  w.ulana_read()
  local times, t0 = {}, w.t
  for _ = 1, 800 do
    w.t = w.t + 10
    w.u:poll()
    if #w.ulana_envs() > 0 then times[#times + 1] = w.t - t0 end
  end
  check(#times == 3, "3 retries in 8 s, got " .. #times)
  eq(times[1], 1000); eq(times[2], 3000); eq(times[3], 7000)
end)

test("add of 2 characters = one add_character with characters[2]; result by reply_to", function()
  local w = make_world()
  w.connect()
  local id = w.u:add({ { name = "Astarion", gender = "male", unique_id = "a1" },
                       { name = "Tav", gender = "other", is_player = true } }, "talked to")
  check(type(id) == "string" and id:match("^" .. SESSION .. "_%d%d%d%d%d%d$"), "request id format")
  w.run(100)
  local envs = w.ulana_envs()
  eq(#envs, 1, "one envelope")
  eq(envs[1].type, "add_character"); eq(envs[1].id, id)
  eq(#envs[1].data.characters, 2, "characters[2]"); eq(envs[1].data.reason, "talked to")
  w.ulana_write({ { type = "result", reply_to = id, data = { code = "done", detail = "joined",
    items = { { who = "Astarion", code = "done" }, { who = "Tav", code = "done" } } } } })
  w.run(60)
  local m = w.last("msg", "result")
  check(m, "result delivered")
  eq(m[3].code, "done"); eq(#m[3].items, 2); eq(m[4].reply_to, id, "reply_to")
end)

test("remove / end_conversation / send; empty data written as {}", function()
  local w = make_world()
  w.connect()
  local r = w.u:remove({ "Astarion" }, "left")
  local e = w.u:end_conversation()
  local s = w.u:send("game_event", { text = "Shadowheart cast Bless." })
  check(r and e and s, "ids returned")
  w.run(100)
  local files = w.ulana_read()
  eq(#files, 1, "one batch")
  local envs = files[1].envs
  eq(envs[1].type, "remove_character"); eq(envs[1].data.who[1], "Astarion")
  eq(envs[2].type, "end_conversation"); eq(envs[3].type, "game_event")
  check(files[1].text:find('"data":{}', 1, true), "empty data encoded as an object")
  check(not files[1].text:find('"data":[]', 1, true), "no empty array for data")
end)

test("character and world context kinds: welcome then settings_changed; unknown keys are on", function()
  local w = make_world()
  check(w.u:context_enabled("mood", true), "on before any welcome")
  w.u:poll()
  local h = w.ulana_envs()[1]
  w.ulana_write({ { type = "welcome", reply_to = h.id, data = { server = "ULANA", protocol = 1, heartbeat_s = 2,
    timeout_s = 6, poll_ms = { active = 50, idle = 500 }, batch_ms = 100,
    character_context = { player = { mood = true, inventory = false }, npcs = { mood = true, inventory = true } },
    world_context = { location = true, weather = false } } } })
  w.run(60)
  check(w.u:is_connected(), "connected")
  check(w.u:context_enabled("mood", true), "mood on for the player")
  check(not w.u:context_enabled("inventory", true), "inventory off for the player")
  check(w.u:context_enabled("inventory", false), "inventory on for NPCs")
  check(w.u:context_enabled("quest", false), "unknown key on")
  check(w.u:world_context_enabled("location"), "location on")
  check(not w.u:world_context_enabled("weather"), "weather off")
  check(w.u:world_context_enabled("time"), "time not in it: on")
  w.ulana_read()
  w.ulana_write({ { type = "settings_changed", data = {
    character_context = { player = { mood = true, inventory = true }, npcs = { mood = false, inventory = true } },
    world_context = { location = false, weather = true } } } })
  w.run(600)
  check(not w.u:context_enabled("mood", false), "mood off for NPCs after settings_changed")
  check(w.u:context_enabled("inventory", true), "inventory back on for the player")
  check(not w.u:world_context_enabled("location"), "location off after settings_changed")
  check(w.u:world_context_enabled("weather"), "weather back on")
end)

test("batching within batch_ms; positions coalesced (latest only); ids in order", function()
  local w = make_world()
  w.connect()
  w.u:send("game_event", { text = "one" })
  w.u:positions({ { who = "Astarion", player = { x = 1, y = 0, z = 0 } } })
  w.run(30)
  w.u:positions({ { who = "Astarion", player = { x = 2, y = 0, z = 0 } } })
  w.u:send("game_event", { text = "two" })
  w.u:positions({ { who = "Astarion", player = { x = 3, y = 0, z = 0 } } })
  w.run(40)
  eq(#w.ulana_read(), 0, "nothing written before batch_ms")
  w.run(40)
  local files = w.ulana_read()
  eq(#files, 1, "one file for the batch")
  local envs = files[1].envs
  eq(#envs, 3, "two events + one positions")
  eq(envs[1].data.text, "one"); eq(envs[2].data.text, "two")
  eq(envs[3].type, "positions"); eq(envs[3].data.entries[1].player.x, 3, "latest positions")
  check(envs[1].id < envs[2].id and envs[2].id < envs[3].id, "ids sort in sending order")
  -- the next batch goes to the next file name
  w.u:send("game_event", { text = "three" })
  w.run(110)
  local f2 = w.ulana_read()
  eq(#f2, 1)
  check(f2[1].name > files[1].name, "next file seq")
end)

test("reply to a ULANA request goes at once", function()
  local w = make_world()
  w.connect()
  w.ulana_write({ { type = "get_target", data = { x = 1 } } })
  w.run(500)  -- idle poll reads it
  local m = w.last("msg", "get_target")
  check(m, "get_target delivered")
  w.u:send("target", { who = "Astarion" }, m[4].id)
  w.u:poll()
  local envs = w.ulana_envs()
  eq(#envs, 1, "reply written in the same poll"); eq(envs[1].reply_to, m[4].id)
end)

test("adaptive polling: idle 500 ms, active 50 ms during a conversation / awaited reply", function()
  local w = make_world()
  w.connect()
  local function next_name() return string.format("%s/from_ulana/%s_%06d.json", FOLDER, SESSION, w.u_seq + 1) end
  local name = next_name()
  w.loads[name] = 0
  w.run(2000, 10)
  local idle = w.loads[name]
  check(idle >= 3 and idle <= 5, "idle reads in 2 s: " .. idle)
  -- an awaited reply makes polling active
  local req = w.u:end_conversation("x")
  w.loads[name] = 0
  w.run(500, 10)
  check(w.loads[name] >= 9, "active reads while a reply is awaited: " .. w.loads[name])
  w.ulana_write({ { type = "result", reply_to = req, data = { code = "done" } } })
  w.run(60)
  -- conversation running: active
  w.ulana_write({ { type = "conversation_started", data = { participants = { "Astarion" } } } })
  w.run(500)
  check(w.u.in_conversation, "conversation running")
  name = next_name()
  w.loads[name] = 0
  w.run(1000, 10)
  check(w.loads[name] >= 18, "active reads in a conversation: " .. w.loads[name])
  w.ulana_write({ { type = "conversation_ended", data = { participants = {} } } })
  w.run(60)
  name = next_name()
  w.loads[name] = 0
  w.run(1000, 10)
  check(w.loads[name] <= 3, "idle again after the conversation: " .. w.loads[name])
end)

test("partial / invalid / empty from_ulana file is retried, never deleted", function()
  local w = make_world()
  w.connect()
  local name = w.ulana_write(nil, '[{"type":"game_ev')
  w.run(1000)
  eq(w.count("msg"), 0, "nothing from a partial file")
  w.files[name] = ""
  w.run(1000)
  eq(w.count("msg"), 0, "nothing from an empty file")
  w.files[name] = json.encode({ { type = "notification", id = "u_000900", session = SESSION, time = 1,
                                  data = { severity = "info", text = "hi" } } })
  w.run(600)
  local m = w.last("msg", "notification")
  check(m and m[3].text == "hi", "delivered once complete")
  check(w.files[name] ~= nil, "the game never deletes ULANA's files")
end)

test("heartbeat every heartbeat_s carries last_read", function()
  local w = make_world()
  w.connect()                                    -- read file 1 (welcome)
  w.ulana_write({ { type = "heartbeat", data = { last_read = 1 } } })
  w.ulana_write({ { type = "notification", data = { severity = "info", text = "x" } } })
  w.run(2100)
  local hb
  for _, e in ipairs(w.ulana_envs()) do if e.type == "heartbeat" then hb = e end end
  check(hb, "heartbeat sent")
  eq(hb.data.last_read, 3, "last_read = last from_ulana seq read")
end)

test("messages of another session are ignored", function()
  local w = make_world()
  w.connect()
  w.u_seq = w.u_seq + 1
  w.files[string.format("%s/from_ulana/%s_%06d.json", FOLDER, SESSION, w.u_seq)] = json.encode({
    { type = "notification", id = "u_1", session = "old", time = 1, data = { severity = "info", text = "o" } } })
  w.run(600)
  eq(w.count("msg", "notification"), 0)
end)

test("safety: ULANA silent past timeout_s -> on_state(false), pause and block undone", function()
  local w = make_world()
  w.connect()
  w.ulana_write({ { type = "pause", data = { on = true, reason = "typing" } },
                  { type = "block_keys", data = { on = true, reason = "typing", except = { "Escape" } } } })
  w.run(600)
  check(w.last("pause", true), "pause on delivered")
  local b = w.last("block", true)
  check(b and b[4][1] == "Escape", "block on with except")
  w.run(5000)
  eq(w.count("pause", false), 0, "not yet undone at 5.6 s")
  w.run(1000)
  eq(w.count("pause", false), 1, "pause undone after timeout")
  eq(w.count("block", false), 1, "block undone after timeout")
  local s = w.last("state")
  check(s[2] == false and s[3] == "timeout", "on_state(false, timeout)")
  check(not w.u:is_connected(), "lost")
end)

test("safety: pause / block older than declared max_s is undone", function()
  local w = make_world({ capabilities = { pause = { max_s = 3 }, block_keys = { max_s = 5 } } })
  w.connect()
  w.ulana_write({ { type = "pause", data = { on = true, reason = "talking" } },
                  { type = "block_keys", data = { on = true, reason = "talking" } } })
  w.run(600)
  w.run_alive(2000)
  eq(w.count("pause", false), 0, "pause still on before max_s")
  w.run_alive(2000)
  eq(w.count("pause", false), 1, "pause undone after max_s")
  local p = w.last("pause", false)
  eq(p[3], "max_s")
  eq(w.count("block", false), 0, "block still on")
  w.run_alive(2000)
  eq(w.count("block", false), 1, "block undone after its max_s")
  check(w.u:is_connected(), "still connected (ULANA was not silent)")
end)

test("reconnection: hello again after loss (1, 2, 4 s), welcome -> connected", function()
  local w = make_world()
  w.connect()
  for _ = 1, 700 do                            -- silent ULANA: lost
    w.run(10)
    if not w.u:is_connected() then break end
  end
  check(not w.u:is_connected(), "lost")
  w.ulana_read()
  local lost_at = w.t
  local hellos = {}
  for _ = 1, 800 do
    w.t = w.t + 10
    w.u:poll()
    for _, e in ipairs(w.ulana_envs()) do
      if e.type == "hello_ULANA" then hellos[#hellos + 1] = { at = w.t - lost_at, env = e } end
    end
  end
  check(#hellos >= 3, "hellos after loss: " .. #hellos)
  check(hellos[1].at >= 900 and hellos[1].at <= 1100, "first after ~1 s: " .. hellos[1].at)
  eq(hellos[2].at - hellos[1].at, 2000, "then 2 s")
  eq(hellos[3].at - hellos[2].at, 4000, "then 4 s")
  eq(hellos[2].env.data.game_session, SESSION, "same session")
  local last = hellos[#hellos].env
  w.ulana_write({ { type = "welcome", reply_to = last.id, data = { server = "ULANA", protocol = 1,
    heartbeat_s = 2, timeout_s = 6 } } })
  w.run(100)
  check(w.u:is_connected(), "connected again")
  eq(w.count("state", true), 2, "on_state(true) twice")
end)

test("reconnection: a restarted ULANA numbering from 1 again is accepted by its welcome", function()
  local w = make_world()
  w.connect()
  w.run(7500)
  check(not w.u:is_connected(), "lost")
  local hello
  for _, e in ipairs(w.ulana_envs()) do if e.type == "hello_ULANA" then hello = e end end
  check(hello, "hello after loss")
  w.u_seq = 0                                  -- new ULANA: from_ulana starts again at 1
  w.ulana_write({ { type = "welcome", reply_to = hello.id, data = { server = "ULANA", protocol = 1,
    heartbeat_s = 2, timeout_s = 6 } } })
  w.run(100)
  check(w.u:is_connected(), "connected to the restarted ULANA")
  w.ulana_write({ { type = "notification", data = { severity = "info", text = "after restart" } } })
  w.run(600)
  check(w.last("msg", "notification"), "next file (2) read")
end)

test("requests while not connected return nil and send nothing", function()
  local w = make_world()
  w.u:poll()
  w.ulana_read()
  eq(w.u:add({ { name = "A", gender = "male" } }), nil)
  w.run(200)
  eq(#w.ulana_envs(), 0)
end)

test("stop: goodbye sent at once, pause / block undone, poll inert", function()
  local w = make_world()
  w.connect()
  w.ulana_write({ { type = "pause", data = { on = true, reason = "typing" } },
                  { type = "block_keys", data = { on = true, reason = "typing" } } })
  w.run(600)
  w.ulana_read()
  w.u:stop("main menu")
  local envs = w.ulana_envs()
  eq(#envs, 1); eq(envs[1].type, "goodbye_ULANA"); eq(envs[1].data.reason, "main menu")
  eq(w.count("pause", false), 1); eq(w.count("block", false), 1)
  w.run(10000)
  eq(#w.ulana_envs(), 0, "nothing after stop")
end)

test("a mod hook that errors does not break the SDK", function()
  local w = make_world()
  w.u.cfg.on_message = function() error("mod bug") end
  w.connect()
  w.ulana_write({ { type = "notification", data = { severity = "info", text = "x" } } })
  w.run(600)
  w.run_alive(3000)
  check(w.u:is_connected(), "still running")
end)

test("static: ulana.lua uses no math.random, os.* or the global io.*", function()
  local f = assert(io.open("sdk/lua/ulana.lua", "rb"))
  local src = f:read("a")
  f:close()
  local bad = {}
  local n = 0
  for line in (src .. "\n"):gmatch("([^\n]*)\n") do
    n = n + 1
    local code = line:gsub("%-%-.*$", "")        -- comments may name the rules
    local padded = " " .. code
    if code:find("math%.random") then bad[#bad + 1] = n .. ": math.random" end
    -- `os.` / `io.` not preceded by a name character or a dot (so `self.io.`, `cfg.io.` are fine)
    if padded:find("[^%w_.]os%s*[%.%[:]") then bad[#bad + 1] = n .. ": os" end
    if padded:find("[^%w_.]io%s*[%.%[:]") then bad[#bad + 1] = n .. ": global io" end
    if code:find("[^%w_.]require%s*[%(\"']") or code:find("^require") then bad[#bad + 1] = n .. ": require" end
    if code:find("_G") or code:find("load%s*%(") and not code:find("%.load") then
      bad[#bad + 1] = n .. ": _G / load"
    end
  end
  check(#bad == 0, "forbidden uses: " .. table.concat(bad, ", "))
  -- the rule itself catches what it should
  check((" x = io.open(p)"):find("[^%w_.]io%s*[%.%[:]"), "rule flags io.open")
  check(not (" x = self.io.load(p)"):find("[^%w_.]io%s*[%.%[:]"), "rule ignores self.io.")
end)

---------------------------------------------------------------------------------------------------------------
-- Phoneme timing files: Ulana.read_ls on the published example (read here with the real io)
---------------------------------------------------------------------------------------------------------------

local function read_example()
  local f = assert(io.open("protocol/lipsync/example.ulana.ls", "rb"))
  local t = f:read("a")
  f:close()
  return t
end
local function ls_replace(s, from, to)
  local i, j = string.find(s, from, 1, true)
  assert(i, "not found: " .. from)
  return string.sub(s, 1, i - 1) .. to .. string.sub(s, j + 1)
end

test("read_ls: the published example", function()
  local ls, err = Ulana.read_ls(read_example())
  assert(ls, err)
  assert(ls.header.duration_ms == 1240 and ls.header.language == "en" and ls.header.line_id == 12)
  assert(ls.header.audio == "line_12.wav" and ls.header.text == "Hello, Astarion.")
  assert(#ls.entries == 17)
  assert(ls.entries[2].kind == "w" and ls.entries[2].label == "Hello")
  local p = Ulana.ls_at(ls, "p", 250)
  assert(p and p.label == "L" and p.viseme == "nn")
  assert(Ulana.ls_at(ls, "p", 450) == nil)
  assert(Ulana.ls_at(ls, "w", 600).label == "Astarion")
end)

test("read_ls: CRLF, BOM, unknown keys and kinds accepted", function()
  local ex = read_example()
  assert(Ulana.read_ls((string.gsub(ex, "\n", "\r\n"))))
  assert(Ulana.read_ls("\239\187\191" .. ex))
  assert(Ulana.read_ls(ls_replace(ex, "visemes\tulana15\n", "visemes\tulana15\nnew\tx\n") .. "z\t0\t10\tnew\tkind\n"))
end)

test("read_ls: broken files refused with the reason", function()
  local ex = read_example()
  local bad = {
    "", "hello\n",
    ls_replace(ex, "ulana-ls\t1", "ulana-ls\t2"),
    ls_replace(ex, "language\ten\n", ""),
    ls_replace(ex, "s\t420\t510", "s\t400\t510"),
    ls_replace(ex, "s\t1160\t1240", "s\t1160\t1200"),
    ls_replace(ex, "p\t300\t420\tOW", "p\t300\t400\tOW"),
    ls_replace(ex, "p\t230\t300\tL\tnn", "p\t230\t300\tL\tqq"),
    ls_replace(ex, "visemes\tulana15", "visemes\tother"),
  }
  for i, t in ipairs(bad) do
    local ls, err = Ulana.read_ls(t)
    assert(ls == nil and type(err) == "string", "case " .. i)
  end
  local _, err = Ulana.read_ls(ls_replace(ex, "w\t90\t420\tHello", "w\t95\t420\tHello"))
  assert(string.find(err, "entry 2", 1, true), err)
end)

---------------------------------------------------------------------------------------------------------------

local failed = 0
for _, t in ipairs(tests) do
  local ok, err = pcall(t.fn)
  if ok then
    print("PASS  " .. t.name)
  else
    failed = failed + 1
    print("FAIL  " .. t.name .. "\n      " .. tostring(err))
  end
end
print(string.format("%d tests, %d failed", #tests, failed))
if failed > 0 then os.exit(1) end
