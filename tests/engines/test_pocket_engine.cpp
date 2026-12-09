// The real PocketTTS.cpp engine. Skipped when the
// models or the original test voice are missing.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <vector>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <system_error>

#include "core/tts/language.hpp"
#include "engine_test_support.hpp"
#include "engines/pocket_tts_engine.hpp"

using namespace ulana;

namespace {
std::filesystem::path test_voice() { return std::filesystem::path(ULANA_TEST_DATA_DIR) / "audio" / "test_voice.wav"; }
std::filesystem::path scratch(const char* name) {
  auto p = std::filesystem::path(ULANA_ENGINE_TEST_BIN_DIR) / "scratch" / name;
  std::error_code ec;
  std::filesystem::remove_all(p, ec);
  std::filesystem::create_directories(p, ec);
  return p;
}
double peak(const AudioBuffer& a) {
  double p = 0;
  for (float s : a.samples) p = std::max(p, static_cast<double>(std::abs(s)));
  return p;
}
const char* sentence(std::string_view lang) {
  if (lang == "fr") return "Bonjour, voyageur. Le chemin vers le nord est long.";
  if (lang == "de") return "Guten Tag, Reisender. Der Weg nach Norden ist lang.";
  if (lang == "es") return "Hola, viajero. El camino hacia el norte es largo.";
  if (lang == "it") return "Ciao, viaggiatore. La strada verso nord è lunga.";
  if (lang == "pt") return "Olá, viajante. O caminho para o norte é longo.";
  if (lang == "nl") return "Hallo, reiziger. De weg naar het noorden is lang.";
  return "Hello, traveller. The road to the north is long.";
}
}  // namespace

TEST_CASE("PocketTTS.cpp speaks each of its 7 languages", "[engines][pocket]") {
  ULANA_REQUIRE_MODEL(test_voice());
  for (const auto& l : all_languages()) {
    if (l.pocket_folder.empty()) continue;
    const auto model = test::models_dir() / "pocket_tts" / std::string(l.pocket_folder);
    if (!std::filesystem::exists(model / "tokenizer.model")) {
      WARN("not installed: " << model.string());
      continue;
    }
    INFO(std::string(l.code));
    engines::PocketTtsEngine e;
    TtsLoadOptions o;
    o.engine_cache_dir = scratch("pocket_engine");
    o.language = std::string(l.code);
    o.model_dir = model;
    o.threads = 4;
    REQUIRE(e.load(o));
    VoiceRef v{"test", test_voice(), VoiceSource::User};
    auto p = e.prepare_voice(v, "k", {}, CancelToken{});
    REQUIRE(p);
    auto a = e.synthesize(sentence(l.code), *p, CancelToken{});
    REQUIRE(a);
    REQUIRE(a->sample_rate == 24000);
    REQUIRE(a->duration_s() > 1.0);
    REQUIRE(peak(*a) > 0.05);
  }
}

TEST_CASE("PocketTTS.cpp voice cache: mirrored to the content folder and restored after a move", "[engines][pocket]") {
  ULANA_REQUIRE_MODEL(test_voice());
  const auto model = test::models_dir() / "pocket_tts" / "english";
  ULANA_REQUIRE_MODEL(model / "tokenizer.model");
  const auto ulana_dir = scratch("pocket_cache") / "voice_cache" / "pocket";
  const auto content = ulana_dir / "0123456789abcdef";
  TtsLoadOptions o;
  o.model_dir = model;
  o.threads = 4;
  o.engine_cache_dir = ulana_dir / "engine";
  VoiceRef v{"test", test_voice(), VoiceSource::User};
  {
    engines::PocketTtsEngine e;
    REQUIRE(e.load(o));
    auto p = e.prepare_voice(v, "0123456789abcdef", content, CancelToken{});
    REQUIRE(p);
    REQUIRE_FALSE(p->from_cache);
    REQUIRE(std::filesystem::exists(content / "voice.kv"));
    REQUIRE(std::filesystem::exists(content / "voice.emb"));
  }
  // PocketTTS.cpp's own cache is gone (the folder was copied elsewhere): restored from the content folder.
  std::filesystem::remove_all(ulana_dir / "engine");
  engines::PocketTtsEngine e;
  REQUIRE(e.load(o));
  auto p = e.prepare_voice(v, "0123456789abcdef", content, CancelToken{});
  REQUIRE(p);
  REQUIRE(p->from_cache);
}

TEST_CASE("missing PocketTTS.cpp models: ModelMissing, no crash", "[engines][pocket]") {
  engines::PocketTtsEngine e;
  TtsLoadOptions o;
  o.model_dir = test::models_dir() / "pocket_tts" / "klingon";
  auto r = e.load(o);
  REQUIRE_FALSE(r);
  REQUIRE(r.error().code == TtsError::Code::ModelMissing);
}

TEST_CASE("two voices whose clips start with the same silence keep their own voice (voice_hash)",
          "[engines][pocket]") {
  const auto model = test::models_dir() / "pocket_tts" / "english";
  ULANA_REQUIRE_MODEL(model / "tokenizer.model");
  const auto a_src = std::filesystem::path(ULANA_TEST_DATA_DIR) / "audio" / "MaleDefault.wav";
  const auto b_src = std::filesystem::path(ULANA_TEST_DATA_DIR) / "audio" / "FemaleDefault.wav";
  ULANA_REQUIRE_MODEL(a_src);
  ULANA_REQUIRE_MODEL(b_src);
  // Copies of both clips with 0.5 s of silence in front (16-bit PCM WAV: the header is 44 bytes).
  const auto dir = scratch("pocket_hash");
  auto pad = [&](const std::filesystem::path& src, const char* name) {
    std::ifstream in(src, std::ios::binary);
    std::string bytes((std::istreambuf_iterator<char>(in)), {});
    std::string silence(24000, '\0');  // 0.5 s at 24 kHz, 2 bytes per sample
    bytes.insert(44, silence);
    const auto data_size = static_cast<std::uint32_t>(bytes.size() - 44);
    for (int i = 0; i < 4; ++i) bytes[40 + i] = static_cast<char>((data_size >> (8 * i)) & 0xFF);
    const auto riff = static_cast<std::uint32_t>(bytes.size() - 8);
    for (int i = 0; i < 4; ++i) bytes[4 + i] = static_cast<char>((riff >> (8 * i)) & 0xFF);
    const auto out = dir / name;
    std::ofstream(out, std::ios::binary) << bytes;
    return out;
  };
  const auto a = pad(a_src, "A.wav"), b = pad(b_src, "B.wav");
  engines::PocketTtsEngine e;
  TtsLoadOptions o;
  o.model_dir = model;
  o.threads = 4;
  o.engine_cache_dir = dir / "engine";
  REQUIRE(e.load(o));
  auto pa = e.prepare_voice({"A", a, VoiceSource::User}, "ka", {}, CancelToken{});
  auto pb = e.prepare_voice({"B", b, VoiceSource::User}, "kb", {}, CancelToken{});
  REQUIRE(pa);
  REQUIRE(pb);
  // Each voice was conditioned on its own: both KV snapshots were written.
  REQUIRE(std::filesystem::exists(e.pocket_cache_file(a, "kv")));
  REQUIRE(std::filesystem::exists(e.pocket_cache_file(b, "kv")));
  auto la = e.synthesize("The same sentence, twice.", *pa, CancelToken{});
  auto lb = e.synthesize("The same sentence, twice.", *pb, CancelToken{});
  REQUIRE(la);
  REQUIRE(lb);
  REQUIRE(la->samples != lb->samples);
}

namespace {
// Median pitch (Hz) of the voiced 40 ms frames, by autocorrelation (60-400 Hz).
double median_pitch(const AudioBuffer& a) {
  const int sr = a.sample_rate, frame = sr / 25, min_lag = sr / 400, max_lag = sr / 60;
  std::vector<double> f0;
  for (std::size_t s = 0; s + frame + max_lag < a.samples.size(); s += frame) {
    double energy = 0;
    for (int i = 0; i < frame; ++i) energy += a.samples[s + i] * a.samples[s + i];
    if (energy / frame < 1e-3) continue;
    double best = 0;
    int best_lag = 0;
    for (int lag = min_lag; lag <= max_lag; ++lag) {
      double c = 0;
      for (int i = 0; i < frame; ++i) c += a.samples[s + i] * a.samples[s + i + lag];
      if (c > best) best = c, best_lag = lag;
    }
    if (best > 0.5 * energy) f0.push_back(static_cast<double>(sr) / best_lag);
  }
  if (f0.empty()) return 0;
  std::sort(f0.begin(), f0.end());
  return f0[f0.size() / 2];
}
}  // namespace

TEST_CASE("a clip rewritten at the same path speaks with the new voice (regenerate / keep)",
          "[engines][pocket]") {
  const auto model = test::models_dir() / "pocket_tts" / "english";
  ULANA_REQUIRE_MODEL(model / "tokenizer.model");
  const auto male = std::filesystem::path(ULANA_TEST_DATA_DIR) / "audio" / "MaleDefault.wav";
  ULANA_REQUIRE_MODEL(male);
  const auto dir = scratch("pocket_rewrite");
  // The second voice: the same clip read 1.5x faster (header sample rate x1.5), so its pitch is far
  // higher. Two real voices (MaleDefault / FemaleDefault) were only ~25 % apart: too close to be
  // stable from one run to the next.
  const auto high = dir / "high.wav";
  {
    std::ifstream in(male, std::ios::binary);
    std::string bytes((std::istreambuf_iterator<char>(in)), {});
    auto u32 = [&](std::size_t at) {
      std::uint32_t v = 0;
      for (int i = 0; i < 4; ++i) v |= static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[at + i])) << (8 * i);
      return v;
    };
    auto put = [&](std::size_t at, std::uint32_t v) {
      for (int i = 0; i < 4; ++i) bytes[at + i] = static_cast<char>((v >> (8 * i)) & 0xFF);
    };
    put(24, u32(24) * 3 / 2);  // sample rate
    put(28, u32(28) * 3 / 2);  // byte rate
    std::ofstream(high, std::ios::binary) << bytes;
  }
  const auto clip = dir / "Voice.new.wav";  // one path, two contents (like a regenerate candidate)
  engines::PocketTtsEngine e;
  TtsLoadOptions o;
  o.model_dir = model;
  o.threads = 4;
  o.engine_cache_dir = dir / "engine";
  REQUIRE(e.load(o));
  const char* line = "We should rest here tonight, the road is long and the night is cold.";

  std::filesystem::copy_file(male, clip, std::filesystem::copy_options::overwrite_existing);
  auto pm = e.prepare_voice({"Voice (new)", clip, VoiceSource::Designed}, "male", dir / "male", CancelToken{});
  REQUIRE(pm);
  auto lm = e.synthesize(line, *pm, CancelToken{});
  REQUIRE(lm);
  const double f_male = median_pitch(*lm);

  std::filesystem::copy_file(high, clip, std::filesystem::copy_options::overwrite_existing);
  auto pf = e.prepare_voice({"Voice (new)", clip, VoiceSource::Designed}, "high", dir / "high", CancelToken{});
  REQUIRE(pf);
  auto lf = e.synthesize(line, *pf, CancelToken{});
  REQUIRE(lf);
  const double f_female = median_pitch(*lf);
  INFO("male clip " << f_male << " Hz, then the higher clip at the same path " << f_female << " Hz");
  REQUIRE(f_male > 0);
  REQUIRE(f_female > f_male * 1.2);
}
