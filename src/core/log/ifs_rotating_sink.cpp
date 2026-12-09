#include "core/log/ifs_rotating_sink.hpp"

#include <format>

namespace ulana::log {

namespace {
std::string_view short_level(spdlog::level::level_enum l) {
  switch (l) {
    case spdlog::level::trace: return "trace";
    case spdlog::level::debug: return "debug";
    case spdlog::level::info: return "info";
    case spdlog::level::warn: return "warn";
    case spdlog::level::err: return "error";
    case spdlog::level::critical: return "error";
    default: return "info";
  }
}
}  // namespace

IfsRotatingSink::IfsRotatingSink(IFileSystem& fs, const IClock& clock, std::filesystem::path dir, std::size_t max_bytes,
                                 int max_files)
    : fs_(fs), clock_(clock), dir_(std::move(dir)), max_bytes_(max_bytes), max_files_(max_files < 1 ? 1 : max_files) {
  if (auto st = fs_.stat(file(0))) size_ = static_cast<std::size_t>(st->size);
}

std::filesystem::path IfsRotatingSink::file(int index) const {
  if (index == 0) return dir_ / "client.log";
  return dir_ / std::format("client.{}.log", index);
}

void IfsRotatingSink::rotate() {
  (void)fs_.remove(file(max_files_ - 1), "log");
  for (int i = max_files_ - 2; i >= 0; --i) {
    if (fs_.exists(file(i))) (void)fs_.rename(file(i), file(i + 1), "log");
  }
  size_ = 0;
}

void IfsRotatingSink::sink_it_(const spdlog::details::log_msg& msg) {
  // Time from the injected clock (not msg.time), so tests with FakeClock are deterministic.
  const LocalTime t = clock_.local_now();
  std::string line = std::format("{:04}-{:02}-{:02} {:02}:{:02}:{:02}.{:03} [{}] ", t.year, t.month, t.day, t.hour,
                                 t.minute, t.second, t.millisecond, short_level(msg.level));
  line.append(msg.payload.data(), msg.payload.size());
  // One line per record: embedded newlines would break log parsing.
  for (char& c : line) {
    if (c == '\n' || c == '\r') c = ' ';
  }
  line += '\n';

  if (!dir_ready_) {
    dir_ready_ = fs_.create_directories(dir_, "log").has_value();
    if (!dir_ready_) return;
  }
  if (size_ > 0 && size_ + line.size() > max_bytes_) rotate();
  if (fs_.append(file(0), line, "log")) size_ += line.size();
}

}  // namespace ulana::log
