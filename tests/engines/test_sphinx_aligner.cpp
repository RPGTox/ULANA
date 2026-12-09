// The real SphinxAligner (PocketSphinx 5.1.1, the English data of <exe>/aligner/en) on lines
// spoken by Pocket TTS and Qwen3-TTS: valid .ulana.ls content, every word present (names and numbers included), the
// file within the clip. Skipped when a voice model is missing.
#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <string>

#include "core/lipsync/ls_format.hpp"
#include "engine_test_support.hpp"
#include "engines/espeak_phonemizer.hpp"
#include "engines/pocket_tts_engine.hpp"
#include "engines/qwen_tts_engine.hpp"
#include "engines/sphinx_aligner.hpp"
#include "std_filesystem.hpp"

using namespace ulana;

namespace {
std::filesystem::path test_voice() { return std::filesystem::path(ULANA_TEST_DATA_DIR) / "audio" / "test_voice.wav"; }

engines::SphinxAligner& aligner() {
  static ::test::StdFileSystem fs;
  static engines::SphinxAligner a(fs, ulana::test::exe_dir() / "aligner", std::make_shared<engines::EspeakPhonemizer>(ulana::test::exe_dir()));
  return a;
}

std::unique_ptr<ITts> engine(const std::string& id) {
  TtsLoadOptions o;
  o.language = "en";
  o.root = ulana::test::exe_dir();
  o.threads = 4;
  std::unique_ptr<ITts> e;
  if (id == "pocket") {
    o.model_dir = ulana::test::models_dir() / "pocket_tts" / "english";
    if (!std::filesystem::exists(o.model_dir / "tokenizer.model")) return nullptr;
    e = std::make_unique<engines::PocketTtsEngine>();
  } else {
    o.model_dir = ulana::test::models_dir() / "qwen3_tts";
    if (!std::filesystem::exists(o.model_dir / "qwen3-tts-base-0.6b-q8_0.gguf")) return nullptr;
    e = std::make_unique<engines::QwenTtsEngine>([](const char* n, const char* v) {
#ifdef _WIN32
      _putenv_s(n, v);
#else
      setenv(n, v, 1);
#endif
    });
  }
  if (!e->load(o)) return nullptr;  // e.g. no GPU for Qwen3-TTS
  return e;
}

// Speaks `text` with the engine and aligns it; checks the rules and that every word of the line is there.
void check_line(ITts& e, const PreparedVoice& v, const std::string& text, int words) {
  INFO(text);
  auto a = e.synthesize(text, v, CancelToken{});
  REQUIRE(a);
  auto audio = std::make_shared<const AudioBuffer>(std::move(*a));
  lipsync::AlignStats st;
  auto t = aligner().align({text, "en", audio}, CancelToken{}, &st);
  INFO(st.detail);
  REQUIRE(t);
  REQUIRE(lipsync::validate(*t).empty());
  REQUIRE(std::abs(t->duration_ms - audio->duration_s() * 1000.0) <= 1.0);
  int w = 0, p = 0;
  for (const auto& en : t->entries) {
    REQUIRE(en.end_ms <= t->duration_ms);
    if (en.kind == lipsync::EntryKind::Word) ++w;
    if (en.kind == lipsync::EntryKind::Phone) ++p;
  }
  REQUIRE(w == words);
  REQUIRE(p >= words);
  auto round = lipsync::parse_ls(lipsync::write_ls(*t, {}));
  REQUIRE(round);
}
}  // namespace

TEST_CASE("English aligner data is shipped next to the exe and loads", "[engines][lipsync]") {
  REQUIRE(aligner().has_language("en"));
  REQUIRE_FALSE(aligner().has_language("xx"));
  auto a = std::make_shared<AudioBuffer>();
  a->samples.assign(16000, 0.0f);
  auto r = aligner().align({"Bonjour", "xx", a}, CancelToken{}, nullptr);
  REQUIRE_FALSE(r);
  REQUIRE(r.error() == lipsync::AlignFailure::NoModel);
}

TEST_CASE("lines from each voice engine: dictionary words, names and a number", "[engines][lipsync]") {
  ULANA_REQUIRE_MODEL(test_voice());
  int engines_run = 0;
  for (const char* id : {"pocket", "qwen3"}) {
    INFO(id);
    auto e = engine(id);
    if (!e) {
      WARN(std::string(id) + ": not installed or not loadable here");
      continue;
    }
    ++engines_run;
    auto v = e->prepare_voice({"test", test_voice(), VoiceSource::User}, "lipsync", {}, CancelToken{});
    REQUIRE(v);
    check_line(*e, *v, "Yes, my lord.", 3);
    check_line(*e, *v, "The road to the north is long and cold, and the wolves are hungry this winter.", 16);
    check_line(*e, *v, "Ulfric Stormcloak and Astarion met in Neverwinter, near Baldur's Gate.", 10);
    check_line(*e, *v, "It happened in 1492, when I was 42.", 8);                                         // numbers
  }
  if (engines_run == 0) SKIP("no voice engine installed");
}

TEST_CASE("an empty line or one of punctuation only gives one silence", "[engines][lipsync]") {
  auto a = std::make_shared<AudioBuffer>();
  a->samples.assign(24000, 0.0f);
  auto t = aligner().align({"...", "en", a}, CancelToken{}, nullptr);
  REQUIRE(t);
  REQUIRE(t->entries.size() == 1);
  REQUIRE(t->entries[0].kind == lipsync::EntryKind::Silence);
}

TEST_CASE("a cancelled job stops", "[engines][lipsync]") {
  auto a = std::make_shared<AudioBuffer>();
  a->samples.assign(24000, 0.0f);
  CancelToken c;
  c.cancel();
  auto t = aligner().align({"Yes, my lord.", "en", a}, c, nullptr);
  REQUIRE_FALSE(t);
  REQUIRE(t.error() == lipsync::AlignFailure::Cancelled);
}
