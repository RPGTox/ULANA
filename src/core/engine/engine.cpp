#include "core/engine/engine.hpp"

#include "core/log/log.hpp"

namespace ulana::engine {

void EngineMailbox::post_task(std::function<void()> task) {
  std::lock_guard lock(mu_);
  if (engine_) engine_->post_task(std::move(task));
}

Engine::Engine(const IClock& clock, Threading threading) : clock_(clock), threading_(threading) {
  mailbox_->engine_ = this;
}

Engine::~Engine() {
  {
    std::lock_guard lock(mailbox_->mu_);
    mailbox_->engine_ = nullptr;
  }
  stop();
}

void Engine::post(Request r) {
  {
    std::lock_guard lock(mu_);
    queue_.emplace_back(std::move(r));
  }
  cv_.notify_one();
}

void Engine::post_task(std::function<void()> task) {
  {
    std::lock_guard lock(mu_);
    queue_.emplace_back(std::move(task));
  }
  cv_.notify_one();
}

Engine::TimerId Engine::schedule(SteadyTime at, std::function<void()> fn) {
  const TimerId id = next_timer_++;
  timers_.emplace(at, std::make_pair(id, std::move(fn)));
  cv_.notify_one();
  return id;
}

void Engine::cancel_timer(TimerId id) {
  for (auto it = timers_.begin(); it != timers_.end(); ++it) {
    if (it->second.first == id) {
      timers_.erase(it);
      return;
    }
  }
}

void Engine::send_ack(const Request& r, const IEngineLogic::Result& res) {
  if (r.id.empty() || !ack_) return;
  const bool done = res.kind == IEngineLogic::Result::Kind::Done;
  std::string code = res.code;
  if (code.empty()) code = done ? codes::kDone : codes::kNotAllowed;
  ack_(Ack{r.id, done, res.why, std::move(code), res.items});
}

void Engine::handle_request(Request r, bool from_deferred) {
  if (!logic_) return;
  if (!from_deferred) logic_->arrived(r);
  const bool immediate = is_immediate(r.body);
  // Order of ordered requests: one that arrives while others wait, waits behind them.
  if (!immediate && !from_deferred && !deferred_.empty()) {
    deferred_.push_back(std::move(r));
    return;
  }
  IEngineLogic::Result res = logic_->handle(r);
  // A request that must wait (an add that starts a conversation while the last one is being saved) waits in order,
  // whatever its lane; it is retried when the state changes.
  if (res.kind == IEngineLogic::Result::Kind::Defer) {
    if (from_deferred)
      deferred_.push_front(std::move(r));
    else
      deferred_.push_back(std::move(r));
    return;
  }
  if (res.kind == IEngineLogic::Result::Kind::Ignored) log::info("engine", "{} ignored: {}", request_name(r.body), res.why);
  send_ack(r, res);
}

void Engine::state_changed() {
  if (retrying_) return;  // retry_deferred is already looping
  retry_deferred();
}

void Engine::retry_deferred() {
  retrying_ = true;
  while (!deferred_.empty()) {
    Request r = std::move(deferred_.front());
    deferred_.pop_front();
    const std::size_t before = deferred_.size();
    handle_request(std::move(r), true);
    if (deferred_.size() > before) break;  // still waiting: keep the order, stop here
  }
  retrying_ = false;
}

void Engine::publish(EngineSnapshot s) {
  {
    std::lock_guard lock(snap_mu_);
    s.version = snapshot_->version + 1;
    snapshot_ = std::make_shared<const EngineSnapshot>(std::move(s));
  }
  if (on_snapshot_) on_snapshot_();
}

std::shared_ptr<const EngineSnapshot> Engine::snapshot() const {
  std::lock_guard lock(snap_mu_);
  return snapshot_;
}

bool Engine::step() {
  // Due timers first (they are time-ordered and never starve requests: at most one per step).
  if (!timers_.empty() && timers_.begin()->first <= clock_.now()) {
    auto fn = std::move(timers_.begin()->second.second);
    timers_.erase(timers_.begin());
    fn();
    return true;
  }
  Item item;
  {
    std::lock_guard lock(mu_);
    if (queue_.empty()) return false;
    item = std::move(queue_.front());
    queue_.pop_front();
  }
  if (auto* r = std::get_if<Request>(&item)) {
    handle_request(std::move(*r), false);
  } else {
    std::get<std::function<void()>>(item)();
  }
  return true;
}

void Engine::run_until_idle() {
  while (step()) {
  }
}

void Engine::start() {
  if (threading_ != Threading::OwnThread || thread_.joinable()) return;
  stop_ = false;
  thread_ = std::thread([this] { thread_main(); });
}

void Engine::stop() {
  if (!thread_.joinable()) return;
  {
    std::lock_guard lock(mu_);
    stop_ = true;
  }
  cv_.notify_all();
  thread_.join();
}

void Engine::thread_main() {
  for (;;) {
    while (step()) {
      std::lock_guard lock(mu_);
      if (stop_) return;
    }
    std::unique_lock lock(mu_);
    if (stop_) return;
    if (!queue_.empty()) continue;
    if (timers_.empty()) {
      cv_.wait(lock, [this] { return stop_ || !queue_.empty(); });
    } else {
      const auto wait = timers_.begin()->first - clock_.now();
      cv_.wait_for(lock, std::max(wait, SteadyTime::duration::zero()), [this] { return stop_ || !queue_.empty(); });
    }
  }
}

}  // namespace ulana::engine
