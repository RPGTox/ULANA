#include "core/memory/trust.hpp"

#include "core/text.hpp"

namespace ulana::memory {

int messages_led_by(const std::vector<ConversationRecord>& records, std::string_view player_name) {
  const std::string want = fold_name(player_name);
  int n = 0;
  for (const auto& r : records) {
    // The player of the part before the first player line: that line's speaker, else the record's
    // player participant.
    std::string current;
    for (const auto& l : r.lines)
      if (l.was_player && l.kind != "switch") {
        current = fold_name(l.speaker);
        break;
      }
    if (current.empty())
      for (const auto& p : r.participants)
        if (p.was_player) {
          current = fold_name(p.name);
          break;
        }
    std::string last;
    bool in_run = false;
    for (const auto& l : r.lines) {
      if (l.kind == "switch") {  // a switch: the new player leads from here
        current = fold_name(l.speaker);
        in_run = false;  // the new player's first line is a message of its own, even after their own NPC line
        continue;
      }
      if (l.kind == "event" || l.kind == "system") continue;
      if (l.was_player) current = fold_name(l.speaker);
      const bool new_message = !in_run || l.speaker != last;
      last = l.speaker;
      in_run = true;
      if (new_message && !want.empty() && current == want) ++n;
    }
  }
  return n;
}

prompts::Trust trust_from_messages(int n) {
  if (n < 1) return prompts::Trust::Stranger;
  if (n < 10) return prompts::Trust::Acquaintance;
  if (n < 50) return prompts::Trust::Friend;
  return prompts::Trust::CloseFriend;
}

}  // namespace ulana::memory
