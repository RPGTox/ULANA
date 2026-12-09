// SPDX-License-Identifier: MIT
// Copyright (c) ULANA SDK contributors
//
// Private declarations of the ULANA C/C++ SDK (not part of the public API).
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "nlohmann/json.hpp"

namespace ulana_sdk {

using json = nlohmann::json;

// ---- envelope.cpp ----------------------------------------------------------------------------------------
std::int64_t now_ms();                    // wall clock, ms since epoch (envelope "time")
std::int64_t mono_ms();                   // monotonic clock, ms (timers)
std::string make_id(const std::string& session, std::uint64_t seq);  // <session>_<seq6>
bool parse_seq(const std::string& name, const std::string& session, std::uint64_t& seq);  // "<session>_<seq6>[.json]"
json make_envelope(const std::string& type, const std::string& id, const json& reply_to,
                   const std::string& session, json data);
bool valid_envelope(const json& env);     // has type / id / session / data, data an object
bool valid_type(const char* type);        // ^[A-Za-z_]+$
std::string base64(const std::uint8_t* data, std::size_t size);
void sha1(const std::uint8_t* data, std::size_t size, std::uint8_t out[20]);
std::string websocket_accept(const std::string& key);  // base64(sha1(key + RFC 6455 GUID))
std::uint32_t process_id();

// ---- transports ------------------------------------------------------------------------------------------
// Owned and used by the I/O thread only.
class Transport {
public:
  virtual ~Transport() = default;
  // Opens the transport; false with a detail ("connection_refused", "bridge_not_writable", ...).
  virtual bool open(std::string& detail) = 0;
  // Sends (WebSocket) or batches (file bridge) one envelope. "urgent" flushes a file batch at once.
  virtual bool send(const json& env, bool urgent) = 0;
  // Reads what has arrived (waits up to wait_ms on a socket); false = connection lost.
  virtual bool pump(std::vector<json>& in, int wait_ms) = 0;
  virtual void close() = 0;
  // How long the I/O thread may sleep between pumps (0 = pump blocks itself).
  virtual int idle_wait_ms() const = 0;
  // Called before sending hello (file bridge: look for the welcome among ULANA's files).
  virtual void begin_handshake(const std::string& hello_id) { (void)hello_id; }
  // welcome parameters (file bridge only).
  virtual void configure(int batch_ms, int poll_active_ms, int poll_idle_ms) {
    (void)batch_ms; (void)poll_active_ms; (void)poll_idle_ms;
  }
  virtual void set_active(bool active) { (void)active; }
  virtual void decorate_heartbeat(json& data) { (void)data; }
  virtual void set_session(const std::string& session) { (void)session; }
};

std::unique_ptr<Transport> make_websocket_transport(int port_first, int port_last);
std::unique_ptr<Transport> make_file_transport(const std::string& bridge_folder, const std::string& session);

// ---- testing hooks (used by tests/test_sdk.cpp only) ----------------------------------------------------
int backoff_ms(int attempt);              // 1-based failed attempt -> 1000, 2000, 4000, 8000, 10000, ...
void set_port_range_for_tests(int first, int last);  // 0, 0 = the protocol range 47613..47617

}  // namespace ulana_sdk
