// File bridge transport:
// for sandboxed games that can only load and save files by name.
//
//   <transport folder>/ulana/to_ulana/<session>_<seq6>.json     written by the game; ULANA reads, then deletes
//   <transport folder>/ulana/from_ulana/<session>_<seq6>.json   written by ULANA (temp + rename); the game reads by name
//
// A file is a JSON array of envelopes in order. ULANA batches for batch_ms, flushes replies at once, keeps
// only the latest positions. New game files are noticed by the folder watcher, or a 100 ms poll when the
// platform cannot watch. A file is taken once it parses and its size did not change while it was read (the game may
// not write atomically); then it is deleted. The game's heartbeat.last_read lets ULANA delete its own files up to that
// seq; a hello with a new session clears older sessions' files. Writes only under the folder. OS-free.
#pragma once

#include <chrono>
#include <deque>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "core/clock.hpp"
#include "core/fs/fs.hpp"
#include "core/platform/network.hpp"
#include "core/protocol/transport.hpp"

namespace ulana::protocol {

struct FileBridgeTiming {
  std::chrono::milliseconds batch{100};
  std::chrono::milliseconds poll{100};   // when the folder cannot be watched
};

class FileBridgeTransport final : public ITransport {
 public:
  using Post = std::function<void(std::function<void()>)>;  // to the UI thread (watcher callbacks)
  using Timing = FileBridgeTiming;
  struct Counters {
    std::uint64_t files_in = 0, files_out = 0;  // since start
    double in_per_s = 0, out_per_s = 0;         // over the last 10 s
  };

  // `folder`: <transport folder>/ulana. `network` may be null (no watcher: polling).
  FileBridgeTransport(IFileSystem& fs, const IClock& clock, INetwork* network, Post post, std::filesystem::path folder,
                      Timing timing = {});
  ~FileBridgeTransport() override;

  bool start(std::string* error) override;
  void stop() override;
  void send(std::string json, bool urgent = false) override;
  void send_positions(std::string json) override;
  void tick() override;
  void drop_client() override;
  std::string describe() const override;

  const std::filesystem::path& folder() const { return folder_; }
  Counters counters() const;
  std::optional<SteadyTime> next_deadline() const;
  bool watching() const { return watcher_ != nullptr; }
  // Reads the incoming folder now (the watcher said something changed; tests).
  void scan();
  void flush();

 private:
  std::filesystem::path in_dir() const { return folder_ / "to_ulana"; }
  std::filesystem::path out_dir() const { return folder_ / "from_ulana"; }
  void take(const std::string& text);
  void clear_other_sessions(const std::string& session);
  void delete_out_up_to(std::int64_t last_read);
  void count(std::deque<SteadyTime>& q) const;

  IFileSystem& fs_;
  const IClock& clock_;
  INetwork* network_;
  Post post_;
  std::filesystem::path folder_;
  Timing timing_;
  std::unique_ptr<IFolderWatcher> watcher_;
  std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
  bool started_ = false;
  bool connected_ = false;  // a hello was taken and the client not dropped
  std::string session_;     // the game session of the files
  std::vector<std::string> out_queue_;
  std::optional<std::string> out_positions_;
  std::int64_t out_seq_ = 0;
  std::set<std::string> in_seen_;  // names taken this session (a failed delete never delivers twice)
  std::optional<SteadyTime> flush_at_;
  std::optional<SteadyTime> next_poll_;
  bool dirty_ = false;
  std::uint64_t files_in_ = 0, files_out_ = 0;
  mutable std::deque<SteadyTime> in_times_, out_times_;
};

// WebSocket and file bridges at once: the first transport a game says hello through serves it; a game on
// another one while one is served is refused busy there.
class MultiTransport final : public ITransport {
 public:
  explicit MultiTransport(std::vector<std::unique_ptr<ITransport>> transports);
  bool start(std::string* error) override;
  void stop() override;
  void send(std::string json, bool urgent = false) override;
  void send_positions(std::string json) override;
  void tick() override;
  void drop_client() override;
  std::string describe() const override;
  ITransport& at(std::size_t i) { return *t_[i]; }
  std::size_t size() const { return t_.size(); }

 private:
  void wire(std::size_t i);
  std::vector<std::unique_ptr<ITransport>> t_;
  std::vector<bool> open_;
  std::optional<std::size_t> active_;
};

}  // namespace ulana::protocol
