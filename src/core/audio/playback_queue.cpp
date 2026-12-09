#include "core/audio/playback_queue.hpp"

#include <algorithm>

#include "core/log/log.hpp"
#include "core/text.hpp"

namespace ulana {

namespace {
bool terminal(LineState s) { return s == LineState::Finished || s == LineState::Dropped || s == LineState::Failed; }
}  // namespace

PlaybackQueue::PlaybackQueue(const IClock& clock, Mixer& mixer, ILineSynthesizer& synth, Hooks hooks)
    : clock_(clock), mixer_(mixer), synth_(synth), hooks_(std::move(hooks)) {}

// The owner closes the output device first: the mixer must no longer read the buffers freed here.
PlaybackQueue::~PlaybackQueue() {
  *alive_ = false;
  for (auto& it : items_) {
    if (it.state == LineState::Synthesizing) synth_.cancel(it.ticket);
  }
}

PlaybackQueue::Item* PlaybackQueue::find(std::uint64_t id) {
  for (auto& it : items_) {
    if (it.line.id == id) return &it;
  }
  return nullptr;
}

std::optional<LineState> PlaybackQueue::state(std::uint64_t id) const {
  for (const auto& it : items_) {
    if (it.line.id == id) return it.state;
  }
  return std::nullopt;
}

bool PlaybackQueue::speaking() const {
  return std::any_of(items_.begin(), items_.end(), [](const Item& i) { return i.state == LineState::Playing; });
}

std::vector<std::uint64_t> PlaybackQueue::waiting_design() const {
  std::vector<std::uint64_t> out;
  for (const auto& it : items_) {
    if (it.state == LineState::Queued && it.line.waiting_for_design) out.push_back(it.line.id);
  }
  return out;
}

std::uint64_t PlaybackQueue::enqueue(VoiceLine line) {
  line.id = next_id_++;
  const auto id = line.id;
  items_.push_back(Item{std::move(line)});
  start_synthesis();
  return id;
}

void PlaybackQueue::start_synthesis() {
  // At most one line synthesising, and at most one finished line waiting to play (prefetch 1).
  int ready = 0;
  for (const auto& it : items_) {
    if (it.state == LineState::Synthesizing) return;
    if (it.state == LineState::Ready) ++ready;
  }
  if (ready > 0) return;
  for (auto& it : items_) {
    if (terminal(it.state) || it.state == LineState::Playing) continue;
    if (it.state != LineState::Queued || it.line.waiting_for_design) return;  // keep the speaking order
    it.state = LineState::Synthesizing;
    SynthRequest req{it.line.id, it.line.text, it.line.voice, output_rate_, post_};
    const std::uint64_t id = it.line.id;
    std::weak_ptr<bool> alive = alive_;
    it.ticket = synth_.synthesize(std::move(req), [this, alive, id](SynthOutcome o) {
      if (auto a = alive.lock(); a && *a) on_synth(id, std::move(o));
    });
    return;
  }
}

void PlaybackQueue::on_synth(std::uint64_t id, SynthOutcome o) {
  Item* it = find(id);
  if (!it || it->state != LineState::Synthesizing) return;  // dropped meanwhile
  if (o.error) {
    if (o.error->code == TtsError::Code::Cancelled) {
      it->state = LineState::Dropped;
    } else {
      std::optional<VoiceRef> fallback = hooks_.default_voice ? hooks_.default_voice(it->line) : std::nullopt;
      if (!it->retried && fallback && fallback->path != it->line.voice.path) {
        // If the chosen voice fails, retry once with the default voice.
        const std::string msg = "Voice '" + it->line.voice.name + "' could not be used (" +
                                std::string(tts_error_name(o.error->code)) + "); using the default voice.";
        log::warn("tts", "{} {}", msg, o.error->detail);
        if (hooks_.notify) hooks_.notify(msg);
        it->line.voice = *fallback;
        it->retried = true;
        it->state = LineState::Queued;
      } else {
        it->state = LineState::Failed;
        const std::string reason = std::string(tts_error_name(o.error->code)) + (o.error->detail.empty() ? "" : ": " + o.error->detail);
        log::warn("tts", "line {} not spoken: {}", id, reason);
        if (hooks_.notify) hooks_.notify("A voice line could not be spoken (" + std::string(tts_error_name(o.error->code)) + ").");
        emit({LineEvent::Kind::Failed, id, clock_.now(), 0, false, reason, o.stats});
      }
    }
  } else if (!o.audio || o.audio->empty()) {
    it->state = LineState::Finished;  // nothing to say
    emit({LineEvent::Kind::Finished, id, clock_.now(), 0, false, {}, o.stats});
  } else {
    it->state = LineState::Ready;
    it->audio = std::move(o.audio);
    it->stats = o.stats;
    it->clip_at = clock_.now();
    if (const auto* ext = external_for(*it); ext && ext->clip_ready) ext->clip_ready(it->line, it->audio);
  }
  maybe_start_playback();
  start_synthesis();
  remove_done();
}

void PlaybackQueue::maybe_start_playback() {
  for (const auto& it : items_) {
    if (it.state == LineState::Playing) return;
  }
  Item* head = nullptr;
  for (auto& it : items_) {
    if (!terminal(it.state)) {
      head = &it;
      break;
    }
  }
  if (!head || head->state != LineState::Ready) return;
  if (held(*head)) return;  // its turn comes when the game resumes
  const SteadyTime now = clock_.now();
  if (next_start_ && now < *next_start_) return;
  // Lip data first: lip_ready or the preparation time, whichever comes first; never dropped.
  const ExternalPlayback* ext = external_for(*head);
  if (ext && ext->prepare.count() > 0 && !head->lip_ready && head->clip_at && now < *head->clip_at + ext->prepare) return;
  next_start_.reset();
  if (ext && ext->plays_audio) {
    // The game plays it; the turn paces on its answers, else on the duration.
    head->state = LineState::Playing;
    head->started = now;
    head->game_plays = true;
    head->heard = false;
    if (ext->starting) ext->starting(head->line, now);
    LineEvent e{LineEvent::Kind::Started, head->line.id, now, head->audio->duration_s(), false, {}, head->stats};
    e.heard_later = true;  // Heard on the game's line_started (subtitles follow the game, which may prepare lip sync)
    emit(e);
    return;
  }
  if (ext && ext->starting) ext->starting(head->line, now);
  const StereoGains g = hooks_.gains ? hooks_.gains(head->line.position) : StereoGains{};
  in_mixer_[head->line.id] = head->audio;
  if (!mixer_.play(head->line.id, head->audio->samples.data(), head->audio->samples.size(), g)) {
    in_mixer_.erase(head->line.id);
    return;  // command ring full (never in practice): retried on the next tick
  }
  head->state = LineState::Playing;
  head->started = now;
  head->heard = true;
  const std::uint64_t id = head->line.id;
  const double duration = head->audio->duration_s();
  emit({LineEvent::Kind::Started, id, now, duration, false, {}, head->stats});
  emit({LineEvent::Kind::Heard, id, now, duration, false, {}, {}});
}

void PlaybackQueue::heard_in_game(Item& it, SteadyTime now) {
  // The game starts the audio now (after its own preparation), or is taken to: the duration fallback counts from here.
  it.heard = true;
  it.started = now;
  emit({LineEvent::Kind::Heard, it.line.id, now, it.audio ? it.audio->duration_s() : 0, false, {}, {}});
}

void PlaybackQueue::handle_mixer_events() {
  for (const auto& e : mixer_.poll_events()) {
    if (e.kind != MixerEvent::Kind::Finished) continue;
    in_mixer_.erase(e.id);
    Item* it = find(e.id);
    if (!it || it->state != LineState::Playing) continue;
    it->state = LineState::Finished;
    const SteadyTime now = clock_.now();
    if (!e.interrupted) set_next_start(now, it->line.pause_after_s);
    emit({LineEvent::Kind::Finished, e.id, now, it->audio ? it->audio->duration_s() : 0, e.interrupted, {}, it->stats});
  }
}

void PlaybackQueue::remove_done() {
  items_.erase(std::remove_if(items_.begin(), items_.end(), [](const Item& i) { return terminal(i.state); }), items_.end());
}

void PlaybackQueue::finish_game_line(Item& it, bool interrupted) {
  it.state = LineState::Finished;
  it.game_plays = false;
  const SteadyTime now = clock_.now();
  if (!interrupted) set_next_start(now, it.line.pause_after_s);
  emit({LineEvent::Kind::Finished, it.line.id, now, it.audio ? it.audio->duration_s() : 0, interrupted, {}, it.stats});
}

void PlaybackQueue::game_answer(std::uint64_t id, GameAnswer a) {
  Item* it = find(id);
  if (!it) return;
  switch (a) {
    case GameAnswer::LipReady: it->lip_ready = true; break;
    case GameAnswer::Started:
      if (it->state == LineState::Playing && it->game_plays && !it->heard) heard_in_game(*it, clock_.now());
      break;
    case GameAnswer::Finished:
      if (it->state == LineState::Playing && it->game_plays) finish_game_line(*it, false);
      break;
  }
  tick();
}

void PlaybackQueue::set_next_start(SteadyTime now, double pause_after_s) {
  next_gap_ = std::chrono::milliseconds(static_cast<int>(pause_after_s * 1000));
  next_start_ = now + next_gap_;
}

const ExternalPlayback* PlaybackQueue::external_for(const Item& it) const {
  return external_ && it.line.kind != LineKind::Test ? &*external_ : nullptr;
}

bool PlaybackQueue::held(const Item& it) const { return paused_at_ && it.line.kind != LineKind::Test; }

void PlaybackQueue::set_game_paused(bool paused) {
  if (paused == paused_at_.has_value()) return;
  const SteadyTime now = clock_.now();
  if (paused) {
    paused_at_ = now;
    log::info("audio", "game paused: voice lines held");
    for (auto& it : items_)
      if (it.state == LineState::Playing && !it.game_plays && held(it)) mixer_.pause(it.line.id);
    return;
  }
  const SteadyTime since = *paused_at_;
  paused_at_.reset();
  log::info("audio", "game resumed after {} ms: voice lines go on",
            std::chrono::duration_cast<std::chrono::milliseconds>(now - since).count());
  // Every timer goes on from where it stopped: the time it had counted before the pause is kept, the paused span is
  // not counted (a time set during the pause counts from now). A test line was never held.
  const auto go_on = [&](SteadyTime t) { return now - std::max(SteadyTime::duration::zero(), since - t); };
  for (auto& it : items_) {
    if (it.line.kind == LineKind::Test) continue;
    if (it.state == LineState::Playing) {
      it.started = go_on(it.started);
      if (!it.game_plays) mixer_.resume(it.line.id);
    }
    if (it.clip_at) it.clip_at = go_on(*it.clip_at);
  }
  // The pause between two lines: what was left of it when the game paused (never more than the pause itself).
  if (next_start_) {
    const auto left = std::clamp(std::chrono::duration_cast<std::chrono::milliseconds>(*next_start_ - since),
                                 std::chrono::milliseconds{0}, next_gap_);
    next_start_ = now + left;
  }
  tick();
}

void PlaybackQueue::tick() {
  // A line the game plays without answering ends after its duration (fallback), counted from the
  // game's line_started, else from the start grace. Neither counts while the game is paused.
  if (external_ && !paused_at_) {
    const SteadyTime now = clock_.now();
    for (auto& it : items_)
      if (it.state == LineState::Playing && it.game_plays && !it.heard &&
          now >= it.started + std::chrono::milliseconds(static_cast<int>(external_->start_grace_s * 1000)))
        heard_in_game(it, now);  // no line_started: shown anyway
    for (auto& it : items_)
      if (it.state == LineState::Playing && it.game_plays && it.heard && it.audio &&
          now >= it.started + std::chrono::milliseconds(static_cast<int>((it.audio->duration_s() + external_->fallback_grace_s) * 1000)))
        finish_game_line(it, false);
  }
  handle_mixer_events();
  maybe_start_playback();
  start_synthesis();
  remove_done();
}

std::optional<SteadyTime> PlaybackQueue::next_deadline() const {
  std::optional<SteadyTime> d;
  const auto consider = [&](SteadyTime t) {
    if (!d || t < *d) d = t;
  };
  for (const auto& it : items_) {
    if (held(it)) continue;  // its times stop while the game is paused (a held mixer line is polled below)
    if (it.state == LineState::Playing && it.audio) {
      if (it.game_plays && !it.heard && external_) {
        consider(it.started + std::chrono::milliseconds(static_cast<int>(external_->start_grace_s * 1000) + 5));
        continue;  // its end counts from the game's start
      }
      const double grace = it.game_plays && external_ ? external_->fallback_grace_s : 0.0;
      consider(it.started + std::chrono::milliseconds(static_cast<int>((it.audio->duration_s() + grace) * 1000) + 5));
    }
    if (const auto* ext = external_for(it); ext && it.state == LineState::Ready && it.clip_at && ext->prepare.count() > 0 && !it.lip_ready)
      consider(*it.clip_at + ext->prepare);
  }
  if (next_start_) {
    // While the game is paused, only a line that is not held (a test line) may start after it.
    const auto head = std::find_if(items_.begin(), items_.end(), [](const Item& i) { return !terminal(i.state); });
    if (!paused_at_ || (head != items_.end() && !held(*head))) consider(*next_start_);
  }
  // A stop fade (or anything already reported) is picked up quickly.
  if (!in_mixer_.empty()) consider(clock_.now() + std::chrono::milliseconds(25));
  return d;
}

void PlaybackQueue::stop_all() {
  next_start_.reset();
  // Every line is dropped before any synthesis is cancelled: a cancel may report back at once and
  // must not start the next line.
  std::vector<SynthTicket> to_cancel;
  std::vector<std::uint64_t> dropped;
  for (auto& it : items_) {
    switch (it.state) {
      case LineState::Playing:
        if (it.game_plays) {
          finish_game_line(it, true);  // the game was told stop_speech
          break;
        }
        mixer_.stop(it.line.id);
        break;  // Finished when the fade ends
      case LineState::Synthesizing: to_cancel.push_back(it.ticket); [[fallthrough]];
      case LineState::Queued:
      case LineState::Ready:
        it.state = LineState::Dropped;
        dropped.push_back(it.line.id);
        break;
      default: break;
    }
  }
  for (SynthTicket t : to_cancel) synth_.cancel(t);
  for (std::uint64_t id : dropped) emit({LineEvent::Kind::Finished, id, clock_.now(), 0, true, "stopped", {}});
  remove_done();
}

void PlaybackQueue::design_ready(const std::string& voice_name, const std::optional<VoiceRef>& voice) {
  const std::string key = fold_name(voice_name);
  for (auto& it : items_) {
    if (!it.line.waiting_for_design || fold_name(*it.line.waiting_for_design) != key) continue;
    it.line.waiting_for_design.reset();
    if (voice) {
      it.line.voice = *voice;
    } else if (auto d = hooks_.default_voice ? hooks_.default_voice(it.line) : std::nullopt) {
      it.line.voice = *d;
    } else {
      it.state = LineState::Failed;
      emit({LineEvent::Kind::Failed, it.line.id, clock_.now(), 0, false, "no voice", {}});
    }
  }
  remove_done();
  start_synthesis();
}

void PlaybackQueue::set_position(std::uint64_t line_id, std::optional<SpeakerPosition> position) {
  Item* it = find(line_id);
  if (!it) return;
  it->line.position = position;
  if (it->state == LineState::Playing && hooks_.gains) mixer_.set_gains(line_id, hooks_.gains(position));
}

void PlaybackQueue::refresh_gains() {
  if (!hooks_.gains) return;
  for (const auto& it : items_) {
    if (it.state == LineState::Playing) mixer_.set_gains(it.line.id, hooks_.gains(it.line.position));
  }
}

}  // namespace ulana
