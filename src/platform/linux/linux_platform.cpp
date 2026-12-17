#include "platform/linux/linux_platform.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sys/resource.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <sys/utsname.h>
#include <unistd.h>

#include <vector>

namespace ulana::linux_platform {
namespace {

bool spawn_detached(const char* program, const char* argument) {
  const pid_t pid = ::fork();
  if (pid < 0) return false;
  if (pid == 0) {
    (void)::setsid();
    ::execlp(program, program, argument, static_cast<char*>(nullptr));
    _exit(127);
  }
  return true;
}

std::optional<std::filesystem::path> zenity_pick(const std::string& title, bool directory,
                                                  const std::string& kind, const std::string& pattern) {
  int output[2];
  if (::pipe(output) != 0) return std::nullopt;
  const pid_t pid = ::fork();
  if (pid < 0) {
    ::close(output[0]);
    ::close(output[1]);
    return std::nullopt;
  }
  if (pid == 0) {
    ::close(output[0]);
    if (::dup2(output[1], STDOUT_FILENO) < 0) _exit(127);
    ::close(output[1]);

    std::vector<std::string> args{"zenity", "--file-selection", "--title=" + title};
    if (directory) {
      args.emplace_back("--directory");
    } else if (!pattern.empty()) {
      args.emplace_back("--file-filter=" + (kind.empty() ? std::string("Files") : kind) + " | " + pattern);
    }
    std::vector<char*> argv;
    argv.reserve(args.size() + 1);
    for (auto& arg : args) argv.push_back(arg.data());
    argv.push_back(nullptr);
    ::execvp(argv[0], argv.data());
    _exit(127);
  }

  ::close(output[1]);
  std::string selected;
  char buffer[1024];
  for (;;) {
    const ssize_t n = ::read(output[0], buffer, sizeof(buffer));
    if (n < 0 && errno == EINTR) continue;
    if (n <= 0) break;
    if (selected.size() + static_cast<std::size_t>(n) > 65536) {
      selected.clear();
      break;
    }
    selected.append(buffer, static_cast<std::size_t>(n));
  }
  ::close(output[0]);
  int status = 0;
  while (::waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
  if (!WIFEXITED(status) || WEXITSTATUS(status) != 0 || selected.empty()) return std::nullopt;
  while (!selected.empty() && (selected.back() == '\n' || selected.back() == '\r')) selected.pop_back();
  if (selected.empty()) return std::nullopt;
  return std::filesystem::path(selected);
}

}  // namespace

std::filesystem::path exe_dir() {
  char buffer[4096];
  const ssize_t n = ::readlink("/proc/self/exe", buffer, sizeof(buffer) - 1);
  if (n <= 0) return std::filesystem::current_path();
  buffer[n] = '\0';
  return std::filesystem::path(buffer).parent_path();
}

PlatformCapabilities capabilities() {
  PlatformCapabilities c;
  // No window tracking, overlay or global keyboard capture in this first Linux frontend.
  c.platform_key = "linux";
  c.path_case_insensitive = false;
  struct utsname info {};
  if (::uname(&info) == 0) c.os_description = std::string(info.sysname) + " " + info.release + " (" + info.machine + ")";
  else c.os_description = "Linux";
  return c;
}

std::optional<std::string> env_lookup(std::string_view name) {
  const std::string key(name);
  const char* value = std::getenv(key.c_str());
  if (!value) return std::nullopt;
  std::string normalized(value);
  std::replace(normalized.begin(), normalized.end(), '\\', '/');
  return normalized;
}

bool Shell::open_folder(const std::filesystem::path& folder) {
  const std::string path = folder.string();
  return spawn_detached("xdg-open", path.c_str());
}

void Shell::fatal_message(const std::string& title, const std::string& text) {
  std::fprintf(stderr, "%s\n%s\n", title.c_str(), text.c_str());
}

bool Shell::open_mic_privacy_settings() { return false; }
bool Shell::mic_blocked_by_privacy() const { return false; }

bool Shell::open_url(const std::string& url) {
  if (!url.starts_with("https://")) return false;
  return spawn_detached("xdg-open", url.c_str());
}

std::vector<std::filesystem::path> Shell::denied_write_roots() const {
  return {"/usr", "/etc", "/bin", "/sbin", "/lib", "/lib64", "/opt", "/boot"};
}

std::optional<std::filesystem::path> Shell::pick_folder(const std::string& title) {
  return zenity_pick(title, true, {}, {});
}

std::optional<std::filesystem::path> Shell::pick_file(const std::string& title, const std::string& kind,
                                                       const std::string& pattern) {
  return zenity_pick(title, false, kind, pattern);
}

void ThreadControl::lower_current_thread_priority() {
  (void)::setpriority(PRIO_PROCESS, 0, 5);
}

}  // namespace ulana::linux_platform
