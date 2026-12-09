// Pocket TTS weight-less templates:
// a template is the bytes of a reference ONNX graph with every weight cut out; its map lists the holes. Filling streams the
// template segments and, for each hole, the weight from the user's downloaded safetensors (copy, transpose or
// reshape; int8 holes take ONNX Runtime's quantization of it, scale holes its scale). The output is byte-identical to
// the reference graph (checked by the job against the catalog's SHA-256).
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "core/expected.hpp"
#include "core/fs/fs.hpp"
#include "core/models/safetensors.hpp"
#include "core/util/cancel.hpp"

namespace ulana::models {

struct TemplateHole {
  std::string name;
  std::uint64_t out_offset = 0, length = 0;
  std::string tensor;
  std::string transform;  // copy | transpose | reshape
  std::string out_type;   // f32 | int8 | int8_scale
  std::vector<std::uint64_t> shape, weight_shape;
};

struct PocketTemplate {
  std::string graph;
  std::uint64_t output_bytes = 0;
  std::vector<TemplateHole> holes;  // sorted, not overlapping

  static Expected<PocketTemplate, std::string> parse(std::string_view map_json);
};

// Writes `out` (removed first). Empty string = done, else the reason.
std::string fill_pocket_template(IFileSystem& fs, const SafetensorsFile& weights, const std::string& template_bytes,
                                 const PocketTemplate& map, const std::filesystem::path& out, const CancelToken& cancel,
                                 const std::function<void(double)>& progress = nullptr);

}  // namespace ulana::models
