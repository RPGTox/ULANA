// ModelCatalog: which model files each engine needs,
// whether they are present (and of the size the manifest says), and the model id used in voice
// cache keys. Reads through IFileSystem; never hashes gigabytes at start: verify()
// does, on demand ("Verify models" button).
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "core/fs/fs.hpp"
#include "core/util/cancel.hpp"

namespace ulana {

struct ModelCheck {
  bool ok = false;
  std::filesystem::path folder;
  std::vector<std::string> missing;   // files absent
  std::vector<std::string> bad_size;  // files whose size differs from the manifest
};

class ModelCatalog {
 public:
  ModelCatalog(IFileSystem& fs, std::filesystem::path models_dir);

  ModelCheck pocket(std::string_view language_folder, std::string_view precision = "fp32") const;  // models/pocket_tts/<folder>
  ModelCheck qwen3_speaking() const;                          // Base 0.6B Q8_0 + tokenizer
  ModelCheck qwen3_design() const;                            // VoiceDesign 1.7B Q8_0 + tokenizer
  ModelCheck kokoro() const;
  ModelCheck whisper(std::string_view model) const;           // "small-q5_1" -> ggml-small-q5_1.bin

  std::filesystem::path pocket_dir(std::string_view language_folder) const { return dir_ / "pocket_tts" / std::string(language_folder); }
  std::filesystem::path pocket_tokenizer(std::string_view language_folder) const { return pocket_dir(language_folder) / "tokenizer.model"; }
  std::filesystem::path qwen3_dir() const { return dir_ / "qwen3_tts"; }
  std::filesystem::path qwen3_base_file() const { return qwen3_dir() / "qwen3-tts-base-0.6b-q8_0.gguf"; }
  std::filesystem::path qwen3_design_file() const { return qwen3_dir() / "qwen3-tts-voicedesign-1.7b-q8_0.gguf"; }
  std::filesystem::path qwen3_tokenizer_file() const { return qwen3_dir() / "qwen3-tts-tokenizer-f16.gguf"; }
  std::filesystem::path kokoro_dir() const { return dir_ / "kokoro"; }
  std::filesystem::path whisper_file(std::string_view model) const;

  // Model id of a cache key: folder name + first 12 hex of the manifest's weights hash.
  std::string pocket_model_id(std::string_view language_folder) const;
  std::string qwen3_model_id() const;

  // Hashes every file listed in the manifests (SHA-256); `progress(done, total)`. Returns the
  // files whose hash differs, empty when all match.
  std::vector<std::string> verify(const std::function<void(int, int)>& progress, const CancelToken& cancel) const;

 private:
  struct ManifestEntry {
    std::uint64_t bytes = 0;  // 0 = unknown
    double mb = 0;            // manifest in MB (rounded to 0.1)
    std::string sha256;
  };
  std::map<std::string, ManifestEntry> manifest(const std::filesystem::path& folder) const;
  ModelCheck check(const std::filesystem::path& folder, const std::vector<std::string>& files) const;

  IFileSystem& fs_;
  std::filesystem::path dir_;
};

}  // namespace ulana
