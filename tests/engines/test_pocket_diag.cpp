// Diagnostic (hidden): the same sentence with one voice, PocketTTS.cpp int8 vs fp32 and several
// temperatures, 3 runs each; WAVs written for listening.  ulana_engine_tests.exe "[.pocket-diag]"
// Env: ULANA_DIAG_VOICE (path), ULANA_DIAG_TEXT, ULANA_DIAG_OUT (folder).
#include <catch2/catch_test_macros.hpp>

#include <pocket_tts.h>

#include <chrono>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <string>
#include <vector>

#include "core/audio/post_process.hpp"
#include "core/audio/wav.hpp"
#include "core/text.hpp"
#include "engine_test_support.hpp"

using namespace ulana;

TEST_CASE("PocketTTS.cpp precision / temperature diagnostic", "[.pocket-diag]") {
  const char* v = std::getenv("ULANA_DIAG_VOICE");
  const char* t = std::getenv("ULANA_DIAG_TEXT");
  const char* o = std::getenv("ULANA_DIAG_OUT");
  REQUIRE(v);
  const std::string voice = v, text = t ? t : "We should rest here tonight; the pass will be easier to cross in the morning.";
  const std::filesystem::path out = o ? std::filesystem::path(o) : std::filesystem::path(ULANA_ENGINE_TEST_BIN_DIR) / "diag";
  std::filesystem::create_directories(out);
  const std::string models = to_utf8(test::models_dir() / "pocket_tts" / "english");
  const std::string tok = models + "/tokenizer.model";
  struct Cfg { const char* prec; float temp; };
  for (const Cfg& c : {Cfg{"int8", -1}, Cfg{"int8", 0.7f}, Cfg{"fp32", -1}, Cfg{"fp32", 0.7f}}) {
    ptt_config cfg = ptt_config_default();
    cfg.models_dir = models.c_str();
    cfg.voices_dir = models.c_str();
    cfg.tokenizer_path = tok.c_str();
    cfg.precision = c.prec;
    cfg.temperature = c.temp;
    cfg.num_threads = std::getenv("ULANA_DIAG_THREADS") ? std::atoi(std::getenv("ULANA_DIAG_THREADS")) : 8;
    cfg.eos_extra_frames = 1;
    cfg.voice_cache = 0;
    void* h = ptt_create_ex(&cfg);
    REQUIRE(h);
    for (int run = 1; run <= 3; ++run) {
      const auto t0 = std::chrono::steady_clock::now();
      void* s = ptt_stream_start(h, text.c_str(), voice.c_str());
      AudioBuffer a;
      float* chunk = nullptr;
      int n = 0;
      while (ptt_stream_read(s, &chunk, &n) == 1) {
        a.samples.insert(a.samples.end(), chunk, chunk + n);
        ptt_free_audio(chunk);
      }
      ptt_stream_end(s);
      const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
      int jumps = 0;
      for (std::size_t i = 1; i < a.samples.size(); ++i) jumps += std::abs(a.samples[i] - a.samples[i - 1]) > 0.35f ? 1 : 0;
      const std::string name = std::string(c.prec) + "_t" + (c.temp < 0 ? std::string("auto") : std::to_string(c.temp).substr(0, 3)) +
                               "_run" + std::to_string(run) + ".wav";
      std::ofstream(out / name, std::ios::binary) << encode_wav_pcm16(post_process(a, {}).audio);
      WARN(name << ": " << a.duration_s() << " s in " << ms << " ms, raw jumps " << jumps);
    }
    ptt_destroy(h);
  }
}
