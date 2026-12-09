// An unsafe or invalid archive is refused whole, with its message, and nothing at all is written.
#include <catch2/catch_test_macros.hpp>

#include "archive_test_support.hpp"

using namespace ulana;
using namespace archive_test;

namespace {
// Inspects and tries to install; returns the refusal; checks that no file was written.
std::string refused(Rig& r, const std::string& zip, ArchiveLimits limits = {}) {
  const auto before = r.snapshot();
  auto in = r.inspect(zip, limits);
  if (in.ok()) {
    auto res = install_profile_archive(r.fs, r.root, r.registry(), zip, in, ImportChoice::Confirm, limits);
    REQUIRE_FALSE(res);
  }
  REQUIRE(r.snapshot() == before);
  return in.refusal;
}

std::string with(const std::string& name, const std::string& data = "x") {
  auto e = bg3_entries();
  e.push_back({name, data});
  return make_zip(e);
}
}  // namespace

TEST_CASE("not a zip, empty, or no / two games", "[archive]") {
  Rig r;
  REQUIRE(refused(r, "") == "This file is not a game profile archive (not a readable .zip).");
  REQUIRE(refused(r, "PK\x03\x04 not really") == "This file is not a game profile archive (not a readable .zip).");
  REQUIRE(refused(r, std::string(5000, 'x')) == "This file is not a game profile archive (not a readable .zip).");
  REQUIRE(refused(r, make_zip({{"lore.txt", "x"}})) == "No game.json in this archive.");
  auto two = bg3_entries();
  two.push_back({"other/game.json", "{}"});
  REQUIRE(refused(r, make_zip(two)) == "This archive contains more than one game.");
  REQUIRE(refused(r, make_zip({{"a/game.json", "{}"}, {"b/game.json", "{}"}})) == "This archive contains more than one game.");
}

TEST_CASE("unsafe paths refuse the whole archive", "[archive]") {
  for (const char* bad : {"C:/x.txt", "/etc/passwd", "a/../b.txt", "../game.json", "a//b.txt", "prompts\\..\\..\\x.txt",
                          "prompts/./x.txt", "con.txt", "prompts/nul", "x.txt:stream", "prompts/x.txt.", "prompts/x.txt "}) {
    INFO(bad);
    Rig r;
    const std::string name = bad;
    const std::string placeholder(name.size(), 'q');  // the writer refuses some of these names: patched in after
    std::string z = with(placeholder);
    rename_entry(z, placeholder, name);
    REQUIRE(refused(r, z) == "This archive contains an unsafe path: " + name + ".");
  }
}

TEST_CASE("links and encrypted entries refuse the whole archive", "[archive]") {
  Rig r;
  std::string z = with("prompts/link.txt", "/etc/passwd");
  make_symlink(z, "prompts/link.txt");
  REQUIRE(refused(r, z) == "This archive contains a link: prompts/link.txt.");
  z = with("prompts/secret.txt", "hidden");
  make_encrypted(z, "prompts/secret.txt");
  REQUIRE(refused(r, z) == "This archive is password-protected.");
}

TEST_CASE("the same name twice, once case-folded", "[archive]") {
  Rig r;
  REQUIRE(refused(r, with("Prompts/Main_Group.txt")) == "This archive contains Prompts/Main_Group.txt twice.");
}

TEST_CASE("size limits: entries, total, one file", "[archive]") {
  Rig r;
  auto many = bg3_entries();
  for (int i = 0; i < 2001; ++i) many.push_back({"junk/" + std::to_string(i) + ".txt", ""});
  REQUIRE(refused(r, make_zip(many)) == "This archive has too many files (2007, at most 2000).");
  // A declared total above 50 MB (the data is tiny: a lie, refused before anything is decompressed).
  std::string z = with("junk.bin", std::string(1000, 'a'));  // deflated (a stored entry must declare its real size)
  declare_size(z, "junk.bin", 51u << 20);
  REQUIRE(refused(r, z) == "This archive is too big once unpacked (52 MB, at most 50 MB).");
  // One profile file above 8 MB.
  z = make_zip(bg3_entries());
  declare_size(z, "lore.txt", 9u << 20);
  REQUIRE(refused(r, z) == "lore.txt is too big for a profile file.");
  // Smaller limits for the test of a real oversize file.
  REQUIRE(refused(r, with("prompts/big.txt", std::string(30000, 'a')), ArchiveLimits{2000, 50ull << 20, 20000}) ==
          "prompts/big.txt is too big for a profile file.");
}

TEST_CASE("lying sizes and broken CRC: damaged", "[archive]") {
  Rig r;
  std::string z = make_zip(bg3_entries());
  declare_size(z, "lore.txt", 3);  // the data is longer than declared: it cannot be written past the declared size
  REQUIRE(refused(r, z) == "This archive is damaged (lore.txt).");
  z = make_zip(bg3_entries());
  declare_size(z, "lore.txt", 4000);  // shorter than declared
  REQUIRE(refused(r, z) == "This archive is damaged (lore.txt).");
  z = make_zip(bg3_entries());
  break_crc(z, "lore.txt");
  REQUIRE(refused(r, z) == "This archive is damaged (lore.txt).");
}

TEST_CASE("a damaged skipped file does not matter; it is never decompressed", "[archive]") {
  Rig r;
  std::string z = with("voices/a.wav", "RIFF....");
  break_crc(z, "voices/a.wav");
  REQUIRE(r.inspect(z).ok());
}

// Names written by old tools without the UTF-8 flag.
TEST_CASE("names: UTF-8 flag, valid UTF-8 without it, CP437 otherwise", "[archive]") {
  Rig r;
  const std::string utf8 = "prompts/\xC3\x89lodie.txt";  // Élodie
  std::string z = with(utf8, "e");
  auto in = r.inspect(z);
  REQUIRE(in.ok());
  REQUIRE(std::any_of(in.files.begin(), in.files.end(), [&](const auto& f) { return f.rel == utf8; }));
  clear_utf8_flag(z, utf8);
  in = r.inspect(z);
  REQUIRE(std::any_of(in.files.begin(), in.files.end(), [&](const auto& f) { return f.rel == utf8; }));
  // CP437 0x90 = É.
  z = with("prompts/\x90lodie.txt", "e");
  clear_utf8_flag(z, "prompts/\x90lodie.txt");
  in = r.inspect(z);
  REQUIRE(in.ok());
  REQUIRE(std::any_of(in.files.begin(), in.files.end(), [&](const auto& f) { return f.rel == utf8; }));
  REQUIRE(zip::valid_utf8(utf8));
  REQUIRE_FALSE(zip::valid_utf8("\x90lodie"));
  REQUIRE_FALSE(zip::valid_utf8("\xC0\x80"));  // overlong
}

// Where a game may ask ULANA to write.
// The folders are checked with the host's path rules, so each host gets its own platform's folders.
TEST_CASE("transport folders: a root, ULANA's folders or an OS folder are refused; others listed", "[archive]") {
#ifdef _WIN32
  const std::string platform = "windows";
  const std::vector<std::string> bad_folders{"C:/", "D:/ulana/user/games", "D:/ulana", "D:/", "C:/Windows/System32",
                                             "C:/Program Files/Game", "${WINDIR}/Temp"};
  const std::string good_folder = "${LOCALAPPDATA}/Modded/Bridge";
  const auto good_path = P("C:/Users/me/AppData/Local/Modded/Bridge");
#else
  const std::string platform = "linux";
  const std::vector<std::string> bad_folders{"/", ts("D:/ulana/user/games"), ts("D:/ulana"), ts("D:/"),
                                             ts("C:/Windows/System32"), ts("C:/Program Files/Game")};
  const std::string good_folder = "/home/me/.local/share/Modded/Bridge";
  const auto good_path = P(good_folder);
#endif
  auto game = [&](const std::string& folder) {
    std::string g = game_json_with("modded", "Modded");
    const auto at = g.rfind('}');
    g.insert(at, ",\n  \"transport_folders\": { \"" + platform + "\": [\"" + folder + "\"] }\n");
    return make_zip({{"game.json", g}});
  };
  for (const auto& bad : bad_folders) {
    INFO(bad);
    Rig r;
    r.platform = platform;
    const std::string msg = refused(r, game(bad));
    REQUIRE(msg.starts_with("This game asks to write in "));
    REQUIRE(msg.ends_with(", which ULANA never allows."));
  }
  Rig r;
  r.platform = platform;
  auto in = r.inspect(game(good_folder));
  REQUIRE(in.ok());
  REQUIRE(in.transport_folders.size() == 1);
  REQUIRE(in.transport_folders[0] == good_path.lexically_normal());
}
