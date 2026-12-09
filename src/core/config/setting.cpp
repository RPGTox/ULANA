#include "core/config/setting.hpp"

#include <charconv>
#include <cmath>
#include <format>

#include "core/text.hpp"

namespace ulana {

namespace {
std::function<bool(std::string_view)>& hotkey_validator() {
  static std::function<bool(std::string_view)> v;
  return v;
}

std::string format_number(double d) {
  char buf[64];
  auto res = std::to_chars(buf, buf + sizeof(buf), d);
  std::string s(buf, res.ptr);
  if (s.find_first_of(".eEn") == std::string::npos) s += ".0";  // "1" -> "1.0" (n: nan/inf)
  return s;
}

std::string format_bound(const SettingDefinition& def, double v) {
  if (def.type == SettingType::Int) return std::to_string(static_cast<std::int64_t>(v));
  return format_number(v);
}
}  // namespace

std::string_view tab_name(Tab t) {
  switch (t) {
    case Tab::Game: return "Game";
    case Tab::Conversation: return "Conversation";
    case Tab::LLM: return "LLM";
    case Tab::Language: return "Language";
    case Tab::Prompts: return "Prompts";
    case Tab::STT: return "STT";
    case Tab::TTS: return "TTS";
    case Tab::Vision: return "Vision";
    case Tab::Other: return "Other";
    case Tab::Overlay: return "Overlay";
    case Tab::Hotkeys: return "Hotkeys";
    case Tab::Audio: return "Audio";
    case Tab::Actions: return "Actions";
    case Tab::GameMod: return "Game Mod";
  }
  return "Other";
}

void set_hotkey_validator(std::function<bool(std::string_view)> validator) { hotkey_validator() = std::move(validator); }

bool value_matches_type(SettingType type, const SettingValue& v) {
  switch (type) {
    case SettingType::Bool: return std::holds_alternative<bool>(v);
    case SettingType::Int: return std::holds_alternative<std::int64_t>(v);
    case SettingType::Float: return std::holds_alternative<double>(v);
    case SettingType::String:
    case SettingType::Selection:
    case SettingType::Path:
    case SettingType::Hotkey:
    case SettingType::Voice:
    case SettingType::Device: return std::holds_alternative<std::string>(v);
  }
  return false;
}

std::string check_setting_value(const SettingDefinition& def, const SettingValue& v) {
  if (!value_matches_type(def.type, v)) return "wrong value type for " + def.id;
  switch (def.type) {
    case SettingType::Int: {
      const auto i = std::get<std::int64_t>(v);
      if (i < def.min || i > def.max) return std::format("{} must be between {} and {}", def.name, format_bound(def, def.min), format_bound(def, def.max));
      break;
    }
    case SettingType::Float: {
      const double d = std::get<double>(v);
      if (!std::isfinite(d) || d < def.min || d > def.max)
        return std::format("{} must be between {} and {}", def.name, format_bound(def, def.min), format_bound(def, def.max));
      break;
    }
    case SettingType::Selection: {
      const auto& s = std::get<std::string>(v);
      bool found = false;
      for (const auto& o : def.options) found = found || o == s;
      if (!found) return std::format("'{}' is not an allowed value for {}", s, def.name);
      break;
    }
    case SettingType::Hotkey: {
      const auto& s = std::get<std::string>(v);
      if (!s.empty() && hotkey_validator() && !hotkey_validator()(s)) return std::format("'{}' is not a valid key", s);
      break;
    }
    case SettingType::String:
    case SettingType::Path:
    case SettingType::Voice:
    case SettingType::Device: {
      const auto& s = std::get<std::string>(v);
      if (!is_valid_utf8(s)) return def.name + " is not valid UTF-8";
      if (s.find('\r') != std::string::npos) return def.name + " contains a carriage return";
      break;
    }
    case SettingType::Bool: break;
  }
  return {};
}

std::optional<SettingValue> parse_setting_value(const SettingDefinition& def, std::string_view text, std::string* why) {
  const auto bad = [&](std::string reason) -> std::optional<SettingValue> {
    if (why) *why = std::move(reason);
    return std::nullopt;
  };
  SettingValue v;
  switch (def.type) {
    case SettingType::Bool: {
      if (iequals_ascii(text, "true")) v = true;
      else if (iequals_ascii(text, "false")) v = false;
      else return bad(std::format("{}: '{}' is not true or false", def.id, text));
      break;
    }
    case SettingType::Int: {
      std::int64_t i = 0;
      auto res = std::from_chars(text.data(), text.data() + text.size(), i);
      if (res.ec != std::errc() || res.ptr != text.data() + text.size() || text.empty())
        return bad(std::format("{}: '{}' is not a whole number", def.id, text));
      v = i;
      break;
    }
    case SettingType::Float: {
      double d = 0;
      auto res = std::from_chars(text.data(), text.data() + text.size(), d, std::chars_format::fixed);
      if (res.ec != std::errc() || res.ptr != text.data() + text.size() || text.empty())
        return bad(std::format("{}: '{}' is not a number (use '.' as decimal separator)", def.id, text));
      v = d;
      break;
    }
    default: v = std::string(text); break;
  }
  if (auto problem = check_setting_value(def, v); !problem.empty()) return bad(def.id + ": " + problem);
  return v;
}

std::string format_setting_value(const SettingDefinition& def, const SettingValue& v) {
  switch (def.type) {
    case SettingType::Bool: return std::get<bool>(v) ? "true" : "false";
    case SettingType::Int: return std::to_string(std::get<std::int64_t>(v));
    case SettingType::Float: return format_number(std::get<double>(v));
    default: return std::get<std::string>(v);
  }
}

std::string describe_allowed(const SettingDefinition& def) {
  std::string allowed;
  switch (def.type) {
    case SettingType::Bool: allowed = "Allowed: true, false"; break;
    case SettingType::Int:
    case SettingType::Float: allowed = std::format("Allowed: {} to {}", format_bound(def, def.min), format_bound(def, def.max)); break;
    case SettingType::Selection: {
      allowed = "Allowed: ";
      for (std::size_t i = 0; i < def.options.size(); ++i) allowed += (i ? ", " : "") + def.options[i];
      break;
    }
    case SettingType::Hotkey: allowed = "A key name such as KeyV or Shift+KeyV, empty for none"; break;
    case SettingType::Path: allowed = "A folder or file path"; break;
    case SettingType::Voice: allowed = "A voice name of this game"; break;
    case SettingType::Device: allowed = "A device name, empty for the system default"; break;
    case SettingType::String: break;
  }
  std::string def_text = format_setting_value(def, def.default_value);
  std::string out = allowed.empty() ? "" : allowed + ". ";
  out += "Default: " + (def_text.empty() ? std::string("(empty)") : def_text);
  if (def.restart_required) out += ". Needs a restart.";
  return out;
}

}  // namespace ulana
