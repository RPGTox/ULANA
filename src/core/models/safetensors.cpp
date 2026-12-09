#include "core/models/safetensors.hpp"

#include <cstring>

#include <nlohmann/json.hpp>

#include "core/models/numerics.hpp"
#include "core/text.hpp"

namespace ulana::models {

std::uint64_t TensorInfo::elements() const {
  std::uint64_t n = 1;
  for (auto d : shape) n *= d;
  return n;
}

Expected<SafetensorsFile, std::string> SafetensorsFile::open(IFileSystem& fs, const std::filesystem::path& path) {
  auto h = fs.open_read(path);
  if (!h) return unexpected("cannot read " + to_utf8(path.filename()) + ": " + h.error().detail);
  SafetensorsFile f;
  f.file_ = std::shared_ptr<IReadHandle>(std::move(*h));
  auto head = f.file_->read_at(0, 8);
  if (!head || head->size() != 8) return unexpected(to_utf8(path.filename()) + ": too short for a safetensors file");
  std::uint64_t n = 0;
  for (int i = 7; i >= 0; --i) n = (n << 8) | static_cast<unsigned char>((*head)[static_cast<std::size_t>(i)]);
  if (n == 0 || n > 100u * 1024 * 1024 || 8 + n > f.file_->size())
    return unexpected(to_utf8(path.filename()) + ": bad safetensors header size");
  auto text = f.file_->read_at(8, static_cast<std::size_t>(n));
  if (!text || text->size() != n) return unexpected(to_utf8(path.filename()) + ": header cut");
  const auto j = nlohmann::json::parse(*text, nullptr, false);
  if (j.is_discarded() || !j.is_object()) return unexpected(to_utf8(path.filename()) + ": the header is not JSON");
  f.data_start_ = 8 + n;
  const std::uint64_t data_size = f.file_->size() - f.data_start_;
  for (const auto& [name, v] : j.items()) {
    if (name == "__metadata__") continue;
    if (!v.is_object() || !v.contains("dtype") || !v.contains("shape") || !v.contains("data_offsets"))
      return unexpected(to_utf8(path.filename()) + ": tensor " + name + " is incomplete");
    TensorInfo t;
    t.dtype = v["dtype"].get<std::string>();
    for (const auto& d : v["shape"]) t.shape.push_back(d.get<std::uint64_t>());
    t.begin = v["data_offsets"][0].get<std::uint64_t>();
    t.end = v["data_offsets"][1].get<std::uint64_t>();
    if (t.end < t.begin || t.end > data_size) return unexpected(to_utf8(path.filename()) + ": tensor " + name + " is out of the file");
    f.tensors_[name] = std::move(t);
  }
  return f;
}

std::vector<std::string> SafetensorsFile::names() const {
  std::vector<std::string> out;
  for (const auto& [k, v] : tensors_) out.push_back(k);
  return out;
}

const TensorInfo* SafetensorsFile::info(const std::string& name) const {
  auto it = tensors_.find(name);
  return it == tensors_.end() ? nullptr : &it->second;
}

Expected<std::string, std::string> SafetensorsFile::read_raw(const std::string& name) const {
  const TensorInfo* t = info(name);
  if (!t) return unexpected("no tensor " + name);
  auto r = file_->read_at(data_start_ + t->begin, static_cast<std::size_t>(t->end - t->begin));
  if (!r || r->size() != t->end - t->begin) return unexpected("cannot read tensor " + name);
  return std::move(*r);
}

Expected<std::vector<float>, std::string> SafetensorsFile::read_f32_range(const std::string& name, std::uint64_t first,
                                                                          std::uint64_t count) const {
  const TensorInfo* t = info(name);
  if (!t) return unexpected("no tensor " + name);
  const std::uint64_t width = t->dtype == "F32" ? 4 : (t->dtype == "BF16" || t->dtype == "F16") ? 2 : 0;
  if (!width) return unexpected("tensor " + name + ": unsupported type " + t->dtype);
  if (first + count > t->elements()) return unexpected("tensor " + name + ": range out of the tensor");
  auto raw = file_->read_at(data_start_ + t->begin + first * width, static_cast<std::size_t>(count * width));
  if (!raw || raw->size() != count * width) return unexpected("cannot read tensor " + name);
  std::vector<float> out(static_cast<std::size_t>(count));
  const auto* p = reinterpret_cast<const unsigned char*>(raw->data());
  if (width == 4) {
    std::memcpy(out.data(), p, raw->size());
  } else {
    for (std::size_t i = 0; i < count; ++i) {
      const auto v = static_cast<std::uint16_t>(p[2 * i] | (p[2 * i + 1] << 8));
      out[i] = t->dtype == "BF16" ? bf16_to_f32(v) : f16_to_f32(v);
    }
  }
  return out;
}

Expected<std::vector<float>, std::string> SafetensorsFile::read_f32(const std::string& name) const {
  const TensorInfo* t = info(name);
  if (!t) return unexpected("no tensor " + name);
  auto raw = read_raw(name);
  if (!raw) return unexpected(raw.error());
  const std::uint64_t n = t->elements();
  std::vector<float> out(static_cast<std::size_t>(n));
  const auto* p = reinterpret_cast<const unsigned char*>(raw->data());
  if (t->dtype == "F32" && raw->size() == n * 4) {
    std::memcpy(out.data(), p, raw->size());
  } else if ((t->dtype == "BF16" || t->dtype == "F16") && raw->size() == n * 2) {
    for (std::size_t i = 0; i < n; ++i) {
      const auto v = static_cast<std::uint16_t>(p[2 * i] | (p[2 * i + 1] << 8));
      out[i] = t->dtype == "BF16" ? bf16_to_f32(v) : f16_to_f32(v);
    }
  } else {
    return unexpected("tensor " + name + ": unsupported type " + t->dtype);
  }
  return out;
}

}  // namespace ulana::models
