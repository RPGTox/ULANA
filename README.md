# ULANA

**ULANA (Universal Local-first AI NPC App) brings voiced AI NPCs to your favorite games, running locally on your computer through a standalone application.**

![The ULANA application window, showing the Conversation settings for Skyrim SE](images/ulana-screenshot.png)

## Features

### Universal by design

ULANA runs alongside a game as one small standalone program. A game mod connects to ULANA: the mod reports what happens in the game and carries out commands, while ULANA handles the conversations.

Manual mode also allows conversations with no mod at all.

### Local-first AI

Small local models for minimal footprint, privacy and offline operation.

Cloud AI services can also be used, as an alternative.

### Conversations

- Voice and text interactions.
- One-on-one and group conversations.
- Compatible with character switching mechanics: when the player switches the character they control, conversation continuity is ensured.

### Persistent characters

- Each character has a bio and toggleable extra information provided by the game mod.
- Each character keeps its own long-term memories of past conversations.
- Memories stay accurate when the player switches characters: each line is remembered as said by the character who said it.
- Characters react to game events and can trigger actions in the game.

### Customizable

- Every prompt sent to the LLM is customizable.
- Several tweaks and settings.
- Apply recommended settings and prompts for a quick start.

### Efficient voice AI models

- Very efficient models have been chosen carefully:
  - **TTS**: KokoroTTS, PocketTTS, Qwen3-TTS
  - **STT**: Whisper
- Every line is spoken aloud, instantaneously.
- Characters without a voice get an original one generated for them on the fly.

### Portable design

- Movable application: no files written outside its folder.

## Build (Windows)

Prerequisites: LLVM-MinGW 22.1.7, CMake ≥ 3.28 and Ninja.
CMake and Ninja must be on the PATH; set the `LLVM_MINGW_ROOT` environment variable to the
LLVM-MinGW folder (the one that contains `bin`), or put its `bin` on the PATH. Optional: the Vulkan SDK
(`VULKAN_SDK`, set by its installer) to build the graphics card backend. Get the submodules first:
`git submodule update --init --recursive`.

```powershell
cmake --preset debug ; cmake --build --preset debug        # build\debug\dist\ULANA.exe
cmake --preset tests ; cmake --build --preset tests
ctest --preset tests --output-on-failure                   # unit tests, no game or display needed
```

`build/<preset>/dist/` is a runnable portable folder.

## Native Linux desktop build

The native Linux frontend uses SDL3, OpenGL and Dear ImGui. The first Linux release supports the
settings window, manual conversations, voice engines and ULANA's loopback game protocol. Global
keyboard capture, window-following, system-tray integration and a transparent overlay are not
implemented in this frontend yet.

On Arch Linux / CachyOS, install the desktop build dependencies:

```bash
sudo pacman -S --needed base-devel cmake ninja git sdl3 libglvnd zenity openssl alsa-lib
git submodule update --init --recursive
```

Configure and build the native application:

```bash
cmake --preset linux-native
cmake --build --preset linux-native
./build/linux-native/dist/ULANA
```

The LLM client uses the system OpenSSL development files. The optional GGML Vulkan backend is
enabled automatically when CMake finds Vulkan; otherwise the CPU backend is built.

## Linux core check

The OS-free core and its tests must build on Linux. On a Linux machine with CMake ≥ 3.28,
Ninja and Clang ≥ 18 or GCC ≥ 13:

```bash
cmake --preset linux-core && cmake --build --preset linux-core
ctest --preset linux-core --output-on-failure
```

The engines (voices, speech recognition, the LLM client) also build on Linux. The LLM client uses the
system's OpenSSL, so its development files are needed first (Debian / Ubuntu: `sudo apt install
libssl-dev`; Fedora: `sudo dnf install openssl-devel`; Arch: `sudo pacman -S openssl`):

```bash
cmake --preset linux-engines && cmake --build --preset linux-engines
```

## Layout

| Folder | Content |
|---|---|
| `src/core/` | OS-free logic (paths, file guard, settings, profiles, target rules, hotkeys, text box, notifications, app wiring) |
| `src/ui/` | ImGui views (settings with the TTS / STT / Audio testers, overlay) — no renderer, no OS |
| `src/platform/win32/` | Windows windows, tray, keyboard hook and DirectComposition overlay |
| `src/platform/linux/` | Linux filesystem, SDL3 desktop loop, OpenGL window and POSIX game transport |
| `src/app/` | Windows and Linux application entry points |
| `tests/unit/` | Catch2 unit tests with fakes |
| `games/` | game profiles (`game.json`) |
| `protocol/schemas/` | the game protocol's message schemas (JSON Schema draft-07) |
| `sdk/` | MIT SDKs for game mods (C / C++, Lua) |
| `src/engines/` | real engines: PocketTTS.cpp, Qwen3-TTS, Kokoro, whisper.cpp, miniaudio devices (OS-free) |
| `tests/engines/` | engine tests with the real models (label `engines`, skipped when a model is missing) |
| `tools/` | portability check, voice / mic / FPS measurement scripts (PASS/FAIL), model download, fake game / fake ULANA |

Pinned dependencies (versions, URLs, SHA-256): `cmake/deps.cmake`.

## Acknowledgements

**ULANA started as a fork of [Mantella](https://github.com/art-from-the-machine/Mantella) I made for my personal use.**
**Big thanks to Art-from-the-Machine and the Mantella contributors.**

Thanks to the people behind:

- **Voices**: Pocket TTS (Kyutai), PocketTTS.cpp (VolgaGerm), Qwen3-TTS (Alibaba Qwen), qwen3-tts.cpp
  (predict-woo), Kokoro and misaki (hexgrad), eSpeak NG
- **Speech**: Whisper (OpenAI), whisper.cpp, PocketSphinx and CMUdict (Carnegie Mellon University), Alpha Cephei
- **Libraries**: GGML, ONNX Runtime, Dear ImGui, miniaudio, dr_libs, SentencePiece, libcurl, nlohmann/json,
  json-schema-validator, spdlog, miniz, Noto Sans
- **Character backgrounds**: the contributors of the [Elder Scrolls Wiki](https://elderscrolls.fandom.com/)
  (CC BY-SA 3.0) and [bg3.wiki](https://bg3.wiki/) (CC BY-NC-SA 4.0)

## License

AGPL-3.0 (`LICENSE`). ULANA is partly derived from [Mantella](https://github.com/art-from-the-machine/Mantella)
(AGPL-3.0). The character backgrounds in `games/` have their own Creative Commons licenses (Baldur's Gate 3's is
non-commercial). Details, third-party components and fonts: `THIRD_PARTY_LICENSES.md`.
