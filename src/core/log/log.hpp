// Logging: spdlog with a sink that writes through IFileSystem,
// rotating client.log, local timestamps from IClock, LF, secret redaction.
//   2026-11-19 14:03:22.123 [info] [overlay] attached to bg3.exe
#pragma once

#include <cstddef>
#include <filesystem>
#include <format>
#include <functional>
#include <optional>
#include <string_view>

namespace ulana {
class IFileSystem;
class IClock;
}  // namespace ulana

namespace ulana::log {

enum class Level { trace, debug, info, warn, error, off };

void init(IFileSystem& fs, const IClock& clock, const std::filesystem::path& logs_dir, Level level,
          std::size_t max_bytes = 5 * 1024 * 1024, int max_files = 5);
void shutdown();
bool initialized();

void set_level(Level level);
Level level();
std::optional<Level> parse_level(std::string_view text);
std::string_view level_name(Level level);

void flush();

// Every occurrence of a registered value is replaced by *** in the log (values < 4 chars ignored).
void register_secret(std::string_view value);

// Receives every line that passes the level filter (tests, overlay debug view). Thread-safe.
using Observer = std::function<void(Level, std::string_view tag, std::string_view message)>;
void set_observer(Observer observer);

void write(Level level, std::string_view tag, std::string_view message);

template <class... A>
void trace(std::string_view tag, std::format_string<A...> fmt, A&&... a) {
  if (level() <= Level::trace) write(Level::trace, tag, std::format(fmt, std::forward<A>(a)...));
}
template <class... A>
void debug(std::string_view tag, std::format_string<A...> fmt, A&&... a) {
  if (level() <= Level::debug) write(Level::debug, tag, std::format(fmt, std::forward<A>(a)...));
}
template <class... A>
void info(std::string_view tag, std::format_string<A...> fmt, A&&... a) {
  if (level() <= Level::info) write(Level::info, tag, std::format(fmt, std::forward<A>(a)...));
}
template <class... A>
void warn(std::string_view tag, std::format_string<A...> fmt, A&&... a) {
  if (level() <= Level::warn) write(Level::warn, tag, std::format(fmt, std::forward<A>(a)...));
}
template <class... A>
void error(std::string_view tag, std::format_string<A...> fmt, A&&... a) {
  if (level() <= Level::error) write(Level::error, tag, std::format(fmt, std::forward<A>(a)...));
}

}  // namespace ulana::log
