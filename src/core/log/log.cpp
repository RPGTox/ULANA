#include "core/log/log.hpp"

#include <atomic>
#include <memory>
#include <mutex>
#include <set>
#include <string>

#include <spdlog/logger.h>

#include "core/log/ifs_rotating_sink.hpp"
#include "core/text.hpp"

namespace ulana::log {

namespace {
struct State {
  std::mutex mutex;
  std::shared_ptr<spdlog::logger> logger;
  std::shared_ptr<IfsRotatingSink> sink;
  Observer observer;
  std::set<std::string, std::less<>> secrets;
};
State& state() {
  static State s;
  return s;
}
std::atomic<Level> g_level{Level::info};
// A write refused by IFileSystem is reported through the log: never re-enter the sink.
thread_local bool t_in_write = false;

spdlog::level::level_enum to_spd(Level l) {
  switch (l) {
    case Level::trace: return spdlog::level::trace;
    case Level::debug: return spdlog::level::debug;
    case Level::info: return spdlog::level::info;
    case Level::warn: return spdlog::level::warn;
    case Level::error: return spdlog::level::err;
    case Level::off: return spdlog::level::off;
  }
  return spdlog::level::info;
}
}  // namespace

void init(IFileSystem& fs, const IClock& clock, const std::filesystem::path& logs_dir, Level lvl, std::size_t max_bytes,
          int max_files) {
  auto sink = std::make_shared<IfsRotatingSink>(fs, clock, logs_dir, max_bytes, max_files);
  auto logger = std::make_shared<spdlog::logger>("ulana", sink);
  logger->set_level(spdlog::level::trace);  // filtering is done by g_level
  logger->flush_on(spdlog::level::trace);
  std::lock_guard lock(state().mutex);
  state().sink = std::move(sink);
  state().logger = std::move(logger);
  g_level = lvl;
}

void shutdown() {
  std::lock_guard lock(state().mutex);
  if (state().logger) state().logger->flush();
  state().logger.reset();
  state().sink.reset();
}

bool initialized() {
  std::lock_guard lock(state().mutex);
  return state().logger != nullptr;
}

void set_level(Level l) { g_level = l; }
Level level() { return g_level.load(); }

std::optional<Level> parse_level(std::string_view text) {
  const std::string t = ascii_lower(trim(text));
  if (t == "trace") return Level::trace;
  if (t == "debug") return Level::debug;
  if (t == "info") return Level::info;
  if (t == "warn" || t == "warning") return Level::warn;
  if (t == "error") return Level::error;
  if (t == "off") return Level::off;
  return std::nullopt;
}

std::string_view level_name(Level l) {
  switch (l) {
    case Level::trace: return "trace";
    case Level::debug: return "debug";
    case Level::info: return "info";
    case Level::warn: return "warn";
    case Level::error: return "error";
    case Level::off: return "off";
  }
  return "info";
}

void flush() {
  std::lock_guard lock(state().mutex);
  if (state().logger) state().logger->flush();
}

void register_secret(std::string_view value) {
  std::lock_guard lock(state().mutex);
  if (value.size() >= 4) state().secrets.emplace(value);
}

namespace {
std::string redact(std::string text, const std::set<std::string, std::less<>>& secrets) {
  for (const auto& s : secrets) {
    for (std::size_t pos = text.find(s); pos != std::string::npos; pos = text.find(s, pos + 3)) {
      text.replace(pos, s.size(), "***");
    }
  }
  return text;
}
}  // namespace

void set_observer(Observer observer) {
  std::lock_guard lock(state().mutex);
  state().observer = std::move(observer);
}

void write(Level lvl, std::string_view tag, std::string_view message) {
  if (lvl < g_level.load() || lvl == Level::off) return;
  if (t_in_write) return;
  t_in_write = true;
  std::shared_ptr<spdlog::logger> logger;
  Observer observer;
  std::string clean;
  {
    std::lock_guard lock(state().mutex);
    logger = state().logger;
    observer = state().observer;
    clean = redact(std::string(message), state().secrets);
  }
  message = clean;
  if (observer) observer(lvl, tag, message);
  if (logger) {
    std::string payload;
    payload.reserve(tag.size() + message.size() + 3);
    payload += '[';
    payload += tag;
    payload += "] ";
    payload += message;
    logger->log(to_spd(lvl), std::string_view(payload));
  }
  t_in_write = false;
}

}  // namespace ulana::log
