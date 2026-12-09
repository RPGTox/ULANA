// Engine requests: facts and asks the engine receives.
// They are the payloads the game mod protocol carries unchanged; they also come from the app (text
// box, mic, conversation panel, overlay hotkeys) and the scenario runner.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace ulana::engine {

// What the game (or the panel / runner) says about one character.
// A context block (no audience).
struct ContextBlock {
  enum class Ttl { Line, Conversation };
  std::string key;
  std::string text;  // empty = remove the block
  int priority = 50;
  Ttl ttl = Ttl::Conversation;
};

struct CharacterFacts {
  std::string unique_id;  // empty for manual sources (panel, runner): matched by name
  std::string template_id;
  std::string name;
  std::string race;
  std::string gender;  // "male", "female", "other" or empty
  std::string voice_hint;
  bool is_player = false;
  std::optional<double> distance_m;  // to the player, when the game reports positions
  // How this NPC regards the player character the game reports with it: "stranger",
  // "acquaintance", "friend", "close_friend", "lover" or "enemy". Empty: ULANA's own (from past conversations).
  std::string trust;
  // Context blocks sent with the facts: stored like a context_update for this character when the request
  // arrives, never kept with a participant.
  std::vector<ContextBlock> context;
};

struct CharactersUpdate {
  std::vector<CharacterFacts> characters;
};
struct StartConversation {
  std::vector<CharacterFacts> characters;  // the NPCs (and optionally the player)
  std::string reason;
};
// One or more characters, applied in order as one step (one reaction, one result each).
struct AddCharacter {
  std::vector<CharacterFacts> characters;
  std::string reason;
  AddCharacter() = default;
  AddCharacter(CharacterFacts c, std::string why) : characters{std::move(c)}, reason(std::move(why)) {}
  AddCharacter(std::vector<CharacterFacts> cs, std::string why) : characters(std::move(cs)), reason(std::move(why)) {}
};
struct RemoveCharacter {
  std::vector<std::string> who;  // unique ids or names
  std::string reason;
  bool uppercase = false;
  RemoveCharacter() = default;
  RemoveCharacter(std::string w, std::string why, bool upper) : who{std::move(w)}, reason(std::move(why)), uppercase(upper) {}
  RemoveCharacter(std::vector<std::string> ws, std::string why, bool upper)
      : who(std::move(ws)), reason(std::move(why)), uppercase(upper) {}
};
struct EndConversation {
  std::string reason;
  bool game_left = false;  // the game quit or went to its menu (goodbye): the overlay history is cleared too
};
struct PlayerLine {
  std::string text;
  bool spoken = false;  // recognised speech (else typed)
};
struct PlayerChanged {
  CharacterFacts new_player;
  std::string old_player;       // name or id; empty = the current player
  std::optional<bool> is_near;  // optional hint from the game
};
struct GameEvent {
  std::string text;
  std::string kind;  // One of the kinds the mod declared (empty: none; the participants do not react)
  // Sent by an external mod through the game mod's API (empty: the game mod's own event). Such an event
  // reacts only by its own `react`; tracked_events / reacting_events do not apply to it.
  std::string source;
  bool react = false;
};
struct NpcReaction {
  std::string text;  // empty = nudge
  bool interrupt = false;
};
// The game stops what is being said (the player turned to the speaker in the game's own dialogue, ...): the
// current reply ends where it is, the conversation goes on. `reason`: roleplay text for the next model call.
struct InterruptSpeech {
  std::string reason;
};
struct RememberEvent {
  std::vector<std::string> names;
  std::string text;
  bool uppercase = false;
};
struct VanillaLine {
  std::string speaker;  // unique id or name
  std::string text;
  std::string listener;
};
struct ContextUpdate {
  std::string character;  // unique id or name; empty = world context
  std::vector<ContextBlock> blocks;
};
struct ActionResult {
  std::string action;
  std::string actor;
  bool success = true;
  std::string reason;
};
struct GameSaved {
  std::string save_id;
};
struct GameSession {
  std::string session_id;
  bool reports_saves = false;
};
struct GameLost {
  std::string reason;
};
struct InputState {
  bool allowed = true;
  std::string reason;
};
// From the voice system: a line the engine asked to speak started / finished / was dropped.
struct LineEventIn {
  // Heard: the line is audible (the game started playing it): its overlay subtitle shows now. Only after a
  // Started with heard_later; otherwise the subtitle shows at Started.
  enum class Kind { Started, Heard, Finished, Dropped };
  std::uint64_t line_id = 0;
  Kind kind = Kind::Started;
  double duration_s = 0;
  bool heard_later = false;  // Started: the game plays the line; its subtitle waits for Heard
};
// From the mic session: listening or not (status, cancellation).
struct ListenState {
  bool listening = false;
};

using RequestBody = std::variant<CharactersUpdate, StartConversation, AddCharacter, RemoveCharacter, EndConversation,
                                 PlayerLine, PlayerChanged, GameEvent, NpcReaction, InterruptSpeech, RememberEvent, VanillaLine,
                                 ContextUpdate, ActionResult, GameSaved, GameSession, GameLost, InputState, LineEventIn,
                                 ListenState>;

struct Request {
  std::string id;  // optional; answered by an ack
  RequestBody body;
};

// Immediate lane: handled at once, even while the engine waits. Ordered requests
// (start, player line) are handled in arrival order and may wait for the right state.
bool is_immediate(const RequestBody& body);
const char* request_name(const RequestBody& body);

}  // namespace ulana::engine
