# ULANA Lua SDK (Lua 5.3, file bridge)

`ulana.lua` lets a sandboxed game mod (for example a Baldur's Gate 3 Script Extender mod) talk to ULANA over the
**file bridge**. It handles the protocol envelope, ids and order, the `hello_ULANA` / `welcome` handshake, the
heartbeat, reconnection, batching, adaptive polling, results matched to requests and the **safety rules** (the
game is never left paused or with its keys blocked). The mod only writes the game-specific hooks.

Licence: MIT (`../LICENSE`), written from the published contract only
(`../ULANA-Game-Mod-Development-Guide.md`, `protocol/schemas/`).

The module does **no I/O of its own**: no network, no `os`, no global `io`, no `math.random`, no `require`.
Every read, write, clock and JSON call goes through the `io` table the mod passes in, so it runs in any sandbox.
It contains no game-specific code.

## Usage

```lua
local Ulana = Ext.Require("ulana.lua")   -- or require("ulana") outside the Script Extender

local u = Ulana.new{
  game_id = "bg3", mod_version = "1.0", game_session = session_id,   -- new id on each game load
  io = {
    load   = function(path) return Ext.IO.LoadFile(path) end,        -- string, or nil when missing
    save   = function(path, text) return Ext.IO.SaveFile(path, text) end,
    now_ms = function() return Ext.Utils.MonotonicTime() end,        -- milliseconds
    encode = function(v) return Ext.Json.Stringify(v) end,
    decode = function(s) return Ext.Json.Parse(s) end,               -- may raise; the SDK catches it
  },
  folder = "ulana",                     -- relative to the Script Extender folder (see below)
  capabilities = { player_changed = true, input_state = true,
                   pause = { max_s = 30 }, block_keys = { max_s = 30 } },
  on_pause      = function(on, reason) ... end,
  on_block_keys = function(on, reason, except) ... end,
  on_message    = function(type, data, envelope) ... end,   -- npc_line, action, get_target, result, ...
  on_state      = function(connected, detail) ... end,
}

-- every tick (the SDK decides itself when it is time to read or write):
u:poll()

local id = u:add({ { name = "Astarion", gender = "male", unique_id = uuid },
                   { name = "Tav", gender = "female", is_player = true } }, "talked to")
u:remove({ "Astarion" }, "left")
u:end_conversation("main menu")
u:send("game_event", { text = "Shadowheart cast Bless." })
u:update_characters(chars)
u:positions({ { who = "Astarion", player = { x = 1, y = 2, z = 3 }, distance_m = 2.5 } })
u:stop("quit")                          -- goodbye_ULANA, undoes pause / block
```

- Request methods (`add`, `remove`, `end_conversation`, `send`, `update_characters`) return the request id. Its
  answer arrives as `on_message("result", data, envelope)` with `envelope.reply_to == id`.
- Answering a ULANA message (`get_target` -> `target`, `request_context` -> `context_update`, `action` ->
  `action_result`): `u:send("target", { who = "Astarion" }, envelope.id)`. Replies are written at once.
- While ULANA is not connected (`u:is_connected()` is false) requests return `nil` and are not sent.
- `positions(entries, reference)` accepts the `entries[]` list (or a full `{ entries = ..., reference = ... }`);
  only the latest call per batch is sent.
- `pause` / `block_keys` from ULANA go to `on_pause` / `on_block_keys`; everything else (including `refused`)
  goes to `on_message`. An error raised by a hook is caught and ignored.
- A game load means a new `game_session`: stop the old client and create a new one.

## Baldur's Gate 3 Script Extender wiring

- `Ext.IO.LoadFile` / `Ext.IO.SaveFile` work on paths relative to the Script Extender folder
  (`%LOCALAPPDATA%\Larian Studios\Baldur's Gate 3\Script Extender`). The ULANA game profile declares that folder
  as its **transport folder**, so ULANA reads and writes `<that folder>/ulana/` and the mod passes
  `folder = "ulana"`.
- `Ext.Json.Stringify` / `Ext.Json.Parse` are the encoder and decoder; `Ext.Utils.MonotonicTime` is the clock.
- Call `u:poll()` from a tick handler (for example `Ext.Events.Tick`).
- `to_ulana/` must exist for the saves to succeed. If your Script Extender version does not create missing
  folders, make sure ULANA (or the mod's installer) has created `ulana/to_ulana/` and `ulana/from_ulana/`.

## File bridge behaviour

```
<folder>/to_ulana/<session>_<seq6>.json     written by the SDK (a JSON array of envelopes)
<folder>/from_ulana/<session>_<seq6>.json   written by ULANA, read by the SDK by name, never deleted by it
```

- Envelope `{type, id, reply_to, session, time, data}`; ids `<session>_<seq6>` (from `000001`), `time` from
  `io.now_ms` (an integer; with `MonotonicTime` it is not epoch time, which the protocol allows as informative).
- The `to_ulana` **file** sequence is its own counter, separate from the message id sequence (a file holds
  several messages). The game cannot rename, so each file is saved once, complete.
- Messages are batched for `batch_ms` (100 by default, from `welcome`); `hello_ULANA`, `goodbye_ULANA` and replies go at once.
- Empty objects (`data = {}`, `capabilities = {}`) are always written as `{}`, even with encoders that write an
  empty Lua table as `[]`.
- The SDK reads the next expected `from_ulana` file (from `000001`). Missing, empty or unparsable = not ready,
  retried at the next read. Up to 16 files are read per poll.
- Reading interval: `poll_ms.active` (50) while a conversation runs, a reply is awaited or the handshake is in
  progress; `poll_ms.idle` (500) otherwise (both from `welcome`).
- `heartbeat` every `heartbeat_s` (2) with `last_read` = the last `from_ulana` seq read, so ULANA can delete them.
- ULANA silent for more than `timeout_s` (6): connection lost -> safety (below), `on_state(false, "timeout")`,
  then `hello_ULANA` again after 1, 2, 4, 8 s, then every 10 s, with the same session. Queued messages are dropped.
  A restarted ULANA that numbers its files from 1 again is recognised by its `welcome` answering one of our `hello_ULANA` messages.
- `refused` with `busy` keeps retrying with the same back-off; `version` / `invalid` stop. A `welcome` with a
  protocol other than 1 is treated as refused (`on_state(false, "refused:protocol")`).

## Safety

The SDK calls `on_pause(false, reason)` / `on_block_keys(false, reason)` itself:

- when the connection is lost (ULANA silent past `timeout_s`), reason `"timeout"`;
- when a pause / key block has been on longer than the `max_s` declared in `capabilities.pause` /
  `capabilities.block_keys`, reason `"max_s"` (no `max_s` declared = only the other rules apply);
- on `u:stop(reason)` and on a refusal.

## Tests

```
build/bench/lua53.exe sdk/lua/tests/test_ulana.lua      # from the repository root
```

The test injects an in-memory `io` (files + fake clock), plays ULANA's side and checks the handshake, list adds,
results, batching, coalesced positions, adaptive polling, partial files, `last_read`, safety and reconnection. It
also checks statically that `ulana.lua` uses no `math.random`, `os.*` or global `io.*`. `tests/json.lua` is a
small pure-Lua JSON used as the injected encoder / decoder.
