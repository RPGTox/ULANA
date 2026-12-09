// Test helper: a PromptParts over a fake filesystem holding the shipped generic parts.
#pragma once

#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <stdexcept>

#include "core/fs/fake_filesystem.hpp"
#include "core/prompts/prompt_parts.hpp"
#include "test_support.hpp"

namespace ulana::test {

struct ShippedParts {
  FakeFileSystem fs;
  std::unique_ptr<prompts::PromptParts> parts;

  explicit ShippedParts(const char* profile = "generic") {
    fs.set_write_policy(WritePolicy({P("D:/r")}, true));
    const auto src = std::filesystem::path(ULANA_SOURCE_DIR) / "games";
    for (const char* game : {"generic", profile}) {
      const auto dir = src / game / "prompts";
      if (!std::filesystem::exists(dir)) continue;
      for (const auto& e : std::filesystem::directory_iterator(dir)) {
        if (e.path().extension() != ".txt") continue;
        std::ifstream in(e.path(), std::ios::binary);
        std::stringstream ss;
        ss << in.rdbuf();
        fs.seed(P("D:/r/games") / game / "prompts" / e.path().filename(), ss.str());
      }
    }
    parts = std::make_unique<prompts::PromptParts>(
        fs, prompts::PromptParts::Folders{P("D:/r/games/generic/prompts"), P("D:/r/games") / profile / "prompts",
                                          P("D:/r/user/games/x/prompts")});
  }
  // Replaces a part (as a user override).
  void set(std::string_view id, std::string_view text) {
    if (!parts->write_user(id, text)) throw std::runtime_error("could not write part " + std::string(id));
  }
};

}  // namespace ulana::test
