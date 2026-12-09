#include "core/app/tts_bench.hpp"

#include <chrono>
#include <condition_variable>
#include <deque>
#include <format>
#include <mutex>

#include <nlohmann/json.hpp>

#include "core/audio/post_process.hpp"
#include "core/audio/wav.hpp"
#include "core/log/log.hpp"
#include "core/text.hpp"
#include "core/tts/language_plan.hpp"
#include "core/tts/model_catalog.hpp"
#include "core/tts/tts_service.hpp"
#include "core/games/profile_registry.hpp"
#include "core/tts/voice_design_service.hpp"

namespace ulana {

namespace {
// A tiny "UI thread" for the bench: worker results are queued and run here.
class BenchLoop {
 public:
  PostToUi poster() {
    return [this](UiTask t) {
      {
        std::lock_guard lock(mu_);
        tasks_.push_back(std::move(t));
      }
      cv_.notify_one();
    };
  }
  // Runs posted tasks until `done()` is true.
  template <class Done>
  void run_until(Done done) {
    while (!done()) {
      UiTask t;
      {
        std::unique_lock lock(mu_);
        cv_.wait(lock, [this] { return !tasks_.empty(); });
        t = std::move(tasks_.front());
        tasks_.pop_front();
      }
      if (t.run) t.run();
    }
  }

 private:
  std::mutex mu_;
  std::condition_variable cv_;
  std::deque<UiTask> tasks_;
};
}  // namespace

int run_tts_bench(IFileSystem& fs, const Root& root, VoicePlatform& platform, const std::filesystem::path& spec_path,
                  std::string* summary) {
  auto fail = [&](std::string why) {
    if (summary) *summary = "FAIL: " + why;
    log::error("bench", "{}", why);
    return 1;
  };
  auto text = fs.read_text(spec_path);
  if (!text) return fail("cannot read " + to_utf8(spec_path));
  const auto spec = nlohmann::json::parse(*text, nullptr, false);
  if (!spec.is_object() || !spec.contains("items") || !spec["items"].is_array()) return fail("bad spec (needs \"items\")");

  const std::string language = spec.value("language", "en");
  // "engines": ["pocket", "qwen3"] runs the items with each engine in turn in ONE TtsService, as when
  // the engine is switched in a running ULANA. Default: "engine" alone.
  std::vector<std::string> engine_list;
  if (spec.contains("engines") && spec["engines"].is_array()) {
    for (const auto& e : spec["engines"]) engine_list.push_back(e.get<std::string>());
  } else {
    engine_list.push_back(spec.value("engine", "pocket"));
  }
  const int repeat = std::max(1, spec.value("repeat", 2));
  const bool write_wavs = spec.value("write_wavs", true);
  const int threads = resolve_tts_threads(spec.value("threads", 0), spec.value("game_present", false), platform.hardware_threads);
  ModelCatalog catalog(fs, root.root() / "models");
  const LanguageInfo* info = language_info(language);
  if (!info || info->pocket_folder.empty()) return fail("language not spoken by PocketTTS.cpp: " + language);

  BenchLoop loop;
  std::vector<std::string> notices;
  TtsService tts({fs, loop.poster(), platform.tts_factory, platform.threads, root.user_root(),
                  [&](const std::string& n) { notices.push_back(n); }});
  // Not under user/temp: ULANA empties temp at every start, and the WAVs are listened to later.
  const auto out_dir = root.user_root() / "bench";
  (void)fs.create_directories(out_dir, "bench");
  std::string csv = "engine,run,item,voice,chars,first_sound_ms,prepare_ms,synth_ms,audio_s,prepared_now,from_disk_cache,rms_db,error\n";
  std::string s;
  int errors = 0;
  for (const std::string& engine : engine_list) {
  TtsService::LoadRequest req;
  req.engine_id = engine;
  req.options.language = language;
  req.options.model_dir = engine == "qwen3" ? catalog.qwen3_dir() : catalog.pocket_dir(info->pocket_folder);
  req.options.root = root.root();
  req.options.threads = threads;
  req.options.precision = spec.value("precision", "fp32");
  req.model_id = engine == "qwen3" ? catalog.qwen3_model_id() : catalog.pocket_model_id(info->pocket_folder);
  const auto load_t0 = std::chrono::steady_clock::now();
  tts.load(req);
  loop.run_until([&] { return tts.state().status == EngineStatus::Ready || tts.state().status == EngineStatus::Failed; });
  const double load_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - load_t0).count();
  if (tts.state().status != EngineStatus::Ready) return fail("engine did not start: " + tts.state().error);

  log::info("bench", "engine {} loaded in {:.0f} ms", engine, load_ms);
  PostProcessSettings post;
  for (int run = 1; run <= repeat; ++run) {
    int index = 0;
    for (const auto& item : spec["items"]) {
      ++index;
      const std::string voice_text = item.value("voice", "");
      const std::string line = item.value("text", "");
      std::filesystem::path vp = path_from_utf8(voice_text);
      if (vp.is_relative()) vp = root.root() / vp;
      VoiceRef voice{to_utf8(vp.stem()), vp, VoiceSource::User};
      std::optional<SynthOutcome> out;
      const auto t0 = std::chrono::steady_clock::now();
      tts.synthesize({static_cast<std::uint64_t>(index), line, voice, kTtsSampleRate, post}, [&](SynthOutcome o) { out = std::move(o); });
      loop.run_until([&] { return out.has_value(); });
      const double first_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
      double rms = -100;
      std::string err;
      if (out->error) {
        ++errors;
        err = std::string(tts_error_name(out->error->code));
      } else if (out->audio) {
        rms = post_process(*out->audio, post).speech_rms_db;  // loudness of the speech frames
        const std::string prefix = engine_list.size() > 1 ? engine + "_" : std::string();
        if (write_wavs)
          (void)fs.write_atomic(out_dir / std::format("{}run{}_item{:02}.wav", prefix, run, index), encode_wav_pcm16(*out->audio), "bench");
      }
      csv += std::format("{},{},{},{},{},{:.1f},{:.1f},{:.1f},{:.3f},{},{},{:.2f},{}\n", engine, run, index, voice.name, line.size(), first_ms,
                         out->stats.prepare_ms, out->stats.synth_ms, out->stats.audio_s, out->stats.voice_prepared_now ? 1 : 0,
                         out->stats.voice_from_disk_cache ? 1 : 0, rms, err);
    }
  }
  s += std::format("{}engine {} ({}, {} threads) loaded in {:.0f} ms; {} line(s) x {} run(s); {} error(s) so far",
                   s.empty() ? "" : "; ", tts.state().engine_id, language, threads, load_ms, spec["items"].size(), repeat, errors);
  }
  (void)fs.write_atomic(out_dir / "results.csv", csv, "bench");
  (void)fs.write_atomic(out_dir / "results.txt", s + "\n", "bench");
  if (summary) *summary = s;
  log::info("bench", "{}", s);
  return errors == 0 ? 0 : 2;
}

}  // namespace ulana

namespace ulana {

int run_design_voices(IFileSystem& fs, const IClock& clock, const Root& root, VoicePlatform& platform,
                      const std::filesystem::path& spec_path, std::string* summary) {
  auto text = fs.read_text(spec_path);
  if (!text) return 1;
  const auto spec = nlohmann::json::parse(*text, nullptr, false);
  if (!spec.is_object() || !spec.contains("voices") || !spec.contains("output")) return 1;
  std::filesystem::path out = path_from_utf8(spec["output"].get<std::string>());
  if (out.is_relative()) out = root.root() / out;
  ModelCatalog catalog(fs, root.root() / "models");
  BenchLoop loop;
  VoiceDesignService design({fs, clock, loop.poster(), platform.designer_factory, platform.threads, root.root(),
                             [&](std::string_view id) { return id == "qwen3" ? catalog.qwen3_dir() : catalog.kokoro_dir(); },
                             ULANA_VERSION});
  // The profile's Kokoro preferences (voices.kokoro_presets) shape the blends of its races.
  ProfileVoices profile_voices;
  if (spec.contains("profile")) {
    const auto reg = ProfileRegistry::load(fs, root.profiles_dir(), root.user_profiles_dir(), "windows", ulana_catalog(), {}, nullptr);
    if (const GameProfile* gp = reg.find(spec["profile"].get<std::string>())) profile_voices = gp->voices;
  }
  int done = 0, failed = 0;
  const int total = static_cast<int>(spec["voices"].size());
  for (const auto& v : spec["voices"]) {
    DesignJobRequest r;
    r.game_id = "ship";
    r.designed_dir = out;
    r.voice_name = v.value("name", "");
    r.facts.name = r.voice_name;
    r.facts.race = v.value("race", "");
    r.facts.gender = parse_gender(v.value("gender", ""));
    r.language = spec.value("language", "en");
    r.designer_id = spec.value("designer", "kokoro");
    r.profile = profile_voices;
    design.request(std::move(r), [&](const DesignOutcome& o) {
      ++done;
      if (!o.ok) ++failed;
      log::info("design", "{}: {}", o.voice_name, o.ok ? "ok" : o.error);
    });
  }
  loop.run_until([&] { return done >= total; });
  const std::string s = std::format("{} voice(s) designed into {}, {} failed", done - failed, to_utf8(out), failed);
  if (summary) *summary = s;
  log::info("design", "{}", s);
  return failed == 0 ? 0 : 2;
}

}  // namespace ulana
