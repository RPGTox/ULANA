// A game protocol transport: it carries whole JSON texts, one
// message each, and never parses them. WebSocket and the file bridge implement it; tests use the in-memory pair.
// Callbacks are delivered on the UI thread (the implementation posts them). OS-free.
#pragma once

#include <functional>
#include <string>

namespace ulana::protocol {

class ITransport {
 public:
  virtual ~ITransport() = default;
  virtual bool start(std::string* error) = 0;  // listen / open the bridge folders
  virtual void stop() = 0;
  // Queued; the file bridge batches. Replies may be flushed at once.
  virtual void send(std::string json, bool urgent = false) = 0;
  // Positions are coalesced: a newer update replaces one not yet sent.
  virtual void send_positions(std::string json) { send(std::move(json)); }
  // Called by the owner on every UI tick (batch flush, polling fallback); default nothing.
  virtual void tick() {}
  // Closes the current game connection (refusal, busy); the transport keeps listening.
  virtual void drop_client() {}
  virtual std::string describe() const = 0;  // "WebSocket 127.0.0.1:47613", "file bridge <folder>"

  std::function<void(std::string json)> on_message;
  std::function<void(bool connected, std::string detail)> on_connection;
};

}  // namespace ulana::protocol
