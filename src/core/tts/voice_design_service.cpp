#include "core/tts/voice_design_service.hpp"

#include <chrono>
#include <format>

#include "core/audio/post_process.hpp"
#include "core/audio/wav.hpp"
#include "core/log/log.hpp"
#include "core/text.hpp"
#include "core/tts/blend_chooser.hpp"

namespace ulana {

std::string_view design_kind_name(DesignKind k) {
  switch (k) {
    case DesignKind::Missing: return "missing";
    case DesignKind::Regenerate: return "regenerate";
    case DesignKind::BlendEditor: return "blend_editor";
  }
  return "missing";
}

VoiceDesignService::VoiceDesignService(Deps deps) : deps_(std::move(deps)), worker_(deps_.threads) {}

VoiceDesignService::~VoiceDesignService() { cancel_.cancel(); }

std::string VoiceDesignService::key(std::string_view game, std::string_view name) {
  return std::string(game) + "/" + fold_name(name);
}

bool VoiceDesignService::designing(std::string_view game_id, std::string_view voice_name) const {
  return waiters_.contains(key(game_id, voice_name));
}

void VoiceDesignService::cancel_all() {
  cancel_.cancel();
  cancel_ = CancelToken{};
}

IVoiceDesigner* VoiceDesignService::designer(const std::string& id) {
  auto it = designers_.find(id);
  if (it != designers_.end()) return it->second.get();
  auto d = deps_.factory ? deps_.factory(id) : nullptr;
  if (!d) return nullptr;
  auto* raw = d.get();
  designers_[id] = std::move(d);
  auto presets = raw->presets();
  if (!presets.empty() && deps_.post) deps_.post(UiTask{[this, presets] { presets_ = presets; }});
  return raw;
}

void VoiceDesignService::warm(std::string designer_id) {
  worker_.post([this, designer_id] { designer(designer_id); });
}

void VoiceDesignService::request(DesignJobRequest r, std::function<void(const DesignOutcome&)> done) {
  const std::string k = key(r.game_id, r.voice_name);
  auto [it, fresh] = waiters_.try_emplace(k);
  if (done) it->second.push_back(std::move(done));
  if (!fresh) return;  // already designing this voice: just wait for it
  log::info("design", "designing voice '{}' for {} ({}, {})", r.voice_name, r.facts.name, r.designer_id, design_kind_name(r.kind));
  const CancelToken cancel = cancel_;
  worker_.post([this, r = std::move(r), k, cancel] {
    DesignOutcome out = run(r, cancel);
    if (deps_.post) {
      deps_.post(UiTask{[this, k, out] {
        auto w = waiters_.find(k);
        if (w == waiters_.end()) return;
        auto callbacks = std::move(w->second);
        waiters_.erase(w);
        for (auto& cb : callbacks) cb(out);
      }});
    }
  });
}

DesignOutcome VoiceDesignService::run(const DesignJobRequest& r, const CancelToken& cancel) {
  DesignOutcome out;
  out.voice_name = r.voice_name;
  const auto t0 = std::chrono::steady_clock::now();
  IVoiceDesigner* d = designer(r.designer_id);
  if (!d) {
    out.error = "no voice designer '" + r.designer_id + "'";
    return out;
  }
  DesignRequest req;
  req.voice_name = r.voice_name;
  req.facts = r.facts;
  req.language = r.language;
  req.seed = r.kind == DesignKind::Regenerate
                 ? regenerate_seed(r.voice_name, std::chrono::duration_cast<std::chrono::nanoseconds>(
                                                     deps_.clock.wall_now().time_since_epoch())
                                                     .count())
                 : design_seed(r.voice_name);
  req.root = deps_.root;
  req.model_dir = deps_.model_dir ? deps_.model_dir(r.designer_id) : std::filesystem::path();
  DesignedVoiceDescription desc;
  desc.voice_name = r.voice_name;
  desc.designer = r.designer_id;
  const std::string model = d->model_id();
  const auto at = model.rfind('@');
  desc.model_id = at == std::string::npos ? model : model.substr(0, at);
  desc.model_revision = at == std::string::npos ? std::string() : model.substr(at + 1);
  desc.seed = req.seed;
  desc.kind = std::string(design_kind_name(r.kind));
  desc.first_character = r.facts;
  desc.ulana_version = deps_.ulana_version;
  if (r.designer_id == "kokoro") {
    req.blend = r.blend ? *r.blend : choose_blend(r.voice_name, r.facts, r.language, d->presets(), r.profile, req.seed);
    if (req.blend->presets.empty()) {
      out.error = "no Kokoro preset voice for this language and gender";
      return out;
    }
    req.language = req.blend->language;
    desc.blend = req.blend;
    desc.fallbacks_used = req.blend->fallbacks_used;
  } else {
    req.description = r.description;
    desc.description = r.description;
  }
  desc.language = req.language;

  auto audio = d->design(req, cancel);
  if (!audio) {
    out.error = std::string(tts_error_name(audio.error().code)) + (audio.error().detail.empty() ? "" : ": " + audio.error().detail);
    log::warn("design", "voice '{}' could not be designed: {}", r.voice_name, out.error);
    return out;
  }
  // A reference clip starts and ends close to the speech (0.1 s / 0.2 s kept) at the usual
  // loudness: cloning engines then see the voice, not seconds of silence.
  {
    PostProcessSettings pp;
    pp.tail_s = 0.2;
    auto trimmed = post_process(*audio, pp);
    if (!trimmed.audio.empty()) *audio = std::move(trimmed.audio);
  }
  desc.created = std::format("{:%FT%TZ}", std::chrono::floor<std::chrono::seconds>(deps_.clock.wall_now()));

  // Files: .json first, then .wav.
  const std::string stem = voice_file_stem(r.voice_name) + (r.kind == DesignKind::Regenerate ? ".new" : "");
  const auto json_file = r.designed_dir / path_from_utf8(stem + ".json");
  const auto wav_file = r.designed_dir / path_from_utf8(stem + ".wav");
  if (!deps_.fs.create_directories(r.designed_dir, "design") ||
      !deps_.fs.write_atomic(json_file, designed_to_json(desc), "design") ||
      !deps_.fs.write_atomic(wav_file, encode_wav_pcm16(*audio), "design")) {
    out.error = "the designed voice could not be saved in " + to_utf8(r.designed_dir);
    return out;
  }
  out.ok = true;
  out.voice = VoiceRef{r.voice_name, wav_file, VoiceSource::Designed};
  out.description = desc;
  out.design_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
  log::info("design", "voice '{}' designed in {:.0f} ms -> {}", r.voice_name, out.design_ms, to_utf8(wav_file));
  return out;
}

bool VoiceDesignService::has_candidate(const std::filesystem::path& dir, std::string_view name) const {
  return deps_.fs.exists(dir / path_from_utf8(voice_file_stem(name) + ".new.wav"));
}

bool VoiceDesignService::keep(const std::filesystem::path& dir, std::string_view name) {
  const std::string stem = voice_file_stem(name);
  const auto prev = dir / ".previous";
  if (!has_candidate(dir, name)) return false;
  (void)deps_.fs.create_directories(prev, "design");
  for (const char* ext : {".json", ".wav"}) {
    const auto cur = dir / path_from_utf8(stem + ext);
    const auto old = prev / path_from_utf8(stem + ext);
    if (deps_.fs.exists(old)) (void)deps_.fs.remove(old, "design");
    if (deps_.fs.exists(cur)) (void)deps_.fs.rename(cur, old, "design");
  }
  bool ok = true;
  for (const char* ext : {".json", ".wav"}) {
    ok = deps_.fs.rename(dir / path_from_utf8(stem + ".new" + ext), dir / path_from_utf8(stem + ext), "design").has_value() && ok;
  }
  log::info("design", "kept the regenerated voice '{}' (the previous one is in .previous/)", std::string(name));
  return ok;
}

bool VoiceDesignService::discard(const std::filesystem::path& dir, std::string_view name) {
  const std::string stem = voice_file_stem(name);
  bool any = false;
  for (const char* ext : {".new.json", ".new.wav"}) {
    const auto f = dir / path_from_utf8(stem + ext);
    if (deps_.fs.exists(f)) any = deps_.fs.remove(f, "design").has_value() || any;
  }
  return any;
}

}  // namespace ulana
