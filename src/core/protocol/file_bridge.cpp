#include "core/protocol/file_bridge.hpp"

#include <algorithm>
#include <format>

#include <nlohmann/json.hpp>

#include "core/log/log.hpp"

namespace ulana::protocol {

namespace {
// "<session>_<seq6>.json" -> seq (-1 when the name is not one).
std::int64_t seq_of(const std::string& name, std::string* session = nullptr) {
  if (name.size() < 12 || !name.ends_with(".json")) return -1;
  const std::string stem = name.substr(0, name.size() - 5);
  const auto us = stem.rfind('_');
  if (us == std::string::npos || us == 0) return -1;
  const std::string digits = stem.substr(us + 1);
  if (digits.size() < 6 || !std::all_of(digits.begin(), digits.end(), [](char c) { return c >= '0' && c <= '9'; })) return -1;
  if (session) *session = stem.substr(0, us);
  return std::stoll(digits);
}
}  // namespace

FileBridgeTransport::FileBridgeTransport(IFileSystem& fs, const IClock& clock, INetwork* network, Post post, std::filesystem::path folder,
                                         Timing timing)
    : fs_(fs), clock_(clock), network_(network), post_(std::move(post)), folder_(std::move(folder)), timing_(timing) {}

FileBridgeTransport::~FileBridgeTransport() {
  *alive_ = false;
  stop();
}

bool FileBridgeTransport::start(std::string* error) {
  for (const auto& d : {in_dir(), out_dir()}) {
    if (auto r = fs_.create_directories(d, "protocol"); !r) {
      if (error) *error = "the file bridge folder " + folder_.generic_string() + " is not writable (" + r.error().detail + ")";
      return false;
    }
  }
  if (network_) {
    std::weak_ptr<bool> alive = alive_;
    watcher_ = network_->watch(in_dir(), [this, alive] {
      if (!post_) return;
      post_([this, alive] {
        if (auto a = alive.lock(); a && *a) {
          dirty_ = true;
          scan();
        }
      });
    });
  }
  if (!watcher_) next_poll_ = clock_.now() + timing_.poll;
  started_ = true;
  scan();  // files written while ULANA was away
  return true;
}

void FileBridgeTransport::stop() {
  if (watcher_) watcher_->stop();
  watcher_.reset();
  started_ = false;
}

void FileBridgeTransport::send(std::string json, bool urgent) {
  out_queue_.push_back(std::move(json));
  if (urgent) flush();
  else if (!flush_at_) flush_at_ = clock_.now() + timing_.batch;
}

void FileBridgeTransport::send_positions(std::string json) {
  out_positions_ = std::move(json);  // The latest only
  if (!flush_at_) flush_at_ = clock_.now() + timing_.batch;
}

void FileBridgeTransport::flush() {
  flush_at_.reset();
  if (out_queue_.empty() && !out_positions_) return;
  std::string body = "[";
  bool first = true;
  for (auto& m : out_queue_) {
    body += (first ? "" : ",") + m;
    first = false;
  }
  if (out_positions_) body += (first ? "" : ",") + *out_positions_;
  body += "]";
  out_queue_.clear();
  out_positions_.reset();
  const std::string session = session_.empty() ? std::string("none") : session_;
  const auto path = out_dir() / std::format("{}_{:06}.json", session, ++out_seq_);
  if (auto r = fs_.write_atomic(path, body, "protocol"); !r) {
    log::error("protocol", "file bridge: {} not written: {}", path.generic_string(), r.error().detail);
    return;
  }
  ++files_out_;
  out_times_.push_back(clock_.now());
}

void FileBridgeTransport::tick() {
  const auto now = clock_.now();
  if (flush_at_ && now >= *flush_at_) flush();
  if (next_poll_ && now >= *next_poll_) {
    next_poll_ = now + timing_.poll;
    scan();
  } else if (dirty_) {
    scan();  // a file seen incomplete: tried again
  }
}

std::optional<SteadyTime> FileBridgeTransport::next_deadline() const {
  std::optional<SteadyTime> d = flush_at_;
  if (next_poll_ && (!d || *next_poll_ < *d)) d = next_poll_;
  return d;
}

void FileBridgeTransport::scan() {
  if (!started_) return;
  dirty_ = false;
  auto entries = fs_.list(in_dir());
  if (!entries) return;
  std::vector<std::filesystem::path> files;
  for (const auto& e : *entries)
    if (!e.is_directory && seq_of(e.path.filename().string()) >= 0) files.push_back(e.path);
  // In the game's order: session, then seq.
  std::sort(files.begin(), files.end(), [](const auto& a, const auto& b) {
    std::string sa, sb;
    const auto qa = seq_of(a.filename().string(), &sa), qb = seq_of(b.filename().string(), &sb);
    return sa != sb ? sa < sb : qa < qb;
  });
  std::set<std::string> held;  // sessions with a file not ready: their later files wait (order within a session)
  for (const auto& f : files) {
    const std::string name = f.filename().string();
    std::string session;
    (void)seq_of(name, &session);
    if (held.contains(session)) continue;
    if (in_seen_.contains(name)) {
      (void)fs_.remove(f, "protocol");
      continue;
    }
    const auto before = fs_.stat(f);
    auto text = fs_.read_text(f);
    const auto after = fs_.stat(f);
    if (!before || !text || !after || before->size != after->size || after->size != text->size()) {
      dirty_ = true;  // being written: next time
      held.insert(session);  // never out of order
      continue;
    }
    auto arr = nlohmann::json::parse(*text, nullptr, false);
    if (!arr.is_array()) {
      dirty_ = true;  // empty or partial: retried until it parses
      held.insert(session);
      continue;
    }
    in_seen_.insert(name);
    (void)fs_.remove(f, "protocol");
    ++files_in_;
    in_times_.push_back(clock_.now());
    for (const auto& e : arr) take(e.dump());
  }
}

void FileBridgeTransport::take(const std::string& text) {
  auto e = nlohmann::json::parse(text, nullptr, false);
  if (e.is_object()) {
    const std::string type = e.value("type", std::string());
    const auto& d = e.contains("data") && e["data"].is_object() ? e["data"] : nlohmann::json::object();
    if (type == "hello_ULANA") {
      const std::string session = d.value("game_session", std::string());
      if (!session.empty() && session != session_) {
        clear_other_sessions(session);
        session_ = session;
        out_seq_ = 0;
      }
      if (!connected_) {
        connected_ = true;
        if (on_connection) on_connection(true, "file bridge " + folder_.generic_string());
      }
    } else if (type == "heartbeat" && d.contains("last_read") && d["last_read"].is_number_integer()) {
      delete_out_up_to(d["last_read"].get<std::int64_t>());
    } else if (type == "game_session") {
      const std::string session = d.value("game_session", std::string());
      if (!session.empty() && session != session_) {
        clear_other_sessions(session);
        session_ = session;
        out_seq_ = 0;
      }
    }
  }
  if (!connected_) {
    // Anything but hello first: the link refuses it; the bridge counts it as a connection for that answer.
    connected_ = true;
    if (on_connection) on_connection(true, "file bridge " + folder_.generic_string());
  }
  if (on_message) on_message(text);
}

void FileBridgeTransport::clear_other_sessions(const std::string& session) {
  // Nothing of an older session is ever read again.
  for (const auto& dir : {in_dir(), out_dir()}) {
    auto entries = fs_.list(dir);
    if (!entries) continue;
    for (const auto& e : *entries) {
      std::string s;
      if (!e.is_directory && seq_of(e.path.filename().string(), &s) >= 0 && s != session) (void)fs_.remove(e.path, "protocol");
    }
  }
  in_seen_.clear();
}

void FileBridgeTransport::delete_out_up_to(std::int64_t last_read) {
  auto entries = fs_.list(out_dir());
  if (!entries) return;
  for (const auto& e : *entries) {
    std::string s;
    const auto q = seq_of(e.path.filename().string(), &s);
    if (q >= 0 && s == session_ && q <= last_read) (void)fs_.remove(e.path, "protocol");
  }
}

void FileBridgeTransport::drop_client() {
  connected_ = false;
  flush();  // the refusal reaches the game
}

std::string FileBridgeTransport::describe() const { return "file bridge " + folder_.generic_string(); }

void FileBridgeTransport::count(std::deque<SteadyTime>& q) const {
  const auto now = clock_.now();
  while (!q.empty() && now - q.front() > std::chrono::seconds(10)) q.pop_front();
}

FileBridgeTransport::Counters FileBridgeTransport::counters() const {
  count(in_times_);
  count(out_times_);
  return {files_in_, files_out_, double(in_times_.size()) / 10.0, double(out_times_.size()) / 10.0};
}

// ---- MultiTransport ----

MultiTransport::MultiTransport(std::vector<std::unique_ptr<ITransport>> transports) : t_(std::move(transports)), open_(t_.size(), false) {
  for (std::size_t i = 0; i < t_.size(); ++i) wire(i);
}

void MultiTransport::wire(std::size_t i) {
  t_[i]->on_connection = [this, i](bool open, std::string detail) {
    open_[i] = open;
    if (open && active_ && *active_ != i && open_[*active_]) {
      // One game at a time: this transport is busy.
      t_[i]->send(nlohmann::json{{"type", "refused"}, {"id", "u_000000"}, {"reply_to", ""}, {"session", ""}, {"time", 0},
                                 {"data", {{"reason", "busy"}, {"detail", "Another game is connected to ULANA."}}}}
                      .dump(),
                  true);
      t_[i]->drop_client();
      open_[i] = false;
      return;
    }
    if (open) active_ = i;
    if (on_connection) on_connection(open, std::move(detail));
  };
  t_[i]->on_message = [this, i](std::string json) {
    if (active_ && *active_ != i && open_[*active_]) return;  // refused busy
    active_ = i;
    if (on_message) on_message(std::move(json));
  };
}

bool MultiTransport::start(std::string* error) {
  bool any = false;
  std::string errors;
  for (auto& t : t_) {
    std::string e;
    if (t->start(&e)) {
      any = true;
    } else {
      log::warn("protocol", "{} not started: {}", t->describe(), e);
      errors += (errors.empty() ? "" : "; ") + e;
    }
  }
  if (!any && error) *error = errors;
  return any;
}

void MultiTransport::stop() {
  for (auto& t : t_) t->stop();
}

void MultiTransport::send(std::string json, bool urgent) {
  if (active_) t_[*active_]->send(std::move(json), urgent);
}

void MultiTransport::send_positions(std::string json) {
  if (active_) t_[*active_]->send_positions(std::move(json));
}

void MultiTransport::tick() {
  for (auto& t : t_) t->tick();
}

void MultiTransport::drop_client() {
  if (!active_) return;
  t_[*active_]->drop_client();
  open_[*active_] = false;  // that game is gone: the next hello is served on whichever transport it comes
  active_.reset();
}

std::string MultiTransport::describe() const {
  std::string out;
  for (const auto& t : t_) out += (out.empty() ? "" : ", ") + t->describe();
  return out;
}

}  // namespace ulana::protocol
