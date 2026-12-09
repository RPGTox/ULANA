// SPDX-License-Identifier: MIT
// Copyright (c) ULANA SDK contributors
//
// The client: C API, I/O thread (handshake, heartbeat, reconnection, safety), hook queue.
#include "ulana.h"

#include <condition_variable>
#include <cstring>
#include <deque>
#include <map>
#include <mutex>
#include <thread>

#include "internal.hpp"

using ulana_sdk::json;

namespace {

constexpr int kHandshakeTimeoutMs = 6000;
constexpr std::int64_t kAwaitReplyMs = 10000;
constexpr std::size_t kMaxQueued = 4096;

struct Event {
  enum Kind { Pause, Block, Message, State } kind;
  explicit Event(Kind k) : kind(k) {}
  int on = 0;
  std::string a;  // reason / type / detail
  std::string b;  // data_json
  std::vector<std::string> except;
  bool has_except = false;
};

struct Outgoing {
  json env;
  bool switch_session = false;
};

thread_local std::string tl_request_id;

std::string str_or(const char* s, const char* fallback = "") { return s ? std::string(s) : std::string(fallback); }

double max_s_of(const json& caps, const char* key) {
  auto it = caps.find(key);
  if (it == caps.end() || !it->is_object()) return 0;
  auto m = it->find("max_s");
  return (m != it->end() && m->is_number()) ? m->get<double>() : 0;
}

bool character_json(const ulana_character& c, json& out) {
  if (!c.name || !*c.name || !c.gender || !*c.gender) return false;
  out = json::object();
  out["name"] = c.name;
  out["gender"] = c.gender;
  if (c.unique_id && *c.unique_id) out["unique_id"] = c.unique_id;
  if (c.race && *c.race) out["race"] = c.race;
  if (c.voice_hint && *c.voice_hint) out["voice_hint"] = c.voice_hint;
  out["is_player"] = c.is_player != 0;
  if (c.distance_m > 0) out["distance_m"] = c.distance_m;
  if (c.context_json && *c.context_json) {
    json blocks = json::parse(c.context_json, nullptr, false);
    if (!blocks.is_array()) return false;
    out["context"] = std::move(blocks);
  }
  return true;
}

bool characters_json(const ulana_character* chars, int count, json& out) {
  if (!chars || count <= 0) return false;
  out = json::array();
  for (int i = 0; i < count; ++i) {
    json c;
    if (!character_json(chars[i], c)) return false;
    out.push_back(std::move(c));
  }
  return true;
}

}  // namespace

struct ulana_t {
  // config (read-only after start)
  ulana_config cfg{};
  std::string game_id, mod_version, transport, bridge_folder;
  json capabilities;
  double pause_max_s = 0, block_max_s = 0;

  // shared, under m
  std::mutex m;
  std::condition_variable cv;
  std::string session;
  std::uint64_t seq = 0;
  std::deque<Outgoing> out;
  json positions;  // coalesced positions data (latest only)
  json character_context;  // latest welcome / settings_changed character_context (null: none yet)
  json world_context;      // latest welcome / settings_changed world_context (null: none yet)
  std::deque<Event> events;
  std::map<std::string, std::int64_t> awaiting;  // request id -> sent (mono ms)
  bool stopping = false;
  std::string stop_reason;

  // I/O thread state (read by ulana_stop after the join)
  bool pause_on = false, block_on = false;
  std::int64_t pause_since = 0, block_since = 0;
  bool conversation = false;
  int last_state_connected = -1;
  std::string last_state_detail;
  std::thread io;

  // ---- helpers (lock held by the caller where noted) ----

  std::string next_id_locked() { return ulana_sdk::make_id(session, ++seq); }

  void push_event(Event e) {
    std::lock_guard<std::mutex> lk(m);
    events.push_back(std::move(e));
  }

  void state(int connected, const std::string& detail) {
    if (connected == last_state_connected && detail == last_state_detail) return;
    last_state_connected = connected;
    last_state_detail = detail;
    if (!cfg.on_state) return;
    Event e(Event::State);
    e.on = connected;
    e.a = detail;
    push_event(std::move(e));
  }

  void undo_safety(const std::string& reason, bool pause, bool block) {
    if (pause && pause_on) {
      pause_on = false;
      if (cfg.on_pause) {
        Event e(Event::Pause);
        e.a = reason;
        push_event(std::move(e));
      }
    }
    if (block && block_on) {
      block_on = false;
      if (cfg.on_block_keys) {
        Event e(Event::Block);
        e.a = reason;
        push_event(std::move(e));
      }
    }
  }

  bool is_stopping() {
    std::lock_guard<std::mutex> lk(m);
    return stopping;
  }

  // Queues a message made by the mod; returns its id ("" = not queued).
  std::string queue(const std::string& type, json data, bool request, json reply_to = nullptr,
                    const std::string& new_session = std::string()) {
    std::lock_guard<std::mutex> lk(m);
    if (stopping) return std::string();
    Outgoing o;
    if (!new_session.empty() && new_session != session) {
      session = new_session;
      seq = 0;
      o.switch_session = true;
    }
    const std::string id = next_id_locked();
    o.env = ulana_sdk::make_envelope(type, id, reply_to, session, std::move(data));
    if (out.size() >= kMaxQueued) out.pop_front();
    out.push_back(std::move(o));
    if (request) awaiting[id] = ulana_sdk::mono_ms();
    cv.notify_all();
    return id;
  }

  // ---- I/O thread ----

  void handle(const json& env, ulana_sdk::Transport& t) {
    (void)t;
    const std::string type = env.value("type", "");
    const json& data = env["data"];
    const std::int64_t now = ulana_sdk::mono_ms();
    if (type == "heartbeat") return;
    if (type == "pause" || type == "block_keys") {
      const bool on = data.value("on", false);
      const std::string reason = data.value("reason", "");
      bool& flag = type == "pause" ? pause_on : block_on;
      std::int64_t& since = type == "pause" ? pause_since : block_since;
      if (on && !flag) since = now;
      flag = on;
      if (type == "pause" ? !cfg.on_pause : !cfg.on_block_keys) return;
      Event e(type == "pause" ? Event::Pause : Event::Block);
      e.on = on ? 1 : 0;
      e.a = reason;
      auto ex = data.find("except");
      if (ex != data.end() && ex->is_array()) {
        e.has_except = true;
        for (const auto& k : *ex)
          if (k.is_string()) e.except.push_back(k.get<std::string>());
      }
      push_event(std::move(e));
      return;
    }
    if ((type == "welcome" || type == "settings_changed") && data.contains("character_context") &&
        data["character_context"].is_object()) {
      std::lock_guard<std::mutex> lk(m);
      character_context = data["character_context"];
    }
    if ((type == "welcome" || type == "settings_changed") && data.contains("world_context") &&
        data["world_context"].is_object()) {
      std::lock_guard<std::mutex> lk(m);
      world_context = data["world_context"];
    }
    if (type == "conversation_started") conversation = true;
    if (type == "conversation_ended") conversation = false;
    const auto rt = env.find("reply_to");
    const bool has_reply = rt != env.end() && rt->is_string();
    if (type == "result" && has_reply) {
      std::lock_guard<std::mutex> lk(m);
      awaiting.erase(rt->get<std::string>());
    }
    if (!cfg.on_message) return;
    json d = data;
    if (!d.contains("id") && env.contains("id")) d["id"] = env["id"];
    if (has_reply && !d.contains("reply_to")) d["reply_to"] = *rt;
    Event e(Event::Message);
    e.a = type;
    e.b = d.dump(-1, ' ', false, json::error_handler_t::replace);
    push_event(std::move(e));
  }

  void wait_until(std::int64_t mono_deadline) {
    std::unique_lock<std::mutex> lk(m);
    const std::int64_t left = mono_deadline - ulana_sdk::mono_ms();
    if (left > 0) cv.wait_for(lk, std::chrono::milliseconds(left), [this] { return stopping; });
  }

  // Connected: returns why it ended ("stopped", "connection_lost", "ulana_silent").
  std::string connected_loop(ulana_sdk::Transport& t, std::vector<json> pending, int hb_ms, int timeout_ms) {
    std::int64_t last_rx = ulana_sdk::mono_ms();
    std::int64_t last_hb = last_rx;
    std::vector<json> in = std::move(pending);
    for (;;) {
      const std::int64_t now0 = ulana_sdk::mono_ms();
      if (!in.empty()) last_rx = now0;
      for (const auto& env : in) handle(env, t);
      in.clear();

      // Ids are taken in one critical section so they sort in sending order.
      std::deque<Outgoing> to_send;
      json pos, hb, bye;
      bool active = conversation;
      const bool hb_due = now0 - last_hb >= hb_ms;
      {
        std::lock_guard<std::mutex> lk(m);
        to_send.swap(out);
        if (!positions.is_null()) {
          pos = ulana_sdk::make_envelope("positions", next_id_locked(), nullptr, session, std::move(positions));
          positions = json();
        }
        if (stopping) {
          json data = json::object();
          if (!stop_reason.empty()) data["reason"] = stop_reason;
          bye = ulana_sdk::make_envelope("goodbye_ULANA", next_id_locked(), nullptr, session, std::move(data));
        } else if (hb_due) {
          hb = ulana_sdk::make_envelope("heartbeat", next_id_locked(), nullptr, session, json::object());
        }
        for (auto it = awaiting.begin(); it != awaiting.end();)
          it = (now0 - it->second > kAwaitReplyMs) ? awaiting.erase(it) : std::next(it);
        active = active || !awaiting.empty();
      }
      for (auto& o : to_send) {
        if (o.switch_session) t.set_session(o.env.value("session", ""));
        const bool reply = o.env["reply_to"].is_string();
        if (!t.send(o.env, reply)) return "connection_lost";
      }
      if (!pos.is_null() && !t.send(pos, false)) return "connection_lost";
      if (!bye.is_null()) {
        t.send(bye, true);
        t.close();
        return "stopped";
      }
      if (!hb.is_null()) {
        t.decorate_heartbeat(hb["data"]);
        if (!t.send(hb, false)) return "connection_lost";
        last_hb = now0;
      }
      t.set_active(active);
      const bool ok = t.pump(in, t.idle_wait_ms() > 0 ? 0 : 20);
      if (!in.empty()) {
        last_rx = ulana_sdk::mono_ms();
        for (const auto& env : in) handle(env, t);
        in.clear();
      }
      if (!ok) return "connection_lost";
      const std::int64_t later = ulana_sdk::mono_ms();
      if (later - last_rx > timeout_ms) return "ulana_silent";
      if (pause_on && pause_max_s > 0 && later - pause_since > static_cast<std::int64_t>(pause_max_s * 1000))
        undo_safety("max_s", true, false);
      if (block_on && block_max_s > 0 && later - block_since > static_cast<std::int64_t>(block_max_s * 1000))
        undo_safety("max_s", false, true);
      if (t.idle_wait_ms() > 0) {
        std::unique_lock<std::mutex> lk(m);
        cv.wait_for(lk, std::chrono::milliseconds(t.idle_wait_ms()), [this] { return stopping || !out.empty(); });
      }
    }
  }

  void run() {
    std::unique_ptr<ulana_sdk::Transport> t =
        transport == "file" ? ulana_sdk::make_file_transport(bridge_folder, session)
                            : ulana_sdk::make_websocket_transport(0, 0);
    int failures = 0;
    std::int64_t next_attempt = 0;
    auto failed = [&](const std::string& detail) {
      t->close();
      state(0, detail);
      ++failures;
      next_attempt = ulana_sdk::mono_ms() + ulana_sdk::backoff_ms(failures);
    };
    while (!is_stopping()) {
      if (ulana_sdk::mono_ms() < next_attempt) {
        wait_until(next_attempt);
        continue;
      }
      std::string detail;
      if (!t->open(detail)) {
        failed(detail);
        continue;
      }
      // hello
      json hello = json::object();
      std::string hello_id, session_now;
      {
        std::lock_guard<std::mutex> lk(m);
        hello_id = next_id_locked();
        session_now = session;
      }
      hello["protocol"] = ULANA_PROTOCOL_VERSION;
      hello["game_id"] = game_id;
      hello["mod_version"] = mod_version;
      hello["game_session"] = session_now;
      hello["process_id"] = ulana_sdk::process_id();
      hello["capabilities"] = capabilities;
      t->set_session(session_now);
      t->begin_handshake(hello_id);
      if (!t->send(ulana_sdk::make_envelope("hello_ULANA", hello_id, nullptr, session_now, hello), true)) {
        failed("connection_lost");
        continue;
      }
      // welcome / refused
      std::vector<json> in, after;
      const json* welcome = nullptr;
      json answer;
      bool lost = false, stopped = false;
      const std::int64_t deadline = ulana_sdk::mono_ms() + kHandshakeTimeoutMs;
      while (!welcome && ulana_sdk::mono_ms() < deadline) {
        if (is_stopping()) {
          stopped = true;
          break;
        }
        in.clear();
        const bool ok = t->pump(in, t->idle_wait_ms() > 0 ? 0 : 20);
        for (std::size_t i = 0; i < in.size(); ++i) {
          const std::string type = in[i].value("type", "");
          if (type == "welcome" || type == "refused") {
            answer = in[i];
            welcome = &answer;
            after.assign(in.begin() + static_cast<std::ptrdiff_t>(i) + 1, in.end());
            break;
          }
        }
        if (!welcome && !ok) {
          lost = true;
          break;
        }
        if (!welcome && t->idle_wait_ms() > 0) wait_until(ulana_sdk::mono_ms() + t->idle_wait_ms());
      }
      if (stopped) {
        t->close();
        break;
      }
      if (!welcome) {
        failed(lost ? "connection_lost" : "handshake_timeout");
        continue;
      }
      const json& data = answer["data"];
      if (answer.value("type", "") == "refused") {
        handle(answer, *t);
        const std::string reason = data.value("reason", "invalid");
        std::string d = "refused:" + reason;
        if (data.contains("detail") && data["detail"].is_string() && !data["detail"].get<std::string>().empty())
          d += ": " + data["detail"].get<std::string>();
        if (reason == "version") {
          t->close();
          state(0, d);
          std::unique_lock<std::mutex> lk(m);
          cv.wait(lk, [this] { return stopping; });  // no more retries
          break;
        }
        failed(d);
        continue;
      }
      if (data.value("server", "") != "ULANA") {
        failed("not_ulana");
        continue;
      }
      if (data.value("protocol", ULANA_PROTOCOL_VERSION) != ULANA_PROTOCOL_VERSION) {
        t->close();
        state(0, "refused:version: ULANA speaks protocol " + data["protocol"].dump());
        std::unique_lock<std::mutex> lk(m);
        cv.wait(lk, [this] { return stopping; });
        break;
      }
      const double hb_s = data.value("heartbeat_s", 2.0);
      const double to_s = data.value("timeout_s", 6.0);
      int poll_active = 50, poll_idle = 500;
      if (data.contains("poll_ms") && data["poll_ms"].is_object()) {
        poll_active = data["poll_ms"].value("active", 50);
        poll_idle = data["poll_ms"].value("idle", 500);
      }
      t->configure(data.value("batch_ms", 100), poll_active, poll_idle);
      failures = 0;
      handle(answer, *t);
      state(1, "connected");
      const std::string why = connected_loop(*t, std::move(after), hb_s > 0 ? static_cast<int>(hb_s * 1000) : 2000,
                                             to_s > 0 ? static_cast<int>(to_s * 1000) : 6000);
      if (why == "stopped") break;
      undo_safety(why, true, true);
      conversation = false;
      failed(why);  // reconnect after 1 s, then 2, 4, 8, 10 s
    }
  }

  void deliver(std::deque<Event>& evs) {
    for (auto& e : evs) {
      switch (e.kind) {
        case Event::Pause:
          if (cfg.on_pause) cfg.on_pause(e.on, e.a.c_str(), cfg.user);
          break;
        case Event::Block:
          if (cfg.on_block_keys) {
            std::vector<const char*> ptrs;
            for (const auto& k : e.except) ptrs.push_back(k.c_str());
            ptrs.push_back(nullptr);
            cfg.on_block_keys(e.on, e.a.c_str(), e.has_except ? ptrs.data() : nullptr, cfg.user);
          }
          break;
        case Event::Message:
          if (cfg.on_message) cfg.on_message(e.a.c_str(), e.b.c_str(), cfg.user);
          break;
        case Event::State:
          if (cfg.on_state) cfg.on_state(e.on, e.a.c_str(), cfg.user);
          break;
      }
    }
  }
};

namespace {
const char* keep_id(const std::string& id) {
  if (id.empty()) return nullptr;
  tl_request_id = id;
  return tl_request_id.c_str();
}
}  // namespace

extern "C" {

ulana_t* ulana_start(const ulana_config* cfg) {
  if (!cfg || !cfg->game_id || !*cfg->game_id || !cfg->game_session || !*cfg->game_session) return nullptr;
  const std::string transport = str_or(cfg->transport, "ws");
  if (transport != "ws" && transport != "file") return nullptr;
  if (transport == "file" && (!cfg->bridge_folder || !*cfg->bridge_folder)) return nullptr;
  json caps = json::object();
  if (cfg->capabilities_json && *cfg->capabilities_json) {
    caps = json::parse(cfg->capabilities_json, nullptr, false);
    if (caps.is_discarded() || !caps.is_object()) return nullptr;
  }
  auto* u = new ulana_t();
  u->cfg = *cfg;
  u->game_id = cfg->game_id;
  u->mod_version = str_or(cfg->mod_version);
  u->session = cfg->game_session;
  u->transport = transport;
  u->bridge_folder = str_or(cfg->bridge_folder);
  u->capabilities = caps;
  u->pause_max_s = max_s_of(caps, "pause");
  u->block_max_s = max_s_of(caps, "block_keys");
  // pointers in cfg other than hooks / user are not kept
  u->cfg.game_id = u->cfg.mod_version = u->cfg.game_session = u->cfg.transport = nullptr;
  u->cfg.bridge_folder = u->cfg.capabilities_json = nullptr;
  u->io = std::thread([u] { u->run(); });
  return u;
}

void ulana_poll(ulana_t* u) {
  if (!u) return;
  std::deque<Event> evs;
  {
    std::lock_guard<std::mutex> lk(u->m);
    evs.swap(u->events);
    u->cv.notify_all();
  }
  u->deliver(evs);
}

void ulana_stop(ulana_t* u, const char* reason) {
  if (!u) return;
  {
    std::lock_guard<std::mutex> lk(u->m);
    u->stopping = true;
    u->stop_reason = str_or(reason);
    u->cv.notify_all();
  }
  if (u->io.joinable()) u->io.join();
  u->undo_safety("stopped", true, true);
  u->state(0, "stopped");
  std::deque<Event> evs;
  {
    std::lock_guard<std::mutex> lk(u->m);
    evs.swap(u->events);
  }
  u->deliver(evs);
  delete u;
}

const char* ulana_add(ulana_t* u, const ulana_character* chars, int count, const char* reason) {
  json list;
  if (!u || !characters_json(chars, count, list)) return nullptr;
  json data = json::object();
  data["characters"] = std::move(list);
  if (reason && *reason) data["reason"] = reason;
  return keep_id(u->queue("add_character", std::move(data), true));
}

const char* ulana_remove(ulana_t* u, const char* const* who, int count, const char* reason) {
  if (!u || !who || count <= 0) return nullptr;
  json list = json::array();
  for (int i = 0; i < count; ++i) {
    if (!who[i] || !*who[i]) return nullptr;
    list.push_back(who[i]);
  }
  json data = json::object();
  data["who"] = std::move(list);
  if (reason && *reason) data["reason"] = reason;
  return keep_id(u->queue("remove_character", std::move(data), true));
}

const char* ulana_end(ulana_t* u, const char* reason) {
  if (!u) return nullptr;
  json data = json::object();
  if (reason && *reason) data["reason"] = reason;
  return keep_id(u->queue("end_conversation", std::move(data), true));
}

const char* ulana_send(ulana_t* u, const char* type, const char* data_json) {
  if (!u || !ulana_sdk::valid_type(type)) return nullptr;
  const std::string t = type;
  if (t == "hello_ULANA" || t == "heartbeat") return nullptr;
  json data = json::object();
  if (data_json && *data_json) {
    data = json::parse(data_json, nullptr, false);
    if (data.is_discarded() || !data.is_object()) return nullptr;
  }
  json reply_to = nullptr;
  auto rt = data.find("reply_to");
  if (rt != data.end()) {
    if (rt->is_string()) reply_to = *rt;
    data.erase(rt);
  }
  std::string new_session;
  if (t == "game_session") {
    auto gs = data.find("game_session");
    if (gs == data.end() || !gs->is_string() || gs->get<std::string>().empty()) return nullptr;
    new_session = gs->get<std::string>();
  }
  const bool request = reply_to.is_null() && t != "positions" && t != "characters_update";
  return keep_id(u->queue(t, std::move(data), request, reply_to, new_session));
}

int ulana_context_enabled(ulana_t* u, const char* key, int for_player) {
  if (!u || !key) return 1;
  std::lock_guard<std::mutex> lk(u->m);
  const json& cc = u->character_context;
  if (!cc.is_object()) return 1;
  const auto side = cc.find(for_player ? "player" : "npcs");
  if (side == cc.end() || !side->is_object()) return 1;
  const auto v = side->find(key);
  return (v != side->end() && v->is_boolean() && !v->get<bool>()) ? 0 : 1;
}

int ulana_world_context_enabled(ulana_t* u, const char* key) {
  if (!u || !key) return 1;
  std::lock_guard<std::mutex> lk(u->m);
  const json& wc = u->world_context;
  if (!wc.is_object()) return 1;
  const auto v = wc.find(key);
  return (v != wc.end() && v->is_boolean() && !v->get<bool>()) ? 0 : 1;
}

void ulana_update_characters(ulana_t* u, const ulana_character* chars, int count) {
  json list;
  if (!u || !characters_json(chars, count, list)) return;
  json data = json::object();
  data["characters"] = std::move(list);
  u->queue("characters_update", std::move(data), false);
}

void ulana_positions(ulana_t* u, const char* entries_json) {
  if (!u || !entries_json) return;
  json v = json::parse(entries_json, nullptr, false);
  json data;
  if (v.is_array()) {
    data = json::object();
    data["entries"] = std::move(v);
  } else if (v.is_object() && v.contains("entries") && v["entries"].is_array()) {
    data = std::move(v);
  } else {
    return;
  }
  std::lock_guard<std::mutex> lk(u->m);
  if (u->stopping) return;
  u->positions = std::move(data);  // its id is taken when it is sent
  u->cv.notify_all();
}

}  // extern "C"
