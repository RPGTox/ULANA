// Writes the crafted bad archives of tests/data/profile_archives/bad/ that a tester
// imports by hand. Run on demand: ulana_tests.exe "[.make]". Each must be refused with the message listed
// in that folder's README.md; the test below checks it too, so the files and the README stay in step.
#include <catch2/catch_test_macros.hpp>

#include <fstream>

#include "archive_test_support.hpp"

using namespace ulana;
using namespace archive_test;

namespace {
struct Bad {
  const char* file;
  std::string bytes;
  const char* message_start;
};

std::vector<Bad> bad_archives() {
  std::vector<Bad> out;
  {
    std::string z = make_zip(bg3_entries());
    std::string traversal = "qqqqqqqqqqqqqqqqqqqqqq";
    auto e = bg3_entries();
    e.push_back({traversal, "owned"});
    z = make_zip(e);
    rename_entry(z, traversal, "../../../../evil.txt__");
    out.push_back({"path_traversal.zip", z, "This archive contains an unsafe path: "});
  }
  {
    auto e = bg3_entries();
    e.push_back({"prompts/link.txt", "C:/Windows/win.ini"});
    std::string z = make_zip(e);
    make_symlink(z, "prompts/link.txt");
    out.push_back({"symlink.zip", z, "This archive contains a link: "});
  }
  {
    auto e = bg3_entries();
    e.push_back({"bomb.bin", std::string(4096, 'A')});
    std::string z = make_zip(e);
    declare_size(z, "bomb.bin", 0xFFFFFF00u);
    out.push_back({"zip_bomb.zip", z, "This archive is too big once unpacked"});
  }
  {
    auto e = bg3_entries();
    e.push_back({"second/game.json", repo_file("games/generic/game.json")});
    out.push_back({"two_games.zip", make_zip(e), "This archive contains more than one game."});
  }
  out.push_back({"not_a_zip.zip", "This is a text file renamed to .zip.\n", "This file is not a game profile archive"});
  {
    auto e = bg3_entries();
    e.push_back({"ulana_profile.json", R"({"kind":"ulana-game-profile","format":99})"});
    out.push_back({"newer_format.zip", make_zip(e), "This game was made by a newer ULANA"});
  }
  {
    std::string g = game_json_with("system_writer", "System Writer");
    g.insert(g.rfind('}'), ",\n  \"transport_folders\": { \"windows\": [\"${WINDIR}/System32\"] }\n");
    out.push_back({"writes_in_windows.zip", make_zip({{"game.json", g}}), "This game asks to write in "});
  }
  return out;
}

std::filesystem::path bad_dir() { return std::filesystem::path(ULANA_TEST_DATA_DIR) / "profile_archives" / "bad"; }
}  // namespace

TEST_CASE("write the crafted bad archives", "[.make]") {
  std::filesystem::create_directories(bad_dir());
  for (const auto& b : bad_archives()) std::ofstream(bad_dir() / b.file, std::ios::binary) << b.bytes;
}

TEST_CASE("the committed bad archives are refused with their message", "[archive]") {
  for (const auto& b : bad_archives()) {
    INFO(b.file);
#ifndef _WIN32
    // A Windows OS folder is only one on Windows; the Linux refusal is checked in test_profile_archive_refusals.cpp.
    if (b.file == "writes_in_windows.zip") continue;
#endif
    Rig r;
    r.denied = {P("C:/Windows")};
    std::ifstream in(bad_dir() / b.file, std::ios::binary);
    REQUIRE(in.good());
    std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    const auto before = r.snapshot();
    REQUIRE(r.inspect(bytes).refusal.starts_with(b.message_start));
    REQUIRE(r.snapshot() == before);
  }
}
