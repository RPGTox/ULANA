#include "core/llm/sentence_stream.hpp"

#include "core/log/log.hpp"
#include "core/text.hpp"

namespace ulana::llm {

NarrationHandling narration_handling_from(std::string_view s) {
  if (s == "speaker") return NarrationHandling::Speaker;
  if (s == "narrator") return NarrationHandling::Narrator;
  if (s == "off") return NarrationHandling::Off;
  return NarrationHandling::Cut;
}

SentenceStream::SentenceStream(ParserConfig config) : cfg_(std::move(config)) {
  state_.speaker = cfg_.first_speaker;
  chain_.push_back(std::make_unique<ChangeCharacterStage>(cfg_.speakers));
  if (cfg_.narration != NarrationHandling::Off)
    chain_.push_back(std::make_unique<NarrationStage>(to_u32(cfg_.narration_start), to_u32(cfg_.narration_end),
                                                      to_u32(cfg_.speech_start), to_u32(cfg_.speech_end)));
  chain_.push_back(std::make_unique<SentenceEndStage>());
  chain_.push_back(std::make_unique<ActionsStage>(cfg_.actions));
  bool has_player = false;
  for (const auto& s : cfg_.speakers) has_player = has_player || s.is_player;
  // Filtering comes before the length and count stages: a removed sentence is neither merged nor counted.
  if (cfg_.greeting_filter && has_player) {
    auto g = std::make_unique<GreetingFilterStage>(cfg_.reply_counts, cfg_.last_player_text);
    greeting_ = g.get();
    chain_.push_back(std::move(g));
  }
  chain_.push_back(std::make_unique<LengthStage>(cfg_.min_words));
  auto m = std::make_unique<MaxCountStage>(cfg_.max_sentences, !has_player);
  max_count_ = m.get();
  chain_.push_back(std::move(m));
  for (const auto& st : chain_)
    for (char32_t c : st->cut_indicators())
      if (indicators_.find(c) == std::u32string::npos) indicators_ += c;
}

void SentenceStream::emit(std::optional<ParsedSentence>& s, std::vector<ParsedSentence>& out) {
  if (!s) return;
  if (!(cfg_.narration == NarrationHandling::Cut && s->type == SentenceType::Narration)) {
    s->text = std::string(trim(s->text));
    out.push_back(std::move(*s));
  }
  s.reset();
}

void SentenceStream::drain(std::vector<ParsedSentence>& out, bool at_end) {
  const std::string cleaned = clean_text(raw_, indicators_);
  while (!state_.stop && consumed_ < cleaned.size()) {
    const std::string_view rest = std::string_view(cleaned).substr(consumed_);
    const std::size_t m = match_prefix(rest, indicators_, true);
    if (m == std::string::npos) return;
    // The indicator run reaches the end of what arrived: more may follow ("?" then "!").
    if (m == rest.size() && !at_end) return;
    std::string current = refused_ + std::string(rest.substr(0, m));
    refused_.clear();
    consumed_ += m;
    parsed_.reset();
    for (auto& stage : chain_) {
      if (!parsed_) parsed_ = stage->cut(current, state_);
      if (parsed_) stage->modify(parsed_, pending_, state_);
      if (state_.stop) break;
    }
    if (state_.stop) return;
    refused_ = std::move(current);
    emit(parsed_, out);
  }
}

std::vector<ParsedSentence> SentenceStream::feed(std::string_view chunk) {
  std::vector<ParsedSentence> out;
  if (finished_ || state_.stop || chunk.empty()) return out;
  raw_ += chunk;
  drain(out, false);
  return out;
}

std::vector<ParsedSentence> SentenceStream::finish(bool cancelled) {
  std::vector<ParsedSentence> out;
  if (finished_) return out;
  if (!state_.stop && !cancelled) drain(out, true);
  finished_ = true;
  emit(parsed_, out);
  emit(pending_, out);
  if (greeting_ && !cancelled)
    if (auto keep = greeting_->sentence_to_keep_character_talking()) emit(keep, out);
  log::info("llm", "Full raw response: {}", trim(raw_));
  return out;
}

}  // namespace ulana::llm
