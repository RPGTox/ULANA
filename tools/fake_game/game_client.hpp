// Fake game: the game side of the protocol for conformance runs against a live ULANA. Raw
// control on purpose (no SDK): scenarios stop heartbeats, drop the connection, send invalid messages.
#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace ulana::fake_game {

class IGameClient {
 public:
  virtual ~IGameClient() = default;
  virtual bool connect(std::string* error) = 0;
  virtual void disconnect() = 0;
  virtual bool connected() const = 0;
  virtual bool send(const std::string& envelope) = 0;           // one envelope (JSON text)
  virtual void send_positions(const std::string& envelope) { send(envelope); }
  virtual std::vector<std::string> receive(int wait_ms) = 0;   // envelopes received (one JSON text each)
  virtual void flush() {}                                       // file bridge: write the batch now
  virtual std::string describe() const = 0;
  // File bridge only: files per second each way over the run.
  virtual std::string report() const { return {}; }
  // File bridge only: the last ULANA file read (heartbeat.last_read).
  virtual std::optional<std::int64_t> last_read() const { return std::nullopt; }
};

// WebSocket to 127.0.0.1, ports 47613..47617 in order (or one port), path /ulana/v1.
std::unique_ptr<IGameClient> make_ws_client(int port);
// File bridge: `folder` is the transport folder (the client uses <folder>/ulana/...).
std::unique_ptr<IGameClient> make_file_client(const std::filesystem::path& folder, const std::string& session, int batch_ms);

}  // namespace ulana::fake_game
