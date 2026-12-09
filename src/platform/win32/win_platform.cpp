#include "platform/win32/win_platform.hpp"

#include <windows.h>
#include <shellapi.h>
#include <shobjidl.h>

#include <format>
#include <vector>

#include "platform/win32/win_util.hpp"

namespace ulana::win32 {

std::filesystem::path exe_dir() {
  std::vector<wchar_t> buf(32768);
  const DWORD n = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
  std::filesystem::path exe(std::wstring(buf.data(), n));
  return exe.parent_path();
}

PlatformCapabilities capabilities() {
  PlatformCapabilities c;
  c.global_keys = true;
  c.key_capture = true;
  c.overlay_over_window = true;
  c.window_tracking = true;
  c.tray = true;
  c.path_case_insensitive = true;
  c.platform_key = "windows";
  // RtlGetVersion gives the real version (GetVersionEx lies without a manifest entry per OS).
  using RtlGetVersionFn = LONG(WINAPI*)(OSVERSIONINFOW*);
  OSVERSIONINFOW vi{};
  vi.dwOSVersionInfoSize = sizeof(vi);
  if (HMODULE ntdll = GetModuleHandleW(L"ntdll.dll")) {
    auto fn = reinterpret_cast<RtlGetVersionFn>(reinterpret_cast<void*>(GetProcAddress(ntdll, "RtlGetVersion")));
    if (fn) fn(&vi);
  }
  const bool pmv2 = AreDpiAwarenessContextsEqual(GetThreadDpiAwarenessContext(), DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
  c.os_description = std::format("Windows {}.{} build {}; DPI awareness: {}", vi.dwMajorVersion, vi.dwMinorVersion,
                                 vi.dwBuildNumber, pmv2 ? "per-monitor v2" : "NOT per-monitor v2 (manifest missing?)");
  return c;
}

std::optional<std::string> env_lookup(std::string_view name) {
  const std::wstring w = widen(name);
  const DWORD n = GetEnvironmentVariableW(w.c_str(), nullptr, 0);
  if (n == 0) return std::nullopt;
  std::wstring value(n, L'\0');
  const DWORD got = GetEnvironmentVariableW(w.c_str(), value.data(), n);
  value.resize(got);
  std::string utf8 = narrow(value);
  for (auto& ch : utf8) {
    if (ch == '\\') ch = '/';  // game.json paths use '/'
  }
  return utf8;
}

std::vector<std::filesystem::path> WinShell::denied_write_roots() const {
  // An imported game may never ask ULANA to write in the system's own folders.
  std::vector<std::filesystem::path> out;
  for (const char* var : {"WINDIR", "SystemRoot", "ProgramFiles", "ProgramFiles(x86)", "ProgramW6432", "ProgramData"})
    if (auto v = env_lookup(var); v && !v->empty()) out.push_back(std::filesystem::path(widen(*v)).lexically_normal());
  return out;
}

namespace {
struct PickJob {
  HWND owner = nullptr;
  std::wstring title, kind, pattern;
  std::optional<std::filesystem::path> result;
  bool folder = false;  // "choose a folder" instead of "open file"
};

// The common item dialog needs a single-threaded COM apartment. The UI thread's COM is multithreaded (miniaudio
// initialises it so for WASAPI), and IFileOpenDialog crashes there: the dialog gets a thread of its own.
DWORD WINAPI pick_thread(void* arg) {
  auto* job = static_cast<PickJob*>(arg);
  const HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
  IFileOpenDialog* dlg = nullptr;
  if (SUCCEEDED(init) && SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg)))) {
    const COMDLG_FILTERSPEC filter[] = {{job->kind.c_str(), job->pattern.c_str()}};
    if (!job->folder) dlg->SetFileTypes(1, filter);
    dlg->SetTitle(job->title.c_str());
    FILEOPENDIALOGOPTIONS opts = 0;
    if (SUCCEEDED(dlg->GetOptions(&opts)))
      dlg->SetOptions(opts | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_DONTADDTORECENT |
                      (job->folder ? FOS_PICKFOLDERS : FOS_FILEMUSTEXIST));
    if (SUCCEEDED(dlg->Show(job->owner))) {
      IShellItem* item = nullptr;
      if (SUCCEEDED(dlg->GetResult(&item))) {
        PWSTR path = nullptr;
        if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
          job->result = std::filesystem::path(path);
          CoTaskMemFree(path);
        }
        item->Release();
      }
    }
    dlg->Release();
  }
  if (SUCCEEDED(init)) CoUninitialize();
  return 0;
}
}  // namespace

static std::optional<std::filesystem::path> run_pick(PickJob job);

std::optional<std::filesystem::path> WinShell::pick_folder(const std::string& title) {
  return run_pick(PickJob{GetActiveWindow(), widen(title), L"", L"", std::nullopt, true});
}

std::optional<std::filesystem::path> WinShell::pick_file(const std::string& title, const std::string& kind,
                                                       const std::string& pattern) {
  return run_pick(PickJob{GetActiveWindow(), widen(title), widen(kind), widen(pattern), std::nullopt, false});
}

static std::optional<std::filesystem::path> run_pick(PickJob job) {
  HANDLE thread = CreateThread(nullptr, 0, pick_thread, &job, 0, nullptr);
  if (!thread) return std::nullopt;
  // Modal to ULANA's window, which lives on this thread: keep dispatching its messages (the dialog disables it and
  // talks to it) until the dialog's thread ends. A WM_QUIT seen meanwhile is posted again afterwards.
  bool quit = false;
  WPARAM quit_code = 0;
  while (MsgWaitForMultipleObjects(1, &thread, FALSE, INFINITE, QS_ALLINPUT) == WAIT_OBJECT_0 + 1) {
    MSG msg;
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
      if (msg.message == WM_QUIT) {
        quit = true;
        quit_code = msg.wParam;
        continue;
      }
      TranslateMessage(&msg);
      DispatchMessageW(&msg);
    }
  }
  CloseHandle(thread);
  if (quit) PostQuitMessage(static_cast<int>(quit_code));
  return job.result;
}

bool WinShell::open_folder(const std::filesystem::path& folder) {
  const auto r = reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", folder.wstring().c_str(), nullptr, nullptr, SW_SHOWNORMAL));
  return r > 32;
}

void WinShell::fatal_message(const std::string& title, const std::string& text) {
  MessageBoxW(nullptr, widen(text).c_str(), widen(title).c_str(), MB_OK | MB_ICONERROR | MB_SETFOREGROUND);
}

bool WinShell::open_url(const std::string& url) {
  if (url.rfind("https://", 0) != 0) return false;  // only web pages, never a program or a file
  const auto r = reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", widen(url).c_str(), nullptr, nullptr, SW_SHOWNORMAL));
  return r > 32;
}

bool WinShell::open_mic_privacy_settings() {
  const auto r = reinterpret_cast<INT_PTR>(
      ShellExecuteW(nullptr, L"open", L"ms-settings:privacy-microphone", nullptr, nullptr, SW_SHOWNORMAL));
  return r > 32;
}

namespace {
// "Deny" in a CapabilityAccessManager consent value (missing value: not denied).
bool consent_denied(HKEY hive, const wchar_t* key) {
  wchar_t value[32] = {};
  DWORD size = sizeof(value);
  if (RegGetValueW(hive, key, L"Value", RRF_RT_REG_SZ, nullptr, value, &size) != ERROR_SUCCESS) return false;
  return _wcsicmp(value, L"Deny") == 0;
}
}  // namespace

bool WinShell::mic_blocked_by_privacy() const {
  // Settings > Privacy & security > Microphone: "Microphone access" (machine), "Let apps access your
  // microphone" (user) and "Let desktop apps access your microphone" (user, NonPackaged).
  const wchar_t* key = L"Software\\Microsoft\\Windows\\CurrentVersion\\CapabilityAccessManager\\ConsentStore\\microphone";
  const wchar_t* desktop =
      L"Software\\Microsoft\\Windows\\CurrentVersion\\CapabilityAccessManager\\ConsentStore\\microphone\\NonPackaged";
  return consent_denied(HKEY_LOCAL_MACHINE, key) || consent_denied(HKEY_CURRENT_USER, key) ||
         consent_denied(HKEY_CURRENT_USER, desktop);
}

void WinThreadControl::lower_current_thread_priority() { SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL); }

}  // namespace ulana::win32
