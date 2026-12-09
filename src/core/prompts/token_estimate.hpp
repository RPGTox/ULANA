// Token counts for the prompt budget: characters / ratio by default
// (Unicode characters, not bytes), or the server's exact count when it offers a tokenize endpoint.
#pragma once

#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace ulana::prompts {

class TokenCounter {
 public:
  using Exact = std::function<std::optional<int>(const std::string&)>;

  explicit TokenCounter(double chars_per_token = 3.5, Exact exact = nullptr)
      : ratio_(chars_per_token > 0.5 ? chars_per_token : 3.5), exact_(std::move(exact)) {}

  // Estimate only (cheap: used for every budget decision while building a prompt).
  int estimate(std::string_view text) const;
  // Exact when the server can count, else the estimate (blocking when exact: workers only).
  int count(const std::string& text) const;
  double ratio() const { return ratio_; }

 private:
  double ratio_;
  Exact exact_;
};

// Number of Unicode characters (code points) in UTF-8 text.
std::size_t utf8_length(std::string_view text);

}  // namespace ulana::prompts
