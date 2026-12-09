// A minimal RFC 6455 WebSocket server: the HTTP upgrade handshake and text frames for one local
// client. No extensions, no TLS (loopback only). WsSession is pure (bytes in, events out) so the framing is
// tested byte for byte; WebSocketTransport runs it over the platform's loopback TCP listener. OS-free.
#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include "core/platform/network.hpp"
#include "core/protocol/transport.hpp"

namespace ulana::protocol {

inline constexpr std::size_t kMaxMessageBytes = 16u << 20;
inline constexpr int kFirstPort = 47613;
inline constexpr int kLastPort = 47617;

// Accept key of the handshake: base64(SHA-1(key + RFC 6455 GUID)).
std::string websocket_accept_key(std::string_view client_key);
// A server frame (FIN set, not masked). opcode: 1 text, 8 close, 9 ping, 10 pong.
std::string websocket_frame(std::string_view payload, int opcode = 1);

// One connection's protocol state.
class WsSession {
 public:
  struct Out {
    std::string to_send;                // bytes to write back (handshake answer, pong, close)
    std::vector<std::string> messages;  // complete text messages
    bool upgraded = false;              // the handshake just completed
    bool close = false;                 // close the TCP connection after writing to_send
    std::string error;                  // why it closes (bad request, protocol error, too big)
  };
  Out feed(std::string_view bytes);
  bool open() const { return upgraded_ && !closed_; }

 private:
  void parse_frames(Out& out);
  std::string buf_;
  bool upgraded_ = false;
  bool closed_ = false;
  std::string message_;  // fragments of the current message
  bool in_message_ = false;
};

class WebSocketTransport final : public ITransport {
 public:
  using Post = std::function<void(std::function<void()>)>;  // runs a task on the UI thread
  // `port` 0 = the range 47613..47617 (first free), else that port only.
  WebSocketTransport(INetwork& net, Post post, int port);
  ~WebSocketTransport() override;

  bool start(std::string* error) override;
  void stop() override;
  void send(std::string json, bool urgent) override;
  void drop_client() override;
  std::string describe() const override;
  int port() const { return port_; }

 private:
  struct Conn {
    std::shared_ptr<ITcpConnection> tcp;
    WsSession ws;
  };
  void on_data(const std::shared_ptr<ITcpConnection>& c, std::string bytes);
  void on_closed(const std::shared_ptr<ITcpConnection>& c);

  INetwork& net_;
  Post post_;
  int wanted_port_;
  int port_ = 0;
  std::unique_ptr<ITcpListener> listener_;
  std::mutex mu_;
  std::map<std::uint64_t, Conn> conns_;
  std::uint64_t active_ = 0;  // the game's connection (0 = none)
  std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
};

}  // namespace ulana::protocol
