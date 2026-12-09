#include "core/protocol/websocket.hpp"

#include <format>

#include "core/log/log.hpp"
#include "core/text.hpp"
#include "core/util/sha1.hpp"

namespace ulana::protocol {

namespace {
constexpr std::string_view kGuid = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";

std::string header_value(std::string_view head, std::string_view name) {
  std::size_t pos = 0;
  while (pos < head.size()) {
    const auto eol = head.find("\r\n", pos);
    const std::string_view line = head.substr(pos, eol == std::string_view::npos ? std::string_view::npos : eol - pos);
    const auto colon = line.find(':');
    if (colon != std::string_view::npos && ascii_lower(std::string(trim(line.substr(0, colon)))) == ascii_lower(std::string(name)))
      return std::string(trim(line.substr(colon + 1)));
    if (eol == std::string_view::npos) break;
    pos = eol + 2;
  }
  return {};
}

std::string http(const char* status) { return std::format("HTTP/1.1 {}\r\nContent-Length: 0\r\nConnection: close\r\n\r\n", status); }

// A canned refusal for a second game: the busy client gets it and is closed.
std::string busy_refusal() {
  return R"({"type":"refused","id":"u_000000","reply_to":null,"session":"","time":0,)"
         R"("data":{"reason":"busy","detail":"Another game is connected to ULANA."}})";
}
}  // namespace

std::string websocket_accept_key(std::string_view client_key) {
  const auto d = sha1(std::string(client_key) + std::string(kGuid));
  return base64_encode(std::string_view(reinterpret_cast<const char*>(d.data()), d.size()));
}

std::string websocket_frame(std::string_view payload, int opcode) {
  std::string f;
  f.push_back(static_cast<char>(0x80 | (opcode & 0x0F)));
  const std::uint64_t n = payload.size();
  if (n < 126) {
    f.push_back(static_cast<char>(n));
  } else if (n <= 0xFFFF) {
    f.push_back(static_cast<char>(126));
    f.push_back(static_cast<char>((n >> 8) & 0xFF));
    f.push_back(static_cast<char>(n & 0xFF));
  } else {
    f.push_back(static_cast<char>(127));
    for (int i = 7; i >= 0; --i) f.push_back(static_cast<char>((n >> (8 * i)) & 0xFF));
  }
  f.append(payload);
  return f;
}

WsSession::Out WsSession::feed(std::string_view bytes) {
  Out out;
  if (closed_) return out;
  buf_.append(bytes);
  if (!upgraded_) {
    const auto end = buf_.find("\r\n\r\n");
    if (end == std::string::npos) {
      if (buf_.size() > 16384) {
        out.to_send = http("431 Request Header Fields Too Large");
        out.close = true;
        out.error = "handshake too long";
        closed_ = true;
      }
      return out;
    }
    const std::string head = buf_.substr(0, end + 2);
    buf_.erase(0, end + 4);
    const auto first_eol = head.find("\r\n");
    const std::string request_line = head.substr(0, first_eol);
    const bool get = request_line.starts_with("GET ");
    const auto path_end = request_line.find(' ', 4);
    const std::string path = get && path_end != std::string::npos ? request_line.substr(4, path_end - 4) : std::string();
    const std::string key = header_value(head, "Sec-WebSocket-Key");
    const bool upgrade = ascii_lower(header_value(head, "Upgrade")) == "websocket";
    if (!get || !upgrade || key.empty()) {
      out.to_send = http("400 Bad Request");
      out.close = true;
      out.error = "not a WebSocket upgrade";
      closed_ = true;
      return out;
    }
    if (path != "/ulana/v1" && path != "/ulana/v1/") {
      out.to_send = http("404 Not Found");
      out.close = true;
      out.error = "unknown path " + path;
      closed_ = true;
      return out;
    }
    out.to_send = std::format("HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                              "Sec-WebSocket-Accept: {}\r\n\r\n",
                              websocket_accept_key(key));
    upgraded_ = true;
    out.upgraded = true;
  }
  parse_frames(out);
  return out;
}

void WsSession::parse_frames(Out& out) {
  while (!closed_) {
    if (buf_.size() < 2) return;
    const auto* p = reinterpret_cast<const unsigned char*>(buf_.data());
    const bool fin = (p[0] & 0x80) != 0;
    const int opcode = p[0] & 0x0F;
    const bool masked = (p[1] & 0x80) != 0;
    std::uint64_t len = p[1] & 0x7F;
    std::size_t pos = 2;
    if (len == 126) {
      if (buf_.size() < 4) return;
      len = (std::uint64_t(p[2]) << 8) | p[3];
      pos = 4;
    } else if (len == 127) {
      if (buf_.size() < 10) return;
      len = 0;
      for (int i = 0; i < 8; ++i) len = (len << 8) | p[2 + i];
      pos = 10;
    }
    auto fail = [&](const char* why, int code) {
      std::string payload;
      payload.push_back(static_cast<char>((code >> 8) & 0xFF));
      payload.push_back(static_cast<char>(code & 0xFF));
      out.to_send += websocket_frame(payload, 8);
      out.close = true;
      out.error = why;
      closed_ = true;
    };
    if (!masked) return fail("client frames must be masked", 1002);
    if (len > kMaxMessageBytes || message_.size() + len > kMaxMessageBytes) return fail("message too big", 1009);
    if (buf_.size() < pos + 4 + len) return;
    const unsigned char* mask = p + pos;
    std::string payload(static_cast<std::size_t>(len), '\0');
    for (std::size_t i = 0; i < len; ++i) payload[i] = static_cast<char>(p[pos + 4 + i] ^ mask[i % 4]);
    buf_.erase(0, pos + 4 + static_cast<std::size_t>(len));
    switch (opcode) {
      case 0x0:  // continuation
        if (!in_message_) return fail("continuation without a message", 1002);
        message_ += payload;
        break;
      case 0x1:  // text
        if (in_message_) return fail("new message inside a fragmented one", 1002);
        message_ = std::move(payload);
        in_message_ = true;
        break;
      case 0x2:
        return fail("binary frames are not used", 1003);
      case 0x8:
        out.to_send += websocket_frame({}, 8);
        out.close = true;
        out.error = "closed by the client";
        closed_ = true;
        return;
      case 0x9:
        out.to_send += websocket_frame(payload, 10);
        continue;
      case 0xA:
        continue;
      default:
        return fail("unknown opcode", 1002);
    }
    if (fin && in_message_) {
      out.messages.push_back(std::move(message_));
      message_.clear();
      in_message_ = false;
    }
  }
}

WebSocketTransport::WebSocketTransport(INetwork& net, Post post, int port) : net_(net), post_(std::move(post)), wanted_port_(port) {}

WebSocketTransport::~WebSocketTransport() {
  *alive_ = false;
  stop();
}

bool WebSocketTransport::start(std::string* error) {
  const int first = wanted_port_ > 0 ? wanted_port_ : kFirstPort;
  const int last = wanted_port_ > 0 ? wanted_port_ : kLastPort;
  std::string err;
  for (int p = first; p <= last; ++p) {
    auto l = net_.listener(p);
    if (!l) continue;
    l->on_accept = [this](std::shared_ptr<ITcpConnection> c) {
      std::lock_guard lock(mu_);
      conns_[c->id()] = Conn{c, {}};
    };
    l->on_data = [this](std::shared_ptr<ITcpConnection> c, std::string bytes) { on_data(c, std::move(bytes)); };
    l->on_closed = [this](std::shared_ptr<ITcpConnection> c) { on_closed(c); };
    if (l->start(&err)) {
      listener_ = std::move(l);
      port_ = p;
      log::info("protocol", "listening on ws://127.0.0.1:{}/ulana/v1", p);
      return true;
    }
  }
  if (error) *error = wanted_port_ > 0 ? std::format("port {} is in use ({})", wanted_port_, err)
                                       : std::format("ports {}..{} are all in use", kFirstPort, kLastPort);
  return false;
}

void WebSocketTransport::stop() {
  if (listener_) listener_->stop();
  listener_.reset();
  std::lock_guard lock(mu_);
  for (auto& [id, c] : conns_) c.tcp->close();
  conns_.clear();
  active_ = 0;
}

void WebSocketTransport::on_data(const std::shared_ptr<ITcpConnection>& c, std::string bytes) {
  std::vector<std::string> messages;
  bool became_active = false, closed_active = false;
  {
    std::lock_guard lock(mu_);
    auto it = conns_.find(c->id());
    if (it == conns_.end()) it = conns_.emplace(c->id(), Conn{c, {}}).first;
    auto out = it->second.ws.feed(bytes);
    if (!out.to_send.empty()) c->write(out.to_send);
    if (out.upgraded) {
      if (active_ != 0 && active_ != c->id()) {
        // One game at a time: the newcomer is refused, the first is not disturbed.
        c->write(websocket_frame(busy_refusal()));
        c->write(websocket_frame({}, 8));
        c->close();
        conns_.erase(it);
        return;
      }
      active_ = c->id();
      became_active = true;
    }
    if (c->id() == active_) messages = std::move(out.messages);
    if (out.close) {
      if (!out.error.empty()) log::info("protocol", "WebSocket connection closed: {}", out.error);
      c->close();
      if (active_ == c->id()) {
        active_ = 0;
        closed_active = true;
      }
      conns_.erase(c->id());
    }
  }
  auto alive = alive_;
  if (became_active)
    post_([this, alive] {
      if (*alive && on_connection) on_connection(true, describe());
    });
  for (auto& m : messages)
    post_([this, alive, m = std::move(m)]() mutable {
      if (*alive && on_message) on_message(std::move(m));
    });
  if (closed_active)
    post_([this, alive] {
      if (*alive && on_connection) on_connection(false, "closed");
    });
}

void WebSocketTransport::on_closed(const std::shared_ptr<ITcpConnection>& c) {
  bool was_active = false;
  {
    std::lock_guard lock(mu_);
    was_active = active_ == c->id();
    if (was_active) active_ = 0;
    conns_.erase(c->id());
  }
  auto alive = alive_;
  if (was_active)
    post_([this, alive] {
      if (*alive && on_connection) on_connection(false, "closed");
    });
}

void WebSocketTransport::send(std::string json, bool) {
  std::lock_guard lock(mu_);
  auto it = conns_.find(active_);
  if (it == conns_.end()) return;
  it->second.tcp->write(websocket_frame(json));
}

void WebSocketTransport::drop_client() {
  std::lock_guard lock(mu_);
  auto it = conns_.find(active_);
  if (it == conns_.end()) return;
  it->second.tcp->write(websocket_frame({}, 8));
  it->second.tcp->close();
  conns_.erase(it);
  active_ = 0;
}

std::string WebSocketTransport::describe() const { return std::format("WebSocket 127.0.0.1:{}", port_); }

}  // namespace ulana::protocol
