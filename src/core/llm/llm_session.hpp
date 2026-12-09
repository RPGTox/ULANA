// LLM requests with the retry and error policy: a reply that fails or comes back empty before any text is asked again (setting
// llm_retries, a wait between attempts); a bad key is never retried; a failure after the text
// started keeps what came (partial reply). Empty answers are not retried (the conversation retries them with its reminder). Summaries: 3 attempts on errors and empty answers.
// Every event of a ReplyStream is delivered on the engine thread.
#pragma once

#include <chrono>
#include <functional>
#include <memory>
#include <string>

#include "core/config/secret_store.hpp"
#include "core/config/settings_store.hpp"
#include "core/engine/engine.hpp"
#include "core/llm/llm_client.hpp"

namespace ulana::llm {

// The connection of a game's settings ([LLM]); `summary`: the separate summary connection when
// enabled, else the conversation one. The key is read from the secret store here, right before use.
Connection connection_from_settings(const SettingsStore& game, const SecretStore* secrets, bool summary = false);

class ReplyStream : public std::enable_shared_from_this<ReplyStream> {
 public:
  struct Outcome {
    enum class Kind { Ok, Failed, Cancelled };
    Kind kind = Kind::Ok;
    Error error;            // Failed: the last error
    bool partial = false;   // Failed after some text arrived (the text was delivered)
    int attempts = 0;
    std::string model, provider;
    double first_token_ms = 0, total_ms = 0;
  };
  struct Callbacks {
    std::function<void(const std::string& text)> token;  // engine thread
    std::function<void(const Outcome&)> done;             // engine thread, exactly once (not after cancel)
  };

  static std::shared_ptr<ReplyStream> start(engine::Engine& engine, ILlmClient& client, Request request, int retries,
                                            std::chrono::milliseconds retry_wait, Callbacks callbacks);
  void cancel();  // engine thread: no callback after this
  bool active() const { return !finished_ && !cancelled_; }

 private:
  ReplyStream(engine::Engine& engine, ILlmClient& client, Request request, int retries, std::chrono::milliseconds wait,
              Callbacks callbacks);
  void attempt();
  void on_event(const Event& e);  // engine thread

  engine::Engine& engine_;
  ILlmClient& client_;
  Request request_;
  int retries_left_;
  std::chrono::milliseconds wait_;
  Callbacks cb_;
  CancelToken cancel_;
  int attempts_ = 0;
  bool got_text_ = false;
  bool finished_ = false;
  bool cancelled_ = false;
  engine::Engine::TimerId retry_timer_ = 0;
};

// Whole answer with up to `attempts` tries on errors and empty answers (summaries, condensing).
// Blocking: workers only. `wait` between tries (0 in tests); stops at once when cancelled.
Expected<std::string, Error> complete_with_retries(ILlmClient& client, const Request& request, int attempts,
                                                   std::chrono::milliseconds wait, const CancelToken& cancel);

}  // namespace ulana::llm
