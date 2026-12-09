// [Hotkeys] settings, scope game.
// Defaults come from the game profile's "hotkeys" when it has them.
#include "core/config/catalog.hpp"

namespace ulana {

void register_hotkey_settings(Catalog& c) {
  c.set_section_description("Hotkeys", "Framework keys, the same for every game by default (Alt Gr + a letter). Stored as "
                                       "physical key names (KeyU = the key labelled U on a QWERTY keyboard; AltGr = the "
                                       "right Alt key).");
  c.add({.id = "speak_hotkey", .section = "Hotkeys", .tab = Tab::Hotkeys, .scope = Scope::Game,
         .type = SettingType::Hotkey, .name = "Speak (text box)",
         .description = "Opens the text box while the game is in front, in every input mode. Press it again to "
                        "close the box.",
         .default_value = std::string("AltGr+KeyU")});
  // A separate key for the microphone.
  c.add({.id = "talk_hotkey", .section = "Hotkeys", .tab = Tab::Hotkeys, .scope = Scope::Game,
         .type = SettingType::Hotkey, .name = "Talk (microphone)",
         .description = "Push-to-talk: hold it while you speak. Open mic: press it to mute or unmute the microphone.",
         .default_value = std::string("AltGr+KeyI")});
  c.add({.id = "npc_speak_again_hotkey", .section = "Hotkeys", .tab = Tab::Hotkeys, .scope = Scope::Game,
         .type = SettingType::Hotkey, .name = "Let the NPCs speak again",
         .description = "Asks the NPCs to talk again without a new line from you.",
         .default_value = std::string("AltGr+KeyO")});
  c.add({.id = "describe_event_hotkey", .section = "Hotkeys", .tab = Tab::Hotkeys, .scope = Scope::Game,
         .type = SettingType::Hotkey, .name = "Describe an event",
         .description = "Opens the text box to describe something that happens in the game.",
         .default_value = std::string("AltGr+KeyG")});
  // The conversation history in the overlay.
  c.add({.id = "history_hotkey", .section = "Hotkeys", .tab = Tab::Hotkeys, .scope = Scope::Game,
         .type = SettingType::Hotkey, .name = "Conversation history",
         .description = "Shows or hides the lines of the current conversation in the overlay.",
         .default_value = std::string("AltGr+KeyH")});
  // Manual mode's participants panel.
  c.add({.id = "participants_hotkey", .section = "Hotkeys", .tab = Tab::Hotkeys, .scope = Scope::Game,
         .type = SettingType::Hotkey, .name = "Participants panel",
         .description = "Without a game mod: opens the participants panel in the overlay, to start a conversation, add or "
                        "remove characters, and end it.",
         .default_value = std::string("AltGr+KeyP")});
}

}  // namespace ulana
