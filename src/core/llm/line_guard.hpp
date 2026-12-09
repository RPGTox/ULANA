// Line guard: the model must never speak as the current
// player character. Three layers:
//   1. stop strings "<player>:" (and its first name) are added to every reply request, updated at
//      once after a switch;
//   2. the parser stops the reply when a "<player>:" prefix appears, and the conversation never
//      speaks a sentence whose speaker is the player or not a participant;
//   3. a reply that leaves no valid line is asked again once with the retry_reminder part, then
//      the characters say nothing this turn. Each case is logged with its prompt.
#pragma once

#include <string>
#include <vector>

namespace ulana::llm {

// "Tav:" and, for a name of several words, "Shadow:"-style first-name variants ("Farengar:").
std::vector<std::string> player_stop_strings(const std::string& player_name);

}  // namespace ulana::llm
