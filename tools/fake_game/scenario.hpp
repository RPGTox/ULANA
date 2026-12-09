// Fake game scenarios: a JSON list of steps the fake game plays against a live
// ULANA, each PASS or FAIL. Every message both ways is checked against protocol/schemas.
//
// { "name": "basic", "description": "...", "steps": [
//     { "send": "hello_ULANA", "data": { ... } },                         // id, session, time filled in
//     { "expect": "welcome", "within_ms": 3000, "data": { "server": "ULANA" } },   // data: a subset to match
//     { "expect": "result", "reply_to": "last", "data": { "code": "done" } },
//     { "expect_none": "npc_line", "for_ms": 1000 },
//     { "wait_ms": 500 },
//     { "heartbeats": false },          // stop / start the automatic heartbeat (every 2 s)
//     { "disconnect": true }, { "connect": true },
//     { "session": "s2" },              // the game session used from now on ("${session}" in data)
//     { "raw": "not json" },            // sent as is
//     { "repeat": 50, "every_ms": 100, "send": "positions", "data": { ... } }
// ] }
#pragma once

#include <memory>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "core/protocol/schemas.hpp"
#include "game_client.hpp"

namespace ulana::fake_game {

struct StepResult {
  std::size_t index = 0;
  std::string what;
  bool pass = false;
  std::string detail;
};

struct RunResult {
  std::string name;
  std::vector<StepResult> steps;
  std::vector<std::string> invalid;  // messages that failed schema validation (both ways)
  std::string report;                // transport report (file bridge counters)
  bool pass() const;
};

// Loads a scenario file (nullopt + error when it is not a valid scenario).
std::optional<nlohmann::json> load_scenario(const std::string& path, std::string* error);

RunResult run_scenario(const nlohmann::json& scenario, IGameClient& client, const protocol::SchemaSet* schemas,
                       const std::string& session, bool verbose);

}  // namespace ulana::fake_game
