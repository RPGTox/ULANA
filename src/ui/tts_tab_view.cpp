#include "ui/tts_tab_view.hpp"

#include <format>

#include <imgui.h>

#include "core/tts/voice_resolver.hpp"
#include "ui/imgui_util.hpp"

namespace ulana::ui {

const char* voices_about_text() {
  return "Voices are generated on this computer.\n"
         "\xE2\x80\xA2 PocketTTS.cpp (MIT) runs Kyutai's Pocket TTS models (weights CC-BY-4.0, Kyutai). Kyutai's terms "
         "forbid voice impersonation or cloning without explicit and lawful consent.\n"
         "\xE2\x80\xA2 Qwen3-TTS by Alibaba Qwen (Apache-2.0), through qwen3-tts.cpp (MIT) and GGML (MIT).\n"
         "\xE2\x80\xA2 Kokoro-82M by hexgrad (Apache-2.0); phonemes by espeak-ng (GPL-3.0) and misaki tables (Apache-2.0).\n"
         "\xE2\x80\xA2 Speech recognition: whisper.cpp (MIT) with OpenAI Whisper models (MIT).\n"
         "ULANA ships no audio from any game's voice acting: the shipped voices are original AI-designed voices. "
         "Clips you add to your own voices folder are your responsibility.";
}

void TtsTabView::draw() {
  // Voice design and voice cloning models, downloaded or converted from here.
  if (ImGui::CollapsingHeader("Voice models", ImGuiTreeNodeFlags_DefaultOpen))
    models_.draw({models::Role::VoiceDesign, models::Role::VoiceCloning}, false, "tts_models");
  VoiceSystem* v = app_.voice();
  if (!v) {
    ImGui::TextDisabled("Voices are not available in this build.");
    ImGui::Separator();
    return;
  }
  // Engine state line.
  const auto status = v->engine_state().status;
  const ImVec4 color = status == EngineStatus::Ready    ? ImVec4(0.55f, 0.85f, 0.55f, 1)
                       : status == EngineStatus::Failed ? ImVec4(1.0f, 0.45f, 0.35f, 1)
                                                        : ImVec4(0.85f, 0.85f, 0.85f, 1);
  ImGui::TextColored(color, "%s", v->engine_label().c_str());
  if (ImGui::CollapsingHeader("Voice tester", ImGuiTreeNodeFlags_DefaultOpen)) draw_tester(*v);
  if (ImGui::CollapsingHeader("Voice design")) draw_design(*v);
  if (ImGui::CollapsingHeader("Blend editor (Kokoro)")) blend_.draw(*v);
  if (ImGui::CollapsingHeader("Voice cache")) draw_cache(*v);
  if (ImGui::CollapsingHeader("About the voices")) draw_about();
  ImGui::Separator();
}

void TtsTabView::draw_character(VoiceSystem& v) {
  // Character fields (typed here; the characters file and the game mod fill them later).
  ImGui::PushID("character");
  const float w = ImGui::GetFontSize() * 11;
  auto field = [&](const char* label, std::string& s, const char* tip) {
    ImGui::SetNextItemWidth(w);
    input_text(label, s);
    item_tooltip(tip);
  };
  field("Name", facts_.name, "Character name (a clip named like this is used at step 3).");
  ImGui::SameLine();
  field("Race", facts_.race, "Race (the game profile's race and gender table, step 5).");
  int g = facts_.gender == Gender::Female ? 1 : facts_.gender == Gender::Male ? 2 : 0;
  ImGui::SetNextItemWidth(w);
  if (ImGui::Combo("Gender", &g, "unknown\0female\0male\0")) facts_.gender = g == 1 ? Gender::Female : g == 2 ? Gender::Male : Gender::Unknown;
  field("Voice name", facts_.voice_model, "Voice named by the character data (step 2). Designed when no clip has this name.");
  ImGui::SameLine();
  field("Voice hint", facts_.voice_hint, "Voice suggested by the game mod (step 4).");
  ImGui::Checkbox("Is the player", &facts_.is_player);
  ImGui::SameLine();
  ImGui::Checkbox("Is the narrator", &facts_.is_narrator);
  const VoiceChoice c = v.choose(facts_);
  const std::string chosen = c.voice ? c.voice->name : c.pending_design ? *c.pending_design + " (to design)" : std::string("none");
  ImGui::TextDisabled("Voice: %s \xE2\x80\x94 step: %s", chosen.c_str(), std::string(voice_step_name(c.step)).c_str());
  ImGui::PopID();
}

void TtsTabView::draw_tester(VoiceSystem& v) {
  ImGui::PushID("tester");
  ImGui::RadioButton("A voice clip", &character_mode_, 0);
  ImGui::SameLine();
  ImGui::RadioButton("A character (voice chosen as in a conversation)", &character_mode_, 1);
  if (character_mode_) {
    draw_character(v);
    input_text_multiline("##line", line_, ImVec2(-FLT_MIN, ImGui::GetTextLineHeight() * 3.5f));
    ImGui::BeginDisabled(v.engine_state().status != EngineStatus::Ready);
    if (ImGui::Button("Speak as this character")) {
      v.remember_voice_name(facts_.voice_model);
      v.remember_voice_name(facts_.voice_hint);
      last_choice_ = v.speak_as(facts_, line_);
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Stop")) v.stop();
    if (!v.design_message().empty()) ImGui::TextDisabled("%s", v.design_message().c_str());
    ImGui::PopID();
    return;
  }
  const auto voices = v.library().all();
  if (voice_.empty() && !voices.empty()) voice_ = voices.front().name;
  const VoiceRef* chosen = v.library().find(voice_);
  ImGui::AlignTextToFramePadding();
  ImGui::TextUnformatted("Voice");
  ImGui::SameLine();
  ImGui::SetNextItemWidth(ImGui::GetFontSize() * 18);
  const std::string preview = chosen ? std::format("{}  ({})", chosen->name, voice_source_name(chosen->source)) : voice_;
  if (ImGui::BeginCombo("##voice", preview.c_str())) {
    for (const auto& r : voices) {
      const std::string label = std::format("{}  ({})", r.name, voice_source_name(r.source));
      if (ImGui::Selectable(label.c_str(), r.name == voice_)) voice_ = r.name;
    }
    ImGui::EndCombo();
  }
  if (voices.empty()) {
    ImGui::SameLine();
    ImGui::TextDisabled("no voice clip in this game's voices folders");
  }
  input_text_multiline("##line", line_, ImVec2(-FLT_MIN, ImGui::GetTextLineHeight() * 3.5f));

  ImGui::BeginDisabled(!chosen || v.engine_state().status != EngineStatus::Ready);
  if (ImGui::Button("Play") && chosen) v.play_test(*chosen, line_);
  ImGui::SameLine();
  if (ImGui::Button("Queue 5 test lines") && chosen) {
    // Pipelining check: the lines must follow each other with only the configured pause.
    for (int i = 1; i <= 5; ++i) v.play_test(*chosen, std::format("This is test line number {}. It should follow the previous one.", i));
  }
  ImGui::EndDisabled();
  ImGui::SameLine();
  if (ImGui::Button("Stop")) v.stop();

  const auto& t = v.last_test();
  if (t.pending) {
    ImGui::TextDisabled("Preparing %s\xE2\x80\xA6", t.voice.c_str());
  } else if (!t.error.empty()) {
    ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.35f, 1), "%s: %s", t.voice.c_str(), t.error.c_str());
  } else if (!t.voice.empty()) {
    const double rtf = t.synth_ms > 0 ? t.audio_s * 1000.0 / t.synth_ms : 0;
    const std::string prep = t.prepared_now ? std::format("voice prepared in {:.0f} ms", t.prepare_ms)
                             : t.from_disk  ? std::string("voice restored from the cache")
                                            : std::string("voice ready");
    ImGui::TextDisabled("%s \xE2\x80\x94 %s, %s \xE2\x80\x94 %s, synthesis %.0f ms (%.1fx real time), %.2f s of audio",
                        t.voice.c_str(), t.engine.c_str(), t.language.c_str(), prep.c_str(), t.synth_ms, rtf, t.audio_s);
  }

  ImGui::PopID();
}

void TtsTabView::draw_design(VoiceSystem& v) {
  ImGui::PushID("design");
  // Designed voices of this game.
  std::vector<std::string> designed;
  for (const auto& r : v.library().all())
    if (r.source == VoiceSource::Designed) designed.push_back(r.name);
  if (designed_.empty() && !designed.empty()) designed_ = designed.front();
  ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14);
  if (ImGui::BeginCombo("Designed voice", designed_.empty() ? "(none yet)" : designed_.c_str())) {
    for (const auto& n : designed)
      if (ImGui::Selectable(n.c_str(), n == designed_)) designed_ = n;
    ImGui::EndCombo();
  }
  const bool candidate = !designed_.empty() && v.has_candidate(designed_);
  ImGui::BeginDisabled(designed_.empty() || v.designing(designed_));
  if (!candidate) {
    if (ImGui::Button("Regenerate this voice")) v.regenerate(designed_);
    item_tooltip("Makes a new voice under the same name. You hear it, then keep it or discard it.");
  } else {
    if (ImGui::Button("Listen to the new one")) v.play_candidate(designed_, line_);
    ImGui::SameLine();
    if (ImGui::Button("Keep")) v.keep_candidate(designed_);
    item_tooltip("The new voice replaces the old one (kept in voices/designed/.previous).");
    ImGui::SameLine();
    if (ImGui::Button("Discard")) v.discard_candidate(designed_);
  }
  ImGui::EndDisabled();

  const auto& p = v.pregenerate_progress();
  if (p.running) {
    ImGui::ProgressBar(p.total ? static_cast<float>(p.done) / static_cast<float>(p.total) : 0.0f, ImVec2(ImGui::GetFontSize() * 14, 0),
                       std::format("{} / {}", p.done, p.total).c_str());
    ImGui::SameLine();
    if (ImGui::Button("Cancel")) v.designer().cancel_all();
  } else {
    const auto missing = v.missing_voice_names();
    ImGui::BeginDisabled(missing.empty());
    if (ImGui::Button(std::format("Pre-generate missing voices ({})", missing.size()).c_str())) v.pregenerate_missing();
    ImGui::EndDisabled();
    std::string list;
    for (const auto& m : missing) list += (list.empty() ? "" : ", ") + m;
    item_tooltip(missing.empty() ? std::string("Every voice name known to ULANA has a clip.")
                                 : "Designs now the voices named without a clip: " + list);
    if (!p.result.empty()) {
      ImGui::SameLine();
      ImGui::TextDisabled("%s", p.result.c_str());
    }
  }
  ImGui::PopID();
}

void TtsTabView::draw_cache(VoiceSystem& v) {
  ImGui::PushID("cache");
  const auto& p = v.preclone_progress();
  if (p.running) {
    ImGui::ProgressBar(p.total ? static_cast<float>(p.done) / static_cast<float>(p.total) : 0.0f, ImVec2(ImGui::GetFontSize() * 14, 0),
                       std::format("{} / {}", p.done, p.total).c_str());
    ImGui::SameLine();
    if (ImGui::Button("Cancel")) v.cancel_preclone();
  } else {
    if (ImGui::Button("Pre-clone all voices")) v.preclone_all();
    item_tooltip("Prepares every voice of this game now, so no character waits for its voice later.");
    if (!p.result.empty()) {
      ImGui::SameLine();
      ImGui::TextDisabled("%s", p.result.c_str());
    }
  }
  if (ImGui::Button("Rescan voices")) v.rescan_voices();
  item_tooltip("Looks again for voice clips in this game's voices folders.");
  ImGui::SameLine();
  ImGui::TextDisabled("%zu voice(s)", v.library().size());
  ImGui::SameLine();
  if (ImGui::Button("Clear voice cache")) v.clear_voice_cache();
  item_tooltip("Deletes the prepared voices (user/voice_cache). They are prepared again when needed.");
  ImGui::PopID();
}

void TtsTabView::draw_about() {
  ImGui::PushTextWrapPos(0.0f);
  ImGui::TextDisabled("%s", voices_about_text());
  ImGui::PopTextWrapPos();
}

}  // namespace ulana::ui
