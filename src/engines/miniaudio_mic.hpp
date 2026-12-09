// IMicCapture over miniaudio: capture device by display name ("" = system
// default), 16 kHz mono float (miniaudio converts), samples pushed into the session's lock-free
// ring from the capture thread, live input level, access denied told apart (privacy settings).
#pragma once

#include <memory>

#include "core/audio/audio_output.hpp"

namespace ulana::engines {

class MiniaudioMic final : public IMicCapture {
 public:
  MiniaudioMic();
  ~MiniaudioMic() override;

  std::vector<AudioDeviceInfo> devices() override;
  Expected<void, AudioError> open(const std::string& device_name, SpscRing<float>& ring) override;
  void close() override;
  bool is_open() const override;
  std::string device_name() const override;
  float level_db() const override;
  void set_device_lost_handler(std::function<void()> handler) override;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace ulana::engines
