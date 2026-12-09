#include "fake_ulana.hpp"

#include <windows.h>

#include <chrono>
#include <cstdio>
#include <deque>
#include <mutex>
#include <set>
#include <thread>

#include "core/clock.hpp"
#include "core/protocol/file_bridge.hpp"
#include "core/protocol/game_link.hpp"
#include "core/protocol/websocket.hpp"
#include "platform/win32/win_filesystem.hpp"
#include "platform/win32/win_network.hpp"

namespace ulana::fake_game {

namespace {

// Prints every message both ways and checks the mod's against the schemas.
class PrintingTransport final : public protocol::ITransport {
 public:
  PrintingTransport(std::unique_ptr<protocol::ITransport> inner, const protocol::SchemaSet* schemas, bool verbose)
      : inner_(std::move(inner)), schemas_(schemas), verbose_(verbose) {
    inner_->on_message = [this](std::string t) {
      ++in_;
      check(t);
      if (verbose_) std::printf("<- %s\n", t.c_str());
      std::fflush(stdout);
      if (on_message) on_message(std::move(t));
    };
    inner_->on_connection = [this](bool open, std::string d) {
      std::printf("%s %s\n", open ? "connection opened:" : "connection closed:", d.c_str());
      std::fflush(stdout);
      if (on_connection) on_connection(open, std::move(d));
    };
  }
  bool start(std::string* e) override { return inner_->start(e); }
  void stop() override { inner_->stop(); }
  void send(std::string json, bool urgent) override {
    ++out_;
    if (verbose_) std::printf("-> %s\n", json.c_str());
    inner_->send(std::move(json), urgent);
  }
  void send_positions(std::string json) override { inner_->send_positions(std::move(json)); }
  void tick() override { inner_->tick(); }
  void drop_client() override { inner_->drop_client(); }
  std::string describe() const override { return inner_->describe(); }

  int in_ = 0, out_ = 0, invalid_ = 0;

 private:
  void check(const std::string& text) {
    if (!schemas_) return;
    auto e = nlohmann::json::parse(text, nullptr, false);
    std::string err = e.is_object() ? schemas_->validate_envelope(e) : "not a JSON object";
    if (err.empty()) {
      const std::string type = e.value("type", "");
      if (schemas_->has(type)) err = schemas_->validate_data(type, e.contains("data") ? e["data"] : nlohmann::json::object());
      else err = "unknown message type " + type;
    }
    if (!err.empty()) {
      ++invalid_;
      std::printf("FAIL invalid message from the mod: %s\n", err.c_str());
    } else {
      std::printf("PASS %s\n", e.value("type", "").c_str());
    }
  }
  std::unique_ptr<protocol::ITransport> inner_;
  const protocol::SchemaSet* schemas_;
  bool verbose_;
};

std::string who_of(const engine::CharacterFacts& f) { return f.unique_id.empty() ? f.name : f.unique_id; }

}  // namespace

int run_fake_ulana(const FakeUlanaOptions& o) {
  SystemClock clock;
  win32::RealFileSystem fs;
  WritePolicy pol({o.file_folder ? *o.file_folder / "ulana" : std::filesystem::temp_directory_path()}, true);
  fs.set_write_policy(pol);
  auto schemas = protocol::SchemaSet::load(fs, o.schemas);
  if (!schemas) {
    std::printf("FAIL schemas: %s\n", schemas.error().c_str());
    return 2;
  }
  std::mutex mu;
  std::deque<std::function<void()>> tasks;
  const auto post = [&](std::function<void()> f) {
    std::lock_guard lock(mu);
    tasks.push_back(std::move(f));
  };
  win32::WinNetwork net;
  std::unique_ptr<protocol::ITransport> inner;
  if (o.file_folder) inner = std::make_unique<protocol::FileBridgeTransport>(fs, clock, &net, post, *o.file_folder / "ulana");
  else inner = std::make_unique<protocol::WebSocketTransport>(net, post, o.port);
  PrintingTransport transport(std::move(inner), &*schemas, o.verbose);

  // The fake conversation.
  std::vector<std::string> participants;
  std::uint64_t line = 0;
  bool connected_once = false, goodbye = false;
  std::unique_ptr<protocol::GameLink> link;
  const auto command = [&](const char* type, nlohmann::json data) { link->from_engine(engine::GameCommand{type, data.dump()}); };
  const auto ack = [&](const std::string& id, bool done, std::string why, const char* code, std::vector<engine::AckItem> items = {}) {
    link->ack(engine::Ack{id, done, std::move(why), code, std::move(items)});
  };
  link = std::make_unique<protocol::GameLink>(protocol::GameLink::Deps{
      .clock = clock,
      .schemas = &*schemas,
      .transport = transport,
      .log = nullptr,
      .accept =
          [&](const protocol::Hello& h, std::string*, std::string*) -> std::optional<nlohmann::json> {
            connected_once = true;
            std::printf("hello from %s mod %s, session %s\n", h.game_id.c_str(), h.mod_version.c_str(), h.game_session.c_str());
            nlohmann::json w;
            w["ulana_version"] = "fake";
            w["enabled_actions"] = h.capabilities.contains("actions") ? h.capabilities["actions"] : nlohmann::json::array();
            w["tracked_events"] = nlohmann::json::object();
            w["pause_policy"] = "while_typing";
            w["block_keys"] = true;
            w["poll_ms"] = {{"active", 50}, {"idle", 500}};
            w["batch_ms"] = 100;
            w["line_limits"] = {{"max_chars", 0}};
            w["game_subtitles"] = "game_only";
            w["switch_debounce_s"] = 1.0;
            w["mod_settings"] = nlohmann::json::object();
            return w;
          },
      .to_engine =
          [&](engine::Request r) {
            if (auto* a = std::get_if<engine::AddCharacter>(&r.body)) {
              std::vector<engine::AckItem> items;
              const bool start = participants.empty();
              std::vector<std::string> added;
              for (const auto& c : a->characters) {
                const bool dup = std::find(participants.begin(), participants.end(), c.name) != participants.end();
                items.push_back({who_of(c), dup ? engine::codes::kNamePresent : engine::codes::kDone,
                                 dup ? "A character named " + c.name + " is already here." : ""});
                if (!dup) {
                  participants.push_back(c.name);
                  added.push_back(who_of(c));
                }
              }
              // The real ULANA's order: the conversation's messages first, then the request's result.
              if (start && !added.empty()) command("conversation_started", {{"participants", participants}, {"reason", a->reason}});
              for (const auto& w : added) command("character_added", {{"who", w}, {"reason", a->reason}});
              ack(r.id, !added.empty(), added.empty() ? "Nobody joined." : "", added.empty() ? engine::codes::kNamePresent : engine::codes::kDone,
                  items);
              if (!added.empty()) command("npc_line", {{"line_id", ++line}, {"speaker", added.front()}, {"text", "Well met. What brings you here?"},
                                                      {"duration_s", 2.0}, {"system", false}});
            } else if (auto* rm = std::get_if<engine::RemoveCharacter>(&r.body)) {
              std::vector<engine::AckItem> items;
              bool any = false;
              for (const auto& w : rm->who) {
                auto it = std::find(participants.begin(), participants.end(), w);
                const bool in = it != participants.end();
                items.push_back({w, in ? engine::codes::kDone : engine::codes::kNotIn, in ? "" : w + " is not in the conversation."});
                if (in) {
                  participants.erase(it);
                  any = true;
                  command("character_removed", {{"who", w}, {"reason", rm->reason}});
                }
              }
              ack(r.id, any, any ? "" : "Nobody left.", any ? engine::codes::kDone : engine::codes::kNotIn, items);
              if (any && participants.empty()) command("conversation_ended", {{"participants", nlohmann::json::array()}, {"reason", rm->reason}});
            } else if (auto* e = std::get_if<engine::EndConversation>(&r.body)) {
              if (participants.empty()) {
                ack(r.id, false, "No conversation is running.", engine::codes::kNoConversation);
              } else {
                ack(r.id, true, "", engine::codes::kDone);
                command("conversation_ended", {{"participants", participants}, {"reason", e->reason}});
                participants.clear();
              }
            } else {
              ack(r.id, true, "", engine::codes::kDone);
            }
          },
      .to_app = [&](const std::string& type, const nlohmann::json&) { (void)type; },
      .lost =
          [&](const std::string& reason, bool bye) {
            std::printf("%s %s\n", bye ? "goodbye:" : "game lost:", reason.c_str());
            participants.clear();
            if (bye) goodbye = true;
          },
      .notify = [&](Severity, std::string t) { std::printf("note: %s\n", t.c_str()); },
  });
  std::string err;
  if (!transport.start(&err)) {
    std::printf("FAIL cannot listen: %s\n", err.c_str());
    return 2;
  }
  std::printf("fake ULANA listening: %s\n", transport.describe().c_str());
  std::fflush(stdout);
  const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(o.seconds > 0 ? o.seconds : 24 * 3600);
  bool paused = false;
  while (std::chrono::steady_clock::now() < end && !(o.until_goodbye && goodbye)) {
    if (o.pause && !paused && link->connected()) {
      link->send("pause", {{"on", true}, {"reason", "typing"}}, {}, true);
      link->send("block_keys", {{"on", true}, {"reason", "typing"}, {"except", nlohmann::json::array()}}, {}, true);
      paused = true;
      std::printf("paused the game and blocked its keys\n");
    }
    std::deque<std::function<void()>> run;
    {
      std::lock_guard lock(mu);
      run.swap(tasks);
    }
    for (auto& f : run) f();
    link->tick();
    std::fflush(stdout);
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }
  transport.stop();
  std::printf("summary: %d messages from the mod (%d invalid), %d to the mod\n", transport.in_, transport.invalid_, transport.out_);
  const bool ok = connected_once && transport.invalid_ == 0;
  std::printf("%s\n", ok ? "PASS fake ULANA run" : (connected_once ? "FAIL invalid messages" : "FAIL no mod connected"));
  return ok ? 0 : 1;
}

}  // namespace ulana::fake_game
