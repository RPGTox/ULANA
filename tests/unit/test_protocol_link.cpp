// Connection.state / Connection.game_id / Connection.capabilities:
// GameLink's handshake: welcome with what the mod needs, refusals with a reason, nothing before hello.
#include <catch2/catch_test_macros.hpp>

#include "core/protocol/game_link.hpp"
#include "core/protocol/memory_transport.hpp"
#include "protocol_test_support.hpp"

using namespace ulana;
using namespace ulana::protocol;
using namespace protocol_test;
using nlohmann::json;

namespace {
struct LinkRig {
  FakeClock clock;
  SchemaSet schemas = load_schemas();
  MemoryTransport t;
  std::vector<engine::Request> to_engine;
  std::vector<std::pair<std::string, json>> to_app;
  std::vector<std::pair<std::string, bool>> lost;
  bool refuse = false;
  std::optional<Hello> accepted;
  GameLink link{GameLink::Deps{
      .clock = clock,
      .schemas = &schemas,
      .transport = t,
      .accept = [this](const Hello& h, std::string* reason, std::string* detail) -> std::optional<json> {
        if (refuse) {
          *reason = "invalid";
          *detail = "no";
          return std::nullopt;
        }
        accepted = h;
        return json{{"enabled_actions", {"follow"}}, {"game_subtitles", "game_only"}};
      },
      .to_engine = [this](engine::Request r) { to_engine.push_back(std::move(r)); },
      .to_app = [this](const std::string& type, const json& d) { to_app.emplace_back(type, d); },
      .lost = [this](const std::string& reason, bool goodbye) { lost.emplace_back(reason, goodbye); },
  }};
  int seq = 0;
  std::string send(const std::string& type, json data, const std::string& session = "s1") {
    const std::string id = std::format("{}_{:06}", session, ++seq);
    t.deliver(msg(type, std::move(data), id, session));
    return id;
  }
  json hello_data(int protocol = 1) {
    return {{"protocol", protocol}, {"game_id", "bg3"}, {"mod_version", "1.0"}, {"game_session", "s1"}, {"process_id", 1234},
            {"capabilities", {{"subtitles", {{"max_chars", 80}}}, {"player_changed", true}, {"actions", {"follow"}}}}};
  }
  std::vector<json> out() {
    std::vector<json> v;
    for (auto& s : t.take()) v.push_back(json::parse(s));
    return v;
  }
};
}  // namespace

TEST_CASE("hello -> welcome with the mod's settings; capabilities kept", "[protocol]") {
  LinkRig r;
  r.t.connect();
  REQUIRE(r.link.state() == GameLink::State::AwaitHello);
  const auto id = r.send("hello_ULANA", r.hello_data());
  REQUIRE(r.link.connected());
  REQUIRE(r.accepted->game_id == "bg3");
  REQUIRE(r.accepted->process_id == 1234);
  REQUIRE(r.accepted->has("player_changed"));
  REQUIRE_FALSE(r.accepted->has("pause"));
  REQUIRE(r.link.limits.max_chars == 80);
  const auto o = r.out();
  REQUIRE(o.size() == 1);
  REQUIRE(o[0]["type"] == "welcome");
  REQUIRE(o[0]["reply_to"] == id);
  REQUIRE(o[0]["data"]["server"] == "ULANA");
  REQUIRE(o[0]["data"]["heartbeat_s"] == 2.0);
  REQUIRE(o[0]["data"]["timeout_s"] == 6.0);
  REQUIRE(o[0]["data"]["enabled_actions"] == json{"follow"});
  REQUIRE(r.schemas.validate(*parse_envelope(o[0].dump())).empty());
}

TEST_CASE("another protocol version is refused with the supported range; the mod is dropped", "[protocol]") {
  LinkRig r;
  r.t.connect();
  r.send("hello_ULANA", r.hello_data(2));
  const auto o = r.out();
  REQUIRE(o.at(0)["type"] == "refused");
  REQUIRE(o[0]["data"]["reason"] == "version");
  REQUIRE(o[0]["data"]["supported"] == json{1, 1});
  REQUIRE(r.t.dropped);
  REQUIRE_FALSE(r.link.connected());
}

TEST_CASE("a message before hello, or an invalid hello, is refused", "[protocol]") {
  {
    LinkRig r;
    r.t.connect();
    r.send("add_character", {{"characters", {character("Lydia")}}});
    REQUIRE(r.out().at(0)["data"]["reason"] == "invalid");
    REQUIRE(r.t.dropped);
    REQUIRE(r.to_engine.empty());
  }
  {
    LinkRig r;
    r.t.connect();
    r.send("hello_ULANA", {{"protocol", 1}, {"game_id", "bg3"}});  // misses mod_version, game_session
    REQUIRE(r.out().at(0)["data"]["reason"] == "invalid");
  }
  {
    LinkRig r;
    r.refuse = true;
    r.t.connect();
    r.send("hello_ULANA", r.hello_data());
    REQUIRE(r.out().at(0)["data"]["reason"] == "invalid");
    REQUIRE_FALSE(r.link.connected());
  }
}

TEST_CASE("after hello: engine requests, app messages, unknown types, invalid data", "[protocol]") {
  LinkRig r;
  r.t.connect();
  r.send("hello_ULANA", r.hello_data());
  r.out();
  const auto add = r.send("add_character", {{"characters", {character("Lydia")}}, {"reason", "hi"}});
  REQUIRE(r.to_engine.size() == 1);
  REQUIRE(r.to_engine[0].id == add);
  REQUIRE(std::get<engine::AddCharacter>(r.to_engine[0].body).characters.at(0).name == "Lydia");
  r.send("display_mode", {{"exclusive_fullscreen", true}});
  REQUIRE(r.to_app.size() == 1);
  REQUIRE(r.to_app[0].first == "display_mode");
  const auto unk = r.send("dance_party", json::object());
  auto o = r.out();
  REQUIRE(o.at(0)["data"]["code"] == "ignored:unknown_type");
  REQUIRE(o[0]["reply_to"] == unk);
  const auto bad = r.send("add_character", {{"characters", {{{"name", "Lydia"}}}}});  // no gender
  o = r.out();
  REQUIRE(o.at(0)["data"]["code"] == "refused:invalid");
  REQUIRE(o[0]["reply_to"] == bad);
  REQUIRE(r.to_engine.size() == 1);
  // An engine ack becomes the result of that request.
  engine::Ack a;
  a.id = add;
  a.code = "done";
  r.link.ack(a);
  o = r.out();
  REQUIRE(o.at(0)["type"] == "result");
  REQUIRE(o[0]["reply_to"] == add);
  REQUIRE(o[0]["data"]["code"] == "done");
}

TEST_CASE("characters_update needs exactly one player", "[protocol]") {
  LinkRig r;
  r.t.connect();
  r.send("hello_ULANA", r.hello_data());
  r.out();
  r.send("characters_update", {{"characters", {character("Lydia"), character("Tav", "male")}}});
  REQUIRE(r.out().at(0)["data"]["code"] == "refused:one_player");
  r.send("characters_update", {{"characters", {character("Lydia"), character("Tav", "male", true)}}});
  REQUIRE(r.to_engine.size() == 1);
}

TEST_CASE("engine commands become messages; a long line is split to the mod's limit", "[protocol]") {
  LinkRig r;
  r.t.connect();
  r.send("hello_ULANA", r.hello_data());
  r.out();
  r.link.from_engine({"character_added", R"({"who":"Lydia","reason":"hi"})"});
  r.link.from_engine({"player_changed", R"({"old":"a"})"});  // not sent back to the game
  const std::string text = "I am sworn to carry your burdens. I will guard you with my life. Lead on, my Thane, the road is long.";
  r.link.from_engine({"npc_line", json{{"line_id", 7}, {"speaker", "Lydia"}, {"speaker_id", "0xA2C94"}, {"text", text},
                                       {"duration_s", 6.0}}.dump()});
  const auto o = r.out();
  REQUIRE(o.at(0)["type"] == "character_added");
  std::vector<json> lines;
  for (const auto& m : o)
    if (m["type"] == "npc_line") lines.push_back(m);
  REQUIRE(lines.size() >= 2);
  for (const auto& l : lines) {
    REQUIRE(l["data"]["text"].get<std::string>().size() <= 80);
    REQUIRE(l["data"]["parts"] == lines.size());
    REQUIRE(l["data"]["speaker"] == "0xA2C94");  // the address: unique id when known
    REQUIRE(r.schemas.validate(*parse_envelope(l.dump())).empty());
  }
  REQUIRE(lines[0]["data"]["part"] == 1);
}

TEST_CASE("vanilla_line is taken only from a mod that declared vanilla_lines", "[protocol]") {
  LinkRig r;
  r.t.connect();
  r.send("hello_ULANA", r.hello_data());
  r.out();
  const auto refused = r.send("vanilla_line", {{"speaker", "Gale"}, {"text", "Well met."}});
  auto o = r.out();
  REQUIRE(o.size() == 1);
  REQUIRE(o[0]["reply_to"] == refused);
  REQUIRE(o[0]["data"]["code"] == "refused:not_allowed");
  REQUIRE(o[0]["data"]["detail"].get<std::string>().find("vanilla_lines") != std::string::npos);
  REQUIRE(r.to_engine.empty());

  LinkRig with;
  with.t.connect();
  auto h = with.hello_data();
  h["capabilities"]["vanilla_lines"] = true;
  with.send("hello_ULANA", h);
  with.send("vanilla_line", {{"speaker", "Gale"}, {"text", "Well met."}, {"listener", "Tav"}});
  REQUIRE(with.to_engine.size() == 1);
  REQUIRE(std::holds_alternative<engine::VanillaLine>(with.to_engine[0].body));
}

TEST_CASE("get_target goes only to a mod that declared target_query; a target answering nothing is refused", "[protocol]") {
  LinkRig r;
  r.t.connect();
  r.send("hello_ULANA", r.hello_data());
  r.out();
  REQUIRE_FALSE(r.link.ask_target());
  r.link.from_engine(engine::GameCommand{"get_target", "{}"});
  REQUIRE(r.out().empty());
  const auto stray = r.send("target", {{"who", "gale"}});
  auto o = r.out();
  REQUIRE(o.size() == 1);
  REQUIRE(o[0]["reply_to"] == stray);
  REQUIRE(o[0]["data"]["code"] == "refused:not_allowed");
  REQUIRE(r.to_app.empty());

  LinkRig q;
  q.t.connect();
  auto h = q.hello_data();
  h["capabilities"]["target_query"] = true;
  q.send("hello_ULANA", h);
  q.out();
  const auto id = q.link.ask_target();
  REQUIRE(id);
  o = q.out();
  REQUIRE(o.size() == 1);
  REQUIRE(o[0]["type"] == "get_target");
  REQUIRE(o[0]["id"] == *id);
  // The game's answer replies to it, once.
  auto answer = [&] {
    q.t.deliver(msg("target", {{"who", "gale"}}, std::format("s1_{:06}", ++q.seq), "s1", *id));
  };
  answer();
  REQUIRE(q.to_app.size() == 1);
  REQUIRE(q.to_app[0].first == "target");
  REQUIRE(q.to_app[0].second["who"] == "gale");
  answer();
  REQUIRE(q.to_app.size() == 1);
  REQUIRE(q.out().back()["data"]["code"] == "refused:not_allowed");
  // A get_target of the engine is awaited the same way.
  q.link.from_engine(engine::GameCommand{"get_target", "{}"});
  o = q.out();
  REQUIRE(o.size() == 1);
  q.t.deliver(msg("target", {{"who", "karlach"}}, std::format("s1_{:06}", ++q.seq), "s1", o[0]["id"].get<std::string>()));
  REQUIRE(q.to_app.size() == 2);
}
