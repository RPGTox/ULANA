#include "engines/miniaudio_output.hpp"

#include <miniaudio.h>

#include <atomic>
#include <cstring>
#include <mutex>

#include "core/log/log.hpp"

namespace ulana::engines {

struct MiniaudioOutput::Impl {
  ma_context context{};
  bool context_ok = false;
  ma_device device{};
  std::atomic<bool> device_open{false};  // read by miniaudio's notification thread
  std::atomic<IRenderSource*> source{nullptr};
  std::string name;
  int rate = 0;
  std::mutex handler_mutex;
  std::function<void()> lost;

  static void data_cb(ma_device* d, void* out, const void*, ma_uint32 frames) {
    auto* self = static_cast<Impl*>(d->pUserData);
    auto* buf = static_cast<float*>(out);
    if (IRenderSource* s = self->source.load(std::memory_order_acquire)) {
      s->render(buf, static_cast<int>(frames), static_cast<int>(d->sampleRate));
    } else {
      std::memset(buf, 0, sizeof(float) * 2 * frames);
    }
  }

  static void notify_cb(const ma_device_notification* n) {
    auto* self = static_cast<Impl*>(n->pDevice->pUserData);
    // A device that stops without us asking (unplugged, disabled) is lost.
    if (n->type == ma_device_notification_type_stopped && self->device_open) {
      std::function<void()> h;
      {
        std::lock_guard lock(self->handler_mutex);
        h = self->lost;
      }
      if (h) h();
    }
  }
};

MiniaudioOutput::MiniaudioOutput() : impl_(std::make_unique<Impl>()) {
  impl_->context_ok = ma_context_init(nullptr, 0, nullptr, &impl_->context) == MA_SUCCESS;
  if (!impl_->context_ok) log::error("audio", "miniaudio context could not be created");
}

MiniaudioOutput::~MiniaudioOutput() {
  close();
  if (impl_->context_ok) ma_context_uninit(&impl_->context);
}

std::vector<AudioDeviceInfo> MiniaudioOutput::devices() {
  std::vector<AudioDeviceInfo> out;
  if (!impl_->context_ok) return out;
  ma_device_info* playback = nullptr;
  ma_uint32 count = 0;
  if (ma_context_get_devices(&impl_->context, &playback, &count, nullptr, nullptr) != MA_SUCCESS) return out;
  for (ma_uint32 i = 0; i < count; ++i) out.push_back({playback[i].name, playback[i].isDefault != 0});
  return out;
}

Expected<void, AudioError> MiniaudioOutput::open(const std::string& device_name, IRenderSource& source) {
  close();
  if (!impl_->context_ok) return unexpected(AudioError{AudioError::Code::Internal, "no audio system"});
  ma_device_config cfg = ma_device_config_init(ma_device_type_playback);
  cfg.playback.format = ma_format_f32;
  cfg.playback.channels = 2;
  cfg.sampleRate = 0;  // the device's own rate: lines are resampled once on the TTS worker
  cfg.dataCallback = &Impl::data_cb;
  cfg.notificationCallback = &Impl::notify_cb;
  // ULANA follows device changes itself, on the UI thread (VoiceSystem::check_devices): miniaudio's
  // own rerouting rebuilt the device on its thread while ULANA reopened it (a crash).
  cfg.wasapi.noAutoStreamRouting = MA_TRUE;
  cfg.pUserData = impl_.get();
  cfg.performanceProfile = ma_performance_profile_low_latency;

  ma_device_id id{};
  if (!device_name.empty()) {
    ma_device_info* playback = nullptr;
    ma_uint32 count = 0;
    bool found = false;
    if (ma_context_get_devices(&impl_->context, &playback, &count, nullptr, nullptr) == MA_SUCCESS) {
      for (ma_uint32 i = 0; i < count; ++i) {
        if (device_name == playback[i].name) {
          id = playback[i].id;
          found = true;
          break;
        }
      }
    }
    if (!found) return unexpected(AudioError{AudioError::Code::NoDevice, "audio device '" + device_name + "' not found"});
    cfg.playback.pDeviceID = &id;
  }
  impl_->source.store(&source, std::memory_order_release);
  if (ma_device_init(&impl_->context, &cfg, &impl_->device) != MA_SUCCESS) {
    impl_->source.store(nullptr);
    return unexpected(AudioError{AudioError::Code::NoDevice, "the audio device could not be opened"});
  }
  if (ma_device_start(&impl_->device) != MA_SUCCESS) {
    ma_device_uninit(&impl_->device);
    impl_->source.store(nullptr);
    return unexpected(AudioError{AudioError::Code::NoDevice, "the audio device could not be started"});
  }
  impl_->device_open = true;
  impl_->rate = static_cast<int>(impl_->device.sampleRate);
  impl_->name = impl_->device.playback.name;
  log::info("audio", "output device: {} ({} Hz)", impl_->name, impl_->rate);
  return {};
}

void MiniaudioOutput::close() {
  if (!impl_->device_open) return;
  impl_->device_open = false;  // before uninit: the stop notification is ours, not a loss
  ma_device_uninit(&impl_->device);
  impl_->source.store(nullptr);
}

bool MiniaudioOutput::is_open() const { return impl_->device_open; }
int MiniaudioOutput::sample_rate() const { return impl_->rate; }
std::string MiniaudioOutput::device_name() const { return impl_->name; }

void MiniaudioOutput::set_device_lost_handler(std::function<void()> handler) {
  std::lock_guard lock(impl_->handler_mutex);
  impl_->lost = std::move(handler);
}

}  // namespace ulana::engines
