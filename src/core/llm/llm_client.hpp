// ILlmClient: OpenAI-compatible chat completions with streaming. Real implementation:
// engines/curl_llm_client (libcurl); fake: FakeLlm. No libcurl or OS type here.
#pragma once

#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "core/expected.hpp"
#include "core/util/cancel.hpp"

namespace ulana::llm {

struct Connection {
  std::string base_url;      // ".../v1"
  std::string model;         // empty = the server's default model
  std::string api_key;       // the key itself (read from the secret store right before the call); never logged
  std::string params_json;   // extra request parameters (setting llm_params)
  std::string provider_sort; // OpenRouter provider preference: latency / throughput / price / "" (none)
  int first_token_timeout_s = 60;
  // Added at the end of the system message of every request (setting llm_thinking_off: the editable part
  // "thinking_off"); a request without a system message gets one. Empty: nothing added.
  std::string system_suffix;
  bool is_openrouter() const { return base_url.find("openrouter.ai") != std::string::npos; }
};

struct Message {
  enum class Role { System, User, Assistant };
  Role role = Role::User;
  std::string content;
};
const char* role_name(Message::Role r);

struct Request {
  Connection conn;
  std::vector<Message> messages;
  std::vector<std::string> stop;  // added to the stop strings of params_json
  std::optional<int> min_max_tokens;  // group replies: max_tokens at least this
  std::string tag;                    // "reply", "summary", "condense", "test" (logs, FakeLlm)
};

struct Error {
  // OnlyThinking: the model sent only its reasoning (e.g. Qwen3 thinking) and no answer; not retried.
  enum class Code { Network, Http, Auth, Timeout, Cancelled, Empty, BadResponse, OnlyThinking };
  Code code = Code::Network;
  int http_status = 0;
  std::string detail;  // readable, never contains the key
};
const char* error_name(Error::Code c);

struct Event {
  enum class Kind { Token, Done, Error };
  Kind kind = Kind::Token;
  std::string text;      // Token: the new text
  std::string model;     // Done: model that answered
  std::string provider;  // Done: OpenRouter provider, when reported
  double first_token_ms = 0;
  double total_ms = 0;
  Error error;  // Error
};

struct ServerInfo {
  std::string model;                 // the model that answered the test
  std::vector<std::string> models;   // /v1/models, when offered
  std::optional<int> context_size;   // when the server reports it
  bool can_count_tokens = false;     // tokenize endpoint found (llama.cpp / KoboldCpp)
  double first_token_ms = 0;
};

class ILlmClient {
 public:
  virtual ~ILlmClient() = default;
  // Streams on the client's own thread: `on_event` is called from that thread, in order, ending with
  // exactly one Done or Error - or nothing more once `cancel` is set (then the call returns quickly).
  virtual void stream(Request request, std::function<void(const Event&)> on_event, CancelToken cancel) = 0;
  // Whole answer (summaries, condensing). Blocking: call from a worker.
  virtual Expected<std::string, Error> complete(Request request, CancelToken cancel) = 0;
  // Connection test (LLM tab): a one-token request + /v1/models + tokenize probe. Blocking.
  virtual Expected<ServerInfo, Error> test(const Connection& conn) = 0;
  // Exact token count when the server offers it (else nullopt: estimate). Blocking.
  virtual std::optional<int> count_tokens(const Connection& conn, const std::string& text) = 0;
};

}  // namespace ulana::llm
