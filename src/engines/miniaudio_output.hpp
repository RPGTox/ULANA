// IAudioOutput over miniaudio: playback device by display name ("" =
// system default, followed when it changes), f32 stereo at the device's own rate, render callback
// into IRenderSource, device-lost notification.
#pragma once

#include <memory>

#include "core/audio/audio_output.hpp"

namespace ulana::engines {

class MiniaudioOutput final : public IAudioOutput {
 public:
  MiniaudioOutput();
  ~MiniaudioOutput() override;

  std::vector<AudioDeviceInfo> devices() override;
  Expected<void, AudioError> open(const std::string& device_name, IRenderSource& source) override;
  void close() override;
  bool is_open() const override;
  int sample_rate() const override;
  std::string device_name() const override;
  void set_device_lost_handler(std::function<void()> handler) override;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace ulana::engines
