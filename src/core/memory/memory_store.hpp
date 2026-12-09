// Memory store:
// per world, one folder per character name (shared by every player character):
//   memory.txt          one entry per paragraph (blank line between), oldest first
//   conversations.json  ULANA records of the conversations the character took part in
//   held_events.json    remember events waiting for the end of a conversation
// and <world>/memory_order.json: the save sequence of each memory (sections of the prompt are ordered
// by it).
// Writes are atomic and serialised; a corrupt JSON file is quarantined with a notice, never overwritten.
#pragma once

#include <filesystem>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "core/clock.hpp"
#include "core/fs/fs.hpp"
#include "core/prompts/prompt_parts.hpp"

namespace ulana::memory {

struct Participant {
  std::string name;
  std::string unique_id;
  bool was_player = false;
};

struct RecordLine {
  std::string speaker;
  bool was_player = false;
  std::string text;
  std::string kind = "speech";  // speech / narration / event / switch / vanilla / system
  std::string time;
};

struct ConversationRecord {
  std::string id;
  std::string started, ended;
  std::vector<Participant> participants;
  std::vector<RecordLine> lines;
  std::string end_reason;
  std::vector<std::pair<std::string, std::string>> removed;  // name, reason
  bool summarized = false;
};

class MemoryStore {
 public:
  using Notify = std::function<void(const std::string&)>;
  MemoryStore(IFileSystem& fs, const IClock& clock, std::filesystem::path world_dir, Notify notify = nullptr);

  const std::filesystem::path& world_dir() const { return world_; }
  // The character's folder (an existing folder differing only by case is reused).
  std::filesystem::path character_dir(std::string_view name);

  // Memory entries of a character, oldest first ("" lines skipped).
  std::vector<std::string> entries(std::string_view name);
  // One save: appends entries to every named memory (a name listed twice, or two names sharing a
  // folder, get them once); all memories written get the same new save sequence.
  bool add_entries(const std::vector<std::pair<std::string, std::vector<std::string>>>& by_name);
  // Replaces a memory's entries (condensing); keeps its save sequence.
  bool replace_entries(std::string_view name, const std::vector<std::string>& entries);

  // Prompt memories of these NPCs: the full text first, then one more oldest entry
  // dropped each time, ending with "". Headers from memory_header_one / memory_header_many.
  std::vector<std::string> prompt_variants(const std::vector<std::string>& npc_names, prompts::PromptParts& parts);

  // Records (every participant, once per folder; only the `only` names when given: a leaver).
  bool save_record(const ConversationRecord& record, const std::vector<std::string>& only = {});
  std::vector<ConversationRecord> records(std::string_view name);
  // Messages of the character's conversations held with this player (counted from records
  // where the player took part as the player): each run of lines by one speaker is one message.
  int messages_with(std::string_view npc, std::string_view player_name);

  // Remember events: held until the summary, then released.
  // `conversation` / `after_line`: the conversation it was held for and how many record lines it had
  // then, so a trimmed or deleted unfinished conversation drops what came after its save.
  bool hold_event(std::string_view name, std::string_view text, std::string_view conversation = {},
                  std::size_t after_line = 0);
  std::vector<std::string> held_events(std::string_view name);
  bool clear_held_events(std::string_view name);
  // Drops the events held for `conversation` after record line `keep_lines` (all of them when
  // `keep_lines` is 0); returns how many were dropped.
  std::size_t drop_held_events(std::string_view name, std::string_view conversation, std::size_t keep_lines);

  // Unfinished conversation checkpoint: <world>/checkpoint.json, written
  // atomically; a damaged one is moved aside with a notice (nullopt).
  bool write_checkpoint(const std::string& json_text);
  std::optional<std::string> read_checkpoint();
  bool remove_checkpoint();

 private:
  std::filesystem::path order_file() const { return world_ / "memory_order.json"; }
  std::filesystem::path checkpoint_file() const { return world_ / "checkpoint.json"; }
  std::map<std::string, long long> read_order();
  std::optional<std::string> read_json_file(const std::filesystem::path& p);  // nullopt when quarantined / unreadable
  bool write(const std::filesystem::path& p, const std::string& text);
  std::vector<std::string> entries_at(const std::filesystem::path& dir);
  std::string now_text() const;

  IFileSystem& fs_;
  const IClock& clock_;
  std::filesystem::path world_;
  Notify notify_;
  std::recursive_mutex mu_;
};

std::string to_json(const ConversationRecord& r);
std::optional<ConversationRecord> record_from_json(std::string_view text);

}  // namespace ulana::memory
