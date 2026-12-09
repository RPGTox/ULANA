// Greeting commonalities filter: removes
// the time-gap and purpose lines small models open with. English patterns;
// std::regex (ECMAScript) runs them since they use lookaheads and long alternations - a few
// short sentences per reply, so speed does not matter.
#pragma once

#include <map>
#include <optional>
#include <string>

#include "core/llm/parsers/stages.hpp"

namespace ulana::llm {

class GreetingFilterStage : public Stage {
 public:
  // reply_counts: earlier assistant messages per speaker index; last_player_text: the player's last line.
  GreetingFilterStage(std::map<int, int> reply_counts, std::string_view last_player_text);
  void modify(std::optional<ParsedSentence>& s, Pending& pending, GenState& st) override;
  // The last removed sentence when every speech sentence was removed (better a common line than silence).
  std::optional<ParsedSentence> sentence_to_keep_character_talking() const;

  // Exposed for tests.
  static bool is_time_gap(std::string_view text);
  static bool is_purpose(std::string_view text);
  static bool player_raises_time_gap(std::string_view text);

 private:
  std::map<int, int> reply_counts_;
  bool time_gap_allowed_;
  bool kept_speech_ = false;
  std::optional<ParsedSentence> last_removed_;
};

}  // namespace ulana::llm
