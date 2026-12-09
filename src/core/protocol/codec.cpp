#include "core/protocol/codec.hpp"

#include "core/text.hpp"
#include "core/tts/text_splitter.hpp"

namespace ulana::protocol {

namespace {
std::string str(const nlohmann::json& j, const char* key) {
  return j.contains(key) && j[key].is_string() ? j[key].get<std::string>() : std::string();
}
bool flag(const nlohmann::json& j, const char* key) { return j.contains(key) && j[key].is_boolean() && j[key].get<bool>(); }

std::vector<engine::ContextBlock> blocks_from(const nlohmann::json& arr) {
  std::vector<engine::ContextBlock> out;
  if (!arr.is_array()) return out;
  for (const auto& b : arr) {
    if (!b.is_object() || str(b, "key").empty()) continue;
    engine::ContextBlock cb;
    cb.key = str(b, "key");
    cb.text = str(b, "text");
    if (b.contains("priority") && b["priority"].is_number_integer()) cb.priority = b["priority"].get<int>();
    cb.ttl = str(b, "ttl") == "line" ? engine::ContextBlock::Ttl::Line : engine::ContextBlock::Ttl::Conversation;
    out.push_back(std::move(cb));
  }
  return out;
}
}  // namespace

engine::CharacterFacts facts_from_json(const nlohmann::json& j) {
  engine::CharacterFacts f;
  f.name = std::string(trim(str(j, "name")));
  f.gender = ascii_lower(str(j, "gender"));
  f.unique_id = str(j, "unique_id");
  f.template_id = str(j, "template_id");
  f.race = str(j, "race");
  f.voice_hint = str(j, "voice_hint");
  f.is_player = flag(j, "is_player");
  if (j.contains("distance_m") && j["distance_m"].is_number()) f.distance_m = j["distance_m"].get<double>();
  f.trust = ascii_lower(str(j, "trust"));
  if (j.contains("context")) f.context = blocks_from(j["context"]);
  return f;
}

std::string address(const engine::CharacterFacts& f) { return f.unique_id.empty() ? f.name : f.unique_id; }

bool one_player(const nlohmann::json& characters) {
  int n = 0;
  if (characters.is_array())
    for (const auto& c : characters) n += flag(c, "is_player") ? 1 : 0;
  return n == 1;
}

std::optional<engine::RequestBody> to_request(const std::string& type, const nlohmann::json& d, std::optional<Refusal>* refusal) {
  using namespace ulana::engine;
  auto refuse = [&](const char* code, std::string detail) -> std::optional<RequestBody> {
    if (refusal) *refusal = Refusal{code, std::move(detail)};
    return std::nullopt;
  };
  if (type == "characters_update") {
    if (!one_player(d["characters"])) return refuse(codes::kOnePlayer, "Exactly one character must be the player.");
    CharactersUpdate u;
    for (const auto& c : d["characters"]) u.characters.push_back(facts_from_json(c));
    return u;
  }
  if (type == "add_character") {
    AddCharacter a;
    for (const auto& c : d["characters"]) a.characters.push_back(facts_from_json(c));
    a.reason = str(d, "reason");
    return a;
  }
  if (type == "remove_character") {
    RemoveCharacter r;
    for (const auto& w : d["who"]) r.who.push_back(w.get<std::string>());
    r.reason = str(d, "reason");
    r.uppercase = flag(d, "uppercase");
    return r;
  }
  if (type == "end_conversation") return EndConversation{str(d, "reason")};
  if (type == "player_changed") {
    PlayerChanged p;
    p.new_player = facts_from_json(d["new"]);
    p.new_player.is_player = true;
    p.old_player = str(d, "old");
    if (d.contains("near") && d["near"].is_boolean()) p.is_near = d["near"].get<bool>();
    return p;
  }
  if (type == "game_event") return GameEvent{str(d, "text"), str(d, "kind"), str(d, "source"), flag(d, "react")};
  if (type == "npc_reaction") return NpcReaction{str(d, "text"), flag(d, "interrupt")};
  if (type == "interrupt_speech") return InterruptSpeech{str(d, "reason")};
  if (type == "remember_event") {
    RememberEvent r;
    for (const auto& n : d["names"]) r.names.push_back(n.get<std::string>());
    r.text = str(d, "text");
    r.uppercase = flag(d, "uppercase");
    return r;
  }
  if (type == "vanilla_line") return VanillaLine{str(d, "speaker"), str(d, "text"), str(d, "listener")};
  if (type == "context_update") return ContextUpdate{str(d, "character"), blocks_from(d["blocks"])};
  if (type == "action_result") return ActionResult{str(d, "action"), str(d, "actor"), flag(d, "success"), str(d, "reason")};
  if (type == "game_saved") return GameSaved{str(d, "save_id")};
  if (type == "game_session") return GameSession{str(d, "game_session"), flag(d, "reports_saves")};
  return std::nullopt;
}

std::vector<Message> from_command(const engine::GameCommand& c, const LineLimits& limits) {
  auto j = nlohmann::json::parse(c.json.empty() ? std::string("{}") : c.json, nullptr, false);
  if (!j.is_object()) j = nlohmann::json::object();
  if (c.type == "player_changed") return {};  // the game told ULANA; nothing to send back
  if (c.type == "npc_line") {
    nlohmann::json base = j;
    if (base.contains("speaker_id")) {
      base["speaker_name"] = base["speaker"];
      base["speaker"] = base["speaker_id"];
      base.erase("speaker_id");
    }
    const std::string text = str(j, "text");
    std::vector<std::string> parts{text};
    if (limits.max_chars > 0 && static_cast<int>(text.size()) > limits.max_chars) {
      parts = split_for_speech(text, static_cast<std::size_t>(limits.max_chars));
      if (parts.empty()) parts = {text};
    }
    std::vector<Message> out;
    const double total = base.contains("duration_s") && base["duration_s"].is_number() ? base["duration_s"].get<double>() : 0.0;
    for (std::size_t i = 0; i < parts.size(); ++i) {
      nlohmann::json m = base;
      m["text"] = parts[i];
      m["part"] = i + 1;
      m["parts"] = parts.size();
      if (i > 0) {
        m.erase("audio");  // lip data and audio belong to the whole line: sent once
        m.erase("envelope");
        m.erase("phonemes");  // Like audio / envelope, once per line
      }
      if (total > 0 && text.size() > 0) m["duration_s"] = total * double(parts[i].size()) / double(text.size());
      out.emplace_back("npc_line", std::move(m));
    }
    return out;
  }
  return {{c.type, j}};
}

nlohmann::json result_data(const engine::Ack& a) {
  nlohmann::json d;
  d["code"] = a.code.empty() ? std::string(a.done ? engine::codes::kDone : engine::codes::kNotAllowed) : a.code;
  d["detail"] = a.why;
  if (!a.items.empty()) {
    nlohmann::json items = nlohmann::json::array();
    for (const auto& it : a.items) items.push_back({{"who", it.who}, {"code", it.code}, {"detail", it.detail}});
    d["items"] = std::move(items);
    // A list is done when at least one character was.
    for (const auto& it : a.items)
      if (it.code == std::string(engine::codes::kDone)) d["code"] = engine::codes::kDone;
  }
  return d;
}

}  // namespace ulana::protocol
