#include "platform/win32/keyboard_hook.hpp"

#include "core/input/dead_keys.hpp"
#include "core/log/log.hpp"
#include "platform/win32/scancodes.hpp"
#include "platform/win32/win_util.hpp"

namespace ulana::win32 {

namespace {
KeyboardHook* g_hook = nullptr;  // the LL hook has no user pointer

bool is_editing_key(std::string_view code) {
  // Arrows, Tab, Delete, Home and End move in the participants panel and in the text box.
  return code == "Enter" || code == "NumpadEnter" || code == "Escape" || code == "Backspace" || code == "Tab" ||
         code == "Delete" || code == "ArrowUp" || code == "ArrowDown" || code == "ArrowLeft" || code == "ArrowRight" ||
         code == "Home" || code == "End";
}
}  // namespace

KeyboardHook::KeyboardHook(MpscQueue<UiMessage>& queue) : queue_(queue) {}

KeyboardHook::~KeyboardHook() { stop(); }

bool KeyboardHook::start() {
  g_hook = this;
  started_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  thread_ = std::thread([this] { thread_main(); });
  WaitForSingleObject(started_, 5000);
  CloseHandle(started_);
  started_ = nullptr;
  return ok_;
}

void KeyboardHook::stop() {
  if (!thread_.joinable()) return;
  PostThreadMessageW(thread_id_, WM_QUIT, 0, 0);
  thread_.join();
  if (g_hook == this) g_hook = nullptr;
}

void KeyboardHook::thread_main() {
  thread_id_ = GetCurrentThreadId();
  MSG msg;
  PeekMessageW(&msg, nullptr, WM_USER, WM_USER, PM_NOREMOVE);  // create the message queue
  hook_ = SetWindowsHookExW(WH_KEYBOARD_LL, proc, GetModuleHandleW(nullptr), 0);
  ok_ = hook_ != nullptr;
  if (!ok_) log::error("input", "keyboard hook could not be installed: {}", last_error_text());
  SetEvent(started_);
  if (!ok_) return;
  while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }
  UnhookWindowsHookEx(hook_);
  hook_ = nullptr;
}

void KeyboardHook::publish(const CaptureSnapshot& snapshot) {
  auto copy = std::make_shared<const CaptureSnapshot>(snapshot);
  std::lock_guard lock(mutex_);
  snapshot_ = std::move(copy);
}

std::string KeyboardHook::key_label(std::string_view code) {
  auto scan = scancode_from_code(code);
  if (!scan) return std::string(code);
  LONG lparam = static_cast<LONG>((*scan & 0xFF) << 16);
  if (*scan & 0xE000) lparam |= 1 << 24;
  wchar_t buf[64] = {};
  const int n = GetKeyNameTextW(lparam, buf, 64);
  if (n <= 0) return std::string(code);
  return narrow(std::wstring_view(buf, static_cast<size_t>(n)));
}

LRESULT CALLBACK KeyboardHook::proc(int code, WPARAM wp, LPARAM lp) {
  KeyboardHook* self = g_hook;
  if (code == HC_ACTION && self) {
    const auto* k = reinterpret_cast<const KBDLLHOOKSTRUCT*>(lp);
    if (!(k->flags & LLKHF_INJECTED) && self->handle(wp, *k)) return 1;  // swallowed
  }
  return CallNextHookEx(nullptr, code, wp, lp);
}

bool KeyboardHook::held(int vk) const {
  return mod_down_[vk & 0xFF] || (GetAsyncKeyState(vk) & 0x8000) != 0;
}

bool KeyboardHook::handle(WPARAM wp, const KBDLLHOOKSTRUCT& k) {
  switch (k.vkCode) {  // before anything else: also for keys that are then swallowed
    case VK_LSHIFT: case VK_RSHIFT: case VK_LCONTROL: case VK_RCONTROL: case VK_LMENU: case VK_RMENU:
      mod_down_[k.vkCode & 0xFF] = wp == WM_KEYDOWN || wp == WM_SYSKEYDOWN;
      break;
    default: break;
  }
  std::uint16_t scan = static_cast<std::uint16_t>(k.scanCode & 0xFF);
  if (k.flags & LLKHF_EXTENDED) scan |= 0xE000;
  // Right Shift sometimes arrives with the extended flag; NumLock is extended, Pause is not.
  if (k.vkCode == VK_RSHIFT) scan = 0x36;
  auto name = code_from_scancode(scan);
  if (!name) return false;

  std::shared_ptr<const CaptureSnapshot> snap;
  {
    std::lock_guard lock(mutex_);
    snap = snapshot_;
  }
  const bool down = wp == WM_KEYDOWN || wp == WM_SYSKEYDOWN;
  KeyInput in;
  in.code = *name;
  in.down = down;
  // The right Alt key is Alt Gr. On layouts that have one, Windows adds a fake left Ctrl to it: while
  // right Alt is held, left Ctrl is not counted (Ctrl + Alt Gr is right Ctrl + right Alt).
  in.altgr = held(VK_RMENU);
  in.ctrl = held(VK_RCONTROL) || (held(VK_LCONTROL) && !in.altgr);
  in.shift = held(VK_LSHIFT) || held(VK_RSHIFT);
  in.alt = held(VK_LMENU) || ((k.flags & LLKHF_ALTDOWN) && !in.altgr);
  // Auto-repeat: the async state already says "down" for the key itself.
  in.repeat = down && (GetAsyncKeyState(static_cast<int>(k.vkCode)) & 0x8000) != 0;
  if (std::string_view(*name).starts_with("Control")) in.ctrl = false;
  if (std::string_view(*name).starts_with("Shift")) in.shift = false;
  if (std::string_view(*name).starts_with("Alt")) in.alt = in.altgr = false;

  const KeyDecision d = router_.route(*snap, in);

  if (d.hotkey_action) queue_.push(HotkeyEvent{*d.hotkey_action, d.hotkey_down});
  if (d.to_recorder) queue_.push(KeyEvent{std::string(*name), true, false, in.ctrl, in.shift, in.alt, in.altgr});
  if (d.to_history && down) queue_.push(KeyEvent{std::string(*name), true, in.repeat, in.ctrl, in.shift, in.alt, in.altgr});
  if (d.to_textbox && down) {
    if (is_editing_key(*name)) {
      pending_dead_ = 0;
      queue_.push(KeyEvent{std::string(*name), true, in.repeat, in.ctrl, in.shift, in.alt, in.altgr});
    } else {
      // Characters with the game thread's keyboard layout (AZERTY...). Modifier state from the
      // hook's own record and the async key state: the hook thread's own state is not the game's
      //, and a swallowed modifier is in neither of Windows' states.
      BYTE state[256] = {};
      for (int vk : {VK_LSHIFT, VK_RSHIFT, VK_LCONTROL, VK_RCONTROL, VK_LMENU, VK_RMENU})
        if (held(vk)) state[vk] = 0x80;
      if (state[VK_LSHIFT] || state[VK_RSHIFT]) state[VK_SHIFT] = 0x80;
      if (state[VK_LCONTROL] || state[VK_RCONTROL]) state[VK_CONTROL] = 0x80;
      if (state[VK_LMENU] || state[VK_RMENU]) state[VK_MENU] = 0x80;
      if (GetKeyState(VK_CAPITAL) & 1) state[VK_CAPITAL] = 0x01;
      HKL layout = GetKeyboardLayout(GetWindowThreadProcessId(GetForegroundWindow(), nullptr));
      wchar_t buf[8];
      // Flag 0x4: do not change the kernel keyboard state (dead keys keep working for others).
      // That flag also means Windows never combines a dead key with the next letter: done here.
      const int n = ToUnicodeEx(k.vkCode, k.scanCode, state, buf, 8, 0x4, layout);
      if (n < 0) {
        // A dead key: kept for the next character (a second dead key types the first one).
        std::wstring w;
        if (pending_dead_) w += pending_dead_;
        pending_dead_ = buf[0];
        if (!w.empty()) queue_.push(CharEvent{narrow(w)});
      } else if (n > 0) {
        std::wstring w;
        for (int i = 0; i < n; ++i) {
          if (buf[i] >= 0x20) w += buf[i];
        }
        if (pending_dead_ && !w.empty()) {
          const char32_t c = compose_dead_key(pending_dead_, w[0]);
          if (c != 0) w[0] = static_cast<wchar_t>(c);   // ^ e -> ê
          else if (w[0] == L' ') w[0] = pending_dead_;  // ^ space -> ^
          else w.insert(w.begin(), pending_dead_);      // ^ x -> ^x
          pending_dead_ = 0;
        }
        if (!w.empty()) queue_.push(CharEvent{narrow(w)});
      }
    }
  }
  return d.swallow;
}

}  // namespace ulana::win32
