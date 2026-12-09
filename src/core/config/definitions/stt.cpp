// [STT] settings, scope game.
#include "core/config/catalog.hpp"
#include "core/config/language_options.hpp"

namespace ulana {

namespace {
SettingDefinition stt(std::string id, SettingType type, std::string name, std::string description, SettingValue def) {
  SettingDefinition d;
  d.id = std::move(id);
  d.section = "STT";
  d.tab = Tab::STT;
  d.scope = Scope::Game;
  d.type = type;
  d.name = std::move(name);
  d.description = std::move(description);
  d.default_value = std::move(def);
  return d;
}
SettingDefinition num(std::string id, SettingType type, std::string name, std::string description, SettingValue def,
                      double min, double max, bool advanced = false) {
  SettingDefinition d = stt(std::move(id), type, std::move(name), std::move(description), std::move(def));
  d.min = min;
  d.max = max;
  d.advanced = advanced;
  return d;
}
}  // namespace

void register_stt_settings(Catalog& c) {
  c.set_section_description("STT", "Talking with the microphone: how ULANA listens and recognises what you say.");

  // One switch for the whole feature (replaces the old "type_only" choice).
  c.add(stt("stt_enabled", SettingType::Bool, "Speech input",
            "Off: ULANA never opens or listens to the microphone and does not load speech recognition. "
            "The Speak key's text box still works.",
            true));

  auto mode = stt("stt_input_mode", SettingType::Selection, "Input method",
                  "push_to_talk: hold the Talk key while you speak (default).\n"
                  "open_mic: ULANA listens and notices when you start and stop speaking; the Talk key mutes it.\n"
                  "The Speak key always opens the text box.",
                  std::string("push_to_talk"));
  mode.options = {"push_to_talk", "open_mic"};
  c.add(mode);

  auto model = stt("stt_model", SettingType::Selection, "Recognition model",
                   "small-q5_1: accurate in every language (default; ~0.3 s on the graphics card, ~3 s on the "
                   "processor with a game). base-q5_1: faster on the processor but often wrong outside English, "
                   "and wrong sentences go into the conversation. Files in models/whisper.",
                   std::string("small-q5_1"));
  model.options = {"base-q5_1", "small-q5_1"};
  c.add(model);

  auto lang = stt("stt_language", SettingType::Selection, "Language you speak",
                  "game: the game's language (Game tab). auto: detected each time (slower, less reliable).",
                  std::string("game"));
  lang.options = {"game", "auto"};
  for (const auto& l : language_codes()) lang.options.push_back(l);
  c.add(lang);

  c.add(stt("stt_translate", SettingType::Bool, "Translate to English",
            "Recognised text is translated to English (for an English-speaking game while you speak another language).",
            false));
  c.add(num("stt_threads", SettingType::Int, "Recognition threads", "Processor threads for speech recognition.",
            std::int64_t{4}, 1, 32, true));
  auto gpu = stt("stt_use_gpu", SettingType::Bool, "Recognition on the graphics card",
                 "Use the graphics card (Vulkan) for speech recognition (on by default: ~0.3 s instead of ~3 s "
                 "with a game running). Without a usable graphics card, recognition "
                 "runs on the processor.",
                 true);
  gpu.advanced = true;
  c.add(gpu);
  c.add(num("stt_audio_threshold_db", SettingType::Float, "Speech threshold (dB)",
            "Open mic: sound louder than this starts a sentence. Drag the marker in the mic tester.", -40.0, -70.0,
            -10.0));
  c.add(num("stt_pause_threshold_s", SettingType::Float, "Pause that ends a sentence (s)",
            "Open mic: this much silence ends what you are saying.", 1.0, 0.3, 5.0));
  c.add(num("stt_listen_timeout_s", SettingType::Float, "Stop listening after (s)",
            "Open mic: stop listening when nothing is said for this long. 0 = never.", 30.0, 0.0, 600.0));
  c.add(num("stt_max_utterance_s", SettingType::Float, "Longest sentence (s)",
            "A sentence longer than this is cut and recognised.", 25.0, 3.0, 28.0, true));
  c.add(stt("stt_listen_while_speaking", SettingType::Bool, "Listen while voices speak",
            "Open mic keeps listening while ULANA plays a voice line (use headphones, or ULANA may hear its own "
            "voices).",
            false));
  c.add(stt("stt_no_input_sound", SettingType::Bool, "Sound when nothing was heard",
            "Play a short sound when listening stops without hearing you.", true));
  auto save = stt("stt_save_mic_input", SettingType::Bool, "Save what the mic heard",
                  "Debug: keep each recognised sentence as a WAV file in user/temp/mic (cleared at start).", false);
  save.advanced = true;
  c.add(save);
}

}  // namespace ulana
