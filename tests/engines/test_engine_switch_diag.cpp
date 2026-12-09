// Diagnostic: switching PocketTTS.cpp -> Qwen3-TTS in a running ULANA hung
// in the Qwen3 load. Same order as the app: whisper.cpp loaded, PocketTTS.cpp speaking, then Qwen3.
// Hidden: ulana_engine_tests.exe "[.switch]"
#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cmath>
#include <cstdlib>

#include "engine_test_support.hpp"
#include "engines/pocket_tts_engine.hpp"
#include "engines/qwen_tts_engine.hpp"
#include "engines/whisper_stt.hpp"

using namespace ulana;

TEST_CASE("PocketTTS.cpp then Qwen3-TTS in one process", "[.switch]") {
  const auto voice = std::filesystem::path(ULANA_TEST_DATA_DIR) / "audio" / "test_voice.wav";
  const auto t = [] { return std::chrono::steady_clock::now(); };
  const auto ms = [](auto a, auto b) { return std::chrono::duration<double, std::milli>(b - a).count(); };
  engines::WhisperStt stt;
  if (std::getenv("ULANA_DIAG_WHISPER")) {
    SttOptions so;
    so.model = test::models_dir() / "whisper" / "ggml-base-q5_1.bin";
    so.root = test::exe_dir();
    so.use_gpu = std::string(std::getenv("ULANA_DIAG_WHISPER")) == "gpu";
    REQUIRE(stt.load(so));
    WARN("whisper loaded");
  }
  auto pocket = std::make_unique<engines::PocketTtsEngine>();
  TtsLoadOptions po;
  po.model_dir = test::models_dir() / "pocket_tts" / "english";
  po.threads = 10;
  REQUIRE(pocket->load(po));
  auto pv = pocket->prepare_voice({"test", voice, VoiceSource::User}, "k", {}, CancelToken{});
  REQUIRE(pv);
  REQUIRE(pocket->synthesize("Hello there, traveller.", *pv, CancelToken{}));
  WARN("pocket spoke");
  if (!std::getenv("ULANA_DIAG_KEEP_POCKET")) pocket.reset();
  engines::QwenTtsEngine q([](const char* n, const char* v) { _putenv_s(n, v); });
  TtsLoadOptions qo;
  qo.model_dir = test::models_dir() / "qwen3_tts";
  qo.root = test::exe_dir();
  qo.language = "en";
  qo.threads = 10;
  const auto a = t();
  auto r = q.load(qo);
  WARN("qwen load " << (r ? "ok" : "failed") << " in " << ms(a, t()) << " ms");
  REQUIRE(r);
  auto qv = q.prepare_voice({"test", voice, VoiceSource::User}, "k", {}, CancelToken{});
  REQUIRE(qv);
  REQUIRE(q.synthesize("Hello there, traveller.", *qv, CancelToken{}));
  WARN("qwen spoke");
}


#include <fstream>

// Qwen3 speaker embedding of one clip, timed; ULANA_DIAG_EMB_SAVE=<file> writes it,
// ULANA_DIAG_EMB_CMP=<file> compares (cosine) with a saved one. Hidden: "[.qwen-emb]".
TEST_CASE("Qwen3 speaker embedding: time and comparison", "[.qwen-emb]") {
  const auto clip = std::filesystem::path(ULANA_TEST_DATA_DIR) / "audio" / "FemaleDefault_bg3.wav";
  engines::QwenTtsEngine q([](const char* n, const char* v) { _putenv_s(n, v); });
  TtsLoadOptions o;
  o.model_dir = test::models_dir() / "qwen3_tts";
  o.root = test::exe_dir();
  o.language = "en";
  o.threads = 4;
  REQUIRE(q.load(o));
  const auto t0 = std::chrono::steady_clock::now();
  auto p = q.prepare_voice({"x", clip, VoiceSource::User}, "k", {}, CancelToken{});
  const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
  REQUIRE(p);
  const auto& emb = *std::static_pointer_cast<const std::vector<float>>(p->data);
  WARN("embedding of " << emb.size() << " floats in " << ms << " ms");
  if (const char* f = std::getenv("ULANA_DIAG_EMB_SAVE")) std::ofstream(f, std::ios::binary).write(reinterpret_cast<const char*>(emb.data()), emb.size() * 4);
  if (const char* f = std::getenv("ULANA_DIAG_EMB_CMP")) {
    std::vector<float> ref(emb.size());
    std::ifstream(f, std::ios::binary).read(reinterpret_cast<char*>(ref.data()), ref.size() * 4);
    double dot = 0, a = 0, b = 0;
    for (std::size_t i = 0; i < emb.size(); ++i) dot += emb[i] * ref[i], a += emb[i] * emb[i], b += ref[i] * ref[i];
    const double cosine = dot / std::sqrt(a * b);
    WARN("cosine with the saved embedding: " << cosine);
    REQUIRE(cosine > 0.999);
  }
}
