#include "core/models/catalog.hpp"

#include <algorithm>

#include "core/log/log.hpp"
#include "core/text.hpp"

namespace ulana::models {

namespace {
using json = nlohmann::json;

bool is_hex64(const std::string& s) {
  if (s.size() != 64) return false;
  for (char c : s)
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
  return true;
}

std::string str(const json& j, const char* k) { return j.contains(k) && j[k].is_string() ? j[k].get<std::string>() : std::string(); }

void warn_unknown(const json& j, std::initializer_list<const char*> known, const std::string& where) {
  for (const auto& [k, v] : j.items()) {
    bool ok = false;
    for (const char* n : known) ok = ok || k == n;
    if (!ok) log::debug("models", "{}: keeping unknown key '{}'", where, k);
  }
}
}  // namespace

std::string_view role_name(Role r) {
  switch (r) {
    case Role::VoiceDesign: return "voice_design";
    case Role::VoiceCloning: return "voice_cloning";
    case Role::SpeechRecognition: return "speech_recognition";
    case Role::Support: return "support";
  }
  return "support";
}

std::string Source::url() const { return "https://huggingface.co/" + repo + "/resolve/" + revision + "/" + path; }

const Variant* CatalogModel::variant(std::string_view id) const {
  for (const auto& v : variants)
    if (v.id == id) return &v;
  return nullptr;
}

const Variant* CatalogModel::default_variant() const {
  for (const auto& v : variants)
    if (v.is_default) return &v;
  return variants.empty() ? nullptr : &variants.front();
}

std::uint64_t CatalogModel::source_bytes() const {
  std::uint64_t n = 0;
  for (const auto& s : sources) n += s.bytes;
  return n;
}

std::vector<Output> CatalogModel::outputs(const std::vector<std::string>& variant_ids) const {
  std::vector<std::string> ids = variant_ids;
  if (ids.empty() && default_variant()) ids.push_back(default_variant()->id);
  for (std::size_t i = 0; i < ids.size(); ++i)
    if (const Variant* v = variant(ids[i]); v && !v->adds_to.empty() &&
                                            std::find(ids.begin(), ids.end(), v->adds_to) == ids.end())
      ids.push_back(v->adds_to);
  std::vector<Output> out;
  for (const auto& v : variants)
    if (std::find(ids.begin(), ids.end(), v.id) != ids.end())
      out.insert(out.end(), v.outputs.begin(), v.outputs.end());
  return out;
}

Expected<Catalog, std::string> Catalog::parse(std::string_view text) {
  json j = json::parse(text, nullptr, false);
  if (j.is_discarded() || !j.is_object()) return unexpected(std::string("catalog.json is not valid JSON"));
  if (!j.contains("models") || !j["models"].is_array()) return unexpected(std::string("catalog.json has no \"models\" list"));
  Catalog c;
  for (const auto& m : j["models"]) {
    CatalogModel cm;
    cm.id = str(m, "id");
    const std::string where = "catalog model '" + cm.id + "'";
    if (cm.id.empty()) return unexpected(std::string("a catalog model has no id"));
    cm.display_name = str(m, "display_name");
    cm.licence = str(m, "licence");
    cm.language = str(m, "language");
    cm.setting_value = str(m, "setting_value");
    const std::string role = str(m, "role"), kind = str(m, "kind");
    if (role == "voice_design") cm.role = Role::VoiceDesign;
    else if (role == "voice_cloning") cm.role = Role::VoiceCloning;
    else if (role == "speech_recognition") cm.role = Role::SpeechRecognition;
    else if (role == "support") cm.role = Role::Support;
    else return unexpected(where + ": unknown role '" + role + "'");
    if (kind == "download") cm.kind = Kind::Download;
    else if (kind == "pocket_convert") cm.kind = Kind::PocketConvert;
    else if (kind == "qwen3_convert") cm.kind = Kind::Qwen3Convert;
    else return unexpected(where + ": unknown kind '" + kind + "'");
    cm.recommended = m.value("recommended", false);
    if (m.contains("needs"))
      for (const auto& n : m["needs"]) cm.needs.push_back(n.get<std::string>());
    if (m.contains("convert")) cm.convert_target = str(m["convert"], "target");
    if (!m.contains("sources") || !m["sources"].is_array() || m["sources"].empty())
      return unexpected(where + ": no sources");
    for (const auto& s : m["sources"]) {
      Source src{str(s, "repo"), str(s, "revision"), str(s, "path"), s.value("bytes", std::uint64_t{0}), str(s, "sha256"),
                 s.value("gated", false)};
      if (src.repo.empty() || src.revision.empty() || src.path.empty()) return unexpected(where + ": a source has no repo, revision or path");
      if (!is_hex64(src.sha256)) return unexpected(where + ": source " + src.path + " has no SHA-256");
      cm.sources.push_back(std::move(src));
    }
    if (!m.contains("variants") || !m["variants"].is_object() || m["variants"].empty())
      return unexpected(where + ": no variants");
    for (const auto& [vid, v] : m["variants"].items()) {
      Variant var{vid, v.value("default", false), str(v, "adds_to"), {}};
      for (const auto& o : v.value("outputs", json::array())) {
        Output out{str(o, "path"), o.value("bytes", std::uint64_t{0}), str(o, "sha256")};
        if (out.path.empty() || !is_hex64(out.sha256)) return unexpected(where + ": an output has no path or SHA-256");
        var.outputs.push_back(std::move(out));
      }
      cm.variants.push_back(std::move(var));
    }
    if (m.contains("templates"))
      for (const auto& t : m["templates"]) cm.templates.push_back({str(t, "graph"), str(t, "template"), str(t, "map")});
    if (m.contains("manifest")) cm.manifest = m["manifest"];
    warn_unknown(m,
                 {"id", "role", "kind", "display_name", "licence", "language", "setting_value", "recommended", "needs",
                  "convert", "sources", "variants", "templates", "manifest"},
                 where);
    c.models_.push_back(std::move(cm));
  }
  return c;
}

Expected<Catalog, std::string> Catalog::load(IFileSystem& fs, const std::filesystem::path& file) {
  auto text = fs.read_text(file);
  if (!text) return unexpected("model catalog not found: " + to_utf8(file));
  return parse(*text);
}

const CatalogModel* Catalog::find(std::string_view id) const {
  for (const auto& m : models_)
    if (m.id == id) return &m;
  return nullptr;
}

std::vector<const CatalogModel*> Catalog::with_role(Role r) const {
  std::vector<const CatalogModel*> out;
  for (const auto& m : models_)
    if (m.role == r) out.push_back(&m);
  return out;
}

}  // namespace ulana::models
