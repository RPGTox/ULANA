// The libcurl LLM client against a local stub server: SSE streaming, request
// body, cancel, errors, timeouts, complete(), connection test.
#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

#include "engines/curl_llm_client.hpp"
#include "stub_http_server.hpp"

using namespace ulana;
using namespace std::chrono_literals;
using test::StubHttpServer;
using test::StubReply;
using test::StubRequest;

namespace {
// Collects stream events and waits for the end.
struct Collector {
  std::mutex mu;
  std::condition_variable cv;
  std::vector<std::string> tokens;
  std::optional<llm::Event> end;
  std::function<void(const llm::Event&)> fn() {
    return [this](const llm::Event& e) {
      std::lock_guard lock(mu);
      if (e.kind == llm::Event::Kind::Token)
        tokens.push_back(e.text);
      else
        end = e;
      cv.notify_all();
    };
  }
  bool wait_end(std::chrono::milliseconds limit = 10s) {
    std::unique_lock lock(mu);
    return cv.wait_for(lock, limit, [this] { return end.has_value(); });
  }
  bool wait_tokens(std::size_t n, std::chrono::milliseconds limit = 10s) {
    std::unique_lock lock(mu);
    return cv.wait_for(lock, limit, [&] { return tokens.size() >= n; });
  }
};

llm::Request request(const std::string& url) {
  llm::Request r;
  r.conn.base_url = url;
  r.conn.model = "test-model";
  r.conn.api_key = "sk-secret-123";
  r.conn.params_json = R"({"max_tokens": 100, "stop": ["#"]})";
  r.messages = {{llm::Message::Role::System, "You are Astarion."}, {llm::Message::Role::User, "Tav: Hello."}};
  r.tag = "reply";
  return r;
}
}  // namespace

TEST_CASE("streams SSE tokens in order and reports model and provider", "[llm]") {
  StubHttpServer server([](const StubRequest&) {
    StubReply r;
    r.content_type = "text/event-stream";
    r.pieces = {{0ms, test::sse_delta("Astarion: ", R"(,"model":"m1","provider":"Groq")")},
                {20ms, test::sse_delta("Hello, darling.")},
                {0ms, ": keep-alive\n\n"},
                {0ms, "data: [DONE]\n\n"}};
    return r;
  });
  engines::CurlLlmClient client;
  Collector c;
  client.stream(request(server.base_url()), c.fn(), CancelToken{});
  REQUIRE(c.wait_end());
  REQUIRE(c.tokens == std::vector<std::string>{"Astarion: ", "Hello, darling."});
  REQUIRE(c.end->kind == llm::Event::Kind::Done);
  REQUIRE(c.end->model == "m1");
  REQUIRE(c.end->provider == "Groq");
  REQUIRE(c.end->first_token_ms >= 0);
  const auto reqs = server.requests();
  REQUIRE(reqs.size() == 1);
  REQUIRE(reqs[0].path == "/v1/chat/completions");
  REQUIRE(reqs[0].has_header("Authorization: Bearer sk-secret-123"));
}

TEST_CASE("request body: params, guard stops first, group max_tokens minimum, OpenRouter provider", "[llm]") {
  llm::Request r = request("https://openrouter.ai/api/v1");
  r.stop = {"Tav:", "\nTav:"};
  r.min_max_tokens = 250;
  r.conn.provider_sort = "latency";
  auto j = nlohmann::json::parse(engines::CurlLlmClient::request_body(r, true));
  REQUIRE(j["model"] == "test-model");
  REQUIRE(j["stream"] == true);
  REQUIRE(j["max_tokens"] == 250);
  REQUIRE(j["stop"] == nlohmann::json::array({"Tav:", "\nTav:", "#"}));
  REQUIRE(j["provider"]["sort"] == "latency");
  REQUIRE(j["messages"][0]["role"] == "system");
  REQUIRE(j["messages"][1]["content"] == "Tav: Hello.");
  // Not OpenRouter: no provider; no model when empty (the server's own model).
  r.conn.base_url = "http://127.0.0.1:5001/v1";
  r.conn.model.clear();
  auto k = nlohmann::json::parse(engines::CurlLlmClient::request_body(r, false));
  REQUIRE_FALSE(k.contains("provider"));
  REQUIRE_FALSE(k.contains("model"));
  REQUIRE(k["stream"] == false);
}

TEST_CASE("cancel mid-stream returns within 0.3 s and sends nothing more", "[llm]") {
  StubHttpServer server([](const StubRequest&) {
    StubReply r;
    r.content_type = "text/event-stream";
    r.pieces = {{0ms, test::sse_delta("One. ")}, {3000ms, test::sse_delta("Two.")}};
    return r;
  });
  auto client = std::make_unique<engines::CurlLlmClient>();
  Collector c;
  CancelToken cancel;
  client->stream(request(server.base_url()), c.fn(), cancel);
  REQUIRE(c.wait_tokens(1));
  const auto t0 = std::chrono::steady_clock::now();
  cancel.cancel();
  client.reset();  // joins the stream thread
  REQUIRE(std::chrono::steady_clock::now() - t0 < 300ms);
  REQUIRE_FALSE(c.end.has_value());
  REQUIRE(c.tokens.size() == 1);
}

TEST_CASE("HTTP 401 is an auth error with the server's message, never the key", "[llm]") {
  StubHttpServer server([](const StubRequest&) {
    StubReply r;
    r.status = 401;
    r.pieces = {{0ms, R"({"error":{"message":"User not found."}})"}};
    return r;
  });
  engines::CurlLlmClient client;
  Collector c;
  client.stream(request(server.base_url()), c.fn(), CancelToken{});
  REQUIRE(c.wait_end());
  REQUIRE(c.end->kind == llm::Event::Kind::Error);
  REQUIRE(c.end->error.code == llm::Error::Code::Auth);
  REQUIRE(c.end->error.detail == "HTTP 401: User not found.");
  REQUIRE(c.end->error.detail.find("sk-secret") == std::string::npos);
}

TEST_CASE("no first token before the timeout: timeout error", "[llm]") {
  StubHttpServer server([](const StubRequest&) {
    StubReply r;
    r.content_type = "text/event-stream";
    r.hold_after = 5000ms;
    return r;
  });
  engines::CurlLlmClient client;
  Collector c;
  auto req = request(server.base_url());
  req.conn.first_token_timeout_s = 1;
  const auto t0 = std::chrono::steady_clock::now();
  client.stream(req, c.fn(), CancelToken{});
  REQUIRE(c.wait_end());
  REQUIRE(c.end->error.code == llm::Error::Code::Timeout);
  REQUIRE(std::chrono::steady_clock::now() - t0 < 3s);
}

TEST_CASE("a stream with no text is an empty-answer error", "[llm]") {
  StubHttpServer server([](const StubRequest&) {
    StubReply r;
    r.content_type = "text/event-stream";
    r.pieces = {{0ms, "data: [DONE]\n\n"}};
    return r;
  });
  engines::CurlLlmClient client;
  Collector c;
  client.stream(request(server.base_url()), c.fn(), CancelToken{});
  REQUIRE(c.wait_end());
  REQUIRE(c.end->error.code == llm::Error::Code::Empty);
}

TEST_CASE("a stream with only reasoning is an only-thinking error, not an empty answer", "[llm]") {
  StubHttpServer server([](const StubRequest&) {
    StubReply r;
    r.content_type = "text/event-stream";
    r.pieces = {{0ms, R"(data: {"choices":[{"delta":{"reasoning_content":"Okay, the user"}}]})" "\n\n"},
                {0ms, R"(data: {"choices":[{"finish_reason":"length","delta":{"content":""}}]})" "\n\n"},
                {0ms, "data: [DONE]\n\n"}};
    return r;
  });
  engines::CurlLlmClient client;
  Collector c;
  client.stream(request(server.base_url()), c.fn(), CancelToken{});
  REQUIRE(c.wait_end());
  REQUIRE(c.end->error.code == llm::Error::Code::OnlyThinking);
  REQUIRE(c.end->error.detail.find("/no_think") != std::string::npos);
}

TEST_CASE("complete() returns the whole answer", "[llm]") {
  StubHttpServer server([](const StubRequest& rq) {
    StubReply r;
    if (rq.body.find("\"stream\":false") == std::string::npos) r.status = 400;
    r.pieces = {{0ms, R"({"choices":[{"message":{"role":"assistant","content":"Tav saved Astarion."}}]})"}};
    return r;
  });
  engines::CurlLlmClient client;
  auto out = client.complete(request(server.base_url()), CancelToken{});
  REQUIRE(out);
  REQUIRE(*out == "Tav saved Astarion.");
}

TEST_CASE("connection test: models, a one-token answer, context size and token counting (llama.cpp)", "[llm]") {
  StubHttpServer server([](const StubRequest& rq) {
    StubReply r;
    if (rq.path == "/v1/models") {
      r.pieces = {{0ms, R"({"data":[{"id":"llama-3.1-8b"},{"id":"qwen3-8b"}]})"}};
    } else if (rq.path == "/v1/chat/completions") {
      r.content_type = "text/event-stream";
      r.pieces = {{0ms, test::sse_delta("Hi", R"(,"model":"llama-3.1-8b")")}, {0ms, "data: [DONE]\n\n"}};
    } else if (rq.path == "/props") {
      r.pieces = {{0ms, R"({"default_generation_settings":{"n_ctx":16384}})"}};
    } else if (rq.path == "/tokenize") {
      r.pieces = {{0ms, R"({"tokens":[1,2,3]})"}};
    } else {
      r.status = 404;
    }
    return r;
  });
  engines::CurlLlmClient client;
  llm::Connection conn;
  conn.base_url = server.base_url();
  auto info = client.test(conn);
  REQUIRE(info);
  REQUIRE(info->model == "llama-3.1-8b");
  REQUIRE(info->models == std::vector<std::string>{"llama-3.1-8b", "qwen3-8b"});
  REQUIRE(info->context_size == 16384);
  REQUIRE(info->can_count_tokens);
  REQUIRE(client.count_tokens(conn, "anything") == 3);
}

TEST_CASE("connection test against a server that is down: a readable network error", "[llm]") {
  engines::CurlLlmClient client;
  llm::Connection conn;
  conn.base_url = "http://127.0.0.1:1/v1";
  auto info = client.test(conn);
  REQUIRE_FALSE(info);
  REQUIRE(info.error().code == llm::Error::Code::Network);
  REQUIRE_FALSE(info.error().detail.empty());
}

TEST_CASE("Turn thinking off: the text ends the system message, or becomes one", "[llm]") {
  auto r = request("http://127.0.0.1:1/v1");
  r.conn.system_suffix = "detailed thinking off\n/no_think";
  auto j = nlohmann::json::parse(engines::CurlLlmClient::request_body(r, true));
  REQUIRE(j["messages"][0]["content"] == "You are Astarion.\ndetailed thinking off\n/no_think");
  REQUIRE(j["messages"].size() == 2);
  r.messages = {{llm::Message::Role::User, "Summarize."}};
  j = nlohmann::json::parse(engines::CurlLlmClient::request_body(r, false));
  REQUIRE(j["messages"].size() == 2);
  REQUIRE(j["messages"][0]["role"] == "system");
  REQUIRE(j["messages"][0]["content"] == "detailed thinking off\n/no_think");
  r.conn.system_suffix.clear();
  j = nlohmann::json::parse(engines::CurlLlmClient::request_body(r, false));
  REQUIRE(j["messages"].size() == 1);
}
