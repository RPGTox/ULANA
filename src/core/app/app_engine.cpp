#include "core/app/app_engine.hpp"

#include <algorithm>

#include "core/characters/character_list.hpp"
#include "core/characters/lore.hpp"
#include "core/characters/matcher.hpp"
#include "core/log/log.hpp"
#include "core/memory/memory_store.hpp"
#include "core/memory/summarizer.hpp"
#include "core/text.hpp"
#include "core/tts/language.hpp"
#include "core/games/profile_paths.hpp"

namespace ulana {

namespace {
std::vector<std::string> split_keywords(std::string_view s) {
  std::vector<std::string> out;
  std::size_t start = 0;
  for (;;) {
    const std::size_t comma = s.find(',', start);
    const std::string_view k = trim(s.substr(start, comma == std::string_view::npos ? std::string_view::npos : comma - start));
    if (!k.empty()) out.emplace_back(k);
    if (comma == std::string_view::npos) break;
    start = comma + 1;
  }
  return out;
}

Gender gender_of(std::string_view g) {
  if (g == "male") return Gender::Male;
  if (g == "female") return Gender::Female;
  return Gender::Unknown;
}
}  // namespace

std::vector<engine::Action> load_game_actions(IFileSystem& fs, const Root& root, const std::string& profile_id,
                                              prompts::PromptParts& parts) {
  auto actions = engine::load_actions(fs, {root.profiles_dir() / "generic" / "actions", profile_dir(fs, root, profile_id) / "actions",
                                           root.user_game_dir(profile_id) / "actions"});
  std::map<std::string, std::string> defaults;
  for (const auto& a : actions) defaults["action_" + a.identifier] = a.prompt;
  parts.set_runtime_defaults(std::move(defaults));
  return actions;
}

engine::ConversationSettings conversation_settings(const SettingsStore& g, const GameProfile& profile, const SecretStore* secrets) {
  engine::ConversationSettings s;
  s.player_name = std::string(trim(g.get_string("player_name")));
  if (s.player_name.empty()) s.player_name = "Player";
  s.player_speaks_first = g.get_bool("player_speaks_first");
  s.allow_interruption = g.get_bool("allow_interruption");
  s.end_keywords = split_keywords(g.get_string("end_conversation_keywords"));
  s.number_words_tts = static_cast<int>(g.get_int("number_words_tts"));
  s.max_sentences_single = static_cast<int>(g.get_int("max_response_sentences_single"));
  s.max_sentences_multi = static_cast<int>(g.get_int("max_response_sentences_multi"));
  s.narration = llm::narration_handling_from(g.get_string("narration_handling"));
  s.narration_start = g.get_string("narration_start_indicators");
  s.narration_end = g.get_string("narration_end_indicators");
  s.speech_start = g.get_string("speech_start_indicators");
  s.speech_end = g.get_string("speech_end_indicators");
  s.greeting_filter = g.get_bool("filter_greeting_commonalities");
  s.max_count_events = static_cast<int>(g.get_int("max_count_events"));
  s.switch_debounce_s = g.get_float("switch_debounce_s");
  s.switch_reminder = g.get_bool("switch_reminder");
  s.switch_keep_other_lines = g.get_bool("switch_keep_other_lines");
  s.switch_default_near = g.get_string("switch_unknown_distance") != "far";
  s.earshot_distance_m = g.get_float("earshot_distance_m");
  s.save_memories_one_on_one = g.get_bool("save_memories_one_on_one");
  s.save_memories_group = g.get_bool("save_memories_group");
  s.memory_end_mode = g.get_string("memory_limit_mode") == "end_conversation";
  s.memory_end_tokens = static_cast<int>(g.get_int("memory_end_tokens"));
  s.thinking_off = g.get_bool("llm_thinking_off");
  s.save_aware_trimming = g.get_string("save_aware_trimming");
  s.crash_recovery = g.get_bool("crash_recovery");
  s.active_actions = g.get_string("active_actions");
  s.reacting_events = g.get_string("reacting_events");
  s.context_off_player = g.get_string("context_off_player");
  s.context_off_npcs = g.get_string("context_off_npcs");
  s.context_off_world = g.get_string("context_off_world");
  s.external_events = g.get_bool("external_events");
  s.context_wait_ms = static_cast<int>(g.get_int("context_wait_ms"));
  s.save_memories_radiant = g.get_bool("save_memories_radiant");

  s.conn = llm::connection_from_settings(g, secrets, false);
  if (g.get_bool("summary_llm_enabled")) s.summary_conn = llm::connection_from_settings(g, secrets, true);
  s.retries = static_cast<int>(g.get_int("llm_retries"));
  s.retry_wait = std::chrono::milliseconds(2000);
  s.context_size = static_cast<int>(g.get_int("context_size"));

  // The Game tab's names (defaults: the profile's).
  const std::string set_game(trim(g.get_string("game_name")));
  const std::string set_world(trim(g.get_string("world_name")));
  const std::string game_name = !set_game.empty() ? set_game : !profile.game_name.empty() ? profile.game_name : profile.display_name;
  s.common = {{"game", profile.id},
              {"game_name", game_name},
              {"world_name", !set_world.empty()          ? set_world
                             : !profile.world_name.empty() ? profile.world_name
                                                           : "the world of " + game_name},
              {"language", language_name(profile.language.empty() ? "en" : profile.language)}};
  s.summary.min_messages = static_cast<int>(g.get_int("min_messages_to_remember"));
  s.summary.max_memory_tokens = static_cast<int>(g.get_int("max_memory_tokens"));
  s.summary.condense = !s.memory_end_mode;
  s.summary.context_size = s.context_size;
  return s;
}

// ---- the per-game stack ---------------------------------------------------------------------------

namespace {
class VoiceSinkAdapter final : public engine::IVoiceSink {
 public:
  std::function<void(const engine::SpeakLine&)> on_speak;
  std::function<void()> on_stop;
  void speak(const engine::SpeakLine& l) override { on_speak(l); }
  void stop(std::optional<std::string>) override { on_stop(); }
};

class OverlaySinkAdapter final : public engine::IOverlaySink {
 public:
  std::function<void(std::function<void(AppEngine::OverlayState&)>)> apply;
  std::function<void(Severity, const std::string&)> on_notify;
  void subtitle(const std::string& speaker, const std::string& text) override {
    apply([speaker, text](AppEngine::OverlayState& o) {
      o.subtitle_speaker = speaker + ":";
      o.subtitle_text = text;
    });
  }
  void clear_subtitle() override {
    apply([](AppEngine::OverlayState& o) {
      o.subtitle_speaker.reset();
      o.subtitle_text.reset();
    });
  }
  void status(const engine::StatusInfo& s) override {
    apply([text = s.text](AppEngine::OverlayState& o) { o.status = text; });
  }
  void history(const engine::HistoryEntry& e) override {
    apply([e](AppEngine::OverlayState& o) { o.history.push_back(e); });
  }
  void history_clear() override {
    apply([](AppEngine::OverlayState& o) { o.history.clear(); });
  }
  void notify(Severity s, const std::string& text) override { on_notify(s, text); }
};

class GameSinkAdapter final : public engine::IGameSink {
 public:
  void send(const engine::GameCommand& c) override {
    log::debug("engine", "game command {} {}", c.type, c.json);
    if (forward) forward(c);
  }
  std::function<void(const engine::GameCommand&)> forward;  // To the App's GameLink (posted to the UI thread)
};

class MicAdapter final : public engine::IMicControl {
 public:
  std::function<void()> on_cancel;
  void cancel_listening() override { on_cancel(); }
};
}  // namespace

struct AppEngine::Stack {
  Stack(IFileSystem& fs, const IClock& clock, const Root& root, const GameProfile& profile, const std::string& world,
        double token_ratio, llm::ILlmClient& llm, engine::Engine::Threading threading)
      : parts(fs, prompts::PromptParts::Folders{root.profiles_dir() / "generic" / "prompts",
                                                profile_dir(fs, root, profile.id) / "prompts",
                                                root.user_game_dir(profile.id) / "prompts"}),
        characters(fs, profile.id_rule),
        lore(fs),
        tokens(token_ratio),
        memory(fs, clock, root.user_game_dir(profile.id) / "worlds" / path_from_utf8(world.empty() ? "default" : world)),
        summarizer(llm, parts, tokens),
        engine(clock, threading),
        profile_copy(profile) {
    characters.set_sources({profile_dir(fs, root, profile.id) / "characters.csv",
                            {profile_dir(fs, root, profile.id) / "character_overrides",
                             root.user_game_dir(profile.id) / "character_overrides"}},
                           profile.id_rule);
    lore.set_sources({profile_dir(fs, root, profile.id) / "lore.txt", root.user_game_dir(profile.id) / "lore.txt",
                      {root.user_game_dir(profile.id) / "lore.d"}});
    actions = load_game_actions(fs, root, profile.id, parts);
  }
  ~Stack() {
    engine.stop();  // the engine thread is gone before the conversation goes
    engine.set_logic(nullptr);
    conv.reset();
  }

  prompts::PromptParts parts;
  characters::CharacterList characters;
  characters::Lore lore;
  prompts::TokenCounter tokens;
  memory::MemoryStore memory;
  memory::Summarizer summarizer;
  engine::Engine engine;
  GameProfile profile_copy;
  VoiceSinkAdapter voice;
  OverlaySinkAdapter overlay;
  GameSinkAdapter game;
  MicAdapter mic;
  engine::ConversationSettings settings;  // engine thread copy
  std::vector<engine::Action> actions;
  std::unique_ptr<engine::Conversation> conv;
};

AppEngine::AppEngine(Context ctx) : ctx_(std::move(ctx)), worker_(ctx_.threads) {}

AppEngine::~AppEngine() {
  drop_stack();
  worker_.wait_idle();  // summaries of the last conversation are saved before ULANA closes
}

void AppEngine::start() { build_stack(); }

void AppEngine::on_game_switched() {
  drop_stack();
  build_stack();
}

void AppEngine::on_setting_changed(std::string_view id) {
  if (!stack_) return;
  if (id == "world" || id == "token_chars_ratio") {
    drop_stack();
    build_stack();
    return;
  }
  push_settings();
}

void AppEngine::on_ui(std::uint64_t generation, std::function<void()> f) {
  if (!ctx_.post) return;
  std::weak_ptr<bool> alive = alive_;
  ctx_.post(UiTask{[this, alive, generation, f = std::move(f)] {
    if (alive.expired() || generation != generation_) return;  // an older stack's output
    f();
  }});
}

void AppEngine::build_stack() {
  const GameProfile& profile = ctx_.profile();
  SettingsStore& g = ctx_.game();
  ++generation_;
  const std::uint64_t gen = generation_;
  auto s = std::make_shared<Stack>(ctx_.fs, ctx_.clock, ctx_.root, profile, g.get_string("world"), g.get_float("token_chars_ratio"),
                                   ctx_.llm, ctx_.threading);
  s->settings = conversation_settings(g, profile, ctx_.secrets);
  apply_game_features(s->settings);
  overlay_ = {};
  parts_.clear();
  started_.clear();

  s->voice.on_speak = [this, gen](const engine::SpeakLine& l) { on_ui(gen, [this, l] { ui_speak(l); }); };
  s->voice.on_stop = [this, gen] { on_ui(gen, [this] { ui_stop(); }); };
  s->overlay.apply = [this, gen](std::function<void(OverlayState&)> f) {
    on_ui(gen, [this, f = std::move(f)] {
      f(overlay_);
      constexpr std::size_t kKeep = 200;
      if (overlay_.history.size() > kKeep) overlay_.history.erase(overlay_.history.begin(), overlay_.history.end() - kKeep);
      if (ctx_.changed) ctx_.changed();
    });
  };
  s->overlay.on_notify = [this, gen](Severity sev, const std::string& text) {
    on_ui(gen, [this, sev, text] {
      if (ctx_.notify) ctx_.notify(sev, text);
    });
  };
  s->mic.on_cancel = [this, gen] {
    on_ui(gen, [this] {
      if (ctx_.voice) ctx_.voice->cancel_listening();
    });
  };

  Stack* raw = s.get();
  engine::ConversationDeps d{s->engine, ctx_.llm, s->parts, s->tokens, s->profile_copy, s->memory, s->summarizer, s->voice,
                             s->overlay};
  d.characters = &s->characters;
  d.lore = &s->lore;
  d.game = &s->game;
  s->game.forward = [this, gen](const engine::GameCommand& c) {
    on_ui(gen, [this, c] {
      if (ctx_.to_game) ctx_.to_game(c);
    });
  };
  d.mic = &s->mic;
  d.settings = [raw] { return raw->settings; };
  d.actions = &s->actions;
  // Summaries run on the worker; the job keeps the stack alive until it is done.
  std::weak_ptr<Stack> weak = s;
  d.background = [this, weak](std::function<void()> job) {
    auto keep = weak.lock();
    worker_.post([keep, job = std::move(job)] { job(); });
  };
  s->conv = std::make_unique<engine::Conversation>(std::move(d));
  s->engine.set_logic(s->conv.get());
  // A participant joined or left, the conversation started or ended: the panel and the overlay follow at once
  // (before, the list changed only at the next key).
  s->engine.set_snapshot_listener([this, gen] {
    on_ui(gen, [this] {
      if (ctx_.changed) ctx_.changed();
    });
  });
  s->engine.set_ack_handler([this, gen](const engine::Ack& a) {
    if (ctx_.on_ack && !starts_with(a.id, "tell:"))
      on_ui(gen, [this, a] {
        if (ctx_.on_ack) ctx_.on_ack(a);
      });
    if (a.done || !starts_with(a.id, "tell:")) return;
    on_ui(gen, [this, why = a.why] {
      if (ctx_.notify) ctx_.notify(Severity::info, why);
    });
  });
  stack_ = std::move(s);
  stack_->engine.start();
  log::info("engine", "conversation engine ready for {}", profile.id);
}

void AppEngine::drop_stack() {
  if (!stack_) return;
  auto s = std::move(stack_);
  s->engine.stop();
  // The engine thread is gone: the conversation is ended here (saved by the worker).
  s->conv->handle({"", engine::EndConversation{""}});
  ++generation_;
  if (ctx_.voice && !parts_.empty()) ctx_.voice->stop();
  parts_.clear();
  started_.clear();
  overlay_ = {};
  if (ctx_.changed) ctx_.changed();
  // `s` is released here, or by the summary job when it ends.
}

void AppEngine::push_settings() {
  if (!stack_) return;
  auto settings = conversation_settings(ctx_.game(), ctx_.profile(), ctx_.secrets);
  apply_game_features(settings);
  Stack* raw = stack_.get();
  stack_->engine.post_task([raw, settings = std::move(settings)] { raw->settings = settings; });
}

void AppEngine::post(engine::RequestBody body, bool tell_if_ignored) {
  if (!stack_) return;
  std::string id = tell_if_ignored ? "tell:" + std::to_string(next_request_++) : std::string();
  stack_->engine.post({std::move(id), std::move(body)});
}

void AppEngine::post_with_id(std::string id, engine::RequestBody body) {
  if (!stack_) return;
  stack_->engine.post({std::move(id), std::move(body)});
}

bool AppEngine::game_takes_audio() const { return ctx_.voice && ctx_.voice->queue().external(); }

void AppEngine::show_player_subtitle(const std::string& text, const std::string& speaker, bool voiced) {
  const auto snap = snapshot();
  const SettingsStore& g = ctx_.game();
  if (!g.catalog().find("subtitles_show_player_line") || !g.get_bool("subtitles_show_player_line")) return;
  // In a conversation the player's line shows until the first answer line starts;
  // outside one, a voiced line shows while it is heard (cleared when it ends).
  if (!snap->running && !voiced) return;
  overlay_.subtitle_speaker = (snap->running && !snap->player.empty() ? snap->player : speaker) + ":";
  overlay_.subtitle_text = text;
  if (ctx_.changed) ctx_.changed();
}

std::string AppEngine::idle_player_name() const {
  const std::string name(trim(ctx_.game().get_string("player_name")));
  return name.empty() ? "Player" : name;
}

CharacterVoiceFacts AppEngine::player_voice_facts() const {
  const auto snap = snapshot();
  engine::CharacterFacts facts;
  if (snap->player_facts) facts = *snap->player_facts;
  else facts.name = idle_player_name();
  facts.is_player = true;
  // As the NPCs' lines: the game's facts, the characters list's voice and name.
  CharacterVoiceFacts f;
  f.name = facts.name;
  if (stack_) {
    const characters::Character c = characters::resolve(facts, stack_->characters.rows(), ctx_.profile(), true);
    f.name = c.name;
    f.voice_model = c.voice;
  }
  f.race = facts.race;
  f.gender = gender_of(facts.gender);
  f.voice_hint = facts.voice_hint;
  f.is_player = true;
  return f;
}

void AppEngine::track_player_parts(const std::vector<std::uint64_t>& ids, std::uint64_t engine_line, const std::string& text,
                                   const std::string& speaker) {
  for (std::size_t i = 0; i < ids.size(); ++i) {
    QueuedPart p{engine_line, i, ids.size(), {}, speaker};
    p.player = true;
    p.text = text;
    parts_[ids[i]] = std::move(p);
  }
}

void AppEngine::on_player_line(const std::string& text) {
  log::info("input", "player line: {}", text);
  // A game mod that takes the audio: voiced and shown once the conversation accepts the line
  // (voice_player_line_for_game), so the game gets its clip and the subtitle follows the game.
  if (!game_takes_audio()) {
    const auto snap = snapshot();
    const std::string speaker = snap->running && !snap->player.empty() ? snap->player : idle_player_name();
    const auto ids = ctx_.voice ? ctx_.voice->speak_player_line(player_voice_facts(), text) : std::vector<std::uint64_t>{};
    track_player_parts(ids, 0, text, speaker);
    if (snap->running) show_player_subtitle(text, speaker, false);  // at once; outside a conversation when heard
  }
  post(engine::PlayerLine{text, false}, true);
}

std::vector<std::uint64_t> AppEngine::voice_player_line_for_game(std::uint64_t engine_line, const std::string& text,
                                                                 const std::string& speaker) {
  const auto ids = ctx_.voice ? ctx_.voice->speak_player_line(player_voice_facts(), text) : std::vector<std::uint64_t>{};
  if (ids.empty()) {
    show_player_subtitle(text, speaker, false);
    return ids;
  }
  track_player_parts(ids, engine_line, text, speaker);
  return ids;
}

void AppEngine::on_event_text(const std::string& text) {
  log::info("input", "event text: {}", text);
  post(engine::GameEvent{text}, true);
}

std::shared_ptr<const engine::EngineSnapshot> AppEngine::snapshot() const {
  return stack_ ? stack_->engine.snapshot() : std::make_shared<engine::EngineSnapshot>();
}

std::vector<characters::CharacterRow> AppEngine::character_rows() {
  if (!stack_) return {};
  return stack_->characters.rows();
}

std::vector<std::string> AppEngine::met_names() {
  std::vector<std::string> out;
  if (!stack_) return out;
  if (auto entries = ctx_.fs.list(stack_->memory.world_dir() / "characters")) {
    for (const auto& e : *entries)
      if (e.is_directory) out.push_back(to_utf8(e.path.filename()));
  }
  return out;
}

std::vector<std::string> AppEngine::known_names() {
  std::vector<std::string> out;
  if (!stack_) return out;
  out = stack_->characters.names();
  if (auto entries = ctx_.fs.list(stack_->memory.world_dir() / "characters")) {
    for (const auto& e : *entries)
      if (e.is_directory) out.push_back(to_utf8(e.path.filename()));
  }
  std::sort(out.begin(), out.end(), [](const std::string& a, const std::string& b) { return fold_name(a) < fold_name(b); });
  out.erase(std::unique(out.begin(), out.end(), [](const std::string& a, const std::string& b) { return fold_name(a) == fold_name(b); }),
            out.end());
  return out;
}

void AppEngine::run_engine_until_idle() {
  if (stack_) stack_->engine.run_until_idle();
}

// ---- voices -------------------------------------------------------------------------------------

void AppEngine::send_line_event(std::uint64_t engine_line, engine::LineEventIn::Kind kind, double duration_s, bool heard_later) {
  if (!stack_) return;
  stack_->engine.post({"", engine::LineEventIn{engine_line, kind, duration_s, heard_later}});
}

void AppEngine::ui_speak(const engine::SpeakLine& l) {
  std::vector<std::uint64_t> ids;
  if (ctx_.voice) {
    CharacterVoiceFacts f;
    f.name = l.speaker.name;
    f.race = l.speaker.race;
    f.gender = gender_of(l.speaker.gender);
    f.voice_model = l.voice_model;
    f.voice_hint = l.speaker.voice_hint;
    f.is_player = l.speaker.is_player;
    f.is_narrator = l.is_narration && llm::narration_handling_from(ctx_.game().get_string("narration_handling")) ==
                                          llm::NarrationHandling::Narrator;
    ids = ctx_.voice->speak_line(f, l.text, position_of(l.speaker.unique_id, l.speaker.name));
  }
  if (ids.empty()) {
    // No voice: the line counts as heard at once (subtitles and history still show it).
    send_line_event(l.line_id, engine::LineEventIn::Kind::Started);
    send_line_event(l.line_id, engine::LineEventIn::Kind::Finished);
    return;
  }
  for (std::size_t i = 0; i < ids.size(); ++i) parts_[ids[i]] = QueuedPart{l.line_id, i, ids.size(), l.speaker.unique_id, l.speaker.name};
  started_[l.line_id] = false;
}

std::optional<SpeakerPosition> AppEngine::position_of(const std::string& id, const std::string& name) const {
  if (!ctx_.positions) return std::nullopt;
  if (!id.empty())
    if (auto p = ctx_.positions->voice_position(id)) return p;
  return ctx_.positions->voice_position(name);
}

void AppEngine::refresh_positions() {
  if (!ctx_.voice) return;
  for (const auto& [queue_id, part] : parts_)
    if (!part.player) ctx_.voice->queue().set_position(queue_id, position_of(part.id, part.name));
}

void AppEngine::ui_stop() {
  // The conversation's lines stop (the player's own line too, as the voice stops); the player's parts stay tracked
  // until their end comes, so a subtitle shown outside a conversation is cleared.
  const bool npc = std::any_of(parts_.begin(), parts_.end(), [](const auto& kv) { return !kv.second.player; });
  if (ctx_.voice && npc) ctx_.voice->stop();
  for (auto i = parts_.begin(); i != parts_.end();) i = i->second.player ? std::next(i) : parts_.erase(i);
  started_.clear();
}

void AppEngine::on_voice_line_event(const LineEvent& e) {
  const auto it = parts_.find(e.line_id);
  if (it == parts_.end()) return;
  const QueuedPart p = it->second;
  if (p.player) {
    // The player's own voiced line (the engine does not follow it): its subtitle shows when it is heard; outside a
    // conversation (no answer replaces it) it goes when the line ends.
    if (e.kind == LineEvent::Kind::Heard && p.index == 0) show_player_subtitle(p.text, p.name, true);
    if (e.kind == LineEvent::Kind::Finished || e.kind == LineEvent::Kind::Failed) {
      parts_.erase(it);
      const bool last = p.index + 1 == p.count || e.kind == LineEvent::Kind::Failed;
      if (last && !snapshot()->running && overlay_.subtitle_text == p.text) {
        overlay_.subtitle_speaker.reset();
        overlay_.subtitle_text.reset();
        if (ctx_.changed) ctx_.changed();
      }
    }
    return;
  }
  if (e.kind == LineEvent::Kind::Heard) {
    // Audible now (the game started it, or ULANA did): the engine shows a subtitle that waited.
    if (p.index == 0) send_line_event(p.engine_line, engine::LineEventIn::Kind::Heard);
    return;
  }
  bool& started = started_[p.engine_line];
  if (e.kind == LineEvent::Kind::Started) {
    if (!started) {
      started = true;
      // The line's duration for the game (npc_line.duration_s): the started clip's, times the number of
      // clips when the line was split (they are of similar length; one clip when a game mod takes the audio).
      // When the game plays it, its subtitle waits for the game's start (Heard).
      send_line_event(p.engine_line, engine::LineEventIn::Kind::Started, e.duration_s * double(p.count), e.heard_later);
    }
    return;
  }
  parts_.erase(it);
  // A failed part: the voice system told the user; the line still counts (it was shown).
  const bool last = p.index + 1 == p.count || e.kind == LineEvent::Kind::Failed;
  if (!last) return;
  if (!started) send_line_event(p.engine_line, engine::LineEventIn::Kind::Started);
  send_line_event(p.engine_line, engine::LineEventIn::Kind::Finished);
  started_.erase(p.engine_line);
  for (auto i = parts_.begin(); i != parts_.end();) i = i->second.engine_line == p.engine_line ? parts_.erase(i) : std::next(i);
}

}  // namespace ulana
