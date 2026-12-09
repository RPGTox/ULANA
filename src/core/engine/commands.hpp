// What the engine sends out and the
// snapshot the UI reads (the only shared state).
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/engine/requests.hpp"
#include "core/notify/notification_center.hpp"

namespace ulana::engine {

// A line for the voice system (spoken through VoiceSystem).
struct SpeakLine {
  std::uint64_t line_id = 0;
  CharacterFacts speaker;  // the voice is chosen from these facts (voice choice order)
  std::string voice_model;  // from the characters list, may be empty
  std::string text;
  bool is_narration = false;
  bool interrupting = false;
  bool system = false;  // goodbye / error line: said, but not part of the conversation
};

enum class Status { Idle, Starting, Thinking, Speaking, YourTurn, Listening, Summarizing, Ending };
const char* status_name(Status s);

struct StatusInfo {
  Status status = Status::Idle;
  std::string who;   // the character thinking / speaking
  std::string text;  // ready-made text for the overlay status line
};

// One entry of the overlay history.
struct HistoryEntry {
  enum class Kind { Line, Event, Narration, Vanilla, Switch, System };
  Kind kind = Kind::Line;
  std::string speaker;
  std::string text;
};

// Commands for the game. Logged by the scenario runner, no consumer in the app.
struct GameCommand {
  std::string type;  // action, pause, block_keys, request_context, conversation_started, ...
  std::string json;  // payload (nlohmann-serialized by the engine)
};

// The closed list of result codes; the protocol sends them as they are.
namespace codes {
inline constexpr const char* kDone = "done";
inline constexpr const char* kAlreadyIn = "ignored:already_in";
inline constexpr const char* kNotIn = "ignored:not_in";
inline constexpr const char* kNoConversation = "ignored:no_conversation";
inline constexpr const char* kSpeakerNotIn = "ignored:speaker_not_in";
inline constexpr const char* kUnknownType = "ignored:unknown_type";
inline constexpr const char* kOldSession = "ignored:old_session";
inline constexpr const char* kExternalOff = "ignored:external_off";  // External mods' events turned off
inline constexpr const char* kNamePresent = "refused:name_present";
inline constexpr const char* kInvalidName = "refused:invalid_name";
inline constexpr const char* kOnePlayer = "refused:one_player";
inline constexpr const char* kInvalid = "refused:invalid";
inline constexpr const char* kNotAllowed = "refused:not_allowed";
bool known(std::string_view code);
}  // namespace codes

struct AckItem {
  std::string who;
  std::string code;
  std::string detail;
};

struct Ack {
  std::string id;
  bool done = true;
  std::string why;
  std::string code = codes::kDone;
  std::vector<AckItem> items;
};

struct EngineSnapshot {
  bool running = false;
  StatusInfo status;
  std::vector<std::string> participants;  // display names, in order
  std::string player;
  // The player character's facts (their voice is chosen from them, like an NPC's): the conversation's player,
  // else the one the game reported for the next conversation; none known: empty.
  std::optional<CharacterFacts> player_facts;
  std::string world;
  std::vector<HistoryEntry> history;  // last lines (the overlay keeps its own scrolling copy)
  bool summarizing = false;            // a previous conversation is being summarized
  std::uint64_t version = 0;
};

}  // namespace ulana::engine
