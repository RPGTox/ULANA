// Trust per player character: an NPC's trust towards
// a player character counts the talk messages of the parts of its conversations that this character
// led as the player. Each record line says whether its speaker was the player then; a line belongs
// to the part of the latest player line before it (lines before any player line: the first one's).
// Each run of lines by one speaker is one message (events and system lines excluded).
#pragma once

#include <string_view>
#include <vector>

#include "core/memory/memory_store.hpp"
#include "core/prompts/prompt_builder.hpp"

namespace ulana::memory {

int messages_led_by(const std::vector<ConversationRecord>& records, std::string_view player_name);
// Thresholds: < 1 stranger, < 10 acquaintance, < 50 friend, else close friend.
prompts::Trust trust_from_messages(int messages);

}  // namespace ulana::memory
