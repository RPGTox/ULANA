// VoiceSystem: owns the voice and audio services of the client and wires
// them to the settings, the active game and the audio devices. OS-free; the engines and devices
// are injected (VoicePlatform), so the whole system runs in tests with fakes.
//   - TtsService (engine on its worker), PlaybackQueue + Mixer (playback), VoiceLibrary, ModelCatalog
//   - testers' operations (voice tester, pre-clone, rescan, clear cache)
#pragma once

#include <atomic>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/app/messages.hpp"
#include "core/lipsync/lipsync_service.hpp"
#include "core/audio/audio_output.hpp"
#include "core/audio/mixer.hpp"
#include "core/audio/panning_spatializer.hpp"
#include "core/audio/playback_queue.hpp"
#include "core/clock.hpp"
#include "core/config/settings_store.hpp"
#include "core/games/profile.hpp"
#include "core/notify/notification_center.hpp"
#include "core/paths.hpp"
#include "core/platform/services.hpp"
#include "core/stt/mic_session.hpp"
#include "core/stt/stt_service.hpp"
#include "core/tts/language_plan.hpp"
#include "core/tts/model_catalog.hpp"
#include "core/tts/tts_service.hpp"
#include "core/tts/voice_design_service.hpp"
#include "core/tts/voice_resolver.hpp"
#include "core/tts/voice_library.hpp"

namespace ulana {

class IVoiceDesigner;
class IStt;

// Engines and devices given by the platform entry point (real ones in src/engines).
struct VoicePlatform {
  TtsService::Factory tts_factory;
  std::function<std::unique_ptr<IVoiceDesigner>(std::string_view designer_id)> designer_factory;
  std::function<std::unique_ptr<IStt>()> stt_factory;
  IAudioOutput* output = nullptr;
  IMicCapture* mic = nullptr;
  IThreadControl* threads = nullptr;
  PostToUi post;
  unsigned hardware_threads = 8;
  // The phoneme aligner (<root>/aligner); null = no phoneme timings (tests use a fake).
  std::function<std::unique_ptr<lipsync::IPhonemeAligner>(IFileSystem& fs, const std::filesystem::path& aligner_root)>
      aligner_factory;
};

class VoiceSystem {
 public:
  struct Context {
    IFileSystem& fs;
    const IClock& clock;
    const Root& root;
    std::function<SettingsStore&()> game;     // active game's settings
    std::function<SettingsStore&()> client;   // app.ini
    std::function<const GameProfile&()> profile;
    std::function<std::string()> game_id;
    std::function<bool()> game_present;       // a target window is attached, or a game mod connected
    std::function<void(Severity, std::string)> notify;
    std::function<void()> changed;            // state the views show changed (redraw)
    std::function<void(const std::string&)> player_line;  // a recognised line
    std::function<void()> open_mic_privacy;   // the system's microphone privacy page
    std::function<bool()> mic_privacy_blocked;  // the system's privacy settings deny the microphone
    std::function<void(bool)> mic_available_changed;  // tray "Mic on/off" availability
  };

  VoiceSystem(Context ctx, VoicePlatform& platform);
  ~VoiceSystem();

  void start();
  void on_game_switched();
  void on_setting_changed(std::string_view id);
  void tick();
  // Every 2 s: follows device changes: back to the chosen or system
  // default output when it reappears, and reopens a lost microphone when one is connected again.
  void check_devices();
  // The input method in use: TypeOnly when "Speech input" (stt_enabled) is off.
  InputMode input_mode() const;
  std::optional<SteadyTime> next_deadline() const;

  // --- state for the views ---
  const EngineState& engine_state() const { return tts_->state(); }
  std::string engine_label() const;
  std::string status_text() const;  // overlay status ("Voices loading...", "Preparing X's voice...")
  const VoiceLibrary& library() const { return library_; }
  const ModelCatalog& models() const { return catalog_; }
  std::vector<std::string> output_devices() const;
  const std::string& output_device_in_use() const { return output_name_; }
  bool speaking() const { return queue_ && queue_->speaking(); }

  // --- microphone ---
  // Framework keys: Talk drives the microphone; Speak during push-to-talk cancels it.
  void on_hotkey(const std::string& action, bool down);
  void set_textbox_open(bool open);
  void on_target_foreground(bool foreground);  // push-to-talk stops when the game leaves the front
  // A game window was attached or left, or a game mod connected or left: with automatic voice threads, the
  // engine is reloaded with the count for the new state once no line is queued.
  void on_game_presence_changed();
  void cancel_listening();                     // tray off, target lost, engine request
  void set_mic_enabled(bool enabled);           // tray toggle (app.ini mic_enabled)
  bool mic_enabled() const;
  bool voice_output() const;  // "Voice output" (tts_enabled): off = lines are text only
  bool mic_available() const { return mic_open_; }
  bool mic_blocked() const { return mic_blocked_; }  // privacy settings refuse access
  MicIndicator mic_indicator() const;
  float mic_level_db() const;
  double mic_threshold_db() const;
  const MicSession& mic_session() const { return mic_; }
  std::vector<std::string> mic_devices() const;
  void open_mic_privacy() { if (ctx_.open_mic_privacy) ctx_.open_mic_privacy(); }
  // Mic tester "Hold to talk" button (push-to-talk without the hotkey).
  void tester_hold(bool down);
  struct Heard {
    std::string text;
    double duration_s = 0, recognize_ms = 0;
    std::filesystem::path saved;
  };
  const std::vector<Heard>& heard() const { return heard_; }
  bool stt_loaded() const { return stt_ && stt_->loaded(); }
  // "Voice my own lines": speaks a player line with the player character's voice (the player_voice setting,
  // else chosen from `player` like an NPC's). Returns the queue ids of its parts (empty: not voiced: the
  // setting is off, or no voice or no output).
  std::vector<std::uint64_t> speak_player_line(CharacterVoiceFacts player, const std::string& text);
  SttService& stt() { return *stt_; }

  // --- voice tester (TTS tab) ---
  struct TestResult {
    bool pending = false;
    std::string voice, engine, language, error;
    double prepare_ms = 0, synth_ms = 0, audio_s = 0;
    bool prepared_now = false, from_disk = false;
  };
  // Speaks `text` with `voice` (long text is split and queued back to back).
  void play_test(const VoiceRef& voice, const std::string& text, std::optional<SpeakerPosition> position = std::nullopt);
  void stop();
  const TestResult& last_test() const { return test_; }
  // Spatial tester: moves the voice of the test lines (playing or queued).
  void set_test_position(std::optional<SpeakerPosition> position);
  StereoGains gains_for(const std::optional<SpeakerPosition>& position) const;
  SpatialSettings spatial_settings() const;

  struct Progress {
    bool running = false;
    int done = 0, total = 0;
    std::string result;  // last finished job, for the UI
  };
  void preclone_all();
  void cancel_preclone();
  const Progress& preclone_progress() const { return preclone_; }
  void rescan_voices();
  // Models were installed or removed (model jobs): reload the speaking engine and speech recognition.
  void rescan_models();
  void clear_voice_cache();

  // --- voice choice and design ---
  ResolverSettings resolver_settings() const;
  VoiceChoice choose(const CharacterVoiceFacts& facts) const;
  // Speaks `text` as a character: voice chosen by the voice choice order; a named voice without a clip is designed
  // first and the line waits for it ("Preparing <name>'s voice...").
  VoiceChoice speak_as(const CharacterVoiceFacts& facts, const std::string& text,
                       std::optional<SpeakerPosition> position = std::nullopt);
  // A conversation line (no tester state). The queue ids of its parts, in order; empty when no
  // voice can say it. Their events go to the line listener.
  std::vector<std::uint64_t> speak_line(const CharacterVoiceFacts& facts, const std::string& text,
                                        std::optional<SpeakerPosition> position = std::nullopt);
  void set_line_listener(std::function<void(const LineEvent&)> f) { line_listener_ = std::move(f); }
  // Starts the design of `voice_name` (no line); `done(ok)` on the UI thread.
  void design(const std::string& voice_name, const CharacterVoiceFacts& facts, DesignKind kind,
              std::function<void(const DesignOutcome&)> done = nullptr, std::optional<BlendSpec> blend = std::nullopt);
  bool designing(const std::string& voice_name) const;
  // Regenerate (TTS tab).
  void regenerate(const std::string& voice_name);
  bool has_candidate(const std::string& voice_name) const;
  void play_candidate(const std::string& voice_name, const std::string& text);
  void keep_candidate(const std::string& voice_name);
  void discard_candidate(const std::string& voice_name);
  // Pre-generate missing voices: voice names known to the client without a clip.
  std::vector<std::string> missing_voice_names() const;
  void pregenerate_missing();
  const Progress& pregenerate_progress() const { return pregen_; }
  void remember_voice_name(const std::string& name);  // tester names count as known
  // Blend editor: listen to a blend before saving it, or save it under a voice name.
  void preview_blend(const BlendSpec& blend, const std::string& text);
  void save_blend(const std::string& voice_name, const BlendSpec& blend);
  const std::vector<KokoroPreset>& kokoro_presets() const { return design_->presets(); }
  const std::string& design_message() const { return design_message_; }
  VoiceDesignService& designer() { return *design_; }

  // Default voice for a gender, from the settings; nullopt when no such clip.
  std::optional<VoiceRef> default_voice(Gender gender) const;

  PlaybackQueue& queue() { return *queue_; }
  // A game mod takes the clips: one clip per line (no split into chunks).
  void set_whole_lines(bool on) { whole_lines_ = on; }
  Mixer& mixer() { return mixer_; }
  TtsService& tts() { return *tts_; }
  // Phoneme timings (.ulana.ls), shared by the game output and the voice tester; made on first use.
  // Null when the platform has no aligner.
  lipsync::LipsyncService* lipsync();

 private:
  VoiceFolders folders() const;
  void reload_engine();
  void open_output();
  void apply_volume();
  PostProcessSettings post_settings() const;
  void on_line_event(const LineEvent& e);
  void delete_tree(const std::filesystem::path& dir);
  void configure_mic();
  void open_mic();
  void close_mic();
  void handle_mic_output(MicSession::Output o);
  void play_no_input_sound();
  std::filesystem::path designed_dir() const;
  DesignJobRequest design_request(const std::string& voice_name, const CharacterVoiceFacts& facts, DesignKind kind) const;

  Context ctx_;
  VoicePlatform& platform_;
  ModelCatalog catalog_;
  VoiceLibrary library_;
  Mixer mixer_;
  PanningSpatializer spatializer_;
  std::unique_ptr<TtsService> tts_;
  std::unique_ptr<VoiceDesignService> design_;
  std::vector<std::string> known_names_;
  Progress pregen_;
  std::string design_message_;
  std::unique_ptr<PlaybackQueue> queue_;
  std::unique_ptr<lipsync::LipsyncService> lipsync_;
  bool whole_lines_ = false;
  std::string output_name_;
  std::optional<SteadyTime> device_check_due_;
  std::string output_tried_, mic_tried_;  // last device switched to: never retried in a loop
  std::atomic<bool> output_lost_posted_{false};
  std::atomic<bool> mic_lost_posted_{false};
  std::optional<SteadyTime> reload_due_;
  int engine_threads_ = 0;            // threads the speaking engine was last loaded with (0: not loaded)
  bool presence_check_ = false;       // the game came or went: the thread count is checked when the queue is idle
  LanguagePlan plan_;
  TestResult test_;
  std::vector<std::uint64_t> test_lines_;
  std::function<void(const LineEvent&)> line_listener_;
  Progress preclone_;
  SynthTicket preclone_ticket_ = 0;
  std::string last_failure_;
  bool models_missing_told_ = false;  // the plan already said the voices are missing (one notice)
  std::string last_line_notice_;      // a line failure is told once until voices work again
  // Microphone.
  SpscRing<float> mic_ring_{kMicSampleRate * 10};
  MicSession mic_;
  std::unique_ptr<SttService> stt_;
  SttService::Ticket stt_ticket_ = 0;
  bool mic_open_ = false;
  bool mic_blocked_ = false;
  std::string mic_name_;
  std::vector<Heard> heard_;
  std::vector<float> beep_;  // "no mic input" sound at the output rate
  std::uint64_t beep_id_ = 1ull << 62;
  // The voice design model of the chosen designer is installed; "no voice" noticed this session / game.
  bool designer_ready() const;
  void notice_no_voice(const std::string& who);
  bool no_voice_noticed_ = false;
};

}  // namespace ulana
