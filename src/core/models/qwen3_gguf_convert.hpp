// Qwen3-TTS conversion: C++ port of qwen3-tts.cpp's
// convert_tts_to_gguf.py (Base / VoiceDesign models) and convert_tokenizer_to_gguf.py (speech tokenizer): the same
// name mapping (tables generated from the Python, qwen3_tables.inc), types (1-D F32; Q8_0 except embeddings, norms,
// biases and heads, F16 when a row is not a whole number of 32-blocks), metadata from config.json, text tokenizer
// from vocab.json / merges.txt / tokenizer_config.json, codebooks = embedding_sum / clamp(cluster_usage, 1e-5), and
// tensors in the sorted order of the safetensors names. Tensors are streamed in pieces (no whole-model copy in
// memory). Outputs are checked byte for byte against the reference files by the job (catalog SHA-256).
#pragma once

#include <filesystem>
#include <functional>
#include <optional>
#include <string>

#include "core/fs/fs.hpp"
#include "core/models/model_jobs.hpp"
#include "core/util/cancel.hpp"

namespace ulana::models {

enum class Qwen3Target { Tts, Tokenizer };

// The GGUF name of a Hugging Face tensor name (nullopt: the Python converter skips it).
std::optional<std::string> qwen3_tensor_name(Qwen3Target target, const std::string& hf_name);
// The TTS converter's "keep in F16" rule for a GGUF name (embeddings, norms, biases, heads).
bool qwen3_should_quantize(const std::string& gguf_name);

// `src_dir` holds model.safetensors and config.json (+ vocab.json, merges.txt, tokenizer_config.json for the TTS).
std::string convert_qwen3(IFileSystem& fs, Qwen3Target target, const std::filesystem::path& src_dir, const std::string& type,
                          const std::filesystem::path& out, const CancelToken& cancel,
                          const std::function<void(double)>& progress = nullptr);

class Qwen3Converter final : public IConverter {
 public:
  explicit Qwen3Converter(IFileSystem& fs) : fs_(fs) {}
  std::string convert(const CatalogModel& model, const std::vector<std::string>& variants, const std::filesystem::path& src_dir,
                      const std::filesystem::path& out_dir, const CancelToken& cancel,
                      const std::function<void(double)>& progress) override;

 private:
  IFileSystem& fs_;
};

}  // namespace ulana::models
