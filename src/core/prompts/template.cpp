#include "core/prompts/template.hpp"

#include <algorithm>

namespace ulana::prompts {

namespace {
bool is_var_char(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
}
// At tpl[i] == '{': the variable name if `{name}` starts here, else nullopt.
std::optional<std::string_view> var_at(std::string_view tpl, std::size_t i) {
  std::size_t j = i + 1;
  while (j < tpl.size() && is_var_char(tpl[j])) ++j;
  if (j == i + 1 || j >= tpl.size() || tpl[j] != '}') return std::nullopt;
  return tpl.substr(i + 1, j - i - 1);
}
void add_unique(std::vector<std::string>& v, std::string_view s) {
  if (std::find(v.begin(), v.end(), s) == v.end()) v.emplace_back(s);
}
bool is_blank(char c) { return c == ' ' || c == '\t' || c == '\r'; }

// True when `line` holds only `{v}` of the block variables and blanks (at least one variable).
bool only_block_vars(std::string_view line, const std::vector<std::string>& block_vars) {
  bool any = false;
  for (std::size_t i = 0; i < line.size(); ++i) {
    if (is_blank(line[i])) continue;
    if (line[i] != '{') return false;
    auto name = var_at(line, i);
    if (!name || std::find(block_vars.begin(), block_vars.end(), *name) == block_vars.end()) return false;
    any = true;
    i += name->size() + 1;
  }
  return any;
}

Rendered render_simple(std::string_view tpl, const Vars& vars, RenderMode mode, const AllowedVars* allowed) {
  Rendered r;
  r.text.reserve(tpl.size());
  for (std::size_t i = 0; i < tpl.size(); ++i) {
    const char c = tpl[i];
    if (c == '{' && i + 1 < tpl.size() && tpl[i + 1] == '{') {
      r.text += '{';
      ++i;
      continue;
    }
    if (c == '}' && i + 1 < tpl.size() && tpl[i + 1] == '}') {
      r.text += '}';
      ++i;
      continue;
    }
    if (c == '{') {
      if (auto name = var_at(tpl, i)) {
        const auto it = vars.find(*name);
        const bool ok = it != vars.end() && (!allowed || allowed->allows(*name));
        if (ok) {
          r.text += it->second;
        } else {
          add_unique(r.unknown, *name);
          if (mode == RenderMode::Preview) {
            r.text += '{';
            r.text += *name;
            r.text += '}';
          }
        }
        i += name->size() + 1;
        continue;
      }
    }
    r.text += c;
  }
  return r;
}
}  // namespace

bool AllowedVars::allows(std::string_view var) const {
  for (const auto& n : names) {
    if (!n.empty() && n.back() == '*') {
      const std::string_view prefix = std::string_view(n).substr(0, n.size() - 1);
      if (var.substr(0, prefix.size()) == prefix) return true;
    } else if (n == var) {
      return true;
    }
  }
  return false;
}

Rendered render(std::string_view tpl, const Vars& vars, RenderMode mode, const AllowedVars* allowed,
                const std::vector<std::string>* block_vars) {
  if (!block_vars || block_vars->empty()) return render_simple(tpl, vars, mode, allowed);
  Rendered out;
  std::size_t start = 0;
  for (;;) {
    const std::size_t nl = tpl.find('\n', start);
    const std::string_view line = tpl.substr(start, nl == std::string_view::npos ? std::string_view::npos : nl - start);
    Rendered r = render_simple(line, vars, mode, allowed);
    for (auto& u : r.unknown) add_unique(out.unknown, u);
    const bool drop = only_block_vars(line, *block_vars) &&
                      std::all_of(r.text.begin(), r.text.end(), [](char c) { return is_blank(c); });
    if (!drop) {
      out.text += r.text;
      if (nl != std::string_view::npos) out.text += '\n';
    } else if (nl == std::string_view::npos && !out.text.empty() && out.text.back() == '\n') {
      out.text.pop_back();  // a dropped last line also takes the line break before it
    }
    if (nl == std::string_view::npos) break;
    start = nl + 1;
  }
  return out;
}

std::vector<std::string> variables_in(std::string_view tpl) {
  std::vector<std::string> out;
  for (std::size_t i = 0; i < tpl.size(); ++i) {
    if (tpl[i] == '{' && i + 1 < tpl.size() && tpl[i + 1] == '{') {
      ++i;
      continue;
    }
    if (tpl[i] == '{') {
      if (auto name = var_at(tpl, i)) {
        add_unique(out, *name);
        i += name->size() + 1;
      }
    }
  }
  return out;
}

}  // namespace ulana::prompts
