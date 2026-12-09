// In-memory transport pair for tests: ULANA's side is an ITransport; the "game" side sends text
// in and reads what ULANA sent. Everything is synchronous: send() on one side is seen at once on the other.
#pragma once

#include <deque>
#include <string>
#include <vector>

#include "core/protocol/transport.hpp"

namespace ulana::protocol {

class MemoryTransport final : public ITransport {
 public:
  bool start(std::string*) override {
    started = true;
    return true;
  }
  void stop() override { started = false; }
  void send(std::string json, bool) override { sent.push_back(std::move(json)); }
  void send_positions(std::string json) override { sent.push_back(std::move(json)); }
  void drop_client() override {
    dropped = true;
    connected = false;
  }
  std::string describe() const override { return "memory"; }

  // The game side.
  void connect() {
    connected = true;
    dropped = false;
    if (on_connection) on_connection(true, "memory");
  }
  void disconnect() {
    connected = false;
    if (on_connection) on_connection(false, "closed");
  }
  void deliver(std::string json) {
    if (on_message) on_message(std::move(json));
  }
  std::vector<std::string> take() {
    std::vector<std::string> out(sent.begin(), sent.end());
    sent.clear();
    return out;
  }

  bool started = false;
  bool connected = false;
  bool dropped = false;
  std::deque<std::string> sent;
};

}  // namespace ulana::protocol
