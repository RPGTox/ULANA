#include "core/engine/requests.hpp"

#include "core/engine/commands.hpp"

namespace ulana::engine {

namespace {
template <class... Ts>
struct Overloaded : Ts... {
  using Ts::operator()...;
};
template <class... Ts>
Overloaded(Ts...) -> Overloaded<Ts...>;
}  // namespace

bool is_immediate(const RequestBody& body) {
  // Lane: only start and player lines are ordered.
  return !std::holds_alternative<StartConversation>(body) && !std::holds_alternative<PlayerLine>(body);
}

const char* request_name(const RequestBody& body) {
  return std::visit(Overloaded{[](const CharactersUpdate&) { return "characters_update"; },
                               [](const StartConversation&) { return "start_conversation"; },
                               [](const AddCharacter&) { return "add_character"; },
                               [](const RemoveCharacter&) { return "remove_character"; },
                               [](const EndConversation&) { return "end_conversation"; },
                               [](const PlayerLine&) { return "player_line"; },
                               [](const PlayerChanged&) { return "player_changed"; },
                               [](const GameEvent&) { return "game_event"; },
                               [](const NpcReaction&) { return "npc_reaction"; },
                               [](const InterruptSpeech&) { return "interrupt_speech"; },
                               [](const RememberEvent&) { return "remember_event"; },
                               [](const VanillaLine&) { return "vanilla_line"; },
                               [](const ContextUpdate&) { return "context_update"; },
                               [](const ActionResult&) { return "action_result"; },
                               [](const GameSaved&) { return "game_saved"; },
                               [](const GameSession&) { return "game_session"; },
                               [](const GameLost&) { return "game_lost"; },
                               [](const InputState&) { return "input_state"; },
                               [](const LineEventIn&) { return "line_event"; },
                               [](const ListenState&) { return "listen_state"; }},
                    body);
}

const char* status_name(Status s) {
  switch (s) {
    case Status::Idle: return "idle";
    case Status::Starting: return "starting";
    case Status::Thinking: return "thinking";
    case Status::Speaking: return "speaking";
    case Status::YourTurn: return "your_turn";
    case Status::Listening: return "listening";
    case Status::Summarizing: return "summarizing";
    case Status::Ending: return "ending";
  }
  return "idle";
}

namespace codes {
bool known(std::string_view code) {
  for (const char* c : {kDone, kAlreadyIn, kNotIn, kNoConversation, kSpeakerNotIn, kUnknownType, kOldSession, kExternalOff, kNamePresent,
                        kInvalidName, kOnePlayer, kInvalid, kNotAllowed})
    if (code == c) return true;
  return false;
}
}  // namespace codes

}  // namespace ulana::engine
