// IAudioOutput and IMicCapture: sound devices. Real:
// miniaudio in src/engines; fakes in core/audio/fake_audio.hpp. Devices are named by their display
// name (no backend id stored), "" = the system default.
#pragma once

#include <atomic>
#include <functional>
#include <string>
#include <vector>

#include "core/expected.hpp"
#include "core/util/spsc_ring.hpp"

namespace ulana {

struct AudioDeviceInfo {
  std::string name;
  bool is_default = false;
};

struct AudioError {
  enum class Code { NoDevice, PermissionDenied, Internal };
  Code code = Code::Internal;
  std::string detail;
};

// Called on the audio thread: fill `frames` interleaved stereo frames at `sample_rate`. Must not
// lock, allocate or do I/O.
class IRenderSource {
 public:
  virtual ~IRenderSource() = default;
  virtual void render(float* stereo, int frames, int sample_rate) = 0;
};

class IAudioOutput {
 public:
  virtual ~IAudioOutput() = default;
  virtual std::vector<AudioDeviceInfo> devices() = 0;
  virtual Expected<void, AudioError> open(const std::string& device_name, IRenderSource& source) = 0;
  virtual void close() = 0;
  virtual bool is_open() const = 0;
  virtual int sample_rate() const = 0;
  virtual std::string device_name() const = 0;  // the device actually open
  // Called (from any thread) when the open device disappears.
  virtual void set_device_lost_handler(std::function<void()> handler) = 0;
};

class IMicCapture {
 public:
  virtual ~IMicCapture() = default;
  virtual std::vector<AudioDeviceInfo> devices() = 0;
  // Captures 16 kHz mono float samples into `ring` (from the capture thread).
  virtual Expected<void, AudioError> open(const std::string& device_name, SpscRing<float>& ring) = 0;
  virtual void close() = 0;
  virtual bool is_open() const = 0;
  virtual std::string device_name() const = 0;
  // RMS of the last 20 ms in dBFS (-100 when silent or closed).
  virtual float level_db() const = 0;
  virtual void set_device_lost_handler(std::function<void()> handler) = 0;
};

}  // namespace ulana
