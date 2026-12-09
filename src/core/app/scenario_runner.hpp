// Scenario runner: runs a scripted
// conversation headless through the real engine (real or fake LLM), then checks what happened.
// `ULANA.exe --scenario <file.json> [--runs N] [--model-tag <tag>]`. Exit codes: 0 every check
// passes (deterministic 100 %, LLM checks >= 95 %), 1 a check failed, 2 the scenario could not run.
// Worlds are separate folders, so scenarios never touch real memories. Lines are "spoken" at once
// (no audio). Output: user/scenarios/<name>/<timestamp>[_<tag>]/ transcript.md, prompts/NNN.txt,
// results.json, summary.txt.
#pragma once

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include "core/clock.hpp"
#include "core/config/secret_store.hpp"
#include "core/fs/fs.hpp"
#include "core/games/profile_registry.hpp"
#include "core/llm/llm_client.hpp"
#include "core/paths.hpp"

namespace ulana {

struct ScenarioOptions {
  int runs = 1;
  std::string model_tag;
  bool voices = false;  // not available yet: lines are spoken at once
};

struct ScenarioContext {
  IFileSystem& fs;
  const IClock& clock;
  const Root& root;
  llm::ILlmClient& llm;
  const ProfileRegistry* profiles = nullptr;
  const SecretStore* secrets = nullptr;
  std::function<void()> idle = nullptr;              // waits a little (real: sleep; tests: advance a fake clock)
  std::function<void(const std::string&)> print = nullptr;  // console line
};

struct ScenarioCheckResult {
  std::string name;  // readable form of the check
  bool llm = false;
  int passed = 0, runs = 0;
  std::vector<std::string> details;  // why it failed, per run
};

struct ScenarioResult {
  int exit_code = 2;
  std::string error;  // exit code 2: why
  std::vector<ScenarioCheckResult> checks;
  std::filesystem::path out_dir;
};

ScenarioResult run_scenario(ScenarioContext& ctx, const std::filesystem::path& file, const ScenarioOptions& options);

}  // namespace ulana
