// VoiceResolver, each resolver rule giving its VoiceChoice.step;
// CharacterVoiceFacts.gender (male / female / unknown with default_voice_unknown_gender).
#include <catch2/catch_test_macros.hpp>

#include "core/fs/fake_filesystem.hpp"
#include "core/tts/voice_resolver.hpp"
#include "test_support.hpp"

using namespace ulana;
using Step = VoiceChoiceStep;

namespace {
struct Rig {
  FakeFileSystem fs;
  VoiceLibrary lib{fs};
  ProfileVoices profile;
  ResolverSettings s;
  Rig() {
    for (const char* v : {"MaleDefault", "FemaleDefault", "Narrator", "PlayerVoice", "Astarion", "MaleNord", "FemaleNord",
                          "MaleOldGrumpy", "ElfAny", "Shadowheart"})
      fs.seed(P("D:/r/user/games/sk/voices/") / (std::string(v) + ".wav"), "x");
    lib.rescan({P("D:/r/user/games/sk/voices"), P("D:/r/user/games/sk/voices/designed")});
    profile.fallbacks = {{"nord", "male", "MaleNord"}, {"nord", "female", "FemaleNord"}, {"high elf", "", "ElfAny"}};
    s = {"Narrator", "PlayerVoice", "MaleDefault", "FemaleDefault", Gender::Male, true};
  }
  VoiceChoice pick(CharacterVoiceFacts f) { return choose_voice(f, lib, profile, s); }
};
}  // namespace

TEST_CASE("narrator and player use their settings") {
  Rig r;
  auto n = r.pick({.name = "Anyone", .is_narrator = true});
  REQUIRE(n.step == Step::Narrator);
  REQUIRE(n.voice->name == "Narrator");
  auto p = r.pick({.name = "Tav", .is_player = true});
  REQUIRE(p.step == Step::Player);
  r.s.player_voice = "";  // unset: the usual steps
  REQUIRE(r.pick({.name = "Astarion", .is_player = true}).step == Step::CharacterName);
}

TEST_CASE("the voice named by the character data comes before the game mod's hint") {
  Rig r;
  auto c = r.pick({.name = "Lydia", .voice_model = "FemaleNord", .voice_hint = "ElfAny"});
  REQUIRE(c.step == Step::Named);
  REQUIRE(c.voice->name == "FemaleNord");
  auto h = r.pick({.name = "Lydia", .voice_hint = "ElfAny"});
  REQUIRE(h.step == Step::Hint);
}

TEST_CASE("a named voice without a clip is designed under that name, only when design is on") {
  Rig r;
  auto d = r.pick({.name = "Lae'zel", .voice_model = "FemaleGithHarsh"});
  REQUIRE(d.step == Step::Designed);
  REQUIRE(d.pending_design == std::optional<std::string>("FemaleGithHarsh"));
  REQUIRE_FALSE(d.voice);
  auto hint = r.pick({.name = "X", .voice_hint = "MaleOrcBrute"});
  REQUIRE(hint.pending_design == std::optional<std::string>("MaleOrcBrute"));
  r.s.design_enabled = false;
  auto off = r.pick({.name = "Astarion", .voice_model = "FemaleGithHarsh"});
  REQUIRE(off.step == Step::CharacterName);  // continues with the next steps
}

TEST_CASE("a clip named like the character comes before the game mod's hint") {
  Rig r;
  auto n = r.pick({.name = "Shadowheart", .voice_hint = "ElfAny"});
  REQUIRE(n.step == Step::CharacterName);
  REQUIRE(n.voice->name == "Shadowheart");
  auto missing = r.pick({.name = "Shadowheart", .voice_hint = "MaleOrcBrute"});  // a hint without a clip is not designed
  REQUIRE(missing.step == Step::CharacterName);
}

TEST_CASE("a named voice without a clip is designed even when the game mod's hint has a clip") {
  // A character list row names its own voice; the game mod's hint is often shared by many characters.
  Rig r;
  auto d = r.pick({.name = "Orsik gro-Khar", .voice_model = "Orsik", .voice_hint = "ElfAny"});
  REQUIRE(d.step == Step::Designed);
  REQUIRE(d.pending_design == std::optional<std::string>("Orsik"));
  REQUIRE_FALSE(d.voice);
  r.s.design_enabled = false;  // design off: the hint's clip
  auto off = r.pick({.name = "Orsik gro-Khar", .voice_model = "Orsik", .voice_hint = "ElfAny"});
  REQUIRE(off.step == Step::Hint);
  REQUIRE(off.voice->name == "ElfAny");
}

TEST_CASE("no voice named at all: never designed, a clip named like the character") {
  Rig r;
  auto c = r.pick({.name = "Shadowheart"});
  REQUIRE(c.step == Step::CharacterName);
  REQUIRE_FALSE(c.pending_design);
  REQUIRE(r.pick({.name = "maleoldgrumpy"}).voice->name == "MaleOldGrumpy");  // names are folded
}

TEST_CASE("the game mod's hint: its clip, else designed under that name") {
  Rig r;
  auto h = r.pick({.name = "Old Man", .voice_hint = "maleoldgrumpy"});
  REQUIRE(h.step == Step::Hint);
  REQUIRE(h.voice->name == "MaleOldGrumpy");
  auto d = r.pick({.name = "Old Man", .voice_hint = "MaleOldTired"});
  REQUIRE(d.step == Step::Designed);
  REQUIRE(d.pending_design == std::optional<std::string>("MaleOldTired"));
}

TEST_CASE("race + gender table, then race rows without gender, then gender") {
  Rig r;
  auto m = r.pick({.name = "Ulfric", .race = "Nord", .gender = Gender::Male});
  REQUIRE(m.step == Step::RaceGender);
  REQUIRE(m.voice->name == "MaleNord");
  REQUIRE(r.pick({.name = "Lydia", .race = "NORD", .gender = Gender::Female}).voice->name == "FemaleNord");
  REQUIRE(r.pick({.name = "Elenwen", .race = "High Elf", .gender = Gender::Female}).voice->name == "ElfAny");
}

TEST_CASE("gendered default; unknown gender follows default_voice_unknown_gender") {
  Rig r;
  auto f = r.pick({.name = "Nobody", .gender = Gender::Female});
  REQUIRE(f.step == Step::Default);
  REQUIRE(f.voice->name == "FemaleDefault");
  REQUIRE(r.pick({.name = "Nobody"}).voice->name == "MaleDefault");
  r.s.unknown_gender_uses = Gender::Female;
  REQUIRE(r.pick({.name = "Nobody"}).voice->name == "FemaleDefault");
}

TEST_CASE("no clip anywhere: no voice, step none") {
  FakeFileSystem fs;
  VoiceLibrary lib(fs);
  auto c = choose_voice({.name = "A"}, lib, {}, ResolverSettings{});
  REQUIRE(c.step == Step::None);
  REQUIRE_FALSE(c.voice);
}

// Profiles ship no voices; the voices they name are designed.
TEST_CASE("a table row whose voice has no clip: designed from the row when design is on, else the next rows", "[voices]") {
  Rig r;
  r.profile.fallbacks = {{"dwarf", "male", "MaleDwarf"}, {"dwarf", "", "MaleNord"}, {"", "male", "MaleDefault"}};
  auto c = r.pick({.name = "Barnabus", .race = "Dwarf", .gender = Gender::Male, .age = 60});
  REQUIRE(c.step == Step::RaceGender);
  REQUIRE_FALSE(c.voice);
  REQUIRE(c.pending_design == std::optional<std::string>("MaleDwarf"));
  REQUIRE(c.design_facts);
  REQUIRE(c.design_facts->race == "Dwarf");
  REQUIRE(c.design_facts->gender == Gender::Male);
  REQUIRE(c.design_facts->name.empty());  // a shared voice: never designed from whoever spoke first
  REQUIRE(c.design_facts->age == std::optional<int>(60));
  r.s.design_enabled = false;
  c = r.pick({.name = "Barnabus", .race = "Dwarf", .gender = Gender::Male});
  REQUIRE(c.step == Step::RaceGender);
  REQUIRE(c.voice->name == "MaleNord");  // the next matching row with a clip, as before
}

TEST_CASE("a missing default or narrator voice is designed when design is on", "[voices]") {
  FakeFileSystem fs;
  VoiceLibrary lib(fs);
  lib.rescan({P("D:/r/user/games/x/voices"), P("D:/r/user/games/x/voices/designed")});
  ResolverSettings s{"Narrator", "", "MaleDefault", "FemaleDefault", Gender::Male, true};
  auto f = choose_voice({.name = "Nobody", .gender = Gender::Female}, lib, {}, s);
  REQUIRE(f.step == Step::Default);
  REQUIRE(f.pending_design == std::optional<std::string>("FemaleDefault"));
  REQUIRE(f.design_facts->gender == Gender::Female);
  auto u = choose_voice({.name = "Nobody"}, lib, {}, s);
  REQUIRE(u.pending_design == std::optional<std::string>("MaleDefault"));  // unknown gender follows the setting
  auto n = choose_voice({.name = "Narrator", .is_narrator = true}, lib, {}, s);
  REQUIRE(n.step == Step::Narrator);
  REQUIRE(n.pending_design == std::optional<std::string>("Narrator"));
  REQUIRE(n.design_facts->is_narrator);
  s.design_enabled = false;
  REQUIRE(choose_voice({.name = "Nobody", .gender = Gender::Female}, lib, {}, s).step == Step::None);
}

TEST_CASE("the user's own clip always wins over designing", "[voices]") {
  FakeFileSystem fs;
  fs.seed(P("D:/r/user/games/x/voices/MaleDwarf.wav"), "x");
  VoiceLibrary lib(fs);
  lib.rescan({P("D:/r/user/games/x/voices"), P("D:/r/user/games/x/voices/designed")});
  ProfileVoices pv;
  pv.fallbacks = {{"dwarf", "male", "MaleDwarf"}};
  ResolverSettings s{"", "", "MaleDefault", "FemaleDefault", Gender::Male, true};
  auto c = choose_voice({.name = "B", .race = "Dwarf", .gender = Gender::Male}, lib, pv, s);
  REQUIRE(c.voice->name == "MaleDwarf");
  REQUIRE(c.voice->source == VoiceSource::User);
  REQUIRE_FALSE(c.pending_design);
}
