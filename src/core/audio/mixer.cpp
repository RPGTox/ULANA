#include "core/audio/mixer.hpp"

#include <algorithm>
#include <cmath>

namespace ulana {

Mixer::Mixer() = default;

bool Mixer::play(std::uint64_t id, const float* samples, std::size_t count, StereoGains g) {
  return commands_.push({Command::Type::Play, id, samples, count, g.left, g.right});
}
bool Mixer::set_gains(std::uint64_t id, StereoGains g) { return commands_.push({Command::Type::Gains, id, nullptr, 0, g.left, g.right}); }
bool Mixer::stop(std::uint64_t id) { return commands_.push({Command::Type::Stop, id}); }
bool Mixer::stop_all() { return commands_.push({Command::Type::StopAll}); }
bool Mixer::pause(std::uint64_t id) { return commands_.push({Command::Type::Pause, id}); }
bool Mixer::resume(std::uint64_t id) { return commands_.push({Command::Type::Resume, id}); }
void Mixer::set_volume(float v) { volume_.store(std::max(0.0f, v)); }

std::vector<MixerEvent> Mixer::poll_events() {
  std::vector<MixerEvent> out;
  MixerEvent e;
  while (events_.pop(e)) out.push_back(e);
  return out;
}

void Mixer::finish(Slot& s, bool interrupted) {
  s.active = false;
  events_.push({MixerEvent::Kind::Finished, s.id, interrupted});
  playing_.fetch_sub(1, std::memory_order_acq_rel);
}

void Mixer::apply(const Command& c) {
  switch (c.type) {
    case Command::Type::Play: {
      Slot* free_slot = nullptr;
      for (auto& s : slots_) {
        if (!s.active) {
          free_slot = &s;
          break;
        }
      }
      if (!free_slot || c.count == 0 || !c.samples) {  // nothing to play: finished at once, the owner frees it
        events_.push({MixerEvent::Kind::Finished, c.id, true});
        return;
      }
      *free_slot = Slot{true, c.id, c.samples, c.count, 0, c.left, c.right, c.left, c.right, false, 0, 0, false, 1};
      playing_.fetch_add(1, std::memory_order_acq_rel);
      events_.push({MixerEvent::Kind::Started, c.id, false});
      break;
    }
    case Command::Type::Gains:
      for (auto& s : slots_) {
        if (s.active && s.id == c.id) {
          s.tl = c.left;
          s.tr = c.right;
        }
      }
      break;
    case Command::Type::Stop:
      for (auto& s : slots_) {
        if (s.active && s.id == c.id) s.stopping = true;
      }
      break;
    case Command::Type::StopAll:
      for (auto& s : slots_) {
        if (s.active) s.stopping = true;
      }
      break;
    case Command::Type::Pause:
    case Command::Type::Resume:
      for (auto& s : slots_) {
        if (s.active && s.id == c.id) s.paused = c.type == Command::Type::Pause;
      }
      break;
  }
}

void Mixer::render(float* out, int frames, int sample_rate) {
  Command c;
  while (commands_.pop(c)) apply(c);
  std::fill(out, out + static_cast<std::size_t>(frames) * 2, 0.0f);
  if (sample_rate <= 0) return;

  const float tau = std::max(1.0f, smoothing_ms_.load()) / 1000.0f;
  const float alpha = 1.0f - std::exp(-1.0f / (tau * static_cast<float>(sample_rate)));
  const int fade_frames = std::max(1, static_cast<int>(kStopFadeMs / 1000.0f * static_cast<float>(sample_rate)));
  const float volume_target = volume_.load();
  const float hold_step = 1.0f / static_cast<float>(fade_frames);  // pause / resume fade, as long as the stop fade

  for (int f = 0; f < frames; ++f) {
    volume_now_ += (volume_target - volume_now_) * alpha;
    float l = 0, r = 0;
    for (auto& s : slots_) {
      if (!s.active) continue;
      if (s.paused) {
        s.hold = std::max(0.0f, s.hold - hold_step);
        if (s.hold <= 0.0f && !s.stopping) continue;  // held: silent, its position kept
      } else if (s.hold < 1.0f) {
        s.hold = std::min(1.0f, s.hold + hold_step);
      }
      s.gl += (s.tl - s.gl) * alpha;
      s.gr += (s.tr - s.gr) * alpha;
      float fade = 1.0f;
      if (s.stopping) {
        if (s.fade_total == 0) s.fade_total = s.fade_left = fade_frames;
        fade = static_cast<float>(s.fade_left) / static_cast<float>(s.fade_total);
      }
      const float x = s.samples[s.pos] * fade * s.hold;
      l += x * s.gl;
      r += x * s.gr;
      if (s.stopping && --s.fade_left <= 0) finish(s, true);
      else if (++s.pos >= s.count) finish(s, false);
    }
    out[2 * f] = l * volume_now_;
    out[2 * f + 1] = r * volume_now_;
  }
}

}  // namespace ulana
