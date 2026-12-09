// Prompt template mini-language: `{variable}` is replaced by its value; `{{` and
// `}}` give literal braces (as in Python's str.format). A variable name
// is letters, digits and '_'; anything else between braces stays as it is. A variable that is not
// allowed for the part, or has no value, is reported: in Preview mode it stays visible as `{name}`,
// in Send mode it is replaced by nothing (never sent as `{name}`).
#pragma once

#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace ulana::prompts {

using Vars = std::map<std::string, std::string, std::less<>>;

enum class RenderMode { Send, Preview };

struct Rendered {
  std::string text;
  std::vector<std::string> unknown;  // variables without a value or not allowed, in order, unique
};

// Allowed variable names of a part; a name ending in '*' allows every variable with that prefix
// ("csv_*"). nullptr = every variable with a value is allowed.
struct AllowedVars {
  std::vector<std::string> names;
  bool allows(std::string_view var) const;
};

// `block_vars`: a template line made only of these variables (and spaces) that renders empty is
// removed with its line break, so optional sections (context blocks) leave no blank line.
Rendered render(std::string_view tpl, const Vars& vars, RenderMode mode, const AllowedVars* allowed = nullptr,
                const std::vector<std::string>* block_vars = nullptr);

// Variable names used in a template, in order, unique (the editor lists and checks them).
std::vector<std::string> variables_in(std::string_view tpl);

}  // namespace ulana::prompts
