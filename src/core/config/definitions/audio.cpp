// [Audio] settings, scope game, and [AudioDevices], scope client. The devices are client settings (same
// for every game) in their own app.ini section: the catalog never mixes the game and client scopes in one section name.
#include "core/config/catalog.hpp"

namespace ulana {

namespace {
SettingDefinition audio(std::string id, SettingType type, std::string name, std::string description, SettingValue def,
                        double min = 0, double max = 0, bool advanced = false) {
  SettingDefinition d;
  d.id = std::move(id);
  d.section = "Audio";
  d.tab = Tab::Audio;
  d.scope = Scope::Game;
  d.type = type;
  d.name = std::move(name);
  d.description = std::move(description);
  d.default_value = std::move(def);
  d.min = min;
  d.max = max;
  d.advanced = advanced;
  return d;
}
}  // namespace

void register_audio_settings(Catalog& c) {
  c.set_section_description("Audio", "Volume of the voices and how they are placed around you.");
  c.add(audio("master_volume", SettingType::Float, "Master volume", "Volume of everything ULANA plays.", 1.0, 0.0, 1.5));
  c.add(audio("voice_volume", SettingType::Float, "Voice volume", "Volume of the voice lines.", 1.0, 0.0, 1.5));
  c.add(audio("spatial_audio_enabled", SettingType::Bool, "Voices placed around you",
              "When the game tells where a character stands, their voice comes from that side and fades with "
              "distance. Off: every voice is centered.",
              true));
  c.add(audio("spatial_strength", SettingType::Float, "Left / right strength",
              "0 = every voice centered, 1 = fully to the side of the speaker.", 1.0, 0.0, 1.0));
  c.add(audio("spatial_min_distance_m", SettingType::Float, "Full volume within (m)",
              "Voices closer than this are at full volume. Must be less than the fade distance.", 1.0, 0.1, 20.0, true));
  c.add(audio("spatial_max_distance_m", SettingType::Float, "Fade distance (m)",
              "Beyond this distance a voice gets no quieter.", 30.0, 1.0, 200.0, true));
  c.add(audio("spatial_rolloff", SettingType::Float, "Fade speed",
              "How fast voices get quieter with distance. 0 = no fading.", 1.0, 0.0, 5.0, true));
  c.add(audio("spatial_min_volume", SettingType::Float, "Quietest far voice",
              "A far voice never gets quieter than this, so you can still hear it.", 0.25, 0.0, 1.0));
  c.add(audio("spatial_rear_gain", SettingType::Float, "Voices behind you",
              "Volume of a voice behind you compared with one in front (panning cannot tell front from back).", 0.85,
              0.3, 1.0, true));

  c.set_section_description("AudioDevices", "Sound devices ULANA uses, the same for every game.");
  for (auto [id, name, desc] : {std::tuple{"audio_output_device", "Speakers / headphones",
                                           "Device the voices play on. Empty: the system's default device."},
                                std::tuple{"mic_device", "Microphone",
                                           "Microphone ULANA listens to. Empty: the system's default microphone."}}) {
    SettingDefinition d;
    d.id = id;
    d.section = "AudioDevices";
    d.tab = Tab::Audio;
    d.scope = Scope::Client;
    d.type = SettingType::Device;
    d.name = name;
    d.description = desc;
    d.default_value = std::string("");
    c.add(d);
  }
  SettingDefinition mic;
  mic.id = "mic_enabled";
  mic.section = "AudioDevices";
  mic.tab = Tab::Audio;
  mic.scope = Scope::Client;
  mic.type = SettingType::Bool;
  mic.name = "Microphone on";
  mic.description = "Turn the microphone on or off (also in the tray menu).";
  mic.default_value = true;
  mic.hidden = true;
  c.add(mic);
}

}  // namespace ulana
