#include "core/engine/conversation.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <format>

#include <nlohmann/json.hpp>

#include "core/characters/matcher.hpp"
#include "core/engine/participants.hpp"
#include "core/engine/switch_policy.hpp"
#include "core/llm/line_guard.hpp"
#include "core/memory/trust.hpp"
#include "core/memory/remember_queue.hpp"
#include "core/log/log.hpp"
#include "core/memory/file_name_rule.hpp"
#include "core/text.hpp"

namespace ulana::engine {

namespace {
template <class... Ts>
struct Overloaded : Ts... {
  using Ts::operator()...;
};
template <class... Ts>
Overloaded(Ts...) -> Overloaded<Ts...>;

constexpr std::size_t kSnapshotHistory = 50;

llm::Message::Role role_of(const std::string& r) {
  if (r == "system") return llm::Message::Role::System;
  if (r == "assistant") return llm::Message::Role::Assistant;
  return llm::Message::Role::User;
}

// Conversation ids: time plus a sequence (two conversations within one millisecond stay apart; a
// record with the same id replaces the earlier copy).
std::string now_id() {
  static std::atomic<unsigned> seq{0};
  const auto t = std::chrono::system_clock::now().time_since_epoch();
  return std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(t).count()) + "-" + std::to_string(++seq);
}
}  // namespace

const char* phase_name(Conversation::Phase p) {
  switch (p) {
    case Conversation::Phase::Idle: return "idle";
    case Conversation::Phase::NpcTurn: return "npc_turn";
    case Conversation::Phase::PlayerTurn: return "player_turn";
    case Conversation::Phase::Ending: return "ending";
  }
  return "?";
}

// ---- end keywords ------------------------------------------------------------------------------

std::vector<std::string> keyword_words(std::string_view text) {
  std::string cleaned;
  for (const char ch : text) {
    const auto u = static_cast<unsigned char>(ch);
    if (u < 0x80 && std::ispunct(u)) continue;  // Python string.punctuation (ASCII)
    cleaned += u < 0x80 ? static_cast<char>(std::tolower(u)) : ch;
  }
  std::vector<std::string> words;
  std::string w;
  for (const char ch : cleaned) {
    if (std::isspace(static_cast<unsigned char>(ch))) {
      if (!w.empty()) words.push_back(std::move(w));
      w.clear();
    } else {
      w += ch;
    }
  }
  if (!w.empty()) words.push_back(std::move(w));
  return words;
}

bool has_end_keyword(std::string_view text, const std::vector<std::string>& keywords) {
  const auto words = keyword_words(text);
  if (words.empty()) return false;
  for (const auto& k : keywords) {
    const auto kw = keyword_words(k);
    if (kw.empty()) continue;
    // One word: any word of the text. Several words: the whole text ("good to buy" must not
    // end a conversation about buying something).
    if (kw.size() == 1 ? std::find(words.begin(), words.end(), kw[0]) != words.end() : kw == words) return true;
  }
  return false;
}

// ---- construction --------------------------------------------------------------------------------

Conversation::Conversation(ConversationDeps deps) : d_(std::move(deps)) { recover_at_start(); }

Conversation::~Conversation() {
  if (reply_) reply_->cancel();
}

ConversationSettings Conversation::settings() const {
  ConversationSettings s = d_.settings ? d_.settings() : ConversationSettings{};
  if (s.thinking_off) {
    // Replies, summaries and condensing all carry it (thinking models).
    const std::string suffix(trim(d_.parts.text("thinking_off")));
    s.conn.system_suffix = suffix;
    s.summary_conn.system_suffix = suffix;
  }
  return s;
}

std::vector<std::string> Conversation::participant_names() const {
  std::vector<std::string> out;
  for (const auto& m : members_)
    if (!m.is_player) out.push_back(m.character.name);
  return out;
}

std::string Conversation::player_name() const {
  const int p = player_index();
  return p >= 0 ? members_[p].character.name : "";
}

int Conversation::player_index() const {
  for (std::size_t i = 0; i < members_.size(); ++i)
    if (members_[i].is_player) return int(i);
  return -1;
}

int Conversation::last_npc_index() const {
  for (int i = int(members_.size()) - 1; i >= 0; --i)
    if (!members_[i].is_player) return i;
  return -1;
}

std::vector<int> Conversation::npc_indexes() const {
  std::vector<int> out;
  for (std::size_t i = 0; i < members_.size(); ++i)
    if (!members_[i].is_player) out.push_back(int(i));
  return out;
}

Conversation::Member Conversation::make_member(const CharacterFacts& f, bool is_player) {
  static const std::vector<characters::CharacterRow> kNone;
  const auto& rows = d_.characters ? d_.characters->rows() : kNone;
  Member m;
  m.facts = f;
  m.facts.context.clear();  // already in the context store
  m.facts.is_player = is_player;
  m.is_player = is_player;
  m.character = characters::resolve(f, rows, d_.profile, is_player);
  return m;
}

void Conversation::refresh_members() {
  if (!d_.characters) return;
  for (auto& m : members_) {
    Member fresh = make_member(m.facts, m.is_player);
    fresh.character.name = m.character.name;
    fresh.character.base_name = m.character.base_name;
    fresh.character.key = m.character.key;
    fresh.character.race = m.character.race;
    fresh.character.gender = m.character.gender;
    m.character = std::move(fresh.character);
  }
}

std::string Conversation::part(std::string_view id, prompts::Vars vars) {
  const auto s = settings();
  for (const auto& [k, v] : s.common) vars.emplace(k, v);
  const auto allowed = prompts::allowed_variables(id);
  return prompts::render(d_.parts.text(id), vars, prompts::RenderMode::Send, &allowed).text;
}

// ---- requests ------------------------------------------------------------------------------------

void Conversation::arrived(const Request& r) {
  // A start or an end cancels any wait for the mic at once, even when the start itself has to
  // wait for its turn.
  if ((std::holds_alternative<StartConversation>(r.body) || std::holds_alternative<EndConversation>(r.body)) && d_.mic)
    d_.mic->cancel_listening();
}

void Conversation::store_inline_context(const std::vector<CharacterFacts>& facts) {
  // As a context_update for each character: same owner (unique id, else name), so the latest block of a key wins.
  for (const auto& f : facts)
    if (!f.context.empty()) context_.update(f.unique_id.empty() ? std::string(trim(f.name)) : f.unique_id, f.context);
}

IEngineLogic::Result Conversation::handle(const Request& r) {
  if (const auto* s = std::get_if<StartConversation>(&r.body)) store_inline_context(s->characters);
  else if (const auto* u = std::get_if<CharactersUpdate>(&r.body)) store_inline_context(u->characters);
  else if (const auto* a = std::get_if<AddCharacter>(&r.body)) store_inline_context(a->characters);
  else if (const auto* p = std::get_if<PlayerChanged>(&r.body)) store_inline_context({p->new_player});
  return std::visit(Overloaded{[&](const StartConversation& s) { return on_start(s); },
                               [&](const PlayerLine& p) { return on_player_line(p); },
                               [&](const EndConversation& e) { return on_end(e); },
                               [&](const GameEvent& e) { return on_event(e); },
                               [&](const LineEventIn& e) { return on_line_event(e); },
                               [&](const ListenState& l) { return on_listen(l); },
                               [&](const AddCharacter& a) { return on_add(a); },
                               [&](const RemoveCharacter& x) { return on_remove(x); },
                               [&](const NpcReaction& x) { return on_reaction(x); },
                               [&](const InterruptSpeech& x) { return on_interrupt(x); },
                               [&](const VanillaLine& v) { return on_vanilla(v); },
                               [&](const RememberEvent& x) { return on_remember(x); },
                               [&](const PlayerChanged& x) { return on_player_changed(x); },
                               [&](const GameSaved& x) { return on_game_saved(x); },
                               [&](const GameSession& x) { return on_game_session(x); },
                               [&](const GameLost& x) { return on_game_lost(x); },
                               [&](const ActionResult& x) { return on_action_result(x); },
                               [&](const ContextUpdate& x) { return on_context_update(x); },
                               [&](const CharactersUpdate& x) { return on_characters_update(x); },
                               [&](const auto&) { return Result::ignored("not handled yet", codes::kUnknownType); }},
                    r.body);
}

IEngineLogic::Result Conversation::refuse_name(const std::string& name) {
  const std::string why = memory::name_refusal(name);
  log::warn("conversation", "{}", why);
  d_.overlay.notify(Severity::warning, why);
  return Result::ignored(why, codes::kInvalidName);
}

IEngineLogic::Result Conversation::refuse_duplicate(const std::string& name) {
  // One name, one character (replaces the old numbering of duplicates).
  const std::string why = name + " is already in the conversation: ULANA cannot hold two characters with the same name.";
  log::warn("conversation", "{}", why);
  d_.overlay.notify(Severity::warning, why);
  return Result::ignored(why, codes::kNamePresent);
}

bool Conversation::name_in_conversation(const std::string& name) const {
  const std::string f = fold_name(trim(name));
  return std::any_of(members_.begin(), members_.end(), [&](const Member& m) { return fold_name(m.character.name) == f; });
}

IEngineLogic::Result Conversation::on_start(const StartConversation& s) {
  // Names that cannot be folder names are refused, whoever sends them.
  for (const auto& f : s.characters)
    if (!memory::name_refusal(trim(f.name)).empty()) return refuse_name(std::string(trim(f.name)));
  if (const auto st0 = settings(); !memory::name_refusal(trim(st0.player_name)).empty())
    return refuse_name(std::string(trim(st0.player_name)));
  if (summarizing_) return Result::defer();  // the next conversation sees this one's memories
  if (phase_ != Phase::Idle) {
    // The game and ULANA disagree: the running conversation is ended (and saved) first.
    log::info("conversation", "A new conversation starts: the running one ends first.");
    stop_everything();
    finish_end("");
    if (summarizing_) return Result::defer();
  }
  const auto st = settings();
  members_.clear();
  // The player first (one player): the one in the request, else the player the game reported last, else the
  // settings' player name. Then the NPCs; a name already present is refused.
  std::optional<CharacterFacts> player;
  for (const auto& f : s.characters)
    if (f.is_player && !trim(f.name).empty()) {
      player = f;
      break;
    }
  if (!player) {
    CharacterFacts p;
    if (last_player_) p = *last_player_;
    else p.name = trim(st.player_name).empty() ? "Player" : std::string(trim(st.player_name));
    p.is_player = true;
    player = p;
  }
  // Same order as the request (the player where the game put it, else last).
  const std::string player_folded = fold_name(trim(player->name));
  bool have_player = false;
  for (const auto& f : s.characters) {
    if (trim(f.name).empty()) continue;
    if (f.is_player) {
      if (have_player) continue;
      add_member(make_member(*player, true));
      have_player = true;
      continue;
    }
    if (name_in_conversation(f.name) || fold_name(trim(f.name)) == player_folded) {
      (void)refuse_duplicate(std::string(trim(f.name)));
      continue;
    }
    add_member(make_member(f, false));
  }
  if (npc_indexes().empty()) {
    members_.clear();
    return Result::ignored("No character to talk to.");
  }
  if (!have_player) add_member(make_member(*player, true));
  for (auto& m : members_)
    if (!m.facts.trust.empty()) m.trust_for = player->name;
  ever_player_.clear();
  ever_player_.insert(members_[std::size_t(player_index())].character.key);
  if (switch_timer_) d_.engine.cancel_timer(switch_timer_);
  switch_timer_ = 0;
  pending_switch_.reset();
  reminder_due_ = false;
  retried_ = false;
  id_ = now_id();
  conv_session_ = session_;
  save_marks_.clear();
  history_.clear();
  shown_.clear();
  events_.clear();
  closing_.clear();
  dismissing_.reset();
  interrupting_ = false;
  queued_line_.reset();
  in_flight_.clear();
  ending_reason_.clear();
  ++epoch_;
  d_.overlay.history_clear();
  {
    nlohmann::json j;
    j["participants"] = participant_names();
    j["player"] = player_name();
    j["reason"] = s.reason;
    send_game("conversation_started", j.dump());
  }
  log::info("conversation", "Conversation started with {} ({}).", prompts::join_list(participant_names(), d_.parts),
            player_name());

  const bool greet = !st.player_speaks_first && !is_group();
  if (!greet) {
    to_player_turn();
    return Result::done();
  }
  // Automatic greeting: the player's line to the first NPC, made by ULANA.
  const auto npcs = npc_indexes();
  Line g;
  g.id = next_line_id_++;
  const auto& p = members_[player_index()];
  g.speaker_key = p.character.key;
  g.speaker_name = p.character.name;
  g.was_player = true;
  g.text = part("greeting", {{"name", members_[npcs.front()].character.name}, {"player_name", p.character.name}});
  g.epoch = epoch_;
  g.generated = true;
  history_.push_back(g);
  request_reply();
  return Result::done();
}

IEngineLogic::Result Conversation::on_player_line(const PlayerLine& p) {
  if (phase_ == Phase::Idle || phase_ == Phase::Ending) {
    // No one answers, but the player still speaks: the line goes to the game (its voice when the game plays it).
    if (!trim(p.text).empty()) {
      Line l;
      l.id = next_line_id_++;
      if (last_player_ && !trim(last_player_->name).empty()) l.speaker_name = std::string(trim(last_player_->name));
      else if (const int pi = player_index(); pi >= 0) l.speaker_name = members_[std::size_t(pi)].character.name;
      else l.speaker_name = trim(settings().player_name).empty() ? "Player" : std::string(trim(settings().player_name));
      l.text = std::string(trim(p.text));
      send_player_line(l);
    }
    if (phase_ == Phase::Idle) return Result::ignored("No conversation is running.", codes::kNoConversation);
    return Result::ignored("The conversation is ending.");
  }
  std::string text(trim(p.text));
  if (text.empty()) return Result::ignored("The line is empty.");
  // Edge case: a pasted wall of text is cut at a whole character, with a notice.
  if (prompts::utf8_length(text) > kMaxPlayerLineChars) {
    std::size_t at = 0;
    for (std::size_t n = 0; n < kMaxPlayerLineChars && at < text.size(); ++n) decode_utf8(text, at);
    const std::size_t total = prompts::utf8_length(text);
    text.resize(at);
    log::warn("conversation", "A player line of {} characters was cut to {}.", total, kMaxPlayerLineChars);
    d_.overlay.notify(Severity::warning, std::format("Your line was too long: only its first {} characters are sent.",
                                                     kMaxPlayerLineChars));
  }
  if (phase_ == Phase::NpcTurn) {
    const auto st = settings();
    if (!st.allow_interruption) {
      // Waits for the player's turn (one line at most).
      if (queued_line_) return Result::ignored("A line is already waiting for the player's turn.");
      queued_line_ = text;
      return Result::done();
    }
    // Interruption: speech and generation stop, queued lines are dropped, and the line goes
    // out with the "Interrupting..." event.
    log::info("conversation", "{} interrupts.", player_name());
    stop_everything();
    interrupting_ = true;
  }
  accept_player_line(text);
  return Result::done();
}

void Conversation::accept_player_line(const std::string& text) {
  const auto st = settings();
  const int pi = player_index();
  Line l;
  l.id = next_line_id_++;
  l.speaker_key = members_[pi].character.key;
  l.speaker_name = members_[pi].character.name;
  l.was_player = true;
  l.text = text;
  l.epoch = epoch_;

  std::optional<int> dismissed;
  if (ends_conversation(text, &dismissed)) {
    log::info("conversation", "End keyword in \"{}\".", text);
    if (dismissed && npc_indexes().size() > 1) {
      // Dismissal in a group: that character says goodbye and leaves; the others stay.
      l.events_before = events_.take_for_player_line(st.max_count_events);
      add_history(l);
      send_player_line(l);
      phase_ = Phase::NpcTurn;
      dismissing_ = std::size_t(*dismissed);
      Line g;
      g.speaker_key = members_[std::size_t(*dismissed)].character.key;
      g.speaker_name = members_[std::size_t(*dismissed)].character.name;
      g.kind = "system";
      g.text = part("goodbye_line", {{"name", g.speaker_name}, {"player_name", player_name()}});
      if (!trim(g.text).empty()) speak(std::move(g), true);
      maybe_end_turn();
      return;
    }
    // The player's goodbye is not sent to the model and not summarized, but it is shown.
    l.generated = true;
    add_history(l);
    send_player_line(l);
    end_with_goodbye(dismissed.value_or(last_npc_index()), "");
    return;
  }
  retried_ = false;
  std::vector<std::string> extra;
  if (interrupting_) extra.push_back(part("event_interrupting", {{"player_name", player_name()}}));
  interrupting_ = false;
  // Game events, then a queued reaction's events (its nudge dropped).
  l.events_before = events_.take_for_player_line(st.max_count_events, extra);
  l.switch_to = std::move(switch_to_);  // the first line after a switch: who leads from here
  switch_to_.clear();
  add_history(l);
  send_player_line(l);
  // With one character, a line that is exactly an action keyword is that action (the reply
  // still comes).
  if (npc_indexes().size() == 1)
    for (const Action* a : enabled_now(st))
      if (is_keyword_line(text, a->key)) {
        perform_actions(members_[std::size_t(last_npc_index())].character.key, {a->identifier}, "");
        break;
      }
  request_reply();
}

bool Conversation::ends_conversation(const std::string& text, std::optional<int>* dismissed) const {
  const auto st = settings();
  const auto words = keyword_words(text);
  std::vector<std::string> single;
  for (const auto& k : st.end_keywords)
    if (const auto kw = keyword_words(k); kw.size() == 1) single.push_back(kw[0]);
  // Dismissal: an end keyword followed by a word of an NPC's name.
  for (std::size_t i = 0; i + 1 < words.size(); ++i) {
    if (std::find(single.begin(), single.end(), words[i]) == single.end()) continue;
    for (const int n : npc_indexes()) {
      const auto name_words = keyword_words(members_[n].character.name);
      if (std::find(name_words.begin(), name_words.end(), words[i + 1]) != name_words.end()) {
        *dismissed = n;
        return true;
      }
    }
  }
  return has_end_keyword(text, st.end_keywords);
}

IEngineLogic::Result Conversation::on_end(const EndConversation& e) {
  if (phase_ == Phase::Idle) {
    if (e.game_left) d_.overlay.history_clear();
    return Result::ignored("No conversation is running.", codes::kNoConversation);
  }
  if (e.game_left) {
    // The game quit or went to its menu: the conversation did not end in the game, like a reload.
    log::info("conversation", "The game quit{}: the conversation is left unfinished.",
              e.reason.empty() ? std::string() : " (" + e.reason + ")");
    leave_unfinished(LeftBy::Reload);
    d_.overlay.history_clear();  // the history panel starts empty
    return Result::done();
  }
  // Speech, listening and generation stop at once.
  stop_everything();
  finish_end(e.reason);
  Result res = Result::done();
  res.why = "The conversation ended.";
  return res;
}

IEngineLogic::Result Conversation::on_event(const GameEvent& e) {
  const bool external = !e.source.empty();
  if (external && !settings().external_events)
    return Result::ignored("Events from external mods are turned off.", codes::kExternalOff);
  if (phase_ == Phase::Idle || phase_ == Phase::Ending) return Result::ignored("No conversation is running.", codes::kNoConversation);
  const std::string text(trim(e.text));
  if (text.empty()) return Result::ignored("The event is empty.");
  const auto st = settings();
  // An external mod decides its event's reaction itself; the game mod's kinds follow the Game Mod tab.
  const bool reacts = external ? e.react : event_reacts(st.reacting_events, e.kind, st.game_react_defaults);
  if (!reacts) {
    events_.add_event(part("event_line", {{"text", text}}));  // for the next message
    return Result::done();
  }
  // The participants react to this kind (Game Mod tab): at once on the player's turn, else after the reply.
  events_.queue_reaction(part("event_line", {{"text", text}}), false);
  if (phase_ == Phase::PlayerTurn) {
    if (d_.mic) d_.mic->cancel_listening();
    start_reaction();
  }
  return Result::done();
}

IEngineLogic::Result Conversation::on_listen(const ListenState& l) {
  if (phase_ != Phase::PlayerTurn) return Result::done();
  set_status(l.listening ? Status::Listening : Status::YourTurn);
  publish();
  return Result::done();
}

void Conversation::send_player_line(const Line& l) {
  nlohmann::json j;
  j["line_id"] = l.id;
  j["speaker"] = l.speaker_name;
  j["text"] = l.text;
  send_game("player_line", j.dump());
}

IEngineLogic::Result Conversation::on_line_event(const LineEventIn& e) {
  auto it = in_flight_.find(e.line_id);
  if (it == in_flight_.end()) return Result::ignored("Unknown or dropped line.");
  if (e.kind == LineEventIn::Kind::Heard) {
    // The game started the audio: the subtitle shows now, in step with what the player hears.
    if (it->second.subtitle_pending) {
      it->second.subtitle_pending = false;
      d_.overlay.subtitle(it->second.line.speaker_name, it->second.line.text);
    }
    if (it->second.history_pending) {
      // Said now: a line the game held and never played (interrupt_speech, a stop) never reaches the history.
      it->second.history_pending = false;
      const Line& l = it->second.line;
      add_history(l);
      if (!l.actions.empty()) perform_actions(l.speaker_key, l.actions, l.text);
      publish();
    }
    return Result::done();
  }
  if (e.kind == LineEventIn::Kind::Started) {
    if (!it->second.started) {
      it->second.started = true;
      const Line& l = it->second.line;
      if (e.heard_later) it->second.subtitle_pending = true;
      else d_.overlay.subtitle(l.speaker_name, l.text);
      {
        // The line goes to the game as it is heard (speaker address: unique id, else name).
        nlohmann::json j;
        j["line_id"] = e.line_id;
        j["speaker"] = l.speaker_name;
        for (const auto& m : members_)
          if (m.character.key == l.speaker_key && !m.facts.unique_id.empty()) j["speaker_id"] = m.facts.unique_id;
        j["text"] = l.text;
        j["duration_s"] = e.duration_s;
        j["system"] = it->second.system;
        send_game("npc_line", j.dump());
        // The speaker faces the player (sent only to a mod that declared look_at).
        const int pi = player_index();
        if (!it->second.system && pi >= 0 && members_[std::size_t(pi)].character.key != l.speaker_key) {
          const auto addr = [](const Member& m) { return m.facts.unique_id.empty() ? m.character.name : m.facts.unique_id; };
          for (const auto& m : members_)
            if (m.character.key == l.speaker_key) {
              nlohmann::json la;
              la["actor"] = addr(m);
              la["target"] = addr(members_[std::size_t(pi)]);
              send_game("look_at", la.dump());
              break;
            }
        }
      }
      if (!it->second.system) {
        if (e.heard_later) {
          it->second.history_pending = true;  // the game plays it: in the history once heard
        } else {
          add_history(l);
          if (!l.actions.empty()) perform_actions(l.speaker_key, l.actions, l.text);  // with its line
        }
      } else {
        HistoryEntry h{HistoryEntry::Kind::System, l.speaker_name, l.text};
        d_.overlay.history(h);
      }
      if (phase_ == Phase::NpcTurn) set_status(Status::Speaking, l.speaker_name);
      publish();
    }
    return Result::done();
  }
  // Finished / dropped: a dropped line that never started never reaches the history.
  in_flight_.erase(it);
  if (in_flight_.empty()) d_.overlay.clear_subtitle();
  maybe_end_turn();
  return Result::done();
}

// ---- turns ---------------------------------------------------------------------------------------

namespace {
// The game's trust word -> the prompt's trust level.
std::optional<prompts::Trust> trust_from_game(const std::string& t) {
  if (t == "stranger") return prompts::Trust::Stranger;
  if (t == "acquaintance") return prompts::Trust::Acquaintance;
  if (t == "friend") return prompts::Trust::Friend;
  if (t == "close_friend") return prompts::Trust::CloseFriend;
  if (t == "lover") return prompts::Trust::Lover;
  if (t == "enemy") return prompts::Trust::Enemy;
  return std::nullopt;
}
}  // namespace

prompts::PromptInput Conversation::prompt_input(const ConversationSettings& s) {
  prompts::PromptInput in;
  in.group = is_group();
  const std::string player = player_name();
  std::vector<std::string> npc_names;
  for (const auto& m : members_) {
    prompts::PromptCharacter pc;
    pc.character = m.character;
    pc.is_player = m.is_player;
    if (!m.is_player) {
      pc.trust = memory::trust_from_messages(d_.memory.messages_with(m.character.base_name, player));
      // The game's trust wins, while the player character it is about plays.
      if (const auto t = trust_from_game(m.facts.trust); t && fold_name(m.trust_for) == fold_name(player)) pc.trust = *t;
      npc_names.push_back(m.character.base_name);
    }
    // By unique id, else by name, else by base name.
    pc.blocks = context_.for_character(m.character.unique_id, m.character.name);
    if (pc.blocks.empty() && m.character.base_name != m.character.name) pc.blocks = context_.for_character("", m.character.base_name);
    // The keys the mod declared and the user left on, for this participant's role now.
    std::erase_if(pc.blocks, [&](const ContextBlock& b) { return !s.context_filter.keep(b, m.is_player); });
    in.participants.push_back(std::move(pc));
  }
  in.world_blocks = context_.world();
  std::erase_if(in.world_blocks, [&](const ContextBlock& b) { return !s.context_filter.keep_world(b); });
  // History: one turn per player line (with the events before it), one turn per run of NPC lines.
  bool npc_run = false;
  for (const auto& l : history_) {
    if (l.kind == "system") continue;
    if (l.kind == "reaction") {  // events only
      in.history.push_back({l.events_before, {}});
      npc_run = false;
      continue;
    }
    if (l.was_player) {
      in.history.push_back({l.events_before, {{l.speaker_key, l.speaker_name, l.text, false, l.kind == "vanilla"}}});
      npc_run = false;
      continue;
    }
    if (!npc_run || !l.events_before.empty()) {
      in.history.push_back({l.events_before, {}});
      npc_run = true;
    }
    in.history.back().lines.push_back({l.speaker_key, l.speaker_name, l.text, l.kind == "narration", l.kind == "vanilla"});
  }
  in.memory_variants = d_.memory.prompt_variants(npc_names, d_.parts);
  in.lore = d_.lore ? d_.lore->text() : "";
  in.common = s.common;
  in.context_size = s.context_size;
  for (const Action* a : enabled_now(s)) in.actions.push_back({a->identifier, a->key});
  return in;
}

void Conversation::request_reply(bool retry) {
  const auto st = settings();
  phase_ = Phase::NpcTurn;
  refresh_members();
  const int first = last_npc_index();
  set_status(Status::Thinking, first >= 0 ? members_[first].character.name : "");
  publish();
  if (!retry && st.game_context && !context_asked_) {
    // The game is asked for fresh context; the call waits for its answer, at most context_wait_ms.
    context_asked_ = true;
    nlohmann::json j;
    j["characters"] = participant_names();
    send_game("request_context", j.dump());
    const std::uint64_t ep = epoch_;
    context_timer_ = d_.engine.schedule_in(std::chrono::milliseconds(std::max(0, st.context_wait_ms)), [this, ep] {
      context_timer_ = 0;
      if (ep != epoch_) {
        context_asked_ = false;
        return;
      }
      log::info("conversation", "No context from the game in time: the last known context is used.");
      resume_after_context();
    });
    return;
  }
  context_asked_ = false;

  auto input = prompt_input(st);
  // The first prompt after a switch ends with the reminder; a retry with the retry part.
  std::string reminder;
  // {speakers}: '"Mara:" or "Arin:"'. Naming the expected prefixes keeps small models (Qwen3 8B) from
  // writing the new player character's line, which the stop string then cuts to nothing.
  std::string speakers;
  if (reminder_due_ || retry) {
    std::vector<std::string> prefixes;
    for (const int n : npc_indexes()) prefixes.push_back(part("speaker_prefix", {{"name", members_[std::size_t(n)].character.name}}));
    speakers = prompts::join_list(prefixes, d_.parts, "list_join_or");
  }
  if (reminder_due_) {
    reminder = part("switch_reminder", {{"new_player", player_name()}, {"speakers", speakers}});
    reminder_due_ = false;
  }
  if (retry) {
    const std::string r = part("retry_reminder", {{"player_name", player_name()}, {"speakers", speakers}});
    reminder += (reminder.empty() || r.empty() ? "" : " ") + r;
  }
  input.last_user_reminder = reminder;
  const auto built = prompts::build_prompt(input, d_.parts, d_.tokens);
  last_prompt_text_.clear();
  for (const auto& m : built.messages) last_prompt_text_ += "[" + m.role + "] " + m.content + "\n";
  for (const auto& w : built.warnings) log::warn("prompt", "{}", w);
  if (!built.cuts.empty()) log::info("prompt", "Cut to fit the context: {}", built.cuts.size());
  if (!retry && end_if_memories_full(st)) return;
  if (!retry && !reloading_ && st.context_size > 0 && built.tokens_estimate > st.context_size * 9 / 10 &&
      !record("").lines.empty()) {
    log::info("conversation", "The conversation fills {} of {} tokens: it is saved and shortened.", built.tokens_estimate,
              st.context_size);
    start_reload(st);
    return;
  }

  llm::ParserConfig pc;
  for (const auto& m : members_) pc.speakers.push_back({m.character.name, m.is_player});
  pc.first_speaker = std::max(first, 0);
  pc.narration = st.narration;
  pc.narration_start = st.narration_start;
  pc.narration_end = st.narration_end;
  pc.speech_start = st.speech_start;
  pc.speech_end = st.speech_end;
  pc.greeting_filter = st.greeting_filter;
  pc.min_words = st.number_words_tts;
  pc.max_sentences = is_group() ? st.max_sentences_multi : st.max_sentences_single;
  for (const Action* a : enabled_now(st)) pc.actions.push_back({a->key, a->identifier});  // enabled only
  for (const auto& l : history_) {
    if (l.was_player) {
      if (!l.generated) pc.last_player_text = l.text;
      continue;
    }
    for (std::size_t i = 0; i < members_.size(); ++i)
      if (members_[i].character.key == l.speaker_key) ++pc.reply_counts[int(i)];
  }
  parser_ = std::make_unique<llm::SentenceStream>(pc);
  reply_spoke_ = false;

  llm::Request req;
  req.conn = st.conn;
  req.tag = "reply";
  for (const auto& m : built.messages) req.messages.push_back({role_of(m.role), m.content});
  if (is_group()) req.min_max_tokens = 250;
  req.stop = llm::player_stop_strings(player_name());  // Updated at once after a switch

  if (reply_) reply_->cancel();
  const std::uint64_t epoch = epoch_;
  llm::ReplyStream::Callbacks cb;
  cb.token = [this, epoch](const std::string& t) {
    if (epoch == epoch_) on_tokens(t);
  };
  cb.done = [this, epoch](const llm::ReplyStream::Outcome& o) {
    if (epoch == epoch_) on_reply_done(o);
  };
  reply_ = llm::ReplyStream::start(d_.engine, d_.llm, std::move(req), st.retries, st.retry_wait, std::move(cb));
}

void Conversation::on_tokens(const std::string& text) {
  if (!parser_) return;
  speak_sentences(parser_->feed(text));
  if (parser_ && parser_->stopped()) {
    // The sentence limit, or the model started the player's line: the rest is not wanted.
    if (parser_->stopped_on_player())
      log::warn("conversation", "The model wrote {}'s line: the reply stops there. Prompt:\n{}", player_name(), last_prompt_text_);
    if (reply_) reply_->cancel();
    reply_.reset();
    auto rest = parser_->finish(false);
    parser_.reset();
    speak_sentences(rest);
    finish_reply(nullptr);
  }
}

void Conversation::on_reply_done(const llm::ReplyStream::Outcome& o) {
  reply_.reset();
  if (parser_) {
    speak_sentences(parser_->finish(false));
    parser_.reset();
  }
  // An empty answer is a reply with no valid line (usually cut at once by the player's stop string).
  const bool empty = o.kind == llm::ReplyStream::Outcome::Kind::Failed && o.error.code == llm::Error::Code::Empty && !o.partial;
  finish_reply(o.kind == llm::ReplyStream::Outcome::Kind::Failed && !empty ? &o : nullptr);
}

void Conversation::finish_reply(const llm::ReplyStream::Outcome* failed) {
  if (failed) {
    const std::string why = failed->error.detail.empty() ? llm::error_name(failed->error.code) : failed->error.detail;
    log::error("conversation", "The model could not answer: {}", why);
    d_.overlay.notify(Severity::error, "The model could not answer: " + why);
    if (!reply_spoke_) {
      // The character says the error line (a system line) and the player gets the turn.
      const int s = last_npc_index();
      if (s >= 0) {
        Line l;
        l.speaker_key = members_[std::size_t(s)].character.key;
        l.speaker_name = members_[std::size_t(s)].character.name;
        l.kind = "system";
        l.text = part("error_line", {{"name", l.speaker_name}});
        if (!trim(l.text).empty()) speak(std::move(l), true);
      }
    }
  } else if (!reply_spoke_ && phase_ == Phase::NpcTurn) {
    // Nothing valid: asked again once with the reminder, then silence for this turn.
    if (!retried_) {
      retried_ = true;
      log::warn("conversation", "The reply had no valid line: asked again with the reminder. Prompt:\n{}", last_prompt_text_);
      request_reply(true);
      return;
    }
    log::warn("conversation", "The reply had no valid line again: the characters say nothing this turn. Prompt:\n{}",
              last_prompt_text_);
  }
  maybe_end_turn();
}

void Conversation::speak_sentences(const std::vector<llm::ParsedSentence>& sentences) {
  for (const auto& s : sentences) {
    if (s.speaker < 0 || std::size_t(s.speaker) >= members_.size()) continue;
    const Member& m = members_[s.speaker];
    if (m.is_player) {  // never speak as the player
      log::warn("conversation", "A line attributed to {} was dropped: \"{}\"", m.character.name, s.text);
      continue;
    }
    const std::string text(trim(s.text));
    // Lines under 3 characters are not spoken and never reach the history; an
    // action on such a line ("Follow:" alone) still happens.
    if (prompts::utf8_length(text) < 3) {
      if (!s.actions.empty()) perform_actions(m.character.key, s.actions, "");
      continue;
    }
    Line l;
    l.speaker_key = m.character.key;
    l.speaker_name = m.character.name;
    l.kind = s.type == llm::SentenceType::Narration ? "narration" : "speech";
    l.text = text;
    l.actions = s.actions;
    l.epoch = epoch_;
    reply_spoke_ = true;
    speak(std::move(l), false);
  }
}

void Conversation::speak(Line line, bool system, bool interrupting) {
  line.id = next_line_id_++;
  SpeakLine sl;
  sl.line_id = line.id;
  for (const auto& m : members_)
    if (m.character.key == line.speaker_key) {
      sl.speaker = m.facts;
      sl.voice_model = m.character.voice;
    }
  sl.speaker.name = line.speaker_name;
  sl.text = line.text;
  sl.is_narration = line.kind == "narration";
  sl.interrupting = interrupting;
  sl.system = system;
  in_flight_[line.id] = InFlight{std::move(line), system, false};
  d_.voice.speak(sl);
}

void Conversation::maybe_end_turn() {
  if (reply_ || !in_flight_.empty() || reloading_) return;
  if (dismissing_ && phase_ == Phase::NpcTurn) {
    const std::size_t i = *dismissing_;
    dismissing_.reset();
    if (i < members_.size()) {
      const std::string name = members_[i].character.name;
      remove_member(i, "", part("event_leaves", {{"name", name}, {"reason", ""}}), false);
    }
  }
  if (phase_ == Phase::Ending) {
    finish_end(ending_reason_);
    return;
  }
  if (phase_ == Phase::NpcTurn && apply_builtin_actions()) return;
  if (phase_ == Phase::NpcTurn) to_player_turn();
}

void Conversation::to_player_turn() {
  write_checkpoint();  // after every reply
  context_.reply_done();  // "line" blocks were for that reply only
  if (queued_line_) {
    const std::string text = std::move(*queued_line_);
    queued_line_.reset();
    accept_player_line(text);
    return;
  }
  if (events_.reaction_pending()) {  // a reaction queued during the reply starts now
    start_reaction();
    return;
  }
  phase_ = Phase::PlayerTurn;
  set_status(Status::YourTurn);
  publish();
  d_.engine.state_changed();  // a line waiting for the turn goes now
}

void Conversation::stop_everything() {
  if (reply_) reply_->cancel();
  reply_.reset();
  parser_.reset();
  queued_line_.reset();
  const bool speaking = !in_flight_.empty();
  in_flight_.clear();
  if (speaking) {
    d_.voice.stop();
    send_game("stop_speech", "{}");
  }
  d_.overlay.clear_subtitle();
}

// ---- end -----------------------------------------------------------------------------------------

void Conversation::end_with_goodbye(int speaker, const std::string& reason) {
  stop_everything();
  if (d_.mic) d_.mic->cancel_listening();
  phase_ = Phase::Ending;
  ending_reason_ = reason;
  set_status(Status::Ending);
  publish();
  if (speaker >= 0) {
    Line l;
    l.speaker_key = members_[speaker].character.key;
    l.speaker_name = members_[speaker].character.name;
    l.kind = "system";
    l.text = part("goodbye_line", {{"name", l.speaker_name}, {"player_name", player_name()}});
    if (!trim(l.text).empty()) speak(std::move(l), true);
  }
  maybe_end_turn();
}

memory::ConversationRecord Conversation::record(const std::string& reason) const {
  memory::ConversationRecord r;
  r.id = id_;
  for (const auto& m : members_)
    r.participants.push_back({m.character.base_name, m.character.unique_id, m.is_player || ever_player_.contains(m.character.key)});
  for (const auto& l : history_) {
    if (l.generated || l.summarized) continue;  // summarized: saved by a reload already
    if (!l.switch_to.empty()) r.lines.push_back({l.switch_to, true, "", "switch", ""});  // Who leads from here
    for (const auto& e : l.events_before) r.lines.push_back({"", false, e, "event", ""});
    if (l.kind != "reaction") r.lines.push_back({l.speaker_name, l.was_player, l.text, l.kind, ""});
  }
  r.end_reason = reason;
  return r;
}

void Conversation::finish_end(const std::string& reason) {
  if (phase_ == Phase::Idle) return;
  const auto st = settings();
  const bool save = saving(st);  // before reset_to_idle clears the members (one-on-one or group)
  auto rec = record(reason);
  const std::string identities = identities_now(st);
  const auto names = participant_names();
  {
    nlohmann::json j;
    j["participants"] = names;
    j["reason"] = reason;
    if (!end_detail_.empty()) j["detail"] = end_detail_;
    end_detail_.clear();
    send_game("conversation_ended", j.dump());
  }
  if (!reason.empty())
    d_.overlay.notify(Severity::info, std::format("The conversation with {} ended: {}", prompts::join_list(names, d_.parts), reason));
  const bool punctuated = !reason.empty() && std::string_view(".!?").find(reason.back()) != std::string_view::npos;
  log::info("conversation", "Conversation ended{}{}", reason.empty() ? std::string() : ": " + reason, punctuated ? "" : ".");

  auto closing = std::move(closing_);
  reset_to_idle();
  if (!save) {
    // Memories are read, never written (no record, no summary).
    log::info("conversation", "Memories are not saved (setting \"Save memories\" is off).");
    d_.memory.remove_checkpoint();
    set_status(Status::Idle);
    publish();
    d_.engine.state_changed();
    return;
  }
  summarizing_ = true;
  set_status(Status::Summarizing);
  publish();

  d_.summarizer.set_context(st.common, st.summary_conn.base_url.empty() ? st.conn : st.summary_conn, st.summary);
  auto job = [this, rec = std::move(rec), identities, closing = std::move(closing)] {
    d_.summarizer.save_conversation(d_.memory, rec, identities, closing);
    d_.memory.remove_checkpoint();  // ended cleanly: nothing left unfinished
    d_.engine.post_task([this] {
      summarizing_ = false;
      set_status(Status::Idle);
      publish();
      d_.engine.state_changed();  // a start waiting for the summary goes now
    });
  };
  if (d_.background)
    d_.background(std::move(job));
  else
    job();
}

void Conversation::reset_to_idle() {
  reloading_ = false;
  context_.clear();
  builtin_end_.reset();
  builtin_leaves_.clear();
  closing_.clear();
  if (switch_timer_) d_.engine.cancel_timer(switch_timer_);
  switch_timer_ = 0;
  pending_switch_.reset();
  phase_ = Phase::Idle;
  members_.clear();
  events_.clear();
  queued_line_.reset();
  dismissing_.reset();
  in_flight_.clear();
  save_marks_.clear();
  ++epoch_;
}

// ---- actions --------------------------------------------------------------------------------

std::vector<const Action*> Conversation::enabled_now(const ConversationSettings& st) const {
  if (!d_.actions) return {};
  auto out = enabled_actions(*d_.actions, st.active_actions, is_group());
  if (st.game_actions) {
    // With a game mod, only the actions it performs are offered.
    std::erase_if(out, [&](const Action* a) {
      return std::find(st.game_actions->begin(), st.game_actions->end(), a->identifier) == st.game_actions->end();
    });
  }
  return out;
}

const Action* Conversation::find_action(std::string_view identifier) const {
  if (!d_.actions) return nullptr;
  for (const auto& a : *d_.actions)
    if (a.identifier == identifier) return &a;
  return nullptr;
}

void Conversation::perform_actions(const std::string& speaker_key, const std::vector<std::string>& ids, const std::string& line) {
  std::optional<std::size_t> who;
  for (std::size_t i = 0; i < members_.size(); ++i)
    if (members_[i].character.key == speaker_key) who = i;
  if (!who) return;
  const std::string actor = members_[*who].character.name;
  for (const auto& id : ids) {
    const Action* a = find_action(id);
    if (!a) continue;
    log::info("conversation", "{} does the action {}.", actor, a->identifier);
    const std::string reason = trim(a->info_text).empty() ? std::string() : prompts::render(a->info_text, {{"name", actor}, {"player_name", player_name()}}, prompts::RenderMode::Send).text;
    if (a->builtin) {
      if (a->identifier == kEndConversation) builtin_end_ = reason;
      else if (a->identifier == kLeave) builtin_leaves_.emplace_back(speaker_key, reason);
      continue;
    }
    // One command: the action, who does it, its target (the player), the line.
    nlohmann::json j;
    j["action"] = a->identifier;
    j["actor"] = actor;
    j["actor_id"] = members_[*who].character.unique_id;
    j["target"] = player_name();
    j["line"] = line;
    send_game("action", j.dump());
  }
}

bool Conversation::apply_builtin_actions() {
  if (!builtin_leaves_.empty()) {
    auto leaves = std::move(builtin_leaves_);
    builtin_leaves_.clear();
    for (const auto& [key, reason] : leaves) {
      std::optional<std::size_t> i;
      for (std::size_t k = 0; k < members_.size(); ++k)
        if (members_[k].character.key == key && !members_[k].is_player) i = k;
      if (!i) continue;
      if (npc_indexes().size() <= 1) {
        builtin_end_ = reason;  // the last character leaving ends the conversation
        break;
      }
      const std::string name = members_[*i].character.name;
      remove_member(*i, reason, part("event_leaves", {{"name", name}, {"reason", ""}}), true);
    }
    if (!builtin_end_ && (reply_ || phase_ != Phase::NpcTurn)) return true;  // the others react
  }
  if (builtin_end_) {
    const std::string reason = *builtin_end_;
    builtin_end_.reset();
    phase_ = Phase::Ending;
    ending_reason_ = reason;
    finish_end(reason);
    return true;
  }
  return false;
}

IEngineLogic::Result Conversation::on_context_update(const ContextUpdate& u) {
  // Accepted at any time: blocks sent before a start are used by its first prompt.
  context_.update(u.character, u.blocks);
  if (context_timer_) {
    // The answer to request_context: the waiting model call goes on now.
    d_.engine.cancel_timer(context_timer_);
    context_timer_ = 0;
    resume_after_context();
  }
  return Result::done();
}

void Conversation::resume_after_context() {
  if (phase_ != Phase::NpcTurn) {
    context_asked_ = false;
    return;
  }
  request_reply(false);  // context_asked_ is set: the call is made now
}

IEngineLogic::Result Conversation::on_action_result(const ActionResult& r) {
  if (phase_ == Phase::Idle || phase_ == Phase::Ending) return Result::ignored("No conversation is running.", codes::kNoConversation);
  if (r.success) {
    log::info("conversation", "Action {} of {} done.", r.action, r.actor);
    return Result::done();
  }
  // A failed action is an event the characters see with the next message.
  const Action* a = find_action(r.action);
  std::string what = a ? a->name : r.action;
  if (!what.empty() && what[0] >= 'A' && what[0] <= 'Z') what[0] = static_cast<char>(what[0] - 'A' + 'a');
  const std::string text = part("action_failed", {{"name", r.actor}, {"action", what}, {"reason", r.reason}});
  log::info("conversation", "Action failed: {}", text);
  events_.add_event(part("event_line", {{"text", text}}));
  return Result::done();
}

// ---- context-full reload ---------------------------------------------------

void Conversation::start_reload(const ConversationSettings& st) {
  reloading_ = true;
  if (const int s = last_npc_index(); s >= 0) {
    Line l;
    l.speaker_key = members_[std::size_t(s)].character.key;
    l.speaker_name = members_[std::size_t(s)].character.name;
    l.kind = "system";  // not in the history
    l.text = part("collecting_thoughts_line", {{"name", l.speaker_name}});
    if (!trim(l.text).empty()) speak(std::move(l), true);
  }
  auto rec = record("");
  rec.id += "-part" + std::to_string(next_line_id_);  // its own record: the end's record does not replace it
  for (auto& l : history_) l.summarized = true;  // never saved twice
  save_marks_.clear();  // what came before is in the memories now
  const std::string identities = identities_now(st);
  const std::uint64_t epoch = epoch_;
  auto resume = [this, epoch] {
    if (epoch != epoch_ || !reloading_) return;  // the conversation ended meanwhile
    reloading_ = false;
    cut_history(settings());
    request_reply();
  };
  if (!saving(st)) {
    d_.engine.post_task(resume);
    return;
  }
  d_.summarizer.set_context(st.common, st.summary_conn.base_url.empty() ? st.conn : st.summary_conn, st.summary);
  auto job = [this, rec = std::move(rec), identities, resume] {
    d_.summarizer.save_conversation(d_.memory, rec, identities, {});
    d_.engine.post_task(resume);
  };
  if (d_.background)
    d_.background(std::move(job));
  else
    job();
}

void Conversation::cut_history(const ConversationSettings& st) {
  const int budget = st.context_size / 10;
  int used = 0;
  std::size_t keep_from = history_.size();
  while (keep_from > 0) {
    const auto& l = history_[keep_from - 1];
    int t = d_.tokens.estimate(l.text);
    for (const auto& e : l.events_before) t += d_.tokens.estimate(e);
    if (used + t > budget) break;
    used += t;
    --keep_from;
  }
  log::info("conversation", "History shortened: {} of {} lines kept.", history_.size() - keep_from, history_.size());
  history_.erase(history_.begin(), history_.begin() + std::ptrdiff_t(keep_from));
}

// ---- unfinished conversations --------------------------------------------------------------

bool Conversation::end_if_memories_full(const ConversationSettings& st) {
  if (!st.memory_end_mode || st.memory_end_tokens <= 0 || !saving(st)) return false;
  int conversation = 0;
  for (const auto& l : history_) conversation += d_.tokens.estimate(l.text);
  for (std::size_t i : npc_indexes()) {
    const std::string& name = members_[i].character.base_name;
    int memories = 0;
    for (const auto& e : d_.memory.entries(name)) memories += d_.tokens.estimate(e);
    if (memories + conversation <= st.memory_end_tokens) continue;
    log::info("conversation", "{}'s memories ({} tokens) and the conversation ({} tokens) pass {}: the conversation ends.", name,
              memories, conversation, st.memory_end_tokens);
    d_.overlay.notify(Severity::warning,
                      std::format("The conversation ended: {}'s memories are full (\"When memories are too long\": "
                                  "end_conversation). It is saved; you can start a new one.",
                                  members_[i].character.name));
    stop_everything();
    finish_end("");
    return true;
  }
  return false;
}

bool Conversation::trimming_on(const ConversationSettings& st) const {
  return st.save_aware_trimming == "on";  // experimental, off by default
}

std::string Conversation::identities_now(const ConversationSettings& st) {
  std::vector<prompts::PromptCharacter> pcs;
  for (const auto& m : members_) {
    prompts::PromptCharacter pc;
    pc.character = m.character;
    pc.is_player = m.is_player;
    pcs.push_back(std::move(pc));
  }
  return prompts::character_identities(pcs, d_.parts, st.common);
}

Checkpoint Conversation::checkpoint_now(const ConversationSettings& st) {
  Checkpoint c;
  c.record = record("");
  c.identities = identities_now(st);
  c.closing = closing_;
  c.game_session = conv_session_;
  c.save_marks = save_marks_;
  c.save_aware_trimming = trimming_on(st);
  c.crash_recovery = st.crash_recovery;
  c.written_at = id_;
  return c;
}

void Conversation::write_checkpoint() {
  // After every reply, held event and reported save; only when something was said, and
  // never for a conversation whose memories are not saved.
  if (phase_ == Phase::Idle || phase_ == Phase::Ending || !anything_said()) return;
  const auto st = settings();
  if (!saving(st)) return;
  d_.memory.write_checkpoint(to_json(checkpoint_now(st)));
}

void Conversation::handle_unfinished(const Checkpoint& c, LeftBy how) {
  const auto plan = plan_recovery(c, how);
  const auto kept = apply_plan(c, plan);
  const std::size_t total = c.record.lines.size();
  const bool nothing_kept = plan.action == RecoveryPlan::Action::Delete || talk_lines(kept.record) == 0;
  // Remember events held for this conversation follow its lines: after the save
  // mark they did not happen in the reloaded game; with nothing kept, none of them did.
  if (nothing_kept || plan.dropped_lines > 0)
    for (const auto& p : c.record.participants)
      d_.memory.drop_held_events(p.name, c.record.id, nothing_kept ? 0 : kept.record.lines.size());
  if (nothing_kept) {
    // Nothing disappears silently.
    log::warn("conversation", "Unfinished conversation {} not kept ({} lines deleted): {}.", c.record.id, total, plan.why);
    d_.memory.remove_checkpoint();
    return;
  }
  if (plan.dropped_lines > 0)
    log::warn("conversation", "Unfinished conversation {}: {} of {} lines dropped ({}).", c.record.id, plan.dropped_lines, total,
              plan.why);
  else
    log::info("conversation", "Unfinished conversation {}: all {} lines kept ({}).", c.record.id, total, plan.why);
  const auto st = settings();
  summarizing_ = true;  // a new conversation waits for these memories
  set_status(Status::Summarizing);
  publish();
  d_.summarizer.set_context(st.common, st.summary_conn.base_url.empty() ? st.conn : st.summary_conn, st.summary);
  auto job = [this, rec = kept.record, identities = c.identities, closing = kept.closing] {
    d_.summarizer.save_conversation(d_.memory, rec, identities, closing);
    d_.memory.remove_checkpoint();
    d_.engine.post_task([this] {
      summarizing_ = false;
      set_status(Status::Idle);
      publish();
      d_.engine.state_changed();
    });
  };
  if (d_.background)
    d_.background(std::move(job));
  else
    job();
}

void Conversation::leave_unfinished(LeftBy how) {
  if (phase_ == Phase::Idle) return;
  const auto st = settings();
  stop_everything();
  const bool said = anything_said();
  const bool save = saving(st);  // before reset_to_idle clears the members
  Checkpoint c = checkpoint_now(st);
  reset_to_idle();
  set_status(Status::Idle);
  publish();
  if (!save || !said) {
    d_.memory.remove_checkpoint();
    d_.engine.state_changed();
    return;
  }
  handle_unfinished(c, how);
  d_.engine.state_changed();
}

void Conversation::recover_at_start() {
  // ULANA stopped without ending its last conversation: a crash.
  auto text = d_.memory.read_checkpoint();
  if (!text) return;
  auto c = checkpoint_from_json(*text);
  if (!c) {
    log::warn("conversation", "The unfinished conversation file could not be read; it is ignored.");
    d_.memory.remove_checkpoint();
    return;
  }
  log::info("conversation", "An unfinished conversation was found (ULANA stopped without ending it).");
  handle_unfinished(*c, LeftBy::Crash);
}

IEngineLogic::Result Conversation::on_characters_update(const CharactersUpdate& u) {
  // Facts about the characters present. The player is the one of the next conversation; the facts
  // and distances of participants are refreshed (near / far decisions, the next prompt). A different player during a
  // conversation is a switch, posted as PlayerChanged by the protocol, never applied here.
  // A trust is about the player character of the same update (the switch may apply later), else the current one.
  std::string update_player = player_name();
  for (const auto& f : u.characters)
    if (f.is_player && !trim(f.name).empty()) update_player = std::string(trim(f.name));
  bool new_player = false;
  for (const auto& f : u.characters) {
    if (f.is_player && phase_ == Phase::Idle) {
      last_player_ = f;
      new_player = true;
    }
    std::optional<std::size_t> i;
    if (!f.unique_id.empty()) i = find_member(f.unique_id);
    if (!i && !trim(f.name).empty()) i = find_member(f.name);
    if (!i) continue;
    auto& m = members_[*i];
    const bool was_player = m.facts.is_player;
    if (f.distance_m) m.facts.distance_m = f.distance_m;
    if (!f.race.empty()) m.facts.race = f.race;
    if (!f.voice_hint.empty()) m.facts.voice_hint = f.voice_hint;
    if (!f.trust.empty()) {
      m.facts.trust = f.trust;
      m.trust_for = update_player;
    }
    m.facts.is_player = was_player;
  }
  if (new_player) publish();
  return Result::done();
}

IEngineLogic::Result Conversation::on_game_saved(const GameSaved& s) {
  reports_saves_ = true;  // a game that reports saves (auto trimming)
  if (phase_ == Phase::Idle || phase_ == Phase::Ending) return Result::done();
  save_marks_.push_back({s.save_id, record("").lines.size()});
  log::info("conversation", "Game saved ({}): mark after line {}.", s.save_id, save_marks_.back().after_line);
  write_checkpoint();
  return Result::done();
}

IEngineLogic::Result Conversation::on_game_session(const GameSession& s) {
  reports_saves_ = reports_saves_ || s.reports_saves;
  const bool changed = s.session_id != session_;
  session_ = s.session_id;
  if (changed && phase_ != Phase::Idle && conv_session_ != s.session_id) {
    // The game loaded a save or quit to the menu: the conversation did not end in the game.
    log::info("conversation", "The game session changed: the conversation is left unfinished.");
    leave_unfinished(LeftBy::Reload);
  }
  // A load, the main menu, a new game: the history panel starts empty.
  if (changed) d_.overlay.history_clear();
  return Result::done();
}

IEngineLogic::Result Conversation::on_game_lost(const GameLost& l) {
  // The connection is gone: the history panel starts empty.
  if (phase_ == Phase::Idle) {
    d_.overlay.history_clear();
    return Result::ignored("No conversation is running.", codes::kNoConversation);
  }
  log::warn("conversation", "The game was lost{}: the conversation is left unfinished.",
            l.reason.empty() ? std::string() : " (" + l.reason + ")");
  leave_unfinished(LeftBy::Crash);
  d_.overlay.history_clear();
  return Result::done();
}

// ---- participants, reactions, vanilla lines, remember events ------------------------------

void Conversation::add_member(Member m) {
  // Names are unique in a conversation (callers refuse duplicates): no numbering any more.
  members_.push_back(std::move(m));
}

std::optional<std::size_t> Conversation::find_member(const std::string& who) const {
  std::vector<characters::Character> present;
  for (const auto& m : members_) present.push_back(m.character);
  return find_character(present, who, characters::normalize_id(who, d_.profile.id_rule));
}

bool Conversation::anything_said() const {
  return std::any_of(history_.begin(), history_.end(), [](const Line& l) { return !l.generated && l.kind != "system"; });
}

IEngineLogic::Result Conversation::on_add(const AddCharacter& a) {
  // One or more characters, in order, as one step; one result per character. The joins are events
  // that go with the next message: the characters present react once, never once per newcomer.
  std::vector<AckItem> items;
  std::vector<CharacterFacts> accepted;
  std::vector<std::string> accepted_names;  // folded: the one-name rule inside the list
  auto item = [&](const std::string& who, const char* code, std::string detail) {
    items.push_back({who, code, std::move(detail)});
  };
  const bool idle = phase_ == Phase::Idle;
  for (const auto& c : a.characters) {
    const std::string name(trim(c.name));
    if (name.empty()) {
      item(name, codes::kInvalid, "The character has no name.");
      continue;
    }
    if (!memory::name_refusal(name).empty()) {
      const Result r = refuse_name(name);
      item(name, codes::kInvalidName, r.why);
      continue;
    }
    if (c.is_player) {
      item(name, codes::kNotAllowed, "A player character joins by a player change.");
      continue;
    }
    if (!idle) {
      const std::string id = characters::normalize_id(c.unique_id, d_.profile.id_rule);
      bool already = false;
      if (!id.empty())
        for (const auto& m : members_)
          if (m.character.unique_id == id) already = true;
      if (already) {
        item(name, codes::kAlreadyIn, name + " is already in the conversation.");
        continue;
      }
    }
    const std::string folded = fold_name(name);
    const bool dup_in_list = std::find(accepted_names.begin(), accepted_names.end(), folded) != accepted_names.end();
    if (dup_in_list || (!idle && name_in_conversation(name))) {
      const Result r = refuse_duplicate(name);
      item(name, codes::kNamePresent, r.why);
      continue;
    }
    accepted.push_back(c);
    accepted_names.push_back(folded);
    item(name, codes::kDone, name + " joined the conversation.");
  }
  auto finish = [&](Result r) {
    r.items = items;
    if (r.kind == Result::Kind::Done && accepted.empty()) r = Result::ignored(items.empty() ? "Nobody to add." : items.front().detail,
                                                                              items.empty() ? codes::kInvalid : items.front().code);
    r.items = items;
    return r;
  };
  if (accepted.empty()) return finish(Result::done());
  if (idle) {
    // An add starts a conversation when none runs.
    // The last conversation is being saved (its memories go to the next one): the add waits for it and
    // starts the conversation then, instead of being refused (a mod may add right after connecting).
    if (summarizing_) return Result::defer();
    StartConversation s;
    s.characters = accepted;
    s.reason = a.reason;
    Result r = on_start(s);
    if (r.kind == Result::Kind::Done)
      for (const auto& c : accepted) {
        // The mod is told "conversation started" and "character added".
        nlohmann::json j;
        j["who"] = std::string(trim(c.name));
        j["reason"] = a.reason;
        send_game("character_added", j.dump());
      }
    if (r.kind != Result::Kind::Done) {
      for (auto& it : items)
        if (it.code == std::string(codes::kDone)) it = {it.who, r.code.empty() ? codes::kNotAllowed : r.code, r.why};
      if (r.kind == Result::Kind::Defer) return r;  // retried later as a whole
      accepted.clear();
      return finish(r);
    }
    return finish(r);
  }
  if (phase_ == Phase::Ending) {
    for (auto& it : items)
      if (it.code == std::string(codes::kDone)) it = {it.who, codes::kNotAllowed, "The conversation is ending."};
    accepted.clear();
    return finish(Result::ignored("The conversation is ending."));
  }
  for (const auto& c : accepted) {
    add_member(make_member(c, false));
    if (!c.trust.empty()) members_.back().trust_for = player_name();  // About the current player
    const std::string name = members_.back().character.name;
    // The reason is told to everyone as an event; it goes with the next message.
    events_.add_event(part("event_joins", {{"name", name}, {"reason", a.reason}}));
    log::info("conversation", "{} joins the conversation{}.", name, a.reason.empty() ? std::string() : " (" + a.reason + ")");
    nlohmann::json j;
    j["who"] = name;
    j["reason"] = a.reason;
    send_game("character_added", j.dump());
  }
  publish();
  return finish(Result::done());
}

IEngineLogic::Result Conversation::on_remove(const RemoveCharacter& r) {
  // One or more characters as one step; the others react once; a list that leaves no NPC ends
  // the conversation once, with the request's reason.
  std::vector<AckItem> items;
  if (phase_ == Phase::Idle || phase_ == Phase::Ending) {
    const char* code = phase_ == Phase::Idle ? codes::kNoConversation : codes::kNotAllowed;
    const std::string why = phase_ == Phase::Idle ? "No conversation is running." : "The conversation is ending.";
    for (const auto& w : r.who) items.push_back({w, code, why});
    Result res = Result::ignored(why, code);
    res.items = items;
    return res;
  }
  const std::string reason = r.uppercase ? memory::to_upper_utf8(collapse_whitespace(r.reason)) : collapse_whitespace(r.reason);
  std::vector<std::string> leaving;  // base names, in order
  for (const auto& w : r.who) {
    const auto i = find_member(w);
    if (!i) {
      items.push_back({w, codes::kNotIn, w + " is not a participant."});
      continue;
    }
    if (members_[*i].is_player) {
      items.push_back({w, codes::kNotAllowed, "The player character cannot be removed."});
      continue;
    }
    const std::string name = members_[*i].character.name;
    if (std::find(leaving.begin(), leaving.end(), name) != leaving.end()) {
      items.push_back({w, codes::kNotIn, name + " is already leaving."});
      continue;
    }
    leaving.push_back(name);
    items.push_back({w, codes::kDone, name + " left the conversation."});
  }
  if (leaving.empty()) {
    Result res = Result::ignored(items.empty() ? "Nobody to remove." : items.front().detail,
                                 items.empty() ? codes::kInvalid : items.front().code);
    res.items = items;
    return res;
  }
  for (const auto& name : leaving) {
    nlohmann::json j;
    j["who"] = name;
    j["reason"] = reason;
    send_game("character_removed", j.dump());
  }
  if (npc_indexes().size() <= leaving.size()) {
    // Nobody else stays: the conversation ends once, with the request's reason.
    for (const auto& name : leaving)
      if (const auto i = find_member(name); i && !reason.empty()) closing_[members_[*i].character.base_name].push_back(reason);
    stop_everything();
    finish_end(reason);
    Result res = Result::done();
    res.why = "The conversation ended.";
    res.items = items;
    return res;
  }
  for (std::size_t k = 0; k < leaving.size(); ++k) {
    const auto i = find_member(leaving[k]);
    if (!i) continue;
    const bool last = k + 1 == leaving.size();  // the others react once, after the last one left
    remove_member(*i, reason, part("event_leaves", {{"name", leaving[k]}, {"reason", r.reason}}), last);
  }
  Result res = Result::done();
  res.items = items;
  return res;
}

void Conversation::remove_member(std::size_t i, const std::string& reason, const std::string& leave_event, bool react) {
  const auto st = settings();
  // A reply streams with the speakers it started with: it stops before anyone leaves.
  if (phase_ == Phase::NpcTurn) stop_everything();
  Member leaver = members_[i];
  // Its memory: the conversation so far, held events, then the reason as its closing event.
  if (saving(st)) {
    auto rec = record(reason);
    std::map<std::string, std::vector<std::string>> closing;
    if (!reason.empty()) closing[leaver.character.base_name].push_back(reason);
    std::vector<prompts::PromptCharacter> pcs;
    for (const auto& m : members_) {
      prompts::PromptCharacter pc;
      pc.character = m.character;
      pc.is_player = m.is_player;
      pcs.push_back(std::move(pc));
    }
    const std::string identities = prompts::character_identities(pcs, d_.parts, st.common);
    d_.summarizer.set_context(st.common, st.summary_conn.base_url.empty() ? st.conn : st.summary_conn, st.summary);
    const std::string base = leaver.character.base_name;
    auto job = [this, rec = std::move(rec), identities, closing = std::move(closing), base] {
      d_.summarizer.save_conversation(d_.memory, rec, identities, closing, {base});
    };
    if (d_.background) d_.background(std::move(job));
    else job();
  }

  members_.erase(members_.begin() + std::ptrdiff_t(i));
  log::info("conversation", "{} leaves the conversation{}.", leaver.character.name, reason.empty() ? std::string() : " (" + reason + ")");
  publish();
  if (react) {
    // The others hear it and may react: at once on the player's turn, else after the reply.
    events_.queue_reaction(leave_event, false);
    if (phase_ == Phase::PlayerTurn || phase_ == Phase::NpcTurn) start_reaction();
  } else {
    events_.add_event(leave_event);  // the caller moves the turn on
  }
}

IEngineLogic::Result Conversation::on_reaction(const NpcReaction& r) {
  if (phase_ == Phase::Idle) return Result::ignored("No conversation is running.", codes::kNoConversation);
  if (phase_ == Phase::Ending) return Result::ignored("The conversation is ending.");
  const std::string text(trim(r.text));
  events_.queue_reaction(text.empty() ? std::string() : part("event_line", {{"text", text}}), r.interrupt);
  if (d_.mic) d_.mic->cancel_listening();  // a reaction stops a mic wait
  if (phase_ == Phase::PlayerTurn) {
    start_reaction();
  } else if (r.interrupt && !dismissing_) {
    // The current reply is cut (audio too) and the reaction starts now.
    log::info("conversation", "A reaction interrupts the reply.");
    stop_everything();
    start_reaction();
  }
  return Result::done();
}

IEngineLogic::Result Conversation::on_interrupt(const InterruptSpeech& i) {
  if (phase_ == Phase::Idle) return Result::ignored("No conversation is running.", codes::kNoConversation);
  if (phase_ == Phase::Ending) return Result::ignored("The conversation is ending.");
  if (phase_ != Phase::NpcTurn) return Result::ignored("Nothing is being said.");
  // The reply ends where it is. What was heard stays in the history (a line enters it when heard); the
  // lines not said yet and the rest of the model's reply are dropped. The conversation goes on: the player's turn.
  log::info("conversation", "The game interrupts the reply{}.", i.reason.empty() ? std::string() : " (" + i.reason + ")");
  stop_everything();
  events_.hold_reaction();  // no reaction starts meanwhile: the game just stopped the speech
  const std::string reason(trim(i.reason));
  if (!reason.empty()) events_.add_event(part("event_line", {{"text", reason}}));
  maybe_end_turn();
  publish();
  return Result::done();
}

void Conversation::start_reaction() {
  const auto st = settings();
  std::vector<std::string> names;
  for (const int n : npc_indexes()) names.push_back(members_[std::size_t(n)].character.name);
  const std::string nudge = part("nudge", {{"names", prompts::join_list(names, d_.parts)}});
  retried_ = false;
  Line l;
  l.id = next_line_id_++;
  l.kind = "reaction";
  l.switch_to = std::move(switch_to_);
  switch_to_.clear();
  l.events_before = events_.take_for_reaction(st.max_count_events, nudge);
  l.epoch = epoch_;
  add_history(l);
  request_reply();
}

IEngineLogic::Result Conversation::on_vanilla(const VanillaLine& v) {
  if (phase_ == Phase::Idle) return Result::ignored("No conversation is running.", codes::kNoConversation);
  const std::string text(trim(v.text));
  if (text.empty()) return Result::ignored("The line is empty.");
  const auto i = find_member(v.speaker);
  if (!i) return Result::ignored(v.speaker + " is not a participant.", codes::kSpeakerNotIn);
  // In the history, the prompt and the record; not voiced, not subtitled again.
  const Member& m = members_[*i];
  Line l;
  l.id = next_line_id_++;
  l.speaker_key = m.character.key;
  l.speaker_name = m.character.name;
  l.was_player = m.is_player;
  l.kind = "vanilla";
  l.text = text;
  l.epoch = epoch_;
  add_history(l);
  publish();
  return Result::done();
}

IEngineLogic::Result Conversation::on_remember(const RememberEvent& r) {
  const std::string text = memory::remember_text(r.text, r.uppercase);
  std::vector<std::string> names;
  for (const auto& n : r.names) {
    if (trim(n).empty()) continue;
    if (!memory::name_refusal(trim(n)).empty()) {  // no memory folder for a refused name
      log::warn("conversation", "{} The event is not remembered by it.", memory::name_refusal(trim(n)));
      continue;
    }
    names.emplace_back(trim(n));
  }
  if (trim(text).empty() || names.empty()) return Result::ignored("Nothing to remember.");
  // A participant of a conversation where something was said holds it until the summary;
  // anyone else remembers it now.
  std::vector<std::string> now;
  for (const auto& n : names) {
    const auto i = phase_ == Phase::Idle || phase_ == Phase::Ending ? std::nullopt : find_member(n);
    if (i && anything_said()) d_.memory.hold_event(members_[*i].character.base_name, text, id_, record("").lines.size());
    else now.push_back(i ? members_[*i].character.base_name : n);
  }
  if (now.size() < names.size()) write_checkpoint();  // an event was held
  if (!now.empty()) {
    const auto st = settings();
    d_.summarizer.set_context(st.common, st.summary_conn.base_url.empty() ? st.conn : st.summary_conn, st.summary);
    auto job = [this, now, text] { memory::remember_now(d_.memory, d_.summarizer, now, text); };
    if (d_.background) d_.background(std::move(job));
    else job();
  }
  return Result::done();
}

// ---- switching -------------------------------------------------------------------------------

IEngineLogic::Result Conversation::on_player_changed(const PlayerChanged& p) {
  CharacterFacts f = p.new_player;
  f.is_player = true;
  if (trim(f.name).empty()) return Result::ignored("The new player character has no name.");
  if (!memory::name_refusal(trim(f.name)).empty()) return refuse_name(std::string(trim(f.name)));
  if (phase_ == Phase::Idle || phase_ == Phase::Ending) {
    last_player_ = f;  // the player of the next conversation
    publish();
    return Result::done();
  }
  // Debounced; only the last stable character applies.
  PlayerChanged pc = p;
  pc.new_player = f;
  pending_switch_ = pc;
  if (switch_timer_) d_.engine.cancel_timer(switch_timer_);
  switch_timer_ = 0;
  const auto delay = std::chrono::milliseconds(std::llround(std::max(0.0, settings().switch_debounce_s) * 1000));
  if (delay.count() == 0) {
    apply_switch();
  } else {
    switch_timer_ = d_.engine.schedule_in(delay, [this] {
      switch_timer_ = 0;
      apply_switch();
    });
  }
  return Result::done();
}

void Conversation::apply_switch() {
  if (!pending_switch_) return;
  const PlayerChanged p = *pending_switch_;
  pending_switch_.reset();
  if (phase_ == Phase::Idle || phase_ == Phase::Ending) return;
  const auto st = settings();
  const int pi = player_index();
  std::optional<std::size_t> idx;
  if (!p.new_player.unique_id.empty()) idx = find_member(p.new_player.unique_id);
  bool same_name_other = false;
  if (!idx) {
    idx = find_member(p.new_player.name);
    // Another character with a name already in the conversation (both ids
    // known and different) cannot join (one name, one character): handled as a far switch, the game told why.
    if (idx && !p.new_player.unique_id.empty() && !members_[*idx].facts.unique_id.empty() &&
        characters::normalize_id(members_[*idx].facts.unique_id, d_.profile.id_rule) !=
            characters::normalize_id(p.new_player.unique_id, d_.profile.id_rule)) {
      same_name_other = true;
      idx.reset();
    }
  }
  const bool near = switch_is_near(p.new_player, p.is_near, st.earshot_distance_m, st.switch_default_near);
  const SwitchKind kind = same_name_other ? SwitchKind::Far : decide_switch(idx && int(*idx) == pi, idx.has_value(), near);
  if (kind == SwitchKind::None) return;
  if (kind == SwitchKind::Far) {
    if (same_name_other)
      end_detail_ = p.new_player.name + " has the name of another character in the conversation: it ends (one name, one character).";
    // Far from the conversation: it ends at once, without a reason, and is saved.
    log::info("conversation", "{} is far from the conversation: it ends.", p.new_player.name);
    stop_everything();
    if (d_.mic) d_.mic->cancel_listening();
    finish_end("");
    return;
  }
  const std::string old_player = player_name();
  // Everything made with the old roles goes; the next turn starts from a fresh request.
  ++epoch_;
  if (reply_) reply_->cancel();
  reply_.reset();
  parser_.reset();
  queued_line_.reset();
  interrupting_ = false;
  if (d_.mic) d_.mic->cancel_listening();  // the old player's pending input
  if (pi >= 0) {
    members_[std::size_t(pi)].is_player = false;
    members_[std::size_t(pi)].facts.is_player = false;
  }
  if (kind == SwitchKind::Swap) {
    members_[*idx].is_player = true;
    members_[*idx].facts.is_player = true;
  } else {
    // Steps in as the player (a character who had left comes back).
    add_member(make_member(p.new_player, true));
    idx = members_.size() - 1;
  }
  const std::string new_key = members_[*idx].character.key;
  const std::string new_player = members_[*idx].character.name;
  ever_player_.insert(new_key);
  if (!st.switch_keep_other_lines) {
    const bool speaking = !in_flight_.empty();
    in_flight_.clear();
    if (speaking) d_.voice.stop();
    d_.overlay.clear_subtitle();
  } else {
    // Only the new player's own queued lines go; the others' are kept.
    bool dropped = false;
    for (auto it = in_flight_.begin(); it != in_flight_.end();) {
      if (it->second.line.speaker_key == new_key) {
        it = in_flight_.erase(it);
        dropped = true;
      } else {
        ++it;
      }
    }
    if (dropped) {
      d_.voice.stop(new_player);
      nlohmann::json j;
      j["who"] = new_player;
      send_game("stop_speech", j.dump());
    }
  }
  log::info("conversation", "{}: {} -> {}", kind == SwitchKind::Swap ? "Swap" : "Steps in", old_player, new_player);
  reminder_due_ = st.switch_reminder;
  {
    nlohmann::json j;
    j["old_player"] = old_player;
    j["new_player"] = new_player;
    send_game("player_changed", j.dump());
  }
  // A switch never makes the characters react, and the new player has the turn (after the kept
  // lines, if any). A swap between two participants is no event at all (the prompt's roles say who is who); a
  // character stepping in is an event for the next message.
  if (kind != SwitchKind::Swap) {
    std::vector<std::string> names;
    for (const int n : npc_indexes()) names.push_back(members_[std::size_t(n)].character.name);
    events_.add_event(part("switch_steps_in", {{"new_player", new_player}, {"names", prompts::join_list(names, d_.parts)}}));
  }
  switch_to_ = new_player;
  publish();
  if (in_flight_.empty()) to_player_turn();
  else phase_ = Phase::NpcTurn;  // the kept lines play first
}

// ---- outputs -------------------------------------------------------------------------------------

void Conversation::set_status(Status s, const std::string& who) {
  status_.status = s;
  status_.who = who;
  switch (s) {
    case Status::Idle: status_.text = ""; break;
    case Status::Starting: status_.text = "Starting..."; break;
    case Status::Thinking: status_.text = who + " is thinking..."; break;
    case Status::Speaking: status_.text = who + " is speaking"; break;
    case Status::YourTurn: status_.text = "Your turn"; break;
    case Status::Listening: status_.text = "Listening..."; break;
    case Status::Summarizing: status_.text = "Saving memories..."; break;
    case Status::Ending: status_.text = "Ending the conversation..."; break;
  }
  d_.overlay.status(status_);
}

void Conversation::add_history(const Line& l) {
  history_.push_back(l);
  HistoryEntry h;
  h.kind = l.kind == "narration" ? HistoryEntry::Kind::Narration
           : l.kind == "vanilla" ? HistoryEntry::Kind::Vanilla
                                 : HistoryEntry::Kind::Line;
  h.speaker = l.speaker_name;
  h.text = l.text;
  for (const auto& e : l.events_before) {
    HistoryEntry ev{HistoryEntry::Kind::Event, "", e};
    d_.overlay.history(ev);
    shown_.push_back(ev);
  }
  if (!h.text.empty()) {  // a reaction turn has only its events; nothing to show for the line itself
    d_.overlay.history(h);
    shown_.push_back(h);
  }
  if (shown_.size() > kSnapshotHistory) shown_.erase(shown_.begin(), shown_.end() - kSnapshotHistory);
}

void Conversation::publish() {
  EngineSnapshot s;
  s.running = phase_ != Phase::Idle;
  s.status = status_;
  s.participants = participant_names();
  s.player = player_name();
  if (const int pi = player_index(); pi >= 0) s.player_facts = members_[std::size_t(pi)].facts;
  else s.player_facts = last_player_;
  s.world = to_utf8(d_.memory.world_dir().filename());
  s.history = shown_;
  s.summarizing = summarizing_;
  s.version = ++version_;
  d_.engine.publish(std::move(s));
}

void Conversation::send_game(const std::string& type, const std::string& json) {
  if (d_.game) d_.game->send(GameCommand{type, json});
}

}  // namespace ulana::engine
