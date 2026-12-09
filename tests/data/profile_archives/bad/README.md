# Crafted bad profile archives

Made by `tests/unit/make_bad_archives.cpp` (`ulana_tests.exe "[.make]"`); the test
"the committed bad archives are refused with their message" checks each one. Import each with **Import game...**
(drop it on the settings window): it must be refused with the message below and nothing may be written
(`tools/profiles/check_profile_archive.ps1 -Snapshot` before, `-Unchanged` after).

| File | Expected message (start) |
|---|---|
| `path_traversal.zip` | This archive contains an unsafe path: ../../../../evil.txt__. |
| `symlink.zip` | This archive contains a link: prompts/link.txt. |
| `zip_bomb.zip` | This archive is too big once unpacked (4096 MB, at most 50 MB). |
| `two_games.zip` | This archive contains more than one game. |
| `not_a_zip.zip` | This file is not a game profile archive (not a readable .zip). |
| `newer_format.zip` | This game was made by a newer ULANA; update ULANA to import it. |
| `writes_in_windows.zip` | This game asks to write in C:\Windows\System32, which ULANA never allows. |
