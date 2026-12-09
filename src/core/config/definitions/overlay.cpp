// [Overlay] settings, scope game.
#include <string>

#include "core/config/catalog.hpp"

namespace ulana {

namespace {
const std::vector<std::string> kAnchors{"top_left",    "top_center",    "top_right",   "center",
                                        "bottom_left", "bottom_center", "bottom_right"};

void add_element(Catalog& c, const std::string& prefix, const std::string& label, const std::string& what,
                 bool has_enabled, const std::string& anchor, double ox, double oy) {
  if (has_enabled) {
    c.add({.id = prefix + "_enabled", .section = "Overlay", .tab = Tab::Overlay, .scope = Scope::Game,
           .type = SettingType::Bool, .name = label, .description = "Show " + what + " in the overlay.",
           .default_value = true});
  }
  c.add({.id = prefix + "_anchor", .section = "Overlay", .tab = Tab::Overlay, .scope = Scope::Game,
         .type = SettingType::Selection, .name = label + " position",
         .description = "Where " + what + " sits in the game window.", .default_value = anchor, .options = kAnchors});
  c.add({.id = prefix + "_offset_x", .section = "Overlay", .tab = Tab::Overlay, .scope = Scope::Game,
         .type = SettingType::Float, .name = label + " horizontal offset",
         .description = "Moves " + what + " left (negative) or right, in % of the game window width.",
         .default_value = ox, .min = -50, .max = 50});
  c.add({.id = prefix + "_offset_y", .section = "Overlay", .tab = Tab::Overlay, .scope = Scope::Game,
         .type = SettingType::Float, .name = label + " vertical offset",
         .description = "Moves " + what + " up (negative) or down, in % of the game window height.",
         .default_value = oy, .min = -50, .max = 50});
  c.add({.id = prefix + "_scale", .section = "Overlay", .tab = Tab::Overlay, .scope = Scope::Game,
         .type = SettingType::Float, .name = label + " size", .description = "Size of " + what + ".",
         .default_value = 1.0, .min = 0.5, .max = 3.0});
}
}  // namespace

void register_overlay_settings(Catalog& c) {
  c.set_section_description("Overlay", "The overlay drawn over the game window: subtitles, status, text box, notifications.");
  c.add({.id = "overlay_enabled", .section = "Overlay", .tab = Tab::Overlay, .scope = Scope::Game,
         .type = SettingType::Bool, .name = "Overlay",
         .description = "Draw ULANA's overlay over this game's window. When off, notifications use the tray.",
         .default_value = true});
  c.add({.id = "overlay_scale", .section = "Overlay", .tab = Tab::Overlay, .scope = Scope::Game,
         .type = SettingType::Float, .name = "Overlay scale",
         .description = "Size of every overlay element, on top of the monitor's scale.", .default_value = 1.0,
         .min = 0.5, .max = 3.0});
  // For a game whose mod shows subtitles.
  c.add({.id = "game_subtitles", .section = "Overlay", .tab = Tab::Overlay, .scope = Scope::Game,
         .type = SettingType::Selection, .name = "Subtitles display",
         .description = "For a game whose mod shows subtitles: game_only (the mod shows them, ULANA's overlay does "
                        "not), overlay_only (ULANA's overlay shows them, the mod does not) or both.",
         .default_value = std::string("game_only"), .options = {"game_only", "overlay_only", "both"}});
  // For a game whose mod shows ULANA's notifications (hello.capabilities.notifications).
  c.add({.id = "game_notifications", .section = "Overlay", .tab = Tab::Overlay, .scope = Scope::Game,
         .type = SettingType::Selection, .name = "Notifications display",
         .description = "For a game whose mod shows ULANA's notifications: game_only (in the game, not in ULANA's "
                        "overlay), overlay_only (in ULANA's overlay, not in the game) or both.",
         .default_value = std::string("game_only"), .options = {"game_only", "overlay_only", "both"}});
  c.add({.id = "overlay_theme", .section = "Overlay", .tab = Tab::Overlay, .scope = Scope::Game,
         .type = SettingType::Selection, .name = "Overlay theme", .description = "Colours of the overlay.",
         .default_value = std::string("dark"), .options = {"dark", "light", "classic"}});
  c.add({.id = "font_size", .section = "Overlay", .tab = Tab::Overlay, .scope = Scope::Game, .type = SettingType::Int,
         .name = "Font size", .description = "Text size of the overlay, in points before scaling.",
         .default_value = std::int64_t{18}, .min = 10, .max = 48});
  add_element(c, "subtitles", "Subtitles", "the subtitles (speaker name and line)", true, "bottom_center", 0, -8);
  add_element(c, "status", "Turn status", "the turn status (Listening, Thinking, who speaks)", true, "top_center", 0, 4);
  add_element(c, "textbox", "Text box", "the text box", false, "bottom_center", 0, -20);
  add_element(c, "notifications", "Notifications", "notifications", true, "top_right", -2, 4);
  // Microphone state (Listening, Recording, Recognising, Muted).
  add_element(c, "mic_indicator", "Mic indicator", "the microphone state", true, "bottom_right", -2, -4);
  // Conversation history.
  add_element(c, "history", "Conversation history", "the conversation history", true, "top_left", 2, 10);
  // Manual mode's participants panel (always shown when opened: no on / off).
  add_element(c, "participants", "Participants panel", "the participants panel", false, "top_center", 0, 12);
  c.add({.id = "history_lines", .section = "Overlay", .tab = Tab::Overlay, .scope = Scope::Game, .type = SettingType::Int,
         .name = "History lines", .description = "How many lines the conversation history shows at once.",
         .default_value = std::int64_t{12}, .min = 3, .max = 60});
  c.add({.id = "subtitles_show_player_line", .section = "Overlay", .tab = Tab::Overlay, .scope = Scope::Game,
         .type = SettingType::Bool, .name = "Show your own line",
         .description = "Your line is shown briefly as a subtitle when you send it.", .default_value = true});
}

}  // namespace ulana
