#include "core/models/model_status.hpp"

#include <algorithm>

#include "core/text.hpp"

namespace ulana::models {

bool installed(IFileSystem& fs, const std::filesystem::path& models_dir, const CatalogModel& m,
               const std::vector<std::string>& variants) {
  const auto outs = m.outputs(variants);
  if (outs.empty()) return false;
  for (const auto& o : outs) {
    auto st = fs.stat(models_dir / path_from_utf8(o.path));
    if (!st || st->is_directory || st->size != o.bytes) return false;
  }
  return true;
}

std::vector<RoleStatus> model_status(IFileSystem& fs, const std::filesystem::path& models_dir, const Catalog& c,
                                     bool declined_voices, bool declined_stt) {
  std::vector<RoleStatus> out;
  bool tokenizer = false;
  if (const CatalogModel* t = c.find("qwen3_tokenizer")) tokenizer = installed(fs, models_dir, *t);
  for (Role r : {Role::VoiceDesign, Role::VoiceCloning, Role::SpeechRecognition}) {
    RoleStatus s;
    s.role = r;
    for (const CatalogModel* m : c.with_role(r)) {
      const bool needs_tokenizer = std::find(m->needs.begin(), m->needs.end(), "qwen3_tokenizer") != m->needs.end();
      if (installed(fs, models_dir, *m) && (!needs_tokenizer || tokenizer)) s.installed.push_back(m->id);
    }
    s.missing = s.installed.empty();
    s.declined = r == Role::SpeechRecognition ? declined_stt : declined_voices;
    out.push_back(std::move(s));
  }
  return out;
}

}  // namespace ulana::models
