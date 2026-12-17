// Native Linux entry point. The first Linux frontend intentionally starts with the settings
// window and manual mode; game-window overlays and global keyboard capture are optional backends.
#include <algorithm>
#include <cstdlib>
#include <thread>

#include "core/app/app.hpp"
#include "core/clock.hpp"
#include "core/config/catalog.hpp"
#include "engines/curl_downloader.hpp"
#include "engines/curl_llm_client.hpp"
#include "engines/espeak_phonemizer.hpp"
#include "engines/kokoro_designer.hpp"
#include "engines/miniaudio_mic.hpp"
#include "engines/miniaudio_output.hpp"
#include "engines/onnx_privacy.hpp"
#include "engines/pocket_tts_engine.hpp"
#include "engines/qwen_tts_engine.hpp"
#include "engines/sphinx_aligner.hpp"
#include "engines/whisper_stt.hpp"
#include "platform/linux/linux_filesystem.hpp"
#include "platform/linux/linux_network.hpp"
#include "platform/linux/linux_platform.hpp"
#include "platform/linux/linux_settings_window.hpp"
#include "platform/linux/linux_ui_loop.hpp"

namespace {

ulana::VoicePlatform make_voice_platform(ulana::linux_platform::ThreadControl& threads,
                                         ulana::engines::MiniaudioOutput* output,
                                         ulana::PostToUi post) {
  using namespace ulana;
  engines::disable_onnx_telemetry();

  VoicePlatform voice;
  const engines::SetEnv set_env = [](const char* name, const char* value) {
    (void)::setenv(name, value, 1);
  };

  voice.tts_factory = [set_env](std::string_view id) -> std::unique_ptr<ITts> {
    if (id == "pocket") return std::make_unique<engines::PocketTtsEngine>();
    if (id == "qwen3") return std::make_unique<engines::QwenTtsEngine>(set_env);
    return nullptr;
  };
  voice.stt_factory = []() -> std::unique_ptr<IStt> {
    return std::make_unique<engines::WhisperStt>();
  };
  voice.designer_factory = [set_env](std::string_view id) -> std::unique_ptr<IVoiceDesigner> {
    if (id == "kokoro")
      return std::make_unique<engines::KokoroDesigner>(linux_platform::exe_dir() / "models" / "kokoro");
    if (id == "qwen3")
      return std::make_unique<engines::QwenVoiceDesigner>(linux_platform::exe_dir() / "models" / "qwen3_tts", set_env);
    return nullptr;
  };
  voice.aligner_factory = [](IFileSystem& fs, const std::filesystem::path& aligner_root)
      -> std::unique_ptr<lipsync::IPhonemeAligner> {
    auto phonemizer = std::make_shared<engines::EspeakPhonemizer>(linux_platform::exe_dir());
    return std::make_unique<engines::SphinxAligner>(fs, aligner_root, std::move(phonemizer));
  };
  voice.output = output;
  voice.threads = &threads;
  voice.post = std::move(post);
  voice.hardware_threads = std::max(2u, std::thread::hardware_concurrency());
  return voice;
}

}  // namespace

int main() {
  using namespace ulana;

  linux_platform::RealFileSystem fs;
  SystemClock clock;
  linux_platform::Shell shell;
  linux_platform::UiLoop loop;

  std::string error;
  if (!loop.create(&error)) {
    shell.fatal_message("ULANA cannot start", "SDL3 initialization failed: " + error);
    return 3;
  }

  linux_platform::SettingsWindow settings;
  loop.add_renderable(&settings);

  linux_platform::ThreadControl threads;
  engines::MiniaudioOutput audio_output;
  engines::MiniaudioMic microphone;
  PostToUi post = [&loop](UiTask task) { loop.queue().push(std::move(task)); };
  VoicePlatform voice = make_voice_platform(threads, &audio_output, post);
  voice.mic = &microphone;

  engines::CurlLlmClient llm;
  engines::CurlDownloader downloader;
  linux_platform::Network network;

  App app({
      .fs = fs,
      .clock = clock,
      .caps = linux_platform::capabilities(),
      .shell = shell,
      .timer = loop,
      .settings_window = &settings,
      .env = linux_platform::env_lookup,
      .voice = &voice,
      .llm = &llm,
      .post = post,
      .downloader = &downloader,
      .network = &network,
  });

  settings.set_app(&app);
  auto started = app.start(linux_platform::exe_dir());
  if (!started.ok) {
    app.shutdown();
    return started.exit_code;
  }

  engines::log_onnx_telemetry();
  const int result = loop.run(
      [&app](const UiMessage& message) { app.handle(message); },
      [&app] { app.tick(); });

  settings.destroy();
  app.shutdown();
  return result;
}
