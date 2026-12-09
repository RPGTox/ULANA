#include "engines/miniaudio_mic.hpp"

#include <miniaudio.h>

#include <atomic>
#include <cmath>
#include <mutex>

#include "core/audio/audio_buffer.hpp"
#include "core/log/log.hpp"

namespace ulana::engines {

struct MiniaudioMic::Impl {
  ma_context context{};
  bool context_ok = false;
  ma_device device{};
  std::atomic<bool> open{false};  // read by miniaudio's notification thread
  std::atomic<SpscRing<float>*> ring{nullptr};
  std::atomic<float> level{-100.0f};
  std::string name;
  std::mutex handler_mutex;
  std::function<void()> lost;

  static void data_cb(ma_device* d, void*, const void* in, ma_uint32 frames) {
    auto* self = static_cast<Impl*>(d->pUserData);
    const auto* s = static_cast<const float*>(in);
    if (!s) return;
    if (SpscRing<float>* r = self->ring.load(std::memory_order_acquire)) r->push_n(s, frames);
    double sum = 0;
    for (ma_uint32 i = 0; i < frames; ++i) sum += static_cast<double>(s[i]) * s[i];
    const double rms = frames ? std::sqrt(sum / frames) : 0.0;
    self->level.store(rms <= 1e-10 ? -100.0f : static_cast<float>(20.0 * std::log10(rms)), std::memory_order_relaxed);
  }
  static void notify_cb(const ma_device_notification* n) {
    auto* self = static_cast<Impl*>(n->pDevice->pUserData);
    if (n->type == ma_device_notification_type_stopped && self->open) {
      std::function<void()> h;
      {
        std::lock_guard lock(self->handler_mutex);
        h = self->lost;
      }
      if (h) h();
    }
  }
};

MiniaudioMic::MiniaudioMic() : impl_(std::make_unique<Impl>()) {
  impl_->context_ok = ma_context_init(nullptr, 0, nullptr, &impl_->context) == MA_SUCCESS;
}

MiniaudioMic::~MiniaudioMic() {
  close();
  if (impl_->context_ok) ma_context_uninit(&impl_->context);
}

std::vector<AudioDeviceInfo> MiniaudioMic::devices() {
  std::vector<AudioDeviceInfo> out;
  if (!impl_->context_ok) return out;
  ma_device_info* capture = nullptr;
  ma_uint32 count = 0;
  if (ma_context_get_devices(&impl_->context, nullptr, nullptr, &capture, &count) != MA_SUCCESS) return out;
  for (ma_uint32 i = 0; i < count; ++i) out.push_back({capture[i].name, capture[i].isDefault != 0});
  return out;
}

Expected<void, AudioError> MiniaudioMic::open(const std::string& device_name, SpscRing<float>& ring) {
  close();
  if (!impl_->context_ok) return unexpected(AudioError{AudioError::Code::Internal, "no audio system"});
  ma_device_config cfg = ma_device_config_init(ma_device_type_capture);
  cfg.capture.format = ma_format_f32;
  cfg.capture.channels = 1;
  cfg.sampleRate = kMicSampleRate;  // whisper.cpp wants 16 kHz mono: miniaudio converts
  cfg.dataCallback = &Impl::data_cb;
  cfg.notificationCallback = &Impl::notify_cb;
  // ULANA follows device changes itself, on the UI thread (VoiceSystem::check_devices): miniaudio's
  // own rerouting rebuilt the device on its thread while ULANA reopened it (a crash).
  cfg.wasapi.noAutoStreamRouting = MA_TRUE;
  cfg.pUserData = impl_.get();
  ma_device_id id{};
  if (!device_name.empty()) {
    ma_device_info* capture = nullptr;
    ma_uint32 count = 0;
    bool found = false;
    if (ma_context_get_devices(&impl_->context, nullptr, nullptr, &capture, &count) == MA_SUCCESS) {
      for (ma_uint32 i = 0; i < count; ++i) {
        if (device_name == capture[i].name) {
          id = capture[i].id;
          found = true;
          break;
        }
      }
    }
    if (!found) return unexpected(AudioError{AudioError::Code::NoDevice, "microphone '" + device_name + "' not found"});
    cfg.capture.pDeviceID = &id;
  }
  impl_->ring.store(&ring, std::memory_order_release);
  ma_result r = ma_device_init(&impl_->context, &cfg, &impl_->device);
  if (r == MA_SUCCESS) {
    r = ma_device_start(&impl_->device);
    if (r != MA_SUCCESS) ma_device_uninit(&impl_->device);
  }
  if (r != MA_SUCCESS) {
    impl_->ring.store(nullptr);
    // Windows privacy settings ("let apps access your microphone" off) surface as access denied.
    if (r == MA_ACCESS_DENIED) return unexpected(AudioError{AudioError::Code::PermissionDenied, "access denied"});
    if (devices().empty()) {
      return unexpected(AudioError{AudioError::Code::NoDevice, "no microphone found"});
    }
    return unexpected(AudioError{AudioError::Code::NoDevice, std::string("microphone error: ") + ma_result_description(r)});
  }
  impl_->open = true;
  impl_->name = impl_->device.capture.name;
  log::info("stt", "microphone opened: {}", impl_->name);
  return {};
}

void MiniaudioMic::close() {
  if (!impl_->open) return;
  impl_->open = false;
  ma_device_uninit(&impl_->device);
  impl_->ring.store(nullptr);
  impl_->level.store(-100.0f);
}

bool MiniaudioMic::is_open() const { return impl_->open; }
std::string MiniaudioMic::device_name() const { return impl_->name; }
float MiniaudioMic::level_db() const { return impl_->level.load(std::memory_order_relaxed); }

void MiniaudioMic::set_device_lost_handler(std::function<void()> handler) {
  std::lock_guard lock(impl_->handler_mutex);
  impl_->lost = std::move(handler);
}

}  // namespace ulana::engines
