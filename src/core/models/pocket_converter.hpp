// Pocket TTS conversion: from the checked official sources (the language's
// model.safetensors and tokenizer.json) to the files ULANA loads: every graph from its weight-less template, the
// SentencePiece tokenizer, and the language files shipped in model_recipes/pocket_tts/<language>/.
#pragma once

#include <filesystem>

#include "core/fs/fs.hpp"
#include "core/models/model_jobs.hpp"

namespace ulana::models {

class PocketConverter final : public IConverter {
 public:
  PocketConverter(IFileSystem& fs, std::filesystem::path recipes_dir) : fs_(fs), recipes_(std::move(recipes_dir)) {}
  std::string convert(const CatalogModel& model, const std::vector<std::string>& variants, const std::filesystem::path& src_dir,
                      const std::filesystem::path& out_dir, const CancelToken& cancel,
                      const std::function<void(double)>& progress) override;

 private:
  IFileSystem& fs_;
  std::filesystem::path recipes_;
};

}  // namespace ulana::models
