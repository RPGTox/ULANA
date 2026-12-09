#include "core/llm/parsers/stages.hpp"

#include <algorithm>

#include "core/log/log.hpp"
#include "core/text.hpp"

namespace ulana::llm {

void ParsedSentence::append(const ParsedSentence& other) {
  text += " " + other.text;
  for (const auto& a : other.actions)
    if (std::find(actions.begin(), actions.end(), a) == actions.end()) actions.push_back(a);
}

std::u32string to_u32(std::string_view utf8) {
  std::u32string out;
  for (std::size_t i = 0; i < utf8.size();) out += decode_utf8(utf8, i);
  return out;
}

namespace {
bool is_space_cp(char32_t c) {
  return c == U' ' || (c >= U'\t' && c <= U'\r') || c == 0x1C || c == 0x1D || c == 0x1E || c == 0x1F || c == 0x85 ||
         c == 0xA0 || c == 0x1680 || (c >= 0x2000 && c <= 0x200A) || c == 0x2028 || c == 0x2029 || c == 0x202F ||
         c == 0x205F || c == 0x3000;
}
// Python str.lstrip(): leading Unicode spaces removed.
std::string_view trim_left(std::string_view s);

bool in_set(char32_t c, const std::u32string& set) { return set.find(c) != std::u32string::npos; }

// Lower-cased copy for prefix matching (same byte lengths for the scripts fold_name handles).
std::string lower_keep_spaces(std::string_view s) {
  std::string out;
  for (std::size_t i = 0; i < s.size();) {
    const std::size_t start = i;
    const char32_t c = decode_utf8(s, i);
    if (is_space_cp(c)) {
      out.append(s.substr(start, i - start));
    } else {
      std::string f = fold_name(s.substr(start, i - start));
      out += f.size() == i - start ? f : std::string(s.substr(start, i - start));
    }
  }
  return out;
}
std::string_view trim_left(std::string_view s) {
  std::size_t i = 0;
  while (i < s.size()) {
    std::size_t j = i;
    if (!is_space_cp(decode_utf8(s, j))) break;
    i = j;
  }
  return s.substr(i);
}
}  // namespace

int count_words(std::string_view text) {
  int n = 0;
  bool in_word = false;
  for (std::size_t i = 0; i < text.size();) {
    const char32_t c = decode_utf8(text, i);
    if (is_space_cp(c)) {
      in_word = false;
    } else if (!in_word) {
      in_word = true;
      ++n;
    }
  }
  return n;
}

std::size_t match_prefix(std::string_view text, const std::u32string& set, bool run) {
  if (set.empty()) return std::string_view::npos;
  for (std::size_t i = 0; i < text.size();) {
    const char32_t c = decode_utf8(text, i);
    if (!in_set(c, set)) continue;
    if (!run) return i;
    while (i < text.size()) {
      std::size_t j = i;
      if (!in_set(decode_utf8(text, j), set)) break;
      i = j;
    }
    return i;
  }
  return std::string_view::npos;
}

std::string clean_text(std::string_view reply, const std::u32string& cut_indicators) {
  std::string s(reply);
  // "As a <role>, ..." at the start of the reply, decided by the first ", " coming before any cut
  // indicator (stable while the reply grows).
  if (s.starts_with("As a")) {
    const std::size_t comma = s.find(", ");
    const std::size_t cut = match_prefix(s, cut_indicators, false);
    if (comma != std::string::npos && (cut == std::string::npos || comma < cut)) {
      log::info("llm", "Removed '{}' from response", s.substr(0, comma));
      s.erase(0, comma + 2);
    }
  }
  s = replace_all(s, "Well, well, well", "Well well well");
  s = replace_all(s, "\r\n", " ");
  s = replace_all(s, "\n", " ");
  for (char& c : s) {
    if (c == '[' || c == '{') c = '(';
    if (c == ']' || c == '}') c = ')';
  }
  return replace_all(s, "**", "*");
}

// ---- change character ------------------------------------------------------------------------------
ChangeCharacterStage::ChangeCharacterStage(const std::vector<SpeakerName>& speakers) {
  auto put = [&](const std::string& key, int who) {
    for (auto& [k, v] : names_)
      if (k == key) {
        v = who;  // existing key: value replaced, position kept (OrderedDict)
        return;
      }
    names_.emplace_back(key, who);
  };
  for (std::size_t i = 0; i < speakers.size(); ++i) {
    is_player_.push_back(speakers[i].is_player);
    if (speakers[i].is_player) put("player", int(i));
    put(speakers[i].name, int(i));
  }
  std::vector<std::pair<std::string, int>> words;
  for (const auto& [key, who] : std::vector(names_)) {
    const std::string& full = speakers[who].name;
    std::vector<std::string> parts;
    std::string cur;
    for (char c : full) {
      if (c == ' ' || c == '\t') {
        if (!cur.empty()) parts.push_back(std::move(cur));
        cur.clear();
      } else {
        cur += c;
      }
    }
    if (!cur.empty()) parts.push_back(cur);
    if (parts.size() <= 1) continue;
    for (const auto& w : parts)
      if (std::none_of(words.begin(), words.end(), [&](auto& p) { return p.first == w; })) words.emplace_back(w, who);
  }
  for (const auto& [w, who] : words) put(w, who);
}

std::optional<ParsedSentence> ChangeCharacterStage::cut(std::string& text, GenState& st) {
  const std::size_t colon = text.find(':');
  if (colon == std::string::npos) return std::nullopt;
  const std::string left = text.substr(0, colon);
  const std::string after = text.substr(colon + 1);
  // Trailing spaces before the colon are allowed ("Gale :").
  std::string_view left_t = left;
  while (!left_t.empty() && (left_t.back() == ' ' || left_t.back() == '\t')) left_t.remove_suffix(1);
  const std::string left_low = lower_keep_spaces(left_t);
  for (const auto& [name, who] : names_) {
    const std::string name_low = lower_keep_spaces(name);
    if (name_low.empty() || !left_low.ends_with(name_low)) continue;
    const std::string before(trim(left_t.substr(0, left_t.size() - name_low.size())));
    if (!before.empty()) {
      // Text before the switch: said by the current speaker first; the switch is handled next pass.
      ParsedSentence s{st.speaker, before, st.type, {}};
      text = name + ":" + after;
      return s;
    }
    if (is_player_[who]) {
      log::info("llm", "Stopped LLM from speaking on behalf of the player");
      st.stop = true;
      st.stopped_on_player = true;
      text.clear();
      return std::nullopt;
    }
    st.speaker = who;
    st.type = st.unmarked;
    st.state = TextState::Unmarked;
    text = after;
    return std::nullopt;
  }
  return std::nullopt;  // a colon that is not a speaker change
}

// ---- narration ----------------------------------------------------------------------------------
NarrationStage::NarrationStage(std::u32string ns, std::u32string ne, std::u32string ss, std::u32string se)
    : ns_(std::move(ns)), ne_(std::move(ne)), ss_(std::move(ss)), se_(std::move(se)) {
  if (ns_.empty() || ne_.empty()) ns_.clear(), ne_.clear();
  if (ss_.empty() || se_.empty()) ss_.clear(), se_.clear();
}

std::u32string NarrationStage::cut_indicators() const { return ns_ + ne_ + ss_ + se_; }

std::optional<ParsedSentence> NarrationStage::cut(std::string& text, GenState& st) {
  text = std::string(trim_left(text));
  for (;;) {
    std::size_t m = std::string::npos;
    if (st.state == TextState::Unmarked) {
      if ((m = match_prefix(text, ns_, false)) != std::string::npos) {
        st.state = TextState::MarkedNarration;
        st.type = SentenceType::Narration;
        st.unmarked = SentenceType::Speech;
      } else if ((m = match_prefix(text, ss_, false)) != std::string::npos) {
        st.state = TextState::MarkedSpeech;
        st.type = SentenceType::Speech;
        st.unmarked = SentenceType::Narration;
      }
    } else if (st.state == TextState::MarkedSpeech) {
      if ((m = match_prefix(text, se_, false)) != std::string::npos) {
        st.state = TextState::Unmarked;
        st.type = SentenceType::Narration;
        st.unmarked = SentenceType::Narration;
      } else if ((m = match_prefix(text, ns_, false)) != std::string::npos) {
        st.state = TextState::MarkedNarration;
        st.type = SentenceType::Narration;
        st.unmarked = SentenceType::Speech;
      }
    } else {
      if ((m = match_prefix(text, ne_, false)) != std::string::npos) {
        st.state = TextState::Unmarked;
        st.type = SentenceType::Speech;
        st.unmarked = SentenceType::Speech;
      } else if ((m = match_prefix(text, ss_, false)) != std::string::npos) {
        st.state = TextState::MarkedSpeech;
        st.type = SentenceType::Speech;
        st.unmarked = SentenceType::Narration;
      }
    }
    if (m == std::string::npos) return std::nullopt;
    // The matched prefix ends with one indicator code point.
    std::size_t last = 0;
    for (std::size_t i = 0; i < m;) {
      last = i;
      decode_utf8(text, i);
    }
    if (last == 0) {  // the text starts with the indicator: drop it and look again
      text.erase(0, m);
      continue;
    }
    ParsedSentence s{st.speaker, text.substr(0, last),
                     st.type == SentenceType::Narration ? SentenceType::Speech : SentenceType::Narration, {}};
    text.erase(0, m);
    return s;
  }
}

// ---- sentence end -----------------------------------------------------------------------------------
const std::u32string& SentenceEndStage::end_chars() {
  static const std::u32string k = U".?!;。:";
  return k;
}
std::u32string SentenceEndStage::cut_indicators() const { return end_chars(); }

std::optional<ParsedSentence> SentenceEndStage::cut(std::string& text, GenState& st) {
  const std::size_t m = match_prefix(text, end_chars(), true);
  if (m == std::string::npos) return std::nullopt;
  ParsedSentence s{st.speaker, text.substr(0, m), st.type, {}};
  text.erase(0, m);
  return s;
}

// ---- actions -----------------------------------------------------------------------------------------
void ActionsStage::modify(std::optional<ParsedSentence>& s, Pending&, GenState&) {
  if (!s || s->text.find(':') == std::string::npos) return;
  for (const auto& a : actions_) {
    const std::string key = a.keyword + ":";
    if (s->text.find(key) == std::string::npos) continue;
    s->text = std::string(trim(replace_all(s->text, key, "")));
    s->actions.push_back(a.identifier);
    log::info("llm", "action {} in the reply", a.identifier);
  }
}

// ---- length merge ------------------------------------------------------------------------------------
void LengthStage::modify(std::optional<ParsedSentence>& next, Pending& last, GenState&) {
  if (!next) return;
  if (!last) {
    if (count_words(next->text) < min_words_) {
      last = std::move(next);
      next.reset();
    }
    return;
  }
  if (count_words(next->text) < min_words_ || count_words(last->text) < min_words_) {
    if (last->speaker == next->speaker && last->type == next->type) {
      last->append(*next);
      if (count_words(last->text) < min_words_) {
        next.reset();
        return;
      }
      next = std::move(last);
      last.reset();
      return;
    }
  }
  // Both long enough, or they cannot be merged: the pending one goes, the new one waits.
  std::swap(next, last);
}

// ---- max count -----------------------------------------------------------------------------------------
void MaxCountStage::modify(std::optional<ParsedSentence>& s, Pending&, GenState& st) {
  if (!s) return;
  ++count_;
  if (count_ >= max_ && !radiant_) st.stop = true;
}

}  // namespace ulana::llm
