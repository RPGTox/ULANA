// CurlLlmClient: ILlmClient over libcurl. OpenAI-compatible
// /chat/completions with SSE streaming; cancel within one poll (<= 50 ms); TLS verified with the
// system certificate store (Schannel on Windows: works behind SSL interception); the API key
// only ever goes into the Authorization header. OS-free (libcurl is cross-platform).
#pragma once

#include <atomic>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#include "core/llm/llm_client.hpp"

namespace ulana::engines {

class CurlLlmClient final : public llm::ILlmClient {
 public:
  CurlLlmClient();
  ~CurlLlmClient() override;  // cancels and joins every running stream

  void stream(llm::Request request, std::function<void(const llm::Event&)> on_event, CancelToken cancel) override;
  Expected<std::string, llm::Error> complete(llm::Request request, CancelToken cancel) override;
  Expected<llm::ServerInfo, llm::Error> test(const llm::Connection& conn) override;
  std::optional<int> count_tokens(const llm::Connection& conn, const std::string& text) override;

  // The JSON body sent for a request (tests: parameters, stops, provider preference).
  static std::string request_body(const llm::Request& request, bool stream);

 private:
  struct Running {
    std::thread thread;
    std::shared_ptr<std::atomic<bool>> finished;
    CancelToken cancel;
  };
  void reap();  // joins finished stream threads

  std::mutex mu_;
  std::list<Running> running_;
  // Which tokenize endpoint answered for a server root ("llama", "kobold" or "none").
  std::map<std::string, std::string> tokenizer_;
};

}  // namespace ulana::engines
