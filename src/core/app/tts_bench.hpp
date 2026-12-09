// Headless voice benchmark: `ULANA.exe --tts-bench <spec.json>`
// synthesises a list of (voice, line, language) cold then cached with the real engine, and writes
// user/bench/results.csv plus one WAV per line (post-processed, 24 kHz) for the scripted
// checks (tools/measure_tts.ps1, tools/loudness_check.ps1). No window, no tray, no audio device.
//
// spec.json: { "language": "en", "engine": "pocket", "threads": 0, "game_present": false,
//              "repeat": 2, "items": [ { "voice": "tests/data/audio/MaleDefault.wav", "text": "..." } ] }
// Voice paths are relative to the root (or absolute).
#pragma once

#include <filesystem>
#include <string>

#include "core/app/voice_system.hpp"
#include "core/fs/fs.hpp"
#include "core/paths.hpp"

namespace ulana {

// Returns 0 on success; `summary` gets a short text (also written to results.txt).
int run_tts_bench(IFileSystem& fs, const Root& root, VoicePlatform& platform, const std::filesystem::path& spec,
                  std::string* summary);

// `ULANA.exe --design-voices <spec.json>`: designs the original voices a game
// profile ships with, with ULANA's own designer, into a folder of the root.
// spec.json: { "output": "build/voices/skyrim_se", "language": "en", "designer": "kokoro",
//              "voices": [ { "name": "MaleNord", "gender": "male", "race": "Nord" } ] }
int run_design_voices(IFileSystem& fs, const IClock& clock, const Root& root, VoicePlatform& platform,
                      const std::filesystem::path& spec, std::string* summary);

}  // namespace ulana
