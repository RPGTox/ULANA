// Helpers for the engine tests: where the models are, skip when one is missing.
#pragma once

#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <string>

namespace ulana::test {

inline std::filesystem::path repo_root() { return std::filesystem::path(ULANA_SOURCE_DIR); }
inline std::filesystem::path models_dir() { return repo_root() / "models"; }
// The folder holding the test executable, its DLLs and espeak-ng-data (cmake/dist.cmake): the
// "root" the engines get in the tests.
inline std::filesystem::path exe_dir() { return std::filesystem::path(ULANA_ENGINE_TEST_BIN_DIR); }

// SKIP()s the current test when `p` does not exist.
#define ULANA_REQUIRE_MODEL(p)                                                          \
  do {                                                                                 \
    if (!std::filesystem::exists(p)) SKIP("model not installed: " + (p).string());     \
  } while (0)

}  // namespace ulana::test
