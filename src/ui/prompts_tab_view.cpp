#include "ui/prompts_tab_view.hpp"

#include <algorithm>

#include <imgui.h>

#include "core/app/app_engine.hpp"
#include "core/app/prompt_preview.hpp"
#include "core/characters/character_list.hpp"
#include "core/text.hpp"
#include "core/games/profile_paths.hpp"
#include "ui/imgui_util.hpp"

namespace ulana::ui {

namespace {
const ImVec4 kRed(1.0f, 0.45f, 0.35f, 1);
const ImVec4 kGreen(0.55f, 0.85f, 0.55f, 1);

// The editor keeps a std::string and remembers the cursor for "click to insert".
struct EditState {
  std::string* text;
  int* cursor;
};
int edit_callback(ImGuiInputTextCallbackData* data) {
  auto* st = static_cast<EditState*>(data->UserData);
  if (data->EventFlag == ImGuiInputTextFlags_CallbackResize) {
    st->text->resize(static_cast<std::size_t>(data->BufTextLen));
    data->Buf = st->text->data();
  } else {
    *st->cursor = data->CursorPos;
  }
  return 0;
}
}  // namespace

void PromptsTabView::load_game() {
  game_ = app_.active_game();
  const GameProfile& profile = app_.active_profile();
  const Root& root = app_.root();
  parts_ = std::make_unique<prompts::PromptParts>(app_.fs(), prompts::PromptParts::Folders{root.profiles_dir() / "generic" / "prompts",
                                                                                           profile_dir(app_.fs(), root, profile.id) / "prompts",
                                                                                           root.user_game_dir(profile.id) / "prompts"});
  actions_ = load_game_actions(app_.fs(), root, profile.id, *parts_);
  characters::CharacterList list(app_.fs(), profile.id_rule);
  list.set_sources({profile_dir(app_.fs(), root, profile.id) / "characters.csv",
                    {profile_dir(app_.fs(), root, profile.id) / "character_overrides", root.user_game_dir(profile.id) / "character_overrides"}},
                   profile.id_rule);
  rows_ = list.rows();
  edited_.clear();
  for (const auto& g : prompt_part_groups(actions_))
    for (const auto& id : g.ids) refresh_edited(id);
  const std::string keep = selected_;
  selected_.clear();
  select(keep.empty() ? std::string("main_one_on_one") : keep);
}

void PromptsTabView::refresh_edited(const std::string& id) {
  edited_[id] = parts_->source(id) == prompts::PartSource::User && parts_->text(id) != parts_->default_text(id);
}

bool PromptsTabView::is_edited(const std::string& id) const {
  const auto it = edited_.find(id);
  return it != edited_.end() && it->second;
}

void PromptsTabView::select(const std::string& id) {
  if (!selected_.empty() && parts_) parts_->set_override(selected_, std::nullopt);  // unsaved edits are dropped
  selected_ = id;
  buffer_ = saved_ = parts_ ? parts_->text(id) : std::string();
  cursor_ = static_cast<int>(buffer_.size());
  status_.clear();
  preview_dirty_ = true;
}

void PromptsTabView::draw() {
  if (!parts_ || game_ != app_.active_game()) load_game();
  ImGui::TextWrapped("Every text ULANA sends to the model. An edited part is saved for this game only and used by the next "
                     "prompt; \"Reset to default\" brings the shipped text back.");
  ImGui::Spacing();
  const float list_w = std::max(ImGui::GetFontSize() * 14, ImGui::GetContentRegionAvail().x * 0.28f);
  draw_list(list_w);
  ImGui::SameLine();
  ImGui::BeginGroup();
  draw_editor();
  draw_preview();
  ImGui::EndGroup();
}

void PromptsTabView::draw_list(float width) {
  ImGui::BeginChild("parts", ImVec2(width, 0), ImGuiChildFlags_Borders);
  for (const auto& g : prompt_part_groups(actions_)) {
    if (!ImGui::CollapsingHeader(g.name.c_str(), ImGuiTreeNodeFlags_DefaultOpen)) continue;
    for (const auto& id : g.ids) {
      const std::string label = id + (is_edited(id) ? "  (edited)" : "") + "##" + id;
      if (ImGui::Selectable(label.c_str(), id == selected_) && id != selected_) select(id);
    }
  }
  ImGui::EndChild();
}

void PromptsTabView::draw_editor() {
  ImGui::Text("%s", selected_.c_str());
  ImGui::SameLine();
  ImGui::TextDisabled(is_edited(selected_) ? "(edited)" : "(default)");
  ImGui::PushTextWrapPos(0);
  ImGui::TextDisabled("%s", part_description(selected_, actions_).c_str());
  ImGui::PopTextWrapPos();

  // Variables: click to insert at the cursor.
  ImGui::TextUnformatted("Variables:");
  bool changed = false;
  for (const auto& v : prompts::allowed_variables(selected_).names) {
    ImGui::SameLine();
    if (ImGui::GetContentRegionAvail().x < ImGui::CalcTextSize(v.c_str()).x + ImGui::GetFontSize() * 2) ImGui::NewLine();
    if (v.ends_with('*')) {  // csv_*: any column of the characters list
      ImGui::TextDisabled("{%s}", v.c_str());
      item_tooltip("Any column of the characters list, e.g. {csv_age} for an age column.");
      continue;
    }
    const std::string label = "{" + v + "}##var";
    if (ImGui::SmallButton(label.c_str())) {
      const std::size_t at = std::min(static_cast<std::size_t>(std::max(cursor_, 0)), buffer_.size());
      buffer_.insert(at, "{" + v + "}");
      cursor_ = static_cast<int>(at + v.size() + 2);
      changed = true;
    }
  }

  EditState st{&buffer_, &cursor_};
  const float editor_h = ImGui::GetTextLineHeight() * 10;
  if (ImGui::InputTextMultiline("##part", buffer_.data(), buffer_.capacity() + 1, ImVec2(-1, editor_h),
                                ImGuiInputTextFlags_CallbackResize | ImGuiInputTextFlags_CallbackAlways |
                                    ImGuiInputTextFlags_WordWrap,
                                edit_callback, &st))
    changed = true;
  if (changed) {
    parts_->set_override(selected_, edited_unsaved() ? std::optional<std::string>(buffer_) : std::nullopt);
    preview_dirty_ = true;
    status_.clear();
  }

  const auto unknown = unknown_variables(selected_, buffer_);
  if (!unknown.empty()) {
    std::string list;
    for (const auto& u : unknown) list += (list.empty() ? "{" : ", {") + u + "}";
    ImGui::TextColored(kRed, "Unknown variables (never sent): %s", list.c_str());
  }

  ImGui::BeginDisabled(!edited_unsaved());
  if (ImGui::Button("Save")) {
    if (parts_->write_user(selected_, buffer_)) {
      parts_->set_override(selected_, std::nullopt);
      saved_ = buffer_;
      refresh_edited(selected_);
      status_ = "Saved: the next prompt uses it.";
    } else {
      status_ = "Could not save (see the log).";
    }
    preview_dirty_ = true;
  }
  ImGui::SameLine();
  if (ImGui::Button("Revert")) {
    buffer_ = saved_;
    parts_->set_override(selected_, std::nullopt);
    preview_dirty_ = true;
  }
  ImGui::EndDisabled();
  ImGui::SameLine();
  ImGui::BeginDisabled(parts_->source(selected_) != prompts::PartSource::User);
  if (ImGui::Button("Reset to default")) {
    parts_->set_override(selected_, std::nullopt);
    if (parts_->reset_to_default(selected_)) status_ = "The shipped text is back.";
    buffer_ = saved_ = parts_->text(selected_);
    refresh_edited(selected_);
    preview_dirty_ = true;
  }
  ImGui::EndDisabled();
  if (edited_unsaved()) {
    ImGui::SameLine();
    ImGui::TextDisabled("not saved");
  }
  if (!status_.empty()) {
    ImGui::SameLine();
    ImGui::TextColored(status_.starts_with("Could not") ? kRed : kGreen, "%s", status_.c_str());
  }
}

void PromptsTabView::draw_preview() {
  // The preview of the part being edited (with sample values), not a whole sample conversation.
  if (preview_dirty_) {
    const auto st = conversation_settings(app_.game_settings(), app_.active_profile(), app_.secrets());
    PreviewInput in;
    in.profile = &app_.active_profile();
    in.rows = rows_;
    in.player_name = st.player_name;
    in.common = st.common;
    in.actions = actions_;
    in.active_actions = st.active_actions;
    in.context_size = st.context_size;
    const prompts::TokenCounter tokens(app_.game_settings().get_float("token_chars_ratio"));
    auto text = preview_part(*parts_, tokens, in, selected_);
    has_preview_ = text.has_value();
    preview_ = text.value_or(std::string());
    preview_dirty_ = false;
  }
  if (!has_preview_) return;
  ImGui::Separator();
  ImGui::TextUnformatted("Preview (with sample values):");
  ImGui::InputTextMultiline("##preview", preview_.data(), preview_.size() + 1, ImVec2(-1, -1),
                            ImGuiInputTextFlags_ReadOnly | ImGuiInputTextFlags_WordWrap);
}

}  // namespace ulana::ui
