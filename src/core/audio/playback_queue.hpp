// PlaybackQueue:
// voice lines wait, are synthesised one at a time (the next one while the current one plays), then
// played by the Mixer with the configured pause between lines. Stop drops everything at once.
// UI thread only; the synthesizer reports back on the UI thread.
#pragma once

#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>

#include "core/audio/mixer.hpp"
#include "core/audio/spatializer.hpp"
#include "core/clock.hpp"
#include "core/tts/line_synth.hpp"

namespace ulana {

enum class LineKind { Npc, Player, Narrator, Test };

struct VoiceLine {
  std::uint64_t id = 0;            // set by enqueue
  std::string text;
  std::string speaker;
  VoiceRef voice;
  LanguageCode language = "en";
  std::optional<SpeakerPosition> position;
  double pause_after_s = 0.3;
  LineKind kind = LineKind::Test;
  std::optional<std::string> waiting_for_design;  // voice name being designed: the line waits
};

enum class LineState { Queued, Synthesizing, Ready, Playing, Finished, Dropped, Failed };

struct LineEvent {
  // Heard: the line is audible now. Right after Started when ULANA plays it; when the game plays it, on the
  // game's line_started (or after ExternalPlayback::start_grace_s without one), so subtitles follow the game.
  enum class Kind { Started, Heard, Finished, Failed };
  Kind kind = Kind::Started;
  std::uint64_t line_id = 0;
  SteadyTime at{};
  double duration_s = 0;
  bool interrupted = false;
  std::string reason;
  SynthStats stats;
  bool heard_later = false;  // Started only: the game plays the line; Heard comes when the game starts it
};

// A game mod plays the clips, or makes lip data from them.
struct ExternalPlayback {
  bool plays_audio = false;              // the game plays the clip; ULANA does not
  std::chrono::milliseconds prepare{0};  // lip sync preparation time: the start waits for lip_ready or this
  double fallback_grace_s = 1.0;         // no line_finished: the line ends after its duration plus this
  double start_grace_s = 1.0;            // no line_started: the line counts as heard this long after it was handed over
  // The clip is complete (before its turn).
  std::function<void(const VoiceLine&, const std::shared_ptr<const AudioBuffer>&)> clip_ready;
  // The line starts now (its clip is played by ULANA, or by the game).
  std::function<void(const VoiceLine&, SteadyTime start)> starting;
  // The line is over (played, stopped or dropped): its clip may go.
  std::function<void(std::uint64_t id)> done;
};

class PlaybackQueue {
 public:
  struct Hooks {
    // Voice to retry a failed line with (step 6 default); nullopt = no retry.
    std::function<std::optional<VoiceRef>(const VoiceLine&)> default_voice;
    std::function<void(const LineEvent&)> on_event;
    std::function<void(const std::string& text)> notify;  // warnings for the user
    // Gains of a position (spatializer); centered when unset.
    std::function<StereoGains(const std::optional<SpeakerPosition>&)> gains;
  };

  PlaybackQueue(const IClock& clock, Mixer& mixer, ILineSynthesizer& synth, Hooks hooks);
  ~PlaybackQueue();

  // Adds a line; returns its id. The output device rate is needed to synthesise.
  std::uint64_t enqueue(VoiceLine line);
  void set_output_rate(int rate) { output_rate_ = rate; }
  void set_post_settings(const PostProcessSettings& s) { post_ = s; }
  // Stops the current line (fade) and drops every other line and pending synthesis.
  void stop_all();
  // A design finished: lines waiting for `voice_name` get `voice` (or the default voice on failure).
  void design_ready(const std::string& voice_name, const std::optional<VoiceRef>& voice);
  // Position update of a line; smoothed by the mixer.
  void set_position(std::uint64_t line_id, std::optional<SpeakerPosition> position);
  // Re-applies the gains of every playing line (spatial settings changed).
  void refresh_gains();
  // The game mod's output (nullopt: ULANA plays, as before). Never used for test lines: they belong to no
  // conversation, the game is not told about them, so ULANA plays them itself.
  void set_external(std::optional<ExternalPlayback> e) { external_ = std::move(e); }
  bool external() const { return external_.has_value(); }
  // The game's time stopped (game_paused): no line starts, the line ULANA plays is held where it is, and the
  // timers of a line the game plays (start grace, duration fallback, lip preparation) stop; all go on from where
  // they were when it resumes. Test lines are not held (the voice tester works in a paused game).
  void set_game_paused(bool paused);
  bool game_paused() const { return paused_at_.has_value(); }
  enum class GameAnswer { LipReady, Started, Finished };
  // The game's answer about a line (its queue id).
  void game_answer(std::uint64_t id, GameAnswer a);

  // Polls the mixer, starts the next line when its pause is over, starts the next synthesis.
  void tick();
  std::optional<SteadyTime> next_deadline() const;

  bool idle() const { return items_.empty(); }
  bool speaking() const;  // a line is playing (open mic waits)
  std::size_t size() const { return items_.size(); }
  std::optional<LineState> state(std::uint64_t id) const;
  std::vector<std::uint64_t> waiting_design() const;  // lines waiting for a design

 private:
  struct Item {
    VoiceLine line;
    LineState state = LineState::Queued;
    std::shared_ptr<const AudioBuffer> audio;
    SynthTicket ticket = 0;
    bool retried = false;
    SteadyTime started{};
    SynthStats stats;
    std::optional<SteadyTime> clip_at;  // When the clip was complete (lip preparation)
    bool lip_ready = false;
    bool game_plays = false;            // Playing in the game, not in the mixer
    bool heard = false;                 // The game started it (line_started) or start_grace_s passed
  };
  Item* find(std::uint64_t id);
  void start_synthesis();
  void on_synth(std::uint64_t id, SynthOutcome outcome);
  void maybe_start_playback();
  void handle_mixer_events();
  void heard_in_game(Item& it, SteadyTime now);
  void emit(LineEvent e) {
    if (hooks_.on_event) hooks_.on_event(e);
    const bool over = e.kind == LineEvent::Kind::Finished || e.kind == LineEvent::Kind::Failed;
    if (over && external_ && external_->done) external_->done(e.line_id);
  }
  void remove_done();

  const IClock& clock_;
  Mixer& mixer_;
  ILineSynthesizer& synth_;
  Hooks hooks_;
  std::deque<Item> items_;
  // Buffers the mixer may still read (kept until it reports the line finished).
  std::map<std::uint64_t, std::shared_ptr<const AudioBuffer>> in_mixer_;
  std::uint64_t next_id_ = 1;
  int output_rate_ = 48000;
  PostProcessSettings post_;
  std::optional<SteadyTime> next_start_;  // pause after the previous line
  std::chrono::milliseconds next_gap_{0};  // its length
  std::optional<SteadyTime> paused_at_;   // the game is paused since then (set_game_paused)
  bool held(const Item& it) const;        // the game's pause holds this line
  const ExternalPlayback* external_for(const Item& it) const;  // null: ULANA alone plays this line
  void set_next_start(SteadyTime now, double pause_after_s);
  std::optional<ExternalPlayback> external_;
  void finish_game_line(Item& it, bool interrupted);
  std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
};

}  // namespace ulana
