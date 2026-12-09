// Ways an English voice engine may read a number written in digits: the aligner adds
// each as an alternate pronunciation, so the one the engine actually said is the one that aligns ("1492" ->
// "fourteen ninety two", "one thousand four hundred ninety two", ...). Pure, OS-free.
#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace ulana::lipsync {

// Readings (lower-case words separated by spaces) of a token made only of digits, 0..999 999 999; empty otherwise.
// Order: cardinal, cardinal with "and", year style (4 digits), digit by digit; no duplicates.
std::vector<std::string> english_number_readings(std::string_view digits);

}  // namespace ulana::lipsync
