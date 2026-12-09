#include "core/protocol/envelope.hpp"

#include <format>

namespace ulana::protocol {

Expected<Envelope, std::string> envelope_from_json(const nlohmann::json& j) {
  if (!j.is_object()) return unexpected(std::string("a message must be a JSON object"));
  Envelope e;
  auto str = [&](const char* key, std::string& out, bool required) -> std::string {
    if (!j.contains(key) || j[key].is_null()) return required ? std::string("missing \"") + key + "\"" : std::string();
    if (!j[key].is_string()) return std::string("\"") + key + "\" must be a string";
    out = j[key].get<std::string>();
    if (required && out.empty()) return std::string("\"") + key + "\" is empty";
    return {};
  };
  for (auto [key, out, required] : {std::tuple{"type", &e.type, true}, std::tuple{"id", &e.id, true},
                                    std::tuple{"session", &e.session, false}, std::tuple{"reply_to", &e.reply_to, false}})
    if (std::string err = str(key, *out, required); !err.empty()) return unexpected(err);
  if (j.contains("time")) {
    if (!j["time"].is_number_integer()) return unexpected(std::string("\"time\" must be an integer"));
    e.time = j["time"].get<std::int64_t>();
  }
  if (j.contains("data")) {
    if (!j["data"].is_object()) return unexpected(std::string("\"data\" must be an object"));
    e.data = j["data"];
  }
  return e;
}

Expected<Envelope, std::string> parse_envelope(std::string_view text) {
  auto j = nlohmann::json::parse(text, nullptr, false);
  if (j.is_discarded()) return unexpected(std::string("not valid JSON"));
  return envelope_from_json(j);
}

nlohmann::json to_json(const Envelope& e) {
  nlohmann::json j;
  j["type"] = e.type;
  j["id"] = e.id;
  j["reply_to"] = e.reply_to.empty() ? nlohmann::json(nullptr) : nlohmann::json(e.reply_to);
  j["session"] = e.session;
  j["time"] = e.time;
  j["data"] = e.data.is_object() ? e.data : nlohmann::json::object();
  return j;
}

std::string dump(const Envelope& e) { return to_json(e).dump(); }

Expected<std::vector<nlohmann::json>, std::string> parse_batch(std::string_view text) {
  auto j = nlohmann::json::parse(text, nullptr, false);
  if (j.is_discarded()) return unexpected(std::string("not valid JSON"));
  if (j.is_object()) return std::vector<nlohmann::json>{j};
  if (!j.is_array()) return unexpected(std::string("a file must hold a message or a list of messages"));
  return j.get<std::vector<nlohmann::json>>();
}

std::string IdSequence::next() { return std::format("{}_{:06}", prefix_, ++seq_); }

std::optional<std::uint64_t> id_seq(std::string_view id) {
  const auto us = id.rfind('_');
  if (us == std::string_view::npos || us + 1 >= id.size()) return std::nullopt;
  std::uint64_t v = 0;
  for (char c : id.substr(us + 1)) {
    if (c < '0' || c > '9') return std::nullopt;
    v = v * 10 + std::uint64_t(c - '0');
  }
  return v;
}

}  // namespace ulana::protocol
