#include "engines/curl_llm_client.hpp"

#include <curl/curl.h>

#include <algorithm>
#include <chrono>
#include <nlohmann/json.hpp>

#include "core/log/log.hpp"
#include "core/version.hpp"

namespace ulana::engines {

namespace {
using json = nlohmann::json;
using Clock = std::chrono::steady_clock;

double ms_since(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }

struct CurlInit {
  CurlInit() { curl_global_init(CURL_GLOBAL_DEFAULT); }
  ~CurlInit() { curl_global_cleanup(); }
};
void ensure_curl() { static CurlInit init; }

std::string trim_slash(std::string url) {
  while (!url.empty() && url.back() == '/') url.pop_back();
  return url;
}
// Server root without the trailing "/v1" (tokenize / props endpoints of local servers).
std::string server_root(const std::string& base_url) {
  std::string r = trim_slash(base_url);
  if (r.size() >= 3 && r.compare(r.size() - 3, 3, "/v1") == 0) r.resize(r.size() - 3);
  return r;
}
std::string one_line(std::string s) {
  for (auto& c : s)
    if (c == '\r' || c == '\n') c = ' ';
  if (s.size() > 300) s = s.substr(0, 300) + "...";
  return s;
}
// A message from an error body: {"error": {"message": "..."}} or the text itself.
std::string error_message(const std::string& body) {
  auto j = json::parse(body, nullptr, false);
  if (!j.is_discarded() && j.is_object() && j.contains("error")) {
    const auto& e = j["error"];
    if (e.is_object() && e.contains("message") && e["message"].is_string()) return one_line(e["message"].get<std::string>());
    if (e.is_string()) return one_line(e.get<std::string>());
  }
  return one_line(body);
}
llm::Error http_error(long status, const std::string& body) {
  llm::Error e;
  e.code = (status == 401 || status == 403) ? llm::Error::Code::Auth : llm::Error::Code::Http;
  e.http_status = static_cast<int>(status);
  e.detail = "HTTP " + std::to_string(status) + (body.empty() ? "" : ": " + error_message(body));
  return e;
}

curl_slist* base_headers(const llm::Connection& conn, bool sse) {
  curl_slist* h = nullptr;
  h = curl_slist_append(h, "Content-Type: application/json");
  if (sse) h = curl_slist_append(h, "Accept: text/event-stream");
  if (!conn.api_key.empty()) h = curl_slist_append(h, ("Authorization: Bearer " + conn.api_key).c_str());
  if (conn.is_openrouter()) {
    // OpenRouter shows the app name in its activity page; generic, no personal data.
    h = curl_slist_append(h, "X-Title: ULANA");
  }
  return h;
}

void common_options(CURL* easy, const std::string& url, curl_slist* headers) {
  curl_easy_setopt(easy, CURLOPT_URL, url.c_str());
  curl_easy_setopt(easy, CURLOPT_HTTPHEADER, headers);
  static const std::string agent = "ULANA/" + std::string(version());
  curl_easy_setopt(easy, CURLOPT_USERAGENT, agent.c_str());
  curl_easy_setopt(easy, CURLOPT_NOSIGNAL, 1L);
  curl_easy_setopt(easy, CURLOPT_VERBOSE, 0L);  // never print headers (API key)
  curl_easy_setopt(easy, CURLOPT_CONNECTTIMEOUT_MS, 10000L);
  curl_easy_setopt(easy, CURLOPT_SSL_VERIFYPEER, 1L);
  curl_easy_setopt(easy, CURLOPT_SSL_VERIFYHOST, 2L);
  // System certificate store; revocation checked when reachable (intercepting CAs often have no
  // reachable CRL / OCSP). A revoked certificate is still refused.
  curl_easy_setopt(easy, CURLOPT_SSL_OPTIONS, static_cast<long>(CURLSSLOPT_NATIVE_CA | CURLSSLOPT_REVOKE_BEST_EFFORT));
}

size_t collect(char* ptr, size_t size, size_t nmemb, void* user) {
  auto* s = static_cast<std::string*>(user);
  const size_t n = size * nmemb;
  if (s->size() < 4 * 1024 * 1024) s->append(ptr, n);
  return n;
}
int progress_cancel(void* user, curl_off_t, curl_off_t, curl_off_t, curl_off_t) {
  return static_cast<const CancelToken*>(user)->cancelled() ? 1 : 0;
}

struct HttpResult {
  long status = 0;
  std::string body;
  CURLcode code = CURLE_OK;
};
// Blocking request (models list, tokenize, summaries). Cancel checked by the progress callback.
HttpResult http(const std::string& url, const llm::Connection& conn, const std::string* post_body, long timeout_s,
                const CancelToken& cancel) {
  ensure_curl();
  HttpResult r;
  CURL* easy = curl_easy_init();
  curl_slist* headers = base_headers(conn, false);
  common_options(easy, url, headers);
  if (post_body) {
    curl_easy_setopt(easy, CURLOPT_POSTFIELDS, post_body->c_str());
    curl_easy_setopt(easy, CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(post_body->size()));
  }
  curl_easy_setopt(easy, CURLOPT_WRITEFUNCTION, collect);
  curl_easy_setopt(easy, CURLOPT_WRITEDATA, &r.body);
  curl_easy_setopt(easy, CURLOPT_TIMEOUT, timeout_s);
  curl_easy_setopt(easy, CURLOPT_NOPROGRESS, 0L);
  curl_easy_setopt(easy, CURLOPT_XFERINFOFUNCTION, progress_cancel);
  curl_easy_setopt(easy, CURLOPT_XFERINFODATA, &cancel);
  r.code = curl_easy_perform(easy);
  curl_easy_getinfo(easy, CURLINFO_RESPONSE_CODE, &r.status);
  curl_easy_cleanup(easy);
  curl_slist_free_all(headers);
  return r;
}

llm::Error network_error(CURLcode code) {
  llm::Error e;
  e.code = code == CURLE_OPERATION_TIMEDOUT ? llm::Error::Code::Timeout : llm::Error::Code::Network;
  e.detail = std::string(curl_easy_strerror(code));
  return e;
}

llm::Error only_thinking() {
  return llm::Error{llm::Error::Code::OnlyThinking, 0,
                    "the model only thought and gave no answer (its thinking used up the token limit). "
                    "Turn its thinking off (Qwen3: add /no_think to the prompt) or raise max_tokens"};
}

// --- streaming ---
struct Transfer {
  std::function<void(const llm::Event&)>* on_event = nullptr;
  CURL* easy = nullptr;
  std::string pending;     // incomplete SSE line
  std::string error_body;  // body of a non-200 reply (capped)
  Clock::time_point start;
  Clock::time_point last_data;
  bool got_token = false;
  bool got_reasoning = false;  // reasoning_content chunks (thinking models): activity, not answer
  bool done = false;
  double first_token_ms = 0;
  std::string model, provider;
  std::optional<llm::Error> stream_error;
};

void handle_data(Transfer& t, std::string_view data) {
  if (data == "[DONE]") {
    t.done = true;
    return;
  }
  auto j = json::parse(data, nullptr, false);
  if (j.is_discarded() || !j.is_object()) return;  // keep-alives, partial junk
  if (j.contains("error")) {
    llm::Error e;
    e.code = llm::Error::Code::BadResponse;
    e.detail = "stream error: " + error_message(std::string(data));
    t.stream_error = e;
    return;
  }
  if (j.contains("model") && j["model"].is_string()) t.model = j["model"].get<std::string>();
  if (j.contains("provider") && j["provider"].is_string()) t.provider = j["provider"].get<std::string>();
  if (!j.contains("choices") || !j["choices"].is_array() || j["choices"].empty()) return;
  const auto& choice = j["choices"][0];
  if (!choice.contains("delta") || !choice["delta"].is_object()) return;
  const auto& delta = choice["delta"];
  for (const char* k : {"reasoning_content", "reasoning"})
    if (delta.contains(k) && delta[k].is_string() && !delta[k].get_ref<const std::string&>().empty()) t.got_reasoning = true;
  if (!delta.contains("content") || !delta["content"].is_string()) return;
  const std::string piece = delta["content"].get<std::string>();
  if (piece.empty()) return;
  if (!t.got_token) {
    t.got_token = true;
    t.first_token_ms = ms_since(t.start);
  }
  llm::Event e;
  e.kind = llm::Event::Kind::Token;
  e.text = piece;
  (*t.on_event)(e);
}

size_t on_write(char* ptr, size_t size, size_t nmemb, void* user) {
  auto& t = *static_cast<Transfer*>(user);
  const size_t n = size * nmemb;
  t.last_data = Clock::now();
  long status = 0;
  curl_easy_getinfo(t.easy, CURLINFO_RESPONSE_CODE, &status);
  if (status != 200) {
    if (t.error_body.size() < 4096) t.error_body.append(ptr, std::min<size_t>(n, 4096 - t.error_body.size()));
    return n;
  }
  t.pending.append(ptr, n);
  size_t pos;
  while ((pos = t.pending.find('\n')) != std::string::npos) {
    std::string line = t.pending.substr(0, pos);
    t.pending.erase(0, pos + 1);
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line.rfind("data:", 0) == 0) {
      std::string_view data(line);
      data.remove_prefix(5);
      while (!data.empty() && data.front() == ' ') data.remove_prefix(1);
      handle_data(t, data);
    }
  }
  return n;
}

void run_stream(const llm::Request& request, std::function<void(const llm::Event&)>& on_event, const CancelToken& cancel) {
  ensure_curl();
  Transfer t;
  t.on_event = &on_event;
  t.start = t.last_data = Clock::now();
  const std::string payload = CurlLlmClient::request_body(request, true);
  const std::string url = trim_slash(request.conn.base_url) + "/chat/completions";

  CURL* easy = curl_easy_init();
  t.easy = easy;
  curl_slist* headers = base_headers(request.conn, true);
  common_options(easy, url, headers);
  curl_easy_setopt(easy, CURLOPT_POSTFIELDS, payload.c_str());
  curl_easy_setopt(easy, CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(payload.size()));
  curl_easy_setopt(easy, CURLOPT_WRITEFUNCTION, on_write);
  curl_easy_setopt(easy, CURLOPT_WRITEDATA, &t);

  CURLM* multi = curl_multi_init();
  curl_multi_add_handle(multi, easy);
  const double first_token_limit_ms = std::max(1, request.conn.first_token_timeout_s) * 1000.0;
  constexpr double kIdleLimitMs = 30000.0;
  std::optional<llm::Error> timeout;
  int running = 1;
  while (running && !t.done && !cancel.cancelled()) {
    if (curl_multi_perform(multi, &running) != CURLM_OK) break;
    if (!running || t.done || cancel.cancelled()) break;
    if (!t.got_token && !t.got_reasoning && ms_since(t.start) > first_token_limit_ms) {
      timeout = llm::Error{llm::Error::Code::Timeout, 0,
                           "no answer after " + std::to_string(request.conn.first_token_timeout_s) + " s"};
      break;
    }
    if (t.got_token && ms_since(t.last_data) > kIdleLimitMs) {
      timeout = llm::Error{llm::Error::Code::Timeout, 0, "the answer stopped for 30 s"};
      break;
    }
    curl_multi_poll(multi, nullptr, 0, 50, nullptr);
  }
  CURLcode code = CURLE_OK;
  int left = 0;
  while (CURLMsg* m = curl_multi_info_read(multi, &left))
    if (m->msg == CURLMSG_DONE) code = m->data.result;
  long status = 0;
  curl_easy_getinfo(easy, CURLINFO_RESPONSE_CODE, &status);
  curl_multi_remove_handle(multi, easy);
  curl_multi_cleanup(multi);
  curl_easy_cleanup(easy);
  curl_slist_free_all(headers);

  if (cancel.cancelled()) return;  // nothing more after a cancel (ILlmClient contract)
  llm::Event end;
  if (timeout) {
    end.kind = llm::Event::Kind::Error;
    end.error = *timeout;
  } else if (status != 0 && status != 200) {
    end.kind = llm::Event::Kind::Error;
    end.error = http_error(status, t.error_body);
  } else if (code != CURLE_OK && !t.done) {
    end.kind = llm::Event::Kind::Error;
    end.error = network_error(code);
  } else if (t.stream_error) {
    end.kind = llm::Event::Kind::Error;
    end.error = *t.stream_error;
  } else if (!t.got_token && t.got_reasoning) {
    end.kind = llm::Event::Kind::Error;
    end.error = only_thinking();
  } else if (!t.got_token) {
    end.kind = llm::Event::Kind::Error;
    end.error = llm::Error{llm::Error::Code::Empty, 0, "empty answer"};
  } else {
    end.kind = llm::Event::Kind::Done;  // a stream closed without [DONE] still delivered its text
    end.model = t.model;
    end.provider = t.provider;
  }
  end.first_token_ms = t.first_token_ms;
  end.total_ms = ms_since(t.start);
  on_event(end);
}
}  // namespace

CurlLlmClient::CurlLlmClient() { ensure_curl(); }

CurlLlmClient::~CurlLlmClient() {
  std::lock_guard lock(mu_);
  for (auto& r : running_) r.cancel.cancel();
  for (auto& r : running_)
    if (r.thread.joinable()) r.thread.join();
}

std::string CurlLlmClient::request_body(const llm::Request& request, bool stream) {
  json body = json::object();
  if (!request.conn.params_json.empty()) {
    auto p = json::parse(request.conn.params_json, nullptr, false);
    if (p.is_object()) {
      body = p;
    } else {
      log::warn("llm", "request parameters are not a JSON object; ignored");
    }
  }
  if (!request.conn.model.empty()) body["model"] = request.conn.model;
  json msgs = json::array();
  for (const auto& m : request.messages) msgs.push_back({{"role", llm::role_name(m.role)}, {"content", m.content}});
  if (const std::string& suffix = request.conn.system_suffix; !suffix.empty()) {
    auto system = std::find_if(msgs.begin(), msgs.end(), [](const json& m) { return m["role"] == "system"; });
    if (system != msgs.end()) {
      std::string text = (*system)["content"].get<std::string>();
      while (!text.empty() && (text.back() == '\n' || text.back() == ' ')) text.pop_back();
      (*system)["content"] = text.empty() ? suffix : text + '\n' + suffix;
    } else {
      msgs.insert(msgs.begin(), json{{"role", "system"}, {"content", suffix}});
    }
  }
  body["messages"] = std::move(msgs);
  body["stream"] = stream;
  if (request.min_max_tokens) {
    const int current = body.contains("max_tokens") && body["max_tokens"].is_number_integer() ? body["max_tokens"].get<int>() : 250;
    body["max_tokens"] = std::max(current, *request.min_max_tokens);
  }
  if (!request.stop.empty()) {
    // Guard stops first, then the user's; OpenAI accepts at most 4.
    std::vector<std::string> stops = request.stop;
    if (body.contains("stop")) {
      if (body["stop"].is_string()) stops.push_back(body["stop"].get<std::string>());
      if (body["stop"].is_array())
        for (const auto& s : body["stop"])
          if (s.is_string()) stops.push_back(s.get<std::string>());
    }
    std::vector<std::string> unique;
    for (auto& s : stops)
      if (!s.empty() && std::find(unique.begin(), unique.end(), s) == unique.end()) unique.push_back(s);
    if (request.conn.base_url.find("api.openai.com") != std::string::npos && unique.size() > 4) unique.resize(4);
    body["stop"] = unique;
  }
  if (request.conn.is_openrouter() && !request.conn.provider_sort.empty() && request.conn.provider_sort != "none")
    body["provider"] = {{"sort", request.conn.provider_sort}};
  return body.dump();
}

void CurlLlmClient::reap() {
  for (auto it = running_.begin(); it != running_.end();) {
    if (it->finished->load()) {
      if (it->thread.joinable()) it->thread.join();
      it = running_.erase(it);
    } else {
      ++it;
    }
  }
}

void CurlLlmClient::stream(llm::Request request, std::function<void(const llm::Event&)> on_event, CancelToken cancel) {
  std::lock_guard lock(mu_);
  reap();
  auto finished = std::make_shared<std::atomic<bool>>(false);
  Running r;
  r.cancel = cancel;
  r.finished = finished;
  r.thread = std::thread([request = std::move(request), on_event = std::move(on_event), cancel, finished]() mutable {
    run_stream(request, on_event, cancel);
    finished->store(true);
  });
  running_.push_back(std::move(r));
}

Expected<std::string, llm::Error> CurlLlmClient::complete(llm::Request request, CancelToken cancel) {
  const std::string payload = request_body(request, false);
  const std::string url = trim_slash(request.conn.base_url) + "/chat/completions";
  const long timeout = std::max(30, request.conn.first_token_timeout_s * 3);
  HttpResult r = http(url, request.conn, &payload, timeout, cancel);
  if (cancel.cancelled()) return unexpected(llm::Error{llm::Error::Code::Cancelled, 0, ""});
  if (r.code != CURLE_OK) return unexpected(network_error(r.code));
  if (r.status != 200) return unexpected(http_error(r.status, r.body));
  auto j = json::parse(r.body, nullptr, false);
  if (j.is_discarded() || !j.contains("choices") || !j["choices"].is_array() || j["choices"].empty())
    return unexpected(llm::Error{llm::Error::Code::BadResponse, 0, "unexpected answer: " + one_line(r.body)});
  const auto& msg = j["choices"][0]["message"];
  if (!msg.is_object() || !msg.contains("content") || !msg["content"].is_string())
    return unexpected(llm::Error{llm::Error::Code::BadResponse, 0, "answer without text"});
  std::string text = msg["content"].get<std::string>();
  if (text.empty()) {
    for (const char* k : {"reasoning_content", "reasoning"})
      if (msg.contains(k) && msg[k].is_string() && !msg[k].get_ref<const std::string&>().empty()) return unexpected(only_thinking());
    return unexpected(llm::Error{llm::Error::Code::Empty, 0, "empty answer"});
  }
  return text;
}

Expected<llm::ServerInfo, llm::Error> CurlLlmClient::test(const llm::Connection& conn) {
  llm::ServerInfo info;
  const CancelToken none;
  // Models list (optional on some servers).
  HttpResult models = http(trim_slash(conn.base_url) + "/models", conn, nullptr, 15, none);
  if (models.code == CURLE_OK && models.status == 200) {
    auto j = json::parse(models.body, nullptr, false);
    if (!j.is_discarded() && j.contains("data") && j["data"].is_array()) {
      for (const auto& m : j["data"]) {
        if (m.contains("id") && m["id"].is_string()) info.models.push_back(m["id"].get<std::string>());
        if (m.contains("id") && m["id"] == conn.model && m.contains("context_length") && m["context_length"].is_number_integer())
          info.context_size = m["context_length"].get<int>();
      }
    }
  } else if (models.code == CURLE_OK && (models.status == 401 || models.status == 403)) {
    return unexpected(http_error(models.status, models.body));
  }
  // A one-token answer proves the model works (and measures the first token).
  llm::Request probe;
  probe.conn = conn;
  probe.conn.params_json = "{\"max_tokens\": 1}";
  probe.messages = {{llm::Message::Role::User, "Hello"}};
  probe.tag = "test";
  const auto t0 = Clock::now();
  std::optional<llm::Error> err;
  std::function<void(const llm::Event&)> on = [&](const llm::Event& e) {
    if (e.kind == llm::Event::Kind::Done) {
      info.model = e.model.empty() ? conn.model : e.model;
      info.first_token_ms = e.first_token_ms;
    }
    if (e.kind == llm::Event::Kind::Error) err = e.error;
  };
  run_stream(probe, on, none);
  if (err && err->code != llm::Error::Code::Empty) return unexpected(*err);
  if (info.model.empty()) info.model = conn.model;
  if (info.first_token_ms == 0) info.first_token_ms = ms_since(t0);
  // Local servers: context size and token counting.
  const std::string root = server_root(conn.base_url);
  if (!info.context_size) {
    HttpResult props = http(root + "/props", conn, nullptr, 5, none);  // llama.cpp
    auto j = json::parse(props.body, nullptr, false);
    if (props.status == 200 && !j.is_discarded() && j.contains("default_generation_settings") &&
        j["default_generation_settings"].contains("n_ctx") && j["default_generation_settings"]["n_ctx"].is_number_integer())
      info.context_size = j["default_generation_settings"]["n_ctx"].get<int>();
  }
  if (!info.context_size) {
    HttpResult kc = http(root + "/api/extra/true_max_context_length", conn, nullptr, 5, none);  // KoboldCpp
    auto j = json::parse(kc.body, nullptr, false);
    if (kc.status == 200 && !j.is_discarded() && j.contains("value") && j["value"].is_number_integer())
      info.context_size = j["value"].get<int>();
  }
  info.can_count_tokens = count_tokens(conn, "Hello there.").has_value();
  return info;
}

std::optional<int> CurlLlmClient::count_tokens(const llm::Connection& conn, const std::string& text) {
  const std::string root = server_root(conn.base_url);
  std::string kind;
  {
    std::lock_guard lock(mu_);
    if (auto it = tokenizer_.find(root); it != tokenizer_.end()) kind = it->second;
  }
  if (kind == "none") return std::nullopt;
  const CancelToken none;
  auto try_llama = [&]() -> std::optional<int> {
    const std::string body = json{{"content", text}}.dump();
    HttpResult r = http(root + "/tokenize", conn, &body, 5, none);
    auto j = json::parse(r.body, nullptr, false);
    if (r.status == 200 && !j.is_discarded() && j.contains("tokens") && j["tokens"].is_array())
      return static_cast<int>(j["tokens"].size());
    return std::nullopt;
  };
  auto try_kobold = [&]() -> std::optional<int> {
    const std::string body = json{{"prompt", text}}.dump();
    HttpResult r = http(root + "/api/extra/tokencount", conn, &body, 5, none);
    auto j = json::parse(r.body, nullptr, false);
    if (r.status == 200 && !j.is_discarded() && j.contains("value") && j["value"].is_number_integer())
      return j["value"].get<int>();
    return std::nullopt;
  };
  std::optional<int> n;
  if (kind.empty() || kind == "llama") {
    n = try_llama();
    if (n) kind = "llama";
  }
  if (!n && (kind.empty() || kind == "kobold")) {
    n = try_kobold();
    if (n) kind = "kobold";
  }
  if (!n && kind.empty()) kind = "none";
  std::lock_guard lock(mu_);
  tokenizer_[root] = kind;
  return n;
}

}  // namespace ulana::engines
