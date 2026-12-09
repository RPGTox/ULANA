// Manual mode and hotkey settings: manual toggles, participants hotkey, declined flags,
// recommended values.
#include <catch2/catch_test_macros.hpp>

#include <string>

#include "core/config/catalog.hpp"
#include "core/games/profile.hpp"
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

TEST_CASE("the catalog with the manual mode settings is valid (recommended values included)") {
  const auto problems = ulana_catalog().validate();
  for (const auto& p : problems) UNSCOPED_INFO(p);
  REQUIRE(problems.empty());
}

TEST_CASE("manual mode toggles: game scope, Conversation tab, heading Manual mode, default on") {
  for (const char* id : {"manual_create_characters", "manual_show_switching"}) {
    const auto& d = def(id);
    REQUIRE(d.scope == Scope::Game);
    REQUIRE(d.tab == Tab::Conversation);
    REQUIRE(d.group == "Manual mode");
    REQUIRE(d.type == SettingType::Bool);
    REQUIRE(std::get<bool>(d.default_value) == true);
    REQUIRE_FALSE(d.recommended.has_value());
  }
}

TEST_CASE("participants hotkey and hotkey action") {
  const auto& d = def("participants_hotkey");
  REQUIRE(d.scope == Scope::Game);
  REQUIRE(d.tab == Tab::Hotkeys);
  REQUIRE(d.type == SettingType::Hotkey);
  REQUIRE(std::get<std::string>(d.default_value) == "AltGr+KeyP");
  REQUIRE(hotkey_actions().contains("participants"));
}

TEST_CASE("start screen answers are hidden client settings, default false") {
  for (const char* id : {"models_declined_voices", "models_declined_stt"}) {
    const auto& d = def(id);
    REQUIRE(d.scope == Scope::Client);
    REQUIRE(d.hidden);
    REQUIRE(std::get<bool>(d.default_value) == false);
  }
}

TEST_CASE("recommended values, each with a reason") {
  REQUIRE(std::get<std::string>(*def("tts_precision").recommended) == "fp32");
  REQUIRE(std::get<std::int64_t>(*def("tts_threads").recommended) == 0);
  REQUIRE(std::get<std::string>(*def("stt_model").recommended) == "small-q5_1");
  REQUIRE(std::get<bool>(*def("stt_use_gpu").recommended) == true);
  int with_value = 0;
  for (const auto& d : ulana_catalog().all()) {
    if (!d.recommended) continue;
    ++with_value;
    INFO(d.id);
    REQUIRE_FALSE(d.recommended_reason.empty());
    REQUIRE(d.scope == Scope::Game);  // "Apply recommended settings" works on the selected game
  }
  REQUIRE(with_value == 4);
  // Connections, keys, devices and hotkeys never have one.
  for (const char* id : {"llm_url", "llm_model", "speak_hotkey", "participants_hotkey"}) {
    REQUIRE_FALSE(def(id).recommended.has_value());
  }
}

TEST_CASE("default keys: Alt Gr + a letter, the same for every game") {
  REQUIRE(std::get<std::string>(def("speak_hotkey").default_value) == "AltGr+KeyU");
  REQUIRE(std::get<std::string>(def("talk_hotkey").default_value) == "AltGr+KeyI");
  REQUIRE(std::get<std::string>(def("npc_speak_again_hotkey").default_value) == "AltGr+KeyO");
  REQUIRE(std::get<std::string>(def("describe_event_hotkey").default_value) == "AltGr+KeyG");
  REQUIRE(std::get<std::string>(def("history_hotkey").default_value) == "AltGr+KeyH");
  REQUIRE(std::get<std::string>(def("participants_hotkey").default_value) == "AltGr+KeyP");
}

TEST_CASE("every overlay element has a position and offsets shown without Show advanced") {
  for (const char* e : {"subtitles", "status", "textbox", "notifications", "mic_indicator", "history", "participants"}) {
    INFO(e);
    REQUIRE(ulana_catalog().find(std::string(e) + "_anchor"));
    REQUIRE_FALSE(def(std::string(e) + "_offset_x").advanced);
    REQUIRE_FALSE(def(std::string(e) + "_offset_y").advanced);
  }
}
