#include "core/prompts/prompt_builder.hpp"

#include <algorithm>
#include <format>

#include "core/log/log.hpp"
#include "core/text.hpp"

namespace ulana::prompts {

std::vector<std::string> part_lines(PromptParts& parts, std::string_view id) {
  std::vector<std::string> out;
  const std::string t = parts.text(id);
  std::size_t start = 0;
  for (;;) {
    const std::size_t nl = t.find('\n', start);
    out.push_back(t.substr(start, nl == std::string::npos ? std::string::npos : nl - start));
    if (nl == std::string::npos) break;
    start = nl + 1;
  }
  return out;
}

namespace {
// A missing line reads as empty: no built-in text.
std::string line_or(const std::vector<std::string>& lines, std::size_t i) {
  return i < lines.size() ? lines[i] : std::string();
}

struct Ctx {
  PromptParts& parts;
  const Vars& common;
  RenderMode mode;
  std::vector<std::string>* warnings;

  // Renders a part with its allowed variables plus the common ones.
  std::string part(std::string_view id, Vars vars, const std::vector<std::string>* block_vars = nullptr) {
    for (const auto& [k, v] : common) vars.emplace(k, v);
    const AllowedVars allowed = allowed_variables(id);
    Rendered r = render(parts.text(id), vars, mode, &allowed, block_vars);
    for (const auto& u : r.unknown) {
      std::string w = std::format("{{{}}} is not available in part {}", u, id);
      if (warnings && std::find(warnings->begin(), warnings->end(), w) == warnings->end()) warnings->push_back(w);
    }
    return r.text;
  }
};
}  // namespace

std::string join_list(const std::vector<std::string>& items, PromptParts& parts) { return join_list(items, parts, "list_join"); }

std::string join_list(const std::vector<std::string>& items, PromptParts& parts, std::string_view joiner_part) {
  if (items.empty()) return "";
  if (items.size() == 1) return items[0];
  const auto lines = part_lines(parts, joiner_part);
  const std::string sep = line_or(lines, 0), last = line_or(lines, 1);
  std::string out;
  for (std::size_t i = 0; i < items.size(); ++i) {
    if (i) out += (i + 1 == items.size()) ? last : sep;
    out += items[i];
  }
  return out;
}

std::string gender_word(std::string_view gender, PromptParts& parts) {
  const auto lines = part_lines(parts, "gender_words");
  if (gender == "male") return line_or(lines, 0);
  if (gender == "female") return line_or(lines, 1);
  return line_or(lines, 2);
}

std::string time_group(int hour, PromptParts& parts) {
  const auto w = part_lines(parts, "time_group_words");
  std::size_t i = 0;
  if (hour <= 4) i = 0;
  else if (hour <= 7) i = 1;
  else if (hour <= 11) i = 2;
  else if (hour <= 14) i = 3;
  else if (hour <= 19) i = 4;
  else if (hour <= 21) i = 5;
  else i = 0;
  return line_or(w, i);
}

int twelve_hour(int hour) { return hour > 12 ? hour - 12 : hour; }

std::optional<int> parse_hour(std::string_view text) {
  text = trim(text);
  const auto digits = [](std::string_view d) {
    return !d.empty() && d.size() <= 2 && std::all_of(d.begin(), d.end(), [](char c) { return c >= '0' && c <= '9'; });
  };
  const std::size_t colon = text.find(':');
  const std::string_view h = text.substr(0, colon);
  if (!digits(h)) return std::nullopt;
  if (colon != std::string_view::npos) {
    const std::string_view m = text.substr(colon + 1);
    if (m.size() != 2 || !digits(m) || std::stoi(std::string(m)) > 59) return std::nullopt;
  }
  const int hour = std::stoi(std::string(h));
  if (hour > 23) return std::nullopt;
  return hour;
}

namespace {

struct BlockRef {
  int owner;  // participant index, -1 = world
  std::size_t index;
};

// Lines of one character's (or the world's) blocks still kept.
std::vector<std::string> block_lines(Ctx& cx, const std::vector<engine::ContextBlock>& blocks,
                                     const std::vector<bool>& kept) {
  std::vector<std::string> out;
  for (std::size_t i = 0; i < blocks.size(); ++i)
    if (kept[i] && !trim(blocks[i].text).empty()) out.push_back(cx.part("context_block_line", {{"text", blocks[i].text}}));
  return out;
}
std::string join_nl(const std::vector<std::string>& v) {
  std::string out;
  for (std::size_t i = 0; i < v.size(); ++i) out += (i ? "\n" : "") + v[i];
  return out;
}

std::string equipment_text(Ctx& cx, const PromptCharacter& p) {
  if (p.armour.empty() && p.weapons.empty()) return "";
  const auto forms = part_lines(cx.parts, "equipment_line");
  const std::size_t which = p.weapons.empty() ? 0 : p.armour.empty() ? 1 : 2;
  Vars v{{"name", p.character.name}, {"armour", join_list(p.armour, cx.parts)}, {"weapons", join_list(p.weapons, cx.parts)}};
  for (const auto& [k, val] : cx.common) v.emplace(k, val);
  const AllowedVars allowed = allowed_variables("equipment_line");
  return render(line_or(forms, which), v, cx.mode, &allowed).text;
}

std::string bio_of(Ctx& cx, const PromptCharacter& p) {
  const auto& c = p.character;
  if (!c.generic_bio) return c.bio;
  const std::string g = gender_word(c.gender, cx.parts);
  // Race unknown or already in the name ("Goblin"): the no-race form.
  const bool no_race = trim(c.race).empty() || fold_name(c.name).find(fold_name(c.race)) != std::string::npos;
  if (no_race) return cx.part("generic_bio_no_race", {{"name", c.name}, {"gender_word", g}});
  return cx.part("generic_bio", {{"name", c.name}, {"gender_word", g}, {"race", c.race}});
}

// `already`: text already in the prompt (backgrounds, player description); an identity line found
// there word for word is left out, so a generic background is not said twice.
std::string identities_of(Ctx& cx, const std::vector<PromptCharacter>& participants, const std::string& already = {}) {
  const std::string separator = cx.parts.text("identity_separator");
  std::string out;
  bool first = true;
  for (std::size_t i = 0; i < participants.size(); ++i) {
    const auto& c = participants[i].character;
    const std::string g = gender_word(c.gender, cx.parts);
    const std::string line = trim(c.race).empty()
                                 ? cx.part("identity_line_no_race", {{"name", c.name}, {"gender_word", g}})
                                 : cx.part("identity_line", {{"name", c.name}, {"gender_word", g}, {"race", c.race}});
    const std::string t(trim(line));
    if (t.empty() || (!already.empty() && already.find(t) != std::string::npos)) continue;
    out += (first ? "" : separator) + line;
    first = false;
  }
  return out;
}

}  // namespace

std::string character_identities(const std::vector<PromptCharacter>& participants, PromptParts& parts, const Vars& common,
                                 RenderMode mode) {
  Ctx cx{parts, common, mode, nullptr};
  return identities_of(cx, participants);
}

BuiltPrompt build_prompt(const PromptInput& in, PromptParts& parts, const TokenCounter& tokens, RenderMode mode) {
  BuiltPrompt out;
  Ctx cx{parts, in.common, mode, &out.warnings};

  // ---- who is here --------------------------------------------------------------------------------
  int player = -1;
  std::vector<int> npcs;
  for (std::size_t i = 0; i < in.participants.size(); ++i) {
    if (in.participants[i].is_player && player < 0)
      player = int(i);
    else
      npcs.push_back(int(i));
  }
  const PromptCharacter* last_npc = npcs.empty() ? nullptr : &in.participants[npcs.back()];
  const std::string player_name = player >= 0 ? in.participants[player].character.name : "";

  // ---- variables that the budget never changes -----------------------------------------------------
  Vars v;
  std::vector<std::string> npc_names, all_names, trusts, bios, equipments;
  for (std::size_t i = 0; i < in.participants.size(); ++i) {
    const auto& p = in.participants[i];
    const auto& c = p.character;
    all_names.push_back(c.name);
    if (int(i) == player) continue;
    npc_names.push_back(c.name);
    const auto words = part_lines(parts, "trust_words");
    trusts.push_back(cx.part("trust_entry", {{"trust_word", line_or(words, std::size_t(p.trust))}, {"name", c.name}}));
    bios.push_back(bio_of(cx, p));
    if (std::string e = equipment_text(cx, p); !e.empty()) equipments.push_back(e);
  }
  std::string bios_text;
  if (bios.size() == 1) {
    bios_text = bios[0];
  } else {
    std::vector<std::string> entries;
    for (std::size_t k = 0; k < npcs.size(); ++k)
      entries.push_back(cx.part("bio_group_entry", {{"name", in.participants[npcs[k]].character.name}, {"bio", bios[k]}}));
    bios_text = join_nl(entries);
  }
  std::string player_description;
  if (player >= 0) {
    const auto& pp = in.participants[player];
    player_description = !trim(pp.description_override).empty() ? pp.description_override : bio_of(cx, pp);
  }
  const std::string identities_text = identities_of(cx, in.participants, bios_text + '\n' + player_description);

  v["name"] = last_npc ? last_npc->character.name : "";
  v["names"] = join_list(npc_names, parts);
  v["names_w_player"] = join_list(all_names, parts);
  v["player_name"] = player_name;
  if (player >= 0) {
    const auto& pp = in.participants[player];
    v["player_description"] = player_description;
    v["player_equipment"] = equipment_text(cx, pp);
  } else {
    v["player_description"] = "";
    v["player_equipment"] = "";
  }
  v["bio"] = bios_text;
  v["bios"] = bios_text;
  v["character_identities"] = identities_text;
  v["trust"] = join_list(trusts, parts);
  {
    std::string e;
    for (std::size_t i = 0; i < equipments.size(); ++i) e += (i ? " " : "") + equipments[i];
    v["equipment"] = e;
  }
  // The world blocks location, time and weather fill their variables.
  const auto world_value = [&](std::string_view key) -> std::string {
    for (const auto& b : in.world_blocks)
      if (b.key == key) return std::string(trim(b.text));
    return "";
  };
  const std::string location = world_value("location");
  const std::string time_text = world_value("time");
  const std::optional<int> game_hour = parse_hour(time_text);
  if (!time_text.empty() && !game_hour) log::warn("prompt", "the time block \"{}\" is not an hour (0-23): ignored", time_text);
  v["location"] = location.empty() ? cx.part("default_location", {}) : location;
  const int hour = game_hour.value_or(12);
  v["time"] = std::to_string(twelve_hour(hour));
  v["time_group"] = time_group(hour, parts);
  v["weather"] = world_value("weather");
  {
    std::string a;
    const std::string join = parts.text("actions_join");
    for (const auto& act : in.actions) {
      const std::string id = "action_" + act.identifier;
      Vars av{{"key", act.keyword}, {"name", v["name"]}, {"player_name", player_name}};
      for (const auto& [k, val] : in.common) av.emplace(k, val);
      const AllowedVars allowed = allowed_variables(id);
      a += render(parts.text(id), av, mode, &allowed).text + join;
    }
    // A header that asks for the keyword format (8B models rarely used it otherwise).
    if (!in.actions.empty()) {
      a = cx.part("actions_header", {{"name", v["name"]}, {"player_name", player_name}}) + "\n" + std::string(trim(a));
      // One closing sentence after the whole list (never repeated per action).
      if (const std::string footer = cx.part("actions_footer", {{"name", v["name"]}, {"player_name", player_name}});
          !trim(footer).empty())
        a += "\n" + std::string(trim(footer));
    }
    v["actions"] = a;
  }
  if (last_npc)
    for (const auto& [col, val] : last_npc->character.csv_extra) v["csv_" + col] = val;

  // ---- budget loop ---------------------------------------------------------------------------------
  std::vector<std::vector<bool>> kept(in.participants.size());
  for (std::size_t i = 0; i < in.participants.size(); ++i) kept[i].assign(in.participants[i].blocks.size(), true);
  std::vector<bool> world_kept(in.world_blocks.size(), true);
  std::size_t memory_variant = 0;
  std::vector<std::string> lore_lines;
  {
    std::size_t s = 0;
    const std::string& l = in.lore;
    while (s <= l.size() && !l.empty()) {
      const std::size_t nl = l.find('\n', s);
      lore_lines.push_back(l.substr(s, nl == std::string::npos ? std::string::npos : nl - s));
      if (nl == std::string::npos) break;
      s = nl + 1;
    }
  }
  std::size_t lore_kept = lore_lines.size();

  static const std::vector<std::string> kBlockVars = {"context", "contexts", "player_context", "world_context", "memories"};
  const std::string main_id = in.group ? "main_group" : "main_one_on_one";
  // World lines: a location, time or weather block the main prompt already shows is not listed again;
  // location and time read as a sentence through their event parts.
  const std::string main_text = parts.text(main_id);
  const auto shows = [&](std::string_view var) { return main_text.find("{" + std::string(var) + "}") != std::string::npos; };
  const auto world_lines = [&] {
    std::vector<std::string> out;
    for (std::size_t i = 0; i < in.world_blocks.size(); ++i) {
      const auto& b = in.world_blocks[i];
      if (!world_kept[i] || trim(b.text).empty()) continue;
      std::string text = b.text;
      if (b.key == "location") {
        if (shows("location")) continue;
        text = cx.part("event_location", {{"location", v["location"]}});
      } else if (b.key == "time" && game_hour) {
        if (shows("time") || shows("time_group")) continue;
        text = cx.part("event_time", {{"time", v["time"]}, {"time_group", v["time_group"]}});
      } else if (b.key == "weather" && shows("weather")) {
        continue;
      }
      out.push_back(cx.part("context_block_line", {{"text", text}}));
    }
    return out;
  };
  const int limit = int(in.context_size * in.system_share);

  auto system_text = [&] {
    Vars sv = v;
    // Context blocks.
    std::vector<std::string> sections;
    for (std::size_t i = 0; i < in.participants.size(); ++i) {
      auto lines = block_lines(cx, in.participants[i].blocks, kept[i]);
      if (lines.empty()) continue;
      sections.push_back(cx.part("context_character_header", {{"name", in.participants[i].character.name}}) + "\n" +
                         join_nl(lines));
    }
    sv["contexts"] = join_nl(sections);
    sv["context"] = last_npc ? join_nl(block_lines(cx, last_npc->blocks, kept[npcs.back()])) : "";
    sv["player_context"] = player >= 0 ? join_nl(block_lines(cx, in.participants[player].blocks, kept[player])) : "";
    const auto world = world_lines();
    sv["world_context"] = world.empty() ? "" : cx.part("world_context_header", {}) + "\n" + join_nl(world);
    // Memories and lore.
    const std::string mem = memory_variant < in.memory_variants.size() ? in.memory_variants[memory_variant] : "";
    sv["conversation_summary"] = mem;
    sv["conversation_summaries"] = mem;
    // The memories paragraph only when there is something to remember (no heading over nothing).
    sv["memories"] = trim(mem).empty() ? std::string()
                     : in.group     ? cx.part("memories_group", {{"name", sv["name"]}, {"names", sv["names"]},
                                                                 {"player_name", player_name}, {"conversation_summaries", mem}})
                                    : cx.part("memories_one_on_one", {{"name", sv["name"]}, {"player_name", player_name},
                                                                      {"conversation_summary", mem}});
    std::string lore;
    for (std::size_t i = 0; i < lore_kept; ++i) lore += (i ? "\n" : "") + lore_lines[i];
    sv["lore"] = std::string(trim(lore));
    out.main_vars = sv;
    return cx.part(main_id, std::move(sv), &kBlockVars);
  };

  std::string system = system_text();
  int system_tokens = tokens.estimate(system);
  while (system_tokens > limit) {
    // 1. The lowest-priority context block (the most recent one among equals).
    std::optional<BlockRef> low;
    int low_pri = 0;
    auto consider = [&](int owner, const std::vector<engine::ContextBlock>& blocks, const std::vector<bool>& k) {
      for (std::size_t i = 0; i < blocks.size(); ++i)
        if (k[i] && !trim(blocks[i].text).empty() && (!low || blocks[i].priority <= low_pri)) {
          low = BlockRef{owner, i};
          low_pri = blocks[i].priority;
        }
    };
    consider(-1, in.world_blocks, world_kept);
    for (std::size_t i = 0; i < in.participants.size(); ++i) consider(int(i), in.participants[i].blocks, kept[i]);
    if (low) {
      const auto& b = low->owner < 0 ? in.world_blocks[low->index] : in.participants[low->owner].blocks[low->index];
      (low->owner < 0 ? world_kept : kept[low->owner])[low->index] = false;
      out.cuts.push_back("context block " + b.key);
    } else if (memory_variant + 1 < in.memory_variants.size()) {
      // 2. The oldest memory line.
      ++memory_variant;
      out.cuts.push_back("oldest memory");
    } else if (lore_kept > 0) {
      // 3. Lore, from its end.
      --lore_kept;
      out.cuts.push_back("lore line");
    } else {
      out.warnings.push_back(std::format("The instructions are still too long ({} tokens for {}): sent as they are.",
                                         system_tokens, limit));
      break;
    }
    system = system_text();
    system_tokens = tokens.estimate(system);
  }
  if (!out.cuts.empty()) log::info("prompt", "budget cut {} item(s) to fit {} tokens", out.cuts.size(), limit);

  // ---- messages ------------------------------------------------------------------------------------
  out.messages.push_back({"system", system});
  const auto markers = part_lines(parts, "narration_markers");
  const std::string open = line_or(markers, 0), close = line_or(markers, 1);
  auto is_npc = [&](const std::string& key) {
    for (int i : npcs)
      if (in.participants[i].character.key == key) return true;
    return false;
  };
  const std::string player_key = player >= 0 ? in.participants[player].character.key : "";
  auto events_text = [&](const std::vector<std::string>& events) {
    std::string t;
    for (const auto& e : events) t += open + cx.part("event_line", {{"text", e}}) + close + "\n";
    return t;
  };
  auto line_text = [&](const HistoryLine& l) {
    return l.vanilla ? cx.part("vanilla_line", {{"speaker", l.speaker_name}, {"text", l.text}}) : l.text;
  };
  auto push = [&](std::string role, std::string content) {
    content = collapse_whitespace(content);
    if (!content.empty() || role == "user") out.messages.push_back({std::move(role), std::move(content)});
  };

  for (const auto& turn : in.history) {
    std::string pending_events = events_text(turn.events);
    if (turn.lines.empty()) {
      if (!pending_events.empty()) push("user", pending_events);
      continue;
    }
    // Consecutive lines of the same role form one message.
    std::size_t i = 0;
    while (i < turn.lines.size()) {
      const bool assistant = is_npc(turn.lines[i].speaker_key);
      if (assistant) {
        // Events before a reply (a reaction) are a user message of their own.
        if (!pending_events.empty()) push("user", pending_events);
        pending_events.clear();
        std::string content;
        std::string last_speaker;
        bool in_narration = false;
        for (; i < turn.lines.size() && is_npc(turn.lines[i].speaker_key); ++i) {
          const auto& l = turn.lines[i];
          if (l.speaker_key != last_speaker) {
            if (in_narration) content += close;  // closed before another speaker (fix)
            in_narration = false;
            content += "\n" + l.speaker_name + ":";
            last_speaker = l.speaker_key;
          }
          if (l.narration && !in_narration)
            content += " " + open;
          else if (!l.narration && in_narration)
            content += close + " ";
          else
            content += " ";
          in_narration = l.narration;
          content += trim(line_text(l));
        }
        if (in_narration) content += close;  // a narration ending a reply is closed (fix)
        push("assistant", content);
      } else {
        const auto& l = turn.lines[i];
        std::string content = pending_events;
        pending_events.clear();
        if (l.speaker_key == player_key && !player_key.empty()) {
          content += l.speaker_name + ": " + line_text(l);
        } else {
          content += cx.part("left_speaker_line", {{"name", l.speaker_name}, {"text", line_text(l)}});
        }
        push("user", content);
        ++i;
      }
    }
  }
  if (!trim(in.last_user_reminder).empty()) {
    for (auto it = out.messages.rbegin(); it != out.messages.rend(); ++it)
      if (it->role == "user") {
        it->content += (it->content.empty() ? "" : " ") + std::string(trim(in.last_user_reminder));
        break;
      }
  }
  for (const auto& m : out.messages) out.tokens_estimate += tokens.estimate(m.content);
  for (const auto& w : out.warnings) log::warn("prompt", "{}", w);
  return out;
}

}  // namespace ulana::prompts
