// Messages delivered to the App on the UI thread (from the platform loop, the tray, the
// keyboard thread, window tracking). Threads talk through the MpscQueue only.
#pragma once

#include <functional>
#include <string>
#include <variant>

#include "core/platform/services.hpp"

namespace ulana {

struct TrayCommand {
  enum class Kind { ToggleOverlay, OpenSettings, AttachWindow, AttachNone, AttachAuto, OpenUserFolder, OpenLogs, ToggleMic, Quit };
  Kind kind = Kind::OpenSettings;
  WindowId window = 0;  // AttachWindow
};

// A second instance was started.
struct ActivateRequest {};

struct WindowEvent {
  enum class Kind { Geometry, Minimized, Restored, Foreground, Destroyed };
  Kind kind = Kind::Geometry;
  WindowId window = 0;
};

// Keyboard: produced by the platform keyboard source.
struct KeyEvent {
  std::string code;  // W3C KeyboardEvent.code name
  bool down = true;
  bool repeat = false;
  bool ctrl = false, shift = false, alt = false;
  bool altgr = false;  // right Alt (Alt Gr); its fake left Ctrl is not counted as ctrl
};
struct CharEvent {
  std::string utf8;
};
struct HotkeyEvent {
  std::string action;  // speak, npc_speak_again, describe_event
  bool down = true;
};
// Window-focus mode: the platform reports whether the game is foreground again (500 ms check).
struct FocusReport {
  bool game_foreground = false;
};

// Window-focus mode: the overlay's own text field was submitted / cancelled (posted by the view).
struct FocusTextSubmitted {
  std::string text;
};
struct FocusTextCancelled {};
// The overlay history was closed in window-focus mode (Esc in the overlay window).
struct HistoryClosed {};

// A result from a worker thread (TTS, voice design, speech recognition, device events), run on
// the UI thread. Workers never touch UI-thread state directly; they post a task that
// carries their result by value.
struct UiTask {
  std::function<void()> run;
};

using UiMessage = std::variant<TrayCommand, ActivateRequest, WindowEvent, KeyEvent, CharEvent, HotkeyEvent, FocusReport,
                               FocusTextSubmitted, FocusTextCancelled, HistoryClosed, UiTask>;

// How a worker posts a task to the UI thread (MpscQueue push + wake; tests collect them).
using PostToUi = std::function<void(UiTask)>;

}  // namespace ulana
