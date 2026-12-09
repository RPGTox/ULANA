// ULANA.exe entry point (Windows). Creates the Win32 platform objects, the OS-free App, and runs
// the UI loop.
#include <windows.h>

#include <shellapi.h>

#include "core/app/app.hpp"
#include "core/app/scenario_runner.hpp"
#include "core/app/tts_bench.hpp"
#include "core/config/catalog.hpp"
#include "core/text.hpp"
#include "core/clock.hpp"
#include "core/log/log.hpp"
#include "platform/win32/d3d_device.hpp"
#include "platform/win32/keyboard_hook.hpp"
#include "platform/win32/overlay_window.hpp"
#include "platform/win32/settings_window.hpp"
#include "platform/win32/single_instance.hpp"
#include "platform/win32/tray.hpp"
#include "platform/win32/ui_loop.hpp"
#include "platform/win32/win_filesystem.hpp"
#include "platform/win32/win_network.hpp"
#include "platform/win32/win_platform.hpp"
#include "platform/win32/win_window_system.hpp"
#ifdef ULANA_WITH_ENGINES
#include <thread>

#include "engines/kokoro_designer.hpp"
#include "engines/miniaudio_mic.hpp"
#include "engines/miniaudio_output.hpp"
#include "engines/curl_downloader.hpp"
#include "engines/curl_llm_client.hpp"
#include "engines/onnx_privacy.hpp"
#include "engines/pocket_tts_engine.hpp"
#include "engines/espeak_phonemizer.hpp"
#include "engines/sphinx_aligner.hpp"
#include "engines/qwen_tts_engine.hpp"
#include "engines/whisper_stt.hpp"
#endif

using namespace ulana;

#ifdef ULANA_WITH_ENGINES
namespace {
VoicePlatform make_voice_platform(win32::WinThreadControl& threads, engines::MiniaudioOutput* output) {
  engines::disable_onnx_telemetry();  // before any engine creates the ONNX Runtime environment
  VoicePlatform voice;
  const engines::SetEnv set_env = [](const char* name, const char* value) { _putenv_s(name, value); };
  voice.tts_factory = [set_env](std::string_view id) -> std::unique_ptr<ITts> {
    if (id == "pocket") return std::make_unique<engines::PocketTtsEngine>();
    if (id == "qwen3") return std::make_unique<engines::QwenTtsEngine>(set_env);
    return nullptr;
  };
  voice.stt_factory = []() -> std::unique_ptr<IStt> { return std::make_unique<engines::WhisperStt>(); };
  voice.designer_factory = [set_env](std::string_view id) -> std::unique_ptr<IVoiceDesigner> {
    if (id == "kokoro") return std::make_unique<engines::KokoroDesigner>(win32::exe_dir() / "models" / "kokoro");
    if (id == "qwen3") return std::make_unique<engines::QwenVoiceDesigner>(win32::exe_dir() / "models" / "qwen3_tts", set_env);
    return nullptr;
  };
  // Phoneme timings (.ulana.ls) from <root>/aligner; espeak-ng (shared with Kokoro) for unknown words.
  voice.aligner_factory = [](IFileSystem& fs, const std::filesystem::path& aligner_root) -> std::unique_ptr<lipsync::IPhonemeAligner> {
    return std::make_unique<engines::SphinxAligner>(fs, aligner_root, std::make_shared<engines::EspeakPhonemizer>(win32::exe_dir()));
  };
  voice.output = output;
  voice.threads = &threads;
  voice.hardware_threads = std::max(2u, std::thread::hardware_concurrency());
  return voice;
}

// `ULANA.exe --tts-bench <spec.json>`: headless, no single-instance check, no window.
int run_bench(const std::filesystem::path& spec, bool design) {
  win32::RealFileSystem fs;
  SystemClock clock;
  auto root = resolve_root(fs, win32::exe_dir());
  if (!root) return 2;
  fs.set_write_policy(root->write_policy(true));
  log::init(fs, clock, root->logs_dir(), log::Level::info);
  win32::WinThreadControl threads;
  VoicePlatform voice = make_voice_platform(threads, nullptr);
  std::string summary;
  const auto file = spec.is_relative() ? root->root() / spec : spec;
  const int code = design ? run_design_voices(fs, clock, *root, voice, file, &summary) : run_tts_bench(fs, *root, voice, file, &summary);
  log::shutdown();
  return code;
}
// `ULANA.exe --scenario <file.json> [--runs N] [--model-tag <tag>] [--voices]`: headless,
// no window; prints to the console it was started from.
int run_scenario_cli(int argc, LPWSTR* argv) {
  const std::filesystem::path spec(argv[2]);
  ScenarioOptions options;
  for (int i = 3; i < argc; ++i) {
    const std::wstring_view a(argv[i]);
    if (a == L"--runs" && i + 1 < argc) options.runs = std::max(1, _wtoi(argv[++i]));
    else if (a == L"--model-tag" && i + 1 < argc) options.model_tag = to_utf8(std::filesystem::path(argv[++i]));
    else if (a == L"--voices") options.voices = true;
  }
  if (AttachConsole(ATTACH_PARENT_PROCESS)) {
    FILE* f = nullptr;
    freopen_s(&f, "CONOUT$", "w", stdout);
  }
  win32::RealFileSystem fs;
  SystemClock clock;
  auto root = resolve_root(fs, win32::exe_dir());
  if (!root) return 2;
  fs.set_write_policy(root->write_policy(true));
  log::init(fs, clock, root->logs_dir(), log::Level::info);
  SecretStore secrets(fs, root->secrets_dir());
  secrets.load_all();
  std::vector<std::string> problems;
  const PlatformCapabilities caps = win32::capabilities();
  const ProfileRegistry profiles =
      ProfileRegistry::load(fs, root->profiles_dir(), root->user_profiles_dir(), caps.platform_key, ulana_catalog(), win32::env_lookup, &problems);
  engines::CurlLlmClient llm;
  ScenarioContext ctx{fs, clock, *root, llm, &profiles, &secrets};
  ctx.idle = [] { std::this_thread::sleep_for(std::chrono::milliseconds(20)); };
  ctx.print = [](const std::string& line) {
    std::fputs(line.c_str(), stdout);
    std::fputc('\n', stdout);
    std::fflush(stdout);
  };
  const std::filesystem::path file = spec.is_relative() ? std::filesystem::current_path() / spec : spec;
  const ScenarioResult res = run_scenario(ctx, file, options);
  log::shutdown();
  return res.exit_code;
}
}  // namespace
#endif

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
#ifdef ULANA_WITH_ENGINES
  {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv && argc >= 3 && (std::wstring_view(argv[1]) == L"--tts-bench" || std::wstring_view(argv[1]) == L"--design-voices")) {
      const bool design = std::wstring_view(argv[1]) == L"--design-voices";
      const std::filesystem::path spec(argv[2]);
      LocalFree(argv);
      return run_bench(spec, design);
    }
    if (argv && argc >= 3 && std::wstring_view(argv[1]) == L"--scenario") {
      const int code = run_scenario_cli(argc, argv);
      LocalFree(argv);
      return code;
    }
    if (argv) LocalFree(argv);
  }
#endif
  // One client per user session: a second start hands over and exits.
  win32::SingleInstance single;
  if (!single.acquire()) {
    if (!single.signal_existing()) {
      // The running ULANA could not be reached: typically it runs as administrator and Windows
      // blocks messages from a normal program to it (UIPI). Never exit silently.
      win32::WinShell().fatal_message(
          "ULANA is already running",
          "Another ULANA is already running but could not be brought forward (it may run as administrator).\n\n"
          "Quit it from its tray icon, then start ULANA again.");
    }
    return 0;
  }

  win32::RealFileSystem fs;
  SystemClock clock;
  win32::WinShell shell;
  win32::UiLoop loop;
  if (!loop.create(instance)) {
    shell.fatal_message("ULANA cannot start", "The message window could not be created.");
    return 3;
  }
  win32::D3dDevice d3d;
  if (!d3d.create()) {
    shell.fatal_message("ULANA cannot start", "Direct3D 11 is not available on this computer.");
    return 3;
  }
  win32::WinTray tray;
  const bool tray_ok = tray.create(instance, loop.queue());
  win32::SettingsWindow settings(instance, d3d);
  loop.add_renderable(&settings);
  win32::WinWindowSystem windows(loop.queue());
  win32::OverlayWindow overlay(instance, d3d);
  const bool overlay_ok = overlay.create(win32::exe_dir() / "fonts");
  if (overlay_ok) loop.add_renderable(&overlay);
  // Window-focus mode: the overlay's own text field reports through the UI queue (never calls the
  // App while it renders).
  overlay.view().on_focus_text_submitted = [&loop](const std::string& t) { loop.queue().push(FocusTextSubmitted{t}); };
  overlay.view().on_focus_text_cancelled = [&loop] { loop.queue().push(FocusTextCancelled{}); };
  overlay.view().history().on_closed = [&loop] { loop.queue().push(HistoryClosed{}); };
  overlay.view().participants().on_key = [&loop](const KeyEvent& k) { loop.queue().push(k); };
  overlay.view().participants().on_char = [&loop](const std::string& c) { loop.queue().push(CharEvent{c}); };
  win32::KeyboardHook keyboard(loop.queue());
  const bool keyboard_ok = keyboard.start();

  // Voices and audio devices (src/engines). Workers report through the UI queue.
  win32::WinThreadControl thread_control;
  VoicePlatform voice;
#ifdef ULANA_WITH_ENGINES
  engines::MiniaudioOutput audio_output;
  engines::MiniaudioMic mic;
  voice = make_voice_platform(thread_control, &audio_output);
  voice.mic = &mic;
  voice.post = [&loop](UiTask t) { loop.queue().push(std::move(t)); };
  // The language model connection.
  engines::CurlLlmClient llm_client;
  // Model downloads (TTS / STT tabs, start screen).
  engines::CurlDownloader downloader;
#endif

  PlatformCapabilities caps = win32::capabilities();
  caps.tray = tray_ok;
  caps.overlay_over_window = overlay_ok;
  caps.global_keys = keyboard_ok;
  caps.key_capture = keyboard_ok;
  win32::WinNetwork network;  // The game protocol's loopback listener and folder watcher
  App app({.fs = fs,
           .clock = clock,
           .caps = caps,
           .shell = shell,
           .timer = loop,
           .tray = tray_ok ? &tray : nullptr,
           .settings_window = &settings,
           .overlay = overlay_ok ? &overlay : nullptr,
           .windows = &windows,
           .keyboard = keyboard_ok ? &keyboard : nullptr,
           .env = win32::env_lookup,
#ifdef ULANA_WITH_ENGINES
           .voice = &voice,
           .llm = &llm_client,
#endif
           .post = [&loop](UiTask t) { loop.queue().push(std::move(t)); },
#ifdef ULANA_WITH_ENGINES
           .downloader = &downloader,
#endif
           .network = &network,
  });
  settings.set_app(&app);
  tray.set_window_provider([&] { return app.window_candidates(); });
  auto started = app.start(win32::exe_dir());
  if (!started.ok) return started.exit_code;
#ifdef ULANA_WITH_ENGINES
  engines::log_onnx_telemetry();  // switched off before the log was open (make_voice_platform)
#endif

  const int code = loop.run([&](const UiMessage& m) { app.handle(m); }, [&] { app.tick(); });
  settings.destroy();  // saves its rect into app.ini before the App flushes
  app.shutdown();
  keyboard.stop();  // never leave the low-level hook behind
  windows.untrack();
  overlay.destroy();
  tray.destroy();
  return code;
}
