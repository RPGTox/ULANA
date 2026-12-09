// IOverlay and the OverlayModel it draws. The platform window draws ui/OverlayView with this model.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "core/notify/notification_center.hpp"
#include "core/platform/services.hpp"

namespace ulana {

enum class Anchor { top_left, top_center, top_right, center, bottom_left, bottom_center, bottom_right };

struct ElementStyle {
  bool enabled = true;
  Anchor anchor = Anchor::bottom_center;
  float offset_x = 0;  // % of the client area
  float offset_y = 0;
  float scale = 1.0f;
};

enum class OverlayTheme { dark, light, classic };

struct OverlayStyle {
  float overlay_scale = 1.0f;
  OverlayTheme theme = OverlayTheme::dark;
  float font_size = 18.0f;
  ElementStyle subtitles{true, Anchor::bottom_center, 0, -8, 1};
  ElementStyle status{true, Anchor::top_center, 0, 4, 1};
  ElementStyle textbox{true, Anchor::bottom_center, 0, -20, 1};
  ElementStyle notifications{true, Anchor::top_right, -2, 4, 1};
  ElementStyle mic_indicator{true, Anchor::bottom_right, -2, -4, 1};
  ElementStyle history{true, Anchor::top_left, 2, 10, 1};
  ElementStyle participants{true, Anchor::top_center, 0, 12, 1};
  int history_lines = 12;
};

struct TextBoxState {
  bool open = false;
  bool event_mode = false;  // "Describe an event…"
  bool guard = false;       // first 250 ms: keys ignored
  std::string text;         // UTF-8
  std::size_t cursor = 0;   // byte offset of the caret in `text` (key-capture mode)
  bool focus_mode = false;  // window-focus: ImGui handles the input itself
};

// Overlay history: the current conversation's lines.
struct HistoryLineView {
  enum class Kind { line, event, narration, vanilla, switch_, system };
  Kind kind = Kind::line;
  std::string speaker;
  std::string text;
};
struct HistoryPanelState {
  bool open = false;
  std::vector<HistoryLineView> lines;  // oldest first
  int first = 0;                       // first visible line
  int visible = 12;
  bool focus_mode = false;             // window-focus: the view handles the wheel and Esc
};

// Participants panel: what the overlay draws; the logic is core/manual/manual_panel.
struct PanelRowView {
  enum class Kind { field, participant, action, toggle, info };  // info: a line that cannot be chosen
  Kind kind = Kind::field;
  std::string label;   // "Playing as", "Add", "Shadowheart", "End conversation"...
  std::string text;    // field text (UTF-8), or the toggle state
  std::size_t cursor = std::string::npos;  // caret in `text` (a focused field), npos: at the end
  std::string detail;  // e.g. "reason: ..." while a reason is typed
  bool focused = false;
  bool separator_before = false;  // a line above it (menu: between the participants and the actions)
};
struct PanelSuggestionView {
  std::string name;
  std::string detail;  // "2 rows", race / gender of a row, "met"
  bool selected = false;
};
struct ParticipantsPanelState {
  bool open = false;
  std::string title;     // "Participants", "Add a character", "New character: Old Fisherman", "Which Guard?"
  std::string subtitle;  // "playing as Tav", right of the title
  std::vector<PanelRowView> rows;
  std::vector<PanelSuggestionView> suggestions;  // under the focused field
  std::string message;  // a refusal, in the warning colour
  std::string hint;     // key help on the last line
  bool focus_mode = false;
};

struct OverlayModel {
  OverlayStyle style;
  std::vector<Notification> notifications;
  std::optional<std::string> subtitle_speaker;
  std::optional<std::string> subtitle_text;
  std::optional<std::string> status;
  TextBoxState textbox;
  bool normal_window = false;  // no target: shown as a normal window
  std::string mic_indicator;   // "Listening", "Recording", "Recognising...", "Muted"; empty = hidden
  HistoryPanelState history;
  ParticipantsPanelState participants;
};

class IOverlay {
 public:
  virtual ~IOverlay() = default;
  virtual void attach(WindowId target) = 0;
  virtual void detach() = 0;
  virtual void show_normal_window() = 0;
  virtual void set_visible(bool visible) = 0;
  virtual bool visible() const = 0;
  virtual void set_model(const OverlayModel& model) = 0;
  virtual void set_click_through(bool click_through) = 0;
  virtual void request_focus() = 0;
  virtual void release_focus() = 0;
  // Called when the target window moved/resized/changed DPI.
  virtual void update_geometry() = 0;
  // The overlay's own window (to tell "overlay has the focus" from "game has the focus").
  virtual WindowId window_id() const = 0;
};

}  // namespace ulana
