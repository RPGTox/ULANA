#include "engines/ggml_backends.hpp"

#include <ggml-backend.h>
#include <ggml.h>

#include <mutex>
#include <string>

#include "core/log/log.hpp"
#include "core/text.hpp"

namespace ulana::engines {

std::recursive_mutex& gpu_mutex() {
  static std::recursive_mutex m;
  return m;
}

void load_ggml_backends(const std::filesystem::path& root) {
  static std::once_flag once;
  std::call_once(once, [&] {
    route_ggml_logs();
    const std::string dir = to_utf8(root);
    ggml_backend_load_all_from_path(dir.c_str());
    std::string names;
    for (size_t i = 0; i < ggml_backend_reg_count(); ++i) {
      if (!names.empty()) names += ", ";
      names += ggml_backend_reg_name(ggml_backend_reg_get(i));
    }
    log::info("ggml", "backends from {}: {}", dir, names.empty() ? std::string("none") : names);
  });
}

std::vector<GpuDevice> ggml_gpu_devices() {
  std::vector<GpuDevice> out;
  for (size_t i = 0; i < ggml_backend_dev_count(); ++i) {
    ggml_backend_dev_t d = ggml_backend_dev_get(i);
    if (ggml_backend_dev_type(d) != GGML_BACKEND_DEVICE_TYPE_GPU) continue;
    GpuDevice g;
    g.name = ggml_backend_dev_description(d);
    ggml_backend_dev_memory(d, &g.memory_free, &g.memory_total);
    out.push_back(std::move(g));
  }
  return out;
}

void route_ggml_logs() {
  ggml_log_set(
      [](ggml_log_level level, const char* text, void*) {
        if (level != GGML_LOG_LEVEL_WARN && level != GGML_LOG_LEVEL_ERROR) return;
        std::string t(text ? text : "");
        while (!t.empty() && (t.back() == '\n' || t.back() == '\r')) t.pop_back();
        if (t.empty()) return;
        if (level == GGML_LOG_LEVEL_ERROR) log::error("ggml", "{}", t);
        else log::warn("ggml", "{}", t);
      },
      nullptr);
}

}  // namespace ulana::engines
