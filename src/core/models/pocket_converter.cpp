#include "core/models/pocket_converter.hpp"

#include "core/log/log.hpp"
#include "core/models/pocket_template.hpp"
#include "core/models/safetensors.hpp"
#include "core/models/spm_tokenizer.hpp"
#include "core/text.hpp"

namespace ulana::models {

namespace {
bool ends_with(std::string_view s, std::string_view suffix) {
  return s.size() >= suffix.size() && s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}
}  // namespace

std::string PocketConverter::convert(const CatalogModel& m, const std::vector<std::string>& variants,
                                     const std::filesystem::path& src_dir, const std::filesystem::path& out_dir,
                                     const CancelToken& cancel, const std::function<void(double)>& progress) {
  const Source* weights_src = nullptr;
  const Source* tokenizer_src = nullptr;
  for (const auto& s : m.sources) {
    if (ends_with(s.path, "model.safetensors")) weights_src = &s;
    if (ends_with(s.path, "tokenizer.json")) tokenizer_src = &s;
  }
  if (!weights_src || !tokenizer_src) return "the catalog entry has no weights or tokenizer";
  auto weights = SafetensorsFile::open(fs_, src_dir / path_from_utf8(weights_src->path));
  if (!weights) return weights.error();

  const auto outputs = m.outputs(variants);
  const std::size_t steps = outputs.size();
  std::size_t done = 0;
  for (const auto& o : outputs) {
    if (cancel.cancelled()) return "cancelled";
    const auto dest = out_dir / path_from_utf8(o.path);
    const std::string file = to_utf8(path_from_utf8(o.path).filename());
    (void)fs_.create_directories(dest.parent_path(), "model conversion");
    if (ends_with(file, ".onnx")) {
      const std::string graph = file.substr(0, file.size() - 5);
      auto tpl = fs_.read_bytes(recipes_ / "pocket_tts" / (graph + ".onnxt"));
      auto map_text = fs_.read_text(recipes_ / "pocket_tts" / (graph + ".map.json"));
      if (!tpl || !map_text) return "the template of " + graph + " is missing (model_recipes/pocket_tts)";
      auto map = PocketTemplate::parse(*map_text);
      if (!map) return map.error();
      const std::size_t base = done;
      if (const std::string err = fill_pocket_template(fs_, *weights, *tpl, *map, dest, cancel, [&](double f) {
            if (progress) progress((static_cast<double>(base) + f) / static_cast<double>(steps));
          });
          !err.empty())
        return err;
    } else if (file == "tokenizer.model") {
      auto json = fs_.read_text(src_dir / path_from_utf8(tokenizer_src->path));
      if (!json) return "the tokenizer was not downloaded";
      auto spm = spm_model_from_tokenizer_json(*json);
      if (!spm) return spm.error();
      if (auto w = fs_.write_atomic(dest, *spm, "model conversion"); !w) return w.error().detail;
    } else {
      // language.json / language.tsv: ULANA's own files for the language.
      auto text = fs_.read_bytes(recipes_ / "pocket_tts" / m.language / file);
      if (!text) return "model_recipes/pocket_tts/" + m.language + "/" + file + " is missing";
      if (auto w = fs_.write_atomic(dest, *text, "model conversion"); !w) return w.error().detail;
    }
    ++done;
    if (progress) progress(static_cast<double>(done) / static_cast<double>(steps));
  }
  log::info("models", "Pocket TTS {} converted ({} files)", m.language, outputs.size());
  return {};
}

}  // namespace ulana::models
