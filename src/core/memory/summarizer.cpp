#include "core/memory/summarizer.hpp"

#include <algorithm>
#include <cmath>

#include "core/llm/llm_session.hpp"
#include "core/log/log.hpp"
#include "core/memory/condenser.hpp"
#include "core/prompts/prompt_builder.hpp"
#include "core/text.hpp"

namespace ulana::memory {

std::string clean_summary(std::string_view summary, std::string_view npc_name, std::string_view player_name) {
  std::string s(summary);
  s = replace_all(s, "The assistant", npc_name);
  s = replace_all(s, "the assistant", npc_name);
  s = replace_all(s, "an assistant", npc_name);
  s = replace_all(s, "an AI assistant", npc_name);
  std::string cap(player_name);
  if (!cap.empty() && cap[0] >= 'a' && cap[0] <= 'z') cap[0] = char(cap[0] - 'a' + 'A');
  s = replace_all(s, "The user", cap);
  s = replace_all(s, "the user", player_name);
  return collapse_whitespace(s);
}

Summarizer::Summarizer(llm::ILlmClient& client, prompts::PromptParts& parts, const prompts::TokenCounter& tokens, Notify notify)
    : client_(client), parts_(parts), tokens_(tokens), notify_(std::move(notify)) {}

void Summarizer::set_context(prompts::Vars common, llm::Connection conn, SummarySettings settings) {
  common_ = std::move(common);
  conn_ = std::move(conn);
  settings_ = settings;
}

int Summarizer::talk_count(const ConversationRecord& r) {
  int n = 0;
  std::string last;
  bool in_run = false;
  for (const auto& l : r.lines) {
    if (l.kind == "system" || l.kind == "switch") continue;
    if (l.kind == "event") {  // a reaction (events only) is a message of its own
      if (!in_run || !last.empty()) ++n;
      last.clear();
      in_run = true;
      continue;
    }
    if (!in_run || l.speaker != last) ++n;
    last = l.speaker;
    in_run = true;
  }
  return n;
}

std::string Summarizer::transcript(const ConversationRecord& r) {
  const auto markers = prompts::part_lines(parts_, "narration_markers");
  const std::string open = markers.size() > 0 ? markers[0] : "", close = markers.size() > 1 ? markers[1] : "";
  const auto allowed = prompts::allowed_variables("summary_transcript_line");
  std::string out;
  for (const auto& l : r.lines) {
    if (l.kind == "system" || l.kind == "switch") continue;
    std::string line;
    if (l.kind == "event") {
      line = open + l.text + close;
    } else {
      const std::string text = l.kind == "narration" ? open + l.text + close : l.text;
      prompts::Vars v{{"speaker", l.speaker}, {"text", text}};
      for (const auto& [k, val] : common_) v.emplace(k, val);
      line = prompts::render(parts_.text("summary_transcript_line"), v, prompts::RenderMode::Send, &allowed).text;
    }
    out += (out.empty() ? "" : "\n") + line;
  }
  // Removals and the end reason are given to the summary.
  for (const auto& [name, why] : r.removed)
    if (!why.empty()) out += "\n" + open + name + ": " + why + close;
  if (!r.end_reason.empty()) out += "\n" + open + r.end_reason + close;
  return out;
}

std::string Summarizer::ask(const std::string& system, const std::string& user, const std::string& tag) {
  llm::Request req;
  req.conn = conn_;
  req.tag = tag;
  req.messages = {{llm::Message::Role::System, system}, {llm::Message::Role::User, user}};
  CancelToken never;
  auto r = llm::complete_with_retries(client_, req, settings_.attempts, settings_.retry_wait, never);
  if (r) return *r;
  const std::string msg = "The " + tag + " could not be written after " + std::to_string(settings_.attempts) +
                          " attempts (" + r.error().detail + ").";
  log::error("memory", "{}", msg);
  if (notify_) notify_(msg);
  return "";
}

std::string Summarizer::summarize(const ConversationRecord& r, const std::string& character_identities) {
  std::string player_name, npc_name;
  for (const auto& p : r.participants) {
    if (p.was_player && player_name.empty()) player_name = p.name;
    if (!p.was_player && npc_name.empty()) npc_name = p.name;
  }
  if (player_name.empty()) player_name = "the player";
  if (npc_name.empty()) npc_name = player_name;
  const int talk = talk_count(r);
  if (talk < settings_.min_messages) {
    log::info("memory", "Conversation summary not saved: {} of the {} messages needed.", talk, settings_.min_messages);
    return "";
  }
  const std::string text = transcript(r);
  if (text.size() <= 5) return "";
  prompts::Vars v{{"name", npc_name}, {"player_name", player_name}, {"character_identities", character_identities}};
  for (const auto& [k, val] : common_) v.emplace(k, val);
  const auto allowed = prompts::allowed_variables("summary");
  const std::string system = prompts::render(parts_.text("summary"), v, prompts::RenderMode::Send, &allowed).text;
  const std::string answer = ask(system, text, "summary");
  if (answer.empty()) return "";
  const std::string s = clean_summary(answer, npc_name, player_name);
  log::info("memory", "Conversation summary: {}", s);
  return s;
}

int Summarizer::memory_limit() const {
  return std::min(settings_.max_memory_tokens, int(std::lround(settings_.context_size * 0.3)));
}

std::vector<std::string> Summarizer::condense_if_needed(std::vector<std::string> lines, const std::string& name,
                                                        const std::string& player_name, const std::string& character_identities) {
  if (!settings_.condense) return lines;  // end_conversation mode: memories are never condensed
  const int limit = memory_limit();
  prompts::Vars v{{"name", name}, {"player_name", player_name}, {"character_identities", character_identities}};
  for (const auto& [k, val] : common_) v.emplace(k, val);
  const auto allowed = prompts::allowed_variables("condense");
  const std::string system = prompts::render(parts_.text("condense"), v, prompts::RenderMode::Send, &allowed).text;
  bool asked = false;
  auto result = condense(lines, limit, tokens_, [&](const std::string& text) {
    if (!asked) log::info("memory", "Memory of {} reached its limit of {} tokens. Condensing older conversations...", name, limit);
    asked = true;
    const std::string answer = ask(system, text, "condensing");
    return answer.empty() ? answer : clean_summary(answer, name, player_name);
  });
  return result.entries;
}

Summarizer::SaveResult Summarizer::save_conversation(MemoryStore& store, ConversationRecord record,
                                                     const std::string& character_identities,
                                                     const std::map<std::string, std::vector<std::string>>& closing_events,
                                                     const std::vector<std::string>& only) {
  SaveResult res;
  auto wanted = [&](const std::string& name) {
    return only.empty() || std::any_of(only.begin(), only.end(), [&](const std::string& n) { return fold_name(n) == fold_name(name); });
  };
  std::string player_name = "the player";
  for (const auto& p : record.participants)
    if (p.was_player) {
      player_name = p.name;
      break;
    }
  res.summary = summarize(record, character_identities);
  res.summarized = !res.summary.empty();

  // Entries per participant: the summary, then held events, then closing events.
  std::vector<std::pair<std::string, std::vector<std::string>>> by_name;
  for (const auto& p : record.participants) {
    if (!wanted(p.name)) continue;
    std::vector<std::string> add;
    if (res.summarized) add.push_back(res.summary);
    for (auto& e : store.held_events(p.name)) add.push_back(std::move(e));
    if (auto it = closing_events.find(p.name); it != closing_events.end())
      add.insert(add.end(), it->second.begin(), it->second.end());
    by_name.emplace_back(p.name, std::move(add));
  }
  for (const auto& [name, events] : closing_events)
    if (wanted(name) && std::none_of(by_name.begin(), by_name.end(), [&](auto& b) { return b.first == name; })) by_name.emplace_back(name, events);
  store.add_entries(by_name);
  for (const auto& [name, add] : by_name) {
    if (add.empty()) continue;
    auto entries = store.entries(name);
    auto condensed = condense_if_needed(entries, name, player_name, character_identities);
    if (condensed != entries) store.replace_entries(name, condensed);
    store.clear_held_events(name);
  }
  record.summarized = res.summarized;
  store.save_record(record, only);
  return res;
}

}  // namespace ulana::memory
