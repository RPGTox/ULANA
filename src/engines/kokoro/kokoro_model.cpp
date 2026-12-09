#include "engines/kokoro/kokoro_model.hpp"

#include <espeak-ng/speak_lib.h>
#include <nlohmann/json.hpp>
#include <onnxruntime_cxx_api.h>

#include "core/text.hpp"
#include "engines/espeak_phonemizer.hpp"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <map>
#include <utility>

namespace fs = std::filesystem;

namespace ulana::engines::kokoro {

namespace {

// ---- UTF-8 helpers --------------------------------------------------------------------------

// Splits a UTF-8 string into code points (each kept as its UTF-8 bytes).
std::vector<std::string> code_points(const std::string& s) {
  std::vector<std::string> out;
  for (size_t i = 0; i < s.size();) {
    const unsigned char c = static_cast<unsigned char>(s[i]);
    const size_t n = c < 0x80 ? 1 : (c >> 5) == 0x6 ? 2 : (c >> 4) == 0xE ? 3 : (c >> 3) == 0x1E ? 4 : 1;
    out.push_back(s.substr(i, n));
    i += n;
  }
  return out;
}

void replace_all(std::string& s, const std::string& from, const std::string& to) {
  if (from.empty()) return;
  for (size_t pos = 0; (pos = s.find(from, pos)) != std::string::npos; pos += to.size()) s.replace(pos, from.size(), to);
}

// misaki: re.sub(r'(\S)̩', r'ᵊ\1', ps) — syllabic mark becomes a schwa before the consonant.
std::string syllabic_to_schwa(const std::string& s) {
  const std::string mark = "\xCC\xA9";  // U+0329
  auto cps = code_points(s);
  std::string out;
  for (size_t i = 0; i < cps.size(); ++i) {
    if (i + 1 < cps.size() && cps[i + 1] == mark && cps[i] != " ") {
      out += "\xE1\xB5\x8A" + cps[i];  // ᵊ + consonant
      ++i;
    } else if (cps[i] != mark) {
      out += cps[i];
    }
  }
  return out;
}

// Tables from misaki/espeak.py (hexgrad/misaki, Apache-2.0): espeak IPA (tie '^') -> Kokoro symbols.
// English fallback, longest keys first.
const std::vector<std::pair<std::string, std::string>>& english_e2m() {
  static const std::vector<std::pair<std::string, std::string>> table = [] {
    std::vector<std::pair<std::string, std::string>> t = {
        {"\xCA\x94\xCB\x8Cn\xCC\xA9", "\xCA\x94n"}, {"\xCA\x94n\xCC\xA9", "\xCA\x94n"},  // ʔˌn̩, ʔn̩ -> ʔn
        {"a^\xC9\xAA", "I"}, {"a^\xCA\x8A", "W"},                                        // a^ɪ, a^ʊ
        {"d^\xCA\x92", "\xCA\xA4"},                                                      // d^ʒ -> ʤ
        {"e^\xC9\xAA", "A"}, {"e", "A"},                                                 // e^ɪ, e
        {"t^\xCA\x83", "\xCA\xA7"},                                                      // t^ʃ -> ʧ
        {"\xC9\x94^\xC9\xAA", "Y"},                                                      // ɔ^ɪ
        {"\xC9\x99^l", "\xE1\xB5\x8Al"},                                                 // ə^l -> ᵊl
        {"\xCA\xB2o", "jo"}, {"\xCA\xB2\xC9\x99", "j\xC9\x99"}, {"\xCA\xB2", ""},        // ʲo ʲə ʲ
        {"\xC9\x9A", "\xC9\x99\xC9\xB9"},                                                // ɚ -> əɹ
        {"r", "\xC9\xB9"},                                                               // r -> ɹ
        {"x", "k"}, {"\xC3\xA7", "k"},                                                   // x, ç -> k
        {"\xC9\x90", "\xC9\x99"},                                                        // ɐ -> ə
        {"\xC9\xAC", "l"},                                                               // ɬ -> l
        {"\xCC\x83", ""},                                                                // combining tilde
    };
    std::stable_sort(t.begin(), t.end(), [](const auto& a, const auto& b) {
      return code_points(a.first).size() > code_points(b.first).size();
    });
    return t;
  }();
  return table;
}

// Other languages (misaki EspeakG2P, version 1.0), applied in sorted key order as misaki does.
const std::vector<std::pair<std::string, std::string>>& other_e2m() {
  static const std::vector<std::pair<std::string, std::string>> table = [] {
    std::vector<std::pair<std::string, std::string>> t = {
        {"a^\xC9\xAA", "I"}, {"a^\xCA\x8A", "W"}, {"d^z", "\xCA\xA3"}, {"d^\xCA\x92", "\xCA\xA4"},
        {"e^\xC9\xAA", "A"}, {"o^\xCA\x8A", "O"}, {"\xC9\x99^\xCA\x8A", "Q"}, {"s^s", "S"},
        {"t^s", "\xCA\xA6"}, {"t^\xCA\x83", "\xCA\xA7"}, {"\xC9\x94^\xC9\xAA", "Y"},
    };
    std::sort(t.begin(), t.end());
    return t;
  }();
  return table;
}

std::string postprocess(std::string ps, const std::string& lang) {
  const bool english = lang.rfind("en", 0) == 0;
  if (english) {
    const bool british = lang == "en-gb";
    for (const auto& [from, to] : english_e2m()) replace_all(ps, from, to);
    ps = syllabic_to_schwa(ps);
    if (british) {
      replace_all(ps, "e^\xC9\x99", "\xC9\x9B\xCB\x90");  // e^ə -> ɛː
      replace_all(ps, "i\xC9\x99", "\xC9\xAA\xC9\x99");   // iə -> ɪə
      replace_all(ps, "\xC9\x99^\xCA\x8A", "Q");          // ə^ʊ -> Q
    } else {
      replace_all(ps, "o^\xCA\x8A", "O");                  // o^ʊ -> O
      replace_all(ps, "\xC9\x9C\xCB\x90\xC9\xB9", "\xC9\x9C\xC9\xB9");  // ɜːɹ -> ɜɹ
      replace_all(ps, "\xC9\x9C\xCB\x90", "\xC9\x9C\xC9\xB9");          // ɜː -> ɜɹ
      replace_all(ps, "\xC9\xAA\xC9\x99", "i\xC9\x99");                 // ɪə -> iə
      replace_all(ps, "\xCB\x90", "");                                  // ː
    }
    replace_all(ps, "o", "\xC9\x94");                        // o -> ɔ (misaki: espeak < 1.52)
    replace_all(ps, "\xC9\xBE", "T");                        // ɾ -> T (model version 1.0)
    replace_all(ps, "\xCA\x94", "t");                        // ʔ -> t
  } else {
    for (const auto& [from, to] : other_e2m()) replace_all(ps, from, to);
    replace_all(ps, "-", "");
  }
  replace_all(ps, "^", "");
  return ps;
}

bool is_punct(const std::string& cp) {
  static const char* p[] = {",", ".", "!", "?", ";", ":", "\xE2\x80\x94", "\xE2\x80\xA6"};  // — …
  for (auto* x : p)
    if (cp == x) return true;
  return false;
}

}  // namespace

// ---- voices -------------------------------------------------------------------------------------

bool load_voice(const fs::path& file, Voice& out) {
  std::ifstream f(file, std::ios::binary);
  if (!f) return false;
  f.seekg(0, std::ios::end);
  const auto bytes = static_cast<size_t>(f.tellg());
  if (bytes == 0 || bytes % (kStyleDim * sizeof(float)) != 0) return false;
  f.seekg(0);
  out.data.resize(bytes / sizeof(float));
  return static_cast<bool>(f.read(reinterpret_cast<char*>(out.data.data()), static_cast<std::streamsize>(bytes)));
}


// ---- engine -------------------------------------------------------------------------------------

struct Kokoro::Impl {
  Ort::Env env{ORT_LOGGING_LEVEL_WARNING, "kokoro"};
  std::unique_ptr<Ort::Session> session;
  std::map<std::string, int64_t> vocab;  // one code point (UTF-8) -> id
  std::string in_ids, in_style, in_speed, out_audio;
};

// espeak-ng stays initialized for the process: it is shared with the phoneme aligner.
Kokoro::Kokoro() : impl_(std::make_unique<Impl>()) {}
Kokoro::~Kokoro() = default;

bool Kokoro::load(const fs::path& models_dir, const std::string& variant, const fs::path& espeak_parent,
                  int threads) {
  // Vocabulary (tokenizer.json "model.vocab").
  std::ifstream tf(models_dir / "tokenizer.json", std::ios::binary);
  if (!tf) {
    error_ = "tokenizer.json not found in " + ulana::to_utf8(models_dir);
    return false;
  }
  const auto tok = nlohmann::json::parse(tf, nullptr, false);
  if (tok.is_discarded() || !tok.contains("model") || !tok["model"].contains("vocab")) {
    error_ = "tokenizer.json: no model.vocab";
    return false;
  }
  for (auto it = tok["model"]["vocab"].begin(); it != tok["model"]["vocab"].end(); ++it)
    impl_->vocab[it.key()] = it.value().get<int64_t>();

  // espeak-ng: phonemes only, data from our folder (never the registry / install prefix). Shared with the
  // phoneme aligner: initialized once, every call under espeak_mutex().
  {
    std::lock_guard lock(espeak_mutex());
    if (!espeak_ensure_initialized(espeak_parent, &error_)) return false;
  }

  // ONNX Runtime session.
  try {
    Ort::SessionOptions opts;
    opts.SetIntraOpNumThreads(threads > 0 ? threads : 4);
    opts.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_ALL);  // in memory only
    const fs::path model = models_dir / "onnx" / (variant + ".onnx");
    impl_->session = std::make_unique<Ort::Session>(impl_->env, model.native().c_str(), opts);
    Ort::AllocatorWithDefaultOptions alloc;
    for (size_t i = 0; i < impl_->session->GetInputCount(); ++i) {
      std::string name = impl_->session->GetInputNameAllocated(i, alloc).get();
      if (name.find("style") != std::string::npos) impl_->in_style = name;
      else if (name.find("speed") != std::string::npos) impl_->in_speed = name;
      else impl_->in_ids = name;
    }
    impl_->out_audio = impl_->session->GetOutputNameAllocated(0, alloc).get();
  } catch (const Ort::Exception& e) {
    error_ = std::string("ONNX Runtime: ") + e.what();
    return false;
  }
  if (impl_->in_ids.empty() || impl_->in_style.empty() || impl_->in_speed.empty()) {
    error_ = "unexpected model inputs";
    return false;
  }
  return true;
}

std::string Kokoro::phonemize(const std::string& text, const std::string& lang) {
  // espeak crashes when phonemizing with no voice loaded (access violation): always check, and fall
  // back to the base language ("fr-fr" -> "fr"). espeak-ng is shared: the voice is
  // selected under the lock on every call, since another user may have changed it.
  std::lock_guard lock(espeak_mutex());
  if (!espeak_select_voice(lang, &error_)) return {};
  // espeak drops clause punctuation: phonemize the text between punctuation marks and put the
  // marks back (misaki uses phonemizer's preserve_punctuation the same way).
  const int mode = 0x02 /* IPA */ | 0x80 /* tie */ | ('^' << 8);
  std::string out, chunk;
  auto flush = [&] {
    if (chunk.find_first_not_of(" \t\r\n") == std::string::npos) {
      chunk.clear();
      return;
    }
    const void* p = chunk.c_str();
    std::string ps;
    while (p) {
      const char* r = espeak_TextToPhonemes(&p, espeakCHARS_UTF8, mode);
      if (!r) break;
      if (!ps.empty() && *r) ps += ' ';
      ps += r;
    }
    if (!out.empty() && out.back() != ' ') out += ' ';
    out += postprocess(ps, lang);
    chunk.clear();
  };
  for (const auto& cp : code_points(text)) {
    if (is_punct(cp)) {
      flush();
      out += cp;
    } else {
      chunk += cp;
    }
  }
  flush();
  return out;
}

std::vector<int64_t> Kokoro::tokenize(const std::string& phonemes) const {
  std::vector<int64_t> ids;
  for (const auto& cp : code_points(phonemes)) {
    auto it = impl_->vocab.find(cp);
    if (it != impl_->vocab.end()) ids.push_back(it->second);  // unknown symbols are dropped
  }
  return ids;
}

bool Kokoro::run_chunk(const std::vector<int64_t>& ids, const Voice& voice, float speed, std::vector<float>& audio) {
  try {
    std::vector<int64_t> input(ids.size() + 2, 0);  // 0 ("$") at both ends
    std::copy(ids.begin(), ids.end(), input.begin() + 1);
    const size_t row = std::min(ids.size(), voice.rows() - 1);  // style row = token count
    std::vector<float> style(voice.data.begin() + static_cast<std::ptrdiff_t>(row * kStyleDim),
                             voice.data.begin() + static_cast<std::ptrdiff_t>((row + 1) * kStyleDim));
    auto mem = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
    const int64_t ids_shape[2] = {1, static_cast<int64_t>(input.size())};
    const int64_t style_shape[2] = {1, kStyleDim};
    const int64_t speed_shape[1] = {1};
    Ort::Value values[3] = {
        Ort::Value::CreateTensor<int64_t>(mem, input.data(), input.size(), ids_shape, 2),
        Ort::Value::CreateTensor<float>(mem, style.data(), style.size(), style_shape, 2),
        Ort::Value::CreateTensor<float>(mem, &speed, 1, speed_shape, 1),
    };
    const char* in_names[3] = {impl_->in_ids.c_str(), impl_->in_style.c_str(), impl_->in_speed.c_str()};
    const char* out_names[1] = {impl_->out_audio.c_str()};
    auto out = impl_->session->Run(Ort::RunOptions{nullptr}, in_names, values, 3, out_names, 1);
    const float* p = out[0].GetTensorData<float>();
    const size_t n = out[0].GetTensorTypeAndShapeInfo().GetElementCount();
    audio.insert(audio.end(), p, p + n);
    return true;
  } catch (const Ort::Exception& e) {
    error_ = std::string("ONNX Runtime: ") + e.what();
    return false;
  }
}

bool Kokoro::synthesize(const std::string& phonemes, const Voice& voice, float speed, std::vector<float>& audio) {
  if (voice.rows() == 0) {
    error_ = "empty voice";
    return false;
  }
  const auto ids = tokenize(phonemes);
  // Chunks of at most kMaxTokens, cut after the last sentence punctuation when possible.
  std::vector<int64_t> punct_ids;
  for (const char* p : {".", "!", "?", ";", ","}) {
    auto it = impl_->vocab.find(p);
    if (it != impl_->vocab.end()) punct_ids.push_back(it->second);
  }
  size_t start = 0;
  while (start < ids.size()) {
    size_t end = std::min(ids.size(), start + kMaxTokens);
    if (end < ids.size()) {
      for (size_t i = end; i > start + kMaxTokens / 2; --i)
        if (std::find(punct_ids.begin(), punct_ids.end(), ids[i - 1]) != punct_ids.end()) {
          end = i;
          break;
        }
    }
    if (!run_chunk(std::vector<int64_t>(ids.begin() + static_cast<std::ptrdiff_t>(start),
                                        ids.begin() + static_cast<std::ptrdiff_t>(end)),
                   voice, speed, audio))
      return false;
    start = end;
  }
  return !audio.empty();
}

}  // namespace ulana::engines::kokoro
