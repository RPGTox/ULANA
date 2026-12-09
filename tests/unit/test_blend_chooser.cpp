// BlendChooser. Golden values
// in tests/data/blend_golden.json must be identical on Windows (libc++) and Linux (libstdc++).
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cstdio>
#include <fstream>
#include <sstream>

#include <nlohmann/json.hpp>

#include "core/tts/blend_chooser.hpp"

using namespace ulana;
using Catch::Matchers::WithinAbs;

namespace {
std::vector<KokoroPreset> presets() {
  std::vector<KokoroPreset> out;
  for (const char* id : {"af_alloy", "af_aoede", "af_bella", "af_heart", "af_jessica", "af_kore", "af_nicole", "af_nova",
                         "af_river", "af_sarah", "af_sky", "am_adam", "am_echo", "am_eric", "am_fenrir", "am_liam",
                         "am_michael", "am_onyx", "am_puck", "am_santa", "bf_alice", "bf_emma", "bf_isabella", "bf_lily",
                         "bm_daniel", "bm_fable", "bm_george", "bm_lewis", "ef_dora", "em_alex", "em_santa", "ff_siwis",
                         "hf_alpha", "hf_beta", "hm_omega", "hm_psi", "if_sara", "im_nicola", "jf_alpha", "jf_gongitsune",
                         "jf_nezumi", "jf_tebukuro", "jm_kumo", "pf_dora", "pm_alex", "pm_santa", "zf_xiaobei", "zf_xiaoni",
                         "zf_xiaoxiao", "zf_xiaoyi", "zm_yunjian", "zm_yunxi", "zm_yunxia", "zm_yunyang"})
    out.push_back(preset_from_id(id));
  return out;
}
double sum(const BlendSpec& b) {
  double s = 0;
  for (const auto& p : b.presets) s += p.weight;
  return s;
}
std::string describe(const BlendSpec& b) {
  std::string s = b.language + ":";
  for (const auto& p : b.presets) {
    char buf[64];
    std::snprintf(buf, sizeof buf, "%s=%.3f,", p.preset.c_str(), p.weight);
    s += buf;
  }
  for (const auto& f : b.fallbacks_used) s += "|" + f;
  return s;
}
struct Case {
  const char* name;
  Gender gender;
  const char* lang;
};
const Case kGolden[] = {{"FemaleElfHaughty", Gender::Female, "en"}, {"MaleNordGruff", Gender::Male, "en"},
                        {"Narrator", Gender::Unknown, "en"},      {"MaleDefault", Gender::Male, "fr"},
                        {"FemaleOrc", Gender::Female, "de"},      {"Gale", Gender::Male, "it"}};
}  // namespace

TEST_CASE("blends have 2-3 presets with weights summing to 1") {
  for (const auto& c : kGolden) {
    INFO(c.name);
    auto b = choose_blend(c.name, {.gender = c.gender}, c.lang, presets(), {});
    REQUIRE(b.presets.size() >= 2);
    REQUIRE(b.presets.size() <= 3);
    REQUIRE_THAT(sum(b), WithinAbs(1.0, 0.002));
    for (const auto& p : b.presets) REQUIRE(p.weight > 0);
  }
}

TEST_CASE("same name -> same blend; different names -> different blends") {
  const auto a = choose_blend("FemaleElfHaughty", {.gender = Gender::Female}, "en", presets(), {});
  const auto again = choose_blend("femaleelfhaughty ", {.gender = Gender::Female}, "en", presets(), {});
  REQUIRE(describe(a) == describe(again));  // folded: case and spaces do not matter
  const auto other = choose_blend("FemaleElfKind", {.gender = Gender::Female}, "en", presets(), {});
  REQUIRE(describe(a) != describe(other));
}

TEST_CASE("presets match the gender and the language") {
  auto f = choose_blend("Anyone", {.gender = Gender::Female}, "en", presets(), {});
  for (const auto& p : f.presets) REQUIRE((p.preset[0] == 'a' || p.preset[0] == 'b'));
  for (const auto& p : f.presets) REQUIRE(p.preset[1] == 'f');
  // The gender is taken from the voice name when the data does not give it.
  auto m = choose_blend("MaleGuardTired", {}, "en", presets(), {});
  for (const auto& p : m.presets) REQUIRE(p.preset[1] == 'm');
}

TEST_CASE("German / Dutch: English presets, recorded; French male: other gender, recorded") {
  auto de = choose_blend("FemaleOrc", {.gender = Gender::Female}, "de", presets(), {});
  REQUIRE(de.language == "en");
  REQUIRE(de.fallbacks_used == std::vector<std::string>{"english_presets"});
  auto fr = choose_blend("MaleDefault", {.gender = Gender::Male}, "fr", presets(), {});
  REQUIRE(fr.language == "fr");
  REQUIRE(fr.presets.front().preset == "ff_siwis");
  REQUIRE(std::find(fr.fallbacks_used.begin(), fr.fallbacks_used.end(), "other_gender") != fr.fallbacks_used.end());
}

TEST_CASE("profile preferences come first") {
  ProfileVoices pv;
  pv.kokoro_by_race["orc"] = {"am_onyx", "am_fenrir", "zz_missing"};
  auto b = choose_blend("MaleOrcWarlord", {.race = "Orc", .gender = Gender::Male}, "en", presets(), pv);
  REQUIRE((b.presets.front().preset == "am_onyx" || b.presets.front().preset == "am_fenrir"));
  pv.kokoro_by_voice_hint["maleoldgrumpy"] = {"bm_george"};  // then the game mod's voice hint
  auto h = choose_blend("Grumpy", {.gender = Gender::Male, .voice_hint = "MaleOldGrumpy"}, "en", presets(), pv);
  REQUIRE(h.presets.front().preset == "bm_george");
}

TEST_CASE("golden blends (identical on every platform)") {
  std::ifstream f(std::string(ULANA_TEST_DATA_DIR) + "/blend_golden.json");
  REQUIRE(f.good());
  std::stringstream ss;
  ss << f.rdbuf();
  const auto golden = nlohmann::json::parse(ss.str());
  for (const auto& c : kGolden) {
    INFO(c.name << " " << c.lang);
    const std::string got = describe(choose_blend(c.name, {.gender = c.gender}, c.lang, presets(), {}));
    const std::string key = std::string(c.name) + "/" + c.lang;
    REQUIRE(golden.contains(key));
    REQUIRE(got == golden[key].get<std::string>());
  }
}

// Writes the golden file (run once, by hand, when the algorithm changes on purpose):
//   ulana_tests.exe "[.write-golden]"
TEST_CASE("write blend golden values", "[.write-golden]") {
  nlohmann::json j = nlohmann::json::object();
  for (const auto& c : kGolden)
    j[std::string(c.name) + "/" + c.lang] = describe(choose_blend(c.name, {.gender = c.gender}, c.lang, presets(), {}));
  std::ofstream(std::string(ULANA_TEST_DATA_DIR) + "/blend_golden.json") << j.dump(2) << "\n";
}
