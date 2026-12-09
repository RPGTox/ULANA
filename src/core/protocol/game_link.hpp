// GameLink: the game protocol's session state machine. It parses and
// validates every message, answers the handshake, keeps the session and the liveness, routes game messages to the
// engine (as requests) or to the App, and turns the engine's commands and acks into messages. One game at a
// time. Runs on the UI thread; OS-free.
#pragma once

#include <chrono>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>

#include <nlohmann/json.hpp>

#include "core/clock.hpp"
#include "core/engine/commands.hpp"
#include "core/engine/requests.hpp"
#include "core/notify/notification_center.hpp"
#include "core/protocol/codec.hpp"
#include "core/protocol/envelope.hpp"
#include "core/protocol/protocol_log.hpp"
#include "core/protocol/schemas.hpp"
#include "core/protocol/transport.hpp"

namespace ulana::protocol {

struct Hello {
  int protocol = 0;
  std::string game_id, mod_version, game_session;
  std::int64_t process_id = 0;
  nlohmann::json capabilities = nlohmann::json::object();
  // A capability is declared when present and not false.
  bool has(const char* key) const;
};

struct LinkTiming {
  double heartbeat_s = 2.0;
  double timeout_s = 6.0;
};

class GameLink {
 public:
  enum class State { Idle, AwaitHello, Connected };

  struct Deps {
    const IClock& clock;
    const SchemaSet* schemas = nullptr;  // null: no validation (some tests)
    ITransport& transport;
    ProtocolLog* log = nullptr;
    // The App accepts a hello (returns the welcome data) or refuses it (nullopt, `reason` = version / busy / invalid,
    // `detail` for the mod and the user).
    std::function<std::optional<nlohmann::json>(const Hello&, std::string* reason, std::string* detail)> accept;
    std::function<void(engine::Request)> to_engine;
    // Game messages that are not engine requests (positions, line answers, display mode, target...).
    std::function<void(const std::string& type, const nlohmann::json& data)> to_app;
    // The game is gone after it was accepted: heartbeat lost, connection lost past the timeout, goodbye (its reason).
    std::function<void(const std::string& reason, bool goodbye)> lost;
    std::function<void(Severity, std::string)> notify;
  };

  explicit GameLink(Deps d);
  ~GameLink();

  void tick();  // heartbeat out, timeout, transport tick
  void from_engine(const engine::GameCommand& c);
  void ack(const engine::Ack& a);
  // A request of ULANA's own participants panel while a game is connected: it reaches the engine like the
  // mod's (same checks, same results); its result stays in ULANA (ids "local_<n>"). Returns the id.
  std::string local_request(engine::RequestBody body);
  // Any message to the game (no-op when no game is connected). Returns its id.
  std::string send(const std::string& type, nlohmann::json data, const std::string& reply_to = {}, bool urgent = false);
  // Asks the game which character the player targets (get_target). Only to a mod that declared target_query:
  // nullopt (nothing sent) otherwise. Its answer (target, reply_to = the id) reaches the app once.
  std::optional<std::string> ask_target();

  State state() const { return state_; }
  bool connected() const { return state_ == State::Connected; }
  const Hello& hello() const { return hello_; }
  const std::string& session() const { return session_; }
  LinkTiming timing;
  LineLimits limits;

 private:
  void on_connection(bool open, const std::string& detail);
  void on_message(const std::string& text);
  void handle_hello(const Envelope& e);
  void result(const std::string& reply_to, const char* code, const std::string& detail);
  void refuse_connection(const std::string& reason, const std::string& detail, const std::string& reply_to);
  void go_lost(const std::string& reason, bool goodbye);
  void log(std::string_view dir, std::string_view text);
  // Character context blocks with a key the mod did not declare, and location / time / weather world blocks the mod
  // did not declare: one protocol log note per key and connection.
  void note_undeclared_context(const engine::RequestBody& body);

  Deps d_;
  State state_ = State::Idle;
  bool open_ = false;  // a transport connection is open
  Hello hello_;
  std::string session_;
  IdSequence ids_{"u"};
  std::uint64_t local_seq_ = 0;
  // Ids of add / remove / end requests without a reason: the player did them (keys, spells, powers), so their
  // result is shown in the overlay.
  std::set<std::string> player_requests_;
  std::optional<engine::CharacterFacts> player_;  // the player of the latest characters_update
  std::set<std::string> pending_targets_;          // get_target ids not answered yet
  std::set<std::string> declared_context_;         // character context keys of the hello
  std::set<std::string> declared_world_;           // world context keys of the hello (location, time, weather)
  std::set<std::string> undeclared_logged_;        // undeclared keys already noted on this connection
  SteadyTime last_heard_{};
  SteadyTime last_sent_{};
};

}  // namespace ulana::protocol
