// Number formats of the model conversions, written to give the same bits as the Python
// tools the reference files were made with (numpy, ONNX Runtime's quantize_dynamic, gguf-py), not ggml's own routines.
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace ulana::models {

float bf16_to_f32(std::uint16_t v);
float f16_to_f32(std::uint16_t v);
// numpy astype(float16): round to nearest even, subnormals and infinities included.
std::uint16_t f32_to_f16(float f);

// ONNX Runtime quantize_dynamic(QInt8, symmetric, per tensor): scale = 2·absmax / 254 computed in double, stored as
// float (1.0 when below FLT_MIN); q = round_half_even(w / scale) in float, clipped to [-128, 127].
float ort_int8_scale(std::span<const float> w);
void ort_int8_quantize(std::span<const float> w, float scale, std::span<std::int8_t> out);

// gguf-py Q8_0: blocks of 32; d = max|x| / 127 (float); q = round_half_away(x * (1 / d)); d stored as float16.
// Output: 34 bytes per block (f16 d, then 32 int8).
std::vector<std::uint8_t> quantize_q8_0(std::span<const float> x);

// Row-major [rows, cols] -> [cols, rows].
std::vector<float> transpose2d(std::span<const float> src, std::size_t rows, std::size_t cols);

}  // namespace ulana::models
