// Game events and reactions waiting for the next message:
//   - game events accumulate until a message takes them; the last `max_count` are kept (0 = all);
//   - reactions queued before they start become one message, in arrival order; an empty reaction is
//     a nudge; `interrupt` is kept if any queued reaction asked for it;
//   - a typed line takes the reaction's events (after the game events) and drops a queued nudge;
//   - a reaction message: game events, then the reaction's events, then the nudge part when nudged
//     or when the message would otherwise be empty.
// Texts are already rendered (event_line part). Engine thread only.
#pragma once

#include <string>
#include <vector>

namespace ulana::engine {

class EventQueue {
 public:
  void add_event(std::string text) { events_.push_back(std::move(text)); }
  void queue_reaction(const std::string& text, bool interrupt);

  bool reaction_pending() const { return reaction_; }
  bool interrupt_requested() const { return reaction_ && interrupt_; }
  bool empty() const { return events_.empty() && !reaction_; }

  // Events going with a player's line (`extra` first: "Interrupting..."); the reaction's
  // events join it and its nudge is dropped.
  std::vector<std::string> take_for_player_line(int max_count, const std::vector<std::string>& extra = {});
  // A reaction message; `nudge` is the rendered nudge part.
  std::vector<std::string> take_for_reaction(int max_count, const std::string& nudge);
  void clear();
  // A queued reaction does not start: its events wait for the next message as game events, its nudge is dropped.
  void hold_reaction();

 private:
  std::vector<std::string> cut(std::vector<std::string> v, int max_count) const;

  std::vector<std::string> events_;           // game events
  std::vector<std::string> reaction_events_;  // events of queued reactions
  bool reaction_ = false, nudged_ = false, interrupt_ = false;
};

}  // namespace ulana::engine
