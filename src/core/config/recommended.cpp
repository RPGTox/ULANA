#include "core/config/recommended.hpp"

#include <algorithm>

#include "core/log/log.hpp"
#include "core/text.hpp"

namespace ulana {

bool kept_by_recommended(const SettingDefinition& d) {
  if (d.hidden || d.tab == Tab::Hotkeys) return true;
  // The whole Overlay tab is recommended: its switches, positions, offsets, sizes, font, theme
  // and history lines come back to the game's defaults.
  if (d.tab == Tab::Overlay) return false;
  static const std::vector<std::string_view> kept{
      // LLM connection, keys and the model's own parameters.
      "llm_url", "llm_model", "llm_api_key", "llm_params", "openrouter_provider_sort", "context_size",
      "summary_llm_enabled", "summary_llm_url", "summary_llm_model", "summary_llm_api_key", "summary_llm_params",
      // Who, where, which language, which game.
      "player_name", "world", "game_name", "world_name", "language", "stt_language", "target_exe", "text_input_mode", "active_actions",
      "end_conversation_keywords",
      // Devices and volumes.
      "audio_output_device", "mic_device", "mic_enabled", "master_volume", "voice_volume",
      // Chosen voices and engines.
      "default_voice_male", "default_voice_female", "default_voice_unknown_gender", "narrator_voice", "player_voice",
      "voice_player_input", "tts_engine", "voice_designer",
      // On / off switches and ways of talking.
      "tts_enabled", "stt_enabled", "voice_design_enabled", "spatial_audio_enabled", "stt_input_mode",
      "stt_save_mic_input", "save_memories_one_on_one", "save_memories_group", "save_memories_radiant", "memory_limit_mode", "manual_create_characters",
      "manual_show_switching"};
  return std::find(kept.begin(), kept.end(), d.id) != kept.end();
}

std::vector<RecommendedChange> recommended_changes(const SettingsStore& game) {
  std::vector<RecommendedChange> out;
  for (const auto& d : game.catalog().all()) {
    if (d.scope != game.scope() || kept_by_recommended(d)) continue;
    const SettingValue& target = d.recommended ? *d.recommended : game.default_of(d.id);
    const SettingValue& now = game.get(d.id);
    if (now == target) continue;
    out.push_back({d.id, d.name, format_setting_value(d, now), format_setting_value(d, target),
                   d.recommended ? d.recommended_reason : std::string("Default value."), target});
  }
  return out;
}

int apply_recommended_settings(SettingsStore& game, const std::vector<RecommendedChange>& changes) {
  int n = 0;
  for (const auto& c : changes) {
    const SettingDefinition* d = game.catalog().find(c.id);
    if (!d || kept_by_recommended(*d)) continue;
    std::string error;
    if (game.set(c.id, c.value, &error)) {
      ++n;
      log::info("config", "recommended value applied: {} = {} (was {})", c.id, c.recommended, c.current);
    } else {
      log::warn("config", "recommended value of {} refused: {}", c.id, error);
    }
  }
  return n;
}

std::vector<std::filesystem::path> prompt_overrides(IFileSystem& fs, const std::filesystem::path& user_prompts_dir) {
  std::vector<std::filesystem::path> out;
  auto entries = fs.list(user_prompts_dir);
  if (!entries) return out;
  for (const auto& e : *entries)
    if (!e.is_directory && e.path.extension() == ".txt") out.push_back(e.path);
  std::sort(out.begin(), out.end());
  return out;
}

int apply_recommended_prompts(IFileSystem& fs, const std::filesystem::path& user_prompts_dir) {
  int n = 0;
  for (const auto& p : prompt_overrides(fs, user_prompts_dir)) {
    if (fs.remove(p, "recommended prompts")) {
      ++n;
      log::info("prompts", "prompt override removed (recommended prompts): {}", to_utf8(p.filename()));
    }
  }
  return n;
}

}  // namespace ulana
