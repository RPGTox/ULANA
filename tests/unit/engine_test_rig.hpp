// Test rig for conversation scenarios: the real Conversation logic on a manual engine with FakeLlm,
// the shipped prompt parts of a game, a fake filesystem for lists and memories, and a voice sink
// that plays lines at once (or holds them until the test plays them).
#pragma once

#include <string>
#include <vector>

#include "core/characters/character_list.hpp"
#include "core/characters/lore.hpp"
#include "core/engine/conversation.hpp"
#include "core/engine/fake_sinks.hpp"
#include "core/llm/fake_llm.hpp"
#include "prompt_test_support.hpp"

namespace ulana::test {

class AutoVoice final : public engine::IVoiceSink {
 public:
  explicit AutoVoice(engine::Engine& e) : e_(e) {}
  void speak(const engine::SpeakLine& l) override {
    spoken.push_back(l);
    if (autoplay) play(l.line_id);
  }
  void stop(std::optional<std::string> who) override { stops.push_back(who.value_or("*")); }
  // Plays one line: started, then finished.
  void play(std::uint64_t id) {
    e_.post({"", engine::LineEventIn{id, engine::LineEventIn::Kind::Started, 1.0}});
    e_.post({"", engine::LineEventIn{id, engine::LineEventIn::Kind::Finished, 1.0}});
  }
  void play_all() {
    for (; played_ < spoken.size(); ++played_) play(spoken[played_].line_id);
  }
  std::vector<std::string> texts() const {
    std::vector<std::string> out;
    for (const auto& l : spoken) out.push_back(l.text);
    return out;
  }

  bool autoplay = true;
  std::vector<engine::SpeakLine> spoken;
  std::vector<std::string> stops;

 private:
  engine::Engine& e_;
  std::size_t played_ = 0;
};

struct ConversationRig {
  ShippedParts sp{"skyrim_se"};
  FakeClock clock;
  engine::Engine engine{clock, engine::Engine::Threading::Manual};
  llm::FakeLlm llm;
  prompts::TokenCounter tokens;
  GameProfile profile;
  memory::MemoryStore memory{sp.fs, clock, P("D:/r/user/games/skyrim_se/worlds/default")};
  memory::Summarizer summarizer{llm, *sp.parts, tokens};
  characters::CharacterList characters{sp.fs, IdRule{}};
  characters::Lore lore{sp.fs};
  AutoVoice voice{engine};
  engine::RecordingOverlaySink overlay;
  engine::RecordingGameSink game;
  engine::RecordingMic mic;
  engine::ConversationSettings st;
  std::vector<engine::Ack> acks;
  std::unique_ptr<engine::Conversation> conv;
  std::vector<engine::Action> actions;        // use_actions(): what the conversation can do
  bool hold_jobs = false;                     // background jobs wait for run_jobs()
  std::vector<std::function<void()>> jobs;

  ConversationRig() {
    profile.id = "skyrim_se";
    profile.game_name = "Skyrim";
    sp.fs.seed(P("D:/r/games/skyrim_se/characters.csv"),
               "name,unique_id,race,gender,bio\n"
               "Lydia,a2c94,Nord,female,Lydia is the housecarl of {name}'s Thane.\n"
               "Dragonborn,,Nord,male,The Dragonborn is a traveller.\n");
    characters.set_sources({P("D:/r/games/skyrim_se/characters.csv"), {P("D:/r/user/games/skyrim_se/character_overrides")}},
                           IdRule{});
    st.common = {{"game", "skyrim_se"}, {"game_name", "Skyrim"}, {"language", "English"}};
    st.retries = 0;
    st.retry_wait = std::chrono::milliseconds(0);
    st.summary.retry_wait = std::chrono::milliseconds(0);
    st.player_name = "Dragonborn";
    make_conversation();
    engine.set_ack_handler([this](const engine::Ack& a) { acks.push_back(a); });
  }
  // ULANA starts again on the same files (a crash: the old conversation is never ended).
  void restart() {
    engine.set_logic(nullptr);
    conv.reset();
    make_conversation();
    engine.run_until_idle();
  }
  // Actions as loaded from files: each prompt becomes its part's default (load_game_actions).
  void use_actions(std::vector<engine::Action> a) {
    actions = std::move(a);
    std::map<std::string, std::string> defaults;
    for (const auto& x : actions) defaults["action_" + x.identifier] = x.prompt;
    sp.parts->set_runtime_defaults(std::move(defaults));
  }
  void run_jobs() {
    auto j = std::move(jobs);
    jobs.clear();
    for (auto& f : j) f();
    engine.run_until_idle();
  }
  void make_conversation() {
    engine::ConversationDeps d{engine, llm, *sp.parts, tokens, profile, memory, summarizer, voice, overlay};
    d.characters = &characters;
    d.lore = &lore;
    d.game = &game;
    d.mic = &mic;
    d.settings = [this] { return st; };
    d.actions = &actions;
    d.background = [this](std::function<void()> job) {
      if (hold_jobs) jobs.push_back(std::move(job));
      else job();
    };
    conv = std::make_unique<engine::Conversation>(std::move(d));
    engine.set_logic(conv.get());
  }
  ~ConversationRig() { engine.set_logic(nullptr); }

  static engine::CharacterFacts npc(std::string name, std::string race = "Nord", std::string gender = "female") {
    engine::CharacterFacts f;
    f.name = std::move(name);
    f.race = std::move(race);
    f.gender = std::move(gender);
    return f;
  }
  void post(engine::RequestBody b, std::string id = "") {
    engine.post({std::move(id), std::move(b)});
    engine.run_until_idle();
  }
  void start(std::vector<engine::CharacterFacts> who = {npc("Lydia")}, std::string reason = "") {
    post(engine::StartConversation{std::move(who), std::move(reason)});
  }
  void say(std::string text) { post(engine::PlayerLine{std::move(text), false}); }
  void end(std::string reason = "") { post(engine::EndConversation{std::move(reason)}); }

  engine::Conversation::Phase phase() const { return conv->phase(); }
  // The last reply request's messages.
  std::vector<llm::Message> last_prompt() const {
    const auto reqs = llm.requests();
    for (auto it = reqs.rbegin(); it != reqs.rend(); ++it)
      if (it->tag == "reply") return it->messages;
    return {};
  }
};

}  // namespace ulana::test
