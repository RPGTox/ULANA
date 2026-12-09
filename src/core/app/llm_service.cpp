#include "core/app/llm_service.hpp"

#include <format>

#include "core/llm/llm_session.hpp"
#include "core/log/log.hpp"
#include "core/text.hpp"

namespace ulana {

LlmService::LlmService(llm::ILlmClient* client, SecretStore* secrets, PostToUi post, IThreadControl* threads)
    : client_(client), secrets_(secrets), post_(std::move(post)) {
  if (client_) worker_ = std::make_unique<Worker>(threads);
}

void LlmService::test(const SettingsStore& game, bool summary) {
  if (!client_ || state_.running) return;
  state_.running = true;
  state_.text = "Testing...";
  const llm::Connection conn = llm::connection_from_settings(game, secrets_, summary);
  worker_->post([this, conn] {
    auto r = client_->test(conn);
    TestState s;
    if (r) {
      s.ok = true;
      s.models = r->models;
      s.context_size = r->context_size;
      s.can_count_tokens = r->can_count_tokens;
      s.text = std::format("OK - {}, first word in {:.1f} s{}", r->model.empty() ? std::string("model") : r->model,
                           r->first_token_ms / 1000.0,
                           r->context_size ? std::format(", context {} tokens", *r->context_size) : std::string());
      log::info("llm", "connection test: {}", s.text);
    } else {
      s.ok = false;
      s.text = r.error().code == llm::Error::Code::Auth
                   ? "The server refused the API key (" + r.error().detail + ")."
                   : "No answer: " + r.error().detail;
      log::warn("llm", "connection test failed: {}", r.error().detail);
    }
    auto apply = [this, s] { state_ = s; };
    if (post_)
      post_(UiTask{apply});
    else
      apply();
  });
}

std::string LlmService::key_name_for(std::string_view url) {
  if (url.find("openrouter.ai") != std::string_view::npos) return "openrouter";
  if (url.find("api.openai.com") != std::string_view::npos) return "openai";
  // Host part of the URL, made a valid secret name.
  std::string_view u = url;
  if (auto p = u.find("://"); p != std::string_view::npos) u.remove_prefix(p + 3);
  u = u.substr(0, u.find('/'));
  std::string name = "llm_";
  for (char c : u) name += ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_') ? c : (c >= 'A' && c <= 'Z') ? char(c - 'A' + 'a') : '_';
  if (!SecretStore::valid_service_name(name)) name = "llm";
  return name;
}

bool LlmService::set_key(SettingsStore& game, std::string_view key, bool summary) {
  if (!secrets_) return false;
  const std::string url = game.get_string(summary ? "summary_llm_url" : "llm_url");
  const std::string name = key_name_for(url);
  if (!secrets_->set(name, trim(key))) return false;
  return game.set(summary ? "summary_llm_api_key" : "llm_api_key", name);
}

bool LlmService::has_key(const SettingsStore& game, bool summary) const {
  const std::string& name = game.get_string(summary ? "summary_llm_api_key" : "llm_api_key");
  return secrets_ && !name.empty() && secrets_->has(name);
}

}  // namespace ulana
