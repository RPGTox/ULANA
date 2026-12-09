// Engine: one thread owns the conversation state. Requests arrive through a queue
// from any thread; the conversation logic (IEngineLogic) handles them one by one on the engine
// thread. Immediate requests are always handled at once; an ordered request the logic
// cannot take in the current state is deferred and retried, in arrival order, after each state
// change. Workers (LLM streams, summaries, file writes) post their results back as tasks. Timers run
// on the engine clock. Tests drive everything with Threading::Manual + FakeClock + run_until_idle().
#pragma once

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <variant>

#include "core/clock.hpp"
#include "core/engine/commands.hpp"
#include "core/engine/requests.hpp"

namespace ulana::engine {

class IEngineLogic {
 public:
  struct Result {
    enum class Kind { Done, Defer, Ignored };
    Kind kind = Kind::Done;
    std::string why;   // Ignored: the reason sent back in the ack
    std::string code;  // The closed result code (codes.hpp); empty = done / refused:not_allowed
    std::vector<AckItem> items;  // list requests: one per character, in request order
    static Result done() { return {}; }
    static Result defer() { return {Kind::Defer, {}, {}, {}}; }
    static Result ignored(std::string why, std::string code = codes::kNotAllowed) {
      return {Kind::Ignored, std::move(why), std::move(code), {}};
    }
  };
  virtual ~IEngineLogic() = default;
  virtual Result handle(const Request& r) = 0;
  // Every request as it arrives, before any ordering or deferring (a start cancels the mic
  // wait at once even when it then waits for its turn).
  virtual void arrived(const Request&) {}
};

class Engine;

// A handle other threads keep to post tasks to an engine that may be gone (an LLM stream thread
// finishing after a game switch): posting after the engine is destroyed does nothing.
class EngineMailbox {
 public:
  void post_task(std::function<void()> task);

 private:
  friend class Engine;
  std::mutex mu_;
  Engine* engine_ = nullptr;
};

class Engine {
 public:
  enum class Threading { OwnThread, Manual };
  using TimerId = std::uint64_t;

  Engine(const IClock& clock, Threading threading);
  ~Engine();
  Engine(const Engine&) = delete;
  Engine& operator=(const Engine&) = delete;

  void set_logic(IEngineLogic* logic) { logic_ = logic; }
  void set_ack_handler(std::function<void(const Ack&)> f) { ack_ = std::move(f); }
  // Called (on the engine thread) after each new snapshot: the UI redraws what depends on it (participants).
  void set_snapshot_listener(std::function<void()> f) { on_snapshot_ = std::move(f); }

  // Any thread.
  void post(Request r);
  void post_task(std::function<void()> task);
  std::shared_ptr<EngineMailbox> mailbox() const { return mailbox_; }

  // Engine thread only.
  TimerId schedule(SteadyTime at, std::function<void()> fn);
  TimerId schedule_in(std::chrono::milliseconds d, std::function<void()> fn) { return schedule(clock_.now() + d, std::move(fn)); }
  void cancel_timer(TimerId id);
  void state_changed();  // the logic's state changed: retry deferred requests
  void publish(EngineSnapshot s);
  std::size_t deferred_count() const { return deferred_.size(); }

  // Any thread.
  std::shared_ptr<const EngineSnapshot> snapshot() const;

  void start();  // OwnThread: starts the thread (Manual: nothing)
  void stop();   // OwnThread: finishes the current item, joins

  // Manual: handles everything queued and every due timer, until nothing is left.
  void run_until_idle();

  const IClock& clock() const { return clock_; }

 private:
  using Item = std::variant<Request, std::function<void()>>;
  bool step();  // one item or one due timer; false when idle
  void handle_request(Request r, bool from_deferred);
  void retry_deferred();
  void send_ack(const Request& r, const IEngineLogic::Result& res);
  void thread_main();

  const IClock& clock_;
  Threading threading_;
  IEngineLogic* logic_ = nullptr;
  std::function<void(const Ack&)> ack_;

  mutable std::mutex mu_;
  std::condition_variable cv_;
  std::deque<Item> queue_;
  bool stop_ = false;
  std::thread thread_;

  // Engine thread only.
  std::deque<Request> deferred_;
  bool retrying_ = false;
  std::multimap<SteadyTime, std::pair<TimerId, std::function<void()>>> timers_;
  TimerId next_timer_ = 1;

  std::shared_ptr<EngineMailbox> mailbox_ = std::make_shared<EngineMailbox>();

  mutable std::mutex snap_mu_;
  std::shared_ptr<const EngineSnapshot> snapshot_ = std::make_shared<EngineSnapshot>();
  std::function<void()> on_snapshot_;
};

}  // namespace ulana::engine
