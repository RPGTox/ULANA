// Game protocol <-> engine: game messages become the engine's requests
// (core/engine/requests.hpp), the engine's game commands and acks become protocol messages. OS-free.
#pragma once

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "core/engine/commands.hpp"
#include "core/engine/requests.hpp"

namespace ulana::protocol {

// Character facts: name and gender required (checked by the schema), the rest optional.
engine::CharacterFacts facts_from_json(const nlohmann::json& j);
// Address of a character in messages: its unique id, else its name.
std::string address(const engine::CharacterFacts& f);

struct Refusal {
  const char* code = nullptr;  // engine::codes
  std::string detail;
};

// A game message the engine handles, or nullopt (the App handles it: heartbeat, positions, line answers...).
// `refusal` set: the message is refused with that code and nothing is posted.
std::optional<engine::RequestBody> to_request(const std::string& type, const nlohmann::json& data, std::optional<Refusal>* refusal);

// Exactly one player in a list of characters.
bool one_player(const nlohmann::json& characters);

struct LineLimits {
  int max_chars = 0;  // 0: no split (the mod declared no subtitle limit)
};

using Message = std::pair<std::string, nlohmann::json>;  // type, data
// Engine commands for the game -> protocol messages: none (not for the game), one, or several (a line split to the
// mod's subtitle limit).
std::vector<Message> from_command(const engine::GameCommand& c, const LineLimits& limits);

// An engine ack -> the data of a `result`.
nlohmann::json result_data(const engine::Ack& a);

}  // namespace ulana::protocol
