#include "engines/qwen_tts_engine.hpp"

#include <qwen3tts_c_api.h>

#include <fstream>
#include <system_error>
#include <vector>

#include "core/log/log.hpp"
#include "core/text.hpp"
#include "core/tts/language.hpp"
#include "engines/ggml_backends.hpp"
#include "engines/kokoro_designer.hpp"

namespace ulana::engines {

namespace {
bool file_exists(const std::filesystem::path& p) {
  std::error_code ec;
  return std::filesystem::exists(p, ec);
}
int language_id(std::string_view lang) {
  const LanguageInfo* l = language_info(lang);
  return l && l->qwen_id ? l->qwen_id : 2050;
}
}  // namespace

// Audio-token cap for one line (12.5 tokens per second of speech). The library's default (4096, ~5.5
// min) let a line that never emits its end token run for a minute, then ask for 41 GB of GPU memory
// to decode it. Generous: 2 s + 0.1 s per character (0.25 s per CJK one);
// normal speech is ~0.07 s per Latin character.
int32_t audio_token_cap(std::string_view text) {
  double seconds = 2.0;
  for (std::size_t i = 0; i < text.size();) {
    const auto c = static_cast<unsigned char>(text[i]);
    const std::size_t len = c < 0x80 ? 1 : (c >> 5) == 0x6 ? 2 : (c >> 4) == 0xE ? 3 : 4;
    seconds += len >= 3 ? 0.25 : 0.1;  // 3-4 byte UTF-8: CJK, kana, hangul
    i += len;
  }
  const double tokens = seconds * 12.5;
  return static_cast<int32_t>(tokens < 40 ? 40 : tokens > 4096 ? 4096 : tokens);
}

namespace {
AudioBuffer take(Qwen3TtsAudio* a) {
  AudioBuffer out;
  out.sample_rate = a->sample_rate;
  out.samples.assign(a->samples, a->samples + a->n_samples);
  qwen3_tts_free_audio(a);
  return out;
}
}  // namespace

TtsError qwen_error(const std::string& text, TtsError::Code fallback) {
  const std::string t = ascii_lower(text);
  if (t.find("memory") != std::string::npos || t.find("alloc") != std::string::npos || t.find("oom") != std::string::npos)
    return TtsError{TtsError::Code::OutOfMemory, text};
  return TtsError{fallback, text};
}

QwenTtsEngine::~QwenTtsEngine() { unload(); }

void QwenTtsEngine::unload() {
  std::lock_guard gpu(gpu_mutex());
  if (tts_) qwen3_tts_destroy(tts_);
  tts_ = nullptr;
}

Expected<void, TtsError> QwenTtsEngine::load(const TtsLoadOptions& o) {
  unload();
  options_ = o;
  const auto model = o.model_dir / "qwen3-tts-base-0.6b-q8_0.gguf";
  const auto tok = o.model_dir / "qwen3-tts-tokenizer-f16.gguf";
  if (!file_exists(model) || !file_exists(tok)) return unexpected(TtsError{TtsError::Code::ModelMissing, to_utf8(o.model_dir)});
  load_ggml_backends(o.root);
  if (o.use_gpu && ggml_gpu_devices().empty())
    return unexpected(TtsError{TtsError::Code::NoDevice, "no Vulkan graphics device"});  // CPU only: too slow
  std::lock_guard gpu(gpu_mutex());
  if (set_env_) set_env_("QWEN3_TTS_BACKEND", o.use_gpu ? "auto" : "cpu");
  // Step lines (a switch to Qwen3 once stopped inside the load): the log shows where.
  log::info("tts", "Qwen3-TTS: reading the models");
  tts_ = qwen3_tts_create_from_files(to_utf8(model).c_str(), to_utf8(tok).c_str());
  if (!tts_) return unexpected(qwen_error(qwen3_tts_create_error()));
  log::info("tts", "Qwen3-TTS: models read, warming up");
  width_ = qwen3_tts_hidden_size(tts_);
  language_id_ = language_id(o.language);
  // Warm-up: the first synthesis compiles the GPU pipelines (the driver caches them).
  Qwen3TtsParams p;
  qwen3_tts_default_params(&p);
  p.n_threads = o.threads;
  p.language_id = language_id_;
  p.max_audio_tokens = audio_token_cap("Hello.");
  if (Qwen3TtsAudio* a = qwen3_tts_synthesize(tts_, "Hello.", &p)) qwen3_tts_free_audio(a);
  log::info("tts", "Qwen3-TTS loaded ({}, {})", o.use_gpu ? "GPU" : "CPU", o.language);
  return {};
}

Expected<PreparedVoice, TtsError> QwenTtsEngine::prepare_voice(const VoiceRef& voice, const std::string& key,
                                                              const std::filesystem::path& cache_dir, const CancelToken& cancel) {
  if (!tts_) return unexpected(TtsError{TtsError::Code::ModelMissing, "not loaded"});
  if (cancel.cancelled()) return unexpected(TtsError{TtsError::Code::Cancelled, ""});
  auto emb = std::make_shared<std::vector<float>>(static_cast<std::size_t>(width_));
  PreparedVoice p{std::string(engine_id()), key, voice, cache_dir, nullptr, false};
  const auto file = cache_dir.empty() ? std::filesystem::path() : cache_dir / "speaker.emb";
  // Speaker embedding cache, in the folder approved by IFileSystem.
  if (!file.empty() && file_exists(file)) {
    std::ifstream f(file, std::ios::binary);
    f.read(reinterpret_cast<char*>(emb->data()), static_cast<std::streamsize>(emb->size() * sizeof(float)));
    if (f.gcount() == static_cast<std::streamsize>(emb->size() * sizeof(float))) {
      p.from_cache = true;
      p.data = emb;
      return p;
    }
  }
  {
    std::lock_guard gpu(gpu_mutex());
    const int32_t n = qwen3_tts_extract_embedding_file(tts_, to_utf8(voice.path).c_str(), emb->data(), width_);
    if (n != width_) return unexpected(TtsError{TtsError::Code::BadClip, qwen3_tts_get_error(tts_)});
  }
  if (!file.empty()) {
    std::ofstream f(file, std::ios::binary);
    f.write(reinterpret_cast<const char*>(emb->data()), static_cast<std::streamsize>(emb->size() * sizeof(float)));
  }
  p.data = emb;
  return p;
}

Expected<AudioBuffer, TtsError> QwenTtsEngine::synthesize(std::string_view text, const PreparedVoice& voice, const CancelToken& cancel) {
  if (!tts_) return unexpected(TtsError{TtsError::Code::ModelMissing, "not loaded"});
  if (cancel.cancelled()) return unexpected(TtsError{TtsError::Code::Cancelled, ""});
  auto emb = std::static_pointer_cast<const std::vector<float>>(voice.data);
  if (!emb) return unexpected(TtsError{TtsError::Code::BadClip, "voice not prepared"});
  Qwen3TtsParams p;
  qwen3_tts_default_params(&p);
  p.n_threads = options_.threads;
  p.language_id = language_id_;
  p.max_audio_tokens = audio_token_cap(text);
  const std::string t(text);
  Qwen3TtsAudio* a = nullptr;
  {
    std::lock_guard gpu(gpu_mutex());
    a = qwen3_tts_synthesize_with_embedding(tts_, t.c_str(), emb->data(), static_cast<int32_t>(emb->size()), &p);
    if (!a) return unexpected(qwen_error(qwen3_tts_get_error(tts_)));
  }
  if (cancel.cancelled()) {
    qwen3_tts_free_audio(a);
    return unexpected(TtsError{TtsError::Code::Cancelled, ""});
  }
  auto audio = take(a);
  if (audio.duration_s() >= p.max_audio_tokens / 12.5 - 0.5)
    log::warn("tts", "Qwen3-TTS line stopped at its length cap ({:.1f} s): the model did not end it", audio.duration_s());
  return audio;
}

Expected<AudioBuffer, TtsError> QwenVoiceDesigner::design(const DesignRequest& r, const CancelToken& cancel) {
  const auto model = models_dir_ / "qwen3-tts-voicedesign-1.7b-q8_0.gguf";
  const auto tok = models_dir_ / "qwen3-tts-tokenizer-f16.gguf";
  if (!file_exists(model) || !file_exists(tok)) return unexpected(TtsError{TtsError::Code::ModelMissing, to_utf8(models_dir_)});
  if (!r.description || r.description->empty()) return unexpected(TtsError{TtsError::Code::Internal, "no voice description"});
  load_ggml_backends(r.root);
  // GPU when there is one (3-4 s); the CPU works too for a one-off design (~13 s).
  if (set_env_) set_env_("QWEN3_TTS_BACKEND", "auto");
  // Loaded for this design only and freed before returning (2.3 GB).
  std::lock_guard gpu(gpu_mutex());  // the whole design: one model on the device at a time
  Qwen3Tts* tts = qwen3_tts_create_from_files(to_utf8(model).c_str(), to_utf8(tok).c_str());
  if (!tts) return unexpected(qwen_error(qwen3_tts_create_error()));
  Qwen3TtsParams p;
  qwen3_tts_default_params(&p);
  p.n_threads = 8;
  p.language_id = language_id(r.language);
  p.max_audio_tokens = audio_token_cap(KokoroDesigner::reference_text(r.language));
  Expected<AudioBuffer, TtsError> out = unexpected(TtsError{TtsError::Code::Cancelled, ""});
  if (!cancel.cancelled()) {
    if (Qwen3TtsAudio* a = qwen3_tts_design(tts, r.description->c_str(), KokoroDesigner::reference_text(r.language), &p)) out = take(a);
    else out = unexpected(qwen_error(qwen3_tts_get_error(tts)));
  }
  qwen3_tts_destroy(tts);
  return out;
}

}  // namespace ulana::engines
