// What is installed, per role: the start screen asks for a
// missing role unless the user declined it; the TTS / STT tabs show each model's state.
#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "core/fs/fs.hpp"
#include "core/models/catalog.hpp"

namespace ulana::models {

// Every output of the variant (and of what it adds to) exists with its size.
bool installed(IFileSystem& fs, const std::filesystem::path& models_dir, const CatalogModel& m,
               const std::vector<std::string>& variants = {});

struct RoleStatus {
  Role role = Role::VoiceDesign;
  std::vector<std::string> installed;  // model ids usable for the role
  bool missing = true;
  bool declined = false;
};

// Voice design: Kokoro, or Qwen3 VoiceDesign with the speech tokenizer. Voice cloning: a Pocket TTS language, or Qwen3
// Base with the speech tokenizer. Speech recognition: a Whisper model.
std::vector<RoleStatus> model_status(IFileSystem& fs, const std::filesystem::path& models_dir, const Catalog& c,
                                     bool declined_voices, bool declined_stt);

}  // namespace ulana::models
