#include "ui/image.hpp"

#include <algorithm>
#include <cmath>

namespace ulana::ui {

std::optional<Image> decode_tga(std::string_view b) {
  if (b.size() < 18) return std::nullopt;
  const auto u8 = [&](std::size_t i) { return static_cast<std::uint8_t>(b[i]); };
  const auto u16 = [&](std::size_t i) { return static_cast<int>(u8(i) | (u8(i + 1) << 8)); };
  const int id_len = u8(0), colormap = u8(1), type = u8(2);
  const int w = u16(12), h = u16(14), bpp = u8(16), desc = u8(17);
  if (colormap != 0 || type != 2 || bpp != 32 || w <= 0 || h <= 0) return std::nullopt;
  const std::size_t start = 18 + static_cast<std::size_t>(id_len);
  const std::size_t n = static_cast<std::size_t>(w) * static_cast<std::size_t>(h);
  if (b.size() < start + n * 4) return std::nullopt;
  Image img{w, h, std::vector<std::uint8_t>(n * 4)};
  const bool top_left = (desc & 0x20) != 0;
  for (int y = 0; y < h; ++y) {
    const int src_y = top_left ? y : h - 1 - y;
    for (int x = 0; x < w; ++x) {
      const std::size_t s = start + (static_cast<std::size_t>(src_y) * w + x) * 4;  // BGRA
      const std::size_t d = (static_cast<std::size_t>(y) * w + x) * 4;               // RGBA
      img.rgba[d] = u8(s + 2);
      img.rgba[d + 1] = u8(s + 1);
      img.rgba[d + 2] = u8(s);
      img.rgba[d + 3] = u8(s + 3);
    }
  }
  return img;
}

namespace {
// One axis of an area-average resize on premultiplied float RGBA.
std::vector<float> resize_axis(const std::vector<float>& src, int n_lines, int src_len, int dst_len, bool along_x) {
  std::vector<float> out(static_cast<std::size_t>(n_lines) * dst_len * 4, 0.0f);
  const double scale = static_cast<double>(src_len) / dst_len;
  for (int line = 0; line < n_lines; ++line) {
    for (int i = 0; i < dst_len; ++i) {
      const double lo = i * scale, hi = (i + 1) * scale;
      float acc[4] = {0, 0, 0, 0};
      double wsum = 0;
      for (int j = static_cast<int>(lo); j < src_len && j < hi; ++j) {
        const double wgt = std::min(hi, j + 1.0) - std::max(lo, static_cast<double>(j));
        if (wgt <= 0) continue;
        const std::size_t s = along_x ? (static_cast<std::size_t>(line) * src_len + j) * 4
                                      : (static_cast<std::size_t>(j) * n_lines + line) * 4;
        for (int k = 0; k < 4; ++k) acc[k] += static_cast<float>(src[s + k] * wgt);
        wsum += wgt;
      }
      const std::size_t d = along_x ? (static_cast<std::size_t>(line) * dst_len + i) * 4
                                    : (static_cast<std::size_t>(i) * n_lines + line) * 4;
      for (int k = 0; k < 4; ++k) out[d + k] = wsum > 0 ? static_cast<float>(acc[k] / wsum) : 0.0f;
    }
  }
  return out;
}
}  // namespace

Image resize_area(const Image& src, int width, int height) {
  width = std::max(1, width);
  height = std::max(1, height);
  std::vector<float> pre(src.rgba.size());
  for (std::size_t i = 0; i < src.rgba.size(); i += 4) {
    const float a = src.rgba[i + 3] / 255.0f;
    pre[i] = src.rgba[i] * a;
    pre[i + 1] = src.rgba[i + 1] * a;
    pre[i + 2] = src.rgba[i + 2] * a;
    pre[i + 3] = src.rgba[i + 3];
  }
  const auto rows = resize_axis(pre, src.height, src.width, width, true);  // height x width
  const auto both = resize_axis(rows, width, src.height, height, false);   // height' x width
  Image out{width, height, std::vector<std::uint8_t>(static_cast<std::size_t>(width) * height * 4)};
  for (std::size_t i = 0; i < out.rgba.size(); i += 4) {
    const float a = both[i + 3];
    const float k = a > 0 ? 255.0f / a : 0.0f;
    for (int c = 0; c < 3; ++c) out.rgba[i + c] = static_cast<std::uint8_t>(std::clamp(std::lround(both[i + c] * k), 0L, 255L));
    out.rgba[i + 3] = static_cast<std::uint8_t>(std::clamp(std::lround(a), 0L, 255L));
  }
  return out;
}

void sharpen(Image& img, float amount) {
  if (amount <= 0 || img.width < 3 || img.height < 3) return;
  const int w = img.width, h = img.height;
  std::vector<float> pre(img.rgba.size());
  for (std::size_t i = 0; i < img.rgba.size(); i += 4) {
    const float a = img.rgba[i + 3] / 255.0f;
    for (int c = 0; c < 3; ++c) pre[i + c] = img.rgba[i + c] * a;
    pre[i + 3] = img.rgba[i + 3];
  }
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      float blur[4] = {0, 0, 0, 0};
      int n = 0;
      for (int dy = -1; dy <= 1; ++dy) {
        for (int dx = -1; dx <= 1; ++dx) {
          const int sx = std::clamp(x + dx, 0, w - 1), sy = std::clamp(y + dy, 0, h - 1);
          const std::size_t s = (static_cast<std::size_t>(sy) * w + sx) * 4;
          for (int c = 0; c < 4; ++c) blur[c] += pre[s + c];
          ++n;
        }
      }
      const std::size_t i = (static_cast<std::size_t>(y) * w + x) * 4;
      float v[4];
      for (int c = 0; c < 4; ++c) v[c] = pre[i + c] + amount * (pre[i + c] - blur[c] / n);
      const float a = std::clamp(v[3], 0.0f, 255.0f);
      const float k = a > 0 ? 255.0f / a : 0.0f;
      for (int c = 0; c < 3; ++c) img.rgba[i + c] = static_cast<std::uint8_t>(std::clamp(std::lround(std::max(0.0f, v[c]) * k), 0L, 255L));
      img.rgba[i + 3] = static_cast<std::uint8_t>(std::lround(a));
    }
  }
}

}  // namespace ulana::ui
