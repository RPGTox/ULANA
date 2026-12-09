// Qwen3-TTS engine and VoiceDesign. Speaks English and Japanese, or reports
// NoDevice cleanly without a Vulkan GPU; designs one voice and frees the 1.7B model after.
#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <cstdlib>
#include <thread>

#include "engine_test_support.hpp"
#include "engines/ggml_backends.hpp"
#include "engines/qwen_tts_engine.hpp"
#include "engines/whisper_stt.hpp"

using namespace ulana;

namespace {
std::filesystem::path qwen_dir() { return test::models_dir() / "qwen3_tts"; }
engines::SetEnv set_env() {
  return [](const char* n, const char* v) {
#ifdef _WIN32
    _putenv_s(n, v);
#else
    setenv(n, v, 1);
#endif
  };
}
}  // namespace

TEST_CASE("Qwen3-TTS speaks English and Japanese (or reports NoDevice)", "[engines][qwen]") {
  ULANA_REQUIRE_MODEL(qwen_dir() / "qwen3-tts-base-0.6b-q8_0.gguf");
  const auto voice = std::filesystem::path(ULANA_TEST_DATA_DIR) / "audio" / "test_voice.wav";
  ULANA_REQUIRE_MODEL(voice);
  for (const char* lang : {"en", "ja"}) {
    INFO(lang);
    engines::QwenTtsEngine e(set_env());
    TtsLoadOptions o;
    o.model_dir = qwen_dir();
    o.root = test::exe_dir();
    o.language = lang;
    o.threads = 4;
    auto r = e.load(o);
    if (!r) {
      REQUIRE(r.error().code == TtsError::Code::NoDevice);
      engines::load_ggml_backends(test::exe_dir());
      REQUIRE(engines::ggml_gpu_devices().empty());
      return;
    }
    auto p = e.prepare_voice({"test", voice, VoiceSource::User}, "k", {}, CancelToken{});
    REQUIRE(p);
    auto a = e.synthesize(std::string(lang) == "ja" ? "\xE3\x81\x93\xE3\x82\x93\xE3\x81\xAB\xE3\x81\xA1\xE3\x81\xAF\xE3\x80\x82"
                                                    : "Hello there, traveller.",
                          *p, CancelToken{});
    REQUIRE(a);
    REQUIRE(a->duration_s() > 0.5);
  }
}

TEST_CASE("Qwen3-TTS VoiceDesign designs a voice from a description", "[engines][qwen]") {
  ULANA_REQUIRE_MODEL(qwen_dir() / "qwen3-tts-voicedesign-1.7b-q8_0.gguf");
  engines::QwenVoiceDesigner d(qwen_dir(), set_env());
  DesignRequest r;
  r.voice_name = "MaleOldSage";
  r.language = "en";
  r.root = test::exe_dir();
  r.description = "An old man with a deep, calm, slightly hoarse voice, speaking slowly and kindly.";
  auto a = d.design(r, CancelToken{});
  REQUIRE(a);
  REQUIRE(a->duration_s() > 3.0);
}

// Switching to Qwen3-TTS while a Qwen3 voice design ran killed ULANA
// ("vkCreateFence: Invalid device"): the engines share one Vulkan device from different worker
// threads. engines::gpu_mutex() makes them take turns; without it this test dies.
TEST_CASE("Qwen3-TTS, Qwen3 VoiceDesign and whisper.cpp on the GPU at the same time", "[engines][qwen]") {
  ULANA_REQUIRE_MODEL(qwen_dir() / "qwen3-tts-base-0.6b-q8_0.gguf");
  ULANA_REQUIRE_MODEL(qwen_dir() / "qwen3-tts-voicedesign-1.7b-q8_0.gguf");
  const auto voice = std::filesystem::path(ULANA_TEST_DATA_DIR) / "audio" / "test_voice.wav";
  ULANA_REQUIRE_MODEL(voice);
  engines::load_ggml_backends(test::exe_dir());
  if (engines::ggml_gpu_devices().empty()) SKIP("no Vulkan device");
  std::atomic<int> design_ok{0}, stt_ok{0};
  std::thread design([&] {
    engines::QwenVoiceDesigner d(qwen_dir(), set_env());
    for (int i = 0; i < 2; ++i) {
      DesignRequest r;
      r.voice_name = "FemaleElfHaughty";
      r.language = "en";
      r.root = test::exe_dir();
      r.description = "A haughty elven woman, cold and precise, mid-thirties.";
      r.seed = 1234 + i;
      if (d.design(r, CancelToken{})) ++design_ok;
    }
  });
  std::thread stt([&] {
    const auto model = test::models_dir() / "whisper" / "ggml-base-q5_1.bin";
    if (!std::filesystem::exists(model)) return;
    engines::WhisperStt w;
    SttOptions so;
    so.model = model;
    so.root = test::exe_dir();
    so.use_gpu = true;
    if (!w.load(so)) return;
    AudioBuffer silence;
    silence.sample_rate = 16000;
    silence.samples.assign(32000, 0.0f);
    for (int i = 0; i < 5; ++i)
      if (w.transcribe(silence, CancelToken{})) ++stt_ok;
  });
  int spoken = 0;
  for (int i = 0; i < 3; ++i) {
    engines::QwenTtsEngine q(set_env());
    TtsLoadOptions o;
    o.model_dir = qwen_dir();
    o.root = test::exe_dir();
    o.language = "en";
    o.threads = 4;
    REQUIRE(q.load(o));
    auto p = q.prepare_voice({"test", voice, VoiceSource::User}, "k", {}, CancelToken{});
    REQUIRE(p);
    if (q.synthesize("Hello there, traveller.", *p, CancelToken{})) ++spoken;
  }
  design.join();
  stt.join();
  REQUIRE(spoken == 3);
  REQUIRE(design_ok == 2);
}

TEST_CASE("Qwen3-TTS audio-token cap follows the line length (runaway warm-up)", "[engines][qwen]") {
  REQUIRE(engines::audio_token_cap("Hello.") == 40);                           // minimum
  REQUIRE(engines::audio_token_cap(std::string(300, 'a')) == 400);             // 2 s + 30 s
  REQUIRE(engines::audio_token_cap("\xE3\x81\x93\xE3\x82\x93\xE3\x81\xAB\xE3\x81\xA1\xE3\x81\xAF") == 40);  // 5 kana: 3.25 s
  REQUIRE(engines::audio_token_cap(std::string(100000, 'a')) == 4096);        // library maximum
}
