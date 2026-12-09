// Condensing a memory at its size limit:
// - the last 3 entries are kept as they are, the older ones condensed into one entry (all of them when
//   fewer than 2 would be condensed);
// - major events (sentences in CAPITAL LETTERS) are kept word for word by the model, as the "condense"
//   part asks (never moved by the code, so the timeline stays as the model wrote it);
// - if condensing fails, the entries stay; then, while too long, the oldest entry is forgotten.
#pragma once

#include <functional>
#include <string>
#include <vector>

#include "core/prompts/token_estimate.hpp"

namespace ulana::memory {

// Asks the model to condense `text` (the older entries joined by newlines); "" = it failed.
using CondenseAsk = std::function<std::string(const std::string& text)>;

struct CondenseResult {
  std::vector<std::string> entries;
  bool condensed = false;       // the model's paragraph replaced the older entries
  std::size_t forgotten = 0;    // oldest entries dropped to fit
};

CondenseResult condense(const std::vector<std::string>& entries, int limit_tokens, const prompts::TokenCounter& tokens,
                        const CondenseAsk& ask);

}  // namespace ulana::memory
