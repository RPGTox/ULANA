// LLM connection for the app: the client given by the platform, connection
// tests on a worker (result shown in the LLM tab), API keys typed in the tab stored in the secret
// store under a name derived from the server (the settings keep only that name).
#pragma once

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/app/messages.hpp"
#include "core/config/secret_store.hpp"
#include "core/config/settings_store.hpp"
#include "core/llm/llm_client.hpp"
#include "core/platform/services.hpp"
#include "core/util/worker.hpp"

namespace ulana {

class LlmService {
 public:
  struct TestState {
    bool running = false;
    std::optional<bool> ok;  // nullopt = never tested
    std::string text;        // "OK - <model>, first word in 0.4 s" or the reason
    std::vector<std::string> models;
    std::optional<int> context_size;
    bool can_count_tokens = false;
  };

  LlmService(llm::ILlmClient* client, SecretStore* secrets, PostToUi post, IThreadControl* threads);

  llm::ILlmClient* client() const { return client_; }
  bool available() const { return client_ != nullptr; }

  // Tests the connection of `game`'s settings (the summary one when `summary`) on a worker.
  void test(const SettingsStore& game, bool summary = false);
  const TestState& test_state() const { return state_; }
  // Context size reported by the server at the last successful test (prompt budget).
  std::optional<int> server_context_size() const { return state_.ok.value_or(false) ? state_.context_size : std::nullopt; }

  // Name under which the key of a server URL is stored: "openrouter", "openai", "llm_<host>".
  static std::string key_name_for(std::string_view url);
  // Stores `key` and points the setting (llm_api_key / summary_llm_api_key) at it.
  bool set_key(SettingsStore& game, std::string_view key, bool summary = false);
  bool has_key(const SettingsStore& game, bool summary = false) const;

 private:
  llm::ILlmClient* client_;
  SecretStore* secrets_;
  PostToUi post_;
  std::unique_ptr<Worker> worker_;
  TestState state_;
};

}  // namespace ulana
