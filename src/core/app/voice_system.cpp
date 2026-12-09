#include "core/app/voice_system.hpp"

#include <algorithm>
#include <cmath>
#include <format>

#include "core/log/log.hpp"
#include "core/text.hpp"
#include "core/tts/design_template.hpp"
#include "core/tts/text_splitter.hpp"
#include "core/games/profile_paths.hpp"

namespace ulana {

using namespace std::chrono_literals;

namespace {
constexpr auto kReloadDebounce = 600ms;  // sliders send many changes
constexpr auto kDeviceCheck = 2s;

// The device a setting asks for: the named one when connected, else the system default.
std::string target_device(const std::vector<AudioDeviceInfo>& list, const std::string& wanted) {
  for (const auto& d : list) {
    if (!wanted.empty() && d.name == wanted) return d.name;
  }
  for (const auto& d : list) {
    if (d.is_default) return d.name;
  }
  return list.empty() ? std::string() : list.front().name;
}
bool listed(const std::vector<AudioDeviceInfo>& list, const std::string& name) {
  return std::any_of(list.begin(), list.end(), [&](const AudioDeviceInfo& d) { return d.name == name; });
}

bool engine_setting(std::string_view id) {
  static const std::vector<std::string_view> ids{"tts_enabled", "tts_engine",         "language",          "tts_threads", "tts_temperature", "tts_precision",
                                                 "tts_eos_threshold",  "tts_eos_extra_frames", "tts_noise_clamp", "qwen3_use_gpu"};
  return std::find(ids.begin(), ids.end(), id) != ids.end();
}
}  // namespace

VoiceSystem::VoiceSystem(Context ctx, VoicePlatform& platform)
    : ctx_(std::move(ctx)),
      platform_(platform),
      catalog_(ctx_.fs, ctx_.root.root() / "models"),
      library_(ctx_.fs),
      mic_(ctx_.clock, mic_ring_) {
  design_ = std::make_unique<VoiceDesignService>(VoiceDesignService::Deps{
      ctx_.fs, ctx_.clock, platform_.post, platform_.designer_factory, platform_.threads, ctx_.root.root(),
      [this](std::string_view id) { return id == "qwen3" ? catalog_.qwen3_dir() : catalog_.kokoro_dir(); }, ULANA_VERSION});
  stt_ = std::make_unique<SttService>(SttService::Deps{
      ctx_.fs, platform_.post, platform_.stt_factory, platform_.threads, ctx_.root.temp_dir() / "mic",
      [this](const std::string& t) { ctx_.notify(Severity::warning, t); },
      [this] {
        const auto t = std::chrono::duration_cast<std::chrono::milliseconds>(ctx_.clock.wall_now().time_since_epoch()).count();
        return std::format("mic-{}", t);
      }});
  tts_ = std::make_unique<TtsService>(TtsService::Deps{
      ctx_.fs, platform_.post, platform_.tts_factory, platform_.threads, ctx_.root.user_root(),
      [this](const std::string& t) { ctx_.notify(Severity::warning, t); }});
  tts_->set_state_listener([this](const EngineState& s) {
    if (s.status == EngineStatus::Failed && s.error != last_failure_) {
      last_failure_ = s.error;
      const bool already_told = models_missing_told_ && s.error.find("models missing") != std::string::npos;
      if (!already_told) ctx_.notify(Severity::error, "Voices could not start (" + s.error + ").");
    }
    if (s.status == EngineStatus::Ready) {
      last_failure_.clear();
      last_line_notice_.clear();
    }
    if (ctx_.changed) ctx_.changed();
  });
  queue_ = std::make_unique<PlaybackQueue>(
      ctx_.clock, mixer_, *tts_,
      PlaybackQueue::Hooks{
          .default_voice = [this](const VoiceLine&) { return default_voice(Gender::Unknown); },
          .on_event = [this](const LineEvent& e) { on_line_event(e); },
          .notify =
              [this](const std::string& t) {
                if (t == last_line_notice_) return;  // the same failure on every line: told once
                last_line_notice_ = t;
                ctx_.notify(Severity::warning, t);
              },
          .gains = [this](const std::optional<SpeakerPosition>& p) { return gains_for(p); }});
}

VoiceSystem::~VoiceSystem() {
  // The mixer must stop reading the queue's buffers before they are freed (PlaybackQueue rule).
  if (platform_.output) platform_.output->close();
  close_mic();
  lipsync_.reset();  // its worker is joined before the queue and the file system users go
  queue_.reset();
  tts_.reset();
  stt_.reset();
  design_.reset();
}

void VoiceSystem::start() {
  if (platform_.output) {
    platform_.output->set_device_lost_handler([this] {
      // From the audio thread: handled on the UI thread; several stop signals in a
      // row (Windows sends some when a device goes) make one reopen.
      if (platform_.post && !output_lost_posted_.exchange(true)) {
        platform_.post(UiTask{[this] {
          output_lost_posted_ = false;
          ctx_.notify(Severity::warning, "Audio device '" + output_name_ + "' is not available; using the system default.");
          queue_->stop_all();
          platform_.output->close();
          if (platform_.output->open("", mixer_)) {
            output_name_ = platform_.output->device_name();
            queue_->set_output_rate(platform_.output->sample_rate());
          }
        }});
      }
    });
  }
  if (platform_.mic) {
    platform_.mic->set_device_lost_handler([this] {
      if (platform_.post && !mic_lost_posted_.exchange(true)) {
        platform_.post(UiTask{[this] {
          mic_lost_posted_ = false;
          ctx_.notify(Severity::warning, "Microphone '" + mic_name_ + "' is not available; using the system default.");
          cancel_listening();
          close_mic();
          open_mic();
        }});
      }
    });
  }
  open_output();
  apply_volume();
  on_game_switched();
}

VoiceFolders VoiceSystem::folders() const {
  const std::string id = ctx_.game_id();
  const auto user_voices = ctx_.root.user_game_dir(id) / "voices";
  return {user_voices, user_voices / "designed"};  // Never a profile folder
}

void VoiceSystem::on_game_switched() {
  library_.rescan(folders());
  reload_engine();
  configure_mic();
  no_voice_noticed_ = false;
  // Profiles ship no voices; the voices the profile names are designed ahead of time,
  // in the background, when voice design is on and its model is installed (each once: designed voices are kept).
  if (ctx_.game().get_bool("voice_design_enabled") && designer_ready() && !missing_voice_names().empty()) {
    log::info("voices", "designing the voices the profile names in the background");
    pregenerate_missing();
  }
}

bool VoiceSystem::designer_ready() const {
  return ctx_.game().get_string("voice_designer") == "qwen3" ? catalog_.qwen3_design().ok : catalog_.kokoro().ok;
}

void VoiceSystem::notice_no_voice(const std::string& who) {
  // Once per session and game; the line is
  // still shown as text.
  if (no_voice_noticed_) return;
  no_voice_noticed_ = true;
  ctx_.notify(Severity::warning, "No voice for " + (who.empty() ? std::string("this character") : who) +
                                     ": install the voice design model (TTS tab), turn on voice design, or put your own "
                                     "clip in user/games/" + ctx_.game_id() + "/voices.");
}

void VoiceSystem::on_setting_changed(std::string_view id) {
  if (engine_setting(id)) {
    reload_due_ = ctx_.clock.now() + kReloadDebounce;
  } else if (id == "master_volume" || id == "voice_volume") {
    apply_volume();
  } else if (starts_with(id, "spatial_")) {
    queue_->refresh_gains();  // smoothed by the mixer: no click
  } else if (id == "audio_output_device") {
    queue_->stop_all();
    open_output();
  } else if (starts_with(id, "stt_") || id == "mic_device" || id == "mic_enabled") {
    if (id == "mic_device") close_mic();
    configure_mic();
  } else if (starts_with(id, "tts_") || id == "tts_pause_between_lines_s") {
    queue_->set_post_settings(post_settings());
  }
}

PostProcessSettings VoiceSystem::post_settings() const {
  const SettingsStore& g = ctx_.game();
  PostProcessSettings s;
  s.trim_threshold_db = g.get_float("tts_trim_threshold_db");
  s.lead_in_s = g.get_float("tts_lead_in_s");
  s.tail_s = g.get_float("tts_tail_s");
  s.target_rms_db = g.get_float("tts_target_rms_db");
  return s;
}

void VoiceSystem::apply_volume() {
  const SettingsStore& g = ctx_.game();
  mixer_.set_volume(static_cast<float>(g.get_float("master_volume") * g.get_float("voice_volume")));
}

void VoiceSystem::check_devices() {
  if (platform_.output) {
    const auto list = platform_.output->devices();
    const std::string target = target_device(list, ctx_.client().get_string("audio_output_device"));
    const bool gone = !platform_.output->is_open() || !listed(list, output_name_);
    // Back to the wanted device between lines only (a device change restarts the stream).
    if (output_name_ == target) output_tried_.clear();
    if (!target.empty() && output_name_ != target && (gone || (!queue_->speaking() && output_tried_ != target))) {
      output_tried_ = target;
      log::info("audio", "output device change: {} -> {}", output_name_.empty() ? std::string("none") : output_name_, target);
      queue_->stop_all();
      platform_.output->close();
      if (platform_.output->open(target, mixer_)) {
        output_name_ = platform_.output->device_name();
        queue_->set_output_rate(platform_.output->sample_rate());
      } else {
        output_name_.clear();
      }
    }
  }
  if (platform_.mic) {
    const InputMode mode = input_mode();
    const bool wanted = mode != InputMode::TypeOnly && mic_enabled();
    const auto list = platform_.mic->devices();
    const std::string target = target_device(list, ctx_.client().get_string("mic_device"));
    const auto s = mic_.state();
    const bool busy = s == MicSession::State::Capturing || s == MicSession::State::Recognizing;
    if (mic_open_ && mic_name_ == target) mic_tried_.clear();
    if (wanted && !target.empty() && !busy && (!mic_open_ || (mic_name_ != target && mic_tried_ != target))) {
      mic_tried_ = target;
      log::info("stt", "microphone change: {} -> {}", mic_open_ ? mic_name_ : std::string("none"), target);
      const bool was_open = mic_open_;
      close_mic();
      if (auto r = platform_.mic->open(target, mic_ring_)) {
        mic_open_ = true;
        mic_blocked_ = false;
        if (!was_open) ctx_.notify(Severity::info, "Microphone available: " + platform_.mic->device_name() + ".");
        mic_name_ = platform_.mic->device_name();
        mic_.set_available(true);
        if (ctx_.mic_available_changed) ctx_.mic_available_changed(true);
        if (!was_open) configure_mic();  // loads speech recognition if it never was
      }
    }
  }
}

void VoiceSystem::open_output() {
  if (!platform_.output) return;
  platform_.output->close();
  const std::string wanted = ctx_.client().get_string("audio_output_device");
  auto r = platform_.output->open(wanted, mixer_);
  if (!r && !wanted.empty()) {
    ctx_.notify(Severity::warning, "Audio device '" + wanted + "' is not available; using the system default.");
    r = platform_.output->open("", mixer_);
  }
  if (!r) {
    ctx_.notify(Severity::error, "No audio output device: voices cannot be heard (" + r.error().detail + ").");
    output_name_.clear();
    return;
  }
  output_name_ = platform_.output->device_name();
  queue_->set_output_rate(platform_.output->sample_rate());
  // The "no mic input" sound (two short soft tones) at the output rate.
  const int rate = platform_.output->sample_rate();
  beep_.assign(static_cast<std::size_t>(rate * 0.24), 0.0f);
  for (std::size_t i = 0; i < beep_.size(); ++i) {
    const double t = static_cast<double>(i) / rate;
    const double f = t < 0.12 ? 660.0 : 440.0;
    const double env = std::sin(3.14159265 * std::fmod(t, 0.12) / 0.12);
    beep_[i] = static_cast<float>(0.15 * env * std::sin(2 * 3.14159265 * f * t));
  }
}

std::vector<std::string> VoiceSystem::output_devices() const {
  std::vector<std::string> out;
  if (!platform_.output) return out;
  for (const auto& d : platform_.output->devices()) out.push_back(d.name);
  return out;
}

void VoiceSystem::reload_engine() {
  reload_due_.reset();
  const SettingsStore& g = ctx_.game();
  if (!g.get_bool("tts_enabled")) {
    // "Voice output" off: nothing to load, nothing missing to tell.
    queue_->stop_all();
    models_missing_told_ = false;
    last_failure_.clear();
    engine_threads_ = 0;
    if (tts_->state().status != EngineStatus::Unloaded) {
      log::info("tts", "voice output off: speaking engine freed");
      tts_->unload();
    }
    return;
  }
  const std::string language = g.get_string("language");
  const std::string engine = g.get_string("tts_engine");
  const bool game = ctx_.game_present && ctx_.game_present();
  const int threads = resolve_tts_threads(g.get_int("tts_threads"), game, platform_.hardware_threads);
  engine_threads_ = threads;

  EngineAvailability avail;
  const std::string precision = g.get_string("tts_precision");
  avail.pocket_installed = [this, precision](std::string_view folder) { return catalog_.pocket(folder, precision).ok; };
  const LanguagePlan pocket_plan = LanguagePlan::make(language, TtsEngineId::Pocket, avail);
  const LanguagePlan chosen = LanguagePlan::make(language, engine == "qwen3" ? TtsEngineId::Qwen3 : TtsEngineId::Pocket, avail);
  plan_ = chosen;

  TtsLoadOptions pocket;
  pocket.language = pocket_plan.spoken;
  pocket.model_dir = catalog_.pocket_dir(language_info(pocket_plan.spoken)->pocket_folder);
  pocket.root = ctx_.root.root();
  pocket.threads = threads;
  pocket.precision = precision;
  pocket.temperature = static_cast<float>(g.get_float("tts_temperature"));
  pocket.eos_threshold = static_cast<float>(g.get_float("tts_eos_threshold"));
  pocket.eos_extra_frames = static_cast<int>(g.get_int("tts_eos_extra_frames"));
  pocket.noise_clamp = static_cast<float>(g.get_float("tts_noise_clamp"));
  const std::string pocket_model = catalog_.pocket_model_id(language_info(pocket_plan.spoken)->pocket_folder);

  TtsService::LoadRequest req;
  if (chosen.engine == TtsEngineId::Qwen3) {
    req.engine_id = "qwen3";
    req.options = pocket;
    req.options.language = chosen.spoken;
    req.options.model_dir = catalog_.qwen3_dir();
    req.options.use_gpu = g.get_bool("qwen3_use_gpu");
    req.options.threads = std::max(threads, 4);
    req.model_id = catalog_.qwen3_model_id();
    req.fallback_engine_id = "pocket";
    req.fallback_options = pocket;
    req.fallback_model_id = pocket_model;
  } else {
    req.engine_id = "pocket";
    req.options = pocket;
    req.model_id = pocket_model;
  }
  // Missing models or a language no engine has: said once, the client keeps running (edge cases).
  const LanguagePlan& told = chosen.engine == TtsEngineId::Qwen3 ? chosen : pocket_plan;
  if (!told.notice.empty()) ctx_.notify(told.models_missing ? Severity::error : Severity::warning, told.notice);
  models_missing_told_ = told.models_missing;
  last_line_notice_.clear();
  log::info("tts", "loading {} for {} (speaks {}, {} threads)", req.engine_id, language, req.options.language, threads);
  queue_->set_post_settings(post_settings());
  tts_->load(std::move(req));
}

std::string VoiceSystem::engine_label() const {
  const EngineState& s = tts_->state();
  const std::string name = s.engine_id == "qwen3" ? "Qwen3-TTS" : "PocketTTS.cpp";
  switch (s.status) {
    case EngineStatus::Unloaded: return "Voices not loaded";
    case EngineStatus::Loading: return (s.requested_id == "qwen3" ? std::string("Qwen3-TTS") : std::string("PocketTTS.cpp")) + " \xE2\x80\x94 loading\xE2\x80\xA6";
    case EngineStatus::Ready: {
      std::string t = name + " \xE2\x80\x94 ready (" + language_name(s.language) + ", " + std::to_string(s.threads) + " threads)";
      if (s.fallback) t = "Qwen3-TTS \xE2\x80\x94 unavailable: " + s.error + "; using " + t;
      return t;
    }
    case EngineStatus::Failed: return name + " \xE2\x80\x94 not available: " + s.error;
  }
  return {};
}

std::string VoiceSystem::status_text() const {
  if (tts_->state().status == EngineStatus::Loading) return "Voices loading\xE2\x80\xA6";
  if (!design_message_.empty()) return design_message_;
  return {};
}

// --- voice choice and design ----------------------------------------------------------------

ResolverSettings VoiceSystem::resolver_settings() const {
  const SettingsStore& g = ctx_.game();
  ResolverSettings s;
  s.narrator_voice = g.get_string("narrator_voice");
  s.player_voice = g.get_string("player_voice");
  s.default_male = g.get_string("default_voice_male");
  s.default_female = g.get_string("default_voice_female");
  s.unknown_gender_uses = g.get_string("default_voice_unknown_gender") == "female" ? Gender::Female : Gender::Male;
  s.design_enabled = g.get_bool("voice_design_enabled");
  return s;
}

VoiceChoice VoiceSystem::choose(const CharacterVoiceFacts& facts) const {
  return choose_voice(facts, library_, ctx_.profile().voices, resolver_settings());
}

std::filesystem::path VoiceSystem::designed_dir() const { return ctx_.root.user_game_dir(ctx_.game_id()) / "voices" / "designed"; }

DesignJobRequest VoiceSystem::design_request(const std::string& voice_name, const CharacterVoiceFacts& facts, DesignKind kind) const {
  DesignJobRequest r;
  r.game_id = ctx_.game_id();
  r.designed_dir = designed_dir();
  r.voice_name = voice_name;
  r.facts = facts;
  r.language = ctx_.game().get_string("language");
  r.kind = kind;
  r.designer_id = ctx_.game().get_string("voice_designer");
  r.profile = ctx_.profile().voices;
  if (r.designer_id == "qwen3") {
    // Qwen3-TTS VoiceDesign speaks from a description of the voice.
    r.description = fill_design_template(load_design_template(ctx_.fs, ctx_.root, ctx_.game_id()), voice_name, facts);
  }
  return r;
}

bool VoiceSystem::designing(const std::string& voice_name) const { return design_->designing(ctx_.game_id(), voice_name); }

void VoiceSystem::design(const std::string& voice_name, const CharacterVoiceFacts& facts, DesignKind kind,
                         std::function<void(const DesignOutcome&)> done, std::optional<BlendSpec> blend) {
  DesignJobRequest r = design_request(voice_name, facts, kind);
  if (blend) {
    r.designer_id = "kokoro";
    r.blend = std::move(blend);
  }
  design_message_ = "Preparing " + (facts.name.empty() ? voice_name : facts.name) + "'s voice\xE2\x80\xA6";
  design_->request(std::move(r), [this, done = std::move(done)](const DesignOutcome& o) {
    if (o.ok) {
      library_.rescan(folders());  // found by the normal lookup from now on
    } else {
      ctx_.notify(Severity::warning, "Could not design voice '" + o.voice_name + "' (" + o.error + ").");
    }
    if (design_->pending() == 0) design_message_.clear();
    if (done) done(o);
    if (ctx_.changed) ctx_.changed();
  });
  if (ctx_.changed) ctx_.changed();
}

VoiceChoice VoiceSystem::speak_as(const CharacterVoiceFacts& facts, const std::string& text, std::optional<SpeakerPosition> position) {
  if (!voice_output()) {
    ctx_.notify(Severity::info, "Voice output is off (TTS tab).");
    return {};
  }
  VoiceChoice c = choose(facts);
  log::info("tts", "voice of {}: {} ({})", facts.name, c.voice ? c.voice->name : c.pending_design.value_or("none"),
            voice_step_name(c.step));
  if (!c.voice && !c.pending_design) {
    notice_no_voice(facts.name);
    return c;
  }
  const auto parts = split_for_speech(text, static_cast<std::size_t>(ctx_.game().get_int("tts_max_chars_per_chunk")));
  test_ = TestResult{};
  test_.pending = true;
  test_.voice = c.voice ? c.voice->name : *c.pending_design;
  test_lines_.clear();
  for (const auto& p : parts) {
    VoiceLine l;
    l.text = p;
    l.speaker = facts.name;
    if (c.voice) l.voice = *c.voice;
    l.waiting_for_design = c.pending_design;  // the character's first line waits: it never changes voice
    l.language = tts_->state().language;
    l.position = position;
    l.pause_after_s = ctx_.game().get_float("tts_pause_between_lines_s");
    l.kind = LineKind::Test;  // the voice tester: ULANA plays it, also while the game is paused
    test_lines_.push_back(queue_->enqueue(std::move(l)));
  }
  if (c.pending_design) {
    const std::string name = *c.pending_design;
    design(name, c.design_facts.value_or(facts), DesignKind::Missing, [this, name](const DesignOutcome& o) {
      const VoiceRef* v = o.ok ? library_.find(name) : nullptr;
      queue_->design_ready(name, v ? std::optional<VoiceRef>(*v) : std::nullopt);
    });
  }
  return c;
}

std::vector<std::uint64_t> VoiceSystem::speak_line(const CharacterVoiceFacts& facts, const std::string& text,
                                                   std::optional<SpeakerPosition> position) {
  if (!voice_output()) return {};  // shown as text only
  VoiceChoice c = choose(facts);
  if (!c.voice && !c.pending_design) {
    notice_no_voice(facts.name);
    return {};
  }
  std::vector<std::uint64_t> ids;
  const std::vector<std::string> chunks =
      whole_lines_ ? std::vector<std::string>{text}
                   : split_for_speech(text, static_cast<std::size_t>(ctx_.game().get_int("tts_max_chars_per_chunk")));
  for (const auto& p : chunks) {
    VoiceLine l;
    l.text = p;
    l.speaker = facts.name;
    if (c.voice) l.voice = *c.voice;
    l.waiting_for_design = c.pending_design;
    l.language = tts_->state().language;
    l.position = position;
    l.pause_after_s = ctx_.game().get_float("tts_pause_between_lines_s");
    l.kind = facts.is_player ? LineKind::Player : facts.is_narrator ? LineKind::Narrator : LineKind::Npc;
    ids.push_back(queue_->enqueue(std::move(l)));
  }
  if (c.pending_design && !designing(*c.pending_design)) {
    const std::string name = *c.pending_design;
    design(name, c.design_facts.value_or(facts), DesignKind::Missing, [this, name](const DesignOutcome& o) {
      const VoiceRef* v = o.ok ? library_.find(name) : nullptr;
      queue_->design_ready(name, v ? std::optional<VoiceRef>(*v) : std::nullopt);
    });
  }
  return ids;
}

void VoiceSystem::regenerate(const std::string& voice_name) {
  const VoiceRef* v = library_.find(voice_name);
  CharacterVoiceFacts facts;
  if (v && v->source == VoiceSource::Designed) {
    if (auto text = ctx_.fs.read_text(std::filesystem::path(v->path).replace_extension(".json"))) {
      if (auto d = designed_from_json(*text)) facts = d->first_character;
    }
  }
  design(voice_name, facts, DesignKind::Regenerate, [this, voice_name](const DesignOutcome& o) {
    if (o.ok) play_candidate(voice_name, "");
  });
}

bool VoiceSystem::has_candidate(const std::string& voice_name) const { return design_->has_candidate(designed_dir(), voice_name); }

void VoiceSystem::play_candidate(const std::string& voice_name, const std::string& text) {
  const auto file = designed_dir() / path_from_utf8(voice_file_stem(voice_name) + ".new.wav");
  play_test(VoiceRef{voice_name + " (new)", file, VoiceSource::Designed},
            text.empty() ? std::string("This is how my new voice sounds. Do you like it better?") : text);
}

void VoiceSystem::keep_candidate(const std::string& voice_name) {
  queue_->stop_all();
  if (design_->keep(designed_dir(), voice_name)) library_.rescan(folders());
  if (ctx_.changed) ctx_.changed();
}

void VoiceSystem::discard_candidate(const std::string& voice_name) {
  design_->discard(designed_dir(), voice_name);
  if (ctx_.changed) ctx_.changed();
}

void VoiceSystem::remember_voice_name(const std::string& name) {
  if (trim(name).empty()) return;
  for (const auto& n : known_names_)
    if (fold_name(n) == fold_name(name)) return;
  known_names_.push_back(std::string(trim(name)));
}

std::vector<std::string> VoiceSystem::missing_voice_names() const {
  // Known voice names: the tester's, the profile's race / gender table and defaults, the settings.
  std::vector<std::string> names = known_names_;
  for (const auto& f : ctx_.profile().voices.fallbacks) names.push_back(f.voice);
  const auto& pv = ctx_.profile().voices;
  for (const auto* n : {&pv.default_male, &pv.default_female, &pv.narrator}) names.push_back(*n);
  for (const char* id : {"default_voice_male", "default_voice_female", "narrator_voice", "player_voice"})
    names.push_back(ctx_.game().get_string(id));
  std::vector<std::string> out;
  for (const auto& n : names) {
    if (trim(n).empty() || library_.find(n)) continue;
    const bool dup = std::any_of(out.begin(), out.end(), [&](const std::string& o) { return fold_name(o) == fold_name(n); });
    if (!dup) out.push_back(n);
  }
  return out;
}

void VoiceSystem::pregenerate_missing() {
  if (pregen_.running) return;
  const auto names = missing_voice_names();
  pregen_ = Progress{!names.empty(), 0, static_cast<int>(names.size()), names.empty() ? "No missing voice." : ""};
  auto ok = std::make_shared<int>(0);
  for (const auto& n : names) {
    CharacterVoiceFacts facts;
    // A table row's race and gender describe the voice it names.
    for (const auto& f : ctx_.profile().voices.fallbacks) {
      if (fold_name(f.voice) == fold_name(n)) {
        facts.race = f.race;
        facts.gender = parse_gender(f.gender);
        break;
      }
    }
    design(n, facts, DesignKind::Missing, [this, ok](const DesignOutcome& o) {
      if (o.ok) ++*ok;
      ++pregen_.done;
      if (pregen_.done >= pregen_.total) {
        pregen_.running = false;
        pregen_.result = std::to_string(*ok) + " voice(s) designed" +
                         (pregen_.total - *ok ? ", " + std::to_string(pregen_.total - *ok) + " failed" : "");
      }
    });
  }
  if (ctx_.changed) ctx_.changed();
}

void VoiceSystem::preview_blend(const BlendSpec& blend, const std::string& text) {
  DesignJobRequest r = design_request("_blend_preview", {}, DesignKind::BlendEditor);
  r.designed_dir = ctx_.root.temp_dir() / "tts" / "blend";
  r.designer_id = "kokoro";
  r.blend = blend;
  const auto file = r.designed_dir / "_blend_preview.wav";
  design_->request(std::move(r), [this, file, text](const DesignOutcome& o) {
    if (!o.ok) {
      ctx_.notify(Severity::warning, "The blend could not be made (" + o.error + ").");
      return;
    }
    play_test(VoiceRef{"blend preview", file, VoiceSource::User}, text.empty() ? std::string("Hello there, traveler.") : text);
  });
}

void VoiceSystem::save_blend(const std::string& voice_name, const BlendSpec& blend) {
  if (trim(voice_name).empty()) return;
  design(voice_name, {}, DesignKind::BlendEditor, nullptr, blend);
}

std::optional<VoiceRef> VoiceSystem::default_voice(Gender gender) const {
  const SettingsStore& g = ctx_.game();
  if (gender == Gender::Unknown) gender = g.get_string("default_voice_unknown_gender") == "female" ? Gender::Female : Gender::Male;
  const std::string& name = g.get_string(gender == Gender::Female ? "default_voice_female" : "default_voice_male");
  if (const VoiceRef* v = library_.find(name)) return *v;
  // Any voice is better than silence.
  auto all = library_.all();
  if (!all.empty()) return all.front();
  return std::nullopt;
}

void VoiceSystem::play_test(const VoiceRef& voice, const std::string& text, std::optional<SpeakerPosition> position) {
  if (!voice_output()) {
    ctx_.notify(Severity::info, "Voice output is off (TTS tab).");
    return;
  }
  const auto parts = split_for_speech(text, static_cast<std::size_t>(ctx_.game().get_int("tts_max_chars_per_chunk")));
  if (parts.empty()) return;
  test_ = TestResult{};
  test_.pending = true;
  test_.voice = voice.name;
  test_lines_.clear();
  for (const auto& p : parts) {
    VoiceLine l;
    l.text = p;
    l.speaker = voice.name;
    l.voice = voice;
    l.language = tts_->state().language;
    l.position = position;
    l.pause_after_s = ctx_.game().get_float("tts_pause_between_lines_s");
    l.kind = LineKind::Test;
    test_lines_.push_back(queue_->enqueue(std::move(l)));
  }
  if (ctx_.changed) ctx_.changed();
}

void VoiceSystem::stop() { queue_->stop_all(); }

lipsync::LipsyncService* VoiceSystem::lipsync() {
  if (!lipsync_ && platform_.aligner_factory) {
    auto aligner = platform_.aligner_factory(ctx_.fs, ctx_.root.root() / "aligner");
    if (aligner)
      // Normal priority (no IThreadControl): jobs are short (~5 ms per second of audio) and must not wait behind
      // the TTS workers, whose priority is lowered.
      lipsync_ = std::make_unique<lipsync::LipsyncService>(ctx_.fs, nullptr, std::move(aligner), platform_.post);
  }
  return lipsync_.get();
}

SpatialSettings VoiceSystem::spatial_settings() const {
  const SettingsStore& g = ctx_.game();
  SpatialSettings s;
  s.enabled = g.get_bool("spatial_audio_enabled");
  s.strength = static_cast<float>(g.get_float("spatial_strength"));
  s.min_distance = static_cast<float>(g.get_float("spatial_min_distance_m"));
  s.max_distance = static_cast<float>(g.get_float("spatial_max_distance_m"));
  s.rolloff = static_cast<float>(g.get_float("spatial_rolloff"));
  s.min_volume = static_cast<float>(g.get_float("spatial_min_volume"));
  s.rear_gain = static_cast<float>(g.get_float("spatial_rear_gain"));
  return s;
}

StereoGains VoiceSystem::gains_for(const std::optional<SpeakerPosition>& position) const {
  return spatializer_.gains(position, spatial_settings());
}

void VoiceSystem::set_test_position(std::optional<SpeakerPosition> position) {
  for (auto id : test_lines_) queue_->set_position(id, position);
}

void VoiceSystem::on_line_event(const LineEvent& e) {
  const bool test_line = std::find(test_lines_.begin(), test_lines_.end(), e.line_id) != test_lines_.end();
  if (test_line && (e.kind == LineEvent::Kind::Started || e.kind == LineEvent::Kind::Failed) && test_.pending) {
    test_.pending = false;
    test_.engine = e.stats.engine == "qwen3" ? "Qwen3-TTS" : "PocketTTS.cpp";
    test_.language = language_name(e.stats.language);
    test_.prepare_ms = e.stats.prepare_ms;
    test_.synth_ms = e.stats.synth_ms;
    test_.audio_s = e.stats.audio_s;
    test_.prepared_now = e.stats.voice_prepared_now;
    test_.from_disk = e.stats.voice_from_disk_cache;
    test_.error = e.kind == LineEvent::Kind::Failed ? e.reason : std::string();
    log::info("tts", "test line: voice {} prepare {:.0f} ms synth {:.0f} ms audio {:.2f} s", test_.voice, test_.prepare_ms,
              test_.synth_ms, test_.audio_s);
  }
  if (line_listener_) line_listener_(e);
  if (ctx_.changed) ctx_.changed();
}

void VoiceSystem::preclone_all() {
  if (preclone_.running) return;
  auto voices = library_.all();
  preclone_ = Progress{true, 0, static_cast<int>(voices.size()), {}};
  preclone_ticket_ = tts_->prepare_all(
      std::move(voices),
      [this](int d, int t) {
        preclone_.done = d;
        preclone_.total = t;
        if (ctx_.changed) ctx_.changed();
      },
      [this](int ok, int failed) {
        preclone_.running = false;
        preclone_.result = std::to_string(ok) + " voice(s) ready" + (failed ? ", " + std::to_string(failed) + " failed" : "");
        log::info("tts", "pre-clone: {}", preclone_.result);
        if (ctx_.changed) ctx_.changed();
      });
}

void VoiceSystem::cancel_preclone() {
  if (preclone_.running) tts_->cancel(preclone_ticket_);
}

void VoiceSystem::rescan_models() {
  log::info("voices", "models changed: engines reloaded");
  reload_engine();
  configure_mic();
  if (ctx_.changed) ctx_.changed();
}

void VoiceSystem::rescan_voices() {
  library_.rescan(folders());
  if (ctx_.changed) ctx_.changed();
}

void VoiceSystem::delete_tree(const std::filesystem::path& dir) {
  auto entries = ctx_.fs.list(dir);
  if (!entries) return;
  for (const auto& e : *entries) {
    if (e.is_directory) delete_tree(e.path);
    (void)ctx_.fs.remove(e.path, "tts");
  }
}

void VoiceSystem::clear_voice_cache() {
  // Rebuilt on demand. The engine is reloaded so it forgets its copies too.
  queue_->stop_all();
  delete_tree(ctx_.root.user_root() / "voice_cache");
  log::info("tts", "voice cache cleared");
  reload_engine();
}

void VoiceSystem::on_game_presence_changed() { presence_check_ = true; }

void VoiceSystem::tick() {
  if (reload_due_ && ctx_.clock.now() >= *reload_due_) {
    queue_->stop_all();
    reload_engine();
  }
  // Never cuts a line: the reload waits until the queue is empty.
  if (presence_check_ && !reload_due_ && queue_->idle()) {
    presence_check_ = false;
    const SettingsStore& g = ctx_.game();
    const bool game = ctx_.game_present && ctx_.game_present();
    const int wanted = resolve_tts_threads(g.get_int("tts_threads"), game, platform_.hardware_threads);
    if (engine_threads_ != 0 && wanted != engine_threads_) {
      log::info("tts", "game {}: voice threads {} -> {}", game ? "present" : "gone", engine_threads_, wanted);
      reload_engine();
    }
  }
  if (!device_check_due_ || ctx_.clock.now() >= *device_check_due_) {
    device_check_due_ = ctx_.clock.now() + kDeviceCheck;
    check_devices();
  }
  queue_->tick();
  mic_.set_voices_speaking(queue_->speaking());
  handle_mic_output(mic_.poll());
}

std::optional<SteadyTime> VoiceSystem::next_deadline() const {
  std::optional<SteadyTime> d = queue_->next_deadline();
  const auto consider = [&](std::optional<SteadyTime> t) {
    if (t && (!d || *t < *d)) d = t;
  };
  consider(reload_due_);
  consider(mic_.deadline());
  consider(device_check_due_);
  return d;
}

// --- microphone -----------------------------------------------------------------------------

bool VoiceSystem::voice_output() const { return ctx_.game().get_bool("tts_enabled"); }

bool VoiceSystem::mic_enabled() const { return ctx_.client().get_bool("mic_enabled"); }

InputMode VoiceSystem::input_mode() const {
  // "Speech input" off: never the microphone, never speech recognition.
  if (!ctx_.game().get_bool("stt_enabled")) return InputMode::TypeOnly;
  return parse_input_mode(ctx_.game().get_string("stt_input_mode"));
}

void VoiceSystem::configure_mic() {
  const SettingsStore& g = ctx_.game();
  const InputMode mode = input_mode();
  VadSettings vad;
  vad.audio_threshold_db = g.get_float("stt_audio_threshold_db");
  vad.pause_threshold_s = g.get_float("stt_pause_threshold_s");
  vad.listen_timeout_s = g.get_float("stt_listen_timeout_s");
  vad.max_utterance_s = g.get_float("stt_max_utterance_s");
  mic_.configure(mode, vad, g.get_bool("stt_listen_while_speaking"), g.get_bool("stt_no_input_sound"));

  const bool wanted = mode != InputMode::TypeOnly && mic_enabled();
  if (wanted && !mic_open_) open_mic();
  if (!wanted && mic_open_) close_mic();
  mic_.set_available(mic_open_);

  // Speech recognition is loaded only when the microphone is used (never in type only).
  if (wanted && mic_open_) {
    // The chosen model, or else an installed one: a downloaded model is used even when the setting names the
    // other (e.g. "small" downloaded, the setting still on "base").
    std::string model = g.get_string("stt_model");
    if (!catalog_.whisper(model).ok) {
      for (const char* other : {"small-q5_1", "base-q5_1"}) {
        if (catalog_.whisper(other).ok) {
          log::info("stt", "{} is not installed: {} is used", model, other);
          model = other;
          break;
        }
      }
    }
    SttOptions o;
    o.model = catalog_.whisper_file(model);
    o.root = ctx_.root.root();
    const std::string lang = g.get_string("stt_language");
    o.language = lang == "game" ? g.get_string("language") : lang;
    o.translate = g.get_bool("stt_translate");
    o.threads = static_cast<int>(g.get_int("stt_threads"));
    o.use_gpu = g.get_bool("stt_use_gpu");
    if (catalog_.whisper(model).ok) {
      stt_->configure(o);
    } else {
      // One message (loading it anyway only added "could not start").
      ctx_.notify(Severity::error, "No speech recognition model is installed (models/whisper/ggml-" + model +
                                       ".bin): download one in the STT tab.");
    }
  }
  if (ctx_.changed) ctx_.changed();
}

void VoiceSystem::open_mic() {
  if (!platform_.mic || mic_open_) return;
  const std::string wanted = ctx_.client().get_string("mic_device");
  auto r = platform_.mic->open(wanted, mic_ring_);
  if (!r && r.error().code == AudioError::Code::NoDevice && !wanted.empty()) {
    ctx_.notify(Severity::warning, "Microphone '" + wanted + "' is not available; using the system default.");
    r = platform_.mic->open("", mic_ring_);
  }
  // Windows hides every microphone when its privacy settings deny desktop apps: the audio library
  // then reports "no device", so the privacy settings are read too.
  mic_blocked_ = !r && (r.error().code == AudioError::Code::PermissionDenied ||
                        (ctx_.mic_privacy_blocked && ctx_.mic_privacy_blocked()));
  if (!r) {
    // Short, one sentence each, no nested brackets; no microphone / blocked are notices (grey), not
    // errors: nothing is broken.
    std::string msg;
    Severity severity = Severity::info;
    if (mic_blocked_) {
      msg = "Microphone access is blocked in the Windows privacy settings: Settings > Privacy & security > "
            "Microphone. Typing still works.";
    } else if (r.error().code == AudioError::Code::NoDevice && platform_.mic->devices().empty()) {
      msg = "No microphone found. Connect one, or allow microphone access in the Windows privacy settings. "
            "Typing still works.";
    } else {
      msg = "The microphone could not be opened: " + r.error().detail + ". Typing still works.";
      severity = Severity::error;
    }
    ctx_.notify(severity, msg);
    mic_open_ = false;
  } else {
    mic_open_ = true;
    mic_name_ = platform_.mic->device_name();
    log::info("stt", "microphone: {}", mic_name_);
  }
  mic_.set_available(mic_open_);
  if (ctx_.mic_available_changed) ctx_.mic_available_changed(mic_open_);
}

void VoiceSystem::close_mic() {
  if (!platform_.mic || !mic_open_) return;
  platform_.mic->close();
  mic_open_ = false;
  mic_.set_available(false);
  if (ctx_.mic_available_changed) ctx_.mic_available_changed(false);
}

std::vector<std::string> VoiceSystem::mic_devices() const {
  std::vector<std::string> out;
  if (!platform_.mic) return out;
  for (const auto& d : platform_.mic->devices()) out.push_back(d.name);
  return out;
}

MicIndicator VoiceSystem::mic_indicator() const { return mic_.indicator(); }
float VoiceSystem::mic_level_db() const { return platform_.mic && mic_open_ ? platform_.mic->level_db() : -100.0f; }
double VoiceSystem::mic_threshold_db() const { return ctx_.game().get_float("stt_audio_threshold_db"); }

void VoiceSystem::on_hotkey(const std::string& action, bool down) {
  const TalkContext tc{mic_.mode(), mic_open_ && mic_enabled(), mic_.recording()};
  for (TalkCommand c : TalkKeyController::on_hotkey(action, down, tc)) {
    switch (c) {
      case TalkCommand::StartRecording: mic_.start_recording(); break;
      case TalkCommand::StopRecording: mic_.stop_recording(); break;
      case TalkCommand::CancelRecording: cancel_listening(); break;
      case TalkCommand::ToggleMute: mic_.toggle_mute(); break;
      case TalkCommand::NoticeMicOff:
        ctx_.notify(Severity::info, mic_blocked_ ? "Microphone access is blocked by Windows privacy settings."
                                                 : "Microphone is off (Speech input is off in the STT tab, or the microphone is off in the tray menu).");
        break;
    }
  }
  if (ctx_.changed) ctx_.changed();
}

void VoiceSystem::tester_hold(bool down) {
  if (mic_.mode() != InputMode::PushToTalk) return;
  if (down) mic_.start_recording();
  else mic_.stop_recording();
  if (ctx_.changed) ctx_.changed();
}

void VoiceSystem::set_textbox_open(bool open) { mic_.set_textbox_open(open); }

void VoiceSystem::on_target_foreground(bool foreground) {
  // A release lost to a focus change must not leave push-to-talk recording.
  if (!foreground && mic_.recording()) mic_.stop_recording();
}

void VoiceSystem::cancel_listening() {
  if (mic_.state() == MicSession::State::Recognizing && stt_ticket_) stt_->cancel(stt_ticket_);
  mic_.cancel();
  if (ctx_.changed) ctx_.changed();
}

void VoiceSystem::set_mic_enabled(bool enabled) {
  if (!enabled) cancel_listening();
  ctx_.client().set("mic_enabled", enabled);  // on_setting_changed -> configure_mic
}

void VoiceSystem::handle_mic_output(MicSession::Output o) {
  if (o.no_input_sound) play_no_input_sound();
  if (o.utterance) {
    stt_ticket_ = stt_->recognize(std::move(*o.utterance), o.speech_s, ctx_.game().get_bool("stt_save_mic_input"),
                                  [this](RecognitionResult r) {
                                    stt_ticket_ = 0;
                                    const bool was_recognizing = mic_.state() == MicSession::State::Recognizing;
                                    mic_.recognition_finished();
                                    if (r.error && r.error->code == SttError::Code::Cancelled) return;
                                    if (r.error) {
                                      ctx_.notify(Severity::error, "Speech recognition failed (" + r.error->detail + ").");
                                    } else if (was_recognizing && !r.text.empty()) {
                                      heard_.insert(heard_.begin(), Heard{r.text, r.duration_s, r.recognize_ms, r.saved});
                                      if (heard_.size() > 10) heard_.pop_back();
                                      if (ctx_.player_line) ctx_.player_line(r.text);
                                    }
                                    if (ctx_.changed) ctx_.changed();
                                  });
  }
  if (o.changed && ctx_.changed) ctx_.changed();
}

void VoiceSystem::play_no_input_sound() {
  if (beep_.empty() || !platform_.output || !platform_.output->is_open()) return;
  mixer_.play(++beep_id_, beep_.data(), beep_.size(), {1, 1});  // beep_ lives as long as the output
}

std::vector<std::uint64_t> VoiceSystem::speak_player_line(CharacterVoiceFacts player, const std::string& text) {
  if (!ctx_.game().get_bool("voice_player_input")) return {};
  player.is_player = true;
  player.is_narrator = false;
  return speak_line(player, text);
}


}  // namespace ulana
