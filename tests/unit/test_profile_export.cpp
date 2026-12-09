// Writing a ProfileArchive: an export is the profile as the user sees it, never voices, settings, memories or secrets.
#include <catch2/catch_test_macros.hpp>

#include <fstream>
#include <map>
#include <sstream>

#include <nlohmann/json.hpp>

#include "core/characters/character_list.hpp"
#include "core/config/catalog.hpp"
#include "core/fs/fake_filesystem.hpp"
#include "core/games/profile_export.hpp"
#include "core/games/profile_registry.hpp"
#include "core/games/zip_io.hpp"
#include "test_support.hpp"

using namespace ulana;

namespace {
std::string repo_file(const std::string& rel) {
  std::ifstream in(std::filesystem::path(ULANA_SOURCE_DIR) / rel, std::ios::binary);
  std::stringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

const char* kCsv = "name,race,gender,bio\r\nAstarion,High Elf,Male,\"A vampire, pale\"\r\nGale,Human,Male,A wizard\r\n";

struct Rig {
  FakeFileSystem fs;
  FakeClock clock;
  Root root{P("D:/r"), P("D:/r/user")};
  Rig() {
    fs.set_write_policy(WritePolicy({P("D:/r/user")}, true));
    clock.set_local({2026, 11, 24, 18, 3, 11, 0});
    fs.seed(P("D:/r/games/generic/game.json"), repo_file("games/generic/game.json"));
    fs.seed(P("D:/r/games/bg3/game.json"), repo_file("games/bg3/game.json"));
    fs.seed(P("D:/r/games/bg3/characters.csv"), kCsv);
    fs.seed(P("D:/r/games/bg3/characters_csv_attribution.txt"), "\xEF\xBB\xBF" "Bios: mine\r\n");
    fs.seed(P("D:/r/games/bg3/lore.txt"), "The Sword Coast.\r\n");
    fs.seed(P("D:/r/games/bg3/prompts/main_group.txt"), "group prompt");
    fs.seed(P("D:/r/games/bg3/prompts/main_one_on_one.txt"), "one on one prompt");
    // BG3 ships no follow action: Skyrim's stands in, to test a user action replacing a profile one.
    fs.seed(P("D:/r/games/bg3/actions/follow.json"), repo_file("games/skyrim_se/actions/follow.json"));
    fs.seed(P("D:/r/games/bg3/actions/offended.json"), repo_file("games/bg3/actions/offended.json"));
    fs.seed(P("D:/r/games/bg3/voices/MaleDefault.wav"), "RIFF");
    fs.seed(P("D:/r/games/bg3/readme.html"), "<p>");
    // What ULANA keeps for the game, never exported as such.
    fs.seed(P("D:/r/user/games/bg3/config.ini"), "[Game]\n");
    fs.seed(P("D:/r/user/games/bg3/worlds/default/Astarion.json"), "{}");
    fs.seed(P("D:/r/user/games/bg3/voices/designed/Astarion.wav"), "RIFF");
    fs.seed(P("D:/r/user/secrets/openai.key"), "sk-secret");
  }
  GameProfile profile(const std::string& id) {
    auto reg = ProfileRegistry::load(fs, root.profiles_dir(), root.user_profiles_dir(), "windows", ulana_catalog(), {}, nullptr);
    REQUIRE(reg.find(id) != nullptr);
    return *reg.find(id);
  }
  std::map<std::string, std::string> archive(const std::string& id) {
    auto bytes = build_profile_archive(fs, clock, root, profile(id), "9.9.9");
    REQUIRE(bytes);
    return unzip(*bytes);
  }
  static std::map<std::string, std::string> unzip(const std::string& bytes) {
    zip::Reader r;
    REQUIRE(r.open(bytes));
    std::map<std::string, std::string> out;
    for (std::uint32_t i = 0; i < r.count(); ++i) {
      const auto info = r.info(i);
      REQUIRE(info.utf8_flag);
      REQUIRE_FALSE(info.is_directory);
      auto data = r.extract(i, 1 << 20);
      REQUIRE(data);
      out[info.raw_name] = *data;
    }
    return out;
  }
};
}  // namespace

TEST_CASE("an unchanged profile exports its files byte for byte, plus the manifest; nothing else", "[archive]") {
  Rig r;
  auto files = r.archive("bg3");
  std::vector<std::string> names;
  for (const auto& [n, d] : files) names.push_back(n);
  REQUIRE(names == std::vector<std::string>{"actions/follow.json", "actions/offended.json", "characters.csv",
                                            "characters_csv_attribution.txt", "game.json", "lore.txt",
                                            "prompts/main_group.txt", "prompts/main_one_on_one.txt", "ulana_profile.json"});
  REQUIRE(files["game.json"] == repo_file("games/bg3/game.json"));
  REQUIRE(files["characters.csv"] == kCsv);  // CRLF kept: a byte copy
  REQUIRE(files["characters_csv_attribution.txt"] == "\xEF\xBB\xBF" "Bios: mine\r\n");
  REQUIRE(files["lore.txt"] == "The Sword Coast.\r\n");
  const auto m = nlohmann::json::parse(files["ulana_profile.json"]);
  REQUIRE(m["kind"] == "ulana-game-profile");
  REQUIRE(m["format"] == 1);
  REQUIRE(m["ulana_version"] == "9.9.9");
  REQUIRE(m["id"] == "bg3");
  REQUIRE(m["display_name"] == "Baldur's Gate 3");
  REQUIRE(m["exported"].get<std::string>().ends_with("Z"));
}

TEST_CASE("the export merges the user's prompts, own characters, lore and actions", "[archive]") {
  Rig r;
  // Prompts: an edit of a profile part, and of a part only Generic has.
  r.fs.seed(P("D:/r/user/games/bg3/prompts/main_group.txt"), "my group prompt");
  r.fs.seed(P("D:/r/user/games/bg3/prompts/greeting.txt"), "my greeting");
  // Own characters: one replaces a profile row's non-empty fields, one is new (manual mode file).
  r.fs.seed(P("D:/r/user/games/bg3/character_overrides/manual.csv"),
            "name,race,gender,voice\nAstarion,,,AstarionVoice\nToto,Gnome,male,TotoVoice\n");
  // Lore: the user's lore.txt replaces the profile's, lore.d appended in name order.
  r.fs.seed(P("D:/r/user/games/bg3/lore.txt"), "\xEF\xBB\xBF" "My Faerun.\r\n");
  r.fs.seed(P("D:/r/user/games/bg3/lore.d/b.txt"), "Second.");
  r.fs.seed(P("D:/r/user/games/bg3/lore.d/a.txt"), "First.");
  // Actions: same file name replaces; a new file that redefines "follow" from a later-sorting... (see below).
  r.fs.seed(P("D:/r/user/games/bg3/actions/offended.json"), R"({"identifier": "offended", "name": "Mine", "key": "Offended"})");
  r.fs.seed(P("D:/r/user/games/bg3/actions/dance.json"), R"({"identifier": "dance", "name": "Dance", "key": "Dance"})");
  r.fs.seed(P("D:/r/user/games/bg3/actions/a_follow.json"), R"({"identifier": "follow", "name": "My follow", "key": "Follow"})");

  auto files = r.archive("bg3");
  REQUIRE(files["prompts/main_group.txt"] == "my group prompt");
  REQUIRE(files["prompts/main_one_on_one.txt"] == "one on one prompt");
  REQUIRE(files["prompts/greeting.txt"] == "my greeting");

  const auto rows = characters::rows_from_csv(files["characters.csv"]);
  REQUIRE(rows.size() == 3);
  REQUIRE(rows[0].name == "Astarion");
  REQUIRE(rows[0].voice == "AstarionVoice");
  REQUIRE(rows[0].bio == "A vampire, pale");  // the profile's fields kept where the override is empty
  REQUIRE(rows[0].race == "High Elf");
  REQUIRE(rows[2].name == "Toto");
  REQUIRE(rows[2].voice == "TotoVoice");
  REQUIRE(files["characters.csv"].starts_with("name,race,gender,bio,"));  // the profile's column order first

  REQUIRE(files["lore.txt"] == "My Faerun.\nFirst.\nSecond.\n");

  REQUIRE(files["actions/offended.json"].find("\"Mine\"") != std::string::npos);
  REQUIRE(files.contains("actions/dance.json"));
  // a_follow.json sorts before follow.json, which also defines "follow": renamed so it still wins.
  REQUIRE_FALSE(files.contains("actions/a_follow.json"));
  REQUIRE(files.contains("actions/zz_a_follow.json"));
  REQUIRE(files["actions/follow.json"] == repo_file("games/skyrim_se/actions/follow.json"));
  // The user's files are not changed.
  REQUIRE(*r.fs.read_text(P("D:/r/user/games/bg3/actions/a_follow.json")) ==
          R"({"identifier": "follow", "name": "My follow", "key": "Follow"})");
}

TEST_CASE("the profile's own character_overrides are folded into characters.csv", "[archive]") {
  Rig r;
  r.fs.seed(P("D:/r/games/bg3/character_overrides/fix.json"), R"({"name": "Gale", "voice": "FromTheProfile"})");
  auto files = r.archive("bg3");
  REQUIRE_FALSE(files.contains("character_overrides/fix.json"));
  const auto rows = characters::rows_from_csv(files["characters.csv"]);
  REQUIRE(rows.size() == 2);
  REQUIRE(rows[1].voice == "FromTheProfile");
}

TEST_CASE("never in an archive: voices, audio, settings, memories, secrets, other files", "[archive]") {
  Rig r;
  r.fs.seed(P("D:/r/user/games/bg3/lore.d/a.txt"), "x");
  auto files = r.archive("bg3");
  for (const auto& [name, data] : files) {
    INFO(name);
    REQUIRE(name.find("voices") == std::string::npos);
    REQUIRE_FALSE(name.ends_with(".wav"));
    REQUIRE(name.find("config.ini") == std::string::npos);
    REQUIRE(name.find("worlds") == std::string::npos);
    REQUIRE(name.find("secrets") == std::string::npos);
    REQUIRE(name.find("lore.d") == std::string::npos);
    REQUIRE(name.find("readme") == std::string::npos);
    REQUIRE(data.find("sk-secret") == std::string::npos);
  }
}

TEST_CASE("a game made in ULANA with only own characters exports them as characters.csv", "[archive]") {
  Rig r;
  std::string g = repo_file("games/generic/game.json");
  g.replace(g.find("\"generic\""), 9, "\"mine\"");
  r.fs.seed(P("D:/r/user/profiles/mine/game.json"), g);
  r.fs.seed(P("D:/r/user/games/mine/character_overrides/manual.csv"), "name,race,gender,voice\nToto,Gnome,male,\n");
  auto files = r.archive("mine");
  REQUIRE(files.contains("characters.csv"));
  REQUIRE(characters::rows_from_csv(files["characters.csv"]).at(0).name == "Toto");
  REQUIRE_FALSE(files.contains("lore.txt"));  // Generic's fallbacks are never exported
  REQUIRE_FALSE(files.contains("prompts/main_group.txt"));
}

TEST_CASE("export writes user/exports/<id>_<date>_<time>.zip and never overwrites an earlier one", "[archive]") {
  Rig r;
  const auto p = r.profile("bg3");
  auto a = export_profile(r.fs, r.clock, r.root, p, "1");
  REQUIRE(a);
  REQUIRE(*a == P("D:/r/user/exports/bg3_2026-11-24_18-03-11.zip"));
  auto b = export_profile(r.fs, r.clock, r.root, p, "1");
  REQUIRE(*b == P("D:/r/user/exports/bg3_2026-11-24_18-03-11_2.zip"));
  REQUIRE(*export_profile(r.fs, r.clock, r.root, p, "1") == P("D:/r/user/exports/bg3_2026-11-24_18-03-11_3.zip"));
  // A second later: a new name.
  r.clock.advance(std::chrono::seconds(1));
  REQUIRE(*export_profile(r.fs, r.clock, r.root, p, "1") == P("D:/r/user/exports/bg3_2026-11-24_18-03-12.zip"));
  // The written file is the archive.
  auto files = Rig::unzip(*r.fs.read_bytes(*a));
  REQUIRE(files.contains("game.json"));
}

TEST_CASE("a write failure leaves no export behind", "[archive]") {
  Rig r;
  r.fs.make_read_only(P("D:/r/user/exports"));
  auto a = export_profile(r.fs, r.clock, r.root, r.profile("bg3"), "1");
  REQUIRE_FALSE(a);
  REQUIRE(a.error().starts_with("Could not write the file"));
  REQUIRE_FALSE(r.fs.exists(P("D:/r/user/exports/bg3_2026-11-24_18-03-11.zip")));
}

// Export of the real shipped profiles is fast; the archives are written to the test folder for
// tools/profiles/check_profile_archive.ps1 (run with "[.perf]").
#include <chrono>

TEST_CASE("export of the shipped profiles takes well under 3 s", "[.perf]") {
  for (const char* game : {"generic", "bg3", "skyrim_se"}) {
    Rig r;
    const auto src = std::filesystem::path(ULANA_SOURCE_DIR) / "games" / game;
    for (const auto& e : std::filesystem::recursive_directory_iterator(src)) {
      if (!e.is_regular_file()) continue;
      std::ifstream in(e.path(), std::ios::binary);
      std::stringstream ss;
      ss << in.rdbuf();
      r.fs.seed(P("D:/r/games") / game / e.path().lexically_relative(src), ss.str());
    }
    const auto t0 = std::chrono::steady_clock::now();
    auto bytes = build_profile_archive(r.fs, r.clock, r.root, r.profile(game), "test");
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
    REQUIRE(bytes);
    INFO(game << ": " << ms << " ms, " << bytes->size() << " bytes");
    CHECK(ms < 3000);
    WARN(game << ": " << ms << " ms, " << bytes->size() << " bytes");
    std::ofstream(std::string(game) + "_export_test.zip", std::ios::binary) << *bytes;
  }
}

TEST_CASE("every overlay setting goes into game.json default_settings", "[archive]") {
  Rig r;
  r.fs.seed(P("D:/r/user/games/bg3/config.ini"),
            "[Overlay]\nsubtitles_anchor = top_center\nsubtitles_offset_x = 3.5\nsubtitles_offset_y = -12\n"
            "history_anchor = bottom_left\nfont_size = 30\noverlay_theme = light\nsubtitles_enabled = false\n"
            "history_scale = 1.5\nhistory_lines = 20\nnot_a_setting = 1\nmic_indicator_scale = huge\n[Game]\n");
  auto files = r.archive("bg3");
  const auto g = nlohmann::json::parse(files["game.json"]);
  const auto& ov = g["default_settings"]["Overlay"];
  REQUIRE(ov["subtitles_anchor"] == "top_center");
  REQUIRE(ov["subtitles_offset_x"] == 3.5);
  REQUIRE(ov["subtitles_offset_y"] == -12.0);
  REQUIRE(ov["history_anchor"] == "bottom_left");
  REQUIRE(ov["font_size"] == 30);
  REQUIRE(ov["overlay_theme"] == "light");
  REQUIRE(ov["subtitles_enabled"] == false);
  REQUIRE(ov["history_scale"] == 1.5);
  REQUIRE(ov["history_lines"] == 20);
  REQUIRE_FALSE(ov.contains("not_a_setting"));        // unknown: left out
  REQUIRE_FALSE(ov.contains("mic_indicator_scale"));  // invalid: left out
  REQUIRE(g["id"] == "bg3");

  // The exported game.json loads, and its defaults carry the placement.
  r.fs.seed(P("D:/r/user/profiles/bg3/game.json"), files["game.json"]);
  const GameProfile p = r.profile("bg3");
  REQUIRE(p.default_settings.at("subtitles_anchor") == "top_center");
  REQUIRE(p.default_settings.at("subtitles_offset_x") == "3.5");
  REQUIRE(p.default_settings.at("history_anchor") == "bottom_left");
  REQUIRE(p.default_settings.at("subtitles_enabled") == "false");
  REQUIRE(p.default_settings.at("font_size") == "30");
}
