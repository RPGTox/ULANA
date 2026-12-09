// Conversation state machine. The engine logic: it owns every piece of conversation state
// and runs on the engine thread only.
//
//   idle --start--> npc_turn (greeting, one-on-one) | player_turn
//   npc_turn: requesting -> streaming -> speaking -> [stream done and last line finished] -> player_turn
//   player_turn --player_line--> npc_turn            (pending events joined to the line)
//   npc_turn --player_line--> interruption (allow_interruption) or waits for the turn (one line)
//   any --end / end keyword--> ending -> record + summary on a worker -> idle
//
// Waits (the model, the voices) are states, never blocking calls. A line enters the history when
// its voice line starts; lines under 3 characters are not spoken; system lines (goodbye, error
// line) never enter the history.
#pragma once

#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "core/characters/character.hpp"
#include "core/characters/character_list.hpp"
#include "core/characters/lore.hpp"
#include "core/engine/engine.hpp"
#include "core/engine/actions.hpp"
#include "core/engine/checkpoint.hpp"
#include "core/engine/context_filter.hpp"
#include "core/engine/context_store.hpp"
#include "core/engine/events.hpp"
#include "core/engine/recovery.hpp"
#include "core/engine/sinks.hpp"
#include "core/games/profile.hpp"
#include "core/llm/llm_client.hpp"
#include "core/llm/llm_session.hpp"
#include "core/llm/sentence_stream.hpp"
#include "core/memory/memory_store.hpp"
#include "core/memory/summarizer.hpp"
#include "core/prompts/prompt_builder.hpp"
#include "core/prompts/prompt_parts.hpp"
#include "core/prompts/token_estimate.hpp"

namespace ulana::engine {

// What the conversation reads from the settings, taken at the start of a
// conversation and before each reply.
struct ConversationSettings {
  std::string player_name = "Player";  // the player when no source names one (panel, runner)
  bool player_speaks_first = false;
  bool allow_interruption = true;
  std::vector<std::string> end_keywords{"goodbye", "bye", "good-bye", "good bye", "good-by", "good by", "good to buy"};
  int number_words_tts = 3;
  int max_sentences_single = 4;
  int max_sentences_multi = 12;
  llm::NarrationHandling narration = llm::NarrationHandling::Cut;
  std::string narration_start = "*([", narration_end = "*)]", speech_start = "\"", speech_end = "\"";
  bool greeting_filter = false;
  int max_count_events = 5;  // 0 = every event
  // Switching.
  double switch_debounce_s = 1.0;
  bool switch_reminder = true;
  bool switch_keep_other_lines = false;
  bool switch_default_near = true;  // switch_unknown_distance
  double earshot_distance_m = 100;
  // Memories: off = existing memories are still read, but nothing of the
  // conversation is written (no record, no summary). Radiant: read when radiant conversations exist.
  bool save_memories_one_on_one = true;  // one switch per conversation type
  bool save_memories_group = true;
  // "When memories are too long": false = condense (summarizer); true = end the conversation
  // when an NPC's memories plus the conversation so far pass memory_end_tokens.
  bool memory_end_mode = false;
  int memory_end_tokens = 2900;
  // LLM: "Turn thinking off" appends the part "thinking_off" to the system message of every request.
  bool thinking_off = true;  // on by default
  // Unfinished conversations: "on" / "off" (experimental, off by default).
  std::string save_aware_trimming = "off";
  // Actions: "all", or identifiers separated by commas.
  std::string active_actions = "all";
  bool crash_recovery = false;
  bool save_memories_radiant = true;
  // What the connected game mod can do (hello.capabilities). Not settings of the user.
  bool game_context = false;                              // request_context before each model call
  int context_wait_ms = 300;                              // How long a model call waits for the answer
  std::optional<std::vector<std::string>> game_actions;   // Actions the mod performs (nullopt: no mod)
  std::vector<std::string> game_react_defaults;           // Event kinds the mod declared with react: true
  // Which character context blocks reach the prompt (inactive without a mod that declared context).
  ContextFilter context_filter;
  // The user's choices behind it: the character and world context keys switched off.
  std::string context_off_player, context_off_npcs, context_off_world;
  // Event kinds the participants react to ("default": the mod's react: true kinds).
  std::string reacting_events = "default";
  // Events from external mods (game_event with source) are used; off: ignored:external_off.
  bool external_events = true;

  llm::Connection conn;
  llm::Connection summary_conn;  // empty base_url: the conversation's connection
  int retries = 2;
  std::chrono::milliseconds retry_wait{1000};
  int context_size = 8192;

  prompts::Vars common;  // game, game_name, world_name, language
  memory::SummarySettings summary;
};

struct ConversationDeps {
  Engine& engine;
  llm::ILlmClient& llm;
  prompts::PromptParts& parts;
  const prompts::TokenCounter& tokens;
  const GameProfile& profile;
  memory::MemoryStore& memory;
  memory::Summarizer& summarizer;
  IVoiceSink& voice;
  IOverlaySink& overlay;
  characters::CharacterList* characters = nullptr;  // null: nobody is matched (generic bios)
  characters::Lore* lore = nullptr;
  IGameSink* game = nullptr;
  IMicControl* mic = nullptr;
  std::function<ConversationSettings()> settings = nullptr;  // null: defaults
  const std::vector<Action>* actions = nullptr;              // loaded actions; null: none
  // Runs blocking work (summaries) off the engine thread; null: inline (tests).
  std::function<void(std::function<void()>)> background = nullptr;
};

struct Line {
  std::uint64_t id = 0;
  std::string speaker_key, speaker_name;
  bool was_player = false;
  std::string kind = "speech";  // speech / narration / reaction (events only) / switch / vanilla / system
  std::string text;
  std::vector<std::string> events_before;
  std::vector<std::string> actions;
  std::uint64_t epoch = 0;
  bool generated = false;  // made by ULANA for the model (greeting): not in the record or the summary
  std::string switch_to;   // the first line after a switch: the new player (records: who leads from here)
  bool summarized = false; // already saved by a context-full reload: never in a record again
};

// A player line longer than this (characters, not bytes) is cut, with a notice.
inline constexpr std::size_t kMaxPlayerLineChars = 1000;

class Conversation final : public IEngineLogic {
 public:
  enum class Phase { Idle, NpcTurn, PlayerTurn, Ending };

  explicit Conversation(ConversationDeps deps);
  ~Conversation() override;

  Result handle(const Request& r) override;
  void arrived(const Request& r) override;

  // Engine thread (tests read them after run_until_idle()).
  Phase phase() const { return phase_; }
  bool summarizing() const { return summarizing_; }
  const std::vector<Line>& history() const { return history_; }
  std::vector<std::string> participant_names() const;  // NPCs, in order
  std::string player_name() const;

 private:
  std::string end_detail_;  // Why the conversation ended, for the game (conversation_ended.detail)
  // A model call waits up to context_wait_ms for the game's context_update.
  bool context_asked_ = false;
  std::uint64_t context_timer_ = 0;
  void resume_after_context();
  struct Member {
    characters::Character character;
    CharacterFacts facts;
    bool is_player = false;
    std::string trust_for;  // The player character facts.trust is about (it applies only while they play)
  };
  struct InFlight {
    Line line;
    bool system = false;  // goodbye / error line: never in the history
    bool started = false;
    bool subtitle_pending = false;  // started in the game, not heard yet: the subtitle waits (LineEventIn::Heard)
    bool history_pending = false;   // the same: the line enters the history (and does its actions) once heard
  };

  Result on_start(const StartConversation& s);
  Result refuse_name(const std::string& name);  // logged, told on screen, ignored with the reason
  Result refuse_duplicate(const std::string& name);  // Same name as a participant or the player
  bool name_in_conversation(const std::string& name) const;
  Result on_player_line(const PlayerLine& p);
  Result on_end(const EndConversation& e);
  Result on_event(const GameEvent& e);
  Result on_line_event(const LineEventIn& e);
  Result on_listen(const ListenState& l);
  Result on_add(const AddCharacter& a);
  Result on_characters_update(const CharactersUpdate& u);  // Facts of the characters present
  Result on_remove(const RemoveCharacter& r);
  Result on_reaction(const NpcReaction& r);
  Result on_interrupt(const InterruptSpeech& i);
  Result on_vanilla(const VanillaLine& v);
  Result on_remember(const RememberEvent& r);
  Result on_player_changed(const PlayerChanged& p);
  Result on_game_saved(const GameSaved& s);
  Result on_game_session(const GameSession& s);
  Result on_game_lost(const GameLost& l);
  Result on_action_result(const ActionResult& r);
  Result on_context_update(const ContextUpdate& u);

  // Actions.
  std::vector<const Action*> enabled_now(const ConversationSettings& st) const;
  const Action* find_action(std::string_view identifier) const;
  // A character did these actions: built-ins wait for the end of the reply, the others go to the game.
  void perform_actions(const std::string& speaker_key, const std::vector<std::string>& ids, const std::string& line);
  // After a reply: a built-in "leave" removes its character, "end" ends the conversation. True when
  // the turn went on elsewhere (a reaction, the end).
  bool apply_builtin_actions();
  void apply_switch();  // after the debounce delay

  ConversationSettings settings() const;
  Member make_member(const CharacterFacts& f, bool is_player);
  // Adds a member with a numbered name when its name is taken.
  void add_member(Member m);
  std::optional<std::size_t> find_member(const std::string& who) const;
  bool anything_said() const;  // a talk line exists (remember events are held only then)
  // Characters list edits apply at the next reply; race and gender stay as first loaded.
  void refresh_members();
  int player_index() const;
  int last_npc_index() const;
  std::vector<int> npc_indexes() const;
  bool is_group() const { return npc_indexes().size() >= 2; }
  // "Save memories" for this conversation's type.
  bool saving(const ConversationSettings& st) const { return is_group() ? st.save_memories_group : st.save_memories_one_on_one; }
  // end_conversation mode: true (and the conversation ended) when a character's memories are full.
  bool end_if_memories_full(const ConversationSettings& st);

  // Turns.
  void request_reply(bool retry = false);
  void on_tokens(const std::string& text);
  void on_reply_done(const llm::ReplyStream::Outcome& o);
  // The reply is over (or cut by the parser): an invalid one is asked again once.
  void finish_reply(const llm::ReplyStream::Outcome* failed);
  void speak_sentences(const std::vector<llm::ParsedSentence>& sentences);
  void speak(Line line, bool system, bool interrupting = false);
  void maybe_end_turn();
  void to_player_turn();
  void accept_player_line(const std::string& text);
  void start_reaction();
  void stop_everything();  // stream, queued and playing lines
  // A character leaves a conversation that goes on: its memory gets the conversation so far and its
  // closing event; the others hear `leave_event` as a reaction.
  void remove_member(std::size_t i, const std::string& reason, const std::string& leave_event, bool react);

  // End.
  bool ends_conversation(const std::string& text, std::optional<int>* dismissed) const;
  void end_with_goodbye(int speaker, const std::string& reason);
  void finish_end(const std::string& reason);

  // Outputs.
  void set_status(Status s, const std::string& who = "");
  void add_history(const Line& l);
  void publish();
  void send_game(const std::string& type, const std::string& json);
  // The player's line for the game (the app adds the voice when the game plays it).
  void send_player_line(const Line& l);
  std::string part(std::string_view id, prompts::Vars vars);

  // Unfinished conversations.
  bool trimming_on(const ConversationSettings& st) const;
  std::string identities_now(const ConversationSettings& st);
  Checkpoint checkpoint_now(const ConversationSettings& st);
  void write_checkpoint();
  // The game reloaded / quit / was lost, or ULANA crashed: plan, log, summarize what is kept on a
  // worker (a new conversation waits for it), delete the checkpoint.
  void handle_unfinished(const Checkpoint& c, LeftBy how);
  void leave_unfinished(LeftBy how);  // the running conversation is left unfinished now
  void recover_at_start();
  void reset_to_idle();
  // Context full: the last NPC says the collecting-thoughts line, the conversation so
  // far is saved for everyone, then the history is cut to the newest lines within 10 % of the context.
  void start_reload(const ConversationSettings& st);
  void cut_history(const ConversationSettings& st);

  prompts::PromptInput prompt_input(const ConversationSettings& s);
  memory::ConversationRecord record(const std::string& reason) const;

  ConversationDeps d_;
  Phase phase_ = Phase::Idle;
  bool summarizing_ = false;
  std::string id_;
  std::vector<Member> members_;  // in join order, the player included
  std::vector<Line> history_;
  EventQueue events_;
  bool interrupting_ = false;               // the next player line goes with "Interrupting..."
  std::optional<std::string> queued_line_;  // a player line waiting for the turn (max one)
  std::map<std::string, std::vector<std::string>> closing_;  // closing memory events by base name
  std::optional<std::size_t> dismissing_;   // a member saying goodbye before it leaves
  // Switching.
  std::optional<PlayerChanged> pending_switch_;
  Engine::TimerId switch_timer_ = 0;
  std::string switch_to_;                   // the next reaction answers a switch to this player
  bool reminder_due_ = false;               // the next prompt ends with the switch reminder
  bool retried_ = false;                    // this turn's reply was already asked again
  std::optional<CharacterFacts> last_player_;  // reported while no conversation runs
  std::set<std::string> ever_player_;       // keys of the characters who were the player (records)
  std::string last_prompt_text_;            // logged with guard cases
  std::map<std::uint64_t, InFlight> in_flight_;
  std::shared_ptr<llm::ReplyStream> reply_;
  std::unique_ptr<llm::SentenceStream> parser_;
  bool reply_spoke_ = false;  // the current reply produced a line
  std::uint64_t next_line_id_ = 1;
  std::uint64_t epoch_ = 0;
  std::string ending_reason_;
  StatusInfo status_;
  std::vector<HistoryEntry> shown_;  // snapshot history
  std::uint64_t version_ = 0;
  // Game session and saves.
  std::string session_;       // last session the game reported
  std::string conv_session_;  // session the running conversation started in
  bool reports_saves_ = false;
  std::vector<SaveMark> save_marks_;
  bool reloading_ = false;  // a context-full reload is saving the conversation so far
  ContextStore context_;  // what the game tells about the characters and the world
  void store_inline_context(const std::vector<CharacterFacts>& facts);
  std::optional<std::string> builtin_end_;                          // reason of a built-in end
  std::vector<std::pair<std::string, std::string>> builtin_leaves_;  // member key, reason
};

const char* phase_name(Conversation::Phase p);

// End keywords (fixed on purpose): text and keywords are cleaned the same way (punctuation
// removed, lowercased, spaces collapsed), so "good-bye" and multi-word keywords match as words.
std::vector<std::string> keyword_words(std::string_view text);
bool has_end_keyword(std::string_view text, const std::vector<std::string>& keywords);

}  // namespace ulana::engine
