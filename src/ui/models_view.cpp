#include "ui/models_view.hpp"

#include <algorithm>
#include <format>
#include <optional>

#include <imgui.h>

#include "core/text.hpp"
#include "ui/imgui_util.hpp"

namespace ulana::ui {

namespace {
const ImVec4 kGood(0.55f, 0.85f, 0.55f, 1);
const ImVec4 kBad(1.0f, 0.45f, 0.35f, 1);
const ImVec4 kAccent(0.75f, 0.61f, 1, 1);
const ImVec4 kWarn(1, 0.8f, 0.3f, 1);
constexpr const char* kCloningWarning =
    "Never clone the voice of a voice actor, or of anyone, without their explicit authorization.";

// "english" -> "English".
std::string display_language(std::string l) {
  if (!l.empty() && l[0] >= 'a' && l[0] <= 'z') l[0] = static_cast<char>(l[0] - 'a' + 'A');
  return l;
}

std::string gb(std::uint64_t bytes) {
  if (bytes >= 1000000000ull) return std::format("{:.1f} GB", static_cast<double>(bytes) / 1e9);
  return std::format("{} MB", (bytes + 500000) / 1000000);
}

const char* role_title(models::Role r) {
  switch (r) {
    case models::Role::VoiceDesign: return "Voice design";
    case models::Role::VoiceCloning: return "Voice cloning (speaking)";
    case models::Role::SpeechRecognition: return "Speech recognition";
    case models::Role::Support: return "Support files";
  }
  return "";
}

const char* role_help(models::Role r) {
  switch (r) {
    case models::Role::VoiceDesign: return "Makes an original voice for a character that has no voice clip.";
    case models::Role::VoiceCloning: return "Speaks the lines in the voice of a clip (shipped, designed or yours).";
    case models::Role::SpeechRecognition: return "Turns what you say into text (speech input).";
    case models::Role::Support: return "";
  }
  return "";
}

bool active(models::JobState s) {
  return s == models::JobState::Queued || s == models::JobState::Downloading || s == models::JobState::Verifying ||
         s == models::JobState::Converting || s == models::JobState::Installing;
}

// The bold font of the current ImGui context (loaded second by load_fonts), or the current font.
ImFont* bold_font() {
  const auto& fonts = ImGui::GetIO().Fonts->Fonts;
  return fonts.Size > 1 ? fonts[1] : nullptr;
}

void wrapped(const std::string& text, std::optional<ImVec4> color = std::nullopt, bool bold = false) {
  ImFont* b = bold ? bold_font() : nullptr;
  if (b) ImGui::PushFont(b, 0.0f);
  if (color) ImGui::PushStyleColor(ImGuiCol_Text, *color);
  ImGui::TextWrapped("%s", text.c_str());
  if (color) ImGui::PopStyleColor();
  if (b) ImGui::PopFont();
}

// A URL drawn as a link; a click opens it in the browser.
void link(App& app, const std::string& url) {
  ImGui::PushStyleColor(ImGuiCol_Text, kAccent);
  ImGui::TextWrapped("%s", url.c_str());
  ImGui::PopStyleColor();
  if (ImGui::IsItemHovered()) {
    ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
    ImGui::GetWindowDrawList()->AddLine(ImVec2(a.x, b.y), b, ImGui::GetColorU32(kAccent));
  }
  if (ImGui::IsItemClicked()) app.open_url(url);
}

// Terms text: lines joined into paragraphs (a blank line separates them), word-wrapped; a line that is a URL is a
// clickable link; a paragraph written **like this** is bold.
void draw_terms_text(App& app, const std::string& text) {
  std::string para;
  const auto flush = [&] {
    std::string p(trim(para));
    para.clear();
    if (p.empty()) return;
    const bool bold = p.size() > 4 && p.rfind("**", 0) == 0 && p.compare(p.size() - 2, 2, "**") == 0;
    if (bold) p = p.substr(2, p.size() - 4);
    wrapped(p, std::nullopt, bold);
  };
  for (const auto& raw : split_lines(text)) {
    const std::string line(trim(raw));
    if (line.empty()) {
      flush();
      ImGui::Spacing();
    } else if (line.rfind("https://", 0) == 0 && line.find(' ') == std::string::npos) {
      flush();
      link(app, line);
    } else {
      para += (para.empty() ? "" : " ") + line;
    }
  }
  flush();
}

bool needs_tokenizer(const models::CatalogModel& m) {
  return std::find(m.needs.begin(), m.needs.end(), "qwen3_tokenizer") != m.needs.end();
}
}  // namespace

std::string ModelsView::size_text(const models::CatalogModel& m) const {
  const std::uint64_t n = m.source_bytes();
  // A Qwen3-TTS model also needs the speech tokenizer once.
  if (needs_tokenizer(m))
    if (const auto* t = app_.model_catalog()->find("qwen3_tokenizer"); t && !app_.model_installed(*t))
      return gb(n) + " + " + gb(t->source_bytes()) + " tokenizer";
  return gb(n);
}

std::string ModelsView::terms_text(const std::string& licence) {
  auto t = app_.fs().read_text(app_.recipes_dir() / "terms" / (licence + ".md"));
  return t ? *t : "Licence: " + licence + " (terms file missing: model_recipes/terms/" + licence + ".md).";
}

void ModelsView::draw(const std::vector<models::Role>& roles, bool only_missing, const char* id) {
  ImGui::PushID(id);
  if (!app_.model_catalog()) {
    ImGui::TextDisabled("The model list (model_recipes/catalog.json) is missing.");
    ImGui::PopID();
    return;
  }
  if (!app_.model_jobs()) ImGui::TextDisabled("Downloads are not available in this build.");
  const auto status = app_.model_status();
  for (models::Role r : roles) {
    if (only_missing) {
      bool missing = false;
      for (const auto& s : status)
        if (s.role == r && s.missing) missing = true;
      if (!missing) continue;
    }
    draw_role(r);
  }
  draw_terms();
  ImGui::PopID();
}

void ModelsView::draw_role(models::Role role) {
  ImGui::PushID(static_cast<int>(role));
  ImGui::SeparatorText(role_title(role));
  ImGui::TextDisabled("%s", role_help(role));
  // Recommended models first (Pocket TTS is one row for its languages).
  std::vector<const models::CatalogModel*> pocket, others;
  for (const auto* m : app_.model_catalog()->with_role(role)) (m->kind == models::Kind::PocketConvert ? pocket : others).push_back(m);
  std::stable_sort(others.begin(), others.end(), [](const auto* a, const auto* b) { return a->recommended > b->recommended; });
  const ImGuiTableFlags flags = ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_PadOuterX | ImGuiTableFlags_RowBg;
  // Model, size, licence, the Download button, then the status.
  if (ImGui::BeginTable("##models", 5, flags)) {
    const float button_w = ImGui::CalcTextSize("Download").x + ImGui::GetStyle().FramePadding.x * 2;
    ImGui::TableSetupColumn("Model", ImGuiTableColumnFlags_WidthStretch, 2.6f);
    ImGui::TableSetupColumn("Size", ImGuiTableColumnFlags_WidthStretch, 1.3f);
    ImGui::TableSetupColumn("Licence", ImGuiTableColumnFlags_WidthStretch, 1.3f);
    ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, button_w);
    ImGui::TableSetupColumn("Status", ImGuiTableColumnFlags_WidthStretch, 2.6f);
    if (!pocket.empty() && pocket.front()->recommended) draw_pocket_group(pocket);
    for (const auto* m : others)
      if (m->recommended) draw_model(*m);
    if (!pocket.empty() && !pocket.front()->recommended) draw_pocket_group(pocket);
    for (const auto* m : others)
      if (!m->recommended) draw_model(*m);
    ImGui::EndTable();
  }
  ImGui::PopID();
}

void ModelsView::draw_job_state(const models::CatalogModel& m, bool& busy) {
  busy = false;
  auto* jobs = app_.model_jobs();
  if (!jobs) return;
  const auto j = jobs->job_for(m.id);
  if (!j || j->state == models::JobState::Ready) return;
  ImGui::PushID(m.id.c_str());
  if (active(j->state)) {
    busy = true;
    // One steady bar for the download: each file's check keeps the bar and its label (they flashed between a
    // percentage and the moving "checking" bar before). A long check (a big file) says so after a moment.
    const float frac = j->total_bytes ? static_cast<float>(j->done_bytes) / static_cast<float>(j->total_bytes) : 0.0f;
    const bool downloading = !j->sources_checked && (j->state == models::JobState::Downloading ||
                                                     j->state == models::JobState::Verifying);
    auto& since = state_since_[m.id];
    if (since.first != j->state) since = {j->state, ImGui::GetTime()};
    const bool long_check = j->state == models::JobState::Verifying && ImGui::GetTime() - since.second > 1.0;
    std::string label;
    float bar = -1.0f * static_cast<float>(ImGui::GetTime());  // moving: no measure of the step
    if (downloading) {
      bar = frac;
      label = long_check ? std::format("{:.0f} % (checking)", frac * 100)
                         : std::format("{:.0f} % ({}/s)", frac * 100, gb(static_cast<std::uint64_t>(j->bytes_per_s)));
    } else if (j->state == models::JobState::Converting) {
      if (j->convert_fraction >= 0) bar = static_cast<float>(j->convert_fraction);
      label = j->message;
    } else {
      label = std::string(models::job_state_name(j->state));
    }
    ImGui::ProgressBar(bar, ImVec2(-ImGui::GetFontSize() * 4.5f, 0), label.c_str());
    ImGui::SameLine();
    if (ImGui::SmallButton("Cancel")) jobs->cancel(j->id);
    app_.request_redraw_soon();
  } else {
    wrapped(j->message, j->state == models::JobState::Failed ? kBad : kWarn);
    if (j->resumable && ImGui::SmallButton(j->state == models::JobState::Failed ? "Retry" : "Resume")) {
      if (std::any_of(m.sources.begin(), m.sources.end(), [](const auto& s) { return s.gated; })) open_terms(m);
      else app_.resume_model_job(j->id, std::nullopt);
    }
  }
  ImGui::PopID();
}

void ModelsView::draw_model(const models::CatalogModel& m) {
  ImGui::PushID(m.id.c_str());
  ImGui::TableNextRow();
  ImGui::TableNextColumn();
  ImGui::AlignTextToFramePadding();
  ImGui::TextUnformatted(m.display_name.c_str());
  if (m.recommended) {
    ImGui::SameLine();
    ImGui::TextColored(kAccent, "Recommended");
  }
  ImGui::TableNextColumn();
  ImGui::TextWrapped("%s", size_text(m).c_str());
  ImGui::TableNextColumn();
  ImGui::TextWrapped("%s", m.licence.c_str());
  // Status (last column).
  ImGui::TableSetColumnIndex(4);
  bool busy = false;
  const bool installed = app_.model_installed(m);
  const auto j = app_.model_jobs() ? app_.model_jobs()->job_for(m.id) : std::nullopt;
  const bool job_open = j && j->state != models::JobState::Ready && (active(j->state) || j->resumable);
  if (installed) {
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(kGood, "Ready");
  } else if (job_open) {
    draw_job_state(m, busy);
  } else {
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("Not installed");
    draw_job_state(m, busy);  // a failure that cannot be resumed still says why
  }
  // Download (4th column): only when there is something to download.
  ImGui::TableSetColumnIndex(3);
  ImGui::BeginDisabled(!app_.model_jobs() || installed || job_open);
  if (ImGui::Button("Download")) open_terms(m);
  ImGui::EndDisabled();
  ImGui::PopID();
}

void ModelsView::draw_pocket_group(const std::vector<const models::CatalogModel*>& langs) {
  ImGui::PushID("pocket");
  ImGui::TableNextRow();
  ImGui::TableNextColumn();
  ImGui::AlignTextToFramePadding();
  ImGui::TextUnformatted("Pocket TTS");
  if (langs.front()->recommended) {
    ImGui::SameLine();
    ImGui::TextColored(kAccent, "Recommended");
  }
  ImGui::TableNextColumn();
  ImGui::TextWrapped("%s per language", gb(langs.front()->source_bytes()).c_str());
  ImGui::TableNextColumn();
  ImGui::TextWrapped("%s", langs.front()->licence.c_str());
  // Status (last column): the languages ready, then each language being prepared (or stopped).
  ImGui::TableSetColumnIndex(4);
  std::string ready;
  const models::CatalogModel* to_download = nullptr;  // the first language with nothing installed nor under way
  for (const auto* l : langs) {
    if (app_.model_installed(*l)) {
      ready += (ready.empty() ? "" : ", ") + display_language(l->language);
      continue;
    }
    const auto j = app_.model_jobs() ? app_.model_jobs()->job_for(l->id) : std::nullopt;
    const bool job_open = j && j->state != models::JobState::Ready && (active(j->state) || j->resumable);
    if (!job_open && !to_download) to_download = l;
  }
  ImGui::AlignTextToFramePadding();
  if (ready.empty()) ImGui::TextDisabled("Not installed");
  else wrapped("Ready: " + ready, kGood);
  for (const auto* l : langs) {
    bool busy = false;
    const auto j = app_.model_jobs() ? app_.model_jobs()->job_for(l->id) : std::nullopt;
    if (j && j->state != models::JobState::Ready && !app_.model_installed(*l)) {
      ImGui::TextUnformatted(display_language(l->language).c_str());
      draw_job_state(*l, busy);
    }
  }
  // Download (4th column): while at least one language is left to download.
  ImGui::TableSetColumnIndex(3);
  ImGui::BeginDisabled(!app_.model_jobs() || !to_download);
  if (ImGui::Button("Download") && to_download) open_terms(*to_download);
  ImGui::EndDisabled();
  ImGui::PopID();
}

void ModelsView::open_terms(const models::CatalogModel& m) {
  terms_model_ = m.kind == models::Kind::PocketConvert ? std::string("pocket_tts") : m.id;
  terms_body_ = terms_text(m.licence);
  terms_error_.clear();
  languages_.clear();
  if (m.kind == models::Kind::PocketConvert) languages_.insert(m.language.empty() ? "english" : m.language);
  token_.clear();
  terms_open_ = true;
  ImGui::OpenPopup("##terms");
}

void ModelsView::draw_terms() {
  if (terms_open_ && !ImGui::IsPopupOpen("##terms")) ImGui::OpenPopup("##terms");
  const float width = ImGui::GetFontSize() * 42;
  ImGui::SetNextWindowSize(ImVec2(width, 0), ImGuiCond_Always);
  if (!ImGui::BeginPopupModal("##terms", nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoTitleBar)) return;
  const auto* cat = app_.model_catalog();
  const bool pocket = terms_model_ == "pocket_tts";
  const models::CatalogModel* m = pocket ? cat->find("pocket_tts:english") : cat->find(terms_model_);
  if (!m) {
    ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
    terms_open_ = false;
    return;
  }
  if (ImFont* b = bold_font()) ImGui::PushFont(b, 0.0f);
  ImGui::TextWrapped("%s", pocket ? "Pocket TTS (Kyutai)" : m->display_name.c_str());
  if (bold_font()) ImGui::PopFont();
  ImGui::Separator();
  ImGui::BeginChild("##termsbody", ImVec2(0, ImGui::GetFontSize() * 14), ImGuiChildFlags_Borders);
  draw_terms_text(app_, terms_body_);
  // A cloning model whose terms do not say it already (Qwen3-TTS Base): the same warning, in bold.
  if (m->role == models::Role::VoiceCloning && terms_body_.find(kCloningWarning) == std::string::npos) {
    ImGui::Spacing();
    wrapped(kCloningWarning, std::nullopt, true);
  }
  ImGui::EndChild();

  std::vector<models::JobRequest> requests;
  std::uint64_t download = 0;
  if (pocket) {
    wrapped("1. Open Kyutai's page on Hugging Face and accept the terms with your own account:");
    ImGui::Indent();
    link(app_, "https://huggingface.co/kyutai/pocket-tts");
    ImGui::Unindent();
    wrapped("2. Make a \"read\" access token (Hugging Face > Settings > Access Tokens) and paste it here:");
    ImGui::Indent();
    link(app_, "https://huggingface.co/settings/tokens");
    const auto saved = app_.secrets() ? app_.secrets()->get("huggingface") : std::nullopt;
    if (saved) ImGui::Checkbox("Use the token saved earlier", &use_saved_token_);
    if (!saved || !use_saved_token_) {
      ImGui::SetNextItemWidth(-ImGui::GetFontSize() * 4);
      input_text("Token", token_, ImGuiInputTextFlags_Password);
      ImGui::Checkbox("Keep the token for later (user/secrets)", &keep_token_);
    }
    ImGui::Unindent();
    wrapped("3. Choose the languages:");
    ImGui::Indent();
    int col = 0;
    for (const auto* l : cat->with_role(models::Role::VoiceCloning)) {
      if (l->kind != models::Kind::PocketConvert) continue;
      const bool done = app_.model_installed(*l);
      bool on = done || languages_.count(l->language) > 0;
      if (col++ % 4) ImGui::SameLine(ImGui::GetFontSize() * 1.5f + static_cast<float>((col - 1) % 4) * ImGui::GetFontSize() * 8);
      ImGui::BeginDisabled(done);
      if (ImGui::Checkbox(std::format("{}##{}", display_language(l->language), l->language).c_str(), &on) && !done) {
        if (on) languages_.insert(l->language);
        else languages_.erase(l->language);
      }
      ImGui::EndDisabled();
      if (!done && on) {
        requests.push_back({l->id, int8_ ? std::vector<std::string>{"int8"} : std::vector<std::string>{}, std::nullopt});
        download += l->source_bytes();
      }
    }
    ImGui::Unindent();
    ImGui::Checkbox("Also make the int8 models (faster, some voices crackle)", &int8_);
  } else {
    if (needs_tokenizer(*m))
      if (const auto* t = cat->find("qwen3_tokenizer"); t && !app_.model_installed(*t)) {
        requests.push_back({t->id, {}, std::nullopt});
        download += t->source_bytes();
      }
    requests.push_back({m->id, {}, std::nullopt});
    download += m->source_bytes();
  }
  ImGui::Spacing();
  wrapped("Download: " + gb(download) +
          (m->kind == models::Kind::Download ? std::string() : ", then prepared on this computer (no Python needed)."));
  if (const bool running = app_.conversation() && app_.conversation()->snapshot()->running;
      running && m->kind != models::Kind::Download)
    wrapped("End the conversation first: preparing this model uses a lot of processor time.", kWarn);
  if (!terms_error_.empty()) wrapped(terms_error_, kBad);

  ImGui::BeginDisabled(requests.empty());
  if (ImGui::Button("I accept, download")) {
    std::optional<Secret> token;
    if (pocket) {
      const auto saved = app_.secrets() ? app_.secrets()->get("huggingface") : std::nullopt;
      if (saved && use_saved_token_) token = saved;
      else if (!trim(token_).empty()) token = Secret::typed(std::string(trim(token_)));
      if (!token) terms_error_ = "Paste your Hugging Face token first.";
      else if (keep_token_ && app_.secrets() && !(saved && use_saved_token_)) (void)app_.secrets()->set("huggingface", trim(token_));
    }
    if (!pocket || token) {
      terms_error_.clear();
      for (auto& r : requests) {
        r.token = token;
        if (const std::string why = app_.start_model_job(r); !why.empty()) {
          terms_error_ = why;
          break;
        }
      }
      token_.clear();
      if (terms_error_.empty()) {
        terms_open_ = false;
        ImGui::CloseCurrentPopup();
      }
    }
  }
  ImGui::EndDisabled();
  ImGui::SameLine();
  if (ImGui::Button("Cancel")) {
    token_.clear();
    terms_open_ = false;
    ImGui::CloseCurrentPopup();
  }
  ImGui::EndPopup();
}

}  // namespace ulana::ui
