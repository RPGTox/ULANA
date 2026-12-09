#include "core/engine/recovery.hpp"

#include <algorithm>
#include <format>

namespace ulana::engine {

namespace {
std::size_t last_mark(const Checkpoint& c) {
  const std::size_t n = c.record.lines.size();
  if (c.save_marks.empty()) return 0;  // the game went back to before the conversation started
  return std::min(c.save_marks.back().after_line, n);
}

RecoveryPlan trim(const Checkpoint& c, std::string why) {
  RecoveryPlan p;
  p.action = RecoveryPlan::Action::Trim;
  p.keep_lines = last_mark(c);
  p.dropped_lines = c.record.lines.size() - p.keep_lines;
  p.why = c.save_marks.empty() ? why + ", no save during the conversation"
                               : std::format("{}, cut back to save {}", why, c.save_marks.back().save_id);
  return p;
}

RecoveryPlan keep_all(const Checkpoint& c, std::string why) {
  RecoveryPlan p;
  p.action = RecoveryPlan::Action::KeepAll;
  p.keep_lines = c.record.lines.size();
  p.why = std::move(why);
  return p;
}

RecoveryPlan remove_all(const Checkpoint& c, std::string why) {
  RecoveryPlan p;
  p.action = RecoveryPlan::Action::Delete;
  p.dropped_lines = c.record.lines.size();
  p.why = std::move(why);
  return p;
}
}  // namespace

RecoveryPlan plan_recovery(const Checkpoint& c, LeftBy how) {
  if (how == LeftBy::Crash) {
    if (c.crash_recovery) return keep_all(c, "crash, crash recovery on: everything kept");
    if (c.save_aware_trimming) return trim(c, "crash, save-aware trimming");
    return remove_all(c, "crash, crash recovery and save-aware trimming off: not recovered");
  }
  if (c.save_aware_trimming) return trim(c, "game reloaded or quit, save-aware trimming");
  // Without the save marks, nothing of the conversation is known to be in the loaded game.
  return remove_all(c, "game reloaded or quit, save-aware trimming off: not kept");
}

Kept apply_plan(const Checkpoint& c, const RecoveryPlan& plan) {
  Kept k;
  if (plan.action == RecoveryPlan::Action::Delete) return k;
  k.record = c.record;
  k.record.lines.resize(std::min(plan.keep_lines, c.record.lines.size()));
  if (plan.dropped_lines == 0) {
    k.closing = c.closing;
  } else {
    k.record.removed.clear();
    k.record.end_reason.clear();
  }
  return k;
}

std::size_t talk_lines(const memory::ConversationRecord& r) {
  return static_cast<std::size_t>(std::count_if(r.lines.begin(), r.lines.end(), [](const memory::RecordLine& l) {
    return l.kind == "speech" || l.kind == "narration" || l.kind == "vanilla";
  }));
}

}  // namespace ulana::engine
