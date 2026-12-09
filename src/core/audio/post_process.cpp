#include "core/audio/post_process.hpp"

#include <algorithm>
#include <cmath>

namespace ulana {

namespace {
double to_linear(double db) { return std::pow(10.0, db / 20.0); }
double to_db(double lin) { return lin <= 1e-10 ? -100.0 : 20.0 * std::log10(lin); }
}  // namespace

double rms_db(const AudioBuffer& a, std::size_t from, std::size_t to) {
  to = std::min(to, a.samples.size());
  if (from >= to) return -100.0;
  double sum = 0;
  for (std::size_t i = from; i < to; ++i) sum += static_cast<double>(a.samples[i]) * a.samples[i];
  return to_db(std::sqrt(sum / static_cast<double>(to - from)));
}

PostProcessResult post_process(const AudioBuffer& in, const PostProcessSettings& s) {
  PostProcessResult r;
  r.audio.sample_rate = in.sample_rate;
  if (in.samples.empty() || in.sample_rate <= 0) return r;

  // 1. Speech frames: 10 ms frames whose peak is above the threshold.
  const std::size_t frame = std::max<std::size_t>(1, static_cast<std::size_t>(in.sample_rate / 100));
  const std::size_t n = in.samples.size();
  const std::size_t frames = (n + frame - 1) / frame;
  const double threshold = to_linear(s.trim_threshold_db);
  std::vector<bool> speech(frames, false);
  for (std::size_t f = 0; f < frames; ++f) {
    float peak = 0;
    for (std::size_t i = f * frame; i < std::min(n, (f + 1) * frame); ++i) peak = std::max(peak, std::abs(in.samples[i]));
    speech[f] = peak > threshold;
  }
  const auto first = std::find(speech.begin(), speech.end(), true);
  if (first == speech.end()) return r;  // no speech: the line is skipped
  const std::size_t first_f = static_cast<std::size_t>(first - speech.begin());
  const std::size_t last_f = frames - 1 - static_cast<std::size_t>(std::find(speech.rbegin(), speech.rend(), true) - speech.rbegin());

  // 2. Cut points. The lead-in comes from the original audio, padded with silence when the speech
  //    starts earlier than the lead-in (Qwen3-TTS starts ~23 ms late: nothing is ever cut).
  const std::size_t speech_start = first_f * frame;
  const std::size_t speech_end = std::min(n, (last_f + 1) * frame);
  const auto lead = static_cast<std::size_t>(s.lead_in_s * in.sample_rate);
  const auto tail = static_cast<std::size_t>(s.tail_s * in.sample_rate);
  const std::size_t from = speech_start > lead ? speech_start - lead : 0;
  const std::size_t pad = lead > speech_start ? lead - speech_start : 0;
  const std::size_t to = std::min(n, speech_end + tail);

  // 3. Loudness of the speech frames only (pauses do not lower the measured level).
  double sum = 0;
  std::size_t count = 0;
  for (std::size_t f = first_f; f <= last_f; ++f) {
    if (!speech[f]) continue;
    for (std::size_t i = f * frame; i < std::min(n, (f + 1) * frame); ++i) {
      sum += static_cast<double>(in.samples[i]) * in.samples[i];
      ++count;
    }
  }
  r.speech_rms_db = to_db(std::sqrt(sum / static_cast<double>(std::max<std::size_t>(count, 1))));
  r.gain_db = std::min(s.target_rms_db - r.speech_rms_db, s.max_gain_db);
  const double gain = to_linear(r.gain_db);

  // 4. Copy with gain and the soft limiter: identity below the knee, tanh above it (never > 1).
  const double knee = to_linear(s.limiter_knee_db);
  r.audio.samples.assign(pad, 0.0f);
  r.audio.samples.reserve(pad + (to - from));
  for (std::size_t i = from; i < to; ++i) {
    double x = in.samples[i] * gain;
    const double ax = std::abs(x);
    if (ax > knee) x = std::copysign(knee + (1.0 - knee) * std::tanh((ax - knee) / (1.0 - knee)), x);
    r.audio.samples.push_back(static_cast<float>(x));
  }

  // 5. Short fades so the cut points never click.
  const auto fade = std::min(r.audio.samples.size() / 2, static_cast<std::size_t>(s.fade_ms / 1000.0 * in.sample_rate));
  for (std::size_t i = 0; i < fade; ++i) {
    const float k = static_cast<float>(i) / static_cast<float>(fade);
    r.audio.samples[i] *= k;
    r.audio.samples[r.audio.samples.size() - 1 - i] *= k;
  }
  return r;
}

}  // namespace ulana
