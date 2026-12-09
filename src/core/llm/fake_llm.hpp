// FakeLlm: answers from a script, records every request. A reply is a
// list of chunks streamed in order; `hold` keeps them until the test releases them (to switch
// characters, end or react in the middle of a stream). A responder function can build the reply
// from the request (to assert on the prompt). Thread-safe; events are delivered on the caller's
// thread (stream()) or the test's thread (release()).
#pragma once

#include <deque>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "core/llm/llm_client.hpp"

namespace ulana::llm {

struct FakeReply {
  std::vector<std::string> chunks;  // joined for complete()
  std::optional<Error> error;       // instead of chunks (after `chunks_before_error` chunks)
  std::size_t chunks_before_error = 0;
  bool hold = false;                // keep the chunks until release()
  std::string model = "fake-model";
};

class FakeLlm final : public ILlmClient {
 public:
  // Replies in order, by request tag first ("reply", "summary", ...), then any tag.
  void script(FakeReply r, std::string tag = "") {
    std::lock_guard lock(mu_);
    scripted_.push_back({std::move(tag), std::move(r)});
  }
  void say(std::string text, std::string tag = "reply") {
    FakeReply r;
    r.chunks = {std::move(text)};
    script(std::move(r), std::move(tag));
  }
  void set_responder(std::function<FakeReply(const Request&)> f) {
    std::lock_guard lock(mu_);
    responder_ = std::move(f);
  }

  void stream(Request request, std::function<void(const Event&)> on_event, CancelToken cancel) override {
    FakeReply r = next(request);
    Pending p{std::move(r), std::move(on_event), std::move(cancel), 0};
    if (p.reply.hold) {
      std::lock_guard lock(mu_);
      pending_.push_back(std::move(p));
      return;
    }
    deliver(p, SIZE_MAX);
  }

  Expected<std::string, Error> complete(Request request, CancelToken cancel) override {
    FakeReply r = next(request);
    if (cancel.cancelled()) return unexpected(Error{Error::Code::Cancelled, 0, ""});
    if (r.error) return unexpected(*r.error);
    std::string all;
    for (const auto& c : r.chunks) all += c;
    if (all.empty()) return unexpected(Error{Error::Code::Empty, 0, "empty answer"});
    return all;
  }

  Expected<ServerInfo, Error> test(const Connection& conn) override {
    std::lock_guard lock(mu_);
    if (test_error) return unexpected(*test_error);
    ServerInfo i;
    i.model = conn.model.empty() ? "fake-model" : conn.model;
    i.models = {i.model};
    i.context_size = context_size;
    return i;
  }
  std::optional<int> count_tokens(const Connection&, const std::string& text) override {
    if (!exact_tokens) return std::nullopt;
    return static_cast<int>(text.size() / 4);
  }

  // Delivers up to `n` held chunks of the oldest held stream (then its Done when all are out).
  void release(std::size_t n = SIZE_MAX) {
    Pending p;
    {
      std::lock_guard lock(mu_);
      if (pending_.empty()) return;
      p = std::move(pending_.front());
      pending_.pop_front();
    }
    const bool finished = deliver(p, n);
    if (!finished) {
      std::lock_guard lock(mu_);
      pending_.push_front(std::move(p));
    }
  }
  std::size_t held() const {
    std::lock_guard lock(mu_);
    return pending_.size();
  }
  std::vector<Request> requests() const {
    std::lock_guard lock(mu_);
    return requests_;
  }
  std::size_t request_count(std::string_view tag = "") const {
    std::lock_guard lock(mu_);
    std::size_t n = 0;
    for (const auto& r : requests_)
      if (tag.empty() || r.tag == tag) ++n;
    return n;
  }

  std::optional<Error> test_error;
  std::optional<int> context_size;
  bool exact_tokens = false;

 private:
  struct Pending {
    FakeReply reply;
    std::function<void(const Event&)> on_event;
    CancelToken cancel;
    std::size_t sent = 0;
  };

  FakeReply next(const Request& request) {
    std::lock_guard lock(mu_);
    requests_.push_back(request);
    if (responder_) return responder_(request);
    for (auto it = scripted_.begin(); it != scripted_.end(); ++it) {
      if (it->first == request.tag) {
        FakeReply r = std::move(it->second);
        scripted_.erase(it);
        return r;
      }
    }
    for (auto it = scripted_.begin(); it != scripted_.end(); ++it) {
      if (it->first.empty()) {
        FakeReply r = std::move(it->second);
        scripted_.erase(it);
        return r;
      }
    }
    return FakeReply{{}, Error{Error::Code::Empty, 0, "no scripted reply"}};
  }

  // Sends up to `n` chunks; true when the stream ended (Done / Error / cancelled).
  static bool deliver(Pending& p, std::size_t n) {
    std::size_t sent_now = 0;
    const std::size_t limit = p.reply.error ? p.reply.chunks_before_error : p.reply.chunks.size();
    while (p.sent < limit && sent_now < n) {
      if (p.cancel.cancelled()) return true;
      Event e;
      e.kind = Event::Kind::Token;
      e.text = p.reply.chunks[p.sent];
      p.on_event(e);
      ++p.sent;
      ++sent_now;
    }
    if (p.sent < limit) return false;
    if (p.cancel.cancelled()) return true;
    Event end;
    if (p.reply.error) {
      end.kind = Event::Kind::Error;
      end.error = *p.reply.error;
    } else {
      end.kind = Event::Kind::Done;
      end.model = p.reply.model;
    }
    p.on_event(end);
    return true;
  }

  mutable std::mutex mu_;
  std::deque<std::pair<std::string, FakeReply>> scripted_;
  std::function<FakeReply(const Request&)> responder_;
  std::deque<Pending> pending_;
  std::vector<Request> requests_;
};

}  // namespace ulana::llm
