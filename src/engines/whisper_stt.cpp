#include "engines/whisper_stt.hpp"

#include <whisper.h>

#include <system_error>

#include "core/log/log.hpp"
#include "core/text.hpp"
#include "engines/ggml_backends.hpp"

namespace ulana::engines {

WhisperStt::~WhisperStt() {
  std::unique_lock<std::recursive_mutex> gpu(gpu_mutex(), std::defer_lock);
  if (options_.use_gpu) gpu.lock();
  if (ctx_) whisper_free(ctx_);
}

Expected<void, SttError> WhisperStt::load(const SttOptions& o) {
  {
    std::unique_lock<std::recursive_mutex> gpu(gpu_mutex(), std::defer_lock);
    if (options_.use_gpu) gpu.lock();
    if (ctx_) whisper_free(ctx_);
    ctx_ = nullptr;
  }
  options_ = o;
  std::error_code ec;
  load_ggml_backends(o.root);
  if (options_.use_gpu && ggml_gpu_devices().empty()) {
    // Same model on the CPU: slower (~3 s with a game) but a wrong sentence in the conversation is
    // worse than a slow one (quality over speed).
    options_.use_gpu = false;
    log::warn("stt", "no graphics card for speech recognition: using the CPU ({} threads)", options_.threads);
  }
  if (!std::filesystem::exists(options_.model, ec)) {
    return unexpected(SttError{SttError::Code::ModelMissing, to_utf8(options_.model)});
  }
  whisper_log_set(
      [](ggml_log_level level, const char* text, void*) {
        if (level == GGML_LOG_LEVEL_ERROR && text) log::error("whisper", "{}", std::string(text));
      },
      nullptr);
  std::unique_lock<std::recursive_mutex> gpu(gpu_mutex(), std::defer_lock);
  if (options_.use_gpu) gpu.lock();
  whisper_context_params cp = whisper_context_default_params();
  cp.use_gpu = options_.use_gpu;  // on by default: ~0.3 s vs ~3 s with a game
  cp.flash_attn = options_.use_gpu;
  const std::string path = to_utf8(options_.model);
  ctx_ = whisper_init_from_file_with_params(path.c_str(), cp);
  if (!ctx_) return unexpected(SttError{SttError::Code::Internal, "whisper.cpp could not load " + path});
  if (options_.use_gpu) {
    // The first GPU run compiles the Vulkan pipelines (4-8 s measured): pay it now, at load, not on
    // the player's first sentence.
    AudioBuffer silence;
    silence.sample_rate = 16000;
    silence.samples.assign(16000, 0.0f);
    (void)transcribe(silence, CancelToken{});
  }
  return {};
}

void WhisperStt::set_language(std::string language, bool translate) {
  options_.language = std::move(language);
  options_.translate = translate;
}

Expected<std::string, SttError> WhisperStt::transcribe(const AudioBuffer& pcm, const CancelToken& cancel) {
  if (!ctx_) return unexpected(SttError{SttError::Code::ModelMissing, "not loaded"});
  if (pcm.samples.empty()) return std::string();
  whisper_full_params p = whisper_full_default_params(WHISPER_SAMPLING_GREEDY);
  p.n_threads = options_.threads;
  p.language = options_.language.c_str();
  p.detect_language = false;
  p.translate = options_.translate;
  p.no_context = true;
  p.single_segment = false;
  p.print_special = p.print_progress = p.print_realtime = p.print_timestamps = false;
  p.suppress_blank = true;
  p.suppress_nst = true;  // no "(music)" / "[applause]" tokens
  p.no_timestamps = true;
  p.abort_callback = [](void* data) { return static_cast<const CancelToken*>(data)->cancelled(); };
  p.abort_callback_user_data = const_cast<CancelToken*>(&cancel);
  std::unique_lock<std::recursive_mutex> gpu(gpu_mutex(), std::defer_lock);
  if (options_.use_gpu) gpu.lock();
  const int r = whisper_full(ctx_, p, pcm.samples.data(), static_cast<int>(pcm.samples.size()));
  if (cancel.cancelled()) return unexpected(SttError{SttError::Code::Cancelled, ""});
  if (r != 0) return unexpected(SttError{SttError::Code::Internal, "whisper.cpp error " + std::to_string(r)});
  std::string text;
  const int n = whisper_full_n_segments(ctx_);
  for (int i = 0; i < n; ++i) {
    if (const char* seg = whisper_full_get_segment_text(ctx_, i)) text += seg;
  }
  return std::string(trim(text));
}

}  // namespace ulana::engines
