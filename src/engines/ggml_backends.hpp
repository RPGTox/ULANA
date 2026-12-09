// GGML backends: the backends are shared libraries next to ULANA.exe
// (ggml-cpu-<variant>, ggml-vulkan), registered once from the root folder only. Shared by
// whisper.cpp and Qwen3-TTS. A PC without a Vulkan driver simply has no Vulkan device.
#pragma once

#include <filesystem>
#include <mutex>
#include <string>
#include <vector>

namespace ulana::engines {

// Registers the backends found in `root` (once per process; later calls do nothing).
void load_ggml_backends(const std::filesystem::path& root);

struct GpuDevice {
  std::string name;
  std::size_t memory_total = 0, memory_free = 0;  // bytes
};
// GPU devices GGML can use (Vulkan); empty when none.
std::vector<GpuDevice> ggml_gpu_devices();

// Held around all work on the GGML graphics device (Qwen3-TTS load / voice / speech / free, Qwen3
// VoiceDesign, whisper.cpp on the GPU). The engines run on different worker threads and share one
// Vulkan device: two of them at once killed the process ("vkCreateFence: Invalid
// device"). Recursive: whisper's load runs a warm-up recognition.
std::recursive_mutex& gpu_mutex();

// Routes GGML / whisper.cpp log lines to ULANA's log (warnings and errors only).
void route_ggml_logs();

}  // namespace ulana::engines
