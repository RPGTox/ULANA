#include "core/tts/language_plan.hpp"

namespace ulana {

namespace {
bool pocket_installed(const EngineAvailability& a, std::string_view folder) {
  return !a.pocket_installed || a.pocket_installed(folder);
}
}  // namespace

LanguagePlan LanguagePlan::make(const LanguageCode& game_language, TtsEngineId chosen, const EngineAvailability& avail) {
  LanguagePlan plan;
  const LanguageInfo* info = language_info(game_language);
  const bool qwen_ok = chosen == TtsEngineId::Qwen3 && avail.qwen3_usable;
  plan.engine_fallback = chosen == TtsEngineId::Qwen3 && !avail.qwen3_usable;

  if (qwen_ok) {
    plan.engine = TtsEngineId::Qwen3;
    if (info && info->qwen_id != 0) {
      plan.spoken = game_language;
    } else {
      plan.spoken = "en";
      plan.language_fallback = true;
    }
  } else {
    plan.engine = TtsEngineId::Pocket;
    if (info && !info->pocket_folder.empty()) {
      plan.spoken = game_language;
    } else {
      plan.spoken = "en";
      plan.language_fallback = true;
    }
    const LanguageInfo* spoken = language_info(plan.spoken);
    plan.models_missing = !pocket_installed(avail, spoken->pocket_folder);
  }

  if (plan.models_missing) {
    const LanguageInfo* spoken = language_info(plan.spoken);
    plan.notice = "Voices for " + std::string(spoken->name) + " are not installed (models/pocket_tts/" +
                  std::string(spoken->pocket_folder) + ").";
  } else if (plan.language_fallback) {
    plan.notice = language_name(game_language) + " is not available for voices; speaking English.";
  }
  return plan;
}

}  // namespace ulana
