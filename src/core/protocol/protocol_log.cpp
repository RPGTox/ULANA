#include "core/protocol/protocol_log.hpp"

#include <format>

namespace ulana::protocol {

ProtocolLog::ProtocolLog(IFileSystem& fs, const IClock& clock, std::filesystem::path dir, std::size_t max_bytes)
    : fs_(fs), clock_(clock), dir_(std::move(dir)), max_bytes_(max_bytes) {}

void ProtocolLog::write(std::string_view direction, std::string_view text) {
  std::lock_guard lock(mu_);
  const auto file = dir_ / "protocol.log";
  if (!ready_) {
    (void)fs_.create_directories(dir_, "protocol log");
    if (auto st = fs_.stat(file)) size_ = static_cast<std::size_t>(st->size);
    ready_ = true;
  }
  const LocalTime t = clock_.local_now();
  std::string line = std::format("{:04}-{:02}-{:02} {:02}:{:02}:{:02}.{:03} {:<4} ", t.year, t.month, t.day, t.hour, t.minute,
                                 t.second, t.millisecond, direction);
  for (char c : text) line += (c == '\n' || c == '\r') ? ' ' : c;
  line += '\n';
  if (size_ + line.size() > max_bytes_ && size_ > 0) {
    const auto old = dir_ / "protocol.1.log";
    if (fs_.exists(old)) (void)fs_.remove(old, "protocol log");
    (void)fs_.rename(file, old, "protocol log");
    size_ = 0;
  }
  if (fs_.append(file, line, "protocol log")) size_ += line.size();
}

}  // namespace ulana::protocol
