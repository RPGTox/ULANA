#include "ui/settings_view.hpp"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <format>

#include <imgui.h>

#include "core/input/key_names.hpp"
#include "core/text.hpp"
#include "ui/imgui_util.hpp"

namespace ulana::ui {

SettingsView::SettingsView(App& app) : app_(app), model_(app.catalog()), tts_tab_(app), stt_tab_(app), llm_tab_(app), prompts_tab_(app), actions_tab_(app), audio_tab_(app), game_mod_tab_(app) {}

SettingsStore& SettingsView::store_for(const SettingRow& row) {
  return row.scope == Scope::Game ? app_.game_settings() : app_.app_settings();
}

bool SettingsView::set_value(const SettingRow& row, SettingValue value) {
  std::string err;
  if (!store_for(row).set(row.def->id, std::move(value), &err)) {
    last_error_ = err;
    return false;
  }
  last_error_.clear();
  return true;
}

void SettingsView::draw(float width, float height) {
  ImGui::SetNextWindowPos(ImVec2(0, 0));
  ImGui::SetNextWindowSize(ImVec2(width, height));
  ImGui::Begin("##settings", nullptr,
               ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize |
                   ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus);

  draw_top_bar();
  draw_start_screen();
  draw_window_notifications();
  ImGui::Separator();

  const SettingsFilter filter{search_, app_.app_settings().get_bool("show_advanced"), app_.game_mod_tab_shown()};
  const auto tabs = model_.build(app_.game_settings(), app_.app_settings(), filter);
  if (tabs.empty()) {
    ImGui::TextDisabled(search_.empty() ? "No settings yet." : "No setting matches the search.");
  } else if (ImGui::BeginTabBar("tabs")) {
    for (const auto& tab : tabs) {
      ImGuiTabItemFlags flags = 0;
      if (select_tab_ && *select_tab_ == tab.tab) {  // start screen: "Open TTS tab"
        flags |= ImGuiTabItemFlags_SetSelected;
        select_tab_.reset();
      }
      if (!ImGui::BeginTabItem(tab.name.c_str(), nullptr, flags)) continue;
      ImGui::BeginChild("rows", ImVec2(0, 0), ImGuiChildFlags_None);
      draw_tab_extras(tab.tab);
      // Rows in runs of the same group; a group starts with its heading.
      std::size_t first = 0;
      int table_no = 0;
      while (first < tab.rows.size()) {
        const std::string& group = tab.rows[first].def->group;
        std::size_t last = first;
        while (last < tab.rows.size() && tab.rows[last].def->group == group) ++last;
        if (!group.empty()) {
          ImGui::Spacing();
          ImGui::SeparatorText(group.c_str());
          draw_group_extras(tab.tab, group);
        }
        ImGui::PushID(table_no++);
        if (ImGui::BeginTable("settings", 2, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg)) {
          ImGui::TableSetupColumn("name", ImGuiTableColumnFlags_WidthStretch, 0.42f);
          ImGui::TableSetupColumn("value", ImGuiTableColumnFlags_WidthStretch, 0.58f);
          for (std::size_t i = first; i < last; ++i) draw_row(tab.rows[i]);
          ImGui::EndTable();
        }
        ImGui::PopID();
        first = last;
      }
      ImGui::EndChild();
      ImGui::EndTabItem();
    }
    ImGui::EndTabBar();
  }
  ImGui::End();
}

void SettingsView::draw_top_bar() {
  // The ULANA wordmark on the left, 12.5 % taller than the two rows of controls, which sit centred
  // on its right; a margin below it. Hidden when the window is too narrow.
  const ImGuiStyle& style = ImGui::GetStyle();
  const float rows = ImGui::GetFrameHeight() * 2 + style.ItemSpacing.y;
  const float logo_h = std::round(rows * 1.125f);
  const bool logo = wordmark_.load(app_.root().root() / "images" / "ulana_wordmark.tga") &&
                    ImGui::GetContentRegionAvail().x >= wordmark_.width_for(logo_h) + ImGui::GetFontSize() * 34;
  if (logo) {
    const float logo_w = std::round(wordmark_.width_for(logo_h));
    // Window edge to logo: a little less than logo to the "Game" label.
    const float gap = std::round(ImGui::GetFontSize() * 1.2f);
    const float left = std::round(gap * 0.75f);
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, left - style.WindowPadding.x));
    const ImVec2 at = ImGui::GetCursorScreenPos();
    wordmark_.draw(ImVec2(std::round(at.x), std::round(at.y)), logo_h);  // whole pixels: no blur
    ImGui::Dummy(ImVec2(logo_w, logo_h + ImGui::GetFontSize() * 0.5f));  // the bottom margin
    ImGui::SameLine(0, gap);
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + (logo_h - rows) / 2);
  }
  ImGui::BeginGroup();

  // Game selector (edits that game's config.ini).
  const auto games = app_.selectable_games();
  std::string current_label = app_.active_game();
  for (const auto& [id, name] : games) {
    if (id == app_.active_game()) current_label = name;
  }
  ImGui::AlignTextToFramePadding();
  ImGui::TextUnformatted("Game");
  ImGui::SameLine();
  ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14);
  if (ImGui::BeginCombo("##game", current_label.c_str())) {
    for (const auto& [id, name] : games) {
      const bool selected = id == app_.active_game();
      if (ImGui::Selectable(std::format("{}##{}", name, id).c_str(), selected) && !selected) app_.switch_game(id);
    }
    ImGui::EndCombo();
  }
  // The game mod connection, under the selector.
  const std::string mod_status = app_.game_mod_status();
  ImGui::SameLine();
  // Game buttons, 2 x 2 and the same width:
  //   [ New game...    ] [ Import game... ]
  //   [ Remove game... ] [ Export game... ]
  {
    const char* new_label = "New game";
    const char* import_label = "Import game";
    const char* remove_label = "Remove game";
    const char* export_label = "Export game";
    float bw = 0;
    for (const char* l : {new_label, import_label, remove_label, export_label}) bw = std::max(bw, ImGui::CalcTextSize(l).x);
    bw += style.FramePadding.x * 2;
    const GameProfile& active = app_.active_profile();
    const std::string active_label = app_.game_label(app_.active_game());
    const bool running = app_.conversation() && app_.conversation()->snapshot()->running;
    ImGui::BeginGroup();
    if (ImGui::Button(new_label, ImVec2(bw, 0))) {
      new_game_ = NewGame{};
      new_source_ = "generic";
      new_error_.clear();
      ImGui::OpenPopup("New game##new_game");
    }
    ImGui::SameLine();
    if (ImGui::Button(import_label, ImVec2(bw, 0)))
      if (auto file = app_.pick_import_file()) open_import_window(to_utf8(*file));
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Add a game from a .zip someone shared. You can also drop the .zip on this window.");
    const bool removable = active.user_made;
    ImGui::BeginDisabled(!removable || running);
    if (ImGui::Button(remove_label, ImVec2(bw, 0))) {
      remove_error_.clear();
      ImGui::OpenPopup("Remove game##remove_game");
    }
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
      if (!removable) ImGui::SetTooltip("Only a game made with \"New game\" or imported can be removed.");
      else if (running) ImGui::SetTooltip("End the conversation first.");
      else if (active.replaces_shipped)
        ImGui::SetTooltip("Remove your imported %s and go back to the one shipped with ULANA.", active_label.c_str());
      else ImGui::SetTooltip("Remove %s and everything ULANA keeps for it.", active_label.c_str());
    }
    ImGui::SameLine();
    if (ImGui::Button(export_label, ImVec2(bw, 0))) {
      export_result_.clear();
      export_error_.clear();
      ImGui::OpenPopup("Export game##export_game");
    }
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Save %s as a .zip you can share (no voices, settings or memories).", active_label.c_str());
    ImGui::EndGroup();
  }
  if (!mod_status.empty()) {
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(ImVec4(0.55f, 0.85f, 0.55f, 1), "\xE2\x97\x8F %s", mod_status.c_str());
  }
  // A .zip dropped on the window opens the import window with it.
  if (auto dropped = app_.take_dropped_file()) open_import_window(to_utf8(*dropped));
  draw_new_game_popup();
  draw_remove_game_popup();
  draw_export_game_popup();
  draw_import_game_popup();
  draw_recommended_buttons();

  // Second row: search, advanced toggle, save status.
  ImGui::SetNextItemWidth(ImGui::GetFontSize() * 16);
  input_text_with_hint("##search", "Search settings", search_);
  ImGui::SameLine();
  bool adv = app_.app_settings().get_bool("show_advanced");
  if (ImGui::Checkbox("Show advanced", &adv)) app_.app_settings().set("show_advanced", adv);

  ImGui::SameLine();
  if (!last_error_.empty()) {
    ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.35f, 1), "%s", last_error_.c_str());
  } else {
    ImGui::TextDisabled(app_.save_pending() ? "Saving\xE2\x80\xA6" : "Saved");
  }
  ImGui::EndGroup();
}

// At start, a download per missing kind of model; then close (asked again at the
// next start) or never show it again. The kinds shown stay listed while it is open, so a second model can be taken.
void SettingsView::draw_start_screen() {
  const char* title = "Download models";
  if (!start_checked_) {
    start_checked_ = true;
    if (app_.start_screen_due()) {
      start_roles_.clear();
      bool voices_missing = false, stt_missing = false;
      for (const auto& s : app_.model_status()) {
        if (!s.missing || s.declined) continue;
        if (s.role == models::Role::SpeechRecognition) stt_missing = true;
        else voices_missing = true;
      }
      if (voices_missing) start_roles_ = {models::Role::VoiceDesign, models::Role::VoiceCloning};
      if (stt_missing) start_roles_.push_back(models::Role::SpeechRecognition);
      ImGui::OpenPopup(title);
    }
  }
  ImGui::SetNextWindowSize(ImVec2(ImGui::GetFontSize() * 46, 0), ImGuiCond_Appearing);
  if (!ImGui::BeginPopupModal(title, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
  ImGui::PushTextWrapPos(ImGui::GetFontSize() * 44);
  // One text with line breaks: no gap between the lines.
  ImGui::TextUnformatted(
      "ULANA ships no model: you can download them here (or later in the TTS and STT tabs).\n"
      "Voices need one voice design model and one voice cloning model.\n"
      "Speech input needs a speech recognition model.\n"
      "Each download shows its terms first.");
  ImGui::PopTextWrapPos();
  start_models_.draw(start_roles_, false, "start_models");
  ImGui::Separator();
  if (ImGui::Button("Close")) {
    app_.remind_models_later();
    ImGui::CloseCurrentPopup();
  }
  ImGui::SameLine();
  if (ImGui::Button("Don't show again")) {
    // What is still missing is declined; a later download undoes it (on_model_job).
    bool voices = app_.app_settings().get_bool("models_declined_voices");
    bool stt = app_.app_settings().get_bool("models_declined_stt");
    for (const auto& s : app_.model_status()) {
      if (!s.missing) continue;
      if (s.role == models::Role::SpeechRecognition) stt = true;
      else voices = true;
    }
    app_.decline_models(voices, stt);
    app_.remind_models_later();
    ImGui::CloseCurrentPopup();
  }
  ImGui::EndPopup();
}

// Right of the game selection, one below the other, the same width, right-aligned;
// each asks for confirmation.
void SettingsView::draw_recommended_buttons() {
  const char* settings_label = "Apply recommended settings";
  const char* prompts_label = "Apply recommended prompts";
  const ImGuiStyle& style = ImGui::GetStyle();
  const float w = std::max(ImGui::CalcTextSize(settings_label).x, ImGui::CalcTextSize(prompts_label).x) +
                  style.FramePadding.x * 2;
  ImGui::SameLine();
  // The same margin on the right as the logo's on the left.
  const float left = std::round(std::round(ImGui::GetFontSize() * 1.2f) * 0.75f);
  const float avail = ImGui::GetContentRegionAvail().x - std::max(0.0f, left - style.WindowPadding.x);
  if (avail > w) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + avail - w);
  const bool running = app_.conversation() && app_.conversation()->snapshot()->running;
  ImGui::BeginGroup();
  ImGui::BeginDisabled(running);
  if (ImGui::Button(settings_label, ImVec2(w, 0))) {
    recommended_ = recommended_changes(app_.game_settings());
    ImGui::OpenPopup("Apply recommended settings##recommended_settings");
  }
  if (running && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("End the conversation first.");
  if (ImGui::Button(prompts_label, ImVec2(w, 0))) {
    prompt_overrides_ = prompt_overrides(app_.fs(), app_.root().user_game_dir(app_.active_game()) / "prompts").size();
    ImGui::OpenPopup("Apply recommended prompts##recommended_prompts");
  }
  if (running && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("End the conversation first.");
  ImGui::EndDisabled();
  ImGui::EndGroup();

  if (ImGui::BeginPopupModal("Apply recommended settings##recommended_settings", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
    if (recommended_.empty()) {
      ImGui::TextUnformatted("Every setting of this game already has its recommended value.");
      if (ImGui::Button("Close")) ImGui::CloseCurrentPopup();
    } else {
      ImGui::TextUnformatted("These settings will take their recommended values (prompts are not changed):");
      // Every tuning setting can be listed now: past 14 rows the table scrolls (the dialog stays on screen).
      const float row_h = ImGui::GetTextLineHeightWithSpacing() + ImGui::GetStyle().CellPadding.y * 2;
      const float table_h = recommended_.size() > 14 ? row_h * 15 : 0.0f;
      ImGuiTableFlags rec_flags = ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg;
      if (table_h > 0) rec_flags |= ImGuiTableFlags_ScrollY;
      if (ImGui::BeginTable("##rec", 3, rec_flags, ImVec2(ImGui::GetFontSize() * 40, table_h))) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Setting");
        ImGui::TableSetupColumn("Now");
        ImGui::TableSetupColumn("Recommended");
        ImGui::TableHeadersRow();
        for (const auto& c : recommended_) {
          ImGui::TableNextRow();
          ImGui::TableNextColumn();
          ImGui::TextUnformatted(c.name.c_str());
          if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", c.reason.c_str());
          ImGui::TableNextColumn();
          ImGui::TextUnformatted(c.current.c_str());
          ImGui::TableNextColumn();
          ImGui::TextUnformatted(c.recommended.c_str());
        }
        ImGui::EndTable();
      }
      if (ImGui::Button("Apply")) {
        const int n = apply_recommended_settings(app_.game_settings(), recommended_);
        app_.notify(Severity::info, "config", std::to_string(n) + " setting(s) set to their recommended value.");
        ImGui::CloseCurrentPopup();
      }
      ImGui::SameLine();
      if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
  }
  if (ImGui::BeginPopupModal("Apply recommended prompts##recommended_prompts", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
    if (prompt_overrides_ == 0) {
      ImGui::TextUnformatted("Every prompt of this game already has its recommended text.");
      if (ImGui::Button("Close")) ImGui::CloseCurrentPopup();
    } else {
      ImGui::Text("%zu prompt(s) you edited will go back to their recommended text (settings are not changed).",
                  prompt_overrides_);
      if (ImGui::Button("Apply")) {
        const int n = apply_recommended_prompts(app_.fs(), app_.root().user_game_dir(app_.active_game()) / "prompts");
        app_.notify(Severity::info, "prompts", std::to_string(n) + " prompt(s) back to their recommended text.");
        prompts_tab_.reload();
        ImGui::CloseCurrentPopup();
      }
      ImGui::SameLine();
      if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
  }
}

// "New game...": a game profile for a game without a ULANA game mod, made from Generic.
void SettingsView::draw_new_game_popup() {
  ImGui::SetNextWindowSize(ImVec2(ImGui::GetFontSize() * 34, 0), ImGuiCond_Appearing);
  if (!ImGui::BeginPopupModal("New game##new_game", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
  const float wrap = ImGui::GetFontSize() * 32;
  ImGui::PushTextWrapPos(wrap);
  ImGui::TextUnformatted("A game without a ULANA game mod: you add the characters with the participants panel.");
  ImGui::PopTextWrapPos();
  ImGui::Spacing();
  const float field_w = ImGui::GetFontSize() * 22;
  if (ImGui::BeginTable("##newgame", 2, ImGuiTableFlags_SizingFixedFit)) {
    auto row = [&](const char* label, const char* tip) {
      ImGui::TableNextRow();
      ImGui::TableNextColumn();
      ImGui::AlignTextToFramePadding();
      ImGui::TextUnformatted(label);
      if (tip && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tip);
      ImGui::TableNextColumn();
      ImGui::SetNextItemWidth(field_w);
    };
    row("Name:", "The game's name: in the game selector, and given to the model so it knows which game the "
                 "conversation is in ({game_name}).");
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    if (input_text_with_hint("##name", "The Witcher 3", new_game_.name)) new_error_.clear();
    row("World name:", "Where the story takes place, given to the model in the prompts ({world_name}): \"The story "
                       "takes place in {world_name}.\" Empty: the world of <name>.");
    const std::string world_hint = "the world of " + (new_game_.name.empty() ? std::string("the game") : new_game_.name);
    input_text_with_hint("##world", world_hint.c_str(), new_game_.world_name);
    row("Settings from:", "The new game starts with a copy of this game's settings.");
    const auto games = app_.selectable_games();
    std::string source_label = new_source_;
    for (const auto& [id, name] : games)
      if (id == new_source_) source_label = name;
    if (ImGui::BeginCombo("##from", source_label.c_str())) {
      for (const auto& [id, name] : games) {
        if (!app_.path_exists(app_.root().user_game_dir(id) / "config.ini") && id != "generic") continue;
        if (ImGui::Selectable(std::format("{}##s{}", name, id).c_str(), id == new_source_)) new_source_ = id;
      }
      ImGui::EndCombo();
    }
    ImGui::EndTable();
  }
  ImGui::PushTextWrapPos(wrap);
  ImGui::TextDisabled("Saved in user/profiles/<name>/game.json. You can add characters.csv, lore.txt, prompts/ and "
                      "actions/ next to it; until then the game uses Generic's.");
  if (!new_error_.empty()) ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.35f, 1), "%s", new_error_.c_str());
  ImGui::PopTextWrapPos();
  ImGui::Separator();
  ImGui::BeginDisabled(trim(new_game_.name).empty());
  if (ImGui::Button("Create")) {
    new_error_ = app_.create_game(new_game_, new_source_);
    if (new_error_.empty()) ImGui::CloseCurrentPopup();
  }
  ImGui::EndDisabled();
  ImGui::SameLine();
  if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
  ImGui::EndPopup();
}

// "Remove game...": a warning of what goes, then a confirmation.
void SettingsView::draw_remove_game_popup() {
  ImGui::SetNextWindowSize(ImVec2(ImGui::GetFontSize() * 34, 0), ImGuiCond_Appearing);
  if (!ImGui::BeginPopupModal("Remove game##remove_game", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
  const GameProfile& p = app_.active_profile();
  const std::string label = app_.game_label(p.id);
  ImGui::PushTextWrapPos(ImGui::GetFontSize() * 32);
  ImGui::PushFont(ImGui::GetIO().Fonts->Fonts.Size > 1 ? ImGui::GetIO().Fonts->Fonts[1] : nullptr, 0.0f);
  if (p.replaces_shipped) {
    // Only the import goes.
    ImGui::TextUnformatted(("Remove your imported " + label + "?").c_str());
    ImGui::PopFont();
    ImGui::BulletText("This deletes the imported game (user/profiles/%s).", p.id.c_str());
    ImGui::BulletText("The game shipped with ULANA is used again.");
    ImGui::BulletText("Kept: its settings, prompts, characters, voices and memories (user/games/%s).", p.id.c_str());
  } else {
    ImGui::TextUnformatted(("Remove " + label + "?").c_str());
    ImGui::PopFont();
    ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.3f, 1), "This deletes for good, and cannot be undone:");
    ImGui::BulletText("its settings, prompts, characters and voices (user/games/%s)", p.id.c_str());
    ImGui::BulletText("the memories of every character met in it");
    ImGui::BulletText("the game itself (user/profiles/%s)", p.id.c_str());
    ImGui::TextUnformatted("Generic becomes the active game.");
  }
  if (!remove_error_.empty()) ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.35f, 1), "%s", remove_error_.c_str());
  ImGui::PopTextWrapPos();
  ImGui::Separator();
  if (ImGui::Button(p.replaces_shipped ? "Remove imported game" : ("Remove " + label).c_str())) {
    const std::string id = p.id;  // a copy: the profiles are reloaded by the removal
    remove_error_ = app_.remove_game(id);
    if (remove_error_.empty()) ImGui::CloseCurrentPopup();
  }
  ImGui::SameLine();
  if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
  ImGui::EndPopup();
}

// "Export game...".
void SettingsView::draw_export_game_popup() {
  ImGui::SetNextWindowSize(ImVec2(ImGui::GetFontSize() * 34, 0), ImGuiCond_Appearing);
  if (!ImGui::BeginPopupModal("Export game##export_game", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
  const std::string label = app_.game_label(app_.active_game());
  ImGui::PushTextWrapPos(ImGui::GetFontSize() * 32);
  ImGui::PushFont(ImGui::GetIO().Fonts->Fonts.Size > 1 ? ImGui::GetIO().Fonts->Fonts[1] : nullptr, 0.0f);
  ImGui::TextUnformatted(("Export " + label).c_str());
  ImGui::PopFont();
  if (export_result_.empty()) {
    ImGui::TextUnformatted("This saves the game's characters, lore, prompts and actions in one .zip file, with your "
                           "prompt edits, your own characters, your lore and your actions.");
    ImGui::TextDisabled("Not included: voices, settings, memories, API keys.");
  } else {
    ImGui::TextUnformatted("Saved:");
    ImGui::TextUnformatted(export_result_.c_str());
  }
  if (!export_error_.empty()) ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.35f, 1), "%s", export_error_.c_str());
  ImGui::PopTextWrapPos();
  ImGui::Separator();
  if (export_result_.empty()) {
    if (ImGui::Button("Export")) {
      auto file = app_.export_game(app_.active_game());
      if (file) {
        export_result_ = to_utf8(file->lexically_normal().make_preferred());
        export_error_.clear();
      } else {
        export_error_ = file.error();
      }
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
  } else {
    if (ImGui::Button("Open exports folder") && !app_.open_exports_folder()) export_error_ = "Could not open the exports folder.";
    ImGui::SameLine();
    if (ImGui::Button("Close")) ImGui::CloseCurrentPopup();
  }
  ImGui::EndPopup();
}

void SettingsView::open_import_window(const std::string& path) {
  import_path_ = path;
  import_error_.clear();
  app_.cancel_import();
  if (!import_path_.empty()) (void)app_.inspect_import(path_from_utf8(import_path_));
  ImGui::OpenPopup("Import game##import_game");
}

// "Import game...".
void SettingsView::draw_import_game_popup() {
  ImGui::SetNextWindowSize(ImVec2(ImGui::GetFontSize() * 40, 0), ImGuiCond_Appearing);
  if (!ImGui::BeginPopupModal("Import game##import_game", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
  const float wrap = ImGui::GetFontSize() * 38;
  const ImVec4 red(1.0f, 0.45f, 0.35f, 1), amber(1.0f, 0.8f, 0.3f, 1);
  ImGui::PushTextWrapPos(wrap);
  ImGui::PushFont(ImGui::GetIO().Fonts->Fonts.Size > 1 ? ImGui::GetIO().Fonts->Fonts[1] : nullptr, 0.0f);
  ImGui::TextUnformatted("Import a game");
  ImGui::PopFont();
  if (!import_path_.empty()) ImGui::TextDisabled("%s", import_path_.c_str());
  if (ImGui::Button("Choose a file\xE2\x80\xA6")) {
    if (auto file = app_.pick_import_file()) {
      import_path_ = to_utf8(*file);
      import_error_.clear();
      (void)app_.inspect_import(*file);
    }
  }
  ImGui::SameLine();
  ImGui::TextDisabled("or drop a .zip on this window");
  const auto recent = app_.recent_exports();
  if (!recent.empty()) {
    ImGui::TextDisabled("Recent exports:");
    for (std::size_t i = 0; i < recent.size() && i < 4; ++i) {
      ImGui::SameLine();
      if (ImGui::SmallButton(std::format("{}##recent{}", to_utf8(recent[i].filename()), i).c_str())) {
        import_path_ = to_utf8(recent[i]);
        import_error_.clear();
        (void)app_.inspect_import(recent[i]);
      }
    }
  }

  const auto& checked = app_.pending_import();
  bool can_import = false;
  if (checked && !checked->ok()) {
    ImGui::Separator();
    ImGui::TextColored(red, "%s", checked->refusal.c_str());
  } else if (checked) {
    const ArchiveInspection& in = *checked;
    ImGui::Separator();
    ImGui::Text("%s   (%s)", in.display_name.c_str(), in.target_id.c_str());
    ImGui::Text("  %d character(s) \xC2\xB7 %d prompt(s) \xC2\xB7 %d action(s)", in.characters, in.prompts, in.actions);
    if (!in.attribution.empty()) {
      ImGui::TextUnformatted("  Characters attribution:");
      ImGui::BeginChild("##attribution", ImVec2(0, ImGui::GetFontSize() * 5), ImGuiChildFlags_Borders);
      ImGui::TextUnformatted(in.attribution.c_str());
      ImGui::EndChild();
    }
    if (!in.transport_folders.empty()) {
      ImGui::TextColored(amber, "This game writes outside ULANA, in:");
      for (const auto& t : in.transport_folders) ImGui::BulletText("%s", to_utf8(std::filesystem::path(t).make_preferred()).c_str());
      ImGui::TextColored(amber, "Only import games from people you trust.");
    }
    if (!in.skipped.empty()) {
      std::string list;
      for (std::size_t i = 0; i < in.skipped.size() && i < 6; ++i)
        list += (i ? "; " : "") + in.skipped[i].entry + " (" + in.skipped[i].why + ")";
      if (in.skipped.size() > 6) list += "; and " + std::to_string(in.skipped.size() - 6) + " more";
      ImGui::TextDisabled("Not imported (%d): %s", static_cast<int>(in.skipped.size()), list.c_str());
    }
    switch (in.conflict) {
      case ProfileConflict::ReplacesShipped:
        ImGui::TextUnformatted(("This replaces the " + in.conflict_name + " you have now, for you. \"Remove game\" brings "
                                "back the one shipped with ULANA.").c_str());
        ImGui::TextDisabled("Your settings, memories and voices for this game are kept.");
        break;
      case ProfileConflict::ReplacesOwn:
        ImGui::TextUnformatted(("You already have " + in.conflict_name + ".").c_str());
        ImGui::TextDisabled("Your settings, memories and voices for it are kept either way.");
        break;
      case ProfileConflict::None: break;
    }
    can_import = true;
  }
  if (!import_error_.empty()) ImGui::TextColored(red, "%s", import_error_.c_str());
  ImGui::PopTextWrapPos();
  ImGui::Separator();

  auto run = [&](ImportChoice choice) {
    import_error_ = app_.import_game(choice);
    if (import_error_.empty()) {
      import_path_.clear();
      ImGui::CloseCurrentPopup();
    }
  };
  const bool blocked = app_.import_blocked();
  if (can_import) {
    const bool own = checked->conflict == ProfileConflict::ReplacesOwn;
    ImGui::BeginDisabled(blocked);
    if (own) {
      if (ImGui::Button("Replace it")) run(ImportChoice::Replace);
      ImGui::SameLine();
      if (ImGui::Button("Keep both")) run(ImportChoice::KeepBoth);
    } else {
      if (ImGui::Button("Import")) run(ImportChoice::Confirm);
    }
    ImGui::EndDisabled();
    if (blocked && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("End the conversation first.");
    ImGui::SameLine();
  }
  if (ImGui::Button(can_import ? "Cancel" : "Close")) {
    app_.cancel_import();
    ImGui::CloseCurrentPopup();
  }
  ImGui::EndPopup();
}

void SettingsView::draw_window_notifications() {
  const auto& list = app_.window_notifications();
  if (list.empty()) return;
  ImGui::Spacing();
  const size_t first = list.size() > 3 ? list.size() - 3 : 0;
  for (size_t i = first; i < list.size(); ++i) {
    const auto& n = list[i];
    const ImVec4 color = n.severity == Severity::error     ? ImVec4(1.0f, 0.45f, 0.35f, 1)
                         : n.severity == Severity::warning ? ImVec4(1.0f, 0.8f, 0.3f, 1)
                                                           : ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled);  // grey
    ImGui::TextColored(color, "%s", n.display_text().c_str());
  }
}

void SettingsView::draw_row(const SettingRow& row) {
  const SettingDefinition& d = *row.def;
  ImGui::PushID(d.id.c_str());
  ImGui::TableNextRow();
  ImGui::TableSetColumnIndex(0);
  ImGui::AlignTextToFramePadding();
  ImGui::TextUnformatted(d.name.c_str());
  item_tooltip(SettingsViewModel::tooltip(d));
  if (app_.restart_pending(d.id)) {
    ImGui::SameLine();
    ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.3f, 1), "(restart needed)");
  }

  ImGui::TableSetColumnIndex(1);
  ImGui::SetNextItemWidth(-FLT_MIN);
  switch (d.type) {
    case SettingType::Bool: {
      bool v = std::get<bool>(row.value);
      // "Start in the tray" needs "Stay in the tray": unchecked and disabled without it.
      const bool needs_stay = d.id == "start_in_tray" && !app_.app_settings().get_bool("stay_in_tray");
      ImGui::BeginDisabled(needs_stay);
      if (ImGui::Checkbox("##v", &v)) set_value(row, v);
      ImGui::EndDisabled();
      if (needs_stay && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("Turn \"Stay in the tray\" on first.");
      break;
    }
    case SettingType::Int: {
      int v = static_cast<int>(std::get<std::int64_t>(row.value));
      if (d.step >= 1) {
        // The slider counts steps, so what it shows while sliding is already a multiple of the step
        // (the lowest and highest multiples inside the range are its ends).
        const int step = static_cast<int>(d.step);
        const int lo = static_cast<int>(std::ceil(d.min / step)), hi = static_cast<int>(std::floor(d.max / step));
        int k = std::clamp(static_cast<int>(std::lround(static_cast<double>(v) / step)), lo, hi);
        // A step of 10, 100, 1000...: the step count followed by its zeros ("%d00"), exact on every frame; another
        // step: the value as a label.
        std::string zeros;
        for (int t = step; t > 1 && t % 10 == 0; t /= 10) zeros += '0';
        const bool decimal = !zeros.empty() && std::to_string(step) == "1" + zeros && lo >= 1;
        const std::string shown = decimal ? "%d" + zeros : std::to_string(k * step);
        if (ImGui::SliderInt("##v", &k, lo, hi, shown.c_str(), ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_NoInput))
          set_value(row, static_cast<std::int64_t>(k) * step);
      } else if (ImGui::SliderInt("##v", &v, static_cast<int>(d.min), static_cast<int>(d.max), "%d", ImGuiSliderFlags_AlwaysClamp)) {
        set_value(row, static_cast<std::int64_t>(v));
      }
      break;
    }
    case SettingType::Float: {
      float v = static_cast<float>(std::get<double>(row.value));
      if (ImGui::SliderFloat("##v", &v, static_cast<float>(d.min), static_cast<float>(d.max), "%.2f",
                             ImGuiSliderFlags_AlwaysClamp)) {
        // Round to 2 decimals so config.ini stays readable (0.75, not 0.7500000298).
        set_value(row, std::round(static_cast<double>(v) * 100.0) / 100.0);
      }
      break;
    }
    case SettingType::Selection: {
      const std::string& cur = std::get<std::string>(row.value);
      const bool show_effective = d.id == "text_input_mode";
      if (show_effective) ImGui::SetNextItemWidth(ImGui::GetFontSize() * 9);
      if (ImGui::BeginCombo("##v", cur.c_str())) {
        for (const auto& o : d.options) {
          if (ImGui::Selectable(o.c_str(), o == cur)) set_value(row, o);
        }
        ImGui::EndCombo();
      }
      if (show_effective) {
        // The mode actually used, after the profile and the platform capabilities.
        ImGui::SameLine();
        const bool capture = app_.modes().text_input == TextInputMode::KeyCapture;
        ImGui::TextDisabled("(in use: %s)", capture ? "key capture" : "window focus");  // no arrow glyph in Noto Sans
        if (!capture && !app_.caps().key_capture) item_tooltip("This platform cannot capture keys while the game keeps the focus.");
      }
      break;
    }
    case SettingType::Hotkey: {
      // Layout label + Set / Clear.
      const std::string& v = std::get<std::string>(row.value);
      const std::string action = d.id.substr(0, d.id.size() - std::string("_hotkey").size());
      const bool recording = app_.recording_action() == action;
      ImGui::AlignTextToFramePadding();
      if (recording) {
        ImGui::TextColored(ImVec4(0.55f, 0.8f, 1.0f, 1), "Press a key\xE2\x80\xA6 (Escape: cancel, Backspace: not assigned)");
      } else {
        ImGui::TextUnformatted(app_.key_label(v).c_str());
        item_tooltip("Stored as: " + (v.empty() ? std::string(kUnboundKeyLabel) : v));
      }
      ImGui::SameLine();
      if (recording) {
        if (ImGui::SmallButton("Cancel")) app_.cancel_recording();
      } else {
        if (ImGui::SmallButton("Set")) app_.start_recording(action);
        ImGui::SameLine();
        if (ImGui::SmallButton("Clear")) app_.set_binding(action, "");
      }
      if (!app_.record_error().empty() && !recording && app_.record_error_action() == action) {
        ImGui::SameLine();
        ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.35f, 1), "%s", app_.record_error().c_str());
      }
      break;
    }
    case SettingType::Path: {
      std::string v = std::get<std::string>(row.value);
      const bool exists = v.empty() || app_.path_exists(path_from_utf8(v));
      ImGui::SetNextItemWidth(-ImGui::GetFontSize() * 6);
      if (input_text("##v", v, ImGuiInputTextFlags_EnterReturnsTrue) || ImGui::IsItemDeactivatedAfterEdit()) set_value(row, v);
      ImGui::SameLine();
      if (exists) ImGui::TextDisabled(v.empty() ? "" : "found");
      else ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.35f, 1), "not found");
      break;
    }
    case SettingType::String: {
      std::string v = std::get<std::string>(row.value);
      input_text("##v", v);
      if (ImGui::IsItemDeactivatedAfterEdit()) set_value(row, v);
      break;
    }
    case SettingType::Voice: {
      // Voice names of the active game (library), free text allowed: a name may be designed later.
      std::string v = std::get<std::string>(row.value);
      const auto names = app_.voice_choices();
      const bool known = v.empty() || std::find(names.begin(), names.end(), v) != names.end();
      ImGui::SetNextItemWidth(-ImGui::GetFontSize() * 6);
      if (input_text("##v", v, ImGuiInputTextFlags_EnterReturnsTrue) || ImGui::IsItemDeactivatedAfterEdit()) set_value(row, v);
      ImGui::SameLine();
      if (ImGui::BeginCombo("##pick", "", ImGuiComboFlags_NoPreview)) {
        if (ImGui::Selectable("(none)", v.empty())) set_value(row, std::string());
        for (const auto& n : names) {
          if (ImGui::Selectable(n.c_str(), n == v)) set_value(row, n);
        }
        ImGui::EndCombo();
      }
      if (!known) {
        ImGui::SameLine();
        ImGui::TextDisabled("no clip yet");
        item_tooltip("No voice clip has this name yet; it can be designed when a character needs it.");
      }
      break;
    }
    case SettingType::Device: {
      const std::string& v = std::get<std::string>(row.value);
      const std::string preview = v.empty() ? std::string("System default") : v;
      if (ImGui::BeginCombo("##v", preview.c_str())) {
        if (ImGui::Selectable("System default", v.empty())) set_value(row, std::string());
        for (const auto& n : app_.device_choices(d.id)) {
          if (ImGui::Selectable(n.c_str(), n == v)) set_value(row, n);
        }
        ImGui::EndCombo();
      }
      break;
    }
  }
  if (ImGui::BeginPopupContextItem("ctx")) {
    if (ImGui::MenuItem("Reset to default", nullptr, false, !row.is_default)) store_for(row).reset(d.id);
    ImGui::EndPopup();
  }
  ImGui::PopID();
}

void SettingsView::draw_group_extras(Tab tab, const std::string& group) {
  if (tab == Tab::LLM && (group == "Conversation LLM" || group == "Summary LLM")) llm_tab_.draw_section(group == "Summary LLM");
}

void SettingsView::draw_tab_extras(Tab tab) {
  if (tab == Tab::TTS) {
    tts_tab_.draw();
    return;
  }
  if (tab == Tab::STT) {
    stt_tab_.draw();
    return;
  }
  if (tab == Tab::LLM) {
    llm_tab_.draw();  // only a note when the connection is not available; the rest is per section
    return;
  }
  if (tab == Tab::Prompts) {
    prompts_tab_.draw();
    return;
  }
  if (tab == Tab::Actions) {
    actions_tab_.draw();
    return;
  }
  if (tab == Tab::GameMod) {
    game_mod_tab_.draw();
    return;
  }
  if (tab == Tab::Audio) {
    audio_tab_.draw();
    return;
  }
  if (tab != Tab::Overlay) return;
  // Target window and test content.
  ImGui::AlignTextToFramePadding();
  ImGui::Text("Target window: %s", app_.target_label().c_str());
  {
    // The overlay cannot draw over a game in exclusive fullscreen.
    const char* note = "The overlay ONLY works with games in windowed or borderless mode, NOT in exclusive fullscreen.";
    const float w = ImGui::CalcTextSize(note).x;
    ImGui::SameLine();
    const float avail = ImGui::GetContentRegionAvail().x;
    if (avail > w) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + avail - w);
    ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.3f, 1), "%s", note);
  }
  const bool automatic = !app_.tracker() || app_.tracker()->automatic();
  ImGui::SetNextItemWidth(ImGui::GetFontSize() * 22);
  if (ImGui::BeginCombo("##pick", "Attach to window\xE2\x80\xA6")) {
    if (ImGui::Selectable("Automatic (game profiles)", automatic)) app_.handle(TrayCommand{TrayCommand::Kind::AttachAuto});
    if (ImGui::Selectable("None (normal window)")) app_.handle(TrayCommand{TrayCommand::Kind::AttachNone});
    ImGui::Separator();
    for (const auto& c : app_.window_candidates()) {
      if (ImGui::Selectable(std::format("{}##w{}", c.label, c.id).c_str())) {
        app_.handle(TrayCommand{TrayCommand::Kind::AttachWindow, c.id});
      }
    }
    ImGui::EndCombo();
  }
  ImGui::SameLine();
  if (ImGui::Button("Test overlay")) app_.test_overlay();
  item_tooltip("Shows sample subtitles, status and a notification in the overlay for 10 seconds.");
  ImGui::Separator();
}

}  // namespace ulana::ui
