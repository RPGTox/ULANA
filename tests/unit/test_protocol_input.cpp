// Connection.pause_on / Connection.block_on / Connection.display_fullscreen_noticed: input state from the game,
// pause and key blocking around typing, always undone; the fullscreen notice once per session.
#include <catch2/catch_test_macros.hpp>

#include "app_protocol_rig.hpp"

using namespace ulana;
using namespace protocol_test;
using nlohmann::json;

namespace {
json caps() { return {{"pause", {{"max_s", 30}}}, {"block_keys", {{"max_s", 30}}}, {"input_state", true}, {"fullscreen_warning", true}}; }
void speak_key(AppRig& r) {
  r.app->handle(HotkeyEvent{"speak", true});
  r.app->handle(HotkeyEvent{"speak", false});
  r.pump();
}
void type(AppRig& r, std::string_view text) {
  r.clock.advance(std::chrono::milliseconds(300));  // past the 250 ms guard
  r.app->tick();
  for (char c : text) r.app->handle(CharEvent{std::string(1, c)});
  r.pump();
}
std::vector<json> of_type(const std::vector<json>& ms, const std::string& type) {
  std::vector<json> out;
  for (const auto& m : ms)
    if (m["type"] == type) out.push_back(m);
  return out;
}
int notices(AppRig& r, std::string_view text) {
  int n = 0;
  for (const auto& x : r.app->notifications().history()) n += x.text.find(text) != std::string::npos ? 1 : 0;
  return n;
}
}  // namespace

TEST_CASE("pause and key blocking around typing, with reasons; undone when the box closes", "[protocol]") {
  AppRig r;
  r.connect(caps());
  r.take();
  speak_key(r);
  REQUIRE(r.app->textbox().is_open());
  auto out = r.take();
  REQUIRE(of_type(out, "pause").at(0)["data"] == json{{"on", true}, {"reason", "typing"}});
  REQUIRE(of_type(out, "block_keys").at(0)["data"]["on"] == true);
  r.clock.advance(std::chrono::milliseconds(300));  // past the 250 ms guard
  r.app->tick();
  r.app->handle(KeyEvent{"Escape"});
  r.pump();
  out = r.take();
  REQUIRE(of_type(out, "pause").at(0)["data"]["on"] == false);
  REQUIRE(of_type(out, "block_keys").at(0)["data"]["on"] == false);
}

TEST_CASE("the history and the participants panel pause the game while open", "[protocol]") {
  AppRig r;
  r.connect(caps());
  r.send("characters_update", {{"characters", {character("Tav", "female", true), character("Gale", "male")}}});
  r.send("add_character", {{"characters", {character("Gale", "male")}}});
  r.settle();
  r.take();
  r.app->handle(HotkeyEvent{"history", true});
  r.pump();
  REQUIRE(r.app->history_panel().is_open());
  auto out = r.take();
  REQUIRE(of_type(out, "pause").at(0)["data"] == json{{"on", true}, {"reason", "history"}});
  REQUIRE(of_type(out, "block_keys").empty());  // keys are blocked only while typing
  r.app->handle(KeyEvent{"Escape"});
  r.pump();
  REQUIRE_FALSE(r.app->history_panel().is_open());
  REQUIRE(of_type(r.take(), "pause").at(0)["data"]["on"] == false);

  r.app->handle(HotkeyEvent{"participants", true});
  r.app->handle(HotkeyEvent{"participants", false});
  r.pump();
  REQUIRE(r.app->participants_panel().is_open());
  REQUIRE(of_type(r.take(), "pause").at(0)["data"] == json{{"on", true}, {"reason", "participants"}});
  r.app->handle(KeyEvent{"Escape"});
  r.pump();
  REQUIRE_FALSE(r.app->participants_panel().is_open());
  REQUIRE(of_type(r.take(), "pause").at(0)["data"]["on"] == false);
}

TEST_CASE("the history still open after the end pauses the game again, after conversation_ended", "[protocol]") {
  AppRig r;
  r.connect(caps());
  r.send("characters_update", {{"characters", {character("Tav", "female", true), character("Gale", "male")}}});
  r.send("add_character", {{"characters", {character("Gale", "male")}}});
  r.settle();
  r.app->handle(HotkeyEvent{"history", true});
  r.pump();
  r.take();
  r.send("end_conversation", {{"reason", "fight"}});
  r.settle();
  const auto out = r.take();
  const auto types = AppRig::types(out);
  const auto ended = std::find(types.begin(), types.end(), "conversation_ended");
  REQUIRE(ended != types.end());
  const auto pauses = of_type(out, "pause");
  REQUIRE(pauses.size() == 2);
  REQUIRE(pauses[0]["data"]["on"] == false);
  REQUIRE(pauses[1]["data"] == json{{"on", true}, {"reason", "history"}});
  REQUIRE(std::find(types.begin(), ended, "pause") < ended);                     // undone before the end
  REQUIRE(std::find(ended, types.end(), "pause") != types.end());                // paused again after it
}

TEST_CASE("a game that cannot pause or block keys: nothing is sent", "[protocol]") {
  AppRig r;
  r.connect({{"input_state", true}});  // no pause, no block_keys capability
  r.take();
  speak_key(r);
  const auto out = r.take();
  REQUIRE(of_type(out, "pause").empty());
  REQUIRE(of_type(out, "block_keys").empty());
}

TEST_CASE("input not allowed closes the box keeping its text; it comes back with it", "[protocol]") {
  AppRig r;
  r.connect(caps());
  r.take();
  speak_key(r);
  type(r, "Hello th");
  REQUIRE(r.app->textbox().text() == "Hello th");
  r.send("input_state", {{"allowed", false}, {"reason", "menu"}});
  REQUIRE_FALSE(r.app->textbox().is_open());
  // No notice when the game pauses input: only when the player presses an input key meanwhile.
  REQUIRE(notices(r, "menu") == 0);
  // While forbidden, the box does not open.
  speak_key(r);
  REQUIRE_FALSE(r.app->textbox().is_open());
  REQUIRE(notices(r, "Input not allowed") == 0);
  // Allowed again: the box is back with its text.
  r.send("input_state", {{"allowed", true}});
  REQUIRE(r.app->textbox().is_open());
  REQUIRE(r.app->textbox().text() == "Hello th");
}

TEST_CASE("without input_state, input is always allowed", "[protocol]") {
  AppRig r;
  r.connect({{"pause", {{"max_s", 30}}}});
  r.take();
  speak_key(r);
  REQUIRE(r.app->textbox().is_open());
}

TEST_CASE("pause is undone before conversation_ended, and on a lost game", "[protocol]") {
  AppRig r;
  r.app->game_settings().set("player_speaks_first", true);
  r.app->conversation()->refresh_settings();
  r.connect(caps());
  r.send("characters_update", {{"characters", {character("Tav", "female", true), character("Gale", "male")}}});
  r.send("add_character", {{"characters", {character("Gale", "male")}}});
  speak_key(r);
  r.take();
  r.send("end_conversation", {{"reason", "fight"}});
  r.settle();
  const auto out = r.take();
  const auto types = AppRig::types(out);
  const auto off = std::find(types.begin(), types.end(), "pause");
  const auto ended = std::find(types.begin(), types.end(), "conversation_ended");
  REQUIRE(off != types.end());
  REQUIRE(ended != types.end());
  REQUIRE(off < ended);
  REQUIRE(of_type(out, "pause").at(0)["data"]["on"] == false);
}

TEST_CASE("exclusive fullscreen: one notice per game session", "[protocol]") {
  AppRig r;
  r.connect(caps());
  r.send("display_mode", {{"exclusive_fullscreen", true}});
  r.send("display_mode", {{"exclusive_fullscreen", true}});
  REQUIRE(notices(r, "exclusive fullscreen") == 1);
  r.clock.advance(std::chrono::seconds(11));  // identical notices within 10 s are merged
  r.session = "s2";
  r.send("game_session", {{"game_session", "s2"}});
  r.send("display_mode", {{"exclusive_fullscreen", true}});
  REQUIRE(notices(r, "exclusive fullscreen") == 2);
  r.send("display_mode", {{"exclusive_fullscreen", false}});
  REQUIRE(notices(r, "exclusive fullscreen") == 2);
}
