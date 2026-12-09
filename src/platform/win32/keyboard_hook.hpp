// IKeyboardSource for Windows: one WH_KEYBOARD_LL hook on its
// own input thread (a busy UI thread can never delay it past LowLevelHooksTimeout). For each key
// it asks the core HotkeyRouter what to do with the latest CaptureSnapshot, and posts
// HotkeyEvent / KeyEvent / CharEvent to the UI queue. Never RegisterHotKey: games with an
// exclusive DirectInput keyboard (Skyrim SE) swallow those.
#pragma once

#include <windows.h>

#include <memory>
#include <mutex>
#include <thread>

#include "core/app/messages.hpp"
#include "core/input/hotkey_router.hpp"
#include "core/input/keyboard.hpp"
#include "core/queue.hpp"

namespace ulana::win32 {

class KeyboardHook final : public IKeyboardSource {
 public:
  explicit KeyboardHook(MpscQueue<UiMessage>& queue);
  ~KeyboardHook() override;

  bool start();
  void stop();

  void publish(const CaptureSnapshot& snapshot) override;
  std::string key_label(std::string_view code) override;

 private:
  static LRESULT CALLBACK proc(int code, WPARAM wp, LPARAM lp);
  bool handle(WPARAM wp, const KBDLLHOOKSTRUCT& k);
  void thread_main();

  MpscQueue<UiMessage>& queue_;
  std::thread thread_;
  DWORD thread_id_ = 0;
  HHOOK hook_ = nullptr;
  std::mutex mutex_;
  std::shared_ptr<const CaptureSnapshot> snapshot_ = std::make_shared<CaptureSnapshot>();
  HotkeyRouter router_;  // used by the hook thread only
  // Modifiers held, from the hook's own events (hook thread only): while the text box takes the keys,
  // a swallowed Shift / Ctrl / Alt never reaches Windows' async key state, so capitals were lost.
  bool mod_down_[256] = {};
  wchar_t pending_dead_ = 0;  // a dead key ('^', '¨'...) waiting for its letter (hook thread only)
  bool held(int vk) const;
  HANDLE started_ = nullptr;
  bool ok_ = false;
};

}  // namespace ulana::win32
