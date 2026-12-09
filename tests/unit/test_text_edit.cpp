// Typed text with a cursor: Left / Right / Home / End, insert at the cursor, Backspace / Delete
// around it, UTF-8 safe; the text box and the participants panel use it.
#include <catch2/catch_test_macros.hpp>

#include "core/clock.hpp"
#include "core/input/text_box_controller.hpp"
#include "core/input/dead_keys.hpp"
#include "core/input/text_edit.hpp"
#include "core/manual/manual_panel.hpp"

using namespace ulana;
using namespace std::chrono_literals;

TEST_CASE("TextEdit: the cursor moves, characters go in at it, Backspace and Delete remove around it") {
  TextEdit t;
  t.insert("Helo");
  REQUIRE(t.cursor() == 4);
  t.key("ArrowLeft");
  t.insert("l");
  REQUIRE(t.text() == "Hello");
  t.key("Home");
  t.key("Delete");
  REQUIRE(t.text() == "ello");
  t.insert("J");
  t.key("End");
  t.key("Backspace");
  REQUIRE(t.text() == "Jell");
  REQUIRE_FALSE(t.right());  // at the end
  t.home();
  REQUIRE_FALSE(t.left());
  REQUIRE_FALSE(t.backspace());
  REQUIRE_FALSE(t.insert("xxxx", 6));  // over the limit: nothing typed
  REQUIRE(t.text() == "Jell");
}

TEST_CASE("TextEdit: UTF-8 characters are moved over and removed whole") {
  TextEdit t;
  t.insert("caf\xC3\xA9!");  // café!
  t.key("ArrowLeft");
  t.key("ArrowLeft");  // before é
  REQUIRE(t.cursor() == 3);
  t.key("Delete");
  REQUIRE(t.text() == "caf!");
  t.insert("\xC3\xA8");  // è
  t.key("ArrowLeft");
  t.key("ArrowRight");
  REQUIRE(t.cursor() == 5);
  t.key("Backspace");
  REQUIRE(t.text() == "caf!");
}

TEST_CASE("text box (key capture): Left / Right / Home / End edit in the middle of the line") {
  FakeClock clock;
  TextBoxController tb(clock);
  tb.open(false, TextInputMode::KeyCapture);
  clock.advance(260ms);
  tb.tick();
  tb.on_char("Hllo");
  tb.on_key(KeyEvent{"Home", true, false});
  tb.on_key(KeyEvent{"ArrowRight", true, false});
  tb.on_char("e");
  REQUIRE(tb.text() == "Hello");
  REQUIRE(tb.cursor() == 2);
  tb.on_key(KeyEvent{"End", true, false});
  tb.on_char(" there");
  REQUIRE(tb.text() == "Hello there");
  auto o = tb.on_key(KeyEvent{"Enter", true, false});
  REQUIRE(o.sent == std::optional<std::string>("Hello there"));
}

TEST_CASE("participants panel: Left / Right move in the name; each field keeps its own cursor") {
  manual::PanelContext ctx;
  ctx.player_setting = "Tav";
  manual::ManualPanel panel;
  panel.open(ctx);
  for (char c : std::string("Gle")) panel.on_char(std::string(1, c), ctx);
  panel.on_key(KeyEvent{"ArrowLeft", true, false}, ctx);
  panel.on_key(KeyEvent{"ArrowLeft", true, false}, ctx);
  panel.on_char("a", ctx);
  auto v = panel.view(ctx);
  REQUIRE(v.rows.at(0).text == "Gale");
  REQUIRE(v.rows.at(0).cursor == 2);
  panel.on_key(KeyEvent{"Delete", true, false}, ctx);
  REQUIRE(panel.view(ctx).rows.at(0).text == "Gae");
}

TEST_CASE("dead keys: ^ and the diaeresis (French keyboard) combine with the next letter") {
  REQUIRE(compose_dead_key(U'^', U'e') == U'ê');       // ê
  REQUIRE(compose_dead_key(U'^', U'O') == U'Ô');       // Ô
  REQUIRE(compose_dead_key(U'¨', U'i') == U'ï');  // ï
  REQUIRE(compose_dead_key(U'¨', U'y') == U'ÿ');  // ÿ
  REQUIRE(compose_dead_key(U'`', U'a') == U'à');       // à
  REQUIRE(compose_dead_key(U'~', U'n') == U'ñ');       // ñ
  REQUIRE(compose_dead_key(U'^', U'x') == 0);               // no such letter: typed as "^x"
}
