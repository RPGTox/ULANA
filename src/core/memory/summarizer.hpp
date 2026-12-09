// Summaries and condensing.
// The summary input is a readable transcript (one `summary_transcript_line` per line, events in the
// narration markers). Answers get replacements
// ("the assistant" -> NPC, "the user" -> player) and whitespace collapsing. 3 attempts on errors and
// empty answers, then the user is told. Blocking: run on a worker.
#pragma once

#include <functional>
#include <map>
#include <string>
#include <vector>

#include "core/llm/llm_client.hpp"
#include "core/memory/memory_store.hpp"
#include "core/prompts/prompt_parts.hpp"
#include "core/prompts/token_estimate.hpp"

namespace ulana::memory {

// The replacements above + whitespace collapsing.
std::string clean_summary(std::string_view summary, std::string_view npc_name, std::string_view player_name);

struct SummarySettings {
  int min_messages = 5;          // min_messages_to_remember
  int max_memory_tokens = 1400;  // condensing limit = min(this, 30 % of the context)
  bool condense = true;          // false: "When memories are too long" = end_conversation, never condensed
  int context_size = 8192;
  int attempts = 3;
  std::chrono::milliseconds retry_wait{5000};
};

class Summarizer {
 public:
  using Notify = std::function<void(const std::string&)>;
  Summarizer(llm::ILlmClient& client, prompts::PromptParts& parts, const prompts::TokenCounter& tokens, Notify notify = nullptr);

  // Talk messages of a record: each run of lines by one speaker (events and system lines excluded).
  static int talk_count(const ConversationRecord& r);
  std::string transcript(const ConversationRecord& r);

  // Common prompt variables (game, game_name, language...) and the connection to use.
  void set_context(prompts::Vars common, llm::Connection conn, SummarySettings settings);

  // One summary for the record ("" when too short or when every attempt failed).
  std::string summarize(const ConversationRecord& r, const std::string& character_identities);
  // Condensed memory of `name` when it is over its limit, else the entries unchanged.
  std::vector<std::string> condense_if_needed(std::vector<std::string> entries, const std::string& name,
                                              const std::string& player_name, const std::string& character_identities);
  int memory_limit() const;

  // End of a conversation: the summary goes to every participant's memory (player included),
  // then each one's closing / held events; memories condensed when too long; the record saved
  // (summarized when a summary was written); held events released.
  struct SaveResult {
    bool summarized = false;
    std::string summary;
  };
  // `only`: write to these participants only (a character leaving a running conversation).
  SaveResult save_conversation(MemoryStore& store, ConversationRecord record, const std::string& character_identities,
                               const std::map<std::string, std::vector<std::string>>& closing_events = {},
                               const std::vector<std::string>& only = {});

 private:
  std::string ask(const std::string& system, const std::string& user, const std::string& tag);

  llm::ILlmClient& client_;
  prompts::PromptParts& parts_;
  const prompts::TokenCounter& tokens_;
  Notify notify_;
  prompts::Vars common_;
  llm::Connection conn_;
  SummarySettings settings_;
};

}  // namespace ulana::memory
