// GGUF v3 writer that lays the file out like gguf-py's GGUFWriter: magic, version, tensor and
// key counts; keys in the order added (general.architecture first; a key added twice keeps its first place);
// tensor infos (dims reversed from the row-major shape, offsets padded to 32); padding; each tensor's data padded to
// 32. Values are typed as gguf-py types them. The tensor data is streamed by the caller after header().
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace ulana::models {

enum class GgmlType : std::uint32_t { F32 = 0, F16 = 1, Q8_0 = 8 };

class GgufWriter {
 public:
  static constexpr std::uint64_t kAlignment = 32;

  explicit GgufWriter(std::string arch);

  void add_string(const std::string& key, const std::string& value);  // skipped when empty (gguf-py)
  void add_u32(const std::string& key, std::uint32_t value);
  void add_f32(const std::string& key, float value);
  void add_i32_array(const std::string& key, const std::vector<std::int32_t>& values);  // skipped when empty
  void add_string_array(const std::string& key, const std::vector<std::string>& values);

  // shape in row-major (numpy) order.
  void add_tensor(const std::string& name, const std::vector<std::uint64_t>& shape, GgmlType type);
  static std::uint64_t tensor_bytes(const std::vector<std::uint64_t>& shape, GgmlType type);

  // Header, keys, tensor infos and the padding before the first tensor.
  std::string header() const;
  // Zero bytes to write after a tensor of `n` bytes.
  static std::string padding_after(std::uint64_t n);

  struct Tensor {
    std::string name;
    std::vector<std::uint64_t> shape;
    GgmlType type;
    std::uint64_t bytes;
  };
  const std::vector<Tensor>& tensors() const { return tensors_; }

 private:
  void set(const std::string& key, std::string encoded_type_and_value);
  std::vector<std::pair<std::string, std::string>> kv_;
  std::vector<Tensor> tensors_;
};

}  // namespace ulana::models
