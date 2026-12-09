// Remember events: the text is kept word
// for word on one line (whitespace collapsed), in capitals when asked. A character outside a running
// conversation (or in one where nothing was said yet) gets it in its memory at once; a participant's
// event is held (held_events.json, MemoryStore::hold_event) and written after the conversation's
// summary - also when the conversation is too short to be summarised.
#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "core/memory/memory_store.hpp"
#include "core/memory/summarizer.hpp"

namespace ulana::memory {

// One line, capitals when `uppercase` (Unicode letters of the common scripts too).
std::string remember_text(std::string_view text, bool uppercase);
std::string to_upper_utf8(std::string_view text);

// Writes `text` to every named memory now (one save), condensing a memory that is too long.
// Blocking when condensing (LLM): run on a worker. False when there is nothing to write.
bool remember_now(MemoryStore& store, Summarizer& summarizer, const std::vector<std::string>& names, const std::string& text);

}  // namespace ulana::memory
