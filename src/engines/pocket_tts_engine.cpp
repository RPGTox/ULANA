#include "engines/pocket_tts_engine.hpp"

#include <pocket_tts.h>

#include <cstdio>
#include <system_error>

#include "core/log/log.hpp"
#include "core/text.hpp"

namespace ulana::engines {

namespace {
// PocketTTS.cpp reports problems on stderr only; a missing folder is the usual cause of a NULL handle.
bool file_exists(const std::filesystem::path& p) {
  std::error_code ec;
  return std::filesystem::exists(p, ec);
}
// Copies `from` to `to` when `to` is missing (cache files, inside the user folder only).
void copy_missing(const std::filesystem::path& from, const std::filesystem::path& to) {
  std::error_code ec;
  if (!file_exists(from) || file_exists(to)) return;
  std::filesystem::create_directories(to.parent_path(), ec);
  std::filesystem::copy_file(from, to, std::filesystem::copy_options::skip_existing, ec);
  if (ec) log::debug("tts", "voice cache copy {} -> {} failed: {}", to_utf8(from), to_utf8(to), ec.message());
}
// Replaces `to` with `from`, dated now so PocketTTS.cpp's date check (cache newer than the clip) accepts it.
void copy_over(const std::filesystem::path& from, const std::filesystem::path& to) {
  std::error_code ec;
  std::filesystem::create_directories(to.parent_path(), ec);
  std::filesystem::copy_file(from, to, std::filesystem::copy_options::overwrite_existing, ec);
  if (!ec) std::filesystem::last_write_time(to, std::filesystem::file_time_type::clock::now(), ec);
  if (ec) log::debug("tts", "voice cache copy {} -> {} failed: {}", to_utf8(from), to_utf8(to), ec.message());
}
}  // namespace

PocketTtsEngine::~PocketTtsEngine() { unload(); }

void PocketTtsEngine::unload() {
  if (handle_) ptt_destroy(handle_);
  handle_ = nullptr;
}

Expected<void, TtsError> PocketTtsEngine::load(const TtsLoadOptions& o) {
  unload();
  options_ = o;
  // fp32 by default: the int8 models make short noise bursts on some voices and words (heard
  // in listening tests, "easier" with FemaleDefault); int8 stays as the faster option.
  precision_ = o.precision == "int8" ? "int8" : "fp32";
  const auto tokenizer = o.model_dir / "tokenizer.model";
  const char* main_model = precision_ == "int8" ? "flow_lm_main_int8.onnx" : "flow_lm_main.onnx";
  if (!file_exists(o.model_dir / main_model) || !file_exists(tokenizer))
    return unexpected(TtsError{TtsError::Code::ModelMissing, to_utf8(o.model_dir / main_model)});
  // Strings given to the C API must outlive the handle.
  engine_cache_ = o.engine_cache_dir;
  models_dir_ = to_utf8(o.model_dir);
  tokenizer_ = to_utf8(tokenizer);
  cache_s_ = to_utf8(engine_cache_);
  voices_s_ = cache_s_;  // voices are always given as absolute paths
  ptt_config cfg = ptt_config_default();
  cfg.models_dir = models_dir_.c_str();
  cfg.voices_dir = voices_s_.c_str();
  cfg.tokenizer_path = tokenizer_.c_str();
  cfg.precision = precision_.c_str();
  cfg.temperature = o.temperature > 0 ? o.temperature : -1.0f;  // -1: the language's default (language.tsv)
  cfg.num_threads = o.threads;
  cfg.eos_threshold = o.eos_threshold;
  cfg.eos_extra_frames = o.eos_extra_frames;
  cfg.noise_clamp = o.noise_clamp;
  cfg.voice_cache = engine_cache_.empty() ? 0 : 1;  // no approved folder: no disk cache
  cfg.cache_dir = engine_cache_.empty() ? nullptr : cache_s_.c_str();
  handle_ = ptt_create_ex(&cfg);
  if (!handle_) return unexpected(TtsError{TtsError::Code::Internal, "PocketTTS.cpp could not load " + models_dir_});
  const double warm = ptt_warmup(handle_);
  if (warm < 0) {
    unload();
    return unexpected(TtsError{TtsError::Code::Internal, "PocketTTS.cpp warm-up failed"});
  }
  log::info("tts", "PocketTTS.cpp loaded {} ({}, {} threads), warm-up {:.0f} ms", models_dir_, precision_, o.threads, warm);
  return {};
}

std::filesystem::path PocketTtsEngine::pocket_cache_file(const std::filesystem::path& voice, const char* ext) const {
  // Same as pocket_tts.cpp cache::get_cache_path: FNV-1a 32 of the lower-cased '/' path, a 0
  // separator, then the model key "<models_dir>|<precision>".
  const std::string voice_path = to_utf8(voice);
  std::string stem = to_utf8(voice.stem());
  std::uint32_t h = 2166136261u;
  auto mix = [&](unsigned char ch) {
    if (ch == '\\') ch = '/';
    if (ch >= 'A' && ch <= 'Z') ch = static_cast<unsigned char>(ch - 'A' + 'a');
    h = (h ^ ch) * 16777619u;
  };
  for (unsigned char ch : voice_path) mix(ch);
  h = (h ^ 0u) * 16777619u;
  for (unsigned char ch : models_dir_ + "|" + precision_) mix(ch);
  char hex[9];
  std::snprintf(hex, sizeof hex, "%08x", h);
  return engine_cache_ / path_from_utf8(stem + "-" + hex + "." + ext);
}

Expected<PreparedVoice, TtsError> PocketTtsEngine::prepare_voice(const VoiceRef& voice, const std::string& key,
                                                                const std::filesystem::path& cache_dir, const CancelToken& cancel) {
  if (!handle_) return unexpected(TtsError{TtsError::Code::ModelMissing, "not loaded"});
  if (!file_exists(voice.path)) return unexpected(TtsError{TtsError::Code::BadClip, "missing " + to_utf8(voice.path)});
  PreparedVoice p{std::string(engine_id()), key, voice, cache_dir, nullptr, false};
  const auto emb = pocket_cache_file(voice.path, "emb"), kv = pocket_cache_file(voice.path, "kv");
  bool restored = false;
  // PocketTTS.cpp names its cache files by clip path; ULANA's folder is named by the clip's content. Make
  // its files match this content: a clip rewritten at the same path (a regenerated or kept
  // voice) must never reuse the previous clip's state.
  if (!cache_dir.empty() && !engine_cache_.empty()) {
    if (file_exists(cache_dir / "voice.kv") && file_exists(cache_dir / "voice.emb")) {
      restored = !file_exists(kv);
      copy_over(cache_dir / "voice.emb", emb);
      copy_over(cache_dir / "voice.kv", kv);
    } else {
      std::error_code ec;
      std::filesystem::remove(emb, ec);
      std::filesystem::remove(kv, ec);
    }
  }
  const bool cached = file_exists(kv) && file_exists(emb);
  // One short synthesis conditions the voice (or restores it from the cache) and writes
  // PocketTTS.cpp's cache files; later lines reuse the in-memory state.
  auto warm = run(".", to_utf8(voice.path), cancel);
  if (!warm) {
    if (warm.error().code == TtsError::Code::Cancelled) return unexpected(warm.error());
    return unexpected(TtsError{TtsError::Code::BadClip, "PocketTTS.cpp could not use " + to_utf8(voice.path)});
  }
  if (!cache_dir.empty() && !engine_cache_.empty()) {
    copy_missing(emb, cache_dir / "voice.emb");
    copy_missing(kv, cache_dir / "voice.kv");
  }
  p.from_cache = cached;
  if (restored) log::debug("tts", "voice {} restored from {}", voice.name, to_utf8(cache_dir));
  return p;
}

Expected<AudioBuffer, TtsError> PocketTtsEngine::run(std::string_view text, const std::string& voice_utf8, const CancelToken& cancel) {
  const std::string t(text);
  void* stream = ptt_stream_start(handle_, t.c_str(), voice_utf8.c_str());
  if (!stream) return unexpected(TtsError{TtsError::Code::Internal, "stream did not start"});
  AudioBuffer out;
  out.sample_rate = kTtsSampleRate;
  float* chunk = nullptr;
  int n = 0;
  int r = 0;
  while ((r = ptt_stream_read(stream, &chunk, &n)) == 1) {
    out.samples.insert(out.samples.end(), chunk, chunk + n);
    ptt_free_audio(chunk);
    if (cancel.cancelled()) break;
  }
  ptt_stream_end(stream);
  if (cancel.cancelled()) return unexpected(TtsError{TtsError::Code::Cancelled, ""});
  if (r < 0) return unexpected(TtsError{TtsError::Code::Internal, "stream error"});
  return out;
}

Expected<AudioBuffer, TtsError> PocketTtsEngine::synthesize(std::string_view text, const PreparedVoice& voice, const CancelToken& cancel) {
  if (!handle_) return unexpected(TtsError{TtsError::Code::ModelMissing, "not loaded"});
  return run(text, to_utf8(voice.voice.path), cancel);
}

}  // namespace ulana::engines
