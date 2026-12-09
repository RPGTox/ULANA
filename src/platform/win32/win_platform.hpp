// Win32 implementations of the small platform seams: exe folder, shell, capabilities.
#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

#include "core/platform/capabilities.hpp"
#include "core/platform/services.hpp"

namespace ulana::win32 {

std::filesystem::path exe_dir();
PlatformCapabilities capabilities();
std::optional<std::string> env_lookup(std::string_view name);

class WinShell final : public IShell {
 public:
  bool open_folder(const std::filesystem::path& folder) override;
  void fatal_message(const std::string& title, const std::string& text) override;
  bool open_mic_privacy_settings() override;
  bool open_url(const std::string& url) override;
  bool mic_blocked_by_privacy() const override;
  std::vector<std::filesystem::path> denied_write_roots() const override;
  std::optional<std::filesystem::path> pick_folder(const std::string& title) override;
  std::optional<std::filesystem::path> pick_file(const std::string& title, const std::string& kind,
                                                 const std::string& pattern) override;  // IFileOpenDialog
};

// THREAD_PRIORITY_BELOW_NORMAL for the calling worker thread.
class WinThreadControl final : public IThreadControl {
 public:
  void lower_current_thread_priority() override;
};

}  // namespace ulana::win32
