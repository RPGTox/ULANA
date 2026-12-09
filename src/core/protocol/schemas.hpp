// The game protocol's JSON Schemas: protocol/schemas/<type>.schema.json validates
// the data of each message type, envelope.schema.json the envelope. Loaded through IFileSystem; validated with
// json-schema-validator (draft-07). Every message in and out goes through validate(). OS-free.
#pragma once

#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "core/expected.hpp"
#include "core/fs/fs.hpp"
#include "core/protocol/envelope.hpp"

namespace ulana::protocol {

class SchemaSet {
 public:
  SchemaSet();
  ~SchemaSet();
  SchemaSet(SchemaSet&&) noexcept;
  SchemaSet& operator=(SchemaSet&&) noexcept;

  // Loads every *.schema.json of `dir`. Error: the first file that is missing or invalid.
  static Expected<SchemaSet, std::string> load(IFileSystem& fs, const std::filesystem::path& dir);

  bool has(const std::string& type) const;
  std::vector<std::string> types() const;
  // "" when valid; else "<type>: <the first error>" (an unknown type is not an error here: GameLink answers it).
  std::string validate(const Envelope& e) const;
  std::string validate_envelope(const nlohmann::json& j) const;
  std::string validate_data(const std::string& type, const nlohmann::json& data) const;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace ulana::protocol
