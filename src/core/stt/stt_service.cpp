#include "core/stt/stt_service.hpp"

#include <algorithm>
#include <chrono>

#include "core/audio/wav.hpp"
#include "core/log/log.hpp"
#include "core/text.hpp"

namespace ulana {

namespace {
// Phrases whisper produces on silence or noise (lower case, no punctuation), per language.
const std::map<std::string, std::vector<std::string>>& hallucinations() {
  static const std::map<std::string, std::vector<std::string>> lists{
      {"en", {"thank you", "thank you very much", "thanks for watching", "thank you for watching", "you", "bye",
              "please subscribe", "subtitles by the amaraorg community", "so", "okay"}},
      {"fr", {"merci", "merci beaucoup", "sous-titrage st 501", "sous-titres réalisés par la communauté d'amaraorg",
              "abonnez-vous"}},
      {"de", {"danke", "vielen dank", "untertitel im auftrag des zdf", "untertitel der amaraorg-community"}},
      {"es", {"gracias", "muchas gracias", "subtítulos realizados por la comunidad de amaraorg"}},
      {"it", {"grazie", "grazie mille", "sottotitoli creati dalla comunità amaraorg"}},
      {"pt", {"obrigado", "obrigada", "legendas pela comunidade amaraorg"}},
      {"nl", {"dank je", "bedankt", "ondertiteling door de amaraorg gemeenschap"}},
  };
  return lists;
}

std::string normalize(std::string_view t) {
  std::string out;
  for (std::size_t i = 0; i < t.size();) {
    const std::size_t b = i;
    const char32_t c = decode_utf8(t, i);
    if (c < 0x80 && !std::isalnum(static_cast<unsigned char>(c)) && c != ' ' && c != '\'' && c != '-') continue;
    out.append(t.substr(b, i - b));
  }
  std::string folded = fold_name(out);
  // Collapse spaces.
  std::string res;
  for (char c : folded) {
    if (c == ' ' && (res.empty() || res.back() == ' ')) continue;
    res += c;
  }
  while (!res.empty() && res.back() == ' ') res.pop_back();
  return res;
}
}  // namespace

std::string filter_hallucinations(std::string_view text, std::string_view language, double speech_s) {
  // 1. Tags: [BLANK_AUDIO], (music), *sighs*, ♪.
  std::string cleaned;
  int depth = 0;
  bool star = false;
  for (std::size_t i = 0; i < text.size(); ++i) {
    const char c = text[i];
    if (c == '[' || c == '(') { ++depth; continue; }
    if ((c == ']' || c == ')') && depth > 0) { --depth; continue; }
    if (c == '*') { star = !star; continue; }
    if (depth > 0 || star) continue;
    if (text.substr(i, 3) == "\xE2\x99\xAA") { i += 2; continue; }  // music note
    cleaned += c;
  }
  std::string out(trim(cleaned));
  if (out.empty()) return out;
  // 2. Known phrases, only for short utterances (a long sentence that says "thank you" is real).
  if (speech_s < 1.5) {
    const std::string n = normalize(out);
    for (const std::string& lang : {std::string(language), std::string("en")}) {
      auto it = hallucinations().find(lang);
      if (it == hallucinations().end()) continue;
      if (std::find(it->second.begin(), it->second.end(), n) != it->second.end()) return {};
    }
  }
  // 3. Punctuation only.
  bool has_word = false;
  for (std::size_t i = 0; i < out.size();) {
    const char32_t c = decode_utf8(out, i);
    has_word = has_word || (c >= 0x80) || std::isalnum(static_cast<int>(c));
  }
  return has_word ? out : std::string();
}

SttService::SttService(Deps deps) : deps_(std::move(deps)), worker_(deps_.threads) {}

SttService::~SttService() {
  for (auto& [t, token] : tokens_) token.cancel();
}

void SttService::configure(const SttOptions& o) {
  options_ = o;
  worker_.post([this, o] {
    // Same model, threads and device: only the language changes, no reload.
    if (engine_ && loaded_model_ == o.model && loaded_threads_ == o.threads && loaded_gpu_ == o.use_gpu) {
      engine_->set_language(o.language, o.translate);
      return;
    }
    engine_.reset();
    loaded_model_.clear();
    auto e = deps_.factory ? deps_.factory() : nullptr;
    if (!e) return;
    const auto t0 = std::chrono::steady_clock::now();
    auto r = e->load(o);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    if (!r) {
      log::error("stt", "speech recognition could not load {}: {}", to_utf8(o.model), r.error().detail);
      const std::string msg = "Speech recognition could not start (" + r.error().detail + ").";
      if (deps_.post) deps_.post(UiTask{[this, msg] {
        loaded_ = false;
        if (deps_.notify) deps_.notify(msg);
      }});
      return;
    }
    log::info("stt", "speech recognition loaded {} in {:.0f} ms ({})", to_utf8(o.model), ms,
              o.use_gpu ? std::string("graphics card") : "CPU, " + std::to_string(o.threads) + " threads");
    engine_ = std::move(e);
    loaded_model_ = o.model;
    loaded_threads_ = o.threads;
    loaded_gpu_ = o.use_gpu;
    if (deps_.post) deps_.post(UiTask{[this] { loaded_ = true; }});
  });
}

SttService::Ticket SttService::recognize(AudioBuffer pcm, double speech_s, bool save, std::function<void(RecognitionResult)> done) {
  const Ticket t = next_++;
  CancelToken cancel;
  tokens_[t] = cancel;
  const std::string language = options_.language;
  const std::string stamp = save && deps_.timestamp ? deps_.timestamp() : std::string();
  worker_.post([this, pcm = std::move(pcm), speech_s, save, stamp, language, done = std::move(done), cancel, t]() mutable {
    RecognitionResult res;
    res.duration_s = pcm.duration_s();
    if (save && !stamp.empty()) {
      // Debug only: user/temp/mic, cleared at start, never anywhere else.
      const auto file = deps_.mic_save_dir / (stamp + ".wav");
      if (deps_.fs.create_directories(deps_.mic_save_dir, "stt") && deps_.fs.write_atomic(file, encode_wav_pcm16(pcm), "stt"))
        res.saved = file;
    }
    if (cancel.cancelled()) {
      res.error = SttError{SttError::Code::Cancelled, ""};
    } else if (!engine_) {
      res.error = SttError{SttError::Code::ModelMissing, "speech recognition is not loaded"};
    } else {
      const auto t0 = std::chrono::steady_clock::now();
      auto text = engine_->transcribe(pcm, cancel);
      res.recognize_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
      if (!text) res.error = text.error();
      else res.text = filter_hallucinations(*text, language == "auto" ? "en" : language, speech_s);
      log::info("stt", "recognised {:.1f} s in {:.0f} ms: \"{}\"", res.duration_s, res.recognize_ms, res.text);
    }
    if (deps_.post) deps_.post(UiTask{[this, done = std::move(done), res, t] {
      const bool cancelled = !tokens_.contains(t) || tokens_[t].cancelled();
      tokens_.erase(t);
      RecognitionResult r = res;
      if (cancelled) {
        r.text.clear();
        r.error = SttError{SttError::Code::Cancelled, ""};
      }
      done(r);
    }});
  });
  return t;
}

void SttService::cancel(Ticket t) {
  if (auto it = tokens_.find(t); it != tokens_.end()) it->second.cancel();
}

}  // namespace ulana
