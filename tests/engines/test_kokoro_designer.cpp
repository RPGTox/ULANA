// Kokoro-82M designer: the same request gives byte-
// identical audio; French and German (English presets) designs succeed.
#include <catch2/catch_test_macros.hpp>

#include <chrono>

#include "core/tts/blend_chooser.hpp"
#include "engine_test_support.hpp"
#include "engines/kokoro_designer.hpp"

using namespace ulana;

namespace {
std::filesystem::path kokoro_dir() { return test::models_dir() / "kokoro"; }
DesignRequest request(engines::KokoroDesigner& d, const char* name, Gender g, const char* lang) {
  DesignRequest r;
  r.voice_name = name;
  r.facts.gender = g;
  r.language = lang;
  r.seed = design_seed(name);
  r.root = test::exe_dir();  // espeak-ng-data is next to the test executable
  r.blend = choose_blend(name, r.facts, lang, d.presets(), {});
  return r;
}
}  // namespace

TEST_CASE("Kokoro design: the same request gives the same audio, byte for byte", "[engines][kokoro]") {
  ULANA_REQUIRE_MODEL(kokoro_dir() / "onnx" / "model_quantized.onnx");
  engines::KokoroDesigner d(kokoro_dir());
  REQUIRE(d.presets().size() > 40);
  const auto r = request(d, "FemaleElfHaughty", Gender::Female, "en");
  const auto t0 = std::chrono::steady_clock::now();
  auto a = d.design(r, CancelToken{});
  const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
  REQUIRE(a);
  WARN("design time " << ms << " ms, " << a->duration_s() << " s of audio");
  REQUIRE(a->duration_s() > 4.0);
  auto b = d.design(r, CancelToken{});
  REQUIRE(b);
  REQUIRE(a->samples == b->samples);
}

TEST_CASE("Kokoro design in French and in German (English presets)", "[engines][kokoro]") {
  ULANA_REQUIRE_MODEL(kokoro_dir() / "onnx" / "model_quantized.onnx");
  engines::KokoroDesigner d(kokoro_dir());
  auto fr = request(d, "MaleAubergiste", Gender::Male, "fr");
  REQUIRE(fr.blend->language == "fr");
  auto a = d.design(fr, CancelToken{});
  REQUIRE(a);
  REQUIRE(a->duration_s() > 4.0);
  auto de = request(d, "FemaleOrc", Gender::Female, "de");
  REQUIRE(de.blend->language == "en");
  auto b = d.design(de, CancelToken{});
  REQUIRE(b);
}
