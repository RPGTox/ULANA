#include "ui/actions_tab_view.hpp"

#include <imgui.h>

#include "core/games/profile_paths.hpp"
#include "ui/imgui_util.hpp"

namespace ulana::ui {

void ActionsTabView::load_game() {
  game_ = app_.active_game();
  const Root& root = app_.root();
  // The same folders, in the same order, as a conversation (app_engine.cpp load_game_actions).
  actions_ = engine::load_actions(app_.fs(), {root.profiles_dir() / "generic" / "actions", profile_dir(app_.fs(), root, game_) / "actions",
                                              root.user_game_dir(game_) / "actions"});
}

void ActionsTabView::draw() {
  if (game_ != app_.active_game() || actions_.empty()) load_game();
  ImGui::TextWrapped("The actions characters can take in this game. A character uses an action by starting its line with the "
                     "action's keyword; ULANA then does it (or the game mod does). Turn off the ones you do not want. "
                     "Each action's instructions to the model are in the Prompts tab (Actions).");
  ImGui::Spacing();
  if (actions_.empty()) {
    ImGui::TextDisabled("This game has no actions.");
    return;
  }
  const std::string setting = app_.game_settings().get_string("active_actions");
  if (ImGui::BeginTable("##actions", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_SizingStretchProp)) {
    ImGui::TableSetupColumn("On", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("Action", ImGuiTableColumnFlags_WidthStretch, 1.2f);
    ImGui::TableSetupColumn("Used in", ImGuiTableColumnFlags_WidthStretch, 0.9f);
    ImGui::TableSetupColumn("What it does", ImGuiTableColumnFlags_WidthStretch, 3.0f);
    ImGui::TableHeadersRow();
    for (const auto& a : actions_) {
      ImGui::PushID(a.identifier.c_str());
      ImGui::TableNextRow();
      ImGui::TableSetColumnIndex(0);
      bool on = engine::action_active(setting, a.identifier);
      if (ImGui::Checkbox("##on", &on)) app_.game_settings().set("active_actions", engine::active_actions_with(actions_, setting, a.identifier, on));
      ImGui::TableSetColumnIndex(1);
      ImGui::AlignTextToFramePadding();
      ImGui::TextUnformatted(a.name.empty() ? a.identifier.c_str() : a.name.c_str());
      item_tooltip("Identifier: " + a.identifier);
      ImGui::SameLine();
      ImGui::TextDisabled("(keyword: %s)", a.key.c_str());
      ImGui::TableSetColumnIndex(2);
      ImGui::AlignTextToFramePadding();
      const char* where = a.one_on_one && a.multi_npc ? "one-on-one and groups" : a.multi_npc ? "groups" : a.one_on_one ? "one-on-one" : "never";
      ImGui::TextUnformatted(where);
      ImGui::TableSetColumnIndex(3);
      ImGui::AlignTextToFramePadding();
      ImGui::PushTextWrapPos(0);
      ImGui::TextUnformatted(a.description.c_str());
      ImGui::PopTextWrapPos();
      ImGui::PopID();
    }
    ImGui::EndTable();
  }
}

}  // namespace ulana::ui
