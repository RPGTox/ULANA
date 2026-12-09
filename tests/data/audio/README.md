# Test audio (never shipped)

| File | Origin | Used by |
|---|---|---|
| `test_voice.wav` | test reference voice | engine tests (Pocket TTS, Qwen3-TTS, Whisper) |
| `tone_24k_mono_2s.wav`, `tone_44k_stereo_2s.wav` | generated tones | audio decoding tests |
| `MaleDefault.wav`, `FemaleDefault.wav` | formerly `games/generic/voices/` | `tests/engines/test_pocket_engine.cpp` |
| `FemaleDefault_bg3.wav` | formerly `games/bg3/voices/FemaleDefault.wav` | `tests/engines/test_engine_switch_diag.cpp`, `tools/measure_tts*.ps1`, `tools/loudness_check.ps1` |

The three `*Default*.wav` clips were the voices shipped with the game profiles until game profiles, profile archives
and game mods stopped shipping voices. They are original voices designed by ULANA
itself (`ULANA.exe --design-voices tools/voices/<game>.json`) with the Kokoro-82M voice designer
(hexgrad/Kokoro-82M, Apache-2.0; ONNX export onnx-community/Kokoro-82M-v1.0-ONNX@1939ad2, model_quantized): each is
a weighted blend of Kokoro preset voices speaking a fixed reference paragraph. No audio from any game's voice acting
was used, and no voice imitates a real person. They stay here as test data only.
