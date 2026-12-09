# ULANA C/C++ SDK (MIT)

A small static library a game mod links to talk to ULANA over the game protocol v1: envelope and ids,
handshake, heartbeat, reconnection, results, the file bridge, and the safety rules (the game is never left
paused or with its keys blocked). C API, C++17 inside, no dependency besides the OS sockets
(`ws2_32` on Windows). Contract: `../ULANA-Game-Mod-Development-Guide.md`
and the schemas in `protocol/schemas/`.

## Add it to a mod's build

CMake (3.16+):

```cmake
add_subdirectory(path/to/sdk/cpp ulana_sdk)
target_link_libraries(my_mod PRIVATE ulana_sdk)   # brings include/ulana.h, ws2_32 and threads
```

Standalone build and tests:

```sh
cmake -S sdk/cpp -B build/sdk_cpp -DULANA_SDK_TESTS=ON
cmake --build build/sdk_cpp
ctest --test-dir build/sdk_cpp          # ulana_sdk_tests: runs against a fake ULANA, ~11 s
```

Without CMake: compile `src/*.cpp` as C++17 with `include/`, `src/` and `third_party/` on the include path,
and link `ws2_32` on Windows (`-pthread` elsewhere).

## C API (`include/ulana.h`)

| Function | |
|---|---|
| `ulana_start(cfg)` | copies the config, starts the I/O thread, connects and keeps reconnecting; NULL on an invalid config |
| `ulana_poll(u)` | call each frame / tick: calls the queued hooks on this thread |
| `ulana_stop(u, reason)` | sends `goodbye_ULANA`, undoes pause / block, closes, frees `u` |
| `ulana_add(u, chars, n, reason)` | one `add_character` with `characters[n]`; returns the request id |
| `ulana_remove(u, who, n, reason)` | one `remove_character` with `who[n]`; returns the request id |
| `ulana_end(u, reason)` | `end_conversation`; returns the request id |
| `ulana_send(u, type, data_json)` | any other message (`game_event`, `context_update`, `target`, ...); returns its id |
| `ulana_update_characters(u, chars, n)` | `characters_update` |
| `ulana_positions(u, entries_json)` | `positions`, coalesced (only the latest goes out) |

- **Request ids** point to a thread-local buffer valid until the next request call on the same thread: copy
  them if you keep them. They are `<game_session>_<seq6>` (`s7f2_000042`).
- **Results** come through `on_message("result", data)`; `data.reply_to` is the request id.
- Every delivered `data_json` also carries `"id"` (the envelope id). **Answering** a ULANA request
  (`request_context`, `get_target`, `action`): add `"reply_to": "<its id>"` to the data you give
  `ulana_send`; the SDK moves it into the envelope.
- `welcome` and `refused` are delivered to `on_message` too (read `mod_settings`, `game_subtitles`, ...).
  ULANA's heartbeats are not delivered. `pause` and `block_keys` go to their own hooks only.
- After a game load, `ulana_send(u, "game_session", "{\"game_session\":\"<new>\",\"reports_saves\":true}")`
  switches the SDK to the new session (ids restart at 1).
- Messages made while disconnected are queued and sent after the next `welcome`.

### Minimal example

```c
#include "ulana.h"

static void on_pause(int on, const char* reason, void* user) { game_set_paused(on); }
static void on_message(const char* type, const char* data_json, void* user) {
  if (strcmp(type, "npc_line") == 0) show_subtitle(data_json);
}
static void on_state(int connected, const char* detail, void* user) { log_line(detail); }

ulana_t* u;

void mod_init(const char* session) {
  ulana_config cfg = {0};
  cfg.game_id = "skyrim"; cfg.mod_version = "1.0"; cfg.game_session = session;
  cfg.capabilities_json = "{\"pause\":{\"max_s\":30},\"block_keys\":{\"max_s\":30}}";
  cfg.on_pause = on_pause; cfg.on_message = on_message; cfg.on_state = on_state;
  u = ulana_start(&cfg);
}

void mod_tick(void) { ulana_poll(u); }

void talk_to(const char* npc) {
  ulana_character who[2] = {
    { npc, "female", NULL, NULL, NULL, 0, 2.5 },
    { "Dragonborn", "male", NULL, NULL, NULL, 1, 0 } };
  ulana_add(u, who, 2, "talked to");   /* one add_character, one reaction */
}

void mod_quit(void) { ulana_stop(u, "game closing"); }
```

File bridge (sandboxed games): `cfg.transport = "file"; cfg.bridge_folder = "<the profile's transport folder>";`
The SDK uses `<bridge_folder>/ulana/to_ulana/` and `.../from_ulana/`.

## Threads

The SDK has its own I/O thread. **Hooks are called only from `ulana_poll()`** on the thread that calls it
(and one last time from `ulana_stop()`), never from the I/O thread, so a hook may call the game directly.
The request functions may be called from any thread.

## Transports

- **WebSocket** (default): `ws://127.0.0.1:<port>/ulana/v1`, ports 47613..47617 tried in order, loopback only.
  Own RFC 6455 client: masked text frames, fragments reassembled, pings answered, close handled, 16 MB max.
- **File bridge**: one JSON array of envelopes per file, written as temp file + rename, batched for `batch_ms`
  (positions: latest only); ULANA's files read by name in order, an empty or unparsable file is retried; polls
  every `poll_ms.active` while a conversation runs or a reply is awaited, `poll_ms.idle` otherwise; heartbeats
  carry `last_read`; ULANA's files are never deleted by the SDK.

Heartbeat every `heartbeat_s` (from `welcome`, default 2 s); ULANA silent past `timeout_s` (default 6 s) =
connection lost. Reconnection after 1, 2, 4, 8 s, then every 10 s, with the same session. A `refused`
(`version`) stops the retries; other refusals retry with the same backoff.

## Safety guarantees

The SDK calls `on_pause(0, reason)` / `on_block_keys(0, reason, NULL)` itself, if the game is paused / its
keys blocked, when:

| Reason | When |
|---|---|
| `connection_lost` | the WebSocket closes or fails |
| `ulana_silent` | nothing from ULANA for `timeout_s` |
| `max_s` | a pause / block "on" is older than `pause.max_s` / `block_keys.max_s` declared in `capabilities_json` (not declared = no age limit) |
| `stopped` | `ulana_stop()` |

`on_state(connected, detail)` details: `connected`, `connection_lost`, `ulana_silent`, `handshake_timeout`,
`no_ulana`, `not_ulana`, `bridge_not_writable`, `refused:<reason>[: <detail>]`, `stopped` (only changes are
reported).

## Licence

MIT (`../LICENSE`). Written from the published contract only; no code from ULANA's AGPL sources, Mantella or
other mods. Every source file starts with the MIT notice (checked by `tools/check_sdk_origin.cmake`).
Vendored: nlohmann/json 3.12.0, MIT (`third_party/README.md`).
