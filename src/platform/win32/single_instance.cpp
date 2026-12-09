#include "platform/win32/single_instance.hpp"

#include "platform/win32/ui_loop.hpp"

namespace ulana::win32 {

SingleInstance::~SingleInstance() {
  if (mutex_) {
    ReleaseMutex(mutex_);
    CloseHandle(mutex_);
  }
}

bool SingleInstance::acquire() {
  mutex_ = CreateMutexW(nullptr, TRUE, L"Local\\ULANA.SingleInstance.v1");
  if (!mutex_) return true;  // cannot tell: do not block the user
  if (GetLastError() == ERROR_ALREADY_EXISTS) {
    CloseHandle(mutex_);
    mutex_ = nullptr;
    return false;
  }
  return true;
}

bool SingleInstance::signal_existing() {
  for (int attempt = 0; attempt < 20; ++attempt) {
    HWND first = FindWindowExW(HWND_MESSAGE, nullptr, kControlClass, nullptr);
    if (first) {
      DWORD pid = 0;
      GetWindowThreadProcessId(first, &pid);
      if (pid) AllowSetForegroundWindow(pid);
      // Fails with ERROR_ACCESS_DENIED when the running ULANA has a higher integrity level (UIPI).
      return PostMessageW(first, WM_APP_ACTIVATE, 0, 0) != 0;
    }
    Sleep(100);
  }
  return false;
}

}  // namespace ulana::win32
