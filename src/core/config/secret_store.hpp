// Secrets (API keys) in user/secrets/<service>.key. Values are opaque: no formatter or stream operator, so they cannot be logged
// by mistake; every loaded value is also registered with the log redaction filter.
#pragma once

#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>

#include "core/fs/fs.hpp"

namespace ulana {

class Secret {
 public:
  // Only the code that sends the secret (the LLM client) calls reveal().
  std::string_view reveal() const { return value_; }
  bool empty() const { return value_.empty(); }
  // A secret the user typed for one task (Hugging Face token); hidden from the logs at once.
  static Secret typed(std::string v);

 private:
  friend class SecretStore;
  explicit Secret(std::string v) : value_(std::move(v)) {}
  std::string value_;
};

class SecretStore {
 public:
  SecretStore(IFileSystem& fs, std::filesystem::path dir);

  // Reads every *.key file (first line, trailing whitespace trimmed). Returns the number loaded.
  int load_all();
  std::optional<Secret> get(std::string_view service) const;
  bool has(std::string_view service) const { return secrets_.contains(std::string(service)); }
  FsResult<void> set(std::string_view service, std::string_view value);

  static bool valid_service_name(std::string_view service);

 private:
  IFileSystem& fs_;
  std::filesystem::path dir_;
  std::map<std::string, std::string> secrets_;
};

}  // namespace ulana
