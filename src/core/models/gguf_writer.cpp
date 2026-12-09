#include "core/models/gguf_writer.hpp"

#include <bit>
#include <cstring>

namespace ulana::models {

namespace {
static_assert(std::endian::native == std::endian::little, "GGUF is written little-endian");

enum ValueType : std::uint32_t { UINT32 = 4, INT32 = 5, FLOAT32 = 6, STRING = 8, ARRAY = 9 };

template <class T>
void put(std::string& o, T v) {
  char b[sizeof(T)];
  std::memcpy(b, &v, sizeof(T));
  o.append(b, sizeof(T));
}
void put_str(std::string& o, const std::string& s) {
  put<std::uint64_t>(o, s.size());
  o += s;
}
std::uint64_t pad(std::uint64_t x) { return (x + GgufWriter::kAlignment - 1) / GgufWriter::kAlignment * GgufWriter::kAlignment; }
}  // namespace

GgufWriter::GgufWriter(std::string arch) { add_string("general.architecture", arch); }

void GgufWriter::set(const std::string& key, std::string v) {
  for (auto& [k, val] : kv_)
    if (k == key) {
      val = std::move(v);  // a Python dict keeps the first position of a key
      return;
    }
  kv_.emplace_back(key, std::move(v));
}

void GgufWriter::add_string(const std::string& key, const std::string& value) {
  if (value.empty()) return;
  std::string v;
  put<std::uint32_t>(v, STRING);
  put_str(v, value);
  set(key, std::move(v));
}

void GgufWriter::add_u32(const std::string& key, std::uint32_t value) {
  std::string v;
  put<std::uint32_t>(v, UINT32);
  put<std::uint32_t>(v, value);
  set(key, std::move(v));
}

void GgufWriter::add_f32(const std::string& key, float value) {
  std::string v;
  put<std::uint32_t>(v, FLOAT32);
  put<float>(v, value);
  set(key, std::move(v));
}

void GgufWriter::add_i32_array(const std::string& key, const std::vector<std::int32_t>& values) {
  if (values.empty()) return;
  std::string v;
  put<std::uint32_t>(v, ARRAY);
  put<std::uint32_t>(v, INT32);
  put<std::uint64_t>(v, values.size());
  for (auto x : values) put<std::int32_t>(v, x);
  set(key, std::move(v));
}

void GgufWriter::add_string_array(const std::string& key, const std::vector<std::string>& values) {
  if (values.empty()) return;
  std::string v;
  put<std::uint32_t>(v, ARRAY);
  put<std::uint32_t>(v, STRING);
  put<std::uint64_t>(v, values.size());
  for (const auto& x : values) put_str(v, x);
  set(key, std::move(v));
}

std::uint64_t GgufWriter::tensor_bytes(const std::vector<std::uint64_t>& shape, GgmlType type) {
  std::uint64_t n = 1;
  for (auto d : shape) n *= d;
  switch (type) {
    case GgmlType::F32: return n * 4;
    case GgmlType::F16: return n * 2;
    case GgmlType::Q8_0: return n / 32 * 34;
  }
  return 0;
}

void GgufWriter::add_tensor(const std::string& name, const std::vector<std::uint64_t>& shape, GgmlType type) {
  tensors_.push_back({name, shape, type, tensor_bytes(shape, type)});
}

std::string GgufWriter::header() const {
  std::string o;
  put<std::uint32_t>(o, 0x46554747u);  // "GGUF"
  put<std::uint32_t>(o, 3);
  put<std::uint64_t>(o, tensors_.size());
  put<std::uint64_t>(o, kv_.size());
  for (const auto& [k, v] : kv_) {
    put_str(o, k);
    o += v;
  }
  std::uint64_t offset = 0;
  for (const auto& t : tensors_) {
    put_str(o, t.name);
    put<std::uint32_t>(o, static_cast<std::uint32_t>(t.shape.size()));
    for (auto it = t.shape.rbegin(); it != t.shape.rend(); ++it) put<std::uint64_t>(o, *it);
    put<std::uint32_t>(o, static_cast<std::uint32_t>(t.type));
    put<std::uint64_t>(o, offset);
    offset += pad(t.bytes);
  }
  o.append(static_cast<std::size_t>(pad(o.size()) - o.size()), '\0');
  return o;
}

std::string GgufWriter::padding_after(std::uint64_t n) { return std::string(static_cast<std::size_t>(pad(n) - n), '\0'); }

}  // namespace ulana::models
