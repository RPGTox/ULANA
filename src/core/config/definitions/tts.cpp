// [TTS] settings, scope game.
#include "core/config/catalog.hpp"

namespace ulana {

namespace {
SettingDefinition tts(std::string id, SettingType type, std::string name, std::string description, SettingValue def) {
  SettingDefinition d;
  d.id = std::move(id);
  d.section = "TTS";
  d.tab = Tab::TTS;
  d.scope = Scope::Game;
  d.type = type;
  d.name = std::move(name);
  d.description = std::move(description);
  d.default_value = std::move(def);
  return d;
}
SettingDefinition num(std::string id, SettingType type, std::string name, std::string description, SettingValue def,
                      double min, double max, bool advanced = false) {
  SettingDefinition d = tts(std::move(id), type, std::move(name), std::move(description), std::move(def));
  d.min = min;
  d.max = max;
  d.advanced = advanced;
  return d;
}
}  // namespace

void register_tts_settings(Catalog& c) {
  c.set_section_description("TTS", "Voices: which engine speaks, how new voices are made, how lines are cleaned up.");

  // One switch for the voices, like "Speech input".
  c.add(tts("tts_enabled", SettingType::Bool, "Voice output",
            "Off: no line is spoken (the subtitles and the history still show them) and no speaking engine "
            "is loaded.",
            true));

  auto engine = tts("tts_engine", SettingType::Selection, "Speaking engine",
                    "pocket: PocketTTS.cpp, light, runs on the processor (default).\n"
                    "qwen3: Qwen3-TTS, needs a graphics card with Vulkan and spare power; if it cannot start, "
                    "PocketTTS.cpp speaks instead.",
                    std::string("pocket"));
  engine.options = {"pocket", "qwen3"};
  c.add(engine);

  auto designer = tts("voice_designer", SettingType::Selection, "Voice designer",
                      "Makes a new original voice when the game data names a voice that has no clip.\n"
                      "kokoro: a blend of Kokoro preset voices (default, processor).\n"
                      "qwen3: Qwen3-TTS VoiceDesign, from a text description (graphics card recommended).",
                      std::string("kokoro"));
  designer.options = {"kokoro", "qwen3"};
  c.add(designer);

  c.add(tts("voice_design_enabled", SettingType::Bool, "Design missing voices",
            "When the game data names a voice that has no clip, design a new original voice under that name. "
            "When off, the next voice choice steps are used (clip named like the character, race and gender, "
            "default).",
            true));
  auto precision = tts("tts_precision", SettingType::Selection, "Voice precision",
                       "PocketTTS.cpp model files. fp32: clean voices (default). int8: about twice as fast, but some "
                       "voices crackle on some words.",
                       std::string("fp32"));
  precision.options = {"fp32", "int8"};
  c.add(precision);
  c.add(num("tts_threads", SettingType::Int, "Voice threads",
            "Processor threads for speaking. 0 = automatic: 2 while a game is present (keeps the game smooth), half "
            "the processor cores otherwise.",
            std::int64_t{0}, 0, 64));
  c.add(num("tts_temperature", SettingType::Float, "Voice variation",
            "How much the delivery varies. 0 = the model's default for the language.", 0.0, 0.0, 1.5, true));
  c.add(num("tts_eos_threshold", SettingType::Float, "End of speech threshold",
            "PocketTTS.cpp: how sure the model must be that the line is over.", -4.0, -10.0, 0.0, true));
  c.add(num("tts_eos_extra_frames", SettingType::Int, "Frames after end of speech",
            "PocketTTS.cpp: audio frames (80 ms each) kept after the end of speech. 1 avoids voices adding stray "
            "words at the end of lines; -1 = automatic.",
            std::int64_t{1}, -1, 10, true));
  c.add(num("tts_noise_clamp", SettingType::Float, "Noise clamp",
            "PocketTTS.cpp: limits the sampling noise. 0 = off.", 0.0, 0.0, 10.0, true));
  c.add(num("tts_trim_threshold_db", SettingType::Float, "Silence threshold (dB)",
            "Sound quieter than this at the start and end of a line is trimmed.", -45.0, -70.0, -20.0, true));
  c.add(num("tts_lead_in_s", SettingType::Float, "Lead-in (s)", "Silence kept before the first word.", 0.10, 0.0, 0.5,
            true));
  c.add(num("tts_tail_s", SettingType::Float, "Tail (s)", "Silence kept after the last word.", 0.02, 0.0, 0.5, true));
  c.add(num("tts_target_rms_db", SettingType::Float, "Loudness (dB)",
            "Every line is brought to this loudness, so all voices sound equally loud.", -18.0, -30.0, -6.0));
  c.add(num("tts_pause_between_lines_s", SettingType::Float, "Pause between lines (s)",
            "Silence between two lines that follow each other.", 0.3, 0.0, 3.0));
  c.add(num("tts_max_chars_per_chunk", SettingType::Int, "Longest piece of text",
            "Longer lines are cut at sentence ends into pieces spoken back to back.", std::int64_t{300}, 80, 1000,
            true));
  c.add(tts("default_voice_male", SettingType::Voice, "Default male voice",
            "Used when nothing else gives a voice to a male character.", std::string("MaleDefault")));
  c.add(tts("default_voice_female", SettingType::Voice, "Default female voice",
            "Used when nothing else gives a voice to a female character.", std::string("FemaleDefault")));
  auto unknown = tts("default_voice_unknown_gender", SettingType::Selection, "Unknown gender uses",
                     "Which default voice a character of unknown gender gets.", std::string("male"));
  unknown.options = {"male", "female"};
  unknown.advanced = true;
  c.add(unknown);
  c.add(tts("narrator_voice", SettingType::Voice, "Narrator voice", "Voice that reads narrations.",
            std::string("Narrator")));
  c.add(tts("player_voice", SettingType::Voice, "Your character's voice",
            "Voice of your own lines when \"Voice my own lines\" is on. Empty: chosen like an NPC's voice.",
            std::string("")));
  c.add(tts("voice_player_input", SettingType::Bool, "Voice my own lines",
            "Speak what you type or say with your character's voice, so a companion's voice sounds the same "
            "whoever controls them.",
            true));  // on for every game
  auto gpu = tts("qwen3_use_gpu", SettingType::Bool, "Qwen3-TTS on the graphics card",
                 "Use the graphics card (Vulkan) for Qwen3-TTS when one is available.", true);
  gpu.advanced = true;
  c.add(gpu);
}

}  // namespace ulana
