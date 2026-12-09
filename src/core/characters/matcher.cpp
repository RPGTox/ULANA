#include "core/characters/matcher.hpp"

#include <cctype>
#include <functional>

#include "core/text.hpp"

namespace ulana::characters {

std::string normalize_id(std::string_view id, const IdRule& rule) {
  std::string s(trim(id));
  if (!rule.keep_after_last.empty()) {
    const auto p = s.rfind(rule.keep_after_last);
    if (p != std::string::npos) s = s.substr(p + rule.keep_after_last.size());
  }
  return ascii_lower(std::string(trim(s)));
}

std::string id_tail(std::string_view id, const IdRule& rule, std::size_t len) {
  std::string s = normalize_id(id, rule);
  if (len > 0 && s.size() > len) s.erase(0, s.size() - len);
  const auto nz = s.find_first_not_of('0');
  return nz == std::string::npos ? std::string() : s.substr(nz);
}

bool unclear_value(std::string_view v) {
  const std::string s = ascii_lower(std::string(trim(v)));
  return s.empty() || s == "radiant" || s == "nan" || s == "none" || s == "either" || s == "unknown";
}

std::string normalize_gender(std::string_view v) {
  const std::string s = ascii_lower(std::string(trim(v)));
  if (s == "male" || s == "m" || s == "0" || s == "man") return "male";
  if (s == "female" || s == "f" || s == "1" || s == "woman") return "female";
  if (s.empty() || unclear_value(s)) return "";
  return "other";
}

std::optional<std::size_t> match(const std::vector<CharacterRow>& rows, const engine::CharacterFacts& facts,
                                 const IdRule& rule, bool by_name_only) {
  auto single = [&](auto pred) -> std::optional<std::size_t> {
    std::optional<std::size_t> found;
    for (std::size_t i = 0; i < rows.size(); ++i) {
      if (!pred(rows[i])) continue;
      if (found) return std::nullopt;  // more than one: this step does not decide
      found = i;
    }
    return found;
  };
  const std::string name = fold_name(facts.name);
  const std::string race = fold_name(facts.race);
  auto name_ok = [&](const CharacterRow& r) { return !name.empty() && fold_name(r.name) == name; };
  auto race_ok = [&](const CharacterRow& r) { return !race.empty() && fold_name(r.race) == race; };

  // "ID": the game's unique id matches the row's, or its template id matches the row's (Skyrim: ref id /
  // base id), compared on the rule's tail with leading zeros ignored.
  const std::size_t full = rule.compare_last;
  auto ids_equal = [&](std::string_view row_id, std::string_view game_id, std::size_t len) {
    const std::string g = id_tail(game_id, rule, len);
    return !g.empty() && id_tail(row_id, rule, len) == g;
  };
  auto id_at = [&](const CharacterRow& r, std::size_t len) {
    return ids_equal(r.unique_id, facts.unique_id, len) || ids_equal(r.template_id, facts.template_id, len);
  };
  auto id_ok = [&](const CharacterRow& r) { return !by_name_only && id_at(r, full); };
  // "Partial ID": the longest of the rule's shorter tails that matches any row (mod NPCs whose
  // load-order prefix differs).
  std::optional<std::size_t> partial;
  if (!by_name_only) {
    for (const std::size_t len : rule.partial_lengths) {
      for (const auto& r : rows)
        if (id_at(r, len)) partial = len;
      if (partial) break;
    }
  }
  auto partial_ok = [&](const CharacterRow& r) { return partial && id_at(r, *partial); };

  // The first step with exactly one row wins.
  const std::function<bool(const CharacterRow&)> steps[] = {
      [&](const CharacterRow& r) { return name_ok(r) && id_ok(r) && race_ok(r); },
      [&](const CharacterRow& r) { return name_ok(r) && id_ok(r); },
      [&](const CharacterRow& r) { return name_ok(r) && partial_ok(r) && race_ok(r); },
      [&](const CharacterRow& r) { return name_ok(r) && partial_ok(r); },
      [&](const CharacterRow& r) { return name_ok(r) && race_ok(r); },
      name_ok,
      id_ok,
  };
  for (const auto& step : steps)
    if (auto i = single(step)) return i;
  return std::nullopt;
}

std::string readable_race(std::string_view race) {
  std::string id;
  if (const auto lt = race.find('<'); lt != std::string_view::npos) {
    std::size_t e = lt + 1;
    while (e < race.size() && race[e] != '>' && !std::isspace(static_cast<unsigned char>(race[e]))) ++e;
    id = std::string(race.substr(lt + 1, e - lt - 1));
  }
  if (id.empty()) id = std::string(trim(race));
  const bool vampire = ascii_lower(id).find("vampire") != std::string::npos;
  if (const auto r = id.find("Race"); r != std::string::npos) id.erase(r);
  std::string out;
  for (std::size_t i = 0; i < id.size(); ++i) {
    if (i > 0 && id[i] >= 'A' && id[i] <= 'Z' && id[i - 1] >= 'a' && id[i - 1] <= 'z') out += ' ';
    out += id[i];
  }
  out = std::string(trim(out));
  const std::string low = ascii_lower(out);
  if (low.empty() || low == "unknown") return "";
  if (vampire && low.find("vampire") == std::string::npos) out += " vampire";
  return out;
}

Character resolve(const engine::CharacterFacts& facts, const std::vector<CharacterRow>& rows, const GameProfile& profile,
                  bool is_player) {
  Character c;
  c.name = std::string(trim(facts.name));
  c.base_name = c.name;
  c.unique_id = normalize_id(facts.unique_id, profile.id_rule);
  c.template_id = normalize_id(facts.template_id, profile.id_rule);
  c.voice_hint = facts.voice_hint;
  c.distance_m = facts.distance_m;
  c.key = !c.unique_id.empty() && !(is_player && profile.player_shares_id) ? "id:" + c.unique_id : "name:" + fold_name(c.name);

  const bool by_name_only = is_player && profile.player_shares_id;
  const auto i = match(rows, facts, profile.id_rule, by_name_only);
  const std::string game_race = readable_race(facts.race);
  const std::string game_gender = normalize_gender(facts.gender);
  if (i) {
    const CharacterRow& r = rows[*i];
    c.matched = true;
    c.race = unclear_value(r.race) ? game_race : r.race;
    // The game says vampire and the list does not: kept.
    if (!unclear_value(r.race) && ascii_lower(game_race).find("vampire") != std::string::npos &&
        ascii_lower(c.race).find("vampire") == std::string::npos)
      c.race += " vampire";
    const std::string list_gender = normalize_gender(r.gender);
    c.gender = list_gender.empty() ? game_gender : list_gender;
    c.bio = replace_all(r.bio, "{name}", c.name);
    c.generic_bio = trim(c.bio).empty();
    c.voice = r.voice;
    c.csv_extra = r.extra;
  } else {
    c.race = game_race;
    c.gender = game_gender;
    c.generic_bio = true;
  }
  return c;
}

}  // namespace ulana::characters
