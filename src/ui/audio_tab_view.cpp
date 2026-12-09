#include "ui/audio_tab_view.hpp"

#include <algorithm>
#include <cmath>

#include <imgui.h>

#include "ui/imgui_util.hpp"

namespace ulana::ui {

void AudioTabView::play(VoiceSystem& v) {
  auto voice = v.default_voice(Gender::Unknown);
  if (!voice) return;
  v.play_test(*voice, "I am over here. Can you hear where my voice comes from? Listen closely while I keep talking.", pos_);
}

void AudioTabView::draw() {
  VoiceSystem* v = app_.voice();
  if (!v) {
    ImGui::Separator();
    return;
  }
  if (!ImGui::CollapsingHeader("Spatial tester", ImGuiTreeNodeFlags_DefaultOpen)) {
    ImGui::Separator();
    return;
  }
  ImGui::PushID("spatial");
  const SpatialSettings s = v->spatial_settings();
  const float range = std::max(4.0f, std::min(s.max_distance, 12.0f));  // meters shown from the center to the edge
  const float size = ImGui::GetFontSize() * 13;
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const ImVec2 c(p.x + size / 2, p.y + size / 2);
  const float scale = size / 2 / range;
  auto* dl = ImGui::GetWindowDrawList();
  dl->AddRectFilled(p, ImVec2(p.x + size, p.y + size), ImGui::GetColorU32(ImGuiCol_FrameBg));
  dl->AddCircle(c, s.min_distance * scale, ImGui::GetColorU32(ImVec4(0.5f, 0.7f, 0.5f, 0.8f)));
  if (s.max_distance <= range) dl->AddCircle(c, s.max_distance * scale, ImGui::GetColorU32(ImVec4(0.7f, 0.5f, 0.4f, 0.8f)));
  // Listener: a triangle facing up (+Z forward on screen).
  dl->AddTriangleFilled(ImVec2(c.x, c.y - 8), ImVec2(c.x - 6, c.y + 6), ImVec2(c.x + 6, c.y + 6), ImGui::GetColorU32(ImVec4(0.9f, 0.9f, 0.9f, 1)));
  ImGui::InvisibleButton("pad", ImVec2(size, size));
  if (ImGui::IsItemActive()) {
    const ImVec2 m = ImGui::GetIO().MousePos;
    pos_.x = std::clamp((m.x - c.x) / scale, -range, range);
    pos_.z = std::clamp((c.y - m.y) / scale, -range, range);
    walk_start_ = -1;
    v->set_test_position(pos_);
  }
  item_tooltip("Drag the speaker around you (you are the white triangle, facing up). Green ring: full volume; "
               "orange ring: fade distance.");
  dl->AddCircleFilled(ImVec2(c.x + pos_.x * scale, c.y - pos_.z * scale), 7, ImGui::GetColorU32(ImVec4(0.95f, 0.6f, 0.2f, 1)));

  ImGui::SameLine();
  ImGui::BeginGroup();
  // Every tester button as wide as the widest, "Walk from left to right".
  const ImVec2 button(std::max(ImGui::GetFontSize() * 10,
                                ImGui::CalcTextSize("Walk from left to right").x + ImGui::GetStyle().FramePadding.x * 2),
                      0);
  struct Preset {
    const char* label;
    SpeakerPosition p;
  };
  for (const Preset& pr : {Preset{"Left 3 m", {-3, 0, 0.3f}}, Preset{"Right 3 m", {3, 0, 0.3f}}, Preset{"Front", {0, 0, 2}},
                           Preset{"Behind", {0, 0, -2}}, Preset{"Far", {0, 0, s.max_distance}}}) {
    if (ImGui::Button(pr.label, button)) {
      pos_ = pr.p;
      walk_start_ = -1;
      v->set_test_position(pos_);
    }
  }
  // Plain words: Noto Sans has no arrow glyph (it showed "?").
  if (ImGui::Button("Walk from left to right", button)) {
    pos_ = {-4, 0, 1};
    play(*v);
    walk_start_ = ImGui::GetTime();
    last_update_ = 0;
  }
  item_tooltip("A voice walks from 4 m on your left to 4 m on your right in 4 s (10 position updates per second, "
               "like a game sends them).");
  if (ImGui::Button("Play here", button)) play(*v);
  if (ImGui::Button("Stop", button)) {
    walk_start_ = -1;
    v->stop();
  }
  const StereoGains g = v->gains_for(pos_);
  ImGui::Text("x %.1f m, z %.1f m", pos_.x, pos_.z);
  ImGui::TextDisabled("gains L %.2f / R %.2f", g.left, g.right);
  ImGui::EndGroup();

  if (walk_start_ >= 0) {
    const double t = ImGui::GetTime() - walk_start_;
    if (t >= 4.0) {
      walk_start_ = -1;
    } else if (t - last_update_ >= 0.1) {
      last_update_ = t;
      pos_.x = static_cast<float>(-4.0 + 8.0 * t / 4.0);
      v->set_test_position(pos_);
    }
    app_.request_redraw_soon();
  }
  ImGui::PopID();
  ImGui::Separator();
}

}  // namespace ulana::ui
