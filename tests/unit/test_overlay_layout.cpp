// Overlay element placement (anchors and % offsets).
#include <catch2/catch_test_macros.hpp>

#include "core/clock.hpp"
#include "core/config/settings_store.hpp"
#include "core/fs/fake_filesystem.hpp"
#include "core/overlay/overlay_layout.hpp"
#include "test_support.hpp"

using namespace ulana;

TEST_CASE("anchor + percentage offset place an element in the client area") {
  const float cw = 1000, ch = 500, ew = 200, eh = 50;
  auto at = [&](Anchor a, float ox, float oy) { return place_element({true, a, ox, oy, 1}, cw, ch, ew, eh).value(); };
  auto bc = at(Anchor::bottom_center, 0, -8);
  REQUIRE(bc.x == 400);
  REQUIRE(bc.y == 410);
  auto tr = at(Anchor::top_right, -2, 4);
  REQUIRE(tr.x == 780);
  REQUIRE(tr.y == 20);
  auto c = at(Anchor::center, 0, 0);
  REQUIRE(c.x == 400);
  REQUIRE(c.y == 225);
  auto tl = at(Anchor::top_left, 0, 0);
  REQUIRE(tl.x == 0);
  REQUIRE(tl.y == 0);
  auto bl = at(Anchor::bottom_left, 10, 0);
  REQUIRE(bl.x == 100);
  REQUIRE(bl.y == 450);
}

TEST_CASE("elements stay inside the client area") {
  auto r = place_element({true, Anchor::top_left, -50, -50, 1}, 1000, 500, 200, 50).value();
  REQUIRE(r.x == 0);
  REQUIRE(r.y == 0);
  auto r2 = place_element({true, Anchor::bottom_right, 50, 50, 1}, 1000, 500, 200, 50).value();
  REQUIRE(r2.x == 800);
  REQUIRE(r2.y == 450);
}

TEST_CASE("a disabled element is not laid out") {
  REQUIRE_FALSE(place_element({false, Anchor::center, 0, 0, 1}, 1000, 500, 200, 50).has_value());
}

TEST_CASE("overlay style is read from the game settings") {
  FakeFileSystem fs;
  FakeClock clock;
  Catalog c;
  register_overlay_settings(c);
  REQUIRE(c.validate().empty());
  fs.set_write_policy(WritePolicy({P("D:/r")}, true));
  SettingsStore s(fs, clock, c, Scope::Game, P("D:/r/c.ini"), "t");
  s.load();
  REQUIRE(s.set("subtitles_anchor", std::string("top_left")));
  REQUIRE(s.set("overlay_theme", std::string("light")));
  REQUIRE(s.set("notifications_enabled", false));
  const OverlayStyle st = overlay_style_from(s);
  REQUIRE(st.subtitles.anchor == Anchor::top_left);
  REQUIRE(st.theme == OverlayTheme::light);
  REQUIRE_FALSE(st.notifications.enabled);
  REQUIRE(st.textbox.offset_y == -20.0f);
  REQUIRE(st.font_size == 18.0f);
}
