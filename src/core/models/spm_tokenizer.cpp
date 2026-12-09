#include "core/models/spm_tokenizer.hpp"

#include <bit>
#include <cstdint>
#include <set>

#include <nlohmann/json.hpp>

namespace ulana::models {

namespace {
// Protobuf wire format: what python protobuf writes for these proto2 messages (fields in number order, every set
// field written, defaults included).
void varint(std::string& o, std::uint64_t v) {
  while (v >= 0x80) {
    o += static_cast<char>((v & 0x7F) | 0x80);
    v >>= 7;
  }
  o += static_cast<char>(v);
}
void key(std::string& o, int field, int wire) { varint(o, static_cast<std::uint64_t>(field) << 3 | static_cast<unsigned>(wire)); }
void field_varint(std::string& o, int field, std::int64_t v) {
  key(o, field, 0);
  varint(o, static_cast<std::uint64_t>(v));  // negative ints are 10-byte varints, as protobuf does
}
void field_bytes(std::string& o, int field, std::string_view b) {
  key(o, field, 2);
  varint(o, b.size());
  o += b;
}
void field_float(std::string& o, int field, float f) {
  key(o, field, 5);
  const auto u = std::bit_cast<std::uint32_t>(f);
  for (int i = 0; i < 4; ++i) o += static_cast<char>((u >> (8 * i)) & 0xFF);
}

// sentencepiece_model.proto: SentencePiece.Type
constexpr int kNormal = 1, kUnknown = 2, kControl = 3, kByte = 6;
}  // namespace

Expected<std::string, std::string> spm_model_from_tokenizer_json(std::string_view text) {
  const auto t = nlohmann::json::parse(text, nullptr, false);
  if (t.is_discarded() || !t.contains("model")) return unexpected(std::string("tokenizer.json is not valid"));
  const auto& model = t["model"];
  if (model.value("type", "") != "Unigram" || !model.value("byte_fallback", false))
    return unexpected(std::string("tokenizer.json: expected a Unigram tokenizer with byte_fallback"));
  if (!model.contains("vocab") || !model["vocab"].is_array()) return unexpected(std::string("tokenizer.json has no vocab"));
  std::set<std::string> special;
  if (t.contains("added_tokens"))
    for (const auto& a : t["added_tokens"])
      if (a.value("special", false)) special.insert(a.value("content", ""));
  const std::int64_t unk_id = model.value("unk_id", std::int64_t{0});
  const auto& vocab = model["vocab"];

  std::string out;
  for (std::size_t i = 0; i < vocab.size(); ++i) {
    const std::string piece = vocab[i][0].get<std::string>();
    const float score = static_cast<float>(vocab[i][1].get<double>());
    int type = kNormal;
    if (static_cast<std::int64_t>(i) == unk_id) type = kUnknown;
    else if (special.count(piece)) type = kControl;
    else if (piece.size() == 6 && piece.rfind("<0x", 0) == 0 && piece.back() == '>') type = kByte;
    std::string p;
    field_bytes(p, 1, piece);
    field_float(p, 2, score);
    field_varint(p, 3, type);
    field_bytes(out, 1, p);
  }
  std::string trainer;
  field_varint(trainer, 3, 1);  // model_type = UNIGRAM
  field_varint(trainer, 4, static_cast<std::int64_t>(vocab.size()));
  field_varint(trainer, 22, 1);  // split_by_whitespace
  field_varint(trainer, 24, 0);  // treat_whitespace_as_suffix
  field_varint(trainer, 25, 1);  // split_digits
  field_varint(trainer, 35, 1);  // byte_fallback
  field_varint(trainer, 40, unk_id);
  field_varint(trainer, 41, 1);  // bos_id
  field_varint(trainer, 42, 2);  // eos_id
  field_varint(trainer, 43, 3);  // pad_id
  field_bytes(out, 2, trainer);
  std::string norm;
  field_bytes(norm, 1, "identity");
  field_bytes(norm, 2, "");     // precompiled_charsmap
  field_varint(norm, 3, 1);     // add_dummy_prefix
  field_varint(norm, 4, 0);     // remove_extra_whitespaces
  field_varint(norm, 5, 1);     // escape_whitespaces
  field_bytes(out, 3, norm);
  return out;
}

}  // namespace ulana::models
