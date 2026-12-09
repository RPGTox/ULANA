// Fake sound devices: the test pulls frames from the render source, feeds mic
// samples, and simulates a lost device.
#pragma once

#include <functional>
#include <string>
#include <vector>

#include "core/audio/audio_output.hpp"

namespace ulana {

class FakeAudioOutput final : public IAudioOutput {
 public:
  std::vector<AudioDeviceInfo> device_list{{"Speakers", true}, {"Headphones", false}};
  int rate = 48000;
  std::optional<AudioError> open_error;
  int opens = 0;

  std::vector<AudioDeviceInfo> devices() override { return device_list; }
  Expected<void, AudioError> open(const std::string& name, IRenderSource& source) override {
    ++opens;
    if (open_error) return unexpected(*open_error);
    if (!name.empty()) {
      bool found = false;
      for (const auto& d : device_list) found = found || d.name == name;
      if (!found) return unexpected(AudioError{AudioError::Code::NoDevice, "no device " + name});
    }
    source_ = &source;
    name_ = name.empty() ? std::string("Speakers") : name;
    return {};
  }
  void close() override { source_ = nullptr; }
  bool is_open() const override { return source_ != nullptr; }
  int sample_rate() const override { return rate; }
  std::string device_name() const override { return name_; }
  void set_device_lost_handler(std::function<void()> h) override { lost_ = std::move(h); }

  // Renders `frames` stereo frames (what the audio thread would do).
  std::vector<float> pull(int frames) {
    std::vector<float> out(static_cast<std::size_t>(frames) * 2, 0.0f);
    if (source_) source_->render(out.data(), frames, rate);
    return out;
  }
  void simulate_lost() {
    if (lost_) lost_();
  }

 private:
  IRenderSource* source_ = nullptr;
  std::string name_;
  std::function<void()> lost_;
};

class FakeMic final : public IMicCapture {
 public:
  std::vector<AudioDeviceInfo> device_list{{"Microphone", true}};
  std::optional<AudioError> open_error;
  float level = -100.0f;

  std::vector<AudioDeviceInfo> devices() override { return device_list; }
  Expected<void, AudioError> open(const std::string& name, SpscRing<float>& ring) override {
    if (open_error) return unexpected(*open_error);
    ring_ = &ring;
    name_ = name.empty() ? std::string("Microphone") : name;
    return {};
  }
  void close() override { ring_ = nullptr; }
  bool is_open() const override { return ring_ != nullptr; }
  std::string device_name() const override { return name_; }
  float level_db() const override { return level; }
  void set_device_lost_handler(std::function<void()> h) override { lost_ = std::move(h); }

  // Pushes samples as the capture thread would. Returns how many fit.
  std::size_t feed(const std::vector<float>& samples) { return ring_ ? ring_->push_n(samples.data(), samples.size()) : 0; }
  void simulate_lost() {
    if (lost_) lost_();
  }

 private:
  SpscRing<float>* ring_ = nullptr;
  std::string name_;
  std::function<void()> lost_;
};

}  // namespace ulana
