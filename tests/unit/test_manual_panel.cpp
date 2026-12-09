// The participants panel logic, one
// step at a time.
#include <catch2/catch_test_macros.hpp>

#include "core/manual/manual_panel.hpp"

using namespace ulana;
using namespace ulana::manual;

namespace {
characters::CharacterRow row(std::string name, std::string race = "", std::string id = "") {
  characters::CharacterRow r;
  r.name = std::move(name);
  r.race = std::move(race);
  r.unique_id = std::move(id);
  return r;
}

struct Rig {
  NameIndex names = NameIndex::build({row("Shadowheart", "Half-Elf"), row("Astarion", "High Elf"), row("Gale", "Human"),
                                      row("Guard", "Human"), row("Guard", "Dwarf", "g2")},
                                     {"Withers"});
  PanelContext ctx;
  ManualPanel panel;
  std::vector<PanelOutput> outs;

  Rig() {
    ctx.names = &names;
    ctx.player_setting = "Tav";
  }
  PanelOutput key(std::string code, bool shift = false) {
    KeyEvent k;
    k.code = std::move(code);
    k.shift = shift;
    outs.push_back(panel.on_key(k, ctx));
    return outs.back();
  }
  void type(std::string_view text) {
    for (char c : text) outs.push_back(panel.on_char(std::string(1, c), ctx));
  }
  std::vector<engine::RequestBody> requests() const {
    std::vector<engine::RequestBody> r;
    for (const auto& o : outs)
      for (const auto& q : o.requests) r.push_back(q);
    return r;
  }
  void running(std::vector<std::string> who, std::string player = "Tav") {
    ctx.running = true;
    ctx.participants = std::move(who);
    ctx.player = std::move(player);
    panel.sync(ctx);
  }
  ManualPanel::Screen screen() const { return panel.screen(); }
  ParticipantsPanelState v() const { return panel.view(ctx); }
  // Menu: Down to the action, then Enter.
  void menu(std::string_view label) {
    for (int i = 0; i < 8; ++i) {
      for (const auto& r : panel.view(ctx).rows)
        if (r.focused && r.label == label) {
          key("Enter");
          return;
        }
      key("ArrowDown");
    }
    FAIL("no menu item " << label);
  }
  const PanelRowView* row_labelled(std::string_view label) {
    static ParticipantsPanelState v;
    v = panel.view(ctx);
    for (const auto& r : v.rows)
      if (r.label == label) return &r;
    return nullptr;
  }
};
}  // namespace

TEST_CASE("start: Add a character first, playing as the game's player; the first pick starts the conversation") {
  Rig r;
  r.panel.open(r.ctx);
  REQUIRE(r.panel.mode() == ManualPanel::Mode::Start);
  REQUIRE(r.screen() == ManualPanel::Screen::Add);
  auto v = r.v();
  REQUIRE(v.title == "Add a character");
  REQUIRE(v.subtitle == "playing as Tav");
  REQUIRE(v.rows.size() == 1);
  REQUIRE(v.rows[0].label == "Name");
  r.type("Sha");
  v = r.v();
  REQUIRE(v.suggestions.size() == 1);
  REQUIRE(v.suggestions[0].name == "Shadowheart");
  r.key("ArrowDown");
  REQUIRE(r.v().suggestions[0].selected);
  auto out = r.key("Enter");
  REQUIRE(out.requests.size() == 1);
  const auto& s = std::get<engine::StartConversation>(out.requests[0]);
  REQUIRE(s.characters.size() == 2);
  REQUIRE(s.characters[0].is_player);
  REQUIRE(s.characters[0].name == "Tav");
  REQUIRE(s.characters[1].name == "Shadowheart");
  REQUIRE(s.characters[1].race == "Half-Elf");
  REQUIRE_FALSE(out.player_name.has_value());  // unchanged
}

TEST_CASE("every letter types, P included; Esc on the first screen closes") {
  Rig r;
  r.panel.open(r.ctx);
  r.type("Pip");
  REQUIRE(r.v().rows[0].text == "Pip");
  r.key("Escape");
  REQUIRE_FALSE(r.panel.is_open());
}

TEST_CASE("start: Tab plays as another character (player_name), then back to Add; no player name asks first") {
  Rig r;
  r.panel.open(r.ctx);
  r.key("Tab");
  REQUIRE(r.screen() == ManualPanel::Screen::PlayAs);
  REQUIRE(r.v().title == "Play as another character");
  r.type("Karlach");
  auto out = r.key("Enter");
  REQUIRE(out.player_name == std::optional<std::string>("Karlach"));
  REQUIRE(r.screen() == ManualPanel::Screen::Add);
  r.ctx.player_setting = "Karlach";
  r.type("gale");
  out = r.key("Enter");
  const auto& s = std::get<engine::StartConversation>(out.requests.at(0));
  REQUIRE(s.characters[0].name == "Karlach");
  REQUIRE(s.characters[1].name == "Gale");

  Rig r2;
  r2.ctx.player_setting.clear();
  r2.panel.open(r2.ctx);
  REQUIRE(r2.screen() == ManualPanel::Screen::PlayAs);
  REQUIRE(r2.v().title == "Who do you play?");
  REQUIRE(r2.key("Enter").player_name == std::nullopt);  // nothing typed
  REQUIRE_FALSE(r2.panel.message().empty());
  r2.type("Tav");
  REQUIRE(r2.key("Enter").player_name == std::optional<std::string>("Tav"));
  REQUIRE(r2.screen() == ManualPanel::Screen::Add);
}

TEST_CASE("refusals: forbidden characters, the played character, a start that cannot happen") {
  Rig r;
  r.panel.open(r.ctx);
  r.type("a/b");
  REQUIRE(r.key("Enter").requests.empty());
  REQUIRE_FALSE(r.panel.message().empty());
  for (int i = 0; i < 3; ++i) r.key("Backspace");
  r.type("tav");
  REQUIRE(r.key("Enter").requests.empty());
  REQUIRE(r.panel.message().find("the character you play") != std::string::npos);
  for (int i = 0; i < 3; ++i) r.key("Backspace");
  r.ctx.start_block = "Set the Conversation LLM first (LLM tab).";
  r.type("Gale");
  REQUIRE(r.key("Enter").requests.empty());
  REQUIRE(r.panel.message() == "Set the Conversation LLM first (LLM tab).");
  REQUIRE(r.requests().empty());
}

TEST_CASE("same-name rows: the panel asks which one and posts its id and race; Esc keeps the name") {
  Rig r;
  r.panel.open(r.ctx);
  r.type("Guard");
  auto out = r.key("Enter");
  REQUIRE(out.requests.empty());
  auto v = r.v();
  REQUIRE(v.title == "Which Guard?");
  REQUIRE(v.suggestions.size() == 2);
  REQUIRE(v.suggestions[1].detail == "Dwarf");
  r.key("Escape");
  REQUIRE(r.screen() == ManualPanel::Screen::Add);
  REQUIRE(r.v().rows[0].text == "Guard");
  r.key("Enter");
  r.key("ArrowDown");
  out = r.key("Enter");
  const auto& s = std::get<engine::StartConversation>(out.requests.at(0));
  REQUIRE(s.characters[1].unique_id == "g2");
  REQUIRE(s.characters[1].race == "Dwarf");
}

TEST_CASE("running: a menu under the participants; remove and end each ask an optional reason") {
  Rig r;
  r.panel.open(r.ctx);
  r.running({"Shadowheart", "Astarion"});
  REQUIRE(r.screen() == ManualPanel::Screen::Menu);
  auto v = r.v();
  REQUIRE(v.title == "Participants");
  REQUIRE(v.rows.size() == 5);  // 2 participants, Add, Remove, End (no Play as: switching hidden)
  REQUIRE(v.rows[0].kind == PanelRowView::Kind::info);
  REQUIRE(v.rows[0].label == "Shadowheart");
  REQUIRE(v.rows[2].label == "Add a character");
  REQUIRE(v.rows[2].separator_before);
  REQUIRE(v.rows[2].focused);
  REQUIRE(v.rows[3].label == "Remove a character");
  REQUIRE(v.rows[4].label == "End the conversation");
  // Add a duplicate: refused.
  r.menu("Add a character");
  REQUIRE(r.screen() == ManualPanel::Screen::Add);
  r.type("astarion");
  REQUIRE(r.key("Enter").requests.empty());
  REQUIRE(r.panel.message().find("already in the conversation") != std::string::npos);
  r.key("Escape");  // back to the menu
  REQUIRE(r.screen() == ManualPanel::Screen::Menu);
  // Remove Astarion with a reason.
  r.menu("Remove a character");
  REQUIRE(r.screen() == ManualPanel::Screen::PickRemove);
  REQUIRE(r.row_labelled("Astarion")->focused);  // the last one first
  r.key("Enter");
  v = r.v();
  REQUIRE(v.title == "Remove Astarion");
  REQUIRE(v.rows.at(0).label == "Reason (optional)");
  r.type("went back to camp");
  auto out = r.key("Enter");
  const auto& rm = std::get<engine::RemoveCharacter>(out.requests.at(0));
  REQUIRE(rm.who.at(0) == "Astarion");
  REQUIRE(rm.reason == "went back to camp");
  REQUIRE(r.screen() == ManualPanel::Screen::Menu);
  // Esc steps back: reason -> pick -> menu -> closed.
  r.menu("Remove a character");
  r.key("Enter");
  r.key("Escape");
  REQUIRE(r.screen() == ManualPanel::Screen::PickRemove);
  r.key("Escape");
  REQUIRE(r.screen() == ManualPanel::Screen::Menu);
  // End with no reason.
  r.menu("End the conversation");
  REQUIRE(r.v().title == "End the conversation");
  out = r.key("Enter");
  REQUIRE(std::get<engine::EndConversation>(out.requests.at(0)).reason.empty());
  out = r.key("Escape");
  REQUIRE(out.closed);
  REQUIRE_FALSE(r.panel.is_open());
}

TEST_CASE("remove: Up / Down choose the participant; one who leaves meanwhile sends the panel back") {
  Rig r;
  r.panel.open(r.ctx);
  r.running({"Shadowheart", "Astarion", "Gale"});
  r.menu("Remove a character");
  r.key("ArrowDown");  // wraps from Gale to Shadowheart
  REQUIRE(r.row_labelled("Shadowheart")->focused);
  r.key("Enter");
  r.running({"Astarion", "Gale"});  // Shadowheart left on her own
  REQUIRE(r.screen() == ManualPanel::Screen::Menu);
}

TEST_CASE("adding during a conversation posts AddCharacter and comes back to the menu; the end shows Add again") {
  Rig r;
  r.panel.open(r.ctx);
  r.running({"Shadowheart"});
  r.menu("Add a character");
  r.type("Ga");
  r.key("ArrowDown");
  auto out = r.key("Enter");
  REQUIRE(std::get<engine::AddCharacter>(out.requests.at(0)).characters.at(0).name == "Gale");
  REQUIRE(r.screen() == ManualPanel::Screen::Menu);
  r.ctx.running = false;
  r.ctx.participants.clear();
  r.panel.sync(r.ctx);
  REQUIRE(r.panel.mode() == ManualPanel::Mode::Start);
  REQUIRE(r.screen() == ManualPanel::Screen::Add);
  REQUIRE(r.v().subtitle == "playing as Tav");
}

TEST_CASE("characters only met are suggested too") {
  Rig r;
  r.panel.open(r.ctx);
  r.type("with");
  const auto v = r.v();
  REQUIRE(v.suggestions.at(0).name == "Withers");
  REQUIRE(v.suggestions.at(0).detail == "met");
}

TEST_CASE("an unknown name with creation on asks race, gender, voice and saves it") {
  Rig r;
  r.ctx.create_characters = true;
  r.ctx.voices = {"MaleOld", "FemaleDefault"};
  r.panel.open(r.ctx);
  r.type("Old Fisherman");
  REQUIRE(r.key("Enter").requests.empty());
  auto v = r.v();
  REQUIRE(v.title == "New character: Old Fisherman");
  REQUIRE(v.rows.size() == 5);
  r.type("Human");
  r.key("Enter");  // next: gender
  r.type("m");
  r.key("Tab");  // voice
  r.type("old");
  REQUIRE(r.v().suggestions.at(0).name == "MaleOld");
  r.key("ArrowDown");
  r.key("Enter");  // picks the voice, next: save
  REQUIRE(r.row_labelled("Save to my characters")->text == "yes");
  r.key("Tab");  // Add Old Fisherman
  auto out = r.key("Enter");
  const auto& s = std::get<engine::StartConversation>(out.requests.at(0));
  REQUIRE(s.characters[1].name == "Old Fisherman");
  REQUIRE(s.characters[1].race == "Human");
  REQUIRE(s.characters[1].gender == "male");
  REQUIRE(out.save.has_value());
  REQUIRE(out.save->voice == "MaleOld");
  REQUIRE(out.save->gender == "male");
}

TEST_CASE("with creation off an unknown name is added as is; Space turns saving off; Esc keeps the name") {
  Rig r;
  r.panel.open(r.ctx);
  r.type("Old Fisherman");
  auto out = r.key("Enter");
  const auto& s = std::get<engine::StartConversation>(out.requests.at(0));
  REQUIRE(s.characters[1].name == "Old Fisherman");
  REQUIRE(s.characters[1].race.empty());
  REQUIRE_FALSE(out.save.has_value());

  Rig r2;
  r2.ctx.create_characters = true;
  r2.panel.open(r2.ctx);
  r2.type("Stranger");
  r2.key("Enter");
  r2.key("Escape");
  REQUIRE(r2.screen() == ManualPanel::Screen::Add);
  REQUIRE(r2.v().rows[0].text == "Stranger");
  r2.key("Enter");
  r2.key("ArrowDown");
  r2.key("ArrowDown");
  r2.key("ArrowDown");  // Save
  r2.key("Space");
  REQUIRE(r2.row_labelled("Save to my characters")->text == "no");
  r2.key("ArrowDown");
  out = r2.key("Enter");
  REQUIRE(out.requests.size() == 1);
  REQUIRE_FALSE(out.save.has_value());
  // A bad gender is refused.
  Rig r3;
  r3.ctx.create_characters = true;
  r3.panel.open(r3.ctx);
  r3.type("Stranger");
  r3.key("Enter");
  r3.key("Tab");
  r3.type("robot");
  r3.key("Tab");
  r3.key("Tab");
  r3.key("Tab");
  REQUIRE(r3.key("Enter").requests.empty());
  REQUIRE(r3.panel.message().find("Gender") != std::string::npos);
}

TEST_CASE("Play as another character is in the menu only with switching on and posts PlayerChanged") {
  Rig r;
  r.panel.open(r.ctx);
  r.running({"Shadowheart", "Astarion"});
  REQUIRE(r.row_labelled("Play as another character") == nullptr);
  r.ctx.show_switching = true;
  r.panel.sync(r.ctx);
  REQUIRE(r.row_labelled("Play as another character") != nullptr);
  r.menu("Play as another character");
  REQUIRE(r.v().subtitle == "playing as Tav");
  r.type("Astarion");
  auto out = r.key("Enter");
  const auto& pc = std::get<engine::PlayerChanged>(out.requests.at(0));
  REQUIRE(pc.new_player.name == "Astarion");
  REQUIRE(pc.new_player.is_player);
  REQUIRE(pc.old_player == "Tav");
  REQUIRE_FALSE(pc.is_near.has_value());  // the game's default applies
  REQUIRE(out.player_name == std::optional<std::string>("Astarion"));
  REQUIRE(r.screen() == ManualPanel::Screen::Menu);
}
