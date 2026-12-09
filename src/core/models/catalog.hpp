// Model catalog: every model ULANA can
// download or convert, read from model_recipes/catalog.json. Every source and output carries its size and SHA-256.
#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <nlohmann/json.hpp>

#include "core/expected.hpp"
#include "core/fs/fs.hpp"

namespace ulana::models {

enum class Role { VoiceDesign, VoiceCloning, SpeechRecognition, Support };
enum class Kind { Download, PocketConvert, Qwen3Convert };

std::string_view role_name(Role r);

struct Source {
  std::string repo, revision, path;
  std::uint64_t bytes = 0;
  std::string sha256;
  bool gated = false;
  // https://huggingface.co/<repo>/resolve/<revision>/<path>
  std::string url() const;
};

struct Output {
  std::string path;  // under models/, with '/'
  std::uint64_t bytes = 0;
  std::string sha256;
};

struct Variant {
  std::string id;
  bool is_default = false;
  std::string adds_to;  // "int8" adds to "fp32": both are made
  std::vector<Output> outputs;
};

struct Template {
  std::string graph, template_file, map_file;  // paths under model_recipes/
};

struct CatalogModel {
  std::string id, display_name, licence, language, setting_value, convert_target;
  Role role = Role::Support;
  Kind kind = Kind::Download;
  bool recommended = false;
  std::vector<std::string> needs;
  std::vector<Source> sources;
  std::vector<Variant> variants;
  std::vector<Template> templates;
  nlohmann::json manifest;  // {"file": "...", "key": "file"|"language", "entries": [...]} written at install

  const Variant* variant(std::string_view id) const;
  const Variant* default_variant() const;
  std::uint64_t source_bytes() const;
  // Outputs of the chosen variants (an "adds_to" variant brings its base).
  std::vector<Output> outputs(const std::vector<std::string>& variant_ids) const;
};

class Catalog {
 public:
  static Expected<Catalog, std::string> parse(std::string_view json_text);
  static Expected<Catalog, std::string> load(IFileSystem& fs, const std::filesystem::path& file);

  const std::vector<CatalogModel>& models() const { return models_; }
  const CatalogModel* find(std::string_view id) const;
  std::vector<const CatalogModel*> with_role(Role r) const;

 private:
  std::vector<CatalogModel> models_;
};

}  // namespace ulana::models
