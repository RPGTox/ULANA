#include "core/config/secret_store.hpp"

#include "core/log/log.hpp"
#include "core/text.hpp"

namespace ulana {

Secret Secret::typed(std::string v) {
  if (!v.empty()) log::register_secret(v);
  return Secret(std::move(v));
}

SecretStore::SecretStore(IFileSystem& fs, std::filesystem::path dir) : fs_(fs), dir_(std::move(dir)) {}

bool SecretStore::valid_service_name(std::string_view service) {
  if (service.empty() || service.size() > 64) return false;
  for (char c : service) {
    if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) return false;
  }
  return true;
}

int SecretStore::load_all() {
  secrets_.clear();
  auto entries = fs_.list(dir_);
  if (!entries) return 0;
  int count = 0;
  for (const auto& e : *entries) {
    if (e.is_directory || e.path.extension() != ".key") continue;
    const std::string service = to_utf8(e.path.stem());
    if (!valid_service_name(service)) continue;
    auto text = fs_.read_text(e.path);
    if (!text) continue;
    const auto lines = split_lines(*text);
    std::string value = lines.empty() ? std::string() : std::string(trim(lines.front()));
    if (value.empty()) continue;
    log::register_secret(value);
    secrets_[service] = std::move(value);
    ++count;
  }
  log::info("secrets", "{} secret(s) available", count);  // names and values are never logged
  return count;
}

std::optional<Secret> SecretStore::get(std::string_view service) const {
  auto it = secrets_.find(std::string(service));
  if (it == secrets_.end()) return std::nullopt;
  return Secret(it->second);
}

FsResult<void> SecretStore::set(std::string_view service, std::string_view value) {
  if (!valid_service_name(service)) return unexpected(FsError{FsError::Code::Io, "invalid secret name"});
  const std::string v(trim(value));
  log::register_secret(v);
  if (auto r = fs_.create_directories(dir_, "secrets"); !r) return r;
  auto r = fs_.write_atomic(dir_ / (std::string(service) + ".key"), v + "\n", "secrets");
  if (r) secrets_[std::string(service)] = v;
  return r;
}

}  // namespace ulana
