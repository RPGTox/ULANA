#include "core/engine/events.hpp"

namespace ulana::engine {

void EventQueue::queue_reaction(const std::string& text, bool interrupt) {
  if (text.empty()) nudged_ = true;
  else reaction_events_.push_back(text);
  reaction_ = true;
  interrupt_ = interrupt_ || interrupt;
}

std::vector<std::string> EventQueue::cut(std::vector<std::string> v, int max_count) const {
  // The last `max_count`; 0 = every event (stated explicitly in the setting).
  if (max_count > 0 && v.size() > std::size_t(max_count)) v.erase(v.begin(), v.end() - max_count);
  return v;
}

std::vector<std::string> EventQueue::take_for_player_line(int max_count, const std::vector<std::string>& extra) {
  std::vector<std::string> ctx = events_;
  ctx.insert(ctx.end(), extra.begin(), extra.end());
  std::vector<std::string> out = cut(std::move(ctx), max_count);
  out.insert(out.end(), reaction_events_.begin(), reaction_events_.end());
  clear();
  return out;
}

std::vector<std::string> EventQueue::take_for_reaction(int max_count, const std::string& nudge) {
  std::vector<std::string> out = cut(events_, max_count);
  out.insert(out.end(), reaction_events_.begin(), reaction_events_.end());
  if ((nudged_ || out.empty()) && !nudge.empty()) out.push_back(nudge);
  clear();
  return out;
}

void EventQueue::hold_reaction() {
  events_.insert(events_.end(), reaction_events_.begin(), reaction_events_.end());
  reaction_events_.clear();
  reaction_ = nudged_ = interrupt_ = false;
}

void EventQueue::clear() {
  events_.clear();
  reaction_events_.clear();
  reaction_ = nudged_ = interrupt_ = false;
}

}  // namespace ulana::engine
