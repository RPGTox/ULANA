# ULANA game mod SDKs (MIT)

Libraries a game mod links to talk to ULANA: the protocol, the handshake, the heartbeat, reconnection and the
safety rules (the game is never left paused or with its keys blocked). The mod only writes the game-specific hooks.

| SDK | Folder | Transports |
|---|---|---|
| C / C++ (C API, C++17 inside) | `cpp/` | WebSocket, file bridge |
| Lua 5.3 (BG3 Script Extender ready) | `lua/` | file bridge |

How to build a game mod on these SDKs: [ULANA-Game-Mod-Development-Guide.md](ULANA-Game-Mod-Development-Guide.md).

**Licence rule**: everything under `sdk/` is MIT (see `LICENSE`) and written from the published
protocol only (`protocol/schemas/`, `ULANA-Game-Mod-Development-Guide.md`). No code from ULANA's AGPL sources (`src/`), Mantella
or any Mantella mod may be copied here. Every source file starts with the MIT notice; the
build checks it (`tools/check_sdk_origin.cmake`).
