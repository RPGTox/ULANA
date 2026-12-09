#include "core/models/qwen3_gguf_convert.hpp"

#include <algorithm>
#include <map>

#include <nlohmann/json.hpp>

#include "core/log/log.hpp"
#include "core/models/gguf_writer.hpp"
#include "core/models/numerics.hpp"
#include "core/models/safetensors.hpp"
#include "core/text.hpp"

namespace ulana::models {

namespace {
using json = nlohmann::json;

struct NameMap {
  const char* from;
  const char* to;
};
#include "core/models/qwen3_tables.inc"

// Python re.match of a pattern made of literal pieces and (\d+) groups ("{}"): from the start, a longer name matches.
std::optional<std::vector<std::string>> match(std::string_view pattern, std::string_view name) {
  std::vector<std::string> groups;
  std::size_t p = 0, n = 0;
  while (p < pattern.size()) {
    if (pattern.compare(p, 2, "{}") == 0) {
      const std::size_t start = n;
      while (n < name.size() && name[n] >= '0' && name[n] <= '9') ++n;
      if (n == start) return std::nullopt;
      groups.emplace_back(name.substr(start, n - start));
      p += 2;
    } else {
      if (n >= name.size() || name[n] != pattern[p]) return std::nullopt;
      ++p;
      ++n;
    }
  }
  return groups;
}

std::string fill(std::string_view tpl, const std::vector<std::string>& groups) {
  std::string out;
  std::size_t g = 0;
  for (std::size_t i = 0; i < tpl.size(); ++i) {
    if (tpl.compare(i, 2, "{}") == 0 && g < groups.size()) {
      out += groups[g++];
      ++i;
    } else {
      out += tpl[i];
    }
  }
  return out;
}

bool contains(std::string_view s, std::string_view part) { return s.find(part) != std::string_view::npos; }

std::string replace_all(std::string s, std::string_view from) {
  for (std::size_t at; (at = s.find(from)) != std::string::npos;) s.erase(at, from.size());
  return s;
}

// Python dict.get with a default, as int / float.
std::int64_t geti(const json& j, const char* k, std::int64_t d) { return j.contains(k) && j[k].is_number() ? j[k].get<std::int64_t>() : d; }
double getf(const json& j, const char* k, double d) { return j.contains(k) && j[k].is_number() ? j[k].get<double>() : d; }
const json& obj(const json& j, const char* k) {
  static const json empty = json::object();
  return j.contains(k) && j[k].is_object() ? j[k] : empty;
}
std::vector<std::int32_t> int_list(const json& j, const char* k, std::vector<std::int32_t> d) {
  if (!j.contains(k) || !j[k].is_array()) return d;
  std::vector<std::int32_t> out;
  for (const auto& v : j[k]) out.push_back(v.get<std::int32_t>());
  return out;
}

void add_tts_metadata(GgufWriter& w, const json& cfg, const std::string& type) {
  const std::string arch = "qwen3-tts";
  const json& tc = obj(cfg, "talker_config");
  const json& cp = obj(tc, "code_predictor_config");
  const json& sc = obj(cfg, "speaker_encoder_config");
  const auto hidden = geti(tc, "hidden_size", 1024);
  w.add_string("general.name", hidden > 1024 ? "Qwen3-TTS-12Hz-1.7B" : "Qwen3-TTS-12Hz-0.6B");
  w.add_string("general.type", "model");
  w.add_u32("general.file_type", type == "q8_0" ? 7 : type == "f32" ? 0 : 1);
  w.add_u32("general.quantization_version", 2);
  w.add_u32(arch + ".block_count", static_cast<std::uint32_t>(geti(tc, "num_hidden_layers", 28)));
  w.add_u32(arch + ".embedding_length", static_cast<std::uint32_t>(hidden));
  w.add_u32(arch + ".feed_forward_length", static_cast<std::uint32_t>(geti(tc, "intermediate_size", 3072)));
  w.add_u32(arch + ".attention.head_count", static_cast<std::uint32_t>(geti(tc, "num_attention_heads", 16)));
  w.add_u32(arch + ".attention.head_count_kv", static_cast<std::uint32_t>(geti(tc, "num_key_value_heads", 8)));
  const auto head_dim = static_cast<std::uint32_t>(geti(tc, "head_dim", 128));
  w.add_u32(arch + ".attention.key_length", head_dim);
  w.add_u32(arch + ".attention.value_length", head_dim);
  w.add_f32(arch + ".rope.freq_base", static_cast<float>(getf(tc, "rope_theta", 1000000)));
  w.add_f32(arch + ".attention.layer_norm_rms_epsilon", static_cast<float>(getf(tc, "rms_norm_eps", 1e-6)));
  w.add_u32(arch + ".vocab_size", static_cast<std::uint32_t>(geti(tc, "vocab_size", 3072)));
  w.add_u32(arch + ".text_vocab_size", static_cast<std::uint32_t>(geti(tc, "text_vocab_size", 151936)));
  w.add_u32(arch + ".text_hidden_size", static_cast<std::uint32_t>(geti(tc, "text_hidden_size", 2048)));
  w.add_u32(arch + ".num_code_groups", static_cast<std::uint32_t>(geti(tc, "num_code_groups", 16)));
  w.add_i32_array(arch + ".rope.mrope_section", int_list(obj(tc, "rope_scaling"), "mrope_section", {24, 20, 20}));
  w.add_u32(arch + ".code_predictor.layer_count", static_cast<std::uint32_t>(geti(cp, "num_hidden_layers", 5)));
  w.add_u32(arch + ".code_predictor.vocab_size", static_cast<std::uint32_t>(geti(cp, "vocab_size", 2048)));
  w.add_u32(arch + ".code_predictor.embedding_length", static_cast<std::uint32_t>(geti(cp, "hidden_size", 1024)));
  w.add_u32(arch + ".code_predictor.feed_forward_length", static_cast<std::uint32_t>(geti(cp, "intermediate_size", 3072)));
  w.add_f32(arch + ".code_predictor.rope.freq_base", static_cast<float>(getf(cp, "rope_theta", 1000000)));
  w.add_u32(arch + ".speaker_encoder.embedding_length", static_cast<std::uint32_t>(geti(sc, "enc_dim", 1024)));
  w.add_u32(arch + ".speaker_encoder.sample_rate", static_cast<std::uint32_t>(geti(sc, "sample_rate", 24000)));
  w.add_u32(arch + ".codec.pad_id", static_cast<std::uint32_t>(geti(tc, "codec_pad_id", 2148)));
  w.add_u32(arch + ".codec.bos_id", static_cast<std::uint32_t>(geti(tc, "codec_bos_id", 2149)));
  w.add_u32(arch + ".codec.eos_id", static_cast<std::uint32_t>(geti(tc, "codec_eos_token_id", 2150)));
}

std::string add_text_tokenizer(IFileSystem& fs, GgufWriter& w, const std::filesystem::path& dir, std::int64_t text_vocab_size) {
  auto vtext = fs.read_text(dir / "vocab.json");
  if (!vtext) return "vocab.json is missing";
  const json vocab = json::parse(*vtext, nullptr, false);
  if (!vocab.is_object()) return "vocab.json is not valid";
  std::vector<std::pair<std::int64_t, std::string>> sorted;
  for (const auto& [tok, id] : vocab.items()) sorted.emplace_back(id.get<std::int64_t>(), tok);
  std::stable_sort(sorted.begin(), sorted.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
  std::vector<std::string> tokens;
  std::vector<std::int32_t> types;
  for (const auto& [id, tok] : sorted) {
    tokens.push_back(tok);
    // Python: token.startswith("<|") and token.endswith("|>") (they may overlap: "<|>").
    const bool control = tok.size() >= 3 && tok.rfind("<|", 0) == 0 && tok.compare(tok.size() - 2, 2, "|>") == 0;
    types.push_back(control ? 3 : 1);  // gguf TokenType CONTROL / NORMAL
  }
  while (static_cast<std::int64_t>(tokens.size()) < text_vocab_size) {
    tokens.push_back("[PAD" + std::to_string(tokens.size()) + "]");
    types.push_back(5);  // UNUSED
  }
  std::vector<std::string> merges;
  if (auto mtext = fs.read_text(dir / "merges.txt")) {
    std::size_t at = 0;
    const std::string& m = *mtext;
    while (at <= m.size()) {
      std::size_t nl = m.find('\n', at);
      if (nl == std::string::npos) nl = m.size();
      std::string line(trim(std::string_view(m).substr(at, nl - at)));
      if (!line.empty() && line[0] != '#') merges.push_back(std::move(line));
      at = nl + 1;
    }
  }
  w.add_string("tokenizer.ggml.model", "gpt2");
  w.add_string("tokenizer.ggml.pre", "qwen2");
  w.add_string_array("tokenizer.ggml.tokens", tokens);
  w.add_i32_array("tokenizer.ggml.token_type", types);
  w.add_string_array("tokenizer.ggml.merges", merges);
  if (auto ctext = fs.read_text(dir / "tokenizer_config.json")) {
    const json tc = json::parse(*ctext, nullptr, false);
    if (tc.is_object()) {
      const auto token_of = [&](const char* k) -> std::string {
        if (!tc.contains(k)) return {};
        const json& v = tc[k];
        if (v.is_string()) return v.get<std::string>();
        if (v.is_object() && v.contains("content") && v["content"].is_string()) return v["content"].get<std::string>();
        return {};
      };
      if (const auto eos = token_of("eos_token"); !eos.empty() && vocab.contains(eos))
        w.add_u32("tokenizer.ggml.eos_token_id", vocab[eos].get<std::uint32_t>());
      if (const auto pad = token_of("pad_token"); !pad.empty() && vocab.contains(pad))
        w.add_u32("tokenizer.ggml.padding_token_id", vocab[pad].get<std::uint32_t>());
      if (tc.contains("chat_template") && tc["chat_template"].is_string())
        w.add_string("tokenizer.chat_template", tc["chat_template"].get<std::string>());
    }
  }
  return {};
}

void add_tokenizer_metadata(GgufWriter& w, const json& cfg, const std::string& type) {
  const std::string arch = "qwen3-tts-tokenizer";
  const json& ec = obj(cfg, "encoder_config");
  const json& dc = obj(cfg, "decoder_config");
  w.add_string("general.name", "Qwen3-TTS-Tokenizer-12Hz");
  w.add_string("general.type", "model");
  w.add_u32("general.file_type", type == "q8_0" ? 7 : type == "f32" ? 0 : 1);
  w.add_u32("general.quantization_version", 2);
  w.add_u32(arch + ".num_codebooks", static_cast<std::uint32_t>(geti(dc, "num_quantizers", 16)));
  w.add_u32(arch + ".codebook_size", static_cast<std::uint32_t>(geti(ec, "codebook_size", 2048)));
  w.add_u32(arch + ".sample_rate", static_cast<std::uint32_t>(geti(cfg, "input_sample_rate", 24000)));
  w.add_f32(arch + ".frame_rate", static_cast<float>(getf(ec, "_frame_rate", 12.5)));
  w.add_u32(arch + ".encoder.hidden_size", static_cast<std::uint32_t>(geti(ec, "hidden_size", 512)));
  w.add_u32(arch + ".encoder.num_layers", static_cast<std::uint32_t>(geti(ec, "num_hidden_layers", 8)));
  w.add_u32(arch + ".encoder.num_heads", static_cast<std::uint32_t>(geti(ec, "num_attention_heads", 8)));
  w.add_u32(arch + ".encoder.num_quantizers", static_cast<std::uint32_t>(geti(ec, "num_quantizers", 32)));
  w.add_u32(arch + ".encoder.valid_quantizers", static_cast<std::uint32_t>(geti(cfg, "encoder_valid_num_quantizers", 16)));
  w.add_u32(arch + ".encoder.codebook_dim", static_cast<std::uint32_t>(geti(ec, "codebook_dim", 256)));
  w.add_u32(arch + ".decoder.hidden_size", static_cast<std::uint32_t>(geti(dc, "hidden_size", 512)));
  w.add_u32(arch + ".decoder.num_layers", static_cast<std::uint32_t>(geti(dc, "num_hidden_layers", 8)));
  w.add_u32(arch + ".decoder.num_heads", static_cast<std::uint32_t>(geti(dc, "num_attention_heads", 16)));
  w.add_u32(arch + ".decoder.latent_dim", static_cast<std::uint32_t>(geti(dc, "latent_dim", 1024)));
  w.add_u32(arch + ".decoder.codebook_dim", static_cast<std::uint32_t>(geti(dc, "codebook_dim", 512)));
  w.add_u32(arch + ".decoder.semantic_codebook_size", static_cast<std::uint32_t>(geti(dc, "semantic_codebook_size", 4096)));
  w.add_i32_array(arch + ".upsample_rates", int_list(dc, "upsample_rates", {8, 5, 4, 3}));
}

struct Planned {
  std::string hf_name;
  std::string codebook_usage;  // tokenizer codebooks: the cluster_usage tensor to divide by
  GgmlType type = GgmlType::F16;
  std::uint64_t rows = 1, cols = 1;  // rows x last dimension
};
}  // namespace

bool qwen3_should_quantize(const std::string& n) {
  if (contains(n, "_embd") || contains(n, "codebook")) return false;
  if (contains(n, "_norm")) return false;
  if (contains(n, ".bias")) return false;
  if (contains(n, "lm_head") || contains(n, "codec_head")) return false;
  return true;
}

std::optional<std::string> qwen3_tensor_name(Qwen3Target target, const std::string& hf) {
  const bool tts = target == Qwen3Target::Tts;
  for (const auto& m : tts ? std::span<const NameMap>(kTtsDirect) : std::span<const NameMap>(kTokDirect))
    if (hf == m.from) return std::string(m.to);
  for (const auto& m : tts ? std::span<const NameMap>(kTtsPatterns) : std::span<const NameMap>(kTokPatterns))
    if (auto g = match(m.from, hf)) return fill(m.to, *g);
  return std::nullopt;
}

std::string convert_qwen3(IFileSystem& fs, Qwen3Target target, const std::filesystem::path& dir, const std::string& type,
                          const std::filesystem::path& out, const CancelToken& cancel,
                          const std::function<void(double)>& progress) {
  auto ctext = fs.read_text(dir / "config.json");
  if (!ctext) return "config.json is missing";
  const json cfg = json::parse(*ctext, nullptr, false);
  if (!cfg.is_object()) return "config.json is not valid";
  auto st = SafetensorsFile::open(fs, dir / "model.safetensors");
  if (!st) return st.error();
  const bool tts = target == Qwen3Target::Tts;

  GgufWriter w(tts ? "qwen3-tts" : "qwen3-tts-tokenizer");
  if (tts) {
    add_tts_metadata(w, cfg, type);
    if (auto e = add_text_tokenizer(fs, w, dir, geti(obj(cfg, "talker_config"), "text_vocab_size", 151936)); !e.empty()) return e;
  } else {
    add_tokenizer_metadata(w, cfg, type);
  }

  // Plan every tensor (type and shape) first: the header holds every offset.
  const auto names = st->names();
  std::map<std::string, std::string> usage_of;  // tokenizer: base -> cluster_usage tensor
  if (!tts)
    for (const auto& n : names)
      if (contains(n, "cluster_usage")) usage_of[replace_all(n, "cluster_usage")] = n;
  std::vector<Planned> plan;
  for (const auto& n : names) {
    const auto gname = qwen3_tensor_name(target, n);
    if (!gname) continue;
    if (!tts && contains(n, "cluster_usage")) continue;
    const TensorInfo* info = st->info(n);
    Planned p;
    p.hf_name = n;
    if (!tts && (contains(n, "embed_sum") || contains(n, "embedding_sum"))) {
      const std::string base = replace_all(replace_all(n, "embedding_sum"), "embed_sum");
      if (auto it = usage_of.find(base); it != usage_of.end()) p.codebook_usage = it->second;
    }
    const auto& shape = info->shape;
    p.cols = shape.empty() ? 1 : shape.back();
    p.rows = shape.empty() ? 1 : info->elements() / std::max<std::uint64_t>(p.cols, 1);
    if (shape.size() <= 1) p.type = GgmlType::F32;
    else if (type == "f32") p.type = GgmlType::F32;
    else if (type == "q8_0") {
      const bool keep = tts ? !qwen3_should_quantize(*gname)
                            : (contains(*gname, "codebook") || contains(*gname, "_norm") || contains(*gname, "norm.") ||
                               contains(*gname, "scale") || contains(*gname, "alpha") || contains(*gname, "beta"));
      p.type = !keep && p.cols % 32 == 0 ? GgmlType::Q8_0 : GgmlType::F16;  // gguf quantize needs whole 32-blocks
    } else {
      p.type = GgmlType::F16;
    }
    w.add_tensor(*gname, shape, p.type);
    plan.push_back(std::move(p));
  }

  (void)fs.remove(out, "model conversion");
  (void)fs.create_directories(out.parent_path(), "model conversion");
  auto h = fs.open_append(out, "model conversion");
  if (!h) return h.error().detail;
  auto& file = *h;
  if (auto r = file->write(w.header()); !r) return r.error().detail;

  std::uint64_t total = 0, done = 0;
  for (const auto& t : w.tensors()) total += t.bytes;
  for (std::size_t i = 0; i < plan.size(); ++i) {
    if (cancel.cancelled()) return "cancelled";
    const Planned& p = plan[i];
    std::vector<float> usage;
    if (!p.codebook_usage.empty()) {
      auto u = st->read_f32(p.codebook_usage);
      if (!u) return u.error();
      usage = std::move(*u);
      for (auto& x : usage) x = std::max(x, 1e-5f);  // torch clamp(min=1e-5) in float32
    }
    // Rows in pieces of about 8 M elements (whole rows, so Q8_0 blocks and codebook rows stay whole).
    const std::uint64_t rows_per_piece = std::max<std::uint64_t>(1, (8u << 20) / std::max<std::uint64_t>(p.cols, 1));
    for (std::uint64_t r0 = 0; r0 < p.rows; r0 += rows_per_piece) {
      if (cancel.cancelled()) return "cancelled";
      const std::uint64_t nrows = std::min(rows_per_piece, p.rows - r0);
      auto x = st->read_f32_range(p.hf_name, r0 * p.cols, nrows * p.cols);
      if (!x) return x.error();
      if (!usage.empty())
        for (std::uint64_t r = 0; r < nrows; ++r)
          for (std::uint64_t c = 0; c < p.cols; ++c) (*x)[r * p.cols + c] /= usage[static_cast<std::size_t>(r0 + r)];
      std::string bytes;
      if (p.type == GgmlType::F32) {
        bytes.assign(reinterpret_cast<const char*>(x->data()), x->size() * 4);
      } else if (p.type == GgmlType::F16) {
        bytes.resize(x->size() * 2);
        for (std::size_t k = 0; k < x->size(); ++k) {
          const std::uint16_t v = f32_to_f16((*x)[k]);
          bytes[2 * k] = static_cast<char>(v & 0xFF);
          bytes[2 * k + 1] = static_cast<char>(v >> 8);
        }
      } else {
        const auto q = quantize_q8_0(*x);
        bytes.assign(reinterpret_cast<const char*>(q.data()), q.size());
      }
      if (auto r = file->write(bytes); !r) return r.error().detail;
      done += bytes.size();
      if (progress && total) progress(static_cast<double>(done) / static_cast<double>(total));
    }
    if (auto r = file->write(GgufWriter::padding_after(w.tensors()[i].bytes)); !r) return r.error().detail;
  }
  if (auto r = file->close(); !r) return r.error().detail;
  return {};
}

std::string Qwen3Converter::convert(const CatalogModel& m, const std::vector<std::string>& variants,
                                    const std::filesystem::path& src_dir, const std::filesystem::path& out_dir,
                                    const CancelToken& cancel, const std::function<void(double)>& progress) {
  const Qwen3Target target = m.convert_target == "tokenizer" ? Qwen3Target::Tokenizer : Qwen3Target::Tts;
  std::vector<std::string> ids = variants;
  if (ids.empty() && m.default_variant()) ids.push_back(m.default_variant()->id);
  for (const auto& id : ids) {
    const Variant* v = m.variant(id);
    if (!v || v->outputs.size() != 1) return "bad catalog variant " + id;
    if (const std::string e = convert_qwen3(fs_, target, src_dir, id, out_dir / path_from_utf8(v->outputs[0].path), cancel, progress);
        !e.empty())
      return e;
  }
  log::info("models", "{} converted", m.display_name);
  return {};
}

}  // namespace ulana::models
