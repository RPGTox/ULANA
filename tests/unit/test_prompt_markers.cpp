// No hard-coded prompt text: every prompt part is replaced by a marker
// "<id>" followed by its own variables. A whole conversation then runs (replies, an event, a
// reaction, the summary, condensing): once the markers and the known data (names, backgrounds, what
// was said, memories, game values) are removed, nothing readable may be left in any request.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <set>
#include <string>
#include <vector>

#include "engine_test_rig.hpp"

using namespace ulana;
using namespace ulana::engine;

namespace {
std::string marker(const prompts::PartDef& d) {
  std::string m = "<" + d.id + ">";
  for (const auto& v : d.variables)
    if (!v.ends_with('*')) m += "{" + v + "}";
  return m;
}

// Removes "<part_id>" markers.
std::string strip_markers(std::string s) {
  std::string out;
  for (std::size_t i = 0; i < s.size(); ++i) {
    if (s[i] == '<') {
      const std::size_t end = s.find('>', i);
      if (end != std::string::npos &&
          std::all_of(s.begin() + std::ptrdiff_t(i) + 1, s.begin() + std::ptrdiff_t(end),
                      [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'; })) {
        i = end;
        continue;
      }
    }
    out += s[i];
  }
  return out;
}

std::string strip_data(std::string s, std::vector<std::string> data) {
  std::sort(data.begin(), data.end(), [](const auto& a, const auto& b) { return a.size() > b.size(); });
  for (const auto& d : data) {
    if (d.empty()) continue;
    for (std::size_t at = s.find(d); at != std::string::npos; at = s.find(d)) s.erase(at, d.size());
  }
  return s;
}

bool has_letters(const std::string& s) {
  return std::any_of(s.begin(), s.end(), [](char c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'); });
}
}  // namespace

TEST_CASE("only markers and data reach the model: replies, events, summary, condensing") {
  test::ConversationRig r;
  for (const auto& d : prompts::part_catalog()) r.sp.parts->set_override(d.id, marker(d));
  r.st.player_speaks_first = true;
  r.st.thinking_off = true;
  r.st.summary.min_messages = 1;
  r.st.summary.max_memory_tokens = 40;  // condensing runs at the end
  // Older memories, so the memory section and condensing have something to work on.
  REQUIRE(r.memory.add_entries({{"Lydia", {"Old memory one about the road.", "Old memory two about the hold.",
                                           "Old memory three about the war.", "Old memory four about the dragon."}}}));

  r.start();
  r.post(ContextUpdate{"Lydia", {ContextBlock{"health", "Lydia is wounded.", 50, ContextBlock::Ttl::Conversation}}});
  r.post(ContextUpdate{"", {ContextBlock{"weather", "Snow falls.", 50, ContextBlock::Ttl::Conversation}}});
  r.llm.say("Lydia: At your service.");
  r.say("Lydia, come with me.");
  r.post(GameEvent{"A dragon roars."});
  r.llm.say("Lydia: I hear it.");
  r.say("Did you hear that?");
  r.llm.say("Lydia: Stay behind me.");
  r.post(NpcReaction{"", false});
  r.llm.say("Lydia and the Dragonborn heard a dragon.", "summary");
  r.llm.say("Lydia remembers many old things.", "condensing");
  r.end("");

  const std::vector<std::string> data = {
      // Characters (list and game), game values, sample answers, memories, blocks, events.
      "Lydia", "Dragonborn", "Nord", "female", "male", "Lydia is the housecarl of Lydia's Thane.", "The Dragonborn is a traveller.",
      "skyrim_se", "Skyrim", "English", "At your service.", "I hear it.", "Stay behind me.", "Lydia, come with me.",
      "Did you hear that?", "A dragon roars.", "Lydia is wounded.", "Snow falls.", "Old memory one about the road.",
      "Old memory two about the hold.", "Old memory three about the war.", "Old memory four about the dragon.",
      "Lydia and the Dragonborn heard a dragon.", "Lydia remembers many old things."};

  const auto requests = r.llm.requests();
  std::set<std::string> tags;
  for (const auto& q : requests) {
    tags.insert(q.tag);
    std::string all = q.conn.system_suffix;
    for (const auto& m : q.messages) all += "\n" + m.content;
    const std::string left = strip_data(strip_markers(all), data);
    INFO(q.tag << " request:\n" << all << "\n--- left after markers and data ---\n" << left);
    REQUIRE_FALSE(has_letters(left));
  }
  REQUIRE(tags.contains("reply"));
  REQUIRE(tags.contains("summary"));
  REQUIRE(tags.contains("condensing"));
}

TEST_CASE("the marker check sees real prompt text (it would catch hard-coded words)") {
  test::ConversationRig r;  // shipped parts, no markers
  r.st.player_speaks_first = true;
  r.start();
  r.llm.say("Lydia: At your service.");
  r.say("Lydia, come with me.");
  std::string all;
  for (const auto& m : r.last_prompt()) all += m.content + '\n';
  REQUIRE(has_letters(strip_data(strip_markers(all), {"Lydia", "Dragonborn", "Lydia, come with me."})));
}
