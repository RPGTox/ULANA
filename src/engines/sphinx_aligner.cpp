#include "engines/sphinx_aligner.hpp"

#include <pocketsphinx.h>
#include <pocketsphinx/alignment.h>
#include <pocketsphinx/err.h>
#include <pocketsphinx/search.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <format>
#include <vector>

#include "core/lipsync/align_text.hpp"
#include "core/lipsync/fast_resample.hpp"
#include "core/lipsync/number_words.hpp"
#include "core/lipsync/timings_fixup.hpp"
#include "core/log/log.hpp"
#include "core/text.hpp"

namespace ulana::engines {

namespace {
using Clock = std::chrono::steady_clock;
double ms_since(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }

// PocketSphinx's messages go to ULANA's log (never stderr, never a file).
void sphinx_log(void*, err_lvl_t level, const char* fmt, ...) {
  if (level < ERR_WARN) return;
  char buf[1024];
  va_list ap;
  va_start(ap, fmt);
  std::vsnprintf(buf, sizeof buf, fmt, ap);
  va_end(ap);
  std::string s(buf);
  while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
  if (!s.empty()) log::debug("lipsync", "pocketsphinx: {}", s);
}
void install_log() {
  static std::once_flag once;
  std::call_once(once, [] { err_set_callback(sphinx_log, nullptr); });
}

// "word(2)" -> "word"; fillers and sentence marks ("<sil>", "<s>", "[NOISE]") are not line words.
bool is_filler(const char* name) { return !name || name[0] == '<' || name[0] == '[' || name[0] == '+'; }

std::string join(const std::vector<std::string>& v) {
  std::string s;
  for (const auto& x : v) {
    if (!s.empty()) s += ' ';
    s += x;
  }
  return s;
}
}  // namespace

struct SphinxAligner::Decoder {
  ps_decoder_t* ps = nullptr;
  int frame_rate = 100;
  ~Decoder() {
    if (ps) ps_free(ps);
  }
};

SphinxAligner::SphinxAligner(IFileSystem& fs, std::filesystem::path aligner_root,
                             std::shared_ptr<lipsync::IWordPhonemizer> phonemizer)
    : fs_(fs), root_(std::move(aligner_root)), phonemizer_(std::move(phonemizer)) {
  install_log();
}

SphinxAligner::~SphinxAligner() = default;

const lipsync::AlignerLanguage* SphinxAligner::language(const LanguageCode& lang) {
  std::lock_guard lock(mu_);
  auto it = languages_.find(lang);
  if (it == languages_.end()) {
    auto l = lipsync::load_aligner_language(fs_, root_, lang);
    if (!l) log::info("lipsync", "no phoneme timings for '{}': {}", lang, l.error());
    it = languages_.emplace(lang, l ? std::optional(std::move(*l)) : std::nullopt).first;
  }
  return it->second ? &*it->second : nullptr;
}

bool SphinxAligner::has_language(const LanguageCode& lang) { return language(lang) != nullptr; }

void SphinxAligner::warm_up(const LanguageCode& lang) {
  if (!language(lang)) return;
  const auto t0 = Clock::now();
  std::string error;
  if (decoder(lang, &error)) log::debug("lipsync", "aligner for '{}' ready in {:.0f} ms", lang, ms_since(t0));
  else log::warn("lipsync", "aligner for '{}' not loaded: {}", lang, error);
}

SphinxAligner::Decoder* SphinxAligner::decoder(const LanguageCode& lang, std::string* error) {
  if (auto it = decoders_.find(lang); it != decoders_.end()) return it->second.get();
  const auto* l = language(lang);
  if (!l) {
    *error = "no model";
    return nullptr;
  }
  ps_config_t* config = ps_config_init(nullptr);
  const auto hmm = to_utf8(l->acoustic), dict = to_utf8(l->dict);
  ps_config_set_str(config, "hmm", hmm.c_str());
  ps_config_set_str(config, "dict", dict.c_str());
  ps_config_set_int(config, "samprate", l->sample_rate);
  ps_config_set_str(config, "loglevel", "WARN");
  // Tuning of the language folder (aligner.json "sphinx"); feat.params of the model still applies first.
  if (!l->sphinx_json.empty() && !ps_config_parse_json(config, l->sphinx_json.c_str())) {
    ps_config_free(config);
    *error = "aligner.json: bad \"sphinx\" parameters " + l->sphinx_json;
    return nullptr;
  }
  auto d = std::make_unique<Decoder>();
  d->ps = ps_init(config);
  if (!d->ps) {
    ps_config_free(config);
    *error = std::format("PocketSphinx could not load {}", hmm);
    return nullptr;
  }
  d->frame_rate = static_cast<int>(ps_config_int(ps_get_config(d->ps), "frate"));
  if (d->frame_rate <= 0) d->frame_rate = 100;
  ps_config_free(config);  // ps_init keeps its own reference
  return decoders_.emplace(lang, std::move(d)).first->second.get();
}

Expected<lipsync::LipTimings, lipsync::AlignFailure> SphinxAligner::align(const lipsync::AlignRequest& r,
                                                                         const CancelToken& cancel,
                                                                         lipsync::AlignStats* stats) {
  lipsync::AlignStats local;
  auto& st = stats ? *stats : local;
  auto fail = [&](std::string why) {
    st.detail = std::move(why);
    return unexpected(lipsync::AlignFailure::Failed);
  };
  const auto* l = language(r.language);
  if (!l) return unexpected(lipsync::AlignFailure::NoModel);
  if (!r.audio || r.audio->empty()) return fail("no audio");
  std::string error;
  Decoder* d = decoder(r.language, &error);
  if (!d) return fail(error);

  // Words of the line; unknown ones get phones from their spelling.
  const auto words = lipsync::tokenize_for_alignment(r.text);
  std::vector<std::string> lookups;
  for (const auto& w : words) {
    char* known = ps_lookup_word(d->ps, w.lookup.c_str());
    if (known) {
      std::free(known);  // ps_lookup_word: "allocated and must be freed by the user"
    } else {
      // Pronunciations: espeak-ng's reading of the spelling, and for English numbers every usual reading (the one
      // the voice engine said is the one that aligns: alternates "word(2)", "word(3)"...).
      std::vector<std::string> prons;
      const auto ipa = phonemizer_ ? phonemizer_->ipa(w.text, l->espeak_voice) : std::string();
      if (auto p = l->ipa.to_model_phones(ipa); !p.empty()) prons.push_back(join(p));
      if (r.language == "en")
        for (const auto& reading : lipsync::english_number_readings(w.lookup)) {
          std::string phones;
          bool ok = true;
          for (std::size_t p = 0; ok && p < reading.size();) {
            const auto sp = reading.find(' ', p);
            const auto word = reading.substr(p, sp == std::string::npos ? std::string::npos : sp - p);
            p = sp == std::string::npos ? reading.size() : sp + 1;
            if (char* ph = ps_lookup_word(d->ps, word.c_str())) {
              if (!phones.empty()) phones += ' ';
              phones += ph;
              std::free(ph);
            } else {
              ok = false;
            }
          }
          if (ok && std::find(prons.begin(), prons.end(), phones) == prons.end()) prons.push_back(phones);
        }
      if (prons.empty()) return fail(std::format("no phonemes for '{}' (IPA '{}')", w.text, ipa));
      for (std::size_t k = 0; k < prons.size(); ++k) {
        const auto name = k == 0 ? w.lookup : std::format("{}({})", w.lookup, k + 1);
        if (ps_add_word(d->ps, name.c_str(), prons[k].c_str(), FALSE) < 0)
          return fail(std::format("could not add '{}' ({})", w.text, prons[k]));
      }
      ++st.added_words;
    }
    lookups.push_back(w.lookup);
  }
  if (cancel.cancelled()) return unexpected(lipsync::AlignFailure::Cancelled);

  const auto t0 = Clock::now();
  const auto pcm = lipsync::to_pcm16_at(*r.audio, l->sample_rate);
  st.convert_ms = ms_since(t0);
  const int duration_ms = static_cast<int>(std::lround(r.audio->duration_s() * 1000.0));
  lipsync::TimingsInfo info{duration_ms, r.language, l->phoneset};
  if (words.empty()) {  // nothing to say ("..."): one silence
    auto t = lipsync::build_timings({}, info, l->visemes);
    if (!t) return fail(t.error());
    return std::move(*t);
  }

  const auto t1 = Clock::now();
  const std::string text = join(lookups);
  if (ps_set_align_text(d->ps, text.c_str()) < 0) return fail("ps_set_align_text failed for '" + text + "'");
  auto decode = [&] {
    return ps_start_utt(d->ps) >= 0 && ps_process_raw(d->ps, pcm.data(), pcm.size(), FALSE, TRUE) >= 0 &&
           ps_end_utt(d->ps) >= 0;
  };
  if (!decode()) return fail("word alignment failed");
  st.pass1_ms = ms_since(t1);
  const auto t2 = Clock::now();
  if (cancel.cancelled()) return unexpected(lipsync::AlignFailure::Cancelled);

  lipsync::RawAlignment raw;
  raw.frame_rate = d->frame_rate;
  if (!l->phone_pass) {
    // One pass (aligner.json "phone_pass": false): word bounds from the audio, phones spread inside each word.
    std::size_t next_word = 0;
    for (ps_seg_t* seg = ps_seg_iter(d->ps); seg; seg = ps_seg_next(seg)) {
      const char* name = ps_seg_word(seg);
      if (is_filler(name)) continue;
      if (next_word >= words.size()) {
        ps_seg_free(seg);
        return fail("the alignment has more words than the line");
      }
      int sf = 0, ef = 0;
      ps_seg_frames(seg, &sf, &ef);
      std::vector<std::string> phones;
      if (char* ph = ps_lookup_word(d->ps, name)) {
        std::string s(ph);
        std::free(ph);
        for (std::size_t p = 0; p < s.size();) {
          const auto sp = s.find(' ', p);
          if (sp != p) phones.push_back(s.substr(p, sp == std::string::npos ? std::string::npos : sp - p));
          p = sp == std::string::npos ? s.size() : sp + 1;
        }
      }
      lipsync::RawWord rw;
      rw.text = words[next_word++].text;
      rw.start_frame = sf;
      rw.frames = ef - sf + 1;  // ps_seg_frames: inclusive end frame
      rw.phones = lipsync::spread_phones(phones, rw.start_frame, rw.frames);
      raw.words.push_back(std::move(rw));
    }
    st.align_ms = ms_since(t1);
    if (next_word != words.size()) return fail(std::format("{} of {} words aligned", next_word, words.size()));
    auto t = lipsync::build_timings(raw, info, l->visemes);
    if (!t) return fail(t.error());
    return std::move(*t);
  }
  if (ps_set_alignment(d->ps, nullptr) < 0) return fail("the words could not be aligned with the audio");
  if (!decode()) return fail("phoneme alignment failed");
  ps_alignment_t* al = ps_get_alignment(d->ps);
  if (!al) return fail("no alignment");
  st.pass2_ms = ms_since(t2);
  st.align_ms = ms_since(t1);

  std::size_t next_word = 0;
  for (ps_alignment_iter_t* w = ps_alignment_words(al); w; w = ps_alignment_iter_next(w)) {
    const char* name = ps_alignment_iter_name(w);
    if (is_filler(name)) continue;
    if (next_word >= words.size()) {
      ps_alignment_iter_free(w);
      return fail("the alignment has more words than the line");
    }
    lipsync::RawWord rw;
    rw.text = words[next_word++].text;
    ps_alignment_iter_seg(w, &rw.start_frame, &rw.frames);
    for (ps_alignment_iter_t* p = ps_alignment_iter_children(w); p; p = ps_alignment_iter_next(p)) {
      lipsync::RawPhone rp;
      rp.phone = ps_alignment_iter_name(p) ? ps_alignment_iter_name(p) : "";
      ps_alignment_iter_seg(p, &rp.start_frame, &rp.frames);
      rw.phones.push_back(std::move(rp));
    }
    raw.words.push_back(std::move(rw));
  }
  if (next_word != words.size()) return fail(std::format("{} of {} words aligned", next_word, words.size()));
  auto t = lipsync::build_timings(raw, info, l->visemes);
  if (!t) return fail(t.error());
  return std::move(*t);
}

}  // namespace ulana::engines
