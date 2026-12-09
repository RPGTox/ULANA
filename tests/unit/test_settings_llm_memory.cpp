// The LLM, conversation and memory settings.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <string>

#include "core/config/catalog.hpp"
#include "test_support.hpp"

using namespace ulana;

namespace {
const SettingDefinition& def(std::string_view id) {
  const SettingDefinition* d = ulana_catalog().find(id);
  INFO(std::string(id));
  REQUIRE(d != nullptr);
  return *d;
}
}  // namespace

TEST_CASE("the catalog with the LLM, conversation and memory settings is valid") {
  const auto problems = ulana_catalog().validate();
  for (const auto& p : problems) UNSCOPED_INFO(p);
  REQUIRE(problems.empty());
}

TEST_CASE("LLM settings: ids, defaults, tab, section; keys are hidden names, not keys") {
  struct Row {
    const char* id;
    SettingType type;
    SettingValue def;
  };
  for (const Row& r : {Row{"llm_url", SettingType::String, std::string("http://127.0.0.1:5001/v1")},
                       Row{"llm_model", SettingType::String, std::string("")},
                       Row{"llm_api_key", SettingType::String, std::string("")},
                       Row{"llm_params", SettingType::String, std::string("{\"max_tokens\": 250, \"stop\": [\"#\"]}")},
                       Row{"openrouter_provider_sort", SettingType::Selection, std::string("latency")},
                       Row{"llm_first_token_timeout_s", SettingType::Int, std::int64_t{60}},
                       Row{"llm_retries", SettingType::Int, std::int64_t{2}},
                       Row{"context_size", SettingType::Int, std::int64_t{8192}},
                       Row{"token_chars_ratio", SettingType::Float, 3.5},
                       Row{"wait_time_buffer", SettingType::Float, 0.0},
                       Row{"summary_llm_enabled", SettingType::Bool, false},
                       Row{"summary_llm_url", SettingType::String, std::string("")},
                       Row{"summary_llm_model", SettingType::String, std::string("")},
                       Row{"summary_llm_api_key", SettingType::String, std::string("")},
                       Row{"summary_llm_params", SettingType::String, std::string("{\"max_tokens\": 400}")}}) {
    const auto& d = def(r.id);
    INFO(r.id);
    REQUIRE(d.type == r.type);
    REQUIRE(d.default_value == r.def);
    REQUIRE(d.tab == Tab::LLM);
    REQUIRE(d.section == "LLM");
    REQUIRE(d.scope == Scope::Game);
  }
  REQUIRE(def("llm_api_key").hidden);
  REQUIRE(def("summary_llm_api_key").hidden);
  REQUIRE(def("openrouter_provider_sort").options == std::vector<std::string>{"latency", "throughput", "price", "none"});
}

TEST_CASE("Game mod settings: character and world context off lists, per game, empty by default") {
  for (const char* id : {"context_off_player", "context_off_npcs", "context_off_world"}) {
    INFO(id);
    REQUIRE(def(id).default_value == SettingValue(std::string()));
    REQUIRE(def(id).scope == Scope::Game);
    REQUIRE(def(id).advanced);
    REQUIRE(def(id).group == "Game mod");
  }
}

TEST_CASE("Conversation settings: carried defaults and the new switching ones") {
  REQUIRE(ulana_catalog().find("automatic_greeting") == nullptr);  // "You speak first" only
  REQUIRE(def("player_speaks_first").default_value == SettingValue(false));
  REQUIRE(def("number_words_tts").default_value == SettingValue(std::int64_t{3}));
  REQUIRE(def("max_response_sentences_single").default_value == SettingValue(std::int64_t{4}));
  REQUIRE(def("max_response_sentences_multi").default_value == SettingValue(std::int64_t{12}));
  REQUIRE(def("narration_handling").options == std::vector<std::string>{"cut", "speaker", "narrator", "off"});
  REQUIRE(def("narration_handling").default_value == SettingValue(std::string("cut")));
  REQUIRE(def("narration_start_indicators").default_value == SettingValue(std::string("*([")));
  REQUIRE(def("narration_end_indicators").default_value == SettingValue(std::string("*)]")));
  REQUIRE(def("allow_interruption").default_value == SettingValue(true));
  REQUIRE(def("max_count_events").default_value == SettingValue(std::int64_t{5}));
  REQUIRE(def("max_count_events").min == 0);
  REQUIRE(def("events_refresh_time_s").default_value == SettingValue(10.0));
  REQUIRE(def("filter_greeting_commonalities").default_value == SettingValue(false));
  REQUIRE(def("switch_debounce_s").default_value == SettingValue(1.0));
  REQUIRE(def("switch_reminder").default_value == SettingValue(true));
  REQUIRE(def("switch_keep_other_lines").default_value == SettingValue(false));
  REQUIRE(def("switch_unknown_distance").options == std::vector<std::string>{"near", "far"});
  REQUIRE(def("switch_unknown_distance").default_value == SettingValue(std::string("near")));
  REQUIRE(def("earshot_distance_m").default_value == SettingValue(100.0));
  for (const auto* d : ulana_catalog().in_scope(Scope::Game)) {
    // active_actions: edited in the Actions tab, still in the [Conversation] section of config.ini.
    if (d->id == "active_actions") {
      REQUIRE(d->tab == Tab::Actions);
      REQUIRE(d->section == "Conversation");
      continue;
    }
    if (d->section == "Conversation" || d->section == "Memory") REQUIRE(d->tab == Tab::Conversation);
  }
}

TEST_CASE("Memory settings and the two recovery settings") {
  REQUIRE(def("world").default_value == SettingValue(std::string("default")));
  REQUIRE(def("min_messages_to_remember").default_value == SettingValue(std::int64_t{5}));
  REQUIRE(def("max_memory_tokens").default_value == SettingValue(std::int64_t{1400}));  // ~35 % of 4096, a multiple of 100
  REQUIRE(def("save_aware_trimming").options == std::vector<std::string>{"off", "on"});  // no auto
  REQUIRE(def("save_aware_trimming").default_value == SettingValue(std::string("off")));
  REQUIRE(def("save_aware_trimming").name == "Follow the game's saves (experimental)");
  REQUIRE(def("memory_limit_mode").default_value == SettingValue(std::string("condense")));
  REQUIRE(def("memory_limit_mode").options == std::vector<std::string>{"condense", "end_conversation"});
  REQUIRE(def("memory_end_tokens").default_value == SettingValue(std::int64_t{2900}));  // ~70 % of 4096, a multiple of 100
  REQUIRE(def("max_memory_tokens").step == 100);
  REQUIRE(def("memory_end_tokens").step == 100);
  REQUIRE(def("max_memory_tokens").shown_if == "memory_limit_mode");
  REQUIRE(def("max_memory_tokens").shown_if_value == "condense");
  REQUIRE(def("memory_end_tokens").shown_if_value == "end_conversation");
  REQUIRE(def("save_memories_one_on_one").default_value == SettingValue(true));
  REQUIRE(def("save_memories_group").default_value == SettingValue(true));
  REQUIRE(ulana_catalog().find("save_memories") == nullptr);
  REQUIRE(def("crash_recovery").default_value == SettingValue(false));
}

TEST_CASE("history hotkey and overlay history element") {
  REQUIRE(def("history_hotkey").default_value == SettingValue(std::string("AltGr+KeyH")));
  REQUIRE(def("history_hotkey").tab == Tab::Hotkeys);
  REQUIRE(def("history_enabled").default_value == SettingValue(true));
  REQUIRE(def("history_anchor").default_value == SettingValue(std::string("top_left")));
  REQUIRE(def("history_lines").default_value == SettingValue(std::int64_t{12}));
  REQUIRE(def("subtitles_show_player_line").default_value == SettingValue(true));
}

TEST_CASE("the Conversation tab comes right after the Game tab") {
  REQUIRE(static_cast<int>(Tab::Conversation) == static_cast<int>(Tab::Game) + 1);
  REQUIRE(tab_name(Tab::Conversation) == "Conversation");
}

TEST_CASE("Conversation tab: every setting under a heading, each heading once") {
  std::vector<std::string> order;
  for (const auto& d : ulana_catalog().all()) {
    if (d.tab != Tab::Conversation || d.hidden) continue;
    INFO(d.id);
    REQUIRE_FALSE(d.group.empty());
    if (order.empty() || order.back() != d.group) {
      REQUIRE(std::find(order.begin(), order.end(), d.group) == order.end());  // one run per group
      order.push_back(d.group);
    }
  }
  REQUIRE(order == std::vector<std::string>{"Turns", "Narration", "Events and reactions", "Switching the character you play",
                                            "Memories", "Unfinished conversations", "Manual mode", "Game mod"});
  REQUIRE(def("crash_recovery").section == "Memory");  // headings never move a value in config.ini
}
