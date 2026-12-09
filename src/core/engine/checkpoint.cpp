#include "core/engine/checkpoint.hpp"

#include <nlohmann/json.hpp>

namespace ulana::engine {

using nlohmann::json;

std::string to_json(const Checkpoint& c) {
  json marks = json::array();
  for (const auto& m : c.save_marks) marks.push_back({{"save_id", m.save_id}, {"after_line", m.after_line}});
  json closing = json::object();
  for (const auto& [name, events] : c.closing) closing[name] = events;
  json j = {{"version", 1},
            {"record", json::parse(memory::to_json(c.record))},
            {"identities", c.identities},
            {"closing", closing},
            {"game_session", c.game_session},
            {"save_marks", marks},
            {"settings", {{"save_aware_trimming", c.save_aware_trimming}, {"crash_recovery", c.crash_recovery}}},
            {"written_at", c.written_at}};
  return j.dump(2);
}

std::optional<Checkpoint> checkpoint_from_json(std::string_view text) {
  auto j = json::parse(text, nullptr, false);
  if (!j.is_object() || !j.contains("record") || !j["record"].is_object()) return std::nullopt;
  auto record = memory::record_from_json(j["record"].dump());
  if (!record) return std::nullopt;
  Checkpoint c;
  c.record = std::move(*record);
  auto str = [&](const json& o, const char* k) { return o.contains(k) && o[k].is_string() ? o[k].get<std::string>() : ""; };
  c.identities = str(j, "identities");
  c.game_session = str(j, "game_session");
  c.written_at = str(j, "written_at");
  if (j.contains("closing") && j["closing"].is_object())
    for (const auto& [name, events] : j["closing"].items())
      if (events.is_array())
        for (const auto& e : events)
          if (e.is_string()) c.closing[name].push_back(e.get<std::string>());
  if (j.contains("save_marks") && j["save_marks"].is_array())
    for (const auto& m : j["save_marks"])
      if (m.is_object() && m.contains("after_line") && m["after_line"].is_number_unsigned())
        c.save_marks.push_back({str(m, "save_id"), m["after_line"].get<std::size_t>()});
  if (j.contains("settings") && j["settings"].is_object()) {
    c.save_aware_trimming = j["settings"].value("save_aware_trimming", false);
    c.crash_recovery = j["settings"].value("crash_recovery", false);
  }
  return c;
}

}  // namespace ulana::engine
