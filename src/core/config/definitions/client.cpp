// [Client] settings, scope client, stored in user/app.ini.
#include "core/config/catalog.hpp"

namespace ulana {

void register_client_settings(Catalog& c) {
  c.set_section_description("Client", "Settings of the ULANA client itself, shared by every game.");

  c.add({.id = "last_game",
         .section = "Client",
         .tab = Tab::Other,
         .scope = Scope::Client,
         .type = SettingType::String,
         .name = "Last game",
         .description = "Game whose settings were used last (set by ULANA).",
         .default_value = std::string(""),
         .hidden = true});

  c.add({.id = "start_in_tray",
         .section = "Client",
         .tab = Tab::Other,
         .scope = Scope::Client,
         .type = SettingType::Bool,
         .name = "Start in the tray",
         .description = "Start with only the tray icon. When off (default), the settings window opens at start. "
                        "Needs \"Stay in the tray\".",
         .default_value = false});
  c.add({.id = "stay_in_tray",
         .section = "Client",
         .tab = Tab::Other,
         .scope = Scope::Client,
         .type = SettingType::Bool,
         .name = "Stay in the tray",
         .description = "On (default): closing the settings window keeps ULANA running in the tray (Quit from the "
                        "tray menu). Off: closing the settings window quits ULANA.",
         .default_value = true});

  c.add({.id = "ui_scale",
         .section = "Client",
         .tab = Tab::Other,
         .scope = Scope::Client,
         .type = SettingType::Float,
         .name = "Settings window scale",
         .description = "Size of the settings window text and controls, on top of the monitor's scale.",
         .default_value = 1.0,
         .min = 0.75,
         .max = 2.5});

  // The port game mods connect to; 0 = the first free of 47613..47617.
  c.add({.id = "protocol_port",
         .section = "Client",
         .tab = Tab::Other,
         .scope = Scope::Client,
         .type = SettingType::Int,
         .name = "Game mod port",
         .description = "Local port game mods connect to (127.0.0.1 only). 0 (default): the first free port of "
                        "47613 to 47617, which the mods try in order. Change it only if another program uses them.",
         .default_value = std::int64_t{0},
         .min = 0,
         .max = 65535,
         .advanced = true,
         .restart_required = true});

  c.add({.id = "log_level",
         .section = "Client",
         .tab = Tab::Other,
         .scope = Scope::Client,
         .type = SettingType::Selection,
         .name = "Log detail",
         .description = "How much ULANA writes to user/logs/client.log. Use debug or trace only to investigate a problem.",
         .default_value = std::string("info"),
         .options = {"trace", "debug", "info", "warn", "error"}});

  c.add({.id = "settings_window_rect",
         .section = "Client",
         .tab = Tab::Other,
         .scope = Scope::Client,
         .type = SettingType::String,
         .name = "Settings window position",
         .description = "Position and size of the settings window: x,y,width,height (set by ULANA).",
         .default_value = std::string(""),
         .hidden = true});

  c.add({.id = "show_advanced",
         .section = "Client",
         .tab = Tab::Other,
         .scope = Scope::Client,
         .type = SettingType::Bool,
         .name = "Show advanced settings",
         .description = "Show the settings marked as advanced in the settings window (toggle at the top of the window).",
         .default_value = false,
         .hidden = true});

  // Answers given on the start screen.
  c.add({.id = "models_declined_voices",
         .section = "Client",
         .tab = Tab::Other,
         .scope = Scope::Client,
         .type = SettingType::Bool,
         .name = "No voices wanted",
         .description = "Set by \"Don't show again\" on the start screen while voice models are missing: ULANA stops asking for them. Cleared "
                        "by any voice model download.",
         .default_value = false,
         .hidden = true});
  c.add({.id = "models_declined_stt",
         .section = "Client",
         .tab = Tab::Other,
         .scope = Scope::Client,
         .type = SettingType::Bool,
         .name = "No speech input wanted",
         .description = "Set by \"Don't show again\" on the start screen while no speech recognition model is "
                        "installed: ULANA stops asking for one. Cleared by any speech recognition model download.",
         .default_value = false,
         .hidden = true});
}

}  // namespace ulana
