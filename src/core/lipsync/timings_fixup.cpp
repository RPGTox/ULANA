#include "core/lipsync/timings_fixup.hpp"

#include <algorithm>
#include <cmath>
#include <format>

namespace ulana::lipsync {

namespace {
int frames_to_ms(long long frame, int rate) {
  return static_cast<int>(std::llround(static_cast<double>(frame) * 1000.0 / static_cast<double>(rate)));
}
}  // namespace

Expected<LipTimings, std::string> build_timings(const RawAlignment& raw, const TimingsInfo& info, const VisemeMap& visemes) {
  if (info.duration_ms <= 0) return unexpected(std::string("clip has no duration"));
  if (raw.frame_rate <= 0) return unexpected(std::string("bad frame rate"));
  const int dur = info.duration_ms;
  const int rate = raw.frame_rate;
  const int n = static_cast<int>(raw.words.size());
  if (n > dur) return unexpected(std::string("more words than milliseconds"));

  // Word bounds in ms, clamped, strictly increasing (each word at least 1 ms).
  std::vector<int> ws(n), we(n);
  for (int i = 0; i < n; ++i) {
    ws[i] = std::clamp(frames_to_ms(raw.words[i].start_frame, rate), 0, dur);
    we[i] = std::clamp(frames_to_ms(static_cast<long long>(raw.words[i].start_frame) + raw.words[i].frames, rate), 0, dur);
  }
  int prev = 0;
  for (int i = 0; i < n; ++i) {  // forward: no overlap, at least 1 ms
    ws[i] = std::max(ws[i], prev);
    we[i] = std::max(we[i], ws[i] + 1);
    prev = we[i];
  }
  int next = dur;
  for (int i = n - 1; i >= 0; --i) {  // backward: inside the clip
    we[i] = std::min(we[i], next);
    ws[i] = std::min(ws[i], we[i] - 1);
    next = ws[i];
  }
  // Gaps under kGapCloseMs are closed into the earlier entry (or the first word starts at 0).
  for (int i = 0; i < n; ++i) {
    const int before = i == 0 ? 0 : we[i - 1];
    if (ws[i] - before > 0 && ws[i] - before < kGapCloseMs) {
      if (i == 0) ws[i] = 0;
      else we[i - 1] = ws[i];
    }
  }
  if (n > 0 && dur - we[n - 1] > 0 && dur - we[n - 1] < kGapCloseMs) we[n - 1] = dur;

  LipTimings t;
  t.duration_ms = dur;
  t.language = info.language;
  t.phoneset = info.phoneset;
  auto silence = [&](int a, int b) {
    if (b > a) t.entries.push_back({EntryKind::Silence, a, b, {}, "sil"});
  };
  int cursor = 0;
  for (int i = 0; i < n; ++i) {
    const auto& w = raw.words[i];
    if (w.phones.empty()) return unexpected(std::format("word '{}' has no phonemes", w.text));
    silence(cursor, ws[i]);
    t.entries.push_back({EntryKind::Word, ws[i], we[i], w.text, {}});
    // Phone boundaries inside the word: b[0] = word start, b[k] = phone k start, b[m] = word end.
    const int m = static_cast<int>(w.phones.size());
    std::vector<int> b(m + 1);
    b[0] = ws[i];
    b[m] = we[i];
    for (int k = 1; k < m; ++k) b[k] = std::clamp(frames_to_ms(w.phones[k].start_frame, rate), b[k - 1], we[i]);
    std::vector<LipEntry> phones;
    for (int k = 0; k < m; ++k) {
      if (b[k + 1] <= b[k]) continue;  // zero length: merged into its neighbour
      const std::string next_phone = k + 1 < m ? w.phones[k + 1].phone : std::string();
      phones.push_back({EntryKind::Phone, b[k], b[k + 1], normalize_phone(w.phones[k].phone),
                        visemes.classify(w.phones[k].phone, next_phone)});
    }
    if (phones.empty())  // a 1 ms word: its first phone covers it
      phones.push_back({EntryKind::Phone, ws[i], we[i], normalize_phone(w.phones[0].phone),
                        visemes.classify(w.phones[0].phone, m > 1 ? w.phones[1].phone : std::string())});
    phones.front().start_ms = ws[i];
    phones.back().end_ms = we[i];
    t.entries.insert(t.entries.end(), phones.begin(), phones.end());
    cursor = we[i];
  }
  silence(cursor, dur);
  if (auto err = validate(t); !err.empty()) return unexpected(std::move(err));
  return t;
}

}  // namespace ulana::lipsync

namespace ulana::lipsync {

std::vector<RawPhone> spread_phones(const std::vector<std::string>& phones, int start_frame, int frames) {
  static const std::vector<std::string> kVowels = {"AA", "AE", "AH", "AO", "AW", "AY", "EH", "ER", "EY",
                                                   "IH", "IY", "OW", "OY", "UH", "UW"};
  std::vector<RawPhone> out;
  if (phones.empty()) return out;
  std::vector<double> w;
  double total = 0;
  for (const auto& p : phones) {
    const auto n = normalize_phone(p);
    w.push_back(std::find(kVowels.begin(), kVowels.end(), n) != kVowels.end() ? 2.0 : 1.0);
    total += w.back();
  }
  double acc = 0;
  for (std::size_t i = 0; i < phones.size(); ++i) {
    const int s = start_frame + static_cast<int>(std::lround(acc / total * frames));
    acc += w[i];
    const int e = start_frame + static_cast<int>(std::lround(acc / total * frames));
    out.push_back({phones[i], s, std::max(0, e - s)});
  }
  return out;
}

}  // namespace ulana::lipsync
