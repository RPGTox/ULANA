// Diagnostic (hidden): capture devices seen by miniaudio and whether the microphone opens.
//   ulana_engine_tests.exe "[.mic]"
#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <thread>

#include "engines/miniaudio_mic.hpp"

using namespace ulana;

TEST_CASE("microphone diagnostic", "[.mic]") {
  engines::MiniaudioMic mic;
  for (const auto& d : mic.devices()) WARN("capture device: " << d.name << (d.is_default ? " (default)" : ""));
  SpscRing<float> ring(16000 * 10);
  auto r = mic.open("", ring);
  if (!r) WARN("open failed: " << r.error().detail << " code " << static_cast<int>(r.error().code));
  REQUIRE(r);
  std::this_thread::sleep_for(std::chrono::milliseconds(500));
  WARN("samples in 0.5 s: " << ring.size() << ", level " << mic.level_db() << " dB");
  REQUIRE(ring.size() > 4000);
}
