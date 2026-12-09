#include "ui/stt_tab_view.hpp"

#include <algorithm>
#include <cmath>
#include <format>

#include <imgui.h>

#include "core/text.hpp"
#include "ui/imgui_util.hpp"

namespace ulana::ui {

namespace {
const char* state_text(MicSession::State s) {
  switch (s) {
    case MicSession::State::Off: return "off";
    case MicSession::State::Idle: return "waiting for the Talk key";
    case MicSession::State::Listening: return "listening";
    case MicSession::State::Capturing: return "recording";
    case MicSession::State::Recognizing: return "recognising";
    case MicSession::State::Paused: return "paused (text box open or voices speaking)";
    case MicSession::State::Muted: return "muted (press Talk to listen again)";
  }
  return "";
}
}  // namespace

void SttTabView::draw() {
  // Speech recognition models, downloaded from here.
  if (ImGui::CollapsingHeader("Speech recognition models", ImGuiTreeNodeFlags_DefaultOpen))
    models_.draw({models::Role::SpeechRecognition}, false, "stt_models");
  VoiceSystem* v = app_.voice();
  if (!v) {
    ImGui::TextDisabled("The microphone is not available in this build.");
    ImGui::Separator();
    return;
  }
  if (!ImGui::CollapsingHeader("Mic tester", ImGuiTreeNodeFlags_DefaultOpen)) {
    ImGui::Separator();
    return;
  }
  ImGui::PushID("mic");
  if (v->mic_blocked()) {
    ImGui::TextDisabled("Microphone access is blocked in the Windows privacy settings.");
    ImGui::SameLine();
    if (ImGui::SmallButton("Open settings")) v->open_mic_privacy();
  } else if (!v->mic_available()) {
    ImGui::TextDisabled(v->mic_enabled() ? "No microphone open: Speech input is off, or no microphone is connected." : "Microphone is off (tray menu).");
  } else {
    ImGui::Text("Microphone: %s", app_.app_settings().get_string("mic_device").empty() ? "system default"
                                                                                       : app_.app_settings().get_string("mic_device").c_str());
  }

  // Level meter, -70..0 dB, with the speech threshold as a draggable marker (stt_audio_threshold_db).
  const float lo = -70.0f, hi = 0.0f;
  const float level = std::clamp(v->mic_level_db(), lo, hi);
  const float threshold = static_cast<float>(v->mic_threshold_db());
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const float w = std::max(200.0f, ImGui::GetContentRegionAvail().x - ImGui::GetFontSize() * 6);
  const float h = ImGui::GetFrameHeight();
  auto* dl = ImGui::GetWindowDrawList();
  const auto x_of = [&](float db) { return p.x + (db - lo) / (hi - lo) * w; };
  dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), ImGui::GetColorU32(ImGuiCol_FrameBg));
  const bool above = level >= threshold;
  dl->AddRectFilled(p, ImVec2(x_of(level), p.y + h),
                    ImGui::GetColorU32(above ? ImVec4(0.35f, 0.8f, 0.4f, 1) : ImVec4(0.45f, 0.55f, 0.7f, 1)));
  dl->AddLine(ImVec2(x_of(threshold), p.y - 2), ImVec2(x_of(threshold), p.y + h + 2), ImGui::GetColorU32(ImVec4(1, 0.8f, 0.3f, 1)), 2.0f);
  ImGui::InvisibleButton("meter", ImVec2(w, h));
  if (ImGui::IsItemActive()) {
    const float db = std::round(std::clamp(lo + (ImGui::GetIO().MousePos.x - p.x) / w * (hi - lo), -70.0f, -10.0f));
    if (db != threshold) app_.game_settings().set("stt_audio_threshold_db", static_cast<double>(db));
  }
  item_tooltip("Live microphone level. The yellow line is the speech threshold (open mic): drag it so your voice goes "
               "above it and the room noise stays below.");
  ImGui::SameLine();
  ImGui::Text("%.0f dB", v->mic_level_db());
  if (v->mic_available()) app_.request_redraw_soon();  // keep the meter moving

  ImGui::Text("State: %s", state_text(v->mic_session().state()));
  if (!v->stt_loaded() && v->mic_available()) {
    ImGui::SameLine();
    ImGui::TextDisabled("(speech recognition loading\xE2\x80\xA6)");
  }

  // Push-to-talk without the hotkey.
  ImGui::BeginDisabled(v->mic_session().mode() != InputMode::PushToTalk || !v->mic_available());
  ImGui::Button("Hold to talk");
  const bool active = ImGui::IsItemActive();
  if (active != holding_) {
    holding_ = active;
    v->tester_hold(active);
  }
  ImGui::EndDisabled();
  item_tooltip("Push-to-talk from this window: hold the button while you speak.");

  for (const auto& h : v->heard()) {
    ImGui::BulletText("\"%s\"", h.text.c_str());
    ImGui::SameLine();
    ImGui::TextDisabled("%.1f s, recognised in %.0f ms", h.duration_s, h.recognize_ms);
  }
  ImGui::PopID();
  ImGui::Separator();
}

}  // namespace ulana::ui
