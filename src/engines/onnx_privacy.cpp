#include "engines/onnx_privacy.hpp"

#include <onnxruntime_cxx_api.h>

#include <exception>
#include <string>

#include "core/log/log.hpp"

namespace ulana::engines {

namespace {
std::string& outcome() {
  static std::string s = "not attempted";
  return s;
}
}  // namespace

void disable_onnx_telemetry() {
  static bool done = [] {
    try {
      // Never destroyed: if the process-wide environment were released, the next engine would
      // create a fresh one with telemetry on again.
      static Ort::Env* env = new Ort::Env(ORT_LOGGING_LEVEL_WARNING, "ulana");
      env->DisableTelemetryEvents();
      outcome() = "disabled";
    } catch (const std::exception& e) {
      outcome() = std::string("NOT disabled: ") + e.what();
    }
    log_onnx_telemetry();  // lost when the log is not open yet: the app logs it again after start
    return true;
  }();
  (void)done;
}

void log_onnx_telemetry() {
  if (outcome() == "disabled") log::info("onnx", "ONNX Runtime telemetry events disabled");
  else log::warn("onnx", "ONNX Runtime telemetry events {}", outcome());
}

}  // namespace ulana::engines
