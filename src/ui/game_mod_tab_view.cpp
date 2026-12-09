#include "ui/game_mod_tab_view.hpp"

#include <imgui.h>

#include "core/engine/actions.hpp"
#include "core/engine/context_filter.hpp"
#include "core/input/key_names.hpp"
#include "ui/imgui_util.hpp"

namespace ulana::ui {

void GameModTabView::draw() {
  ImGui::TextWrapped("Settings of this game's ULANA mod. They are kept with this game's settings and sent to the mod "
                     "when it connects and whenever one changes.");
  ImGui::Spacing();
  const auto events = app_.mod_events();
  if (!events.empty()) {
    ImGui::SeparatorText("Game events");
    ImGui::TextDisabled("Told: the characters hear of it with the next message. React: they answer it at once.");
    const std::string told = app_.game_settings().get_string("tracked_events");
    const std::string reacting = app_.game_settings().get_string("reacting_events");
    std::vector<std::string> defaults;
    for (const auto& e : events)
      if (e.react) defaults.push_back(e.kind);
    const auto reacts = [&](const std::string& k) { return engine::event_reacts(reacting, k, defaults); };
    // "all", "none" or the kinds that are on, separated by commas (as active_actions).
    const auto list = [&](const std::string& changed, bool value, auto&& is_on) {
      std::string out;
      bool every = true;
      for (const auto& k : events) {
        const bool v = k.kind == changed ? value : is_on(k.kind);
        every = every && v;
        if (v) out += (out.empty() ? "" : ",") + k.kind;
      }
      return every ? std::string("all") : (out.empty() ? std::string("none") : out);
    };
    // Three columns: the event (told or not), the mod's description, the participants' reaction.
    if (ImGui::BeginTable("game_events", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_SizingStretchProp)) {
      ImGui::TableSetupColumn("Event", ImGuiTableColumnFlags_WidthFixed);
      ImGui::TableSetupColumn("Description", ImGuiTableColumnFlags_WidthStretch);
      ImGui::TableSetupColumn("Participants react", ImGuiTableColumnFlags_WidthFixed,
                              ImGui::CalcTextSize("Participants react").x + ImGui::GetFontSize() * 2);
      ImGui::TableHeadersRow();
      for (const auto& e : events) {
        ImGui::PushID(e.kind.c_str());
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        bool on = engine::action_active(told, e.kind);
        if (ImGui::Checkbox(e.kind.c_str(), &on))
          app_.game_settings().set("tracked_events", list(e.kind, on, [&](const std::string& k) { return engine::action_active(told, k); }));
        item_tooltip("Told: the characters hear of this event with the next message.");
        ImGui::TableNextColumn();
        if (e.description.empty()) ImGui::TextDisabled("(no description from the mod)");
        else ImGui::TextWrapped("%s", e.description.c_str());
        ImGui::TableNextColumn();
        ImGui::BeginDisabled(!on);
        bool react = reacts(e.kind);
        if (ImGui::Checkbox("##react", &react)) app_.game_settings().set("reacting_events", list(e.kind, react, reacts));
        ImGui::EndDisabled();
        item_tooltip("The participants answer this event at once, instead of hearing of it with the next message.");
        ImGui::PopID();
      }
      ImGui::EndTable();
    }
    if (reacting != "default" && ImGui::SmallButton("Reactions: the mod's defaults"))
      app_.game_settings().set("reacting_events", std::string("default"));
  }
  if (app_.mod_forwards_external_events()) {
    // Game events that other mods send through this game's mod.
    ImGui::SeparatorText("Events from other mods");
    bool on = app_.game_settings().get_bool("external_events");
    if (ImGui::Checkbox("External mods game_event", &on)) app_.game_settings().set("external_events", on);
    item_tooltip("The characters are told of the events other mods send through this game's mod. Each of those mods "
                 "decides whether the participants answer at once.");
  }
  const auto context_keys = app_.mod_context_keys();
  if (!context_keys.empty()) draw_character_context(context_keys);
  const auto world_keys = app_.mod_world_context_keys();
  if (!world_keys.empty()) draw_world_context(world_keys);
  const auto& settings = app_.mod_settings();
  if (!settings.empty()) {
    ImGui::SeparatorText("Mod settings");
    for (const auto& s : settings) draw_setting(s);
  }
  if (events.empty() && settings.empty() && context_keys.empty() && world_keys.empty() &&
      !app_.mod_forwards_external_events())
    ImGui::TextDisabled("This game's mod has no settings.");
}

void GameModTabView::draw_character_context(const std::vector<ModContextKey>& keys) {
  ImGui::SeparatorText("Character context");
  ImGui::TextDisabled("What the mod tells the characters about you and about the others. A kind switched off is not "
                      "gathered by the mod and never reaches the characters.");
  // Each list holds the keys switched off; keys the mod no longer declares keep their choice.
  const auto toggle = [&](const char* id, const std::string& key, bool on) {
    auto off = engine::key_list(app_.game_settings().get_string(id));
    if (on) off.erase(key);
    else off.insert(key);
    std::string text;
    for (const auto& k : off) text += (text.empty() ? "" : ",") + k;
    app_.game_settings().set(id, text);
  };
  const auto off_player = engine::key_list(app_.game_settings().get_string("context_off_player"));
  const auto off_npcs = engine::key_list(app_.game_settings().get_string("context_off_npcs"));
  if (!ImGui::BeginTable("character_context", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_SizingStretchProp))
    return;
  const float check_width = ImGui::CalcTextSize("Player").x + ImGui::GetFontSize() * 2;
  ImGui::TableSetupColumn("Kind", ImGuiTableColumnFlags_WidthFixed);
  ImGui::TableSetupColumn("Description", ImGuiTableColumnFlags_WidthStretch);
  ImGui::TableSetupColumn("Player", ImGuiTableColumnFlags_WidthFixed, check_width);
  ImGui::TableSetupColumn("NPCs", ImGuiTableColumnFlags_WidthFixed, check_width);
  ImGui::TableHeadersRow();
  for (const auto& k : keys) {
    ImGui::PushID(k.key.c_str());
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::TextUnformatted(k.key.c_str());
    ImGui::TableNextColumn();
    if (k.description.empty()) ImGui::TextDisabled("(no description from the mod)");
    else ImGui::TextWrapped("%s", k.description.c_str());
    ImGui::TableNextColumn();
    bool player = !off_player.contains(k.key);
    if (ImGui::Checkbox("##player", &player)) toggle("context_off_player", k.key, player);
    item_tooltip("The mod tells the characters this about the character you play.");
    ImGui::TableNextColumn();
    bool npcs = !off_npcs.contains(k.key);
    if (ImGui::Checkbox("##npcs", &npcs)) toggle("context_off_npcs", k.key, npcs);
    item_tooltip("The mod tells the characters this about the other characters.");
    ImGui::PopID();
  }
  ImGui::EndTable();
}

void GameModTabView::draw_world_context(const std::vector<ModContextKey>& keys) {
  ImGui::SeparatorText("World context");
  ImGui::TextDisabled("What the mod tells the characters about the world around you. A kind switched off is not "
                      "gathered by the mod and never reaches the characters.");
  // The keys switched off; keys the mod no longer declares keep their choice.
  auto off = engine::key_list(app_.game_settings().get_string("context_off_world"));
  if (!ImGui::BeginTable("world_context", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_SizingStretchProp))
    return;
  ImGui::TableSetupColumn("Kind", ImGuiTableColumnFlags_WidthFixed);
  ImGui::TableSetupColumn("Description", ImGuiTableColumnFlags_WidthStretch);
  ImGui::TableSetupColumn("On", ImGuiTableColumnFlags_WidthFixed, ImGui::CalcTextSize("Player").x + ImGui::GetFontSize() * 2);
  ImGui::TableHeadersRow();
  for (const auto& k : keys) {
    ImGui::PushID(k.key.c_str());
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::TextUnformatted(k.key.c_str());
    ImGui::TableNextColumn();
    ImGui::TextWrapped("%s", k.description.c_str());
    ImGui::TableNextColumn();
    bool on = !off.contains(k.key);
    if (ImGui::Checkbox("##on", &on)) {
      if (on) off.erase(k.key);
      else off.insert(k.key);
      std::string text;
      for (const auto& o : off) text += (text.empty() ? "" : ",") + o;
      app_.game_settings().set("context_off_world", text);
    }
    item_tooltip("The mod tells the characters this about the world.");
    ImGui::PopID();
  }
  ImGui::EndTable();
}

void GameModTabView::draw_setting(const ModSetting& s) {
  ImGui::PushID(s.id.c_str());
  const nlohmann::json v = app_.mod_value(s);
  const float width = ImGui::GetFontSize() * 14;
  switch (s.type) {
    case ModSetting::Type::Bool: {
      bool b = v.is_boolean() && v.get<bool>();
      if (ImGui::Checkbox(s.label.c_str(), &b)) app_.set_mod_value(s, b);
      break;
    }
    case ModSetting::Type::Int: {
      int i = v.is_number() ? v.get<int>() : 0;
      ImGui::SetNextItemWidth(width);
      const bool changed = s.min && s.max ? ImGui::SliderInt(s.label.c_str(), &i, int(*s.min), int(*s.max))
                                          : ImGui::InputInt(s.label.c_str(), &i);
      if (changed) app_.set_mod_value(s, i);
      break;
    }
    case ModSetting::Type::Float: {
      float f = v.is_number() ? v.get<float>() : 0.0f;
      ImGui::SetNextItemWidth(width);
      bool changed = false;
      if (s.min && s.max) changed = ImGui::SliderFloat(s.label.c_str(), &f, float(*s.min), float(*s.max), "%.2f");
      else changed = ImGui::InputFloat(s.label.c_str(), &f, s.step ? float(*s.step) : 0.0f);
      if (changed) {
        if (s.step && *s.step > 0) f = float(std::round(f / *s.step) * *s.step);
        app_.set_mod_value(s, double(f));
      }
      break;
    }
    case ModSetting::Type::Choice: {
      const std::string cur = v.is_string() ? v.get<std::string>() : std::string();
      ImGui::SetNextItemWidth(width);
      if (ImGui::BeginCombo(s.label.c_str(), cur.c_str())) {
        for (const auto& o : s.options)
          if (ImGui::Selectable(o.c_str(), o == cur)) app_.set_mod_value(s, o);
        ImGui::EndCombo();
      }
      break;
    }
    case ModSetting::Type::Text:
    case ModSetting::Type::Folder:
    case ModSetting::Type::File: {
      // Folder / file: typed, or chosen with the system's browser.
      const bool path = s.type != ModSetting::Type::Text;
      const std::string stored = v.is_string() ? v.get<std::string>() : std::string();
      auto& buf = text_[s.id];
      if (!editing_.contains(s.id)) buf = stored;
      char data[1024];
      std::snprintf(data, sizeof data, "%s", buf.c_str());
      ImGui::SetNextItemWidth(path ? ImGui::GetFontSize() * 24 : width);
      if (ImGui::InputText(path ? "##path" : s.label.c_str(), data, sizeof data)) buf = data;
      if (ImGui::IsItemActive()) editing_.insert(s.id);
      else editing_.erase(s.id);
      if (ImGui::IsItemDeactivatedAfterEdit()) app_.set_mod_value(s, buf);
      if (path) {
        item_tooltip(s.description);
        ImGui::SameLine();
        if (ImGui::Button("Browse...")) app_.browse_mod_path(s);
        ImGui::SameLine();
        ImGui::TextUnformatted(s.label.c_str());
      }
      break;
    }
    case ModSetting::Type::Key: {
      // Set like a hotkey (Hotkeys tab, "Capture"): label, Set / Clear, then a key press.
      const std::string text = v.is_string() ? v.get<std::string>() : std::string();
      const std::string action = "mod:" + s.id;
      const bool recording = app_.recording_action() == action;
      ImGui::AlignTextToFramePadding();
      ImGui::TextUnformatted(s.label.c_str());
      item_tooltip(s.description);
      ImGui::SameLine(ImGui::GetFontSize() * 14);
      if (recording) {
        ImGui::TextColored(ImVec4(0.55f, 0.8f, 1.0f, 1), "Press a key\xE2\x80\xA6 (Escape: cancel, Backspace: not assigned)");
      } else {
        ImGui::TextUnformatted(text.empty() ? kUnboundKeyLabel : app_.key_label(text).c_str());
        item_tooltip("Stored as: " + (text.empty() ? std::string(kUnboundKeyLabel) : text));
      }
      ImGui::SameLine();
      if (recording) {
        if (ImGui::SmallButton("Cancel")) app_.cancel_recording();
      } else {
        if (ImGui::SmallButton("Set")) app_.start_recording(action);
        ImGui::SameLine();
        if (ImGui::SmallButton("Clear")) app_.set_mod_key(s, "");
      }
      if (!recording && app_.record_error_action() == action && !app_.record_error().empty()) {
        ImGui::SameLine();
        ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.35f, 1), "%s", app_.record_error().c_str());
      }
      break;
    }
  }
  if (s.type != ModSetting::Type::Key) item_tooltip(s.description);
  if (v != s.default_value) {
    ImGui::SameLine();
    if (ImGui::SmallButton("Default")) {
      app_.reset_mod_value(s);
      text_.erase(s.id);
      editing_.erase(s.id);
    }
  }
  ImGui::PopID();
}

}  // namespace ulana::ui
