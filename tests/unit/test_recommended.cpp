// "Apply recommended settings" changes only settings with a recommended
// value, never prompts; "Apply recommended prompts" removes every prompt override, never a setting.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>

#include "core/config/catalog.hpp"
#include "core/config/recommended.hpp"
#include "core/fs/fake_filesystem.hpp"
#include "test_support.hpp"

using namespace ulana;

namespace {
struct Rig {
  FakeFileSystem fs;
  FakeClock clock;
  SettingsStore game{fs, clock, ulana_catalog(), Scope::Game, P("D:/r/user/games/bg3/config.ini"), "t"};
  Rig() {
    fs.set_write_policy(WritePolicy({P("D:/r")}, true));
    game.load();
  }
};
}  // namespace

TEST_CASE("defaults are already recommended: nothing to change") {
  Rig r;
  REQUIRE(recommended_changes(r.game).empty());
}

TEST_CASE("changed values are listed current -> recommended and applied; other settings and prompts untouched") {
  Rig r;
  r.fs.seed(P("D:/r/user/games/bg3/prompts/main_one_on_one.txt"), "My own prompt.");
  REQUIRE(r.game.set("tts_precision", std::string("int8")));
  REQUIRE(r.game.set("stt_model", std::string("base-q5_1")));
  REQUIRE(r.game.set("llm_url", std::string("http://example:1234/v1")));
  REQUIRE(r.game.set("speak_hotkey", std::string("KeyJ")));
  const auto changes = recommended_changes(r.game);
  REQUIRE(changes.size() == 2);
  REQUIRE(changes[0].id == "stt_model");  // catalog order: STT before TTS
  REQUIRE(changes[0].current == "base-q5_1");
  REQUIRE(changes[0].recommended == "small-q5_1");
  REQUIRE_FALSE(changes[0].reason.empty());
  REQUIRE(changes[1].id == "tts_precision");
  REQUIRE(apply_recommended_settings(r.game, changes) == 2);
  REQUIRE(r.game.get_string("tts_precision") == "fp32");
  REQUIRE(r.game.get_string("stt_model") == "small-q5_1");
  REQUIRE(r.game.get_string("llm_url") == "http://example:1234/v1");
  REQUIRE(r.game.get_string("speak_hotkey") == "KeyJ");
  REQUIRE(r.fs.read_text(P("D:/r/user/games/bg3/prompts/main_one_on_one.txt")).value() == "My own prompt.");
  REQUIRE(recommended_changes(r.game).empty());
}

TEST_CASE("an empty change list (cancel) changes nothing") {
  Rig r;
  REQUIRE(r.game.set("tts_precision", std::string("int8")));
  REQUIRE(apply_recommended_settings(r.game, {}) == 0);
  REQUIRE(r.game.get_string("tts_precision") == "int8");
}

TEST_CASE("recommended prompts: every override removed, settings untouched") {
  Rig r;
  r.fs.seed(P("D:/r/user/games/bg3/prompts/main_one_on_one.txt"), "a");
  r.fs.seed(P("D:/r/user/games/bg3/prompts/action_follow.txt"), "b");
  r.fs.seed(P("D:/r/user/games/bg3/prompts/notes.md"), "not a part");
  REQUIRE(r.game.set("tts_precision", std::string("int8")));
  REQUIRE(prompt_overrides(r.fs, P("D:/r/user/games/bg3/prompts")).size() == 2);
  REQUIRE(apply_recommended_prompts(r.fs, P("D:/r/user/games/bg3/prompts")) == 2);
  REQUIRE(prompt_overrides(r.fs, P("D:/r/user/games/bg3/prompts")).empty());
  REQUIRE(r.fs.exists(P("D:/r/user/games/bg3/prompts/notes.md")));
  REQUIRE(r.game.get_string("tts_precision") == "int8");
  REQUIRE(apply_recommended_prompts(r.fs, P("D:/r/user/games/none/prompts")) == 0);
}

TEST_CASE("every tuning setting goes back to its default; the user's own choices stay") {
  Rig r;
  REQUIRE(r.game.set("tts_temperature", 0.9));
  REQUIRE(r.game.set("llm_retries", std::int64_t{5}));
  REQUIRE(r.game.set("stt_pause_threshold_s", 2.5));
  // Own choices: kept.
  REQUIRE(r.game.set("master_volume", 0.3));
  REQUIRE(r.game.set("player_name", std::string("Karlach")));
  REQUIRE(r.game.set("tts_engine", std::string("qwen3")));
  REQUIRE(r.game.set("tts_enabled", false));
  REQUIRE(r.game.set("llm_model", std::string("my-model")));
  const auto changes = recommended_changes(r.game);
  std::vector<std::string> ids;
  for (const auto& c : changes) ids.push_back(c.id);
  REQUIRE(ids.size() == 3);
  for (const char* id : {"tts_temperature", "llm_retries", "stt_pause_threshold_s"})
    REQUIRE(std::find(ids.begin(), ids.end(), id) != ids.end());
  for (const auto& c : changes) REQUIRE(c.reason == "Default value.");
  REQUIRE(apply_recommended_settings(r.game, changes) == 3);
  REQUIRE(r.game.get("tts_temperature") == r.game.default_of("tts_temperature"));
  REQUIRE(r.game.get_int("llm_retries") == std::get<std::int64_t>(r.game.default_of("llm_retries")));
  REQUIRE(r.game.get_float("master_volume") == 0.3);
  REQUIRE(r.game.get_string("player_name") == "Karlach");
  REQUIRE(r.game.get_string("tts_engine") == "qwen3");
  REQUIRE_FALSE(r.game.get_bool("tts_enabled"));
  REQUIRE(recommended_changes(r.game).empty());
}

TEST_CASE("every setting kept by the recommended button exists (a typo would reset it)") {
  const auto& cat = ulana_catalog();
  for (const char* id : {"llm_url", "llm_model", "llm_api_key", "llm_params", "openrouter_provider_sort", "context_size",
                         "summary_llm_enabled", "summary_llm_url", "summary_llm_model", "summary_llm_api_key",
                         "summary_llm_params", "player_name", "world", "game_name", "world_name", "language", "stt_language", "target_exe",
                         "text_input_mode", "active_actions", "end_conversation_keywords", "audio_output_device",
                         "mic_device", "mic_enabled", "master_volume", "voice_volume", "default_voice_male",
                         "default_voice_female", "default_voice_unknown_gender", "narrator_voice", "player_voice",
                         "voice_player_input", "tts_engine", "voice_designer", "tts_enabled", "stt_enabled",
                         "voice_design_enabled", "spatial_audio_enabled", "stt_input_mode", "stt_save_mic_input",
                         "save_memories_one_on_one", "save_memories_group", "save_memories_radiant", "memory_limit_mode", "manual_create_characters", "manual_show_switching"}) {
    INFO(id);
    const SettingDefinition* d = cat.find(id);
    REQUIRE(d != nullptr);
    REQUIRE(kept_by_recommended(*d));
  }
  REQUIRE(kept_by_recommended(*cat.find("speak_hotkey")));  // the Hotkeys tab
  // The whole Overlay tab is recommended, its switches included.
  for (const auto& d : cat.all()) {
    if (d.tab != Tab::Overlay || d.hidden) continue;
    INFO(d.id);
    REQUIRE_FALSE(kept_by_recommended(d));
  }
  REQUIRE(cat.find("overlay_enabled")->tab == Tab::Overlay);
  REQUIRE(cat.find("subtitles_anchor")->tab == Tab::Overlay);
  REQUIRE_FALSE(kept_by_recommended(*cat.find("tts_temperature")));
}
