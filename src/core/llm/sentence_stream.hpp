// SentenceStream: turns a streamed reply into the
// sentences to voice, through the parser chain. feed() per chunk, finish() at
// the end of the stream. Cleaning runs on the whole reply (a "**" or
// "Well, well, well" split across chunks is caught) and a segment ending in cut indicators waits for
// the next character (a "?!" split across chunks stays together).
#pragma once

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/llm/parsers/greeting_filter.hpp"
#include "core/llm/parsers/stages.hpp"

namespace ulana::llm {

enum class NarrationHandling { Cut, Speaker, Narrator, Off };
NarrationHandling narration_handling_from(std::string_view setting);  // "cut" / "speaker" / "narrator" / "off"

struct ParserConfig {
  std::vector<SpeakerName> speakers;  // participants in the order they joined (player included)
  int first_speaker = 0;              // the last NPC added
  NarrationHandling narration = NarrationHandling::Cut;
  std::string narration_start = "*([", narration_end = "*)]", speech_start = "\"", speech_end = "\"";
  std::vector<ActionKeyword> actions;  // only the actions enabled for this conversation
  bool greeting_filter = false;        // used only when the player takes part
  std::map<int, int> reply_counts;     // earlier replies per speaker (greeting filter)
  std::string last_player_text;
  int min_words = 3;      // number_words_tts
  int max_sentences = 4;  // single or multi
};

class SentenceStream {
 public:
  explicit SentenceStream(ParserConfig config);

  // Sentences ready to voice after this chunk, in order.
  std::vector<ParsedSentence> feed(std::string_view chunk);
  // End of the stream (or `cancelled`: the reply was cut off by the player / an end). Releases the
  // sentence in progress and the pending one; text without a final cut indicator is dropped.
  std::vector<ParsedSentence> finish(bool cancelled = false);

  // The chain asked to leave the stream (sentence limit, or the model started the player's line).
  bool stopped() const { return state_.stop; }
  bool stopped_on_player() const { return state_.stopped_on_player; }
  const std::string& raw() const { return raw_; }
  // Sentences seen by the count limit (narrations included even when cut).
  int counted() const { return max_count_ ? max_count_->count() : 0; }

 private:
  void drain(std::vector<ParsedSentence>& out, bool at_end);
  void emit(std::optional<ParsedSentence>& s, std::vector<ParsedSentence>& out);

  ParserConfig cfg_;
  std::vector<std::unique_ptr<Stage>> chain_;
  GreetingFilterStage* greeting_ = nullptr;
  MaxCountStage* max_count_ = nullptr;
  std::u32string indicators_;
  GenState state_;
  std::string raw_;          // the whole reply as received
  std::size_t consumed_ = 0;  // bytes of the cleaned reply already taken as segments
  std::string refused_;      // text the chain did not use, put in front of the next segment
  std::optional<ParsedSentence> parsed_;
  Pending pending_;
  bool finished_ = false;
};

}  // namespace ulana::llm
