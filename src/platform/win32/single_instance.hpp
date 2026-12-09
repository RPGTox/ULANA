// Single instance: named mutex Local\ULANA.SingleInstance.v1 (fixed
// name: two copies in two folders still exclude each other; Local\ = per user session). A second
// instance finds the first one's message-only window and posts WM_APP_ACTIVATE.
#pragma once

#include <windows.h>

namespace ulana::win32 {

class SingleInstance {
 public:
  ~SingleInstance();
  // True when this process is the only ULANA in the session.
  bool acquire();
  // Second instance: lets the first come forward. Waits up to ~2 s for it to finish starting.
  bool signal_existing();

 private:
  HANDLE mutex_ = nullptr;
};

}  // namespace ulana::win32
