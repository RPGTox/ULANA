// lipsync_bench: speaks lines of 1 to 30 s with
// Pocket TTS and Qwen3-TTS (when their models are installed), force-aligns each clip with the real SphinxAligner
// and prints p50 / p95 / max of "clip complete -> .ulana.ls complete", alone and while another line is being
// synthesized. Writes each clip and its .ulana.ls to --out for a look in an audio editor. Exit code 1 when
// the timing target (p95 <= 80 ms, max <= 150 ms for lines up to 15 s) is missed. Bench / test builds only.
//   lipsync_bench --models <models folder> [--out <folder>] [--runs N] [--engine pocket|qwen3]
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "core/audio/wav.hpp"
#include "core/log/log.hpp"
#include "core/lipsync/ls_format.hpp"
#include "engines/espeak_phonemizer.hpp"
#include "engines/pocket_tts_engine.hpp"
#include "engines/qwen_tts_engine.hpp"
#include "engines/sphinx_aligner.hpp"
#include "std_filesystem.hpp"

using namespace ulana;
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

namespace {
struct Line {
  const char* name;
  const char* text;
};
const Line kLines[] = {
    {"1s", "Yes, my lord."},
    {"5s", "The road to the north is long and cold, and the wolves are hungry this winter."},
    {"15s", "I have walked these hills for thirty years, friend. I know every stone and every stream. If you want to "
            "reach the old fortress before nightfall, you will need a guide, and you will need to leave right now."},
    {"30s", "Listen carefully, because I will only say this once. The king is dead, and his brother has taken the "
            "throne with the help of the northern lords. Nobody in the capital is safe anymore. If you value your life, "
            "you will gather your things, take the eastern road through the forest, and keep walking until you reach "
            "the coast. There is a ship waiting there, and the captain owes me a favour. Tell him that I sent you."},
    {"names", "Ulfric Stormcloak and Astarion met in Neverwinter, in 1492, near Baldur's Gate."},
};

double ms(Clock::duration d) { return std::chrono::duration<double, std::milli>(d).count(); }
double pct(std::vector<double> v, double p) {
  std::sort(v.begin(), v.end());
  return v.empty() ? 0 : v[std::min(v.size() - 1, static_cast<std::size_t>(p * static_cast<double>(v.size() - 1) + 0.5))];
}

std::unique_ptr<ITts> make_engine(const std::string& id, const fs::path& models, const fs::path& root) {
  TtsLoadOptions o;
  o.language = "en";
  o.root = root;
  o.threads = 4;
  std::unique_ptr<ITts> e;
  if (id == "pocket") {
    o.model_dir = models / "pocket_tts" / "english";
    if (!fs::exists(o.model_dir / "tokenizer.model")) return nullptr;
    e = std::make_unique<engines::PocketTtsEngine>();
  } else {
    o.model_dir = models / "qwen3_tts";
    if (!fs::exists(o.model_dir / "qwen3-tts-base-0.6b-q8_0.gguf")) return nullptr;
    e = std::make_unique<engines::QwenTtsEngine>([](const char* n, const char* v) { _putenv_s(n, v); });
  }
  if (auto r = e->load(o); !r) {
    std::printf("  %s: not loaded (%s)\n", id.c_str(), r.error().detail.c_str());
    return nullptr;
  }
  return e;
}
}  // namespace

int main(int argc, char** argv) {
  fs::path models, out = fs::path(argv[0]).parent_path().parent_path() / "lipsync_bench_out";  // <build>/lipsync_bench_out
  int runs = 20;
  std::vector<std::string> engines_wanted = {"pocket", "qwen3"};
  std::string custom_text;  // --text: only this line
  for (int i = 1; i + 1 < argc; i += 2) {
    const std::string a = argv[i];
    if (a == "--models") models = argv[i + 1];
    else if (a == "--out") out = argv[i + 1];
    else if (a == "--runs") runs = std::max(1, std::atoi(argv[i + 1]));
    else if (a == "--engine") engines_wanted = {argv[i + 1]};
    else if (a == "--text") custom_text = argv[i + 1];
  }
  const fs::path root = fs::path(argv[0]).parent_path().empty() ? fs::current_path() : fs::absolute(fs::path(argv[0]).parent_path());
  if (models.empty()) models = root / "models";
  const fs::path voice = fs::path(ULANA_TEST_DATA_DIR) / "audio" / "test_voice.wav";
  fs::create_directories(out);

  if (std::getenv("LIPSYNC_BENCH_LOG")) {  // PocketSphinx and aligner messages on the console
    log::set_level(log::Level::debug);
    log::set_observer([](log::Level, std::string_view tag, std::string_view m) {
      if (tag == "lipsync") std::printf("    [log] %.*s\n", static_cast<int>(m.size()), m.data());
    });
  }
  test::StdFileSystem fsys;
  engines::SphinxAligner aligner(fsys, root / "aligner", std::make_shared<engines::EspeakPhonemizer>(root));
  if (!aligner.has_language("en")) {
    std::printf("no English aligner data in %s\n", (root / "aligner" / "en").string().c_str());
    return 2;
  }
  bool ok = true, any = false;
  for (const auto& id : engines_wanted) {
    auto e = make_engine(id, models, root);
    if (!e) {
      std::printf("%s: models missing or not loadable, skipped\n", id.c_str());
      continue;
    }
    auto pv = e->prepare_voice({"test", voice, VoiceSource::User}, "bench", {}, CancelToken{});
    if (!pv) {
      std::printf("%s: voice not prepared\n", id.c_str());
      continue;
    }
    std::printf("\n== %s ==\n%-6s %7s %6s | alone p50 p95 max (ms) | under synthesis p50 p95 max (ms) | words phones\n",
                id.c_str(), "line", "audio_s", "added");
    // A second engine instance keeps the CPU / GPU busy for the "under synthesis" runs.
    auto load = make_engine(id, models, root);
    std::optional<PreparedVoice> load_voice;
    if (load) {
      auto lv = load->prepare_voice({"test", voice, VoiceSource::User}, "bench2", {}, CancelToken{});
      if (lv) load_voice = std::move(*lv);
    }
    std::vector<Line> lines(std::begin(kLines), std::end(kLines));
    if (!custom_text.empty()) lines = {Line{"text", custom_text.c_str()}};
    for (const auto& line : lines) {
      auto a = e->synthesize(line.text, *pv, CancelToken{});
      if (!a) {
        std::printf("%-6s synthesis failed\n", line.name);
        continue;
      }
      any = true;
      auto audio = std::make_shared<const AudioBuffer>(std::move(*a));
      const auto stem = id + "_" + line.name;
      { std::ofstream(out / (stem + ".wav"), std::ios::binary) << encode_wav_pcm16(*audio); }
      lipsync::AlignRequest req{line.text, "en", audio};
      lipsync::AlignStats first;
      auto t = aligner.align(req, CancelToken{}, &first);  // also warms the decoder up
      std::printf("       %s first run: convert %.1f, pass1 %.1f, pass2 %.1f ms\n", line.name, first.convert_ms,
                  first.pass1_ms, first.pass2_ms);
      if (!t) {
        std::printf("%-6s %7.2f  FAILED: %s\n", line.name, audio->duration_s(), first.detail.c_str());
        ok = false;
        continue;
      }
      lipsync::LsHeader h;
      h.audio = stem + ".wav";
      h.text = line.text;
      { std::ofstream(out / (stem + ".ulana.ls"), std::ios::binary) << lipsync::write_ls(*t, h); }
      int words = 0, phones = 0;
      for (const auto& en : t->entries) {
        if (en.kind == lipsync::EntryKind::Word) ++words;
        if (en.kind == lipsync::EntryKind::Phone) ++phones;
      }
      auto measure = [&](bool busy) {
        std::atomic<bool> stop{false};
        std::thread bg;
        if (busy && load && load_voice)
          bg = std::thread([&] {
            while (!stop) (void)load->synthesize(kLines[2].text, *load_voice, CancelToken{});
          });
        if (busy) std::this_thread::sleep_for(std::chrono::milliseconds(300));
        std::vector<double> v;
        for (int k = 0; k < runs; ++k) {
          const auto t0 = Clock::now();
          auto r = aligner.align(req, CancelToken{}, nullptr);
          const auto text = r ? lipsync::write_ls(*r, h) : std::string();
          (void)text;
          v.push_back(ms(Clock::now() - t0));
        }
        stop = true;
        if (bg.joinable()) bg.join();
        return v;
      };
      const auto alone = measure(false);
      const auto busy = measure(true);
      std::printf("%-6s %7.2f %6d | %6.1f %6.1f %6.1f | %6.1f %6.1f %6.1f | %3d %4d\n", line.name, audio->duration_s(),
                  first.added_words, pct(alone, 0.5), pct(alone, 0.95), pct(alone, 1.0), pct(busy, 0.5), pct(busy, 0.95),
                  pct(busy, 1.0), words, phones);
      if (audio->duration_s() <= 15.5 && (pct(busy, 0.95) > 80.0 || pct(busy, 1.0) > 150.0)) ok = false;
    }
  }
  if (!any) {
    std::printf("no engine could speak: nothing measured\n");
    return 2;
  }
  std::printf("\nfiles in %s\ntiming target %s\n", out.string().c_str(), ok ? "PASS" : "FAIL");
  return ok ? 0 : 1;
}
