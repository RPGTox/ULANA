// [Game] settings, scope game.
#include "core/config/catalog.hpp"
#include "core/config/language_options.hpp"

namespace ulana {

void register_game_settings(Catalog& c) {
  c.set_section_description("Game", "How ULANA works with this game.");
  // The game's and the world's names, told to the model (the characters are not told the game).
  // Defaults: the game profile's.
  c.add({.id = "game_name", .section = "Game", .tab = Tab::Game, .scope = Scope::Game, .type = SettingType::String,
         .name = "Game name",
         .description = "The game's name: in the game selector, and given to the model in the prompts "
                        "({game_name}) so it knows which game the conversation is in.",
         .default_value = std::string("")});
  c.add({.id = "world_name", .section = "Game", .tab = Tab::Game, .scope = Scope::Game, .type = SettingType::String,
         .name = "World name",
         .description = "Where the story takes place, e.g. \"the kingdom of Eldor, on the shores of the Grey Sea\". "
                        "The prompts give it to the model ({world_name}): \"The story takes place in {world_name}.\"",
         .default_value = std::string("")});
  c.add({.id = "text_input_mode", .section = "Game", .tab = Tab::Game, .scope = Scope::Game,
         .type = SettingType::Selection, .name = "Text input mode",
         .description = "How the text box gets your typing.\n"
                        "auto: the game profile's choice.\n"
                        "key_capture: the game keeps the focus (and its sound); ULANA reads the keys.\n"
                        "window_focus: the overlay takes the keyboard focus (fallback for games or anti-cheat "
                        "that reject keyboard hooks).",
         .default_value = std::string("auto"), .options = {"auto", "key_capture", "window_focus"}});
  c.add({.id = "target_exe", .section = "Game", .tab = Tab::Game, .scope = Scope::Game, .type = SettingType::String,
         .name = "Game program",
         .description = "Program file name of the window the overlay attaches to, remembered when you pick a "
                        "window yourself (e.g. MyGame.exe). Empty: the game profile's rules.",
         .default_value = std::string(""), .advanced = true});
  // Speaking, recognition and design language; the profile's "language" is its default.
  SettingDefinition lang{.id = "language", .section = "Game", .tab = Tab::Game, .scope = Scope::Game,
                         .type = SettingType::Selection, .name = "Game language",
                         .description = "Language the characters speak and you speak to them in. Voices and speech "
                                        "recognition follow it (English when an engine does not have it).",
                         .default_value = std::string("en")};
  lang.options = language_codes();
  c.add(lang);
}

}  // namespace ulana
