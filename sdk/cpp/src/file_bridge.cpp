// SPDX-License-Identifier: MIT
// Copyright (c) ULANA SDK contributors
//
// File bridge transport (sandboxed games):
//   <bridge_folder>/ulana/to_ulana/<session>_<seq6>.json    written by the game (temp file + rename)
//   <bridge_folder>/ulana/from_ulana/<session>_<seq6>.json  written by ULANA, read by name, never deleted here
// Each file is a JSON array of envelopes. Outgoing messages are batched for batch_ms, positions coalesced.
#include "internal.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
#include <system_error>

namespace fs = std::filesystem;

namespace ulana_sdk {

namespace {

// UTF-8 <-> path, the same in C++17 and C++20 (char8_t).
fs::path utf8_path(const std::string& s) {
#if defined(__cpp_char8_t)
  return fs::path(std::u8string(s.begin(), s.end()));
#else
  return fs::u8path(s);
#endif
}

std::string utf8_name(const fs::path& p) {
  const auto u = p.filename().u8string();
  return std::string(u.begin(), u.end());
}

bool read_file(const fs::path& p, std::string& out) {
  std::ifstream f(p, std::ios::binary);
  if (!f) return false;
  std::ostringstream ss;
  ss << f.rdbuf();
  out = ss.str();
  return true;
}

// The file as an array of envelopes; false when missing, empty or not (yet) valid JSON = not ready.
bool read_batch(const fs::path& p, std::vector<json>& out) {
  std::string text;
  if (!read_file(p, text) || text.empty()) return false;
  json arr = json::parse(text, nullptr, false);
  if (arr.is_discarded() || !arr.is_array()) return false;
  out.clear();
  for (auto& e : arr)
    if (valid_envelope(e)) out.push_back(std::move(e));
  return true;
}

class FileTransport final : public Transport {
public:
  FileTransport(const std::string& folder, const std::string& session)
      : root_(utf8_path(folder) / "ulana"), to_(root_ / "to_ulana"), from_(root_ / "from_ulana"),
        session_(session) {}

  bool open(std::string& detail) override {
    std::error_code ec;
    fs::create_directories(to_, ec);
    fs::create_directories(from_, ec);
    // Writable? (a name ULANA never takes: not *.json)
    const fs::path probe = to_ / (".probe_" + session_ + ".tmp");
    {
      std::ofstream f(probe, std::ios::binary | std::ios::trunc);
      if (!f || !(f << "1")) {
        detail = "bridge_not_writable";
        return false;
      }
    }
    fs::remove(probe, ec);
    // Our files ULANA never took (an earlier attempt while it was away) are stale: drop them, keep numbering.
    std::uint64_t max_seq = out_seq_;
    for (const auto& seq_path : list(to_)) {
      max_seq = std::max(max_seq, seq_path.first);
      fs::remove(seq_path.second, ec);
    }
    out_seq_ = max_seq;
    batch_.clear();
    positions_ = json();
    batch_start_ = 0;
    next_read_ = 0;
    return true;
  }

  bool send(const json& env, bool urgent) override {
    if (env.value("type", "") == "positions") positions_ = env;
    else batch_.push_back(env);
    if (batch_start_ == 0) batch_start_ = mono_ms();
    if (urgent) return flush();
    return true;
  }

  bool pump(std::vector<json>& in, int) override {
    const std::int64_t now = mono_ms();
    if (batch_start_ != 0 && now - batch_start_ >= batch_ms_ && !flush()) return false;
    if (now >= next_read_) {
      if (handshake_) scan_handshake(in);
      if (!handshake_) read_next(in);
      next_read_ = now + ((active_ || handshake_) ? poll_active_ : poll_idle_);
    }
    return true;
  }

  void close() override { flush(); }

  int idle_wait_ms() const override { return 10; }

  void begin_handshake(const std::string& hello_id) override {
    handshake_ = true;
    hello_id_ = hello_id;
    checked_.clear();
    next_read_ = 0;
  }

  void configure(int batch_ms, int poll_active_ms, int poll_idle_ms) override {
    if (batch_ms >= 0) batch_ms_ = batch_ms;
    if (poll_active_ms > 0) poll_active_ = poll_active_ms;
    if (poll_idle_ms > 0) poll_idle_ = poll_idle_ms;
  }

  void set_active(bool active) override {
    if (active && !active_) next_read_ = std::min(next_read_, mono_ms() + poll_active_);
    active_ = active;
  }

  void decorate_heartbeat(json& data) override { data["last_read"] = last_read_; }

  void set_session(const std::string& session) override {
    flush();
    session_ = session;
    out_seq_ = 0;
    for (const auto& seq_path : list(to_)) out_seq_ = std::max(out_seq_, seq_path.first);
    in_next_ = 1;
    last_read_ = 0;
    checked_.clear();
  }

private:
  // The session's files in a folder, sorted by seq.
  std::vector<std::pair<std::uint64_t, fs::path>> list(const fs::path& dir) const {
    std::vector<std::pair<std::uint64_t, fs::path>> out;
    std::error_code ec;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
      const std::string name = utf8_name(it->path());
      std::uint64_t seq = 0;
      if (name.size() > 5 && name.compare(name.size() - 5, 5, ".json") == 0 && parse_seq(name, session_, seq))
        out.emplace_back(seq, it->path());
    }
    std::sort(out.begin(), out.end());
    return out;
  }

  bool flush() {
    if (batch_.empty() && positions_.is_null()) {
      batch_start_ = 0;
      return true;
    }
    json arr = json::array();
    for (auto& e : batch_) arr.push_back(e);
    if (!positions_.is_null()) arr.push_back(positions_);
    const std::string name = make_id(session_, out_seq_ + 1) + ".json";
    const fs::path tmp = to_ / (name + ".tmp");
    {
      std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
      if (!f) return false;
      f << arr.dump(-1, ' ', false, json::error_handler_t::replace);
      if (!f) return false;
    }
    std::error_code ec;
    fs::rename(tmp, to_ / name, ec);
    if (ec) {
      fs::remove(tmp, ec);
      return false;
    }
    ++out_seq_;
    batch_.clear();
    positions_ = json();
    batch_start_ = 0;
    return true;
  }

  void read_next(std::vector<json>& in) {
    std::vector<json> envs;
    while (read_batch(from_ / (make_id(session_, in_next_) + ".json"), envs)) {
      for (auto& e : envs) in.push_back(std::move(e));
      last_read_ = in_next_;
      ++in_next_;
    }
  }

  // Finds ULANA's answer to our hello among its files (its numbering may continue or restart).
  void scan_handshake(std::vector<json>& in) {
    std::uint64_t fallback_seq = 0;
    std::size_t fallback_at = 0;
    std::vector<json> fallback;
    for (const auto& seq_path : list(from_)) {
      if (checked_.count(seq_path.first)) continue;
      std::vector<json> envs;
      if (!read_batch(seq_path.second, envs)) continue;  // not ready yet
      checked_.insert(seq_path.first);
      for (std::size_t i = 0; i < envs.size(); ++i) {
        const std::string type = envs[i].value("type", "");
        if (type != "welcome" && type != "refused") continue;
        const auto rt = envs[i].find("reply_to");
        if (rt != envs[i].end() && rt->is_string() && *rt == hello_id_) {
          accept(seq_path.first, envs, i, in);
          return;
        }
        if ((rt == envs[i].end() || rt->is_null()) && seq_path.first >= in_next_ && fallback.empty()) {
          fallback_seq = seq_path.first;
          fallback_at = i;
          fallback = envs;
        }
      }
    }
    if (!fallback.empty()) accept(fallback_seq, fallback, fallback_at, in);
  }

  void accept(std::uint64_t seq, std::vector<json>& envs, std::size_t from, std::vector<json>& in) {
    for (std::size_t i = from; i < envs.size(); ++i) in.push_back(std::move(envs[i]));
    in_next_ = seq + 1;
    last_read_ = seq;
    handshake_ = false;
    checked_.clear();
  }

  fs::path root_, to_, from_;
  std::string session_;
  std::uint64_t out_seq_ = 0;   // last to_ulana file written
  std::uint64_t in_next_ = 1;   // next from_ulana file expected
  std::uint64_t last_read_ = 0; // last from_ulana file read
  std::vector<json> batch_;
  json positions_;
  std::int64_t batch_start_ = 0;
  int batch_ms_ = 100, poll_active_ = 50, poll_idle_ = 500;
  bool active_ = false;
  std::int64_t next_read_ = 0;
  bool handshake_ = false;
  std::string hello_id_;
  std::set<std::uint64_t> checked_;
};

}  // namespace

std::unique_ptr<Transport> make_file_transport(const std::string& bridge_folder, const std::string& session) {
  return std::make_unique<FileTransport>(bridge_folder, session);
}

}  // namespace ulana_sdk
