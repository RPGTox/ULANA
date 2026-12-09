# Game protocol v1 schemas

One JSON Schema (draft-07) per message type, plus `envelope.schema.json` and `character.schema.json` (shared
definitions). The same files are used by ULANA (every message in and out), the SDK tests and the fake game tool.
Guide: `sdk/ULANA-Game-Mod-Development-Guide.md`.

- `<type>.schema.json` validates the envelope's `data` of that type; its `$id` is `https://ulana.invalid/protocol/v1/<type>.schema.json` (never fetched).
- Shared definitions (character) are copied into each schema's `definitions` by `tools/protocol/make_schemas.py`, which writes every file here.
- A change to a message changes its schema in the same commit.
