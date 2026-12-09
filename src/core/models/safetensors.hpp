// Safetensors reader: 8-byte little-endian header size, a JSON header
// (name -> dtype, shape, data_offsets), then the data. Tensors are read one at a time through IFileSystem (random
// access), so multi-GB files are never loaded whole.
#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "core/expected.hpp"
#include "core/fs/fs.hpp"

namespace ulana::models {

struct TensorInfo {
  std::string dtype;  // "F32", "F16", "BF16", "I64", ...
  std::vector<std::uint64_t> shape;
  std::uint64_t begin = 0, end = 0;  // offsets in the data section
  std::uint64_t elements() const;
};

class SafetensorsFile {
 public:
  static Expected<SafetensorsFile, std::string> open(IFileSystem& fs, const std::filesystem::path& path);

  // Names in sorted order (as Python's safe_open().keys()).
  std::vector<std::string> names() const;
  const TensorInfo* info(const std::string& name) const;
  // The tensor as float32 (F32, F16 and BF16 are converted exactly).
  Expected<std::vector<float>, std::string> read_f32(const std::string& name) const;
  // Elements [first, first + count) as float32 (streaming large tensors).
  Expected<std::vector<float>, std::string> read_f32_range(const std::string& name, std::uint64_t first, std::uint64_t count) const;
  // The raw bytes of a tensor.
  Expected<std::string, std::string> read_raw(const std::string& name) const;

 private:
  std::shared_ptr<IReadHandle> file_;
  std::uint64_t data_start_ = 0;
  std::map<std::string, TensorInfo> tensors_;
};

}  // namespace ulana::models
