// Participants panel of manual mode:
// pure logic on the UI thread. Keys and typed characters come in (key-capture mode through the keyboard hook,
// window-focus mode from the overlay window); engine requests and side effects (the played character's
// name, a personal character to save) go out; the overlay draws view().
//
// One step at a time: each screen has one thing to do and says its keys.
//   Start (no conversation): "Add a character" (the first one starts the conversation); Tab: play as another
//     character; "Who do you play?" first when the game has no player name.
//   Running: a menu (the participants, then Add a character / Remove a character / Play as another character
//     (manual_show_switching) / End the conversation); Up / Down, Enter.
//   Add: a name with suggestions (Up / Down), Enter adds; same-name rows ask "Which Guard?"; an unknown name
//     with manual_create_characters asks race, gender and voice.
//   Remove: pick a participant, then "Reason (optional)". End: "Reason (optional)".
// Every key types in a field (the panel's own hotkey included); Esc goes back one step, then closes. Names are
// refused (with the reason on the panel, nothing posted) when they cannot be folder names, when they are already
// in the conversation, or when a conversation cannot start now.
#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/app/messages.hpp"
#include "core/engine/requests.hpp"
#include "core/input/text_edit.hpp"
#include "core/manual/name_index.hpp"
#include "core/platform/overlay.hpp"

namespace ulana::manual {

// What the panel needs to know about the app, given on every call.
struct PanelContext {
  bool running = false;
  std::vector<std::string> participants;  // display names (running)
  std::string player;                     // the played character (running)
  std::string player_setting;             // the game's player_name setting
  bool show_switching = false;            // manual_show_switching
  bool create_characters = false;         // manual_create_characters
  std::string start_block;                // non-empty: why no conversation can start now (no LLM, conversion...)
  const NameIndex* names = nullptr;
  std::vector<std::string> voices;        // voice names of the game (creation), may be empty
};

struct PersonalCharacter {
  std::string name, race, gender, voice;
};

struct PanelOutput {
  std::vector<engine::RequestBody> requests;
  std::optional<std::string> player_name;     // write the game's player_name setting
  std::optional<PersonalCharacter> save;      // save to the user's personal characters
  bool closed = false;                        // the panel closed itself (Esc)
  bool changed = false;                       // redraw
};

class ManualPanel {
 public:
  enum class Mode { Closed, Start, Running };
  enum class Screen { Menu, Add, PlayAs, PickRemove, Reason, Which, Create };

  void open(const PanelContext& ctx);
  void close();
  bool is_open() const { return mode_ != Mode::Closed; }
  Mode mode() const { return mode_; }
  Screen screen() const { return screen_; }

  PanelOutput on_key(const KeyEvent& key, const PanelContext& ctx);
  PanelOutput on_char(std::string_view utf8, const PanelContext& ctx);
  // The conversation started or ended (snapshot changed): switches the view, keeps the panel open.
  PanelOutput sync(const PanelContext& ctx);

  ParticipantsPanelState view(const PanelContext& ctx) const;

  // Tests / view helpers.
  const std::string& message() const { return message_; }

 private:
  enum class Action { Add, Remove, PlayAs, End };
  enum class Field { Race, Gender, Voice, Save, Create };
  enum class ReasonFor { Remove, End };

  std::vector<Action> menu(const PanelContext& ctx) const;
  TextEdit* edited_text();
  std::vector<Suggestion> suggestions(const PanelContext& ctx) const;
  std::string played(const PanelContext& ctx) const;
  bool refuse(const PanelContext& ctx, const std::string& name, bool as_player);
  void go(Screen s);
  void go_home(const PanelContext& ctx);  // the first screen of the mode
  Screen home(const PanelContext& ctx) const;

  PanelOutput enter(const PanelContext& ctx);
  PanelOutput enter_add(const PanelContext& ctx);
  PanelOutput add(const PanelContext& ctx, const std::string& name, const NameRow* row);
  PanelOutput commit_play_as(const PanelContext& ctx);
  PanelOutput create(const PanelContext& ctx);
  void move(int by, const PanelContext& ctx);

  Mode mode_ = Mode::Closed;
  Screen screen_ = Screen::Add;
  std::size_t menu_focus_ = 0;
  std::string remove_focus_;  // the participant chosen on the Remove screen (by name: rows come and go)
  std::size_t field_focus_ = 0;
  TextEdit name_, play_as_, reason_, race_, gender_, voice_;  // each keeps its own cursor
  bool save_ = true;
  int suggestion_ = -1;  // -1: the typed text itself
  ReasonFor reason_for_ = ReasonFor::End;
  std::string pending_name_;
  std::optional<Suggestion> expanded_;  // several rows share the name: which one
  std::size_t expanded_row_ = 0;
  std::optional<std::string> creating_;  // Name of the character being created
  std::string message_;
};

}  // namespace ulana::manual
