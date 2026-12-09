# Phoneme timing files (.ulana.ls), version 1

The "phonemes" lip data format of game protocol v1. ULANA force-aligns each voiced line (Pocket TTS or
Qwen3-TTS) with its text and writes, next to the line's clip, a small text file with the timing of every word,
phoneme and silence, and a mouth shape for every phoneme. Your mod animates the speaker's mouth from it, or converts
it to its game's own lip file. ULANA makes no game-specific lip file.

Example: [`example.ulana.ls`](example.ulana.ls). Readers: C / C++ SDK `ulana_ls.h` (`ulana_ls_load`, `ulana_ls_at`),
Lua SDK `ulana.read_ls(text)`.

## Getting the files

Declare the format at handshake, alone or with the others:

```json
"capabilities": { "lipsync": { "formats": ["phonemes"], "prepare_ms": 300 } }
```

For every voiced line (NPC lines, and the player's lines when "Voice my own lines" is on):

| Message | Data | When |
|---|---|---|
| `line_phonemes` | `line_id` and either `file` (absolute path, `/` separators) or `reason` | as soon as the file is complete, or known impossible; before the line's turn |
| `npc_line`, `player_line` | `phonemes`: `{"file": "..."}` or `{"reason": "..."}` (first part of a split line only) | at the line's turn, as today |

Reasons: `no_model` (no aligner data for the line's language; English ships with ULANA), `failed` (the text could not
be matched with the audio), `late` (the file was not ready at the line's turn: the line plays anyway, no file follows
for it). Use a file only for the `line_id` it was given for. The file stays in place until you answer `line_finished`
for the line, or the conversation ends. `prepare_ms` / `lip_ready` work as with the "audio" format: the line starts at
your `lip_ready` or when `prepare_ms` has passed, whichever comes first.

Speed: the file is ready about 5 ms per second of speech after the clip (tens of ms for a usual line). Lines made
while another one plays have their file long before their turn. When nothing is playing (the first line of a reply),
the line waits for its own file before it starts, at most 250 ms; with `prepare_ms` declared, your `lip_ready` (or
`prepare_ms`) decides instead, as for the "audio" format.

## Format

- UTF-8, no BOM, LF line ends (accept CRLF), fields separated by one TAB, times in integer milliseconds from the
  clip's first sample.
- First line: `ulana-ls<TAB>1` (format name, major version). A higher version means a format your reader does not
  know: skip the file.
- Header: `key<TAB>value` lines until the first empty line. Skip keys you do not know.

| Key | Always | Value |
|---|---|---|
| `duration_ms` | yes | the clip's duration |
| `language` | yes | the line's language (`en`, ...) |
| `phoneset` | yes | the phone symbols used (`arpabet` for English) |
| `visemes` | yes | the mouth shape set, `ulana15` |
| `audio` | no | the clip's file name, in the same folder |
| `line_id` | no | the protocol `line_id` |
| `text` | no | the line's text |

- Entries: `kind<TAB>start_ms<TAB>end_ms<TAB>label<TAB>viseme`, in time order. Skip kinds you do not know.

| Kind | Meaning | label | viseme |
|---|---|---|---|
| `s` | silence | empty | `sil` |
| `w` | a word of the line | the word as written | empty |
| `p` | a phoneme of the word above | the phone symbol (`AA`, `HH`, ...) | a `ulana15` class |

Rules: silences and words cover the clip with no gap and no overlap (first starts at 0, last ends at `duration_ms`);
the phonemes of a word cover exactly that word; `start_ms < end_ms` everywhere.

Word and silence bounds come from the audio. With the English data shipped with ULANA, phoneme bounds inside a word
are estimated from the word's bounds (vowels count double); a language folder may use the slower two-pass mode
that measures them too. Either way the file has the same form.

## Mouth shapes (ulana15)

| Class | Mouth | English phones |
|---|---|---|
| `sil` | rest, closed | silence |
| `PP` | lips pressed | P B M |
| `FF` | lower lip to teeth | F V |
| `TH` | tongue between teeth | TH DH |
| `DD` | tongue to ridge, slightly open | T D |
| `kk` | back, open | K G |
| `CH` | lips pushed out, teeth close | CH JH SH ZH |
| `SS` | teeth close, spread | S Z |
| `nn` | tongue up, slightly open | N NG L |
| `RR` | rounded, slightly open | R ER |
| `aa` | wide open | AA AE AH AY AW |
| `E` | mid open, spread | EH EY |
| `ih` | narrow, spread | IH IY Y |
| `oh` | open, rounded | AO OW OY |
| `ou` | small, rounded | UW UH W |

`HH` takes the class of the next phone of its word. Map these 15 classes to your rig's shapes; most facial rigs
expose a matching set. To animate: each frame, find the `p` entry under the playback time (`ulana_ls_at`) and blend
towards its class; between words (`s`), go to `sil`.
