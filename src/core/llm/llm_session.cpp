#include "core/llm/llm_session.hpp"

#include <thread>

#include "core/log/log.hpp"

namespace ulana::llm {

Connection connection_from_settings(const SettingsStore& g, const SecretStore* secrets, bool summary) {
  Connection c;
  const bool separate = summary && g.get_bool("summary_llm_enabled") && !g.get_string("summary_llm_url").empty();
  c.base_url = separate ? g.get_string("summary_llm_url") : g.get_string("llm_url");
  c.model = separate ? g.get_string("summary_llm_model") : g.get_string("llm_model");
  c.params_json = separate ? g.get_string("summary_llm_params") : g.get_string("llm_params");
  const std::string& key_name = separate ? g.get_string("summary_llm_api_key") : g.get_string("llm_api_key");
  if (secrets && !key_name.empty()) {
    if (auto s = secrets->get(key_name)) c.api_key = std::string(s->reveal());
  }
  const std::string& sort = g.get_string("openrouter_provider_sort");
  c.provider_sort = sort == "none" ? std::string() : sort;
  c.first_token_timeout_s = static_cast<int>(g.get_int("llm_first_token_timeout_s"));
  return c;
}

ReplyStream::ReplyStream(engine::Engine& engine, ILlmClient& client, Request request, int retries,
                         std::chrono::milliseconds wait, Callbacks callbacks)
    : engine_(engine), client_(client), request_(std::move(request)), retries_left_(retries), wait_(wait), cb_(std::move(callbacks)) {}

std::shared_ptr<ReplyStream> ReplyStream::start(engine::Engine& engine, ILlmClient& client, Request request, int retries,
                                                std::chrono::milliseconds retry_wait, Callbacks callbacks) {
  std::shared_ptr<ReplyStream> s(new ReplyStream(engine, client, std::move(request), retries, retry_wait, std::move(callbacks)));
  s->attempt();
  return s;
}

void ReplyStream::attempt() {
  ++attempts_;
  cancel_ = CancelToken{};
  std::weak_ptr<ReplyStream> weak = weak_from_this();
  auto mailbox = engine_.mailbox();
  const CancelToken token = cancel_;
  // Client thread -> engine thread (through the mailbox: the engine may be gone). An event of a
  // cancelled attempt is dropped there.
  client_.stream(request_, [weak, mailbox, token](const Event& e) {
    if (token.cancelled()) return;
    mailbox->post_task([weak, token, e] {
      if (token.cancelled()) return;
      if (auto self = weak.lock()) self->on_event(e);
    });
  }, token);
}

void ReplyStream::on_event(const Event& e) {
  if (finished_ || cancelled_) return;
  if (e.kind == Event::Kind::Token) {
    got_text_ = true;
    if (cb_.token) cb_.token(e.text);
    return;
  }
  if (e.kind == Event::Kind::Done) {
    finished_ = true;
    Outcome o;
    o.attempts = attempts_;
    o.model = e.model;
    o.provider = e.provider;
    o.first_token_ms = e.first_token_ms;
    o.total_ms = e.total_ms;
    log::info("llm", "reply from {}{} - first word {:.0f} ms, total {:.0f} ms{}", e.model.empty() ? std::string("the model") : e.model,
              e.provider.empty() ? std::string() : " via " + e.provider, e.first_token_ms, e.total_ms,
              attempts_ > 1 ? " (attempt " + std::to_string(attempts_) + ")" : std::string());
    if (cb_.done) cb_.done(o);
    return;
  }
  // Error.
  log::warn("llm", "{} error: {}", request_.tag, e.error.detail);
  // Empty is not retried here: a reply cut to nothing by a stop string (the model began as the player)
  // would come back the same; the conversation asks again with the retry reminder instead.
  const bool retryable = !got_text_ && e.error.code != Error::Code::Auth && e.error.code != Error::Code::Cancelled &&
                         e.error.code != Error::Code::OnlyThinking && e.error.code != Error::Code::Empty;
  if (retryable && retries_left_ > 0) {
    --retries_left_;
    std::weak_ptr<ReplyStream> weak = weak_from_this();
    retry_timer_ = engine_.schedule_in(wait_, [weak] {
      if (auto self = weak.lock(); self && !self->cancelled_) self->attempt();
    });
    return;
  }
  finished_ = true;
  Outcome o;
  o.kind = Outcome::Kind::Failed;
  o.error = e.error;
  o.partial = got_text_;
  o.attempts = attempts_;
  if (cb_.done) cb_.done(o);
}

void ReplyStream::cancel() {
  if (cancelled_ || finished_) return;
  cancelled_ = true;
  cancel_.cancel();
  if (retry_timer_) engine_.cancel_timer(retry_timer_);
}

Expected<std::string, Error> complete_with_retries(ILlmClient& client, const Request& request, int attempts,
                                                   std::chrono::milliseconds wait, const CancelToken& cancel) {
  Error last{Error::Code::Empty, 0, "no attempt"};
  for (int i = 0; i < std::max(1, attempts); ++i) {
    if (cancel.cancelled()) return unexpected(Error{Error::Code::Cancelled, 0, ""});
    if (i > 0 && wait.count() > 0) {
      // Sleep in small steps so a cancel is seen at once.
      const auto until = std::chrono::steady_clock::now() + wait;
      while (std::chrono::steady_clock::now() < until) {
        if (cancel.cancelled()) return unexpected(Error{Error::Code::Cancelled, 0, ""});
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
      }
    }
    auto r = client.complete(request, cancel);
    if (r) {
      bool blank = true;
      for (char c : *r)
        if (c != ' ' && c != '\n' && c != '\r' && c != '\t') blank = false;
      if (!blank) return r;
      last = Error{Error::Code::Empty, 0, "empty answer"};
    } else {
      last = r.error();
      if (last.code == Error::Code::Auth || last.code == Error::Code::Cancelled || last.code == Error::Code::OnlyThinking)
        return unexpected(last);
    }
    log::warn("llm", "{} attempt {} failed: {}", request.tag, i + 1, last.detail);
  }
  return unexpected(last);
}

}  // namespace ulana::llm
