// Text splitting for synthesis: text with nothing to
// say (empty, punctuation or emoji only) is skipped; text longer than the chunk limit is cut at
// sentence ends (. ! ? ... and CJK 。！？), then at commas / semicolons / colons, then at spaces,
// then hard (never inside a UTF-8 character). Sentences are packed into chunks up to the limit.
#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace ulana {

// True when the text contains at least one letter or digit (something a voice can say).
bool is_speakable(std::string_view text);

std::vector<std::string> split_for_speech(std::string_view text, std::size_t max_chars);

}  // namespace ulana
