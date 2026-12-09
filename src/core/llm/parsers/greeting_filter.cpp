#include "core/llm/parsers/greeting_filter.hpp"

#include <regex>

#include "core/log/log.hpp"
#include "core/text.hpp"

namespace ulana::llm {

namespace {
// ---- patterns ------------------------------------------------------------------------------------------
const std::string kDuration =
    R"((?:a\s+(?:long\s+|good\s+|little\s+)?while|quite\s+(?:a|some)\s+(?:while|time)|a\s+long\s+time)"
    R"(|(?:far\s+|way\s+)?too\s+long|so\s+long|some\s+time|ages|an\s+age))";
const std::string kPerfect = R"((?:'ve|'d|\s+have|\s+had|\s+last)*\s+)";
const std::string kSinceLastMeeting =
    R"(since\s+(?:)"
    R"((?:we|i|you))" + kPerfect + R"((?:saw|seen|see)\s+(?:you|each\s+other|your\s+face))"
    R"(|we)" + kPerfect + R"((?:spoke|spoken|talked|met|crossed|spent|shared|were\s+last))"
    R"(|i)" + kPerfect + R"((?:spoke|spoken|talked)\s+(?:to|with)\s+you)"
    R"(|you)" + kPerfect + R"((?:stopped|dropped|came|come|visited|were\s+last|been\s+(?:here|around|by)))"
    R"(|our\s+(?:last|paths)|your\s+last|last))";

std::string join(const std::vector<std::string>& parts) {
  std::string out;
  for (std::size_t i = 0; i < parts.size(); ++i) out += (i ? "|" : "") + parts[i];
  return out;
}

const std::regex& time_gap_re() {
  static const std::regex re(
      join({
          R"((?:\bit(?:'s|\s+is|\s+has)?\s+|^\W*|[,;:]\s*)been\s+)" + kDuration + R"(\b(?!\s+since\b))",
          R"(\bbeen\s+(?:)" + kDuration + R"(|days|weeks|months|years)\s+)" + kSinceLastMeeting,
          R"(\blong\s+time\s+(?:no\s+see\b|)" + kSinceLastMeeting + ")",
          R"(\b(?:haven't|hadn't|have\s+not|not)\s+seen\s+(?:you|your\s+face)\s+(?:(?:in|for)\s+(?:a\s|an\s|some\s|so\s|too\s|far\s|ages|days|weeks|months|years)|[^.?!]*\b(?:lately|recently)\b))",
          R"(\bwhere(?:\s+have|'ve|\s+had|'d)?\s+you\s+been\b)",
          R"(\byou(?:'re|\s+are)\s+back\b)",
          R"(\byou(?:'ve|\s+have)\s+(?:come\s+back|returned)\b)",
          R"(\bback\b[^.?!]*\bso\s+soon\b)",
      }),
      std::regex::ECMAScript | std::regex::icase);
  return re;
}

// A removed question does not reach the history, so the model tends to ask it again.
constexpr int kRepliesToFilterPurpose = 3;

const std::regex& purpose_re() {
  static const std::regex re(
      join({
          R"(\bwhat(?:'s|\s+is|\s+has|\s+was)?(?:\s+it(?:\s+that)?)?\s+(?:brings?|brought)\s+(?:you\b|ye\b|an?\s))",
          R"(\bwhat(?:'s|\s+has)\s+(?:got(?:ten)?\s+)?you\s+(?:out|here|in|up|around|about|wandering)\b)",
          R"(\bwhat\s+business\s+(?:do\s+you\s+have|have\s+you)(?:\s+(?:here|in|out|at|around)\b|\s*[,?.!]|\s*$))",
          R"(\bwhat(?:'s|\s+is)\s+your\s+business(?:\s+(?:here|in|at|around)\b|(?:\s+then)?\s*[?.!]|\s*$))",
          R"(\bwhat(?:'re|\s+are)\s+you\s+doing(?:\s+(?:here|out|in|at|around|on|up|down)\b|(?:\s+(?:then|now|tonight|today))?\s*[,?.!]|\s*$))",
          R"(\bwhy\s+are\s+you\s+(?:\w+\s+)?here\b)",
          R"(\bwhy\s+are\s+you\s+out\b)",
          R"(\bwhy\s+(?:have|did)\s+you\s+come\b)",
          R"(\b(?:are\s+you|or)\s+(?:just\s+)?passing\s+through\b)",
          R"(\bare\s+you\s+(?:new\s+(?:here|to|in|around)\b|lost\b|here\s+(?:for|to|on|about|seeking|looking)\b))",
          R"(\b(?:didn't|did\s+not|wasn't|was\s+not|never)\s+expect(?:ed|ing)?\s+(?:to\s+see\s+)?(?:you|anyone|visitors?|company)\b)",
      }),
      std::regex::ECMAScript | std::regex::icase);
  return re;
}

// If the player brings up the subject, the character may talk about it.
const std::regex& player_raises_re() {
  static const std::regex re(
      R"(\b(?:how\s+long|a\s+while|long\s+time|too\s+long|ages|since\s+(?:we|i|you|last)|last\s+(?:saw|seen|met|spoke|time))"
      R"(|haven't\s+seen|have\s+not\s+seen|been\s+away|i'?m\s+back|i\s+am\s+back|came\s+back|come\s+back|returned)"
      R"(|remember\s+me|missed\s+me|where\s+(?:have\s+|'ve\s+)?(?:you|i)\s+been)\b)",
      std::regex::ECMAScript | std::regex::icase);
  return re;
}

std::string normalize(std::string_view s) { return replace_all(s, "\xE2\x80\x99", "'"); }  // ’ -> '
}  // namespace

bool GreetingFilterStage::is_time_gap(std::string_view text) {
  const std::string t = normalize(text);
  return std::regex_search(t, time_gap_re());
}
bool GreetingFilterStage::is_purpose(std::string_view text) {
  const std::string t = normalize(text);
  return std::regex_search(t, purpose_re());
}
bool GreetingFilterStage::player_raises_time_gap(std::string_view text) {
  const std::string t = normalize(text);
  return std::regex_search(t, player_raises_re());
}

GreetingFilterStage::GreetingFilterStage(std::map<int, int> reply_counts, std::string_view last_player_text)
    : reply_counts_(std::move(reply_counts)), time_gap_allowed_(player_raises_time_gap(last_player_text)) {}

void GreetingFilterStage::modify(std::optional<ParsedSentence>& s, Pending&, GenState&) {
  if (!s || s->type != SentenceType::Speech) return;
  // A sentence that triggers an action has to reach the game.
  if (s->actions.empty()) {
    const auto it = reply_counts_.find(s->speaker);
    const int replies = it == reply_counts_.end() ? 0 : it->second;
    const bool common = (!time_gap_allowed_ && is_time_gap(s->text)) || (replies < kRepliesToFilterPurpose && is_purpose(s->text));
    if (common) {
      log::info("llm", "Filtered greeting commonality: {}", trim(s->text));
      last_removed_ = std::move(s);
      s.reset();
      return;
    }
  }
  kept_speech_ = true;
}

std::optional<ParsedSentence> GreetingFilterStage::sentence_to_keep_character_talking() const {
  return kept_speech_ ? std::nullopt : last_removed_;
}

}  // namespace ulana::llm
