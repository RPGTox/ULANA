#include "core/memory/condenser.hpp"

#include "core/log/log.hpp"
#include "core/text.hpp"

namespace ulana::memory {

namespace {
std::string joined(const std::vector<std::string>& v) {
  std::string s;
  for (std::size_t i = 0; i < v.size(); ++i) s += (i ? "\n" : "") + v[i];
  return s;
}
}  // namespace

CondenseResult condense(const std::vector<std::string>& entries, int limit_tokens, const prompts::TokenCounter& tokens,
                        const CondenseAsk& ask) {
  CondenseResult r;
  r.entries = entries;
  auto too_long = [&](const std::vector<std::string>& v) { return tokens.estimate(joined(v)) > limit_tokens; };
  if (!too_long(entries)) return r;

  constexpr std::size_t kVerbatim = 3;
  std::vector<std::string> older, latest;
  if (entries.size() > kVerbatim) {
    older.assign(entries.begin(), entries.end() - kVerbatim);
    latest.assign(entries.end() - kVerbatim, entries.end());
  }
  if (older.size() < 2) {
    older = entries;
    latest.clear();
  }
  const std::string paragraph(trim(ask ? ask(joined(older)) : std::string()));
  if (!paragraph.empty()) {
    r.entries = {paragraph};
    r.condensed = true;
  } else {
    log::warn("memory", "Condensing failed: the memories stay as they are.");
    r.entries = older;
  }
  r.entries.insert(r.entries.end(), latest.begin(), latest.end());
  while (r.entries.size() > 1 && too_long(r.entries)) {
    log::warn("memory", "A memory is still too long after condensing: its oldest entry is forgotten.");
    r.entries.erase(r.entries.begin());
    ++r.forgotten;
  }
  return r;
}

}  // namespace ulana::memory
