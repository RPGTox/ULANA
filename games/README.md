# Game profiles

One folder per game: `games/<id>/game.json`.
Shipped: `generic`, `bg3`, `oblivion`, `skyrim_se` (window rules, text input mode, default hotkeys).

## Layout

```
<id>/
├── game.json                        required: names, window rules, hotkeys, transport folders, voice names
├── characters.csv                   the game's characters: name,unique_id,template_id,race,gender,voice,bio
├── characters_csv_attribution.txt   attribution / licence of the bios, when they need one (kept with them)
├── lore.txt                         the world, given to the model
├── prompts/<part>.txt               prompt parts that differ from Generic's
├── actions/<action>.json            actions the characters can take
└── character_overrides/*.csv|json   optional corrections to characters.csv
```

Games made with **New game** or imported live in `user/profiles/<id>/` with the same layout. One installed there
with the id of a shipped game (an improved `bg3` shared by someone) replaces the shipped one for that user;
**Remove game** brings the shipped one back.

**No voices.** A profile never holds voice clips, nor does a shared profile archive or a game mod.
`game.json` only *names* voices; ULANA designs each named voice on the user's machine (voice design
model, TTS tab) and keeps it in `user/games/<id>/voices/designed/`. The user's own clips go in
`user/games/<id>/voices/` and always win.

## Sharing a profile

- **Export game** writes `user/exports/<id>_<date>_<time>.zip`: the profile as you see it in ULANA, with your prompt
  edits, your own characters, your lore and your actions merged in. Never voices, settings, memories or API keys.
- **Import game** (or drop the `.zip` on the settings window) checks the archive before writing anything and shows
  what it holds: names, counts, the bios attribution, files it skips (voices are never imported) and the folders
  outside ULANA the game would write to (transport folders: import only from people you trust).
- If your bios come from somewhere that needs attribution (a wiki under CC BY-SA, for example), put the attribution
  in `characters_csv_attribution.txt`: it travels with the profile.

## More game.json fields

All optional:
- `language`: ISO 639-1 code, the default of the game's `[Game] language` setting.
- `hotkeys.talk`: the microphone key (push-to-talk / mute), next to `speak` (text box).
- `voices.defaults`: `male`, `female`, `narrator` voice names (defaults of the TTS tab settings).
- `voices.fallbacks`: list of `{ "race", "gender", "voice" }`, first match wins (voice choice step 5); a voice
  named here without a clip is designed from the row's race and gender.
- `voices.kokoro_presets`: `by_race` / `by_voice_hint` (the game mod's voice hint) lists of Kokoro preset ids preferred when a
  missing voice is designed.

## Game mods

A game with a ULANA mod declares it in its `game.json`; the mod talks to ULANA with the game protocol
(schemas in `protocol/schemas/`, guide in `sdk/ULANA-Game-Mod-Development-Guide.md`) through the MIT SDKs in `sdk/`.
The profile is shipped with the mod as a game profile archive (Settings > Game > Import game); the mod's `hello_ULANA`
names the profile by its `id`.

- `game_mod`: `true` when the game has a ULANA mod (manual-mode extras default to off).
- `transport_folders`: per platform, the folders a sandboxed game can write (`${VAR}` expanded), for example
  `{ "windows": ["${LOCALAPPDATA}/Larian Studios/Baldur's Gate 3/Script Extender"] }`. ULANA's file bridge uses
  `<folder>/ulana/to_ulana/` (the mod writes) and `<folder>/ulana/from_ulana/` (ULANA writes) and writes nowhere
  else there. Games that can open a local socket use the WebSocket instead (`ws://127.0.0.1:47613..47617/ulana/v1`)
  and need no folder.
- `mod_settings`: the mod's own settings, shown in ULANA's Game Mod tab (after Other), stored in that game's
  `config.ini` section `[GameMod]` as `mod.<id>`, sent to the mod in `welcome.mod_settings` and
  `settings_changed.mod_settings`. Never exported with a profile. Each entry:

  | Field | Rules |
  |---|---|
  | `id` | `[a-z0-9_]{1,40}`, unique in the list |
  | `type` | `bool`, `int`, `float`, `choice`, `text`, `key` (key names as in the Hotkeys tab) |
  | `label`, `description` | required; the description is the tooltip |
  | `default` | required, of the type (a `choice` default is one of its `options`) |
  | `min`, `max`, `step` | numbers, optional |
  | `options` | `choice` only, 1 to 50 strings |

  An invalid entry is skipped with a notification naming the profile and the id; the profile still loads.

The events a mod reports (`hello_ULANA.capabilities.events`) get one switch each in the Game Mod tab once the mod has
connected (remembered in `user/games/<id>/mod_capabilities.json`).

To try a mod without ULANA, run `build\bench\tools\fake_game.exe --as-ulana` (add `--file <transport folder>` for
the file bridge): it answers like ULANA and prints PASS / FAIL for every message the mod sends.

## Game-neutrality allow-list

ULANA's code (`src/`) never names a game: `tools/check_game_neutral.cmake` (CTest `game_neutral_check`) fails when a
shipped profile's id or name appears there outside a comment. Exceptions a reviewer accepted would be listed here and
in the script's `_allow` list. There are none.
