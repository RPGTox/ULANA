// The TTS, STT, audio and device settings.
#include <catch2/catch_test_macros.hpp>

#include <string>

#include "core/clock.hpp"
#include "core/config/catalog.hpp"
#include "core/config/settings_store.hpp"
#include "core/fs/fake_filesystem.hpp"
#include "test_support.hpp"

using namespace ulana;

namespace {
const SettingDefinition& def(std::string_view id) {
  const SettingDefinition* d = ulana_catalog().find(id);
  INFO(std::string(id));
  REQUIRE(d != nullptr);
  return *d;
}
}  // namespace

TEST_CASE("the catalog with the TTS, STT and audio settings is valid") {
  const auto problems = ulana_catalog().validate();
  for (const auto& p : problems) UNSCOPED_INFO(p);
  REQUIRE(problems.empty());
}

TEST_CASE("TTS settings: ids, types, defaults, ranges, tab and scope") {
  struct Row {
    const char* id;
    SettingType type;
    SettingValue def;
  };
  for (const Row& r : {Row{"tts_engine", SettingType::Selection, std::string("pocket")},
                       Row{"voice_designer", SettingType::Selection, std::string("kokoro")},
                       Row{"voice_design_enabled", SettingType::Bool, true},
                       Row{"tts_threads", SettingType::Int, std::int64_t{0}},
                       Row{"tts_precision", SettingType::Selection, std::string("fp32")},
                       Row{"tts_temperature", SettingType::Float, 0.0},
                       Row{"tts_eos_threshold", SettingType::Float, -4.0},
                       Row{"tts_eos_extra_frames", SettingType::Int, std::int64_t{1}},
                       Row{"tts_noise_clamp", SettingType::Float, 0.0},
                       Row{"tts_trim_threshold_db", SettingType::Float, -45.0},
                       Row{"tts_lead_in_s", SettingType::Float, 0.10},
                       Row{"tts_tail_s", SettingType::Float, 0.02},
                       Row{"tts_target_rms_db", SettingType::Float, -18.0},
                       Row{"tts_pause_between_lines_s", SettingType::Float, 0.3},
                       Row{"tts_max_chars_per_chunk", SettingType::Int, std::int64_t{300}},
                       Row{"default_voice_male", SettingType::Voice, std::string("MaleDefault")},
                       Row{"default_voice_female", SettingType::Voice, std::string("FemaleDefault")},
                       Row{"default_voice_unknown_gender", SettingType::Selection, std::string("male")},
                       Row{"narrator_voice", SettingType::Voice, std::string("Narrator")},
                       Row{"player_voice", SettingType::Voice, std::string("")},
                       Row{"voice_player_input", SettingType::Bool, true},
                       Row{"qwen3_use_gpu", SettingType::Bool, true}}) {
    const auto& d = def(r.id);
    INFO(r.id);
    REQUIRE(d.type == r.type);
    REQUIRE(d.default_value == r.def);
    REQUIRE(d.tab == Tab::TTS);
    REQUIRE(d.section == "TTS");
    REQUIRE(d.scope == Scope::Game);
  }
  REQUIRE(def("tts_engine").options == std::vector<std::string>{"pocket", "qwen3"});
  REQUIRE(def("tts_threads").max == 64);
  REQUIRE(def("tts_eos_extra_frames").min == -1);
  REQUIRE(def("tts_target_rms_db").min == -30);
  REQUIRE(def("tts_target_rms_db").max == -6);
}

TEST_CASE("STT settings: ids, defaults, options") {
  REQUIRE(def("stt_input_mode").options == std::vector<std::string>{"push_to_talk", "open_mic"});
  REQUIRE(def("stt_input_mode").name == "Input method");
  REQUIRE(def("stt_enabled").type == SettingType::Bool);
  REQUIRE(def("stt_enabled").default_value == SettingValue(true));
  REQUIRE(def("stt_input_mode").default_value == SettingValue(std::string("push_to_talk")));
  REQUIRE(def("stt_model").options == std::vector<std::string>{"base-q5_1", "small-q5_1"});
  REQUIRE(def("stt_model").default_value == SettingValue(std::string("small-q5_1")));
  REQUIRE(def("stt_language").default_value == SettingValue(std::string("game")));
  const auto& langs = def("stt_language").options;
  REQUIRE(std::find(langs.begin(), langs.end(), "auto") != langs.end());
  REQUIRE(std::find(langs.begin(), langs.end(), "fr") != langs.end());
  REQUIRE(def("stt_threads").default_value == SettingValue(std::int64_t{4}));
  REQUIRE(def("stt_use_gpu").default_value == SettingValue(true));
  REQUIRE(def("stt_audio_threshold_db").default_value == SettingValue(-40.0));
  REQUIRE(def("stt_pause_threshold_s").default_value == SettingValue(1.0));
  REQUIRE(def("stt_listen_timeout_s").default_value == SettingValue(30.0));
  REQUIRE(def("stt_listen_timeout_s").min == 0);
  REQUIRE(def("stt_max_utterance_s").max == 28);
  REQUIRE(def("stt_listen_while_speaking").default_value == SettingValue(false));
  REQUIRE(def("stt_no_input_sound").default_value == SettingValue(true));
  REQUIRE(def("stt_save_mic_input").default_value == SettingValue(false));
  for (const auto* d : ulana_catalog().in_scope(Scope::Game)) {
    if (d->section == "STT") REQUIRE(d->tab == Tab::STT);
  }
}

TEST_CASE("Audio settings, devices and the Talk key") {
  REQUIRE(def("master_volume").max == 1.5);
  REQUIRE(def("spatial_min_volume").default_value == SettingValue(0.25));
  REQUIRE(def("spatial_rear_gain").default_value == SettingValue(0.85));
  REQUIRE(def("spatial_min_distance_m").default_value == SettingValue(1.0));
  REQUIRE(def("spatial_max_distance_m").default_value == SettingValue(30.0));
  for (const char* id : {"audio_output_device", "mic_device", "mic_enabled"}) {
    INFO(id);
    REQUIRE(def(id).scope == Scope::Client);  // app.ini, never config.ini
  }
  REQUIRE(def("audio_output_device").type == SettingType::Device);
  REQUIRE(def("talk_hotkey").default_value == SettingValue(std::string("AltGr+KeyI")));
  REQUIRE(def("talk_hotkey").tab == Tab::Hotkeys);
  REQUIRE(def("language").default_value == SettingValue(std::string("en")));
  REQUIRE(def("mic_indicator_anchor").default_value == SettingValue(std::string("bottom_right")));
}

TEST_CASE("devices are written to app.ini and never to a game's config.ini") {
  FakeFileSystem fs;
  fs.set_write_policy(WritePolicy({P("D:/r")}, true));
  FakeClock clock;
  SettingsStore game(fs, clock, ulana_catalog(), Scope::Game, P("D:/r/user/games/bg3/config.ini"), "game");
  SettingsStore client(fs, clock, ulana_catalog(), Scope::Client, P("D:/r/user/app.ini"), "client");
  game.load();
  client.load();
  REQUIRE(client.set("mic_device", std::string("USB Mic")));
  REQUIRE_FALSE(game.set("mic_device", std::string("USB Mic")));
  REQUIRE(game.save());
  REQUIRE(client.save());
  const auto game_text = *fs.read_text(P("D:/r/user/games/bg3/config.ini"));
  const auto app_text = *fs.read_text(P("D:/r/user/app.ini"));
  REQUIRE(game_text.find("mic_device") == std::string::npos);
  REQUIRE(app_text.find("mic_device = USB Mic") != std::string::npos);
  REQUIRE(game_text.find("[TTS]") != std::string::npos);
  REQUIRE(game_text.find("talk_hotkey = AltGr+KeyI") != std::string::npos);
}

TEST_CASE("a profile default overrides a TTS game default") {
  FakeFileSystem fs;
  fs.set_write_policy(WritePolicy({P("D:/r")}, true));
  FakeClock clock;
  SettingsStore game(fs, clock, ulana_catalog(), Scope::Game, P("D:/r/user/games/x/config.ini"), "game");
  game.load({{"tts_engine", "qwen3"}, {"language", "fr"}});
  REQUIRE(game.get_string("tts_engine") == "qwen3");
  REQUIRE(game.get_string("language") == "fr");
}

TEST_CASE("Voice and Device values accept any UTF-8 name") {
  const auto& v = def("narrator_voice");
  REQUIRE(check_setting_value(v, std::string("\xC3\x89lodie la Brave")).empty());
  REQUIRE_FALSE(check_setting_value(v, std::string("bad\r")).empty());
  REQUIRE(check_setting_value(def("mic_device"), std::string("")).empty());
}

TEST_CASE("the full-volume distance must stay below the fade distance") {
  FakeFileSystem fs;
  fs.set_write_policy(WritePolicy({P("D:/r")}, true));
  FakeClock clock;
  SettingsStore game(fs, clock, ulana_catalog(), Scope::Game, P("D:/r/user/games/x/config.ini"), "game");
  game.load();
  std::string err;
  REQUIRE_FALSE(game.set("spatial_min_distance_m", 30.0, &err));
  REQUIRE_FALSE(err.empty());
  REQUIRE_FALSE(game.set("spatial_max_distance_m", 1.0, &err));
  REQUIRE(game.set("spatial_min_distance_m", 5.0));
  REQUIRE(game.set("spatial_max_distance_m", 10.0));
  REQUIRE(game.get_float("spatial_min_distance_m") == 5.0);
}

TEST_CASE("an old 'type_only' input method becomes Speech input off, and the file is saved again") {
  FakeFileSystem fs;
  fs.set_write_policy(WritePolicy({P("D:/r")}, true));
  FakeClock clock;
  fs.seed(P("D:/r/user/games/x/config.ini"), "[STT]\nstt_input_mode = type_only\n");
  SettingsStore game(fs, clock, ulana_catalog(), Scope::Game, P("D:/r/user/games/x/config.ini"), "game");
  const auto report = game.load();
  REQUIRE(report.migrated);
  REQUIRE(report.invalid_values.empty());
  REQUIRE_FALSE(game.get_bool("stt_enabled"));
  REQUIRE(game.get_string("stt_input_mode") == "push_to_talk");
  const auto text = *fs.read_text(P("D:/r/user/games/x/config.ini"));
  REQUIRE(text.find("type_only") == std::string::npos);
  REQUIRE(text.find("stt_enabled = false") != std::string::npos);
}

TEST_CASE("an old 'Greeting' off becomes 'You speak first' on, whatever the order of the keys; on changes nothing") {
  FakeFileSystem fs;
  fs.set_write_policy(WritePolicy({P("D:/r")}, true));
  FakeClock clock;
  fs.seed(P("D:/r/user/games/x/config.ini"), "[Conversation]\nautomatic_greeting = false\nplayer_speaks_first = false\n");
  SettingsStore game(fs, clock, ulana_catalog(), Scope::Game, P("D:/r/user/games/x/config.ini"), "game");
  const auto report = game.load();
  REQUIRE(report.migrated);
  REQUIRE(report.unknown_keys.empty());
  REQUIRE(game.get_bool("player_speaks_first"));
  REQUIRE(fs.read_text(P("D:/r/user/games/x/config.ini"))->find("automatic_greeting") == std::string::npos);

  fs.seed(P("D:/r/user/games/y/config.ini"), "[Conversation]\nautomatic_greeting = true\n");
  SettingsStore other(fs, clock, ulana_catalog(), Scope::Game, P("D:/r/user/games/y/config.ini"), "game");
  REQUIRE(other.load().migrated);
  REQUIRE_FALSE(other.get_bool("player_speaks_first"));  // the character still greets
}
