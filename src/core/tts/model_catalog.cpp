#include "core/tts/model_catalog.hpp"

#include <cmath>

#include <nlohmann/json.hpp>

#include "core/text.hpp"
#include "core/util/sha256.hpp"

namespace ulana {

namespace {
using json = nlohmann::json;

std::string strip_bom(std::string s) {
  if (s.size() >= 3 && s.compare(0, 3, "\xEF\xBB\xBF") == 0) s.erase(0, 3);
  return s;
}

std::vector<std::string> pocket_files(std::string_view precision) {
  const std::string q = precision == "int8" ? "_int8" : "";
  return {"flow_lm_flow" + q + ".onnx", "flow_lm_main" + q + ".onnx", "mimi_decoder" + q + ".onnx", "mimi_encoder.onnx",
          "text_conditioner.onnx",      "tokenizer.model",            "language.tsv"};
}
}  // namespace

ModelCatalog::ModelCatalog(IFileSystem& fs, std::filesystem::path models_dir) : fs_(fs), dir_(std::move(models_dir)) {}

std::map<std::string, ModelCatalog::ManifestEntry> ModelCatalog::manifest(const std::filesystem::path& folder) const {
  std::map<std::string, ManifestEntry> out;
  auto text = fs_.read_text(folder / "manifest.json");
  if (!text) return out;
  const json j = json::parse(strip_bom(*text), nullptr, false);
  if (!j.is_array()) return out;
  for (const auto& e : j) {
    if (!e.is_object() || !e.contains("file") || !e["file"].is_string()) continue;
    ManifestEntry x;
    if (e.contains("bytes") && e["bytes"].is_number_unsigned()) x.bytes = e["bytes"].get<std::uint64_t>();
    if (e.contains("mb") && e["mb"].is_number()) x.mb = e["mb"].get<double>();
    if (e.contains("sha256") && e["sha256"].is_string()) x.sha256 = ascii_lower(e["sha256"].get<std::string>());
    out[e["file"].get<std::string>()] = x;
  }
  return out;
}

ModelCheck ModelCatalog::check(const std::filesystem::path& folder, const std::vector<std::string>& files) const {
  ModelCheck c;
  c.folder = folder;
  const auto m = manifest(folder);
  for (const auto& f : files) {
    auto st = fs_.stat(folder / path_from_utf8(f));
    if (!st || st->is_directory) {
      c.missing.push_back(f);
      continue;
    }
    if (auto it = m.find(f); it != m.end()) {
      const auto& x = it->second;
      const bool size_bad = (x.bytes && st->size != x.bytes) ||
                            (!x.bytes && x.mb > 0 && std::abs(static_cast<double>(st->size) / (1024.0 * 1024.0) - x.mb) > 0.11);
      if (size_bad) c.bad_size.push_back(f);
    }
  }
  c.ok = c.missing.empty() && c.bad_size.empty();
  return c;
}

ModelCheck ModelCatalog::pocket(std::string_view language_folder, std::string_view precision) const {
  return check(pocket_dir(language_folder), pocket_files(precision));
}

ModelCheck ModelCatalog::qwen3_speaking() const {
  return check(qwen3_dir(), {"qwen3-tts-base-0.6b-q8_0.gguf", "qwen3-tts-tokenizer-f16.gguf"});
}

ModelCheck ModelCatalog::qwen3_design() const {
  return check(qwen3_dir(), {"qwen3-tts-voicedesign-1.7b-q8_0.gguf", "qwen3-tts-tokenizer-f16.gguf"});
}

ModelCheck ModelCatalog::kokoro() const {
  ModelCheck c = check(kokoro_dir(), {"onnx/model_quantized.onnx", "config.json", "tokenizer.json"});
  auto voices = fs_.list(kokoro_dir() / "voices");
  if (!voices || voices->empty()) {
    c.missing.push_back("voices/");
    c.ok = false;
  }
  return c;
}

std::filesystem::path ModelCatalog::whisper_file(std::string_view model) const {
  return dir_ / "whisper" / ("ggml-" + std::string(model) + ".bin");
}

ModelCheck ModelCatalog::whisper(std::string_view model) const {
  return check(dir_ / "whisper", {"ggml-" + std::string(model) + ".bin"});
}

std::string ModelCatalog::pocket_model_id(std::string_view language_folder) const {
  std::string id(language_folder);
  auto text = fs_.read_text(dir_ / "pocket_tts" / "languages_manifest.json");
  if (!text) return id;
  const json j = json::parse(strip_bom(*text), nullptr, false);
  if (!j.is_array()) return id;
  for (const auto& e : j) {
    if (e.is_object() && e.value("language", "") == language_folder && e.contains("weights_sha256") &&
        e["weights_sha256"].is_string()) {
      return id + "-" + e["weights_sha256"].get<std::string>().substr(0, 12);
    }
  }
  return id;
}

std::string ModelCatalog::qwen3_model_id() const {
  const auto m = manifest(qwen3_dir());
  auto it = m.find("qwen3-tts-base-0.6b-q8_0.gguf");
  return "qwen3-base-0.6b-q8_0" + (it != m.end() && !it->second.sha256.empty() ? "-" + it->second.sha256.substr(0, 12) : "");
}

std::vector<std::string> ModelCatalog::verify(const std::function<void(int, int)>& progress, const CancelToken& cancel) const {
  struct Item {
    std::filesystem::path file;
    std::string sha;
    std::string label;
  };
  std::vector<Item> items;
  for (const char* sub : {"qwen3_tts", "kokoro", "whisper"}) {
    for (const auto& [f, x] : manifest(dir_ / sub)) {
      if (!x.sha256.empty() && fs_.exists(dir_ / sub / path_from_utf8(f))) items.push_back({dir_ / sub / path_from_utf8(f), x.sha256, std::string(sub) + "/" + f});
    }
  }
  std::vector<std::string> bad;
  int done = 0;
  for (const auto& it : items) {
    if (cancel.cancelled()) break;
    auto bytes = fs_.read_bytes(it.file);
    if (!bytes || sha256_hex(*bytes) != it.sha) bad.push_back(it.label);
    if (progress) progress(++done, static_cast<int>(items.size()));
  }
  return bad;
}

}  // namespace ulana
