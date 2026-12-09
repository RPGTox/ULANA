#include "core/models/pocket_template.hpp"

#include <bit>
#include <cstring>
#include <map>

#include <nlohmann/json.hpp>

#include "core/models/numerics.hpp"
#include "core/text.hpp"

namespace ulana::models {

static_assert(std::endian::native == std::endian::little, "the ONNX raw data is little-endian");

Expected<PocketTemplate, std::string> PocketTemplate::parse(std::string_view text) {
  const auto j = nlohmann::json::parse(text, nullptr, false);
  if (j.is_discarded() || !j.is_object() || !j.contains("holes")) return unexpected(std::string("bad template map"));
  PocketTemplate t;
  t.graph = j.value("graph", "");
  t.output_bytes = j.value("output_bytes", std::uint64_t{0});
  std::uint64_t end = 0;
  for (const auto& h : j["holes"]) {
    TemplateHole x;
    x.name = h.value("name", "");
    x.out_offset = h.value("out_offset", std::uint64_t{0});
    x.length = h.value("length", std::uint64_t{0});
    x.tensor = h.value("tensor", "");
    x.transform = h.value("transform", "");
    x.out_type = h.value("out_type", "");
    if (h.contains("shape"))
      for (const auto& d : h["shape"]) x.shape.push_back(d.get<std::uint64_t>());
    if (h.contains("weight_shape"))
      for (const auto& d : h["weight_shape"]) x.weight_shape.push_back(d.get<std::uint64_t>());
    if (x.out_offset < end) return unexpected("template " + t.graph + ": holes overlap or are not sorted (" + x.name + ")");
    if (x.transform != "copy" && x.transform != "transpose" && x.transform != "reshape")
      return unexpected("template " + t.graph + ": unknown transform " + x.transform);
    if (x.out_type != "f32" && x.out_type != "int8" && x.out_type != "int8_scale")
      return unexpected("template " + t.graph + ": unknown output type " + x.out_type);
    end = x.out_offset + x.length;
    t.holes.push_back(std::move(x));
  }
  if (end > t.output_bytes) return unexpected("template " + t.graph + ": a hole is past the end");
  return t;
}

namespace {
// The weight as the graph holds it (before quantization), cached for the scale hole next to its int8 hole.
struct Prepared {
  std::string key;
  std::vector<float> data;
  float scale = 0;
  bool has_scale = false;
};

std::string prepare(const SafetensorsFile& w, const TemplateHole& h, Prepared& p) {
  const std::string key = h.tensor + "|" + h.transform;
  if (p.key == key) return {};
  auto src = w.read_f32(h.tensor);
  if (!src) return src.error();
  const TensorInfo* info = w.info(h.tensor);
  if (h.transform == "transpose") {
    if (!info || info->shape.size() != 2) return "tensor " + h.tensor + " is not 2-D";
    p.data = transpose2d(*src, static_cast<std::size_t>(info->shape[0]), static_cast<std::size_t>(info->shape[1]));
  } else {
    p.data = std::move(*src);
  }
  p.key = key;
  p.has_scale = false;
  return {};
}
}  // namespace

std::string fill_pocket_template(IFileSystem& fs, const SafetensorsFile& weights, const std::string& tpl,
                                 const PocketTemplate& map, const std::filesystem::path& out, const CancelToken& cancel,
                                 const std::function<void(double)>& progress) {
  std::uint64_t holes_bytes = 0;
  for (const auto& h : map.holes) holes_bytes += h.length;
  if (tpl.size() + holes_bytes != map.output_bytes) return "template " + map.graph + " does not match its map";
  (void)fs.remove(out, "model conversion");
  (void)fs.create_directories(out.parent_path(), "model conversion");
  auto h = fs.open_append(out, "model conversion");
  if (!h) return h.error().detail;
  auto& file = *h;
  std::uint64_t t_at = 0, o_at = 0;
  Prepared prep;
  for (std::size_t i = 0; i < map.holes.size(); ++i) {
    if (cancel.cancelled()) return "cancelled";
    const TemplateHole& hole = map.holes[i];
    const std::uint64_t n = hole.out_offset - o_at;
    if (auto r = file->write(std::string_view(tpl).substr(static_cast<std::size_t>(t_at), static_cast<std::size_t>(n))); !r)
      return r.error().detail;
    t_at += n;
    if (const std::string err = prepare(weights, hole, prep); !err.empty()) return map.graph + ": " + err;
    std::string bytes;
    if (hole.out_type == "f32") {
      bytes.assign(reinterpret_cast<const char*>(prep.data.data()), prep.data.size() * sizeof(float));
    } else {
      if (!prep.has_scale) {
        prep.scale = ort_int8_scale(prep.data);
        prep.has_scale = true;
      }
      if (hole.out_type == "int8_scale") {
        bytes.assign(reinterpret_cast<const char*>(&prep.scale), sizeof(float));
      } else {
        bytes.resize(prep.data.size());
        ort_int8_quantize(prep.data, prep.scale, std::span<std::int8_t>(reinterpret_cast<std::int8_t*>(bytes.data()), bytes.size()));
      }
    }
    if (bytes.size() != hole.length)
      return map.graph + ": hole " + hole.name + " needs " + std::to_string(hole.length) + " bytes, the weight gives " +
             std::to_string(bytes.size());
    if (auto r = file->write(bytes); !r) return r.error().detail;
    o_at = hole.out_offset + hole.length;
    if (progress) progress(static_cast<double>(i + 1) / static_cast<double>(map.holes.size()));
  }
  if (auto r = file->write(std::string_view(tpl).substr(static_cast<std::size_t>(t_at))); !r) return r.error().detail;
  if (auto r = file->close(); !r) return r.error().detail;
  return {};
}

}  // namespace ulana::models
