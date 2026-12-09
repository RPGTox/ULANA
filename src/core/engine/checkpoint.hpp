// Unfinished conversation checkpoint: written
// after every reply, when an event is held and at each reported save; deleted once handled.
#pragma once

#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/memory/memory_store.hpp"

namespace ulana::engine {

// A save reported by the game while the conversation ran: the record had `after_line` lines then.
struct SaveMark {
  std::string save_id;
  std::size_t after_line = 0;
};

struct Checkpoint {
  memory::ConversationRecord record;  // the conversation so far (lines already summarized left out)
  std::string identities;             // {character_identities} of the summary
  std::map<std::string, std::vector<std::string>> closing;  // closing events by base name
  std::string game_session;           // session the conversation started in
  std::vector<SaveMark> save_marks;
  // Settings when it was written (what the user had chosen when it happened).
  bool save_aware_trimming = false;  // resolved: auto = the game reports saves
  bool crash_recovery = false;
  std::string written_at;
};

std::string to_json(const Checkpoint& c);
std::optional<Checkpoint> checkpoint_from_json(std::string_view text);

}  // namespace ulana::engine
