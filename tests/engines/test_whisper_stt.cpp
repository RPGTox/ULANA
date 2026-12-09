// whisper.cpp over the shared GGML (a risk check) and a round trip: a sentence
// spoken by PocketTTS.cpp, resampled to 16 kHz, recognised by whisper.cpp (English and French).
#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstdlib>
#include <system_error>

#include "core/audio/resample.hpp"
#include "core/text.hpp"
#include "engine_test_support.hpp"
#include "engines/pocket_tts_engine.hpp"
#include "engines/whisper_stt.hpp"

using namespace ulana;

namespace {
std::filesystem::path model(const char* name) { return test::models_dir() / "whisper" / name; }
SttOptions options(const char* lang) {
  SttOptions o;
  o.model = model("ggml-base-q5_1.bin");
  o.root = test::exe_dir();
  o.language = lang;
  o.threads = 4;
  return o;
}
std::string lower(std::string s) { return fold_name(s); }
}  // namespace

TEST_CASE("whisper.cpp loads on the shared GGML and hears nothing in silence", "[engines][whisper]") {
  ULANA_REQUIRE_MODEL(model("ggml-base-q5_1.bin"));
  engines::WhisperStt stt;
  REQUIRE(stt.load(options("en")));
  AudioBuffer silence;
  silence.sample_rate = 16000;
  silence.samples.assign(16000 * 2, 0.0f);
  auto t = stt.transcribe(silence, CancelToken{});
  REQUIRE(t);
  INFO(*t);
  REQUIRE(t->size() < 40);  // nothing, or a short hallucination the service filters
}

TEST_CASE("missing whisper model: ModelMissing", "[engines][whisper]") {
  engines::WhisperStt stt;
  SttOptions o = options("en");
  o.model = model("ggml-nope.bin");
  auto r = stt.load(o);
  REQUIRE_FALSE(r);
  REQUIRE(r.error().code == SttError::Code::ModelMissing);
}

TEST_CASE("round trip: PocketTTS.cpp speaks, whisper.cpp recognises (en, fr)", "[engines][whisper][pocket]") {
  const auto voice = std::filesystem::path(ULANA_TEST_DATA_DIR) / "audio" / "test_voice.wav";
  ULANA_REQUIRE_MODEL(voice);
  ULANA_REQUIRE_MODEL(model("ggml-base-q5_1.bin"));
  struct Case {
    const char* lang;
    const char* folder;
    const char* text;
    std::vector<const char*> words;
  };
  for (const Case& c : {Case{"en", "english", "The road to the north is long and cold.", {"road", "north", "cold"}},
                        Case{"fr", "french", "La route vers le nord est longue et froide.", {"route", "nord", "froide"}}}) {
    const auto m = test::models_dir() / "pocket_tts" / c.folder;
    if (!std::filesystem::exists(m / "tokenizer.model")) continue;
    INFO(c.lang);
    engines::PocketTtsEngine tts;
    TtsLoadOptions o;
    o.model_dir = m;
    o.threads = 4;
    REQUIRE(tts.load(o));
    auto pv = tts.prepare_voice({"test", voice, VoiceSource::User}, "k", {}, CancelToken{});
    REQUIRE(pv);
    auto audio = tts.synthesize(c.text, *pv, CancelToken{});
    REQUIRE(audio);
    engines::WhisperStt stt;
    REQUIRE(stt.load(options(c.lang)));
    auto heard = stt.transcribe(resample(*audio, 16000), CancelToken{});
    REQUIRE(heard);
    INFO(*heard);
    for (const char* w : c.words) REQUIRE(lower(*heard).find(w) != std::string::npos);
  }
}

// Preliminary, no game running: recognition time of a ~5 s sentence for each shipped model.
// Hidden test: run with  ulana_engine_tests.exe "[.stt-timing]"
TEST_CASE("recognition time of base and small models", "[.stt-timing]") {
  const auto voice = std::filesystem::path(ULANA_TEST_DATA_DIR) / "audio" / "test_voice.wav";
  ULANA_REQUIRE_MODEL(voice);
  engines::PocketTtsEngine tts;
  TtsLoadOptions o;
  o.model_dir = test::models_dir() / "pocket_tts" / "english";
  o.threads = 4;
  REQUIRE(tts.load(o));
  auto pv = tts.prepare_voice({"test", voice, VoiceSource::User}, "k", {}, CancelToken{});
  REQUIRE(pv);
  auto audio = tts.synthesize("We should rest here tonight, because the pass through the mountains will be much easier to cross in the morning light.", *pv, CancelToken{});
  REQUIRE(audio);
  const auto pcm = resample(*audio, 16000);
  for (const char* m : {"ggml-base-q5_1.bin", "ggml-small-q5_1.bin"}) {
    if (!std::filesystem::exists(model(m))) continue;
    engines::WhisperStt stt;
    SttOptions so = options("en");
    so.model = model(m);
    if (const char* th = std::getenv("ULANA_STT_THREADS")) so.threads = std::atoi(th);
    if (const char* g = std::getenv("ULANA_STT_GPU")) so.use_gpu = std::string(g) == "1";
    REQUIRE(stt.load(so));
    for (int run = 0; run < 3; ++run) {
      const auto t0 = std::chrono::steady_clock::now();
      auto heard = stt.transcribe(pcm, CancelToken{});
      const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
      REQUIRE(heard);
      WARN(m << ": " << pcm.duration_s() << " s of speech recognised in " << ms << " ms: " << *heard);
    }
  }
}
