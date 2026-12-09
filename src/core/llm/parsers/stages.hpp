// Output parser chain stages, each with cut() (take a sentence from the text) and modify() (change a cut sentence and the
// pending one). Driven by SentenceStream (sentence_stream.hpp). Text is UTF-8, scanned by code point.
#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ulana::llm {

enum class SentenceType { Speech, Narration };

struct ParsedSentence {
  int speaker = 0;  // index in ParserConfig::speakers
  std::string text;
  SentenceType type = SentenceType::Speech;
  std::vector<std::string> actions;  // action identifiers

  void append(const ParsedSentence& other);
};

enum class TextState { Unmarked, MarkedSpeech, MarkedNarration };

// Shared between the stages for one reply.
struct GenState {
  int speaker = 0;
  SentenceType type = SentenceType::Speech;
  SentenceType unmarked = SentenceType::Speech;
  TextState state = TextState::Unmarked;
  bool stop = false;             // leave the stream (limit reached or the model wrote the player's line)
  bool stopped_on_player = false;
};

using Pending = std::optional<ParsedSentence>;

class Stage {
 public:
  virtual ~Stage() = default;
  // May take a sentence from the front of `text` (text keeps the rest).
  virtual std::optional<ParsedSentence> cut(std::string& /*text*/, GenState&) { return std::nullopt; }
  // May change, hold back (nullopt) or release sentences; `pending` is the one held for merging.
  virtual void modify(std::optional<ParsedSentence>& /*sentence*/, Pending& /*pending*/, GenState&) {}
  // Code points that end a raw segment of the stream (accumulator).
  virtual std::u32string cut_indicators() const { return {}; }
};

// ---- helpers (exposed for tests) -----------------------------------------------------------------
std::u32string to_u32(std::string_view utf8);
// Python str.split() word count (Unicode spaces; CJK without spaces = one word).
int count_words(std::string_view text);
// Byte length of the shortest prefix ending in a code point of `set`, plus the run of set code points
// right after it when `run` (regex ^.*?[set]+ / ^.*?[set]). npos when none.
std::size_t match_prefix(std::string_view text, const std::u32string& set, bool run);

// Cleaning, applied to the whole reply.
std::string clean_text(std::string_view reply, const std::u32string& cut_indicators);

// ---- stages ----------------------------------------------------------------------------------------
struct SpeakerName {
  std::string name;
  bool is_player = false;
};

// Name prefixes: "Name:" switches the speaker; "Player:" or the player's name stops the reply.
class ChangeCharacterStage : public Stage {
 public:
  explicit ChangeCharacterStage(const std::vector<SpeakerName>& speakers);
  std::optional<ParsedSentence> cut(std::string& text, GenState& st) override;
  std::u32string cut_indicators() const override { return U":"; }

 private:
  std::vector<std::pair<std::string, int>> names_;  // name permutations, in order
  std::vector<bool> is_player_;
};

class NarrationStage : public Stage {
 public:
  NarrationStage(std::u32string narration_start, std::u32string narration_end, std::u32string speech_start,
                 std::u32string speech_end);
  std::optional<ParsedSentence> cut(std::string& text, GenState& st) override;
  std::u32string cut_indicators() const override;

 private:
  std::u32string ns_, ne_, ss_, se_;
};

class SentenceEndStage : public Stage {
 public:
  std::optional<ParsedSentence> cut(std::string& text, GenState& st) override;
  std::u32string cut_indicators() const override;
  static const std::u32string& end_chars();  // . ? ! ; 。 : (after NFKC)
};

struct ActionKeyword {
  std::string keyword;     // "Follow" -> "Follow:" in the text (case-sensitive)
  std::string identifier;
};

class ActionsStage : public Stage {
 public:
  explicit ActionsStage(std::vector<ActionKeyword> actions) : actions_(std::move(actions)) {}
  void modify(std::optional<ParsedSentence>& s, Pending& pending, GenState& st) override;
  std::u32string cut_indicators() const override { return U":"; }

 private:
  std::vector<ActionKeyword> actions_;
};

class LengthStage : public Stage {
 public:
  explicit LengthStage(int min_words) : min_words_(min_words) {}
  void modify(std::optional<ParsedSentence>& s, Pending& pending, GenState& st) override;

 private:
  int min_words_;
};

class MaxCountStage : public Stage {
 public:
  MaxCountStage(int max_sentences, bool radiant) : max_(max_sentences), radiant_(radiant) {}
  void modify(std::optional<ParsedSentence>& s, Pending& pending, GenState& st) override;
  int count() const { return count_; }

 private:
  int max_;
  bool radiant_;
  int count_ = 0;
};

}  // namespace ulana::llm
