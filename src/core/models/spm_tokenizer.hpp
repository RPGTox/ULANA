// Pocket TTS tokenizer (port of PocketTTS.cpp's scripts/tokenizer_json_to_spm.py): the
// official per-language tokenizer.json (Hugging Face tokenizers, Unigram with byte fallback, public) written back as
// the SentencePiece tokenizer.model the C++ runtime loads, byte-identical to the reference files (same protobuf fields in
// the same order: pieces, trainer_spec, normalizer_spec).
#pragma once

#include <string>
#include <string_view>

#include "core/expected.hpp"

namespace ulana::models {

Expected<std::string, std::string> spm_model_from_tokenizer_json(std::string_view tokenizer_json);

}  // namespace ulana::models
