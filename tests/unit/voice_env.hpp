// App + VoiceSystem test environment with fake engines and devices (voice tests at App level).
#pragma once

#include <mutex>
#include <set>

#include "core/app/app.hpp"
#include "core/audio/fake_audio.hpp"
#include "core/fs/fake_filesystem.hpp"
#include "core/platform/fakes.hpp"
#include "core/stt/fake_stt.hpp"
#include "core/tts/blend_chooser.hpp"
#include "core/tts/fake_tts.hpp"
#include "fake_window_system.hpp"
#include "test_support.hpp"

namespace ulana::test {

inline PlatformCapabilities voice_caps() {
  PlatformCapabilities c;
  c.global_keys = c.key_capture = c.overlay_over_window = c.window_tracking = true;
  c.tray = true;
  c.path_case_insensitive = true;
  c.platform_key = "windows";
  return c;
}

struct VoiceEnv {
  FakeFileSystem fs{true};
  FakeClock clock;
  FakeShell shell;
  FakeWakeTimer timer;
  FakeTray tray;
  FakeSettingsWindow window;
  FakeAudioOutput output;
  FakeMic mic;
  FakeThreadControl threads;
  FakeWindowSystem ws;  // no window unless a test adds one
  std::mutex mu;
  std::vector<UiTask> posted;
  std::shared_ptr<std::set<std::string>> disk = std::make_shared<std::set<std::string>>();
  std::map<std::string, FakeTts*> engines;  // last created per id (owned by the service)
  std::optional<TtsError> qwen_load_error;
  FakeStt* stt = nullptr;
  std::optional<TtsError> design_error;
  int designers = 0;
  VoicePlatform voice;

  VoiceEnv() {
    for (const char* lang : {"english", "french"}) {
      for (const char* f : {"flow_lm_flow.onnx", "flow_lm_main.onnx", "mimi_decoder.onnx", "flow_lm_flow_int8.onnx",
                            "flow_lm_main_int8.onnx", "mimi_decoder_int8.onnx", "mimi_encoder.onnx",
                            "text_conditioner.onnx", "tokenizer.model", "language.tsv"})
        fs.seed(P("D:/ulana/models/pocket_tts/") / lang / f, "x");
    }
    fs.seed(P("D:/ulana/games/generic/game.json"),
            R"({"format":1,"id":"generic","display_name":"Generic","language":"en",)"
            R"("voices":{"defaults":{"male":"MaleDefault","female":"FemaleDefault","narrator":"Narrator"}}})");
    for (const char* v : {"MaleDefault", "FemaleDefault", "Narrator", "Astarion"})
      fs.seed(P("D:/ulana/user/games/generic/voices/") / (std::string(v) + ".wav"), std::string("clip-") + v);
    voice.tts_factory = [this](std::string_view id) -> std::unique_ptr<ITts> {
      auto e = std::make_unique<FakeTts>(std::string(id));
      e->disk_cache = disk;
      if (id == "qwen3") e->load_error = qwen_load_error;
      engines[std::string(id)] = e.get();
      return e;
    };
    voice.stt_factory = [this]() -> std::unique_ptr<IStt> {
      auto s = std::make_unique<FakeStt>();
      stt = s.get();
      return s;
    };
    voice.designer_factory = [this](std::string_view id) -> std::unique_ptr<IVoiceDesigner> {
      auto d = std::make_unique<FakeVoiceDesigner>(std::string(id));
      for (const char* p : {"af_bella", "af_sarah", "am_adam", "am_onyx", "bf_emma", "bm_george", "ff_siwis"})
        d->preset_list.push_back(preset_from_id(p));
      d->design_error = design_error;
      designers++;
      return d;
    };
    voice.output = &output;
    voice.mic = &mic;
    voice.threads = &threads;
    voice.post = [this](UiTask t) {
      std::lock_guard lock(mu);
      posted.push_back(std::move(t));
    };
    voice.hardware_threads = 16;
  }

  App make() {
    return App({.fs = fs, .clock = clock, .caps = voice_caps(), .shell = shell, .timer = timer, .tray = &tray,
                .settings_window = &window, .windows = &ws, .voice = &voice});
  }

  // Runs worker results on the "UI thread" until nothing is left (the TTS worker is waited for).
  void pump(App& app) {
    for (int i = 0; i < 50; ++i) {
      if (app.voice()) {
        app.voice()->tts().wait_idle();
        app.voice()->stt().wait_idle();
        app.voice()->designer().wait_idle();
      }
      std::vector<UiTask> batch;
      {
        std::lock_guard lock(mu);
        batch.swap(posted);
      }
      if (batch.empty()) return;
      for (auto& t : batch) app.handle(t);
    }
  }
  // Advances time, rendering audio and ticking the App.
  void run(App& app, int ms) {
    for (int i = 0; i < ms; i += 5) {
      clock.advance(std::chrono::milliseconds(5));
      output.pull(output.sample_rate() / 200);
      pump(app);
      app.tick();
    }
  }
  bool notified(App& app, std::string_view text) {
    for (const auto& n : app.notifications().history())
      if (n.text.find(text) != std::string::npos) return true;
    return false;
  }
};

}  // namespace ulana::test
