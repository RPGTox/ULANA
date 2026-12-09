// SPDX-License-Identifier: MIT
// Copyright (c) ULANA SDK contributors
//
// Envelope, ids, clocks, and the small SHA-1 / base64 needed by the WebSocket handshake.
#include "internal.hpp"

#include <chrono>
#include <cstdio>
#include <cstring>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace ulana_sdk {

std::int64_t now_ms() {
  using namespace std::chrono;
  return duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
}

std::int64_t mono_ms() {
  using namespace std::chrono;
  return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

std::string make_id(const std::string& session, std::uint64_t seq) {
  char buf[32];
  std::snprintf(buf, sizeof buf, "_%06llu", static_cast<unsigned long long>(seq));
  return session + buf;
}

bool parse_seq(const std::string& name, const std::string& session, std::uint64_t& seq) {
  std::string rest = name;
  if (rest.size() > 5 && rest.compare(rest.size() - 5, 5, ".json") == 0) rest.resize(rest.size() - 5);
  if (rest.size() < session.size() + 2 || rest.compare(0, session.size(), session) != 0 ||
      rest[session.size()] != '_')
    return false;
  const std::string digits = rest.substr(session.size() + 1);
  if (digits.size() < 6 || digits.size() > 18) return false;
  std::uint64_t v = 0;
  for (char c : digits) {
    if (c < '0' || c > '9') return false;
    v = v * 10 + static_cast<std::uint64_t>(c - '0');
  }
  seq = v;
  return true;
}

json make_envelope(const std::string& type, const std::string& id, const json& reply_to,
                   const std::string& session, json data) {
  json env = json::object();
  env["type"] = type;
  env["id"] = id;
  env["reply_to"] = reply_to;
  env["session"] = session;
  env["time"] = now_ms();
  env["data"] = data.is_object() ? std::move(data) : json::object();
  return env;
}

bool valid_envelope(const json& env) {
  if (!env.is_object()) return false;
  auto t = env.find("type");
  auto d = env.find("data");
  return t != env.end() && t->is_string() && d != env.end() && d->is_object();
}

bool valid_type(const char* type) {
  if (!type || !*type) return false;
  for (const char* p = type; *p; ++p)
    if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || *p == '_')) return false;
  return true;
}

std::string base64(const std::uint8_t* data, std::size_t size) {
  static const char* tbl = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string out;
  out.reserve((size + 2) / 3 * 4);
  std::size_t i = 0;
  for (; i + 2 < size; i += 3) {
    const std::uint32_t v = (std::uint32_t(data[i]) << 16) | (std::uint32_t(data[i + 1]) << 8) | data[i + 2];
    out += tbl[(v >> 18) & 63]; out += tbl[(v >> 12) & 63]; out += tbl[(v >> 6) & 63]; out += tbl[v & 63];
  }
  if (i + 1 == size) {
    const std::uint32_t v = std::uint32_t(data[i]) << 16;
    out += tbl[(v >> 18) & 63]; out += tbl[(v >> 12) & 63]; out += "==";
  } else if (i + 2 == size) {
    const std::uint32_t v = (std::uint32_t(data[i]) << 16) | (std::uint32_t(data[i + 1]) << 8);
    out += tbl[(v >> 18) & 63]; out += tbl[(v >> 12) & 63]; out += tbl[(v >> 6) & 63]; out += '=';
  }
  return out;
}

namespace {
inline std::uint32_t rol(std::uint32_t v, int n) { return (v << n) | (v >> (32 - n)); }
}  // namespace

// SHA-1 (FIPS 180-4), only for the WebSocket accept key.
void sha1(const std::uint8_t* data, std::size_t size, std::uint8_t out[20]) {
  std::uint32_t h[5] = {0x67452301u, 0xEFCDAB89u, 0x98BADCFEu, 0x10325476u, 0xC3D2E1F0u};
  std::vector<std::uint8_t> msg(data, data + size);
  const std::uint64_t bits = static_cast<std::uint64_t>(size) * 8;
  msg.push_back(0x80);
  while (msg.size() % 64 != 56) msg.push_back(0);
  for (int i = 7; i >= 0; --i) msg.push_back(static_cast<std::uint8_t>(bits >> (i * 8)));
  for (std::size_t off = 0; off < msg.size(); off += 64) {
    std::uint32_t w[80];
    for (int i = 0; i < 16; ++i)
      w[i] = (std::uint32_t(msg[off + 4 * i]) << 24) | (std::uint32_t(msg[off + 4 * i + 1]) << 16) |
             (std::uint32_t(msg[off + 4 * i + 2]) << 8) | std::uint32_t(msg[off + 4 * i + 3]);
    for (int i = 16; i < 80; ++i) w[i] = rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    std::uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
    for (int i = 0; i < 80; ++i) {
      std::uint32_t f, k;
      if (i < 20) { f = (b & c) | (~b & d); k = 0x5A827999u; }
      else if (i < 40) { f = b ^ c ^ d; k = 0x6ED9EBA1u; }
      else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDCu; }
      else { f = b ^ c ^ d; k = 0xCA62C1D6u; }
      const std::uint32_t t = rol(a, 5) + f + e + k + w[i];
      e = d; d = c; c = rol(b, 30); b = a; a = t;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e;
  }
  for (int i = 0; i < 5; ++i)
    for (int j = 0; j < 4; ++j) out[4 * i + j] = static_cast<std::uint8_t>(h[i] >> (24 - 8 * j));
}

std::string websocket_accept(const std::string& key) {
  const std::string s = key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
  std::uint8_t digest[20];
  sha1(reinterpret_cast<const std::uint8_t*>(s.data()), s.size(), digest);
  return base64(digest, 20);
}

std::uint32_t process_id() {
#ifdef _WIN32
  return static_cast<std::uint32_t>(GetCurrentProcessId());
#else
  return static_cast<std::uint32_t>(getpid());
#endif
}

int backoff_ms(int attempt) {
  if (attempt < 1) attempt = 1;
  if (attempt >= 5) return 10000;
  return 1000 << (attempt - 1);  // 1, 2, 4, 8 s, then capped at 10 s
}

}  // namespace ulana_sdk
