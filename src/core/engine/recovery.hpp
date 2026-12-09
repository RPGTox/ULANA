// What happens to an unfinished conversation. Pure: the conversation applies the plan (summary on a worker, logs, checkpoint deleted).
//
// | how it was left               | crash recovery on | off, trimming on    | both off  |
// |-------------------------------|-------------------|---------------------|-----------|
// | crash (ULANA, or game lost)   | keep all          | keep to last save   | delete    |
// | reload / quit (session change,| keep to last save if trimming on, else delete       |
// |   goodbye of the game mod)    |                                                     |
#pragma once

#include <cstddef>
#include <map>
#include <string>
#include <vector>

#include "core/engine/checkpoint.hpp"

namespace ulana::engine {

enum class LeftBy { Crash, Reload };

struct RecoveryPlan {
  enum class Action { KeepAll, Trim, Delete };
  Action action = Action::KeepAll;
  std::size_t keep_lines = 0;     // record lines kept (all for KeepAll, 0 for Delete)
  std::size_t dropped_lines = 0;  // record lines dropped (logged)
  std::string why;                // readable, for the log
};

RecoveryPlan plan_recovery(const Checkpoint& c, LeftBy how);

// The record and closing events that reach the memories under `plan`. Closing events are kept only
// when no line was dropped (a leave after the save mark did not happen in the reloaded game).
struct Kept {
  memory::ConversationRecord record;
  std::map<std::string, std::vector<std::string>> closing;
};
Kept apply_plan(const Checkpoint& c, const RecoveryPlan& plan);

// "talk" lines (speech, narration, vanilla): a record with none has nothing to remember.
std::size_t talk_lines(const memory::ConversationRecord& r);

}  // namespace ulana::engine
