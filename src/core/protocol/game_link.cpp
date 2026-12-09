#include "core/protocol/game_link.hpp"

#include "core/engine/context_filter.hpp"
#include "core/games/mod_settings.hpp"
#include "core/log/log.hpp"
#include "core/text.hpp"

namespace ulana::protocol {

namespace {
std::chrono::milliseconds ms(double s) { return std::chrono::milliseconds(static_cast<long long>(s * 1000.0)); }
std::int64_t wall_ms(const IClock& c) {
  return std::chrono::duration_cast<std::chrono::milliseconds>(c.wall_now().time_since_epoch()).count();
}
}  // namespace

bool Hello::has(const char* key) const {
  if (!capabilities.is_object() || !capabilities.contains(key)) return false;
  const auto& v = capabilities[key];
  if (v.is_boolean()) return v.get<bool>();
  return !v.is_null();
}

GameLink::GameLink(Deps d) : d_(std::move(d)) {
  d_.transport.on_message = [this](std::string text) { on_message(text); };
  d_.transport.on_connection = [this](bool open, std::string detail) { on_connection(open, detail); };
}

GameLink::~GameLink() {
  d_.transport.on_message = nullptr;
  d_.transport.on_connection = nullptr;
}

void GameLink::log(std::string_view dir, std::string_view text) {
  if (d_.log) d_.log->write(dir, text);
}

void GameLink::on_connection(bool open, const std::string& detail) {
  open_ = open;
  log(open ? "open" : "close", detail);
  if (open) {
    // A new connection must say hello first; a session that was connected stays alive until the timeout, so a
    // reconnection of the same game session goes on.
    if (state_ == State::Idle) state_ = State::AwaitHello;
    if (state_ == State::Connected) state_ = State::AwaitHello;
    last_heard_ = d_.clock.now();
  }
}

std::string GameLink::send(const std::string& type, nlohmann::json data, const std::string& reply_to, bool urgent) {
  if (!open_) return {};
  Envelope e;
  e.type = type;
  e.id = ids_.next();
  e.reply_to = reply_to;
  e.session = session_;
  e.time = wall_ms(d_.clock);
  e.data = std::move(data);
  if (d_.schemas) {
    if (std::string err = d_.schemas->validate(e); !err.empty()) ulana::log::error("protocol", "outgoing {} invalid: {}", type, err);
  }
  std::string text = dump(e);
  log("out", text);
  last_sent_ = d_.clock.now();
  if (type == "positions") d_.transport.send_positions(std::move(text));
  else d_.transport.send(std::move(text), urgent || !reply_to.empty());
  return e.id;
}

void GameLink::result(const std::string& reply_to, const char* code, const std::string& detail) {
  send("result", {{"code", code}, {"detail", detail}}, reply_to, true);
}

void GameLink::refuse_connection(const std::string& reason, const std::string& detail, const std::string& reply_to) {
  nlohmann::json d{{"reason", reason}, {"detail", detail}};
  if (reason == "version") d["supported"] = {kProtocolVersion, kProtocolVersion};
  send("refused", std::move(d), reply_to, true);
  log("note", "refused: " + reason + " " + detail);
  if (d_.notify) d_.notify(Severity::warning, "A game mod was refused: " + detail);
  d_.transport.drop_client();
  open_ = false;
  if (state_ == State::AwaitHello && session_.empty()) state_ = State::Idle;
}

void GameLink::handle_hello(const Envelope& e) {
  Hello h;
  const auto& d = e.data;
  h.protocol = d.value("protocol", 0);
  h.game_id = d.value("game_id", "");
  h.mod_version = d.value("mod_version", "");
  h.game_session = d.value("game_session", "");
  h.process_id = d.value("process_id", std::int64_t{0});
  if (d.contains("capabilities") && d["capabilities"].is_object()) h.capabilities = d["capabilities"];
  if (h.protocol != kProtocolVersion) {
    refuse_connection("version", "This mod speaks protocol " + std::to_string(h.protocol) + "; ULANA speaks " +
                                     std::to_string(kProtocolVersion) + ".",
                      e.id);
    return;
  }
  std::string reason = "invalid", detail;
  auto welcome = d_.accept ? d_.accept(h, &reason, &detail) : std::optional<nlohmann::json>(nlohmann::json::object());
  if (!welcome) {
    refuse_connection(reason, detail, e.id);
    return;
  }
  const bool resumed = !session_.empty() && session_ == h.game_session;
  const std::string old_session = session_;
  hello_ = h;
  declared_context_.clear();
  for (const auto& k : parse_mod_context_keys(h.capabilities)) declared_context_.insert(k.key);
  declared_world_.clear();
  for (const auto& k : parse_mod_world_context_keys(h.capabilities)) declared_world_.insert(k.key);
  session_ = h.game_session;
  state_ = State::Connected;
  last_heard_ = d_.clock.now();
  if (h.capabilities.contains("subtitles") && h.capabilities["subtitles"].is_object())
    limits.max_chars = h.capabilities["subtitles"].value("max_chars", 0);
  (*welcome)["server"] = "ULANA";
  (*welcome)["protocol"] = kProtocolVersion;
  (*welcome)["heartbeat_s"] = timing.heartbeat_s;
  (*welcome)["timeout_s"] = timing.timeout_s;
  send("welcome", std::move(*welcome), e.id, true);
  log("note", std::string(resumed ? "resumed " : "connected ") + h.game_id + " " + h.mod_version + " session " + h.game_session);
  // A reconnection with a new session = the game was reloaded meanwhile.
  if (!old_session.empty() && !resumed && d_.to_engine) d_.to_engine({"", engine::GameSession{session_, h.has("reports_saves")}});
}

void GameLink::on_message(const std::string& text) {
  log("in", text);
  last_heard_ = d_.clock.now();
  auto parsed = parse_envelope(text);
  if (!parsed) {
    if (state_ == State::AwaitHello) refuse_connection("invalid", "The first message is not a valid envelope: " + parsed.error(), "");
    else result("", engine::codes::kInvalid, parsed.error());
    return;
  }
  Envelope& e = *parsed;
  if (d_.schemas) {
    if (std::string err = d_.schemas->validate_envelope(to_json(e)); !err.empty()) {
      if (state_ == State::AwaitHello) refuse_connection("invalid", err, e.id);
      else result(e.id, engine::codes::kInvalid, err);
      return;
    }
  }
  const bool known = !d_.schemas || d_.schemas->has(e.type);
  if (known && d_.schemas) {
    if (std::string err = d_.schemas->validate_data(e.type, e.data); !err.empty()) {
      if (e.type == "hello_ULANA" || state_ == State::AwaitHello) refuse_connection("invalid", err, e.id);
      else result(e.id, engine::codes::kInvalid, err);
      return;
    }
  }
  if (e.type == "hello_ULANA") {
    handle_hello(e);
    return;
  }
  if (state_ != State::Connected) {
    refuse_connection("invalid", "The first message must be hello_ULANA.", e.id);
    return;
  }
  if (!known) {
    result(e.id, engine::codes::kUnknownType, "Unknown message type " + e.type + ".");
    return;
  }
  if (e.type == "game_session") {
    session_ = e.data.value("game_session", session_);
  } else if (!e.session.empty() && e.session != session_) {
    result(e.id, engine::codes::kOldSession, "A message of an older game session.");
    return;
  }
  if (e.type == "heartbeat") {
    if (d_.to_app) d_.to_app(e.type, e.data);
    return;
  }
  if (e.type == "goodbye_ULANA") {
    go_lost(e.data.value("reason", std::string()), true);
    return;
  }
  // Messages of an optional item are taken only from a mod that declared it.
  if (e.type == "vanilla_line" && !hello_.has("vanilla_lines")) {
    result(e.id, engine::codes::kNotAllowed, "This mod did not declare the vanilla_lines capability.");
    return;
  }
  if (e.type == "target") {
    if (e.reply_to.empty() || pending_targets_.erase(e.reply_to) == 0) {
      result(e.id, engine::codes::kNotAllowed, "No get_target to answer.");
      return;
    }
    if (d_.to_app) d_.to_app(e.type, e.data);
    return;
  }
  std::optional<Refusal> refusal;
  auto body = to_request(e.type, e.data, &refusal);
  if (refusal) {
    result(e.id, refusal->code, refusal->detail);
    return;
  }
  if (body) {
    note_undeclared_context(*body);
    std::optional<engine::PlayerChanged> implied;
    if (const auto* u = std::get_if<engine::CharactersUpdate>(&*body)) {
      // Without the player_changed capability, a different player in the update is a player change (no near hint).
      for (const auto& c : u->characters)
        if (c.is_player) {
          const bool differs = player_ && (!player_->unique_id.empty() && !c.unique_id.empty()
                                                ? player_->unique_id != c.unique_id
                                                : ascii_lower(player_->name) != ascii_lower(c.name));
          if (differs && !hello_.has("player_changed")) implied = engine::PlayerChanged{c, player_->name, std::nullopt};
          player_ = c;
        }
    } else if (const auto* pc = std::get_if<engine::PlayerChanged>(&*body)) {
      player_ = pc->new_player;
    }
    if (!e.id.empty()) {
      const auto* add = std::get_if<engine::AddCharacter>(&*body);
      const auto* rem = std::get_if<engine::RemoveCharacter>(&*body);
      const auto* end = std::get_if<engine::EndConversation>(&*body);
      if ((add && add->reason.empty()) || (rem && rem->reason.empty()) || (end && end->reason.empty()))
        player_requests_.insert(e.id);
    }
    if (d_.to_engine) d_.to_engine({e.id, std::move(*body)});
    if (implied && d_.to_engine) d_.to_engine({"", std::move(*implied)});
    return;
  }
  if (d_.to_app) d_.to_app(e.type, e.data);
}

void GameLink::go_lost(const std::string& reason, bool goodbye) {
  if (state_ == State::Idle) return;
  log("note", std::string(goodbye ? "goodbye: " : "lost: ") + reason);
  const bool was_connected = state_ == State::Connected || !session_.empty();
  state_ = State::Idle;
  session_.clear();
  player_requests_.clear();
  pending_targets_.clear();
  undeclared_logged_.clear();
  limits = {};
  player_.reset();
  // The game is gone: its connection is released, so the next game is served on any transport. A file bridge never
  // closes by itself; without this it would stay the active transport and a WebSocket game would be refused busy.
  d_.transport.drop_client();
  open_ = false;
  if (was_connected && d_.lost) d_.lost(reason, goodbye);
}

void GameLink::tick() {
  d_.transport.tick();
  if (session_.empty()) return;
  const auto now = d_.clock.now();
  if (now - last_heard_ > ms(timing.timeout_s)) {
    go_lost(open_ ? "The game stopped answering." : "The connection to the game was lost.", false);
    return;
  }
  if (state_ == State::Connected && open_ && now - last_sent_ >= ms(timing.heartbeat_s)) send("heartbeat", nlohmann::json::object());
}

void GameLink::from_engine(const engine::GameCommand& c) {
  if (state_ != State::Connected) return;
  // Messages for an optional item go only to a mod that declared it.
  if (c.type == "look_at" && !hello_.has("look_at")) return;
  if (c.type == "request_context" && !hello_.has("context")) return;
  if (c.type == "get_target" && !hello_.has("target_query")) return;
  if (c.type == "action" && !hello_.has("actions")) return;
  if (c.type == "player_line") {
    // To a mod that shows the player's lines, or that takes this line's voice (audio / envelope).
    const auto& caps = hello_.capabilities;
    const bool shows = caps.contains("subtitles") && caps["subtitles"].is_object() && caps["subtitles"].value("player_lines", false);
    const auto j = nlohmann::json::parse(c.json, nullptr, false);
    const bool voiced = j.is_object() && (j.contains("audio") || j.contains("envelope"));
    if (!shows && !voiced) return;
  }
  for (auto& [type, data] : from_command(c, limits)) {
    std::string id = send(type, std::move(data));
    if (type == "get_target") pending_targets_.insert(std::move(id));  // its target answer is awaited
  }
}

std::optional<std::string> GameLink::ask_target() {
  if (state_ != State::Connected || !hello_.has("target_query")) return std::nullopt;
  std::string id = send("get_target", nlohmann::json::object());
  pending_targets_.insert(id);
  return id;
}

void GameLink::note_undeclared_context(const engine::RequestBody& body) {
  auto check = [&](const std::vector<engine::ContextBlock>& blocks) {
    for (const auto& b : blocks)
      if (!declared_context_.contains(b.key) && undeclared_logged_.insert(b.key).second)
        log("note", "context key " + b.key + " not declared by the mod: its character blocks are not used");
  };
  auto facts = [&](const std::vector<engine::CharacterFacts>& list) {
    for (const auto& f : list) check(f.context);
  };
  if (const auto* u = std::get_if<engine::CharactersUpdate>(&body)) facts(u->characters);
  else if (const auto* a = std::get_if<engine::AddCharacter>(&body)) facts(a->characters);
  else if (const auto* p = std::get_if<engine::PlayerChanged>(&body)) check(p->new_player.context);
  else if (const auto* c = std::get_if<engine::ContextUpdate>(&body); c && !c->character.empty()) check(c->blocks);
  else if (c)
    for (const auto& b : c->blocks)
      if (engine::is_world_variable_key(b.key) && !declared_world_.contains(b.key) && undeclared_logged_.insert("world:" + b.key).second)
        log("note", "world context key " + b.key + " not declared by the mod: its world blocks are not used");
}

std::string GameLink::local_request(engine::RequestBody body) {
  std::string id = "local_" + std::to_string(++local_seq_);
  log("note", "local " + std::string(engine::request_name(body)) + " " + id);
  if (d_.to_engine) d_.to_engine({id, std::move(body)});
  return id;
}

void GameLink::ack(const engine::Ack& a) {
  if (state_ != State::Connected || a.id.empty() || a.id.rfind("local_", 0) == 0) return;
  send("result", result_data(a), a.id, true);
  if (player_requests_.erase(a.id) == 0 || !d_.notify) return;
  // The player added, removed or ended through the mod: the outcome goes to the overlay, one notice.
  std::string text;
  auto add = [&](const std::string& s) {
    if (s.empty() || text.find(s) != std::string::npos) return;
    text += (text.empty() ? "" : " ") + s;
  };
  for (const auto& it : a.items) add(it.detail);
  add(a.why);
  if (!text.empty()) d_.notify(Severity::info, std::move(text));
}

}  // namespace ulana::protocol
