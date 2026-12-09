#include "core/manual/manual_panel.hpp"

#include <algorithm>

#include "core/memory/file_name_rule.hpp"
#include "core/text.hpp"

namespace ulana::manual {

namespace {
constexpr std::size_t kMaxNameBytes = 100;
constexpr std::size_t kMaxReasonBytes = 300;
constexpr std::size_t kFieldCount = 5;  // Race, Gender, Voice, Save, Create

bool same(std::string_view a, std::string_view b) { return fold_name(a) == fold_name(b); }

std::string row_detail(const NameRow& r) {
  std::string d = r.race;
  if (!r.gender.empty()) d += (d.empty() ? "" : ", ") + r.gender;
  return d;
}

bool listed(const std::vector<std::string>& list, std::string_view name) {
  return std::any_of(list.begin(), list.end(), [&](const std::string& p) { return same(p, name); });
}
}  // namespace

// --- screens -------------------------------------------------------------------------------------

ManualPanel::Screen ManualPanel::home(const PanelContext& ctx) const {
  if (mode_ == Mode::Running) return Screen::Menu;
  return ctx.player_setting.empty() ? Screen::PlayAs : Screen::Add;
}

void ManualPanel::go(Screen s) {
  screen_ = s;
  suggestion_ = -1;
  message_.clear();
  if (s == Screen::Reason) reason_.clear();
  if (s != Screen::Which) expanded_.reset();
  if (s != Screen::Create) creating_.reset();
}

void ManualPanel::go_home(const PanelContext& ctx) {
  name_.clear();
  play_as_.clear();
  go(home(ctx));
  menu_focus_ = 0;
}

std::vector<ManualPanel::Action> ManualPanel::menu(const PanelContext& ctx) const {
  std::vector<Action> a{Action::Add};
  if (!ctx.participants.empty()) a.push_back(Action::Remove);
  if (ctx.show_switching) a.push_back(Action::PlayAs);
  a.push_back(Action::End);
  return a;
}

void ManualPanel::open(const PanelContext& ctx) {
  mode_ = ctx.running ? Mode::Running : Mode::Start;
  go_home(ctx);
}

void ManualPanel::close() {
  mode_ = Mode::Closed;
  expanded_.reset();
  creating_.reset();
  message_.clear();
}

PanelOutput ManualPanel::sync(const PanelContext& ctx) {
  PanelOutput out;
  if (mode_ == Mode::Closed) return out;
  const Mode want = ctx.running ? Mode::Running : Mode::Start;
  if (want != mode_) {
    mode_ = want;
    const std::string kept = message_;  // e.g. why the start failed
    go_home(ctx);
    if (!ctx.running) message_ = kept;
    out.changed = true;
    return out;
  }
  if (mode_ == Mode::Running) {
    // The participant being removed left meanwhile, or the menu lost a line.
    if (screen_ == Screen::Reason && reason_for_ == ReasonFor::Remove && !listed(ctx.participants, pending_name_)) {
      go(Screen::Menu);
      out.changed = true;
    }
    if (screen_ == Screen::PickRemove && !listed(ctx.participants, remove_focus_)) {
      if (ctx.participants.empty()) go(Screen::Menu);
      else remove_focus_ = ctx.participants.front();
      out.changed = true;
    }
    if (menu_focus_ >= menu(ctx).size()) menu_focus_ = menu(ctx).size() - 1;
  }
  return out;
}

// --- typing --------------------------------------------------------------------------------------

TextEdit* ManualPanel::edited_text() {
  switch (screen_) {
    case Screen::Add: return &name_;
    case Screen::PlayAs: return &play_as_;
    case Screen::Reason: return &reason_;
    case Screen::Create:
      if (field_focus_ == 0) return &race_;
      if (field_focus_ == 1) return &gender_;
      if (field_focus_ == 2) return &voice_;
      return nullptr;
    default: return nullptr;
  }
}

std::vector<Suggestion> ManualPanel::suggestions(const PanelContext& ctx) const {
  if (screen_ == Screen::Create && field_focus_ == 2) {
    std::vector<Suggestion> out;
    const std::string q = search_fold(voice_.text());
    if (q.empty()) return out;
    for (const auto& v : ctx.voices) {
      if (search_fold(v).find(q) != std::string::npos) out.push_back({v, NameSource::List, {}});
      if (out.size() == 8) break;
    }
    return out;
  }
  if (!ctx.names) return {};
  if (screen_ == Screen::Add) return ctx.names->query(name_.text());
  if (screen_ == Screen::PlayAs) return ctx.names->query(play_as_.text());
  return {};
}

PanelOutput ManualPanel::on_char(std::string_view utf8, const PanelContext& ctx) {
  PanelOutput out;
  if (mode_ == Mode::Closed) return out;
  (void)ctx;
  TextEdit* t = edited_text();
  if (!t) {
    // Key-capture mode types a space as a character: it toggles "Save to my characters".
    if (utf8 == " " && screen_ == Screen::Create && field_focus_ == 3) {
      save_ = !save_;
      out.changed = true;
    }
    return out;
  }
  const std::size_t limit = t == &reason_ ? kMaxReasonBytes : kMaxNameBytes;
  for (char c : utf8)
    if (static_cast<unsigned char>(c) < 0x20) return out;  // control characters never type
  if (!t->insert(utf8, limit)) return out;
  suggestion_ = -1;
  message_.clear();
  out.changed = true;
  return out;
}

// --- keys ----------------------------------------------------------------------------------------

void ManualPanel::move(int by, const PanelContext& ctx) {
  auto step = [by](std::size_t i, std::size_t n) {
    return n == 0 ? 0 : static_cast<std::size_t>(((static_cast<int>(i) + by) % static_cast<int>(n) + static_cast<int>(n)) %
                                                 static_cast<int>(n));
  };
  switch (screen_) {
    case Screen::Menu: menu_focus_ = step(menu_focus_, menu(ctx).size()); break;
    case Screen::PickRemove: {
      const auto& p = ctx.participants;
      std::size_t i = 0;
      while (i < p.size() && !same(p[i], remove_focus_)) ++i;
      if (!p.empty()) remove_focus_ = p[step(i < p.size() ? i : 0, p.size())];
      break;
    }
    case Screen::Which:
      if (expanded_) expanded_row_ = step(expanded_row_, expanded_->rows.size());
      break;
    case Screen::Create:
      field_focus_ = step(field_focus_, kFieldCount);
      suggestion_ = -1;
      break;
    default: break;
  }
}

PanelOutput ManualPanel::on_key(const KeyEvent& key, const PanelContext& ctx) {
  PanelOutput out;
  if (mode_ == Mode::Closed || !key.down) return out;
  out.changed = true;
  const std::string& c = key.code;

  if (c == "Escape") {
    // Back one step; the first screen closes.
    switch (screen_) {
      case Screen::Which:
      case Screen::Create: go(Screen::Add); break;
      case Screen::Reason: go(reason_for_ == ReasonFor::Remove ? Screen::PickRemove : Screen::Menu); break;
      case Screen::PickRemove: go(Screen::Menu); break;
      default:
        if (screen_ != home(ctx)) {
          go(home(ctx));
        } else {
          close();
          out.closed = true;
        }
    }
    return out;
  }
  if (c == "Enter" || c == "NumpadEnter") return enter(ctx);
  // Left / Right / Home / End move the cursor in the field; Backspace / Delete remove around it.
  if (c == "Backspace" || c == "Delete" || c == "ArrowLeft" || c == "ArrowRight" || c == "Home" || c == "End") {
    if (TextEdit* t = edited_text()) {
      const std::size_t before = t->text().size();
      t->key(c);
      if (t->text().size() != before) {
        suggestion_ = -1;
        message_.clear();
      }
    }
    return out;
  }
  if (c == "Tab") {
    if (screen_ == Screen::Create) move(key.shift ? -1 : 1, ctx);
    else if (mode_ == Mode::Start && screen_ == Screen::Add) {
      play_as_.clear();
      go(Screen::PlayAs);
    }
    return out;
  }
  if (c == "ArrowDown" || c == "ArrowUp") {
    const auto sugg = suggestions(ctx);
    if (!sugg.empty()) {
      const int n = static_cast<int>(sugg.size());
      if (c == "ArrowDown") suggestion_ = suggestion_ + 1 >= n ? -1 : suggestion_ + 1;
      else suggestion_ = suggestion_ <= -1 ? n - 1 : suggestion_ - 1;
    } else {
      move(c == "ArrowDown" ? 1 : -1, ctx);
    }
    return out;
  }
  if (c == "Space" && screen_ == Screen::Create && field_focus_ == 3) {
    save_ = !save_;
    return out;
  }
  out.changed = false;
  return out;
}

PanelOutput ManualPanel::enter(const PanelContext& ctx) {
  PanelOutput out;
  out.changed = true;
  switch (screen_) {
    case Screen::Menu: {
      const auto items = menu(ctx);
      switch (items[std::min(menu_focus_, items.size() - 1)]) {
        case Action::Add:
          name_.clear();
          go(Screen::Add);
          break;
        case Action::PlayAs:
          play_as_.clear();
          go(Screen::PlayAs);
          break;
        case Action::Remove:
          remove_focus_ = ctx.participants.empty() ? std::string() : ctx.participants.back();
          go(Screen::PickRemove);
          break;
        case Action::End:
          reason_for_ = ReasonFor::End;
          go(Screen::Reason);
          break;
      }
      return out;
    }
    case Screen::PickRemove:
      if (!listed(ctx.participants, remove_focus_)) return out;
      pending_name_ = remove_focus_;
      reason_for_ = ReasonFor::Remove;
      go(Screen::Reason);
      return out;
    case Screen::Reason:
      if (reason_for_ == ReasonFor::Remove) out.requests.push_back(engine::RemoveCharacter{pending_name_, std::string(trim(reason_.text())), false});
      else out.requests.push_back(engine::EndConversation{std::string(trim(reason_.text()))});
      go(Screen::Menu);
      menu_focus_ = 0;
      return out;
    case Screen::Which: {
      const Suggestion s = *expanded_;
      const NameRow row = s.rows[std::min(expanded_row_, s.rows.size() - 1)];
      return add(ctx, s.name, &row);
    }
    case Screen::Add: return enter_add(ctx);
    case Screen::PlayAs: return commit_play_as(ctx);
    case Screen::Create:
      if (field_focus_ == 4) return create(ctx);
      if (field_focus_ == 2) {
        const auto sugg = suggestions(ctx);
        if (suggestion_ >= 0 && suggestion_ < static_cast<int>(sugg.size())) voice_.set(sugg[static_cast<std::size_t>(suggestion_)].name);
      }
      suggestion_ = -1;
      ++field_focus_;
      return out;
  }
  return out;
}

PanelOutput ManualPanel::enter_add(const PanelContext& ctx) {
  PanelOutput out;
  out.changed = true;
  const auto sugg = suggestions(ctx);
  std::optional<Suggestion> picked;
  if (suggestion_ >= 0 && suggestion_ < static_cast<int>(sugg.size())) {
    picked = sugg[static_cast<std::size_t>(suggestion_)];
  } else {
    const std::string typed(trim(name_.text()));
    if (typed.empty()) return out;
    if (ctx.names)
      if (const Suggestion* s = ctx.names->find(typed)) picked = *s;
    if (!picked) return add(ctx, typed, nullptr);
  }
  suggestion_ = -1;
  if (picked->rows.size() > 1) {
    if (refuse(ctx, picked->name, false)) return out;
    expanded_ = *picked;
    expanded_row_ = 0;
    screen_ = Screen::Which;
    return out;
  }
  return add(ctx, picked->name, picked->rows.empty() ? nullptr : &picked->rows[0]);
}

std::string ManualPanel::played(const PanelContext& ctx) const {
  if (mode_ == Mode::Running) return ctx.player;
  return ctx.player_setting.empty() ? std::string("Player") : ctx.player_setting;
}

bool ManualPanel::refuse(const PanelContext& ctx, const std::string& name, bool as_player) {
  if (const std::string why = memory::name_refusal(name); !why.empty()) {
    message_ = why;
    return true;
  }
  if (!as_player && same(name, played(ctx))) {
    message_ = name + " is the character you play.";
    return true;
  }
  if (mode_ == Mode::Running && !as_player && listed(ctx.participants, name)) {
    message_ = name + " is already in the conversation: ULANA cannot hold two characters with the same name.";
    return true;
  }
  return false;
}

PanelOutput ManualPanel::add(const PanelContext& ctx, const std::string& name, const NameRow* row) {
  PanelOutput out;
  out.changed = true;
  if (refuse(ctx, name, false)) return out;
  if (mode_ == Mode::Start && !ctx.start_block.empty()) {
    message_ = ctx.start_block;
    return out;
  }
  const bool known = row != nullptr || (ctx.names && ctx.names->find(name));
  if (!known && ctx.create_characters && screen_ != Screen::Create) {
    // A name ULANA does not know: give it race, gender and voice.
    go(Screen::Create);
    creating_ = name;
    race_.clear();
    gender_.clear();
    voice_.clear();
    save_ = true;
    field_focus_ = 0;
    return out;
  }
  engine::CharacterFacts f;
  f.name = name;
  if (row) {
    f.unique_id = row->unique_id;
    f.template_id = row->template_id;
    f.race = row->race;
    f.gender = row->gender;
  }
  if (mode_ == Mode::Start) {
    engine::CharacterFacts player;
    player.name = played(ctx);
    player.is_player = true;
    if (ctx.player_setting.empty()) out.player_name = player.name;
    out.requests.push_back(engine::StartConversation{{player, f}, ""});
    name_.clear();
    go(Screen::Add);  // the conversation starting shows the menu (sync)
  } else {
    out.requests.push_back(engine::AddCharacter{f, ""});
    name_.clear();
    go(Screen::Menu);
    menu_focus_ = 0;
  }
  return out;
}

PanelOutput ManualPanel::create(const PanelContext& ctx) {
  PanelOutput out;
  out.changed = true;
  if (!creating_) return out;
  const std::string name = *creating_;
  std::string gender = ascii_lower(std::string(trim(gender_.text())));
  if (gender == "m") gender = "male";
  if (gender == "f") gender = "female";
  if (!gender.empty() && gender != "male" && gender != "female" && gender != "other") {
    message_ = "Gender: male, female, other or empty.";
    return out;
  }
  NameRow row;
  row.race = std::string(trim(race_.text()));
  row.gender = gender;
  const std::string voice(trim(voice_.text()));
  const bool save = save_;
  PanelOutput added = add(ctx, name, &row);
  if (!added.requests.empty() && save) {
    PersonalCharacter pc;
    pc.name = name;
    pc.race = row.race;
    pc.gender = row.gender;
    pc.voice = voice;
    added.save = pc;
  }
  return added;
}

PanelOutput ManualPanel::commit_play_as(const PanelContext& ctx) {
  PanelOutput out;
  out.changed = true;
  const auto sugg = suggestions(ctx);
  std::string name(trim(play_as_.text()));
  if (suggestion_ >= 0 && suggestion_ < static_cast<int>(sugg.size())) name = sugg[static_cast<std::size_t>(suggestion_)].name;
  suggestion_ = -1;
  if (name.empty()) {
    if (screen_ == home(ctx)) message_ = "Type the name of the character you play.";
    else go(home(ctx));  // nothing typed: no change
    return out;
  }
  if (refuse(ctx, name, true)) return out;
  play_as_.clear();
  if (mode_ == Mode::Start) {
    out.player_name = name;
    go(Screen::Add);
    return out;
  }
  if (!same(name, ctx.player)) {
    engine::PlayerChanged pc;
    pc.new_player.name = name;
    pc.new_player.is_player = true;
    pc.old_player = ctx.player;  // is_near: unknown, the game's default applies
    out.requests.push_back(pc);
    out.player_name = name;
  }
  go(Screen::Menu);
  menu_focus_ = 0;
  return out;
}

// --- view ----------------------------------------------------------------------------------------

ParticipantsPanelState ManualPanel::view(const PanelContext& ctx) const {
  ParticipantsPanelState v;
  v.open = mode_ != Mode::Closed;
  if (!v.open) return v;
  v.message = message_;
  const std::string player = mode_ == Mode::Running ? ctx.player : ctx.player_setting;
  if (!player.empty()) v.subtitle = "playing as " + player;
  auto field = [&](std::string label, const TextEdit& text, bool focused = true) {
    PanelRowView r;
    r.kind = PanelRowView::Kind::field;
    r.label = std::move(label);
    r.text = text.text();
    r.cursor = text.cursor();
    r.focused = focused;
    v.rows.push_back(std::move(r));
  };
  auto item = [&](PanelRowView::Kind kind, std::string label, bool focused) {
    PanelRowView r;
    r.kind = kind;
    r.label = std::move(label);
    r.focused = focused;
    v.rows.push_back(std::move(r));
  };
  auto add_suggestions = [&] {
    const auto sugg = suggestions(ctx);
    for (std::size_t i = 0; i < sugg.size(); ++i) {
      const auto& s = sugg[i];
      std::string detail;
      if (s.rows.size() > 1) detail = std::to_string(s.rows.size()) + " characters";
      else if (s.rows.size() == 1) detail = row_detail(s.rows[0]);
      else if (s.source == NameSource::Met) detail = "met";
      v.suggestions.push_back({s.name, detail, static_cast<int>(i) == suggestion_});
    }
  };

  switch (screen_) {
    case Screen::Menu: {
      v.title = "Participants";
      for (const auto& p : ctx.participants) item(PanelRowView::Kind::info, p, false);
      const auto items = menu(ctx);
      for (std::size_t i = 0; i < items.size(); ++i) {
        const char* label = items[i] == Action::Add      ? "Add a character"
                            : items[i] == Action::Remove ? "Remove a character"
                            : items[i] == Action::PlayAs ? "Play as another character"
                                                         : "End the conversation";
        item(PanelRowView::Kind::action, label, i == std::min(menu_focus_, items.size() - 1));
        if (i == 0) v.rows.back().separator_before = !ctx.participants.empty();
      }
      v.hint = "Up / Down: choose \xC2\xB7 Enter: open \xC2\xB7 Esc: close";
      break;
    }
    case Screen::Add:
      v.title = "Add a character";
      field("Name", name_);
      add_suggestions();
      v.hint = mode_ == Mode::Start
                   ? "Enter: add and start \xC2\xB7 Up / Down: suggestions \xC2\xB7 Tab: play as another character \xC2\xB7 Esc: close"
                   : "Enter: add \xC2\xB7 Up / Down: suggestions \xC2\xB7 Esc: back";
      break;
    case Screen::PlayAs:
      v.title = mode_ == Mode::Start && ctx.player_setting.empty() ? "Who do you play?" : "Play as another character";
      field("Name", play_as_);
      add_suggestions();
      v.hint = std::string("Enter: play as \xC2\xB7 Up / Down: suggestions \xC2\xB7 Esc: ") + (screen_ == home(ctx) ? "close" : "back");
      break;
    case Screen::PickRemove:
      v.title = "Remove a character";
      for (const auto& p : ctx.participants) item(PanelRowView::Kind::participant, p, same(p, remove_focus_));
      v.hint = "Up / Down: choose \xC2\xB7 Enter: next \xC2\xB7 Esc: back";
      break;
    case Screen::Reason:
      v.title = reason_for_ == ReasonFor::Remove ? "Remove " + pending_name_ : std::string("End the conversation");
      field("Reason (optional)", reason_);
      v.hint = std::string(reason_for_ == ReasonFor::Remove ? "Enter: remove" : "Enter: end") +
               " \xC2\xB7 Esc: back \xC2\xB7 the reason can stay empty";
      break;
    case Screen::Which:
      v.title = "Which " + (expanded_ ? expanded_->name : std::string()) + "?";
      if (expanded_)
        for (std::size_t i = 0; i < expanded_->rows.size(); ++i)
          v.suggestions.push_back({expanded_->name, row_detail(expanded_->rows[i]), i == expanded_row_});
      v.hint = "Up / Down: choose \xC2\xB7 Enter: add \xC2\xB7 Esc: back";
      break;
    case Screen::Create: {
      v.title = "New character: " + creating_.value_or(std::string());
      field("Race", race_, field_focus_ == 0);
      field("Gender", gender_, field_focus_ == 1);
      field("Voice", voice_, field_focus_ == 2);
      PanelRowView save;
      save.kind = PanelRowView::Kind::toggle;
      save.label = "Save to my characters";
      save.text = save_ ? "yes" : "no";
      save.focused = field_focus_ == 3;
      v.rows.push_back(std::move(save));
      item(PanelRowView::Kind::action, "Add " + creating_.value_or(std::string()), field_focus_ == 4);
      add_suggestions();
      v.hint = "Up / Down / Tab: move \xC2\xB7 Space: save on / off \xC2\xB7 Enter: next / add \xC2\xB7 Esc: back";
      break;
    }
  }
  return v;
}

}  // namespace ulana::manual
