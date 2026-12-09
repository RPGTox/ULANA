// ONNX Runtime telemetry off (ULANA sends no telemetry to anyone).
// The official onnxruntime.dll registers Microsoft's "Microsoft.ML.ONNXRuntime" trace provider and,
// unless told otherwise, emits telemetry events through Windows event tracing; Windows' own
// diagnostic-data service may then collect and upload them, depending on the PC's privacy
// settings. ONNX Runtime keeps one environment per process (shared by PocketTTS.cpp and Kokoro):
// this creates it first, switches its telemetry off and keeps it alive until the process ends, so
// every later user gets the same telemetry-off environment.
#pragma once

namespace ulana::engines {

// Call once at start, before any engine loads. Safe to call again (does nothing).
void disable_onnx_telemetry();
// Logs the outcome (call again once the log file is open: in the windowed app the switch runs
// before the log starts).
void log_onnx_telemetry();

}  // namespace ulana::engines
