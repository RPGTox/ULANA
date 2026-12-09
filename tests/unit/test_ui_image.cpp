// UI images (the ULANA wordmark in the settings window): TGA decoding and the
// area-average resize that keeps the logo sharp at any display scale.
#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <fstream>
#include <iterator>
#include <string>

#include "ui/image.hpp"

using namespace ulana::ui;

namespace {
// A 32-bit uncompressed TGA from RGBA pixels (rows top to bottom).
std::string tga(int w, int h, const std::vector<std::uint8_t>& rgba, bool top_left = true) {
  std::string b(18, '\0');
  b[2] = 2;
  b[12] = static_cast<char>(w & 0xFF);
  b[13] = static_cast<char>(w >> 8);
  b[14] = static_cast<char>(h & 0xFF);
  b[15] = static_cast<char>(h >> 8);
  b[16] = 32;
  b[17] = static_cast<char>(8 | (top_left ? 0x20 : 0));
  for (int row = 0; row < h; ++row) {
    const int y = top_left ? row : h - 1 - row;
    for (int x = 0; x < w; ++x) {
      const std::size_t i = (static_cast<std::size_t>(y) * w + x) * 4;
      b += static_cast<char>(rgba[i + 2]);
      b += static_cast<char>(rgba[i + 1]);
      b += static_cast<char>(rgba[i]);
      b += static_cast<char>(rgba[i + 3]);
    }
  }
  return b;
}
}  // namespace

TEST_CASE("a 32-bit TGA decodes to RGBA rows, top to bottom, in either row order") {
  const std::vector<std::uint8_t> px = {255, 0, 0, 255, 0, 255, 0, 128,  // row 0: red, half-transparent green
                                        0, 0, 255, 255, 10, 20, 30, 0};   // row 1: blue, transparent
  for (bool top_left : {true, false}) {
    INFO(top_left);
    auto img = decode_tga(tga(2, 2, px, top_left));
    REQUIRE(img);
    REQUIRE(img->width == 2);
    REQUIRE(img->height == 2);
    REQUIRE(img->rgba == px);
  }
}

TEST_CASE("other TGA kinds and short files are refused") {
  std::string b = tga(1, 1, {1, 2, 3, 4});
  REQUIRE_FALSE(decode_tga(b.substr(0, 20)));
  b[16] = 24;
  REQUIRE_FALSE(decode_tga(b));
  b = tga(1, 1, {1, 2, 3, 4});
  b[2] = 10;  // RLE
  REQUIRE_FALSE(decode_tga(b));
}

TEST_CASE("area resize averages, and transparent pixels do not darken the edges") {
  // 4x1: white opaque, white opaque, black transparent, black transparent -> 2x1.
  Image src{4, 1, {255, 255, 255, 255, 255, 255, 255, 255, 0, 0, 0, 0, 0, 0, 0, 0}};
  const Image half = resize_area(src, 2, 1);
  REQUIRE(half.width == 2);
  REQUIRE(half.rgba[3] == 255);
  REQUIRE(half.rgba[7] == 0);
  // 2x1 (white opaque, transparent) -> 1x1: half-transparent WHITE (premultiplied), not grey.
  Image edge{2, 1, {255, 255, 255, 255, 0, 0, 0, 0}};
  const Image one = resize_area(edge, 1, 1);
  REQUIRE(one.rgba[0] == 255);
  REQUIRE(one.rgba[3] == 128);
}

TEST_CASE("the shipped wordmark decodes and keeps its proportions when resized") {
  std::ifstream in(std::string(ULANA_SOURCE_DIR) + "/images/ulana_wordmark.tga", std::ios::binary);
  REQUIRE(in);
  const std::string bytes((std::istreambuf_iterator<char>(in)), {});
  auto img = decode_tga(bytes);
  REQUIRE(img);
  REQUIRE(img->height == 256);
  REQUIRE(img->width > 3 * img->height);
  const Image small = resize_area(*img, img->width * 56 / 256, 56);
  REQUIRE(small.height == 56);
  REQUIRE(small.rgba.size() == static_cast<std::size_t>(small.width) * 56 * 4);
}

TEST_CASE("sharpen: amount 0 changes nothing; a soft edge gets more contrast") {
  // 5x3 grey ramp, opaque.
  Image img{5, 3, {}};
  for (int y = 0; y < 3; ++y)
    for (int x = 0; x < 5; ++x)
      for (std::uint8_t v : {static_cast<std::uint8_t>(x * 50), static_cast<std::uint8_t>(x * 50), static_cast<std::uint8_t>(x * 50),
                             std::uint8_t{255}})
        img.rgba.push_back(v);
  Image same = img;
  sharpen(same, 0.0f);
  REQUIRE(same.rgba == img.rgba);
  // A step (dark, dark, bright): the pixels on each side of the edge move apart.
  Image step{3, 3, {}};
  for (int y = 0; y < 3; ++y)
    for (std::uint8_t v : {std::uint8_t{60}, std::uint8_t{60}, std::uint8_t{200}})
      for (std::uint8_t c : {v, v, v, std::uint8_t{255}}) step.rgba.push_back(c);
  sharpen(step, 0.6f);
  REQUIRE(step.rgba[4] < 60);    // dark side of the edge: darker
  REQUIRE(step.rgba[8] > 200);   // bright side: brighter
  REQUIRE(step.rgba[7] == 255);  // opaque stays opaque
}
