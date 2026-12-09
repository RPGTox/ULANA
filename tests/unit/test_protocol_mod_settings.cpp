// ModSetting.id / ModSetting.type / ModSetting.default / ModSetting.options: mod settings parsed, invalid entries
// skipped, values in config.ini [GameMod] mod.<id>, sent in welcome and settings_changed.
#include <catch2/catch_test_macros.hpp>

#include "app_protocol_rig.hpp"
#include "core/games/mod_settings.hpp"

using namespace ulana;
using namespace protocol_test;
using nlohmann::json;

namespace {
json sample() {
  return json::parse(R"([
    {"id": "talk_spell", "type": "bool", "label": "Talk spell", "description": "Give the Talk spell.", "default": true},
    {"id": "gather_radius_m", "type": "float", "label": "Gather radius", "description": "Meters.", "default": 15.0, "min": 1, "max": 100},
    {"id": "target_mode", "type": "choice", "label": "Target", "description": "How.", "default": "hover", "options": ["hover", "selection"]},
    {"id": "add_key", "type": "key", "label": "Add to Conversation", "description": "Key.", "default": "KeyT"},
    {"id": "Bad-Id", "type": "bool", "label": "x", "description": "x", "default": true},
    {"id": "no_label", "type": "bool", "description": "x", "default": true},
    {"id": "wrong_default", "type": "int", "label": "x", "description": "x", "default": "ten"},
    {"id": "out_of_range", "type": "int", "label": "x", "description": "x", "default": 500, "max": 100},
    {"id": "bad_choice", "type": "choice", "label": "x", "description": "x", "default": "c", "options": ["a", "b"]},
    {"id": "talk_spell", "type": "bool", "label": "again", "description": "x", "default": false}
  ])");
}
}  // namespace

TEST_CASE("mod_settings: valid entries kept in order, invalid ones skipped with a problem naming the id", "[protocol]") {
  std::vector<std::string> problems;
  const auto s = parse_mod_settings(sample(), &problems);
  REQUIRE(s.size() == 4);
  REQUIRE(s[0].id == "talk_spell");
  REQUIRE(s[1].type == ModSetting::Type::Float);
  REQUIRE(s[2].options == std::vector<std::string>{"hover", "selection"});
  REQUIRE(s[3].default_value == "");  // a mod's keys are not assigned by default, whatever it declares
  REQUIRE(problems.size() == 6);
  REQUIRE(problems[0].find("Bad-Id") == 0);
  REQUIRE(problems.back().find("talk_spell: the id is used twice") == 0);
}

TEST_CASE("mod setting values: text <-> typed, ranges and options checked", "[protocol]") {
  const auto s = parse_mod_settings(sample(), nullptr);
  REQUIRE(*mod_value_from_text(s[0], "false") == false);
  REQUIRE_FALSE(mod_value_from_text(s[0], "maybe"));
  REQUIRE(*mod_value_from_text(s[1], "20.5") == 20.5);
  REQUIRE_FALSE(mod_value_from_text(s[1], "200"));
  REQUIRE_FALSE(mod_value_from_text(s[2], "click"));
  REQUIRE(mod_value_text(json(true)) == "true");
  REQUIRE(mod_value_text(json("hover")) == "hover");
}

TEST_CASE("mod settings: stored in [GameMod], sent in welcome and settings_changed", "[protocol]") {
  AppRig r(false);
  auto text = *r.fs.read_text(P("D:/ulana/games/bg3/game.json"));
  auto j = json::parse(text);
  j["mod_settings"] = json::array({sample()[0], sample()[2]});
  r.fs.seed(P("D:/ulana/games/bg3/game.json"), j.dump());
  REQUIRE(r.app->start(P("D:/ulana")).ok);
  r.connect();
  auto out = r.take();
  REQUIRE(AppRig::find(out, "welcome")->at("data")["mod_settings"] == json{{"talk_spell", true}, {"target_mode", "hover"}});
  REQUIRE(r.app->game_mod_tab_shown());
  const auto& s = r.app->mod_settings();
  REQUIRE(r.app->set_mod_value(s[1], "selection"));
  REQUIRE_FALSE(r.app->set_mod_value(s[1], "click"));
  out = r.take();
  REQUIRE(AppRig::find(out, "settings_changed")->at("data")["mod_settings"]["target_mode"] == "selection");
  REQUIRE(r.app->game_settings().extra("GameMod", "mod.target_mode") == std::optional<std::string>("selection"));
  REQUIRE(r.app->game_settings().render().find("[GameMod]") != std::string::npos);
  r.app->reset_mod_value(s[1]);
  REQUIRE(r.app->mod_value(s[1]) == "hover");
}

TEST_CASE("mod key settings are set like hotkeys: a key press, clashes refused both ways, Backspace = none",
          "[protocol]") {
  AppRig r(false);
  auto j = json::parse(*r.fs.read_text(P("D:/ulana/games/bg3/game.json")));
  j["mod_settings"] = json::array({sample()[3], json::parse(R"({"id": "end_key", "type": "key", "label": "End key",
                                                               "description": "Key.", "default": "KeyG"})")});
  r.fs.seed(P("D:/ulana/games/bg3/game.json"), j.dump());
  REQUIRE(r.app->start(P("D:/ulana")).ok);
  r.connect();
  r.take();
  const auto& s = r.app->mod_settings();
  REQUIRE(s[0].id == "add_key");
  // Not assigned until the player chooses them, whatever the mod declares ("KeyT", "KeyG").
  REQUIRE(r.app->mod_value(s[0]) == "");
  REQUIRE(r.app->mod_value(s[1]) == "");
  REQUIRE(r.app->set_mod_key(s[1], "KeyG"));
  r.pump();
  r.take();

  r.app->start_recording("mod:add_key");
  REQUIRE(r.app->recording_action() == std::optional<std::string>("mod:add_key"));
  r.app->handle(KeyEvent{"KeyK", true, false, false, true, false});  // Shift+K
  REQUIRE_FALSE(r.app->recording_action());
  REQUIRE(r.app->mod_value(s[0]) == "Shift+KeyK");
  r.pump();
  REQUIRE(AppRig::find(r.take(), "settings_changed")->at("data")["mod_settings"]["add_key"] == "Shift+KeyK");

  // A ULANA hotkey and the mod's other key are refused, on this row only.
  const std::string speak = r.app->game_settings().get_string("speak_hotkey");
  REQUIRE_FALSE(speak.empty());
  r.app->start_recording("mod:add_key");
  r.app->handle(KeyEvent{speak.substr(speak.rfind('+') + 1), true, false, speak.find("Ctrl+") != std::string::npos,
                         speak.find("Shift+") != std::string::npos, speak.find("Alt+") != std::string::npos,
                         speak.find("AltGr+") != std::string::npos});
  REQUIRE(r.app->mod_value(s[0]) == "Shift+KeyK");
  REQUIRE(r.app->record_error_action() == "mod:add_key");
  REQUIRE(r.app->record_error().find("already used") != std::string::npos);
  r.app->start_recording("mod:add_key");
  r.app->handle(KeyEvent{"KeyG"});
  REQUIRE(r.app->mod_value(s[0]) == "Shift+KeyK");
  REQUIRE(r.app->record_error().find("End key") != std::string::npos);
  // ULANA's Hotkeys tab refuses a key the mod uses.
  REQUIRE_FALSE(r.app->set_binding("history", "KeyG"));
  REQUIRE(r.app->record_error().find("End key") != std::string::npos);
  REQUIRE(r.app->record_error_action() == "history");

  // Escape cancels; Backspace sets none.
  r.app->start_recording("mod:add_key");
  r.app->handle(KeyEvent{"Escape"});
  REQUIRE(r.app->mod_value(s[0]) == "Shift+KeyK");
  r.app->start_recording("mod:add_key");
  r.app->handle(KeyEvent{"Backspace"});
  REQUIRE(r.app->mod_value(s[0]) == "");
  REQUIRE(r.app->record_error().empty());
}

TEST_CASE("mod folder / file settings: typed or chosen with the system's browser", "[protocol]") {
  std::vector<std::string> problems;
  const auto s = parse_mod_settings(json::parse(R"([
    {"id": "voices_dir", "type": "folder", "label": "Voices folder", "description": "Where the voices are.", "default": ""},
    {"id": "plugin", "type": "file", "label": "Plugin", "description": "The plugin file.", "default": "", "pattern": "*.esp;*.esm"},
    {"id": "notes", "type": "text", "label": "Notes", "description": "Free text.", "default": "hi"},
    {"id": "bad_pattern", "type": "folder", "label": "x", "description": "x", "default": "", "pattern": "*.esp"}
  ])"), &problems);
  REQUIRE(s.size() == 3);
  REQUIRE(s[0].type == ModSetting::Type::Folder);
  REQUIRE(s[1].type == ModSetting::Type::File);
  REQUIRE(s[1].pattern == "*.esp;*.esm");
  REQUIRE(problems.size() == 1);
  REQUIRE(problems[0].find("bad_pattern") == 0);

  AppRig r(false);
  auto j = json::parse(*r.fs.read_text(P("D:/ulana/games/bg3/game.json")));
  j["mod_settings"] = json::array({json::parse(R"({"id": "voices_dir", "type": "folder", "label": "Voices folder", "description": "x", "default": ""})"),
                                   json::parse(R"({"id": "plugin", "type": "file", "label": "Plugin", "description": "x", "default": "", "pattern": "*.esp"})")});
  r.fs.seed(P("D:/ulana/games/bg3/game.json"), j.dump());
  REQUIRE(r.app->start(P("D:/ulana")).ok);
  r.connect();
  r.take();
  const auto& ms = r.app->mod_settings();
  REQUIRE(ms.size() == 2);
  r.shell.next_pick = P("E:/Games/Voices");
  REQUIRE(r.app->browse_mod_path(ms[0]));
  REQUIRE(r.shell.folder_picks == 1);
  REQUIRE(r.app->mod_value(ms[0]) == ulana::to_utf8(P("E:/Games/Voices")));
  r.shell.next_pick = P("E:/Games/Data/Mod.esp");
  REQUIRE(r.app->browse_mod_path(ms[1]));
  REQUIRE(r.shell.picked_patterns.back() == "*.esp");
  r.shell.next_pick.reset();  // cancelled: nothing changes
  REQUIRE_FALSE(r.app->browse_mod_path(ms[1]));
  REQUIRE(r.app->mod_value(ms[1]) == ulana::to_utf8(P("E:/Games/Data/Mod.esp")));
}

namespace {
json context_caps() {
  const json inventory{{"key", "inventory"}, {"description", "Carried items."}};
  return json{{"context", json{{"characters", json::array({"mood", inventory})}}}};
}
size_t count(const std::string& text, const std::string& part) {
  size_t n = 0;
  for (auto at = text.find(part); at != std::string::npos; at = text.find(part, at + 1)) ++n;
  return n;
}
}  // namespace

TEST_CASE("character context: the declared kinds, all on, go in welcome; a change goes at once", "[protocol]") {
  AppRig r;
  r.connect(context_caps());
  auto out = r.take();
  const json all_on{{"player", {{"mood", true}, {"inventory", true}}}, {"npcs", {{"mood", true}, {"inventory", true}}}};
  REQUIRE(AppRig::find(out, "welcome")->at("data")["character_context"] == all_on);
  REQUIRE(r.app->game_mod_tab_shown());
  const auto keys = r.app->mod_context_keys();
  REQUIRE(keys.size() == 2);
  REQUIRE(keys[1].description == "Carried items.");
  r.app->game_settings().set("context_off_player", std::string("inventory"));
  r.pump();
  out = r.take();
  const auto changed = AppRig::find(out, "settings_changed");
  REQUIRE(changed);
  REQUIRE(changed->at("data")["character_context"] ==
          json{{"player", {{"mood", true}, {"inventory", false}}}, {"npcs", {{"mood", true}, {"inventory", true}}}});
}

TEST_CASE("character context: a mod with context true declares no kind, so nothing about it is sent", "[protocol]") {
  AppRig r;
  r.connect(json{{"context", true}});
  auto out = r.take();
  REQUIRE_FALSE(AppRig::find(out, "welcome")->at("data").contains("character_context"));
  REQUIRE(r.app->mod_context_keys().empty());
  r.app->game_settings().set("context_off_npcs", std::string("mood"));
  r.pump();
  REQUIRE_FALSE(AppRig::find(r.take(), "settings_changed"));
}

TEST_CASE("character context: the kinds stay listed while the mod is away; choices of kinds it dropped are kept", "[protocol]") {
  AppRig r;
  r.connect(context_caps());
  r.app->game_settings().set("context_off_npcs", std::string("mood,quest"));  // "quest": not declared any more
  r.send("goodbye_ULANA", {{"reason", "main menu"}});
  REQUIRE(r.app->mod_context_keys().size() == 2);
  REQUIRE(r.app->game_settings().get_string("context_off_npcs") == "mood,quest");
}

TEST_CASE("character context: a kind the mod did not declare is noted once per connection in the protocol log", "[protocol]") {
  AppRig r;
  r.connect(context_caps());
  const json player{{"name", "Tav"}, {"gender", "female"}, {"is_player", true},
                    {"context", json::array({json{{"key", "secret"}, {"text", "Tav hides a letter."}}})}};
  r.send("characters_update", {{"characters", json::array({player})}});
  r.send("context_update", {{"character", "Gale"}, {"blocks", json::array({json{{"key", "secret"}, {"text", "x"}}})}});
  r.send("context_update", {{"blocks", json::array({json{{"key", "secret"}, {"text", "world: not a character block"}}})}});
  const auto log_path = P("D:/ulana/user/logs/protocol.log");
  const std::string note = "context key secret not declared by the mod";
  REQUIRE(count(*r.fs.read_text(log_path), note) == 1);
  r.game->disconnect();
  for (int ms = 0; ms < 7000; ms += 250) {  // past the timeout: the game is lost
    r.clock.advance(std::chrono::milliseconds(250));
    r.app->tick();
    r.pump();
  }
  REQUIRE_FALSE(r.app->game_mod_connected());
  r.connect(context_caps());
  r.send("characters_update", {{"characters", json::array({player})}});
  REQUIRE(count(*r.fs.read_text(log_path), note) == 2);
}

TEST_CASE("character context: a mod without the context capability has its character blocks noted as undeclared", "[protocol]") {
  AppRig r;
  r.connect();
  r.send("context_update", {{"character", "Gale"}, {"blocks", json::array({json{{"key", "mood"}, {"text", "Gale is calm."}}})}});
  REQUIRE(count(*r.fs.read_text(P("D:/ulana/user/logs/protocol.log")), "context key mood not declared by the mod") == 1);
}

TEST_CASE("world context: the declared kinds, all on, go in welcome; a change goes at once", "[protocol]") {
  AppRig r;
  r.connect(json{{"context", json{{"world", json::array({"location", "time", "news"})}}}});
  auto out = r.take();
  REQUIRE(AppRig::find(out, "welcome")->at("data")["world_context"] == json{{"location", true}, {"time", true}});
  REQUIRE_FALSE(AppRig::find(out, "welcome")->at("data").contains("character_context"));
  REQUIRE(r.app->game_mod_tab_shown());
  REQUIRE(r.app->mod_world_context_keys().size() == 2);
  r.app->game_settings().set("context_off_world", std::string("time"));
  r.pump();
  const auto changed = AppRig::find(r.take(), "settings_changed");
  REQUIRE(changed);
  REQUIRE(changed->at("data")["world_context"] == json{{"location", true}, {"time", false}});
}

TEST_CASE("world context: a mod that declared no world kind gets none, and its location block is noted once", "[protocol]") {
  AppRig r;
  r.connect(context_caps());
  REQUIRE_FALSE(AppRig::find(r.take(), "welcome")->at("data").contains("world_context"));
  r.app->game_settings().set("context_off_world", std::string("time"));
  r.pump();
  REQUIRE_FALSE(AppRig::find(r.take(), "settings_changed"));
  for (int i = 0; i < 2; ++i)
    r.send("context_update", {{"blocks", json::array({json{{"key", "location"}, {"text", "Whiterun"}}})}});
  REQUIRE(count(*r.fs.read_text(P("D:/ulana/user/logs/protocol.log")), "world context key location not declared by the mod") == 1);
}
