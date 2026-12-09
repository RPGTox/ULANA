#include "core/lipsync/number_words.hpp"

#include <algorithm>

namespace ulana::lipsync {

namespace {
constexpr const char* kOnes[] = {"zero", "one", "two", "three", "four", "five", "six", "seven", "eight", "nine",
                                 "ten", "eleven", "twelve", "thirteen", "fourteen", "fifteen", "sixteen",
                                 "seventeen", "eighteen", "nineteen"};
constexpr const char* kTens[] = {"", "", "twenty", "thirty", "forty", "fifty", "sixty", "seventy", "eighty", "ninety"};

void append(std::string& s, const std::string& w) {
  if (w.empty()) return;
  if (!s.empty()) s += ' ';
  s += w;
}

std::string below_100(int n) {
  if (n < 20) return kOnes[n];
  std::string s = kTens[n / 10];
  if (n % 10) append(s, kOnes[n % 10]);
  return s;
}

// 1..999; `with_and`: "one hundred and five".
std::string below_1000(int n, bool with_and) {
  std::string s;
  if (n >= 100) {
    append(s, kOnes[n / 100]);
    append(s, "hundred");
    if (n % 100 && with_and) append(s, "and");
  }
  if (n % 100) append(s, below_100(n % 100));
  return s;
}

std::string cardinal(long long n, bool with_and) {
  if (n == 0) return "zero";
  std::string s;
  const long long millions = n / 1000000, thousands = (n / 1000) % 1000, rest = n % 1000;
  if (millions) {
    append(s, below_1000(static_cast<int>(millions), with_and));
    append(s, "million");
  }
  if (thousands) {
    append(s, below_1000(static_cast<int>(thousands), with_and));
    append(s, "thousand");
  }
  if (rest) {
    if (with_and && rest < 100 && (millions || thousands)) append(s, "and");
    append(s, below_1000(static_cast<int>(rest), with_and));
  }
  return s;
}

// "1492" -> "fourteen ninety two", "1905" -> "nineteen oh five", "2000" -> none (cardinal covers it).
std::string year(int n) {
  const int hi = n / 100, lo = n % 100;
  if (hi < 10 || lo == 0) return {};
  std::string s = below_100(hi);
  if (lo < 10) append(s, "oh");
  append(s, below_100(lo));
  return s;
}
}  // namespace

std::vector<std::string> english_number_readings(std::string_view digits) {
  std::vector<std::string> out;
  if (digits.empty() || digits.size() > 9 || !std::all_of(digits.begin(), digits.end(), [](char c) { return c >= '0' && c <= '9'; }))
    return out;
  long long n = 0;
  for (char c : digits) n = n * 10 + (c - '0');
  auto add = [&](std::string s) {
    if (!s.empty() && std::find(out.begin(), out.end(), s) == out.end()) out.push_back(std::move(s));
  };
  const bool leading_zero = digits.size() > 1 && digits.front() == '0';
  if (!leading_zero) {
    add(cardinal(n, false));
    add(cardinal(n, true));
    if (digits.size() == 4) add(year(static_cast<int>(n)));
  }
  if (digits.size() > 1) {
    std::string d;
    for (char c : digits) append(d, kOnes[c - '0']);
    add(d);
  }
  return out;
}

}  // namespace ulana::lipsync
