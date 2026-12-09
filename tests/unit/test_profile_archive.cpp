// ArchiveInspection: what ULANA reads from a valid shared archive before anything is written - files to install,
// skipped files, counts, attribution, transport folders, conflict, id.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>

#include "archive_test_support.hpp"

using namespace ulana;
using namespace archive_test;

namespace {
bool has_file(const ArchiveInspection& in, const std::string& rel) {
  return std::any_of(in.files.begin(), in.files.end(), [&](const auto& f) { return f.rel == rel; });
}
std::string skipped_why(const ArchiveInspection& in, const std::string& entry) {
  for (const auto& s : in.skipped)
    if (s.entry == entry) return s.why;
  return "(not skipped)";
}
}  // namespace

TEST_CASE("a valid archive: files, counts, attribution, transport folders, conflict with the shipped game", "[archive]") {
  Rig r;
  const auto before = r.snapshot();
  auto in = r.inspect(make_zip(bg3_entries()));
  REQUIRE(in.ok());
  REQUIRE(in.root_prefix.empty());
  REQUIRE(in.files.size() == 6);
  for (const char* f : {"game.json", "characters.csv", "characters_csv_attribution.txt", "lore.txt", "prompts/main_group.txt",
                        "actions/follow.json"})
    REQUIRE(has_file(in, f));
  REQUIRE(in.characters == 2);
  REQUIRE(in.prompts == 1);
  REQUIRE(in.actions == 1);
  REQUIRE(in.attribution == "Bios written by me.\nShare freely.");
  REQUIRE(in.transport_folders.size() == 1);
  REQUIRE(to_utf8(in.transport_folders[0]).find("Script Extender") != std::string::npos);
  REQUIRE(in.display_name == "Baldur's Gate 3");
  REQUIRE(in.target_id == "bg3");
  REQUIRE(in.conflict == ProfileConflict::ReplacesShipped);
  REQUIRE(in.profile);
  REQUIRE_FALSE(in.manifest);  // hand-made: no manifest, accepted
  REQUIRE(r.snapshot() == before);  // nothing written
}

TEST_CASE("an archive of a zipped folder: the top-level folder is stripped", "[archive]") {
  Rig r;
  auto entries = bg3_entries("bg3/");
  entries.push_back({"bg3/", ""});  // a folder entry, ignored
  auto in = r.inspect(make_zip(entries));
  REQUIRE(in.ok());
  REQUIRE(in.root_prefix == "bg3/");
  REQUIRE(has_file(in, "prompts/main_group.txt"));
  REQUIRE(in.files.size() == 6);
}

TEST_CASE("voices, audio and other files are skipped and named; character_overrides accepted", "[archive]") {
  Rig r;
  auto entries = bg3_entries();
  entries.push_back({"voices/Astarion.wav", "RIFF"});
  entries.push_back({"voices/README.md", "voices"});
  entries.push_back({"Astarion.ogg", "OggS"});
  entries.push_back({"readme.html", "<p>"});
  entries.push_back({"prompts/deep/x.txt", "nested"});
  entries.push_back({"ULANA.exe", "MZ"});
  entries.push_back({"character_overrides/fix.json", R"({"name":"Gale"})"});
  entries.push_back({"character_overrides/more.csv", "name\nToto\n"});
  auto in = r.inspect(make_zip(entries));
  REQUIRE(in.ok());
  REQUIRE(skipped_why(in, "voices/Astarion.wav") == "voices are not imported");
  REQUIRE(skipped_why(in, "voices/README.md") == "voices are not imported");
  REQUIRE(skipped_why(in, "Astarion.ogg") == "voices are not imported");
  REQUIRE(skipped_why(in, "readme.html") == "not a profile file");
  REQUIRE(skipped_why(in, "prompts/deep/x.txt") == "not a profile file");
  REQUIRE(skipped_why(in, "ULANA.exe") == "not a profile file");
  REQUIRE(has_file(in, "character_overrides/fix.json"));
  REQUIRE(has_file(in, "character_overrides/more.csv"));
}

TEST_CASE("the manifest: ULANA's is read; a newer format or another kind is refused", "[archive]") {
  Rig r;
  auto entries = bg3_entries();
  entries.push_back({"ulana_profile.json", R"({"kind":"ulana-game-profile","format":1,"id":"bg3"})"});
  auto in = r.inspect(make_zip(entries));
  REQUIRE(in.ok());
  REQUIRE(in.manifest);
  REQUIRE_FALSE(has_file(in, "ulana_profile.json"));  // read, not installed
  entries.back().data = R"({"kind":"ulana-game-profile","format":2})";
  REQUIRE(r.inspect(make_zip(entries)).refusal == "This game was made by a newer ULANA; update ULANA to import it.");
  entries.back().data = R"({"kind":"something-else","format":1})";
  REQUIRE(r.inspect(make_zip(entries)).refusal == "This file is not a ULANA game profile.");
}

TEST_CASE("the id: kept when valid, derived from the name otherwise; conflicts with the user's games", "[archive]") {
  Rig r;
  // A new game.
  auto in = r.inspect(make_zip({{"game.json", game_json_with("the_witcher_3", "The Witcher 3")}}));
  REQUIRE(in.ok());
  REQUIRE(in.target_id == "the_witcher_3");
  REQUIRE(in.conflict == ProfileConflict::None);
  // Not a folder id: derived from the display name.
  in = r.inspect(make_zip({{"game.json", game_json_with("The Witcher 3!", "The Witcher 3")}}));
  REQUIRE(in.ok());
  REQUIRE(in.original_id == "The Witcher 3!");
  REQUIRE(in.target_id == "the_witcher_3");
  // The user's own game with that id.
  r.fs.seed(P("D:/ulana/user/profiles/the_witcher_3/game.json"), game_json_with("the_witcher_3", "My Witcher"));
  in = r.inspect(make_zip({{"game.json", game_json_with("the_witcher_3", "The Witcher 3")}}));
  REQUIRE(in.conflict == ProfileConflict::ReplacesOwn);
  REQUIRE(in.conflict_name == "My Witcher");
  // An import that already replaced the shipped bg3: a new bg3 replaces it again (shipped case).
  r.fs.seed(P("D:/ulana/user/profiles/bg3/game.json"), repo_file("games/bg3/game.json"));
  REQUIRE(r.inspect(make_zip(bg3_entries())).conflict == ProfileConflict::ReplacesShipped);
}

TEST_CASE("an invalid game.json is refused with the profile loader's reason", "[archive]") {
  Rig r;
  REQUIRE(r.inspect(make_zip({{"game.json", "{\"format\": 1}"}})).refusal.starts_with("game.json: "));
  REQUIRE(r.inspect(make_zip({{"game.json", "[1,2]"}})).refusal.starts_with("game.json: "));
  REQUIRE(r.inspect(make_zip({{"game.json", "{ not json"}})).refusal.starts_with("game.json: "));
}

TEST_CASE("profile_file_path maps only the profile layout", "[archive]") {
  REQUIRE(*profile_file_path("Game.json") == "game.json");
  REQUIRE(*profile_file_path("prompts/main_group.txt") == "prompts/main_group.txt");
  REQUIRE(*profile_file_path("Prompts/main_group.txt") == "prompts/main_group.txt");
  REQUIRE(*profile_file_path("actions/follow.json") == "actions/follow.json");
  REQUIRE_FALSE(profile_file_path("actions/follow.txt"));
  REQUIRE_FALSE(profile_file_path("prompts/a/b.txt"));
  REQUIRE_FALSE(profile_file_path("voices/a.wav"));
  REQUIRE_FALSE(profile_file_path("config.ini"));
  REQUIRE_FALSE(profile_file_path("lore.d/a.txt"));
}
