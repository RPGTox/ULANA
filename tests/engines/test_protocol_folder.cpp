// The real ReadDirectoryChangesW watcher reports a new file; a folder that cannot be
// watched gives no watcher (the file bridge then polls every 100 ms).
#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <thread>

#include "platform/win32/folder_watcher.hpp"

using namespace ulana;

TEST_CASE("the folder watcher reports a new file", "[protocol]") {
  const auto dir = std::filesystem::temp_directory_path() / "ulana_folder_watch_test";
  std::filesystem::remove_all(dir);
  std::filesystem::create_directories(dir);
  std::atomic<int> changes{0};
  auto w = win32::make_folder_watcher(dir, [&] { ++changes; });
  REQUIRE(w);
  std::this_thread::sleep_for(std::chrono::milliseconds(50));
  { std::ofstream(dir / "s1_000001.json") << "[]"; }
  for (int i = 0; i < 200 && changes.load() == 0; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
  REQUIRE(changes.load() > 0);
  w->stop();
  std::filesystem::remove_all(dir);
}

TEST_CASE("a missing folder cannot be watched: no watcher (polling)", "[protocol]") {
  const auto dir = std::filesystem::temp_directory_path() / "ulana_folder_watch_missing" / "nope";
  std::filesystem::remove_all(dir.parent_path());
  REQUIRE_FALSE(win32::make_folder_watcher(dir, [] {}));
}
