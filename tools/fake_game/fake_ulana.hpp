// Fake ULANA: ULANA's protocol side without ULANA, for mod authors. Built on the real GameLink
// (same validation, handshake, liveness and results) with a fake conversation: adding characters starts a
// conversation and one NPC greets; removing the last one or ending stops it. Every message is printed and checked
// against the schemas (PASS / FAIL per message from the mod).
#pragma once

#include <filesystem>
#include <optional>
#include <string>

namespace ulana::fake_game {

struct FakeUlanaOptions {
  int port = 0;                                      // 0: the range 47613..47617
  std::optional<std::filesystem::path> file_folder;  // file bridge instead of WebSocket (<folder>/ulana)
  std::filesystem::path schemas;                     // protocol/schemas
  int seconds = 0;                                   // 0: until the mod says goodbye (or Ctrl+C)
  bool until_goodbye = true;
  bool verbose = true;
  bool pause = false;  // kill runs: pause the game and block its keys as soon as it is connected
};

// Returns the process exit code: 0 when a mod connected and every message from it was valid.
int run_fake_ulana(const FakeUlanaOptions& o);

}  // namespace ulana::fake_game
