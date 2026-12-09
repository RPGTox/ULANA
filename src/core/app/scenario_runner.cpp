#include "core/app/scenario_runner.hpp"

#include <algorithm>
#include <format>
#include <map>
#include <memory>

#include <nlohmann/json.hpp>

#include "core/app/app_engine.hpp"
#include "core/characters/character_list.hpp"
#include "core/characters/lore.hpp"
#include "core/config/catalog.hpp"
#include "core/config/settings_store.hpp"
#include "core/engine/conversation.hpp"
#include "core/log/log.hpp"
#include "core/memory/file_name_rule.hpp"
#include "core/memory/memory_store.hpp"
#include "core/memory/summarizer.hpp"
#include "core/text.hpp"
#include "core/games/profile_paths.hpp"

namespace ulana {

namespace {
using json = nlohmann::json;
using Phase = engine::Conversation::Phase;

bool contains_ci(std::string_view hay, std::string_view needle) {
  return ascii_lower(hay).find(ascii_lower(needle)) != std::string::npos;
}

std::vector<std::string> strings_of(const json& v) {
  std::vector<std::string> out;
  if (v.is_string()) out.push_back(v.get<std::string>());
  if (v.is_array())
    for (const auto& x : v)
      if (x.is_string()) out.push_back(x.get<std::string>());
  return out;
}

void remove_tree(IFileSystem& fs, const std::filesystem::path& dir) {
  if (auto entries = fs.list(dir)) {
    for (const auto& e : *entries) {
      if (e.is_directory) remove_tree(fs, e.path);
      else (void)fs.remove(e.path, "scenario");
    }
  }
  (void)fs.remove(dir, "scenario");
}

bool apply_setting(SettingsStore& g, const std::string& id, const json& v, std::string* err) {
  const SettingDefinition* d = g.catalog().find(id);
  if (!d) {
    *err = "unknown setting " + id;
    return false;
  }
  SettingValue val;
  if (v.is_boolean()) val = v.get<bool>();
  else if (v.is_number() && d->type == SettingType::Float) val = v.get<double>();
  else if (v.is_number_integer()) val = v.get<std::int64_t>();
  else if (v.is_number()) val = v.get<double>();
  else if (v.is_string()) val = v.get<std::string>();
  else val = v.dump();
  return g.set(id, val, err);
}

// Records every request sent to the model (prompts/NNN.txt, prompt checks).
class RecordingLlm final : public llm::ILlmClient {
 public:
  RecordingLlm(llm::ILlmClient& inner, std::function<void(const llm::Request&)> rec) : inner_(inner), rec_(std::move(rec)) {}
  void stream(llm::Request r, std::function<void(const llm::Event&)> cb, CancelToken cancel) override {
    rec_(r);
    inner_.stream(std::move(r), std::move(cb), std::move(cancel));
  }
  Expected<std::string, llm::Error> complete(llm::Request r, CancelToken cancel) override {
    rec_(r);
    return inner_.complete(std::move(r), std::move(cancel));
  }
  Expected<llm::ServerInfo, llm::Error> test(const llm::Connection& c) override { return inner_.test(c); }
  std::optional<int> count_tokens(const llm::Connection& c, const std::string& t) override { return inner_.count_tokens(c, t); }

 private:
  llm::ILlmClient& inner_;
  std::function<void(const llm::Request&)> rec_;
};

class VoiceRec final : public engine::IVoiceSink {
 public:
  std::function<void(const engine::SpeakLine&)> on_speak;
  void speak(const engine::SpeakLine& l) override { on_speak(l); }
  void stop(std::optional<std::string>) override {}
};
class OverlayRec final : public engine::IOverlaySink {
 public:
  std::function<void(const std::string&)> line;
  void subtitle(const std::string&, const std::string&) override {}
  void clear_subtitle() override {}
  void status(const engine::StatusInfo& s) override {
    if (!s.text.empty()) line("_status: " + s.text + "_");
  }
  void history(const engine::HistoryEntry& e) override {
    switch (e.kind) {
      case engine::HistoryEntry::Kind::Event: line("_event: " + e.text + "_"); break;
      case engine::HistoryEntry::Kind::Narration: line("**" + e.speaker + "**: (" + e.text + ")"); break;
      case engine::HistoryEntry::Kind::System: line("**" + e.speaker + "** (not in history): " + e.text); break;
      default: line("**" + e.speaker + "**: " + e.text); break;
    }
  }
  void history_clear() override {}
  void notify(Severity s, const std::string& text) override {
    line(std::string(s == Severity::error ? "ERROR" : s == Severity::warning ? "WARNING" : "notice") + ": " + text);
  }
};
class GameRec final : public engine::IGameSink {
 public:
  std::function<void(const std::string&)> line;
  std::function<void(const engine::GameCommand&)> on_command;
  void send(const engine::GameCommand& c) override {
    line("`game: " + c.type + " " + c.json + "`");
    if (on_command) on_command(c);
  }
};

struct Spoken {
  int step = 0;
  std::string speaker, text, player;
};
struct SentAction {
  int step = 0;
  std::string action, actor;
};
struct PromptRec {
  int step = 0;
  std::string text;
};

// One run: its engine stack and what happened.
struct Run {
  std::vector<Spoken> spoken;
  std::vector<PromptRec> prompts;
  std::vector<std::pair<std::string, std::string>> failures;  // implicit checks (waits, bad steps)
  std::string transcript;
  bool ended = false;
  std::map<std::string, std::vector<std::string>> memories;  // memory_of checks, read at the end
  std::map<std::string, std::string> records;                // record_of checks: every saved line, one per row
  std::vector<SentAction> actions;                           // action commands sent to the game
  std::vector<int> wait_steps;
  int last_step = 0;
};

struct Stack {
  Stack(ScenarioContext& ctx, const GameProfile& profile, const std::filesystem::path& world_dir, double token_ratio,
        llm::ILlmClient& llm)
      : parts(ctx.fs, prompts::PromptParts::Folders{ctx.root.profiles_dir() / "generic" / "prompts",
                                                    profile_dir(ctx.fs, ctx.root, profile.id) / "prompts",
                                                    ctx.root.user_game_dir(profile.id) / "prompts"}),
        characters(ctx.fs, profile.id_rule),
        lore(ctx.fs),
        tokens(token_ratio),
        memory(ctx.fs, ctx.clock, world_dir),
        summarizer(llm, parts, tokens),
        engine(ctx.clock, engine::Engine::Threading::Manual) {
    characters.set_sources({profile_dir(ctx.fs, ctx.root, profile.id) / "characters.csv",
                            {profile_dir(ctx.fs, ctx.root, profile.id) / "character_overrides",
                             ctx.root.user_game_dir(profile.id) / "character_overrides"}},
                           profile.id_rule);
    lore.set_sources({profile_dir(ctx.fs, ctx.root, profile.id) / "lore.txt", ctx.root.user_game_dir(profile.id) / "lore.txt",
                      {ctx.root.user_game_dir(profile.id) / "lore.d"}});
    actions = load_game_actions(ctx.fs, ctx.root, profile.id, parts);
  }
  ~Stack() {
    engine.set_logic(nullptr);
    conv.reset();
  }
  prompts::PromptParts parts;
  characters::CharacterList characters;
  characters::Lore lore;
  prompts::TokenCounter tokens;
  memory::MemoryStore memory;
  memory::Summarizer summarizer;
  engine::Engine engine;
  VoiceRec voice;
  OverlayRec overlay;
  GameRec game;
  engine::ConversationSettings settings;
  std::vector<engine::Action> actions;
  std::unique_ptr<engine::Conversation> conv;
};

std::string stamp(const LocalTime& t) {
  return std::format("{:04}{:02}{:02}_{:02}{:02}{:02}", t.year, t.month, t.day, t.hour, t.minute, t.second);
}

class ScenarioRun {
 public:
  ScenarioRun(ScenarioContext& ctx, const json& sc, const GameProfile& profile, SettingsStore& game,
              const std::filesystem::path& world_dir)
      : ctx_(ctx), sc_(sc), profile_(profile), game_(game), world_dir_(world_dir),
        llm_(ctx.llm, [this](const llm::Request& r) { record_prompt(r); }) {
    if (sc.contains("characters"))
      for (const auto& c : sc["characters"]) {
        engine::CharacterFacts f;
        f.name = c.value("name", "");
        f.unique_id = c.value("unique_id", "");
        f.race = c.value("race", "");
        f.gender = c.value("gender", "");
        f.is_player = c.value("is_player", false);
        if (!f.name.empty()) characters_.push_back(f);
      }
  }

  Run run() {
    t0_ = ctx_.clock.now();
    build();
    int index = 0;
    for (const auto& step : sc_["steps"]) {
      ++index;
      step_ = index;
      run_.last_step = index;
      line("### Step " + std::to_string(index) + ": `" + step.dump() + "`");
      do_step(step);
    }
    run_.ended = stack_->conv->phase() == Phase::Idle;
    // Memories for the checks, after any summary finished.
    if (sc_.contains("checks")) {
      for (const auto& c : sc_["checks"]) {
        if (c.contains("memory_of")) {
          const std::string who = c["memory_of"].get<std::string>();
          run_.memories[who] = stack_->memory.entries(who);
        } else if (c.contains("record_of")) {
          const std::string who = c["record_of"].get<std::string>();
          std::string all;
          for (const auto& rec : stack_->memory.records(who))
            for (const auto& l : rec.lines) all += l.speaker + ": " + l.text + "\n";
          run_.records[who] = all;
        }
      }
    }
    stack_.reset();
    return std::move(run_);
  }

  const std::vector<std::pair<int, std::string>>& prompt_texts() const { return prompt_texts_; }

 private:
  void line(const std::string& text) {
    const double t = std::chrono::duration<double>(ctx_.clock.now() - t0_).count();
    run_.transcript += std::format("- [{:6.1f} s] {}\n", t, text);
  }

  void record_prompt(const llm::Request& r) {
    std::string text = "# " + r.tag + " (step " + std::to_string(step_) + ")\n";
    for (const auto& m : r.messages) text += std::string("\n## ") + llm::role_name(m.role) + "\n" + m.content + "\n";
    if (r.tag == "reply") run_.prompts.push_back({step_, text});
    prompt_texts_.push_back({step_, text});
  }

  void build() {
    stack_ = std::make_unique<Stack>(ctx_, profile_, world_dir_, game_.get_float("token_chars_ratio"), llm_);
    Stack& s = *stack_;
    s.settings = conversation_settings(game_, profile_, ctx_.secrets);
    s.voice.on_speak = [this, &s](const engine::SpeakLine& l) {
      // System lines (error, goodbye) are not answers: checks never count them.
      if (!l.system) run_.spoken.push_back({step_, l.speaker.name, l.text, s.conv ? s.conv->player_name() : ""});
      // No audio: the line is heard at once.
      s.engine.post({"", engine::LineEventIn{l.line_id, engine::LineEventIn::Kind::Started, 0}});
      s.engine.post({"", engine::LineEventIn{l.line_id, engine::LineEventIn::Kind::Finished, 0}});
    };
    s.overlay.line = [this](const std::string& t) { line(t); };
    s.game.line = [this](const std::string& t) { line(t); };
    s.game.on_command = [this](const engine::GameCommand& c) {
      if (c.type != "action") return;
      auto j = json::parse(c.json, nullptr, false);
      if (j.is_object()) run_.actions.push_back({step_, j.value("action", ""), j.value("actor", "")});
    };
    engine::ConversationDeps d{s.engine, llm_, s.parts, s.tokens, profile_, s.memory, s.summarizer, s.voice, s.overlay};
    d.characters = &s.characters;
    d.lore = &s.lore;
    d.game = &s.game;
    Stack* raw = &s;
    d.settings = [raw] { return raw->settings; };
    d.actions = &s.actions;
    s.conv = std::make_unique<engine::Conversation>(std::move(d));
    s.engine.set_logic(s.conv.get());
    s.engine.set_ack_handler([this](const engine::Ack& a) {
      if (!a.done) line("ignored: " + a.why);
    });
  }

  engine::CharacterFacts facts_of(const std::string& name) const {
    for (const auto& c : characters_)
      if (fold_name(c.name) == fold_name(name)) return c;
    engine::CharacterFacts f;
    f.name = name;
    return f;
  }

  void post(engine::RequestBody b) {
    stack_->engine.post({"s" + std::to_string(step_), std::move(b)});
    stack_->engine.run_until_idle();
  }

  bool wait_for(const std::string& what, double timeout_s) {
    auto& c = *stack_->conv;
    auto done = [&] {
      if (what == "player_turn") return c.phase() == Phase::PlayerTurn;
      if (what == "idle") return c.phase() == Phase::Idle && !c.summarizing();
      if (what == "summary_done") return !c.summarizing();
      if (what == "never") return false;
      return true;
    };
    const auto end = ctx_.clock.now() + std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::duration<double>(timeout_s));
    for (;;) {
      stack_->engine.run_until_idle();
      if (done()) return true;
      if (ctx_.clock.now() >= end) return false;
      if (ctx_.idle) ctx_.idle();
    }
  }

  void do_step(const json& st) {
    auto& s = *stack_;
    const std::string reason = st.value("reason", "");
    if (st.contains("start")) {
      std::vector<engine::CharacterFacts> who;
      for (const auto& n : strings_of(st["start"])) who.push_back(facts_of(n));
      for (const auto& c : characters_)
        if (c.is_player) who.push_back(c);
      post(engine::StartConversation{std::move(who), reason});
    } else if (st.contains("say")) {
      post(engine::PlayerLine{st["say"].get<std::string>(), false});
    } else if (st.contains("wait")) {
      run_.wait_steps.push_back(step_);
      const std::string what = st["wait"].get<std::string>();
      const double timeout = st.value("timeout_s", 60.0);
      if (!wait_for(what, timeout)) {
        line("**wait for " + what + " timed out**");
        run_.failures.push_back({"step " + std::to_string(step_) + " wait " + what, "timed out after " + std::format("{:.0f}", timeout) + " s"});
      }
    } else if (st.contains("pause")) {
      // Time passes (the switch debounce); the engine keeps working meanwhile.
      wait_for("never", st["pause"].get<double>());
    } else if (st.contains("event")) {
      post(engine::GameEvent{st["event"].get<std::string>()});
    } else if (st.contains("react")) {
      post(engine::NpcReaction{st["react"].get<std::string>(), st.value("interrupt", false)});
    } else if (st.contains("interrupt_speech")) {
      post(engine::InterruptSpeech{st["interrupt_speech"].get<std::string>()});
    } else if (st.contains("remove")) {
      post(engine::RemoveCharacter{st["remove"].get<std::string>(), reason, st.value("uppercase", false)});
    } else if (st.contains("add")) {
      const auto& a = st["add"];
      post(engine::AddCharacter{facts_of(a.is_string() ? a.get<std::string>() : a.value("name", "")), reason});
    } else if (st.contains("end")) {
      post(engine::EndConversation{st["end"].is_string() ? st["end"].get<std::string>() : reason});
    } else if (st.contains("vanilla")) {
      const auto& v = st["vanilla"];
      post(engine::VanillaLine{v.value("speaker", ""), v.value("text", ""), v.value("listener", "")});
    } else if (st.contains("remember")) {
      const auto& r = st["remember"];
      post(engine::RememberEvent{strings_of(r.value("names", json::array())), r.value("text", ""), r.value("uppercase", false)});
    } else if (st.contains("switch")) {
      const auto& w = st["switch"];
      engine::PlayerChanged pc;
      pc.new_player = facts_of(w.value("to", ""));
      pc.new_player.is_player = true;
      if (w.contains("near")) pc.is_near = w["near"].get<bool>();
      post(pc);
    } else if (st.contains("save")) {
      post(engine::GameSaved{st["save"].get<std::string>()});
    } else if (st.contains("reload")) {
      post(engine::GameSession{"session_" + std::to_string(step_), false});
    } else if (st.contains("crash")) {
      // A crash: everything stops without an end, then ULANA starts again.
      line("_crash: the engine stops without ending the conversation_");
      stack_.reset();
      build();
    } else if (st.contains("context")) {
      // {"context": {"character": "Mara" (or "" for the world), "blocks": [{key, text, priority, ttl}]}}
      const auto& c = st["context"];
      engine::ContextUpdate u;
      u.character = c.value("character", "");
      if (c.contains("blocks") && c["blocks"].is_array())
        for (const auto& b : c["blocks"]) {
          engine::ContextBlock cb;
          cb.key = b.value("key", "");
          cb.text = b.value("text", "");
          cb.priority = b.value("priority", 50);
          cb.ttl = b.value("ttl", "conversation") == "line" ? engine::ContextBlock::Ttl::Line : engine::ContextBlock::Ttl::Conversation;
          u.blocks.push_back(std::move(cb));
        }
      post(u);
    } else if (st.contains("setting")) {
      std::string err;
      for (const auto& [id, v] : st["setting"].items())
        if (!apply_setting(game_, id, v, &err)) run_.failures.push_back({"step " + std::to_string(step_) + " setting", err});
      s.settings = conversation_settings(game_, profile_, ctx_.secrets);
    } else {
      run_.failures.push_back({"step " + std::to_string(step_), "unknown step " + st.dump()});
    }
  }

  ScenarioContext& ctx_;
  const json& sc_;
  const GameProfile& profile_;
  SettingsStore& game_;
  std::filesystem::path world_dir_;
  RecordingLlm llm_;
  std::vector<engine::CharacterFacts> characters_;
  std::unique_ptr<Stack> stack_;
  Run run_;
  int step_ = 0;
  SteadyTime t0_{};
  std::vector<std::pair<int, std::string>> prompt_texts_;
};

// ---- checks --------------------------------------------------------------------------------------

struct Window {
  int from = 1, to = 1 << 30;
};
Window window_of(const json& check, const Run& r) {
  Window w;
  if (!check.contains("after_step")) return w;
  // From step N (a fast model answers within the step) to the first wait after it.
  const int n = check["after_step"].get<int>();
  w.from = n;
  w.to = r.last_step;
  for (const int s : r.wait_steps)
    if (s > n) {
      w.to = s;
      break;
    }
  return w;
}

// "" = pass, else why it failed.
std::string evaluate(const json& c, const Run& r) {
  const Window w = window_of(c, r);
  auto in = [&](int step) { return step >= w.from && step <= w.to; };
  if (c.contains("never_spoken_by")) {
    const std::string who = c["never_spoken_by"].get<std::string>();
    for (const auto& s : r.spoken) {
      if (!in(s.step)) continue;
      const std::string& bad = who == "current_player" ? s.player : who;
      if (fold_name(s.speaker) == fold_name(bad)) return "step " + std::to_string(s.step) + ": " + s.speaker + " said \"" + s.text + "\"";
    }
    return "";
  }
  if (c.contains("speakers_only")) {
    const auto ok = strings_of(c["speakers_only"]);
    for (const auto& s : r.spoken) {
      if (!in(s.step)) continue;
      if (std::none_of(ok.begin(), ok.end(), [&](const std::string& n) { return fold_name(n) == fold_name(s.speaker); }))
        return "step " + std::to_string(s.step) + ": " + s.speaker + " spoke";
    }
    return "";
  }
  if (c.contains("reply_mentions")) {
    const auto words = strings_of(c["reply_mentions"]);
    for (const auto& s : r.spoken)
      if (in(s.step))
        for (const auto& wd : words)
          if (contains_ci(s.text, wd)) return "";
    return "no line mentions it";
  }
  if (c.contains("spoken_max")) {
    const int n = c["spoken_max"].get<int>();
    const auto count = std::count_if(r.spoken.begin(), r.spoken.end(), [&](const Spoken& s) { return in(s.step); });
    return count <= n ? "" : std::to_string(count) + " lines spoken";
  }
  if (c.contains("spoken_min")) {
    const int n = c["spoken_min"].get<int>();
    const auto count = std::count_if(r.spoken.begin(), r.spoken.end(), [&](const Spoken& s) { return in(s.step); });
    return count >= n ? "" : std::to_string(count) + " lines spoken";
  }
  if (c.contains("prompt_has") || c.contains("prompt_has_no")) {
    const bool want = c.contains("prompt_has");
    const auto texts = strings_of(want ? c["prompt_has"] : c["prompt_has_no"]);
    for (const auto& t : texts) {
      bool found = false;
      for (const auto& p : r.prompts)
        if (in(p.step) && p.text.find(t) != std::string::npos) found = true;
      if (want && !found) return "\"" + t + "\" in no prompt";
      if (!want && found) return "\"" + t + "\" found in a prompt";
    }
    return "";
  }
  if (c.contains("memory_of")) {
    const std::string who = c["memory_of"].get<std::string>();
    const auto it = r.memories.find(who);
    std::string all;
    if (it != r.memories.end())
      for (const auto& e : it->second) all += e + "\n";
    if (c.contains("contains"))
      for (const auto& t : strings_of(c["contains"]))
        if (!contains_ci(all, t)) return who + "'s memory does not contain \"" + t + "\"";
    if (c.value("not_empty", false) && trim(all).empty()) return who + "'s memory is empty";
    return "";
  }
  if (c.contains("action_sent")) {
    // An action command for the game (built-ins are handled by ULANA and never sent).
    const std::string action = c["action_sent"].get<std::string>();
    const std::string by = c.value("by", "");
    for (const auto& a : r.actions)
      if (in(a.step) && a.action == action && (by.empty() || a.actor == by)) return "";
    return "no " + action + " action" + (by.empty() ? std::string() : " by " + by);
  }
  if (c.contains("record_of")) {
    // What reached the records (trimming / recovery): the player's lines are known in advance.
    const std::string who = c["record_of"].get<std::string>();
    const auto it = r.records.find(who);
    const std::string all = it == r.records.end() ? std::string() : it->second;
    if (c.contains("has"))
      for (const auto& t : strings_of(c["has"]))
        if (!contains_ci(all, t)) return who + "'s records do not contain \"" + t + "\"";
    if (c.contains("has_no"))
      for (const auto& t : strings_of(c["has_no"]))
        if (contains_ci(all, t)) return who + "'s records contain \"" + t + "\"";
    if (c.contains("empty") && c["empty"].get<bool>() != trim(all).empty())
      return who + (trim(all).empty() ? " has no record" : " has a record");
    return "";
  }
  if (c.contains("conversation_ended")) {
    return r.ended == c["conversation_ended"].get<bool>() ? "" : (r.ended ? "the conversation ended" : "the conversation is still running");
  }
  return "unknown check";
}
}  // namespace

ScenarioResult run_scenario(ScenarioContext& ctx, const std::filesystem::path& file, const ScenarioOptions& options) {
  ScenarioResult res;
  auto print = [&](const std::string& s) {
    log::info("scenario", "{}", s);
    if (ctx.print) ctx.print(s);
  };
  // Exit code 2: the reason also goes to user/scenarios/last_error.txt (the console may be missing).
  const auto error_file = ctx.root.user_root() / "scenarios" / "last_error.txt";
  (void)ctx.fs.create_directories(error_file.parent_path(), "scenario");
  (void)ctx.fs.write_atomic(error_file, "", "scenario");
  auto fail = [&](std::string why) {
    res.error = std::move(why);
    print("ERROR: " + res.error);
    (void)ctx.fs.write_atomic(error_file, res.error + '\n', "scenario");
    return res;
  };
  auto text = ctx.fs.read_text(file);
  if (!text) return fail("cannot read " + to_utf8(file));
  const json sc = json::parse(*text, nullptr, false, true);  // comments allowed
  if (!sc.is_object() || !sc.contains("steps") || !sc["steps"].is_array()) return fail("bad scenario file (needs \"steps\")");
  const std::string name = sc.value("name", to_utf8(file.stem()));
  const std::string game_id = sc.value("game", "generic");
  GameProfile profile;
  profile.id = game_id;
  profile.display_name = game_id;
  if (ctx.profiles)
    if (const GameProfile* p = ctx.profiles->find(game_id)) profile = *p;

  SettingsStore game(ctx.fs, ctx.clock, ulana_catalog(), Scope::Game, ctx.root.user_game_dir(game_id) / "config.ini",
                     "ULANA settings for " + game_id + ".");
  game.load(profile.default_settings);
  if (sc.contains("settings")) {
    for (const auto& [id, v] : sc["settings"].items()) {
      std::string err;
      if (!apply_setting(game, id, v, &err)) return fail("setting " + id + ": " + err);
    }
  }
  if (game.get_string("llm_url").empty()) return fail("no LLM server set (LLM tab)");
  {
    // The model must answer before anything runs: a scenario without one only tests error lines.
    const auto conn = llm::connection_from_settings(game, ctx.secrets, false);
    print("Checking the LLM server at " + conn.base_url + " ...");
    if (auto info = ctx.llm.test(conn); !info)
      return fail("the LLM server at " + conn.base_url + " does not answer (" + info.error().detail +
                  "). Start it (KoboldCpp, llama.cpp, LM Studio...) and check the " + game_id + " LLM tab.");
  }
  // Separate world folder: scenarios never touch real memories.
  const std::string world = sc.value("world", "scenario");
  const auto world_dir = ctx.root.user_game_dir(game_id) / "worlds" / path_from_utf8(memory::safe_file_name(world));

  std::string folder = stamp(ctx.clock.local_now());
  if (!options.model_tag.empty()) folder += "_" + memory::safe_file_name(options.model_tag);
  res.out_dir = ctx.root.user_root() / "scenarios" / path_from_utf8(memory::safe_file_name(name)) / path_from_utf8(folder);
  (void)ctx.fs.create_directories(res.out_dir / "prompts", "scenario");
  print("Scenario \"" + name + "\" (" + game_id + ", " + std::to_string(options.runs) + " run" + (options.runs > 1 ? "s" : "") +
        ", model " + (game.get_string("llm_model").empty() ? std::string("server default") : game.get_string("llm_model")) + ")");
  if (options.voices) print("Note: --voices is not available yet; lines are spoken at once.");

  const json checks = sc.value("checks", json::array());
  std::vector<ScenarioCheckResult> results(checks.size());
  for (std::size_t i = 0; i < checks.size(); ++i) {
    results[i].name = checks[i].dump();
    results[i].llm = checks[i].value("llm", false);
  }
  std::map<std::string, ScenarioCheckResult> implicit;
  json runs_json = json::array();
  std::string transcript;
  for (int run_no = 1; run_no <= std::max(1, options.runs); ++run_no) {
    if (sc.value("fresh_world", true)) remove_tree(ctx.fs, world_dir);
    ScenarioRun sr(ctx, sc, profile, game, world_dir);
    Run r = sr.run();
    transcript += "# Run " + std::to_string(run_no) + "\n\n" + r.transcript + "\n";
    std::size_t n = 0;
    for (const auto& [step, p] : sr.prompt_texts()) {
      ++n;
      const std::string fname = (options.runs > 1 ? std::format("run{}_", run_no) : std::string()) + std::format("{:03}.txt", n);
      (void)ctx.fs.write_atomic(res.out_dir / "prompts" / fname, p, "scenario");
    }
    json rj;
    rj["run"] = run_no;
    rj["lines_spoken"] = r.spoken.size();
    rj["checks"] = json::array();
    for (std::size_t i = 0; i < checks.size(); ++i) {
      const std::string why = evaluate(checks[i], r);
      ++results[i].runs;
      if (why.empty()) ++results[i].passed;
      else results[i].details.push_back("run " + std::to_string(run_no) + ": " + why);
      rj["checks"].push_back({{"check", checks[i]}, {"pass", why.empty()}, {"why", why}});
    }
    for (const auto& [what, why] : r.failures) {
      auto& c = implicit[what];
      c.name = what;
      ++c.runs;
      c.details.push_back("run " + std::to_string(run_no) + ": " + why);
      rj["checks"].push_back({{"check", what}, {"pass", false}, {"why", why}});
    }
    runs_json.push_back(rj);
  }
  for (auto& [k, c] : implicit) results.push_back(c);

  // Verdict: deterministic checks 100 %, LLM checks >= 95 %.
  bool pass = true;
  json checks_json = json::array();
  for (const auto& c : results) {
    const double rate = c.runs ? double(c.passed) / c.runs : 0;
    const bool ok = c.llm ? rate >= 0.95 : c.passed == c.runs && c.runs > 0;
    pass = pass && ok;
    print(std::format("{} {} {} ({}/{}){}", ok ? "ok  " : "FAIL", c.llm ? "[llm]" : "[det]", c.name, c.passed, c.runs,
                      c.details.empty() ? std::string() : " - " + c.details.front()));
    checks_json.push_back({{"check", c.name}, {"llm", c.llm}, {"passed", c.passed}, {"runs", c.runs}, {"pass", ok}, {"details", c.details}});
  }
  res.checks = results;
  res.exit_code = pass ? 0 : 1;
  json out;
  out["scenario"] = name;
  out["game"] = game_id;
  out["model"] = game.get_string("llm_model");
  out["server"] = game.get_string("llm_url");
  out["model_tag"] = options.model_tag;
  out["pass"] = pass;
  out["checks"] = checks_json;
  out["runs"] = runs_json;
  (void)ctx.fs.write_atomic(res.out_dir / "results.json", out.dump(2), "scenario");
  (void)ctx.fs.write_atomic(res.out_dir / "transcript.md", transcript, "scenario");
  const std::string verdict = pass ? "PASS" : "FAIL";
  (void)ctx.fs.write_atomic(res.out_dir / "summary.txt", verdict + "\n" + to_utf8(res.out_dir) + "\n", "scenario");
  print(verdict + " - " + to_utf8(res.out_dir));
  return res;
}

}  // namespace ulana
