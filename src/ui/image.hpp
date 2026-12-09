// Small RGBA images for the UI (the ULANA wordmark): uncompressed 32-bit TGA decoding and
// area-average resizing, so a logo drawn at a few dozen pixels stays sharp at any display scale.
// OS-free, no GPU.
#pragma once

#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace ulana::ui {

struct Image {
  int width = 0;
  int height = 0;
  std::vector<std::uint8_t> rgba;  // straight (not premultiplied) alpha, rows top to bottom
};

// Uncompressed true-colour TGA (type 2), 32 bits per pixel, either row order. nullopt otherwise.
std::optional<Image> decode_tga(std::string_view bytes);

// Area-average resize (premultiplied while averaging: no dark fringe around transparent edges).
Image resize_area(const Image& src, int width, int height);

// Light unsharp mask (3x3), on premultiplied colours: small text stays crisp after a downscale.
// amount 0 = unchanged.
void sharpen(Image& img, float amount);

}  // namespace ulana::ui
