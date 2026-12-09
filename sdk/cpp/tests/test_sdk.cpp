// SPDX-License-Identifier: MIT
// Copyright (c) ULANA SDK contributors
//
// Tests of the C/C++ SDK against a fake ULANA written here: a loopback WebSocket server on
// 47613..47617 and the ULANA side of a file bridge in a temp folder. Self-contained assertion harness.
#include "ulana.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "internal.hpp"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
using sock_t = SOCKET;
static const sock_t kBad = INVALID_SOCKET;
static void close_sock(sock_t s) { closesocket(s); }
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
using sock_t = int;
static const sock_t kBad = -1;
static void close_sock(sock_t s) { ::close(s); }
#endif

#ifdef MSG_NOSIGNAL
static const int kSendFlags = MSG_NOSIGNAL;
#else
static const int kSendFlags = 0;
#endif

using ulana_sdk::json;
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

// ---- harness ----------------------------------------------------------------------------------------------
static int g_pass = 0, g_fail = 0;
#define CHECK(cond)                                                              \
  do {                                                                           \
    if (cond) {                                                                  \
      ++g_pass;                                                                  \
    } else {                                                                     \
      ++g_fail;                                                                  \
      std::printf("    FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);           \
    }                                                                            \
  } while (0)

static std::int64_t ms_since(Clock::time_point t) {
  return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - t).count();
}
static void sleep_ms(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

// ---- hook recorder ------------------------------------------------------------------------------------------
struct Rec {
  std::thread::id main = std::this_thread::get_id();
  bool wrong_thread = false;
  int calls = 0;
  std::vector<std::pair<std::string, json>> msgs;
  std::vector<std::pair<int, std::string>> pauses, blocks, states;
  std::vector<std::vector<std::string>> excepts;
  void seen() {
    ++calls;
    if (std::this_thread::get_id() != main) wrong_thread = true;
  }
  const json* find_msg(const std::string& type, const std::string& reply_to = std::string()) const {
    for (const auto& m : msgs)
      if (m.first == type && (reply_to.empty() || m.second.value("reply_to", "") == reply_to)) return &m.second;
    return nullptr;
  }
  bool has_state(int c, const std::string& prefix) const {
    for (const auto& s : states)
      if (s.first == c && s.second.compare(0, prefix.size(), prefix) == 0) return true;
    return false;
  }
};

static void h_pause(int on, const char* reason, void* user) {
  auto* r = static_cast<Rec*>(user);
  r->seen();
  r->pauses.emplace_back(on, reason ? reason : "");
}
static void h_block(int on, const char* reason, const char* const* except, void* user) {
  auto* r = static_cast<Rec*>(user);
  r->seen();
  r->blocks.emplace_back(on, reason ? reason : "");
  std::vector<std::string> ex;
  for (const char* const* p = except; p && *p; ++p) ex.emplace_back(*p);
  r->excepts.push_back(ex);
}
static void h_message(const char* type, const char* data, void* user) {
  auto* r = static_cast<Rec*>(user);
  r->seen();
  r->msgs.emplace_back(type, json::parse(data, nullptr, false));
}
static void h_state(int connected, const char* detail, void* user) {
  auto* r = static_cast<Rec*>(user);
  r->seen();
  r->states.emplace_back(connected, detail ? detail : "");
}

static ulana_config make_cfg(Rec& rec, const char* session, const char* caps) {
  ulana_config c{};
  c.game_id = "testgame";
  c.mod_version = "0.9";
  c.game_session = session;
  c.capabilities_json = caps;
  c.on_pause = h_pause;
  c.on_block_keys = h_block;
  c.on_message = h_message;
  c.on_state = h_state;
  c.user = &rec;
  return c;
}

static bool poll_until(ulana_t* u, const std::function<bool()>& pred, int timeout_ms) {
  const auto t0 = Clock::now();
  for (;;) {
    ulana_poll(u);
    if (pred()) return true;
    if (ms_since(t0) > timeout_ms) return false;
    sleep_ms(5);
  }
}

static json result_for(const json& env, int& useq) {
  json data = {{"code", "done"}, {"detail", ""}, {"items", json::array()}};
  const std::string type = env["type"];
  if (type == "add_character")
    for (const auto& c : env["data"]["characters"]) data["items"].push_back({{"who", c["name"]}, {"code", "done"}});
  if (type == "remove_character")
    for (const auto& w : env["data"]["who"]) data["items"].push_back({{"who", w}, {"code", "done"}});
  char id[32];
  std::snprintf(id, sizeof id, "u_%06d", ++useq);
  return {{"type", "result"}, {"id", id}, {"reply_to", env["id"]}, {"session", env["session"]},
          {"time", ulana_sdk::now_ms()}, {"data", data}};
}

static json ulana_env(const std::string& type, json data, const std::string& session, int& useq,
                      json reply_to = nullptr) {
  char id[32];
  std::snprintf(id, sizeof id, "u_%06d", ++useq);
  return {{"type", type}, {"id", id}, {"reply_to", reply_to}, {"session", session},
          {"time", ulana_sdk::now_ms()}, {"data", std::move(data)}};
}

static bool is_game_id(const std::string& id, const std::string& session) {
  std::uint64_t seq = 0;
  return id.size() == session.size() + 7 && ulana_sdk::parse_seq(id, session, seq) && seq >= 1;
}

// ---- fake ULANA, WebSocket --------------------------------------------------------------------------------
class FakeWs {
public:
  int port = 0;
  std::atomic<int> connections{0}, pongs{0};
  std::atomic<bool> silent{false}, refuse_version{false};

  bool start() {
#ifdef _WIN32
    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);
#endif
    for (int p = 47613; p <= 47617; ++p) {
      sock_t s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
#ifndef _WIN32
      int one = 1;
      setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
#endif
      sockaddr_in a{};
      a.sin_family = AF_INET;
      a.sin_port = htons(static_cast<unsigned short>(p));
      a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
      if (bind(s, reinterpret_cast<sockaddr*>(&a), sizeof a) == 0 && listen(s, 4) == 0) {
        ls_ = s;
        port = p;
        th_ = std::thread([this] { run(); });
        return true;
      }
      close_sock(s);
    }
    return false;
  }
  void shutdown_all() {
    quit_ = true;
    if (th_.joinable()) th_.join();
    if (ls_ != kBad) close_sock(ls_);
  }
  void reset(json welcome) {
    std::lock_guard<std::mutex> lk(m_);
    got_.clear();
    welcome_ = std::move(welcome);
    silent = false;
    refuse_version = false;
    connections = 0;
    pongs = 0;
  }
  std::vector<json> got() {
    std::lock_guard<std::mutex> lk(m_);
    return got_;
  }
  std::vector<json> got_of(const std::string& type) {
    std::vector<json> out;
    for (auto& e : got())
      if (e.value("type", "") == type) out.push_back(e);
    return out;
  }
  void drop() { drop_ = true; }
  void send(const std::string& type, json data, bool fragmented = false) {
    std::string text;
    {
      std::lock_guard<std::mutex> lk(m_);
      text = ulana_env(type, std::move(data), session_, useq_).dump();
    }
    if (!fragmented) {
      send_frame(0x1, true, text);
      return;
    }
    const std::size_t a = text.size() / 3, b = 2 * text.size() / 3;
    send_frame(0x1, false, text.substr(0, a));
    send_frame(0x9, true, "ping!");  // control frame in the middle of a fragmented message
    send_frame(0x0, false, text.substr(a, b - a));
    send_frame(0x0, true, text.substr(b));
  }

private:
  void send_frame(int op, bool fin, const std::string& payload) {
    std::string f;
    f += static_cast<char>((fin ? 0x80 : 0) | op);
    const std::size_t n = payload.size();
    if (n < 126) {
      f += static_cast<char>(n);
    } else if (n <= 0xFFFF) {
      f += static_cast<char>(126);
      f += static_cast<char>(n >> 8);
      f += static_cast<char>(n & 0xFF);
    } else {
      f += static_cast<char>(127);
      for (int i = 7; i >= 0; --i) f += static_cast<char>((static_cast<std::uint64_t>(n) >> (8 * i)) & 0xFF);
    }
    f += payload;
    std::lock_guard<std::mutex> lk(send_m_);
    if (cs_ != kBad) ::send(cs_, f.data(), static_cast<int>(f.size()), kSendFlags);
  }
  void send_env(const json& env) { send_frame(0x1, true, env.dump()); }

  void run() {
    while (!quit_) {
      fd_set set;
      FD_ZERO(&set);
      FD_SET(ls_, &set);
      timeval tv{0, 50000};
      if (select(static_cast<int>(ls_) + 1, &set, nullptr, nullptr, &tv) <= 0) continue;
      sock_t c = accept(ls_, nullptr, nullptr);
      if (c == kBad) continue;
      ++connections;
      serve(c);
    }
  }

  void serve(sock_t c) {
    std::string buf;
    char tmp[65536];
    auto read_some = [&](int timeout_ms) -> int {
      fd_set set;
      FD_ZERO(&set);
      FD_SET(c, &set);
      timeval tv{0, timeout_ms * 1000};
      const int r = select(static_cast<int>(c) + 1, &set, nullptr, nullptr, &tv);
      if (r <= 0) return r;
      const int n = recv(c, tmp, sizeof tmp, 0);
      if (n <= 0) return -1;
      buf.append(tmp, static_cast<std::size_t>(n));
      return n;
    };
    // HTTP upgrade
    while (buf.find("\r\n\r\n") == std::string::npos) {
      if (quit_ || read_some(50) < 0) {
        close_sock(c);
        return;
      }
    }
    const std::size_t end = buf.find("\r\n\r\n");
    const std::string head = buf.substr(0, end);
    buf.erase(0, end + 4);
    std::string key;
    const std::size_t k = head.find("Sec-WebSocket-Key:");
    if (k != std::string::npos) {
      std::size_t a = k + 18;
      while (head[a] == ' ') ++a;
      key = head.substr(a, head.find("\r\n", a) - a);
    }
    path_ok_ = head.compare(0, 18, "GET /ulana/v1 HTTP") == 0;
    const std::string resp = "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                             "Sec-WebSocket-Accept: " + ulana_sdk::websocket_accept(key) + "\r\n\r\n";
    ::send(c, resp.data(), static_cast<int>(resp.size()), kSendFlags);
    {
      std::lock_guard<std::mutex> lk(send_m_);
      cs_ = c;
    }
    bool open = true;
    while (open && !quit_ && !drop_) {
      if (read_some(20) < 0) break;
      for (;;) {  // client frames: masked
        if (buf.size() < 2) break;
        const auto* p = reinterpret_cast<const std::uint8_t*>(buf.data());
        const int op = p[0] & 0x0F;
        const bool masked = (p[1] & 0x80) != 0;
        std::uint64_t len = p[1] & 0x7F;
        std::size_t h = 2;
        if (len == 126) {
          if (buf.size() < 4) break;
          len = (std::uint64_t(p[2]) << 8) | p[3];
          h = 4;
        } else if (len == 127) {
          if (buf.size() < 10) break;
          len = 0;
          for (int i = 0; i < 8; ++i) len = (len << 8) | p[2 + i];
          h = 10;
        }
        if (!masked) unmasked_ = true;
        const std::size_t mk = h;
        if (masked) h += 4;
        if (buf.size() < h + len) break;
        std::string payload = buf.substr(h, static_cast<std::size_t>(len));
        if (masked)
          for (std::size_t i = 0; i < payload.size(); ++i) payload[i] = static_cast<char>(payload[i] ^ buf[mk + (i & 3)]);
        buf.erase(0, h + static_cast<std::size_t>(len));
        if (op == 0x8) {
          open = false;
          break;
        }
        if (op == 0xA) ++pongs;
        if (op == 0x1) on_env(json::parse(payload, nullptr, false));
      }
    }
    {
      std::lock_guard<std::mutex> lk(send_m_);
      cs_ = kBad;
    }
#ifdef _WIN32
    shutdown(c, SD_BOTH);
#else
    shutdown(c, SHUT_RDWR);
#endif
    close_sock(c);
    drop_ = false;
  }

  void on_env(const json& env) {
    if (env.is_discarded()) return;
    std::lock_guard<std::mutex> lk(m_);  // then send_m_ (same order as send())
    got_.push_back(env);
    session_ = env.value("session", "");
    const json welcome = welcome_;
    const std::string type = env.value("type", "");
    if (type == "hello_ULANA") {
      if (refuse_version) {
        send_env(ulana_env("refused", {{"reason", "version"}, {"detail", "test"}, {"supported", {1, 1}}},
                           env["session"], useq_, env["id"]));
        drop_ = true;
      } else {
        send_env(ulana_env("welcome", welcome, env["session"], useq_, env["id"]));
      }
    } else if (type == "add_character" || type == "remove_character" || type == "end_conversation") {
      send_env(result_for(env, useq_));
    } else if (type == "heartbeat" && !silent) {
      send_env(ulana_env("heartbeat", json::object(), env["session"], useq_));
    }
  }

public:
  std::atomic<bool> path_ok_{false}, unmasked_{false};

private:
  sock_t ls_ = kBad, cs_ = kBad;
  std::thread th_;
  std::atomic<bool> quit_{false}, drop_{false};
  std::mutex m_, send_m_;
  std::vector<json> got_;
  json welcome_;
  std::string session_;
  int useq_ = 0;
};

static json welcome_data(double hb_s, double timeout_s) {
  return {{"server", "ULANA"}, {"ulana_version", "test"}, {"protocol", 1}, {"heartbeat_s", hb_s},
          {"timeout_s", timeout_s}, {"poll_ms", {{"active", 50}, {"idle", 500}}}, {"batch_ms", 100},
          {"game_subtitles", "both"}, {"mod_settings", json::object()},
          {"character_context", {{"player", {{"mood", true}, {"inventory", false}}}, {"npcs", {{"mood", true}, {"inventory", true}}}}},
          {"world_context", {{"location", true}, {"weather", false}}}};
}

static FakeWs g_ws;

// ---- tests ------------------------------------------------------------------------------------------------
static void test_basics() {
  // RFC 6455 section 1.3 example
  CHECK(ulana_sdk::websocket_accept("dGhlIHNhbXBsZSBub25jZQ==") == "s3pPLMBiTxaQ9kYGzzhZRbK+xOo=");
  std::uint8_t d[20];
  ulana_sdk::sha1(reinterpret_cast<const std::uint8_t*>("abc"), 3, d);  // FIPS 180 example
  CHECK(d[0] == 0xa9 && d[1] == 0x99 && d[18] == 0xd8 && d[19] == 0x9d);
  CHECK(ulana_sdk::make_id("s7f2", 42) == "s7f2_000042");
  CHECK(ulana_sdk::make_id("s7f2", 1) == "s7f2_000001");
  CHECK(ulana_sdk::backoff_ms(1) == 1000);
  CHECK(ulana_sdk::backoff_ms(2) == 2000);
  CHECK(ulana_sdk::backoff_ms(3) == 4000);
  CHECK(ulana_sdk::backoff_ms(4) == 8000);
  CHECK(ulana_sdk::backoff_ms(5) == 10000);
  CHECK(ulana_sdk::backoff_ms(9) == 10000);
  // invalid configs
  Rec rec;
  ulana_config c = make_cfg(rec, "s", nullptr);
  c.game_id = nullptr;
  CHECK(ulana_start(&c) == nullptr);
  c = make_cfg(rec, "s", "[1]");
  CHECK(ulana_start(&c) == nullptr);
  c = make_cfg(rec, "s", nullptr);
  c.transport = "file";
  CHECK(ulana_start(&c) == nullptr);
}

static void test_ws_handshake_and_lists() {
  g_ws.reset(welcome_data(0.25, 3));
  Rec rec;
  const char* caps = R"({"pause":{"max_s":30},"block_keys":{"max_s":30},"voice_hint":true})";
  ulana_config c = make_cfg(rec, "t1", caps);
  ulana_t* u = ulana_start(&c);
  CHECK(u != nullptr);
  CHECK(poll_until(u, [&] { return rec.has_state(1, "connected"); }, 3000));
  CHECK(g_ws.path_ok_.load());
  auto hellos = g_ws.got_of("hello_ULANA");
  CHECK(hellos.size() == 1);
  if (!hellos.empty()) {
    const json& h = hellos[0];
    CHECK(h["id"] == "t1_000001");
    CHECK(h["session"] == "t1");
    CHECK(h["reply_to"].is_null());
    CHECK(h["time"].is_number_integer());
    CHECK(h["data"]["protocol"] == 1);
    CHECK(h["data"]["game_id"] == "testgame");
    CHECK(h["data"]["mod_version"] == "0.9");
    CHECK(h["data"]["game_session"] == "t1");
    CHECK(h["data"]["process_id"] == ulana_sdk::process_id());
    CHECK(h["data"]["capabilities"] == json::parse(caps));
  }
  CHECK(rec.find_msg("welcome") != nullptr);
  // character context kinds: from welcome, then settings_changed; unknown keys are on
  CHECK(ulana_context_enabled(u, "mood", 1) == 1);
  CHECK(ulana_context_enabled(u, "inventory", 1) == 0);
  CHECK(ulana_context_enabled(u, "inventory", 0) == 1);
  CHECK(ulana_context_enabled(u, "quest", 0) == 1);
  g_ws.send("settings_changed", {{"character_context", {{"player", {{"mood", true}, {"inventory", true}}}, {"npcs", {{"mood", false}, {"inventory", true}}}}}});
  CHECK(poll_until(u, [&] { return ulana_context_enabled(u, "mood", 0) == 0; }, 2000));
  CHECK(ulana_context_enabled(u, "inventory", 1) == 1);
  // world context kinds: the same way
  CHECK(ulana_world_context_enabled(u, "location") == 1);
  CHECK(ulana_world_context_enabled(u, "weather") == 0);
  CHECK(ulana_world_context_enabled(u, "time") == 1);
  g_ws.send("settings_changed", {{"world_context", {{"location", false}, {"weather", true}}}});
  CHECK(poll_until(u, [&] { return ulana_world_context_enabled(u, "location") == 0; }, 2000));
  CHECK(ulana_world_context_enabled(u, "weather") == 1);

  // add: two characters -> one add_character with characters[2]; the result comes back by reply_to
  ulana_character chars[2] = {{"Lydia", "female", "0x000A2C94", "Nord", "FemaleEvenToned", 0, 3.2,
                               R"([{"key":"mood","text":"Lydia is calm."}])"},
                              {"Dragonborn", "male", nullptr, nullptr, nullptr, 1, 0, nullptr}};
  const char* rid = ulana_add(u, chars, 2, "talked to");
  CHECK(rid != nullptr);
  const std::string add_id = rid ? rid : "";
  CHECK(is_game_id(add_id, "t1"));
  CHECK(poll_until(u, [&] { return rec.find_msg("result", add_id) != nullptr; }, 2000));
  auto adds = g_ws.got_of("add_character");
  CHECK(adds.size() == 1);
  if (!adds.empty()) {
    CHECK(adds[0]["id"] == add_id);
    CHECK(adds[0]["data"]["characters"].size() == 2);
    CHECK(adds[0]["data"]["characters"][0]["name"] == "Lydia");
    CHECK(adds[0]["data"]["characters"][0]["unique_id"] == "0x000A2C94");
    CHECK(adds[0]["data"]["characters"][0]["is_player"] == false);
    CHECK(adds[0]["data"]["characters"][1]["is_player"] == true);
    CHECK(!adds[0]["data"]["characters"][1].contains("unique_id"));
    CHECK(adds[0]["data"]["characters"][0]["context"][0]["key"] == "mood");
    CHECK(!adds[0]["data"]["characters"][1].contains("context"));
    CHECK(adds[0]["data"]["reason"] == "talked to");
  }
  if (const json* r = rec.find_msg("result", add_id)) {
    CHECK((*r)["code"] == "done");
    CHECK((*r)["items"].size() == 2);
  }

  // remove: two names -> one remove_character with who[2]
  const char* who[2] = {"Lydia", "Dragonborn"};
  const char* rid2 = ulana_remove(u, who, 2, "left");
  const std::string rm_id = rid2 ? rid2 : "";
  CHECK(is_game_id(rm_id, "t1") && rm_id != add_id);
  CHECK(poll_until(u, [&] { return rec.find_msg("result", rm_id) != nullptr; }, 2000));
  auto rms = g_ws.got_of("remove_character");
  CHECK(rms.size() == 1 && rms[0]["data"]["who"].size() == 2);
  if (const json* r = rec.find_msg("result", rm_id)) CHECK((*r)["items"].size() == 2);

  const char* rid3 = ulana_end(u, "menu");
  const std::string end_id = rid3 ? rid3 : "";
  CHECK(poll_until(u, [&] { return rec.find_msg("result", end_id) != nullptr; }, 2000));

  // ulana_send with a reply_to (answer to a ULANA request) and invalid input
  CHECK(ulana_send(u, "target", R"({"who":"Lydia","reply_to":"u_000099"})") != nullptr);
  CHECK(ulana_send(u, "hello_ULANA", "{}") == nullptr);
  CHECK(ulana_send(u, "Bad-Type", "{}") == nullptr);
  CHECK(ulana_send(u, "game_event", "[1]") == nullptr);
  CHECK(poll_until(u, [&] { return !g_ws.got_of("target").empty(); }, 2000));
  auto targets = g_ws.got_of("target");
  if (!targets.empty()) {
    CHECK(targets[0]["reply_to"] == "u_000099");
    CHECK(!targets[0]["data"].contains("reply_to"));
  }

  // ids sort in sending order
  auto all = g_ws.got();
  bool ordered = true;
  for (std::size_t i = 1; i < all.size(); ++i)
    if (all[i]["id"].get<std::string>() <= all[i - 1]["id"].get<std::string>()) ordered = false;
  CHECK(ordered);
  CHECK(!g_ws.unmasked_.load());  // every client frame masked
  // heartbeats are sent
  CHECK(poll_until(u, [&] { return g_ws.got_of("heartbeat").size() >= 2; }, 2000));

  // a fragmented message with a ping inside is reassembled; the ping is answered
  g_ws.send("npc_line", {{"line_id", "l1"}, {"speaker", "Lydia"}, {"text", std::string(300, 'x') + " end"},
                         {"duration_s", 2.0}, {"part", 1}, {"parts", 1}}, true);
  CHECK(poll_until(u, [&] { return rec.find_msg("npc_line") != nullptr; }, 2000));
  if (const json* l = rec.find_msg("npc_line")) CHECK((*l)["text"] == std::string(300, 'x') + " end");
  CHECK(g_ws.pongs.load() >= 1);

  // stop: goodbye, pause undone on this thread
  g_ws.send("pause", {{"on", true}, {"reason", "talking"}});
  CHECK(poll_until(u, [&] { return !rec.pauses.empty(); }, 2000));
  ulana_stop(u, "quit");
  CHECK(!rec.pauses.empty() && rec.pauses.back() == std::make_pair(0, std::string("stopped")));
  CHECK(rec.has_state(0, "stopped"));
  sleep_ms(100);
  auto byes = g_ws.got_of("goodbye_ULANA");
  CHECK(byes.size() == 1 && byes[0]["data"]["reason"] == "quit");
  CHECK(!rec.wrong_thread && rec.calls > 0);  // every hook on this thread
}

static void test_ws_reconnect_and_safety() {
  g_ws.reset(welcome_data(0.25, 3));
  Rec rec;
  ulana_config c = make_cfg(rec, "t2", R"({"pause":{"max_s":30},"block_keys":{"max_s":30}})");
  ulana_t* u = ulana_start(&c);
  CHECK(poll_until(u, [&] { return rec.has_state(1, "connected"); }, 3000));
  g_ws.send("pause", {{"on", true}, {"reason", "talking"}});
  g_ws.send("block_keys", {{"on", true}, {"reason", "typing"}, {"except", {"Escape", "F1"}}});
  CHECK(poll_until(u, [&] { return !rec.pauses.empty() && !rec.blocks.empty(); }, 2000));
  CHECK(!rec.pauses.empty() && rec.pauses[0].first == 1);
  CHECK(!rec.excepts.empty() && rec.excepts[0] == std::vector<std::string>({"Escape", "F1"}));

  // ULANA drops the connection: pause / block undone, reconnects after ~1 s with the same session
  const auto t0 = Clock::now();
  g_ws.drop();
  CHECK(poll_until(u, [&] { return rec.has_state(0, "connection_lost"); }, 2000));
  CHECK(rec.pauses.size() == 2 && rec.pauses.back() == std::make_pair(0, std::string("connection_lost")));
  CHECK(rec.blocks.size() == 2 && rec.blocks.back().first == 0);
  CHECK(rec.excepts.size() == 2 && rec.excepts.back().empty());
  const std::size_t states_before = rec.states.size();
  CHECK(poll_until(u, [&] { return rec.states.size() > states_before && rec.states.back().first == 1; }, 3000));
  const auto elapsed = ms_since(t0);
  std::printf("    reconnected after %lld ms\n", static_cast<long long>(elapsed));
  CHECK(elapsed >= 900 && elapsed <= 1800);
  auto hellos = g_ws.got_of("hello_ULANA");
  CHECK(hellos.size() == 2);
  if (hellos.size() == 2) {
    CHECK(hellos[1]["data"]["game_session"] == "t2");
    CHECK(hellos[1]["id"].get<std::string>() > hellos[0]["id"].get<std::string>());
  }
  CHECK(g_ws.connections.load() == 2);
  ulana_stop(u, nullptr);
  CHECK(!rec.wrong_thread);
}

static void test_ws_silent() {
  g_ws.reset(welcome_data(0.2, 1));
  Rec rec;
  ulana_config c = make_cfg(rec, "t3", R"({"pause":{"max_s":30},"block_keys":{"max_s":30}})");
  ulana_t* u = ulana_start(&c);
  CHECK(poll_until(u, [&] { return rec.has_state(1, "connected"); }, 3000));
  g_ws.send("pause", {{"on", true}, {"reason", "talking"}});
  g_ws.send("block_keys", {{"on", true}, {"reason", "typing"}});
  CHECK(poll_until(u, [&] { return !rec.pauses.empty() && !rec.blocks.empty(); }, 2000));
  const auto t0 = Clock::now();
  g_ws.silent = true;  // no more heartbeats from ULANA
  CHECK(poll_until(u, [&] { return rec.has_state(0, "ulana_silent"); }, 3000));
  const auto elapsed = ms_since(t0);
  CHECK(elapsed >= 700 && elapsed <= 2000);
  CHECK(rec.pauses.back() == std::make_pair(0, std::string("ulana_silent")));
  CHECK(rec.blocks.back() == std::make_pair(0, std::string("ulana_silent")));
  ulana_stop(u, nullptr);
  CHECK(!rec.wrong_thread);
}

static void test_ws_max_s() {
  g_ws.reset(welcome_data(0.25, 3));
  Rec rec;
  ulana_config c = make_cfg(rec, "t4", R"({"pause":{"max_s":1},"block_keys":{"max_s":1}})");
  ulana_t* u = ulana_start(&c);
  CHECK(poll_until(u, [&] { return rec.has_state(1, "connected"); }, 3000));
  g_ws.send("pause", {{"on", true}, {"reason", "talking"}});
  g_ws.send("block_keys", {{"on", true}, {"reason", "typing"}});
  CHECK(poll_until(u, [&] { return !rec.pauses.empty() && !rec.blocks.empty(); }, 2000));
  const auto t0 = Clock::now();
  CHECK(poll_until(u, [&] { return rec.pauses.size() >= 2 && rec.blocks.size() >= 2; }, 3000));
  const auto elapsed = ms_since(t0);
  CHECK(elapsed >= 700 && elapsed <= 1800);
  CHECK(rec.pauses.back() == std::make_pair(0, std::string("max_s")));
  CHECK(rec.blocks.back() == std::make_pair(0, std::string("max_s")));
  CHECK(rec.states.size() == 1);  // still connected
  ulana_stop(u, nullptr);
}

static void test_ws_refused_version() {
  g_ws.reset(welcome_data(0.25, 3));
  g_ws.refuse_version = true;
  Rec rec;
  ulana_config c = make_cfg(rec, "t5", nullptr);
  ulana_t* u = ulana_start(&c);
  CHECK(poll_until(u, [&] { return rec.has_state(0, "refused:version"); }, 3000));
  CHECK(rec.find_msg("refused") != nullptr);
  poll_until(u, [] { return false; }, 2500);  // the backoff would have retried by now
  CHECK(g_ws.connections.load() == 1);
  ulana_stop(u, nullptr);
}

// ---- fake ULANA, file bridge ------------------------------------------------------------------------------
class FakeFile {
public:
  explicit FakeFile(fs::path folder) : root_(folder / "ulana"), to_(root_ / "to_ulana"), from_(root_ / "from_ulana") {
    fs::create_directories(to_);
    fs::create_directories(from_);
    th_ = std::thread([this] { run(); });
  }
  ~FakeFile() {
    quit_ = true;
    th_.join();
  }
  std::atomic<bool> silent{false};
  std::atomic<long long> last_read{-1};
  json welcome = welcome_data(0.3, 1.5);

  std::vector<json> got_of(const std::string& type) {
    std::lock_guard<std::mutex> lk(m_);
    std::vector<json> out;
    for (auto& e : got_)
      if (e.value("type", "") == type) out.push_back(e);
    return out;
  }
  int files_written() {
    std::lock_guard<std::mutex> lk(m_);
    return out_seq_;
  }
  // Reserves the next from_ulana name and leaves it empty (not ready); fill() completes it.
  int reserve_empty() {
    std::lock_guard<std::mutex> lk(m_);
    const int seq = ++out_seq_;
    std::ofstream(path_for(seq), std::ios::binary | std::ios::trunc);
    return seq;
  }
  void fill(int seq, const std::string& type, json data) {
    std::lock_guard<std::mutex> lk(m_);
    write_file(seq, json::array({ulana_env(type, std::move(data), session_, useq_)}));
  }
  void send(const std::string& type, json data) {
    std::lock_guard<std::mutex> lk(m_);
    write_file(++out_seq_, json::array({ulana_env(type, std::move(data), session_, useq_)}));
  }

private:
  fs::path path_for(int seq) const { return from_ / (ulana_sdk::make_id(session_, seq) + ".json"); }
  void write_file(int seq, const json& arr) {
    const fs::path tmp = from_ / ("tmp_" + std::to_string(seq));
    {
      std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
      f << arr.dump();
    }
    std::error_code ec;
    fs::rename(tmp, path_for(seq), ec);
  }
  void run() {
    while (!quit_) {
      std::vector<fs::path> files;
      std::error_code ec;
      for (fs::directory_iterator it(to_, ec), end; !ec && it != end; it.increment(ec))
        if (it->path().extension() == ".json") files.push_back(it->path());
      std::sort(files.begin(), files.end());
      for (const auto& p : files) {
        std::ifstream f(p, std::ios::binary);
        std::stringstream ss;
        ss << f.rdbuf();
        f.close();
        json arr = json::parse(ss.str(), nullptr, false);
        if (arr.is_discarded() || !arr.is_array()) continue;
        fs::remove(p, ec);
        std::lock_guard<std::mutex> lk(m_);
        json reply = json::array();
        for (const auto& env : arr) {
          got_.push_back(env);
          const std::string type = env.value("type", "");
          if (type == "hello_ULANA") {
            session_ = env["session"];
            reply.push_back(ulana_env("welcome", welcome, session_, useq_, env["id"]));
          } else if (type == "add_character" || type == "remove_character" || type == "end_conversation") {
            reply.push_back(result_for(env, useq_));
          } else if (type == "heartbeat") {
            last_read = env["data"].value("last_read", -1LL);
            if (!silent) reply.push_back(ulana_env("heartbeat", json::object(), session_, useq_));
          }
        }
        if (!reply.empty()) write_file(++out_seq_, reply);
      }
      sleep_ms(20);
    }
  }
  fs::path root_, to_, from_;
  std::thread th_;
  std::atomic<bool> quit_{false};
  std::mutex m_;
  std::vector<json> got_;
  std::string session_ = "f1";
  int out_seq_ = 0, useq_ = 0;
};

static void test_file_bridge() {
  const fs::path folder = fs::temp_directory_path() / ("ulana_sdk_test_" + std::to_string(ulana_sdk::process_id()));
  std::error_code ec;
  fs::remove_all(folder, ec);
  {
    FakeFile fake(folder);
    Rec rec;
    const std::string folder_s = folder.string();
    ulana_config c = make_cfg(rec, "f1", R"({"pause":{"max_s":30}})");
    c.transport = "file";
    c.bridge_folder = folder_s.c_str();
    ulana_t* u = ulana_start(&c);
    CHECK(u != nullptr);
    CHECK(poll_until(u, [&] { return rec.has_state(1, "connected"); }, 3000));
    auto hellos = fake.got_of("hello_ULANA");
    CHECK(hellos.size() == 1 && hellos[0]["id"] == "f1_000001" && hellos[0]["data"]["game_session"] == "f1");

    ulana_character chars[2] = {{"Astarion", "male", "uuid-1", nullptr, nullptr, 0, 0, nullptr},
                                {"Tav", "female", "uuid-2", nullptr, nullptr, 1, 0, nullptr}};
    const char* rid = ulana_add(u, chars, 2, "talked to");
    const std::string add_id = rid ? rid : "";
    CHECK(poll_until(u, [&] { return rec.find_msg("result", add_id) != nullptr; }, 3000));
    auto adds = fake.got_of("add_character");
    CHECK(adds.size() == 1 && adds[0]["data"]["characters"].size() == 2);

    // positions: coalesced, the latest only
    for (int i = 1; i <= 5; ++i) {
      json e = json::array({{{"who", "Astarion"}, {"player", {{"x", i}, {"y", 0}, {"z", 0}}}}});
      ulana_positions(u, e.dump().c_str());
    }
    poll_until(u, [&] { return !fake.got_of("positions").empty(); }, 2000);
    sleep_ms(300);
    auto pos = fake.got_of("positions");
    CHECK(!pos.empty() && pos.size() <= 2);
    if (!pos.empty()) CHECK(pos.back()["data"]["entries"][0]["player"]["x"] == 5);

    // an empty from_ulana file is "not ready": the SDK waits for it, in order
    const int seq = fake.reserve_empty();
    poll_until(u, [] { return false; }, 700);
    CHECK(rec.find_msg("npc_line") == nullptr);
    fake.fill(seq, "npc_line", {{"line_id", "l1"}, {"speaker", "Astarion"}, {"text", "Darling."},
                                {"duration_s", 1.0}, {"part", 1}, {"parts", 1}});
    CHECK(poll_until(u, [&] { return rec.find_msg("npc_line") != nullptr; }, 2000));

    // heartbeat carries last_read; from_ulana files are never deleted by the game
    CHECK(poll_until(u, [&] { return fake.last_read.load() >= seq; }, 3000));
    int present = 0;
    for (fs::directory_iterator it(folder / "ulana" / "from_ulana", ec), end; !ec && it != end; it.increment(ec))
      if (it->path().extension() == ".json") ++present;
    CHECK(present == fake.files_written());

    // ULANA silent: pause undone
    fake.send("pause", {{"on", true}, {"reason", "talking"}});
    CHECK(poll_until(u, [&] { return !rec.pauses.empty(); }, 2000));
    fake.silent = true;
    CHECK(poll_until(u, [&] { return rec.has_state(0, "ulana_silent"); }, 4000));
    CHECK(!rec.pauses.empty() && rec.pauses.back() == std::make_pair(0, std::string("ulana_silent")));
    ulana_stop(u, "quit");
    CHECK(!rec.wrong_thread);
  }
  fs::remove_all(folder, ec);
}

int main() {
  struct T { const char* name; void (*fn)(); };
  const T tests[] = {
      {"basics (ids, SHA-1 accept, backoff, config)", test_basics},
      {"ws: handshake, add / remove lists, results, fragments, stop", test_ws_handshake_and_lists},
      {"ws: reconnection after a drop, safety on connection loss", test_ws_reconnect_and_safety},
      {"ws: ULANA silent past timeout_s", test_ws_silent},
      {"ws: pause / block_keys older than max_s", test_ws_max_s},
      {"ws: refused version, no more retries", test_ws_refused_version},
      {"file bridge: handshake, lists, positions, not-ready file, last_read, silence", test_file_bridge},
  };
  const auto start = Clock::now();
  const bool ws = g_ws.start();
  if (ws) {
    std::printf("fake ULANA listening on 127.0.0.1:%d\n", g_ws.port);
    if (g_ws.port != 47613) ulana_sdk::set_port_range_for_tests(g_ws.port, g_ws.port);
  } else {
    std::printf("no free port in 47613..47617: WebSocket tests skipped\n");
  }
  int failed_tests = 0;
  for (const auto& t : tests) {
    if (!ws && std::strncmp(t.name, "ws:", 3) == 0) continue;
    const int before = g_fail;
    const auto t0 = Clock::now();
    std::printf("[ RUN  ] %s\n", t.name);
    std::fflush(stdout);
    t.fn();
    const bool ok = g_fail == before;
    if (!ok) ++failed_tests;
    std::printf("[ %s ] %s (%lld ms)\n", ok ? " OK " : "FAIL", t.name, static_cast<long long>(ms_since(t0)));
    std::fflush(stdout);
  }
  g_ws.shutdown_all();
  std::printf("%d checks passed, %d failed; %d test(s) failed; %lld ms\n", g_pass, g_fail, failed_tests,
              static_cast<long long>(ms_since(start)));
  return g_fail == 0 ? 0 : 1;
}
