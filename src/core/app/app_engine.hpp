// AppEngine: the conversation engine inside the app. Owns the engine
// thread and, per active game, the stack the conversation works with (prompt parts, characters
// list, lore, memories, summarizer). Wiring:
//   - typed and recognised lines -> player_line requests (replaces the old NotifyTextSink)
//   - speak_line -> VoiceSystem::speak_line; queue line events -> line_event requests
//   - stop_speech -> VoiceSystem::stop; listen cancel -> VoiceSystem::cancel_listening
//   - status, subtitles, history -> the overlay state the App draws
// Sinks run on the engine thread and post to the UI thread; everything here is UI-thread only.
// Settings are read on the UI thread and handed to the engine thread as a snapshot.
#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/app/messages.hpp"
#include "core/app/voice_system.hpp"
#include "core/audio/speaker_positions.hpp"
#include "core/config/secret_store.hpp"
#include "core/config/settings_store.hpp"
#include "core/engine/conversation.hpp"
#include "core/engine/engine.hpp"
#include "core/input/keyboard.hpp"
#include "core/llm/llm_client.hpp"
#include "core/paths.hpp"
#include "core/util/worker.hpp"

namespace ulana {

// The settings of the active game as the conversation reads them.
// Actions of a game: built-ins (games/generic/actions), the profile's, the user's; each action's
// prompt becomes the default of its editable part action_<identifier>.
std::vector<engine::Action> load_game_actions(IFileSystem& fs, const Root& root, const std::string& profile_id,
                                              prompts::PromptParts& parts);

engine::ConversationSettings conversation_settings(const SettingsStore& game, const GameProfile& profile,
                                                   const SecretStore* secrets);

class AppEngine final : public ITextSink {
 public:
  struct Context {
    IFileSystem& fs;
    const IClock& clock;
    const Root& root;
    llm::ILlmClient& llm;
    std::function<SettingsStore&()> game;
    std::function<const GameProfile&()> profile;
    std::function<std::string()> game_id;
    const SecretStore* secrets = nullptr;
    VoiceSystem* voice = nullptr;  // null: text only (lines count as heard at once)
    PostToUi post;
    IThreadControl* threads = nullptr;
    std::function<void(Severity, std::string)> notify;
    std::function<void()> changed;  // overlay / panel state changed
    // The engine's commands for the game and every ack, on the UI thread (GameLink turns them into messages).
    std::function<void(const engine::GameCommand&)> to_game;
    std::function<void(const engine::Ack&)> on_ack;
    const SpeakerPositions* positions = nullptr;  // Where the game says each character is (null: none)
    engine::Engine::Threading threading = engine::Engine::Threading::OwnThread;
  };

  // What the overlay shows of the conversation.
  struct OverlayState {
    std::optional<std::string> subtitle_speaker, subtitle_text;
    std::string status;
    std::vector<engine::HistoryEntry> history;
  };

  explicit AppEngine(Context ctx);
  ~AppEngine() override;

  void start();  // builds the stack of the active game
  void on_game_switched();
  void on_setting_changed(std::string_view id);
  // Settings read again (e.g. after an API key was saved).
  void refresh_settings() { push_settings(); }
  // What the connected game mod can do (nullopt: no mod).
  struct GameFeatures {
    bool context = false;
    nlohmann::json context_capability;  // hello.capabilities.context (null: none)
    std::vector<std::string> actions;
    std::vector<std::string> react_defaults;  // event kinds declared with react: true
  };
  void set_game_features(std::optional<GameFeatures> f) {
    game_features_ = std::move(f);
    push_settings();
  }

  // Requests from the UI (panel, hotkeys). `tell_if_ignored`: an ignored request becomes a notice.
  void post(engine::RequestBody body, bool tell_if_ignored = false);
  // A request with the game's message id (its ack becomes the game's `result`).
  void post_with_id(std::string id, engine::RequestBody body);
  // ITextSink: the text box and the microphone.
  void on_player_line(const std::string& text) override;
  // A game mod takes the audio: the player's line is voiced once the conversation accepted it (its
  // player_line), so the game gets that line's clip. Returns its queue ids (empty: not voiced;
  // its subtitle shows at once).
  std::vector<std::uint64_t> voice_player_line_for_game(std::uint64_t engine_line, const std::string& text,
                                                        const std::string& speaker);
  // The queue line is the player's own voiced line.
  bool is_player_part(std::uint64_t queue_id) const {
    const auto it = parts_.find(queue_id);
    return it != parts_.end() && it->second.player;
  }
  void on_event_text(const std::string& text) override;
  // Queue line events (VoiceSystem line listener).
  void on_voice_line_event(const LineEvent& e);
  // The game sent new positions: the voices being played move.
  void refresh_positions();
  // The engine line a queued voice line belongs to, and back.
  std::optional<std::uint64_t> engine_line_of(std::uint64_t queue_id) const {
    const auto it = parts_.find(queue_id);
    return it == parts_.end() ? std::nullopt : std::optional<std::uint64_t>(it->second.engine_line);
  }
  std::vector<std::uint64_t> queue_ids_of(std::uint64_t engine_line) const {
    std::vector<std::uint64_t> out;
    for (const auto& [q, p] : parts_)
      if (p.engine_line == engine_line) out.push_back(q);
    return out;
  }

  std::shared_ptr<const engine::EngineSnapshot> snapshot() const;
  // Names for the conversation panel's suggestions: the characters list and the world's memories.
  std::vector<std::string> known_names();
  // Participants panel: the rows of the characters list (overrides applied) and the characters met in the
  // world (memory folders).
  std::vector<characters::CharacterRow> character_rows();
  std::vector<std::string> met_names();
  const OverlayState& overlay() const { return overlay_; }
  // Tests (Manual threading): handles everything queued on the engine.
  void run_engine_until_idle();

  struct Stack;

 private:
  void build_stack();
  void drop_stack();
  void push_settings();
  void apply_game_features(engine::ConversationSettings& s) const {
    if (!game_features_) return;
    s.game_context = game_features_->context;
    s.game_actions = game_features_->actions;
    s.game_react_defaults = game_features_->react_defaults;
    s.context_filter = engine::ContextFilter::from(nlohmann::json{{"context", game_features_->context_capability}},
                                                   s.context_off_player, s.context_off_npcs, s.context_off_world);
    s.context_filter.active = true;  // a connected mod: blocks of keys it did not declare are dropped
  }
  std::optional<GameFeatures> game_features_;
  void on_ui(std::uint64_t generation, std::function<void()> f);  // engine thread -> UI thread
  void ui_speak(const engine::SpeakLine& l);
  void ui_stop();
  std::optional<SpeakerPosition> position_of(const std::string& id, const std::string& name) const;
  void send_line_event(std::uint64_t engine_line, engine::LineEventIn::Kind kind, double duration_s = 0, bool heard_later = false);
  // `voiced`: a voice line being heard (shown outside a conversation too).
  void show_player_subtitle(const std::string& text, const std::string& speaker, bool voiced);
  std::string idle_player_name() const;
  // The current player character, for their voice: the conversation's player, else the next one's, else
  // the player name setting; resolved against the characters list.
  CharacterVoiceFacts player_voice_facts() const;
  void track_player_parts(const std::vector<std::uint64_t>& ids, std::uint64_t engine_line, const std::string& text,
                          const std::string& speaker);
  bool game_takes_audio() const;

  Context ctx_;
  std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
  Worker worker_;  // summaries (outlives the stacks it runs jobs for)
  std::shared_ptr<Stack> stack_;
  std::uint64_t generation_ = 0;
  std::uint64_t next_request_ = 1;
  OverlayState overlay_;
  struct QueuedPart {
    std::uint64_t engine_line = 0;
    std::size_t index = 0, count = 1;
    std::string id, name;  // the speaker (positions are keyed by the game's id, else the name)
    bool player = false;   // the player's own line (the engine does not follow it), with its text for the subtitle
    std::string text;
  };
  std::map<std::uint64_t, QueuedPart> parts_;  // queue line id -> engine line
  std::map<std::uint64_t, bool> started_;      // engine line -> started sent
};

}  // namespace ulana
