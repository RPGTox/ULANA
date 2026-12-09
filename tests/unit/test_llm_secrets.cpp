// The API key reaches only the request: never a log line, a setting
// file or a notification.
#include <catch2/catch_test_macros.hpp>

#include <mutex>
#include <string>
#include <vector>

#include "core/clock.hpp"
#include "core/config/catalog.hpp"
#include "core/config/secret_store.hpp"
#include "core/config/settings_store.hpp"
#include "core/fs/fake_filesystem.hpp"
#include "core/llm/fake_llm.hpp"
#include "core/llm/llm_session.hpp"
#include "core/log/log.hpp"
#include "test_support.hpp"

using namespace ulana;

TEST_CASE("the key goes from the secrets folder into the connection, and nowhere else") {
  FakeFileSystem fs;
  fs.set_write_policy(WritePolicy({P("D:/r")}, true));
  FakeClock clock;
  fs.seed(P("D:/r/user/secrets/openrouter.key"), "sk-or-v1-abcdef123456\n");
  SecretStore secrets(fs, P("D:/r/user/secrets"));
  REQUIRE(secrets.load_all() == 1);
  SettingsStore game(fs, clock, ulana_catalog(), Scope::Game, P("D:/r/user/games/x/config.ini"), "game");
  game.load();
  REQUIRE(game.set("llm_url", std::string("https://openrouter.ai/api/v1")));
  REQUIRE(game.set("llm_api_key", std::string("openrouter")));
  REQUIRE(game.save());

  const auto conn = llm::connection_from_settings(game, &secrets);
  REQUIRE(conn.api_key == "sk-or-v1-abcdef123456");
  REQUIRE(conn.is_openrouter());
  REQUIRE(conn.provider_sort == "latency");

  // The settings file holds only the key's name.
  const auto ini = *fs.read_text(P("D:/r/user/games/x/config.ini"));
  REQUIRE(ini.find("llm_api_key = openrouter") != std::string::npos);
  REQUIRE(ini.find("sk-or-v1") == std::string::npos);

  // A log line that would contain the key is redacted.
  std::mutex mu;
  std::vector<std::string> lines;
  log::set_observer([&](log::Level, std::string_view, std::string_view m) {
    std::lock_guard lock(mu);
    lines.emplace_back(m);
  });
  log::warn("llm", "request failed for key {}", conn.api_key);
  log::set_observer(nullptr);
  REQUIRE_FALSE(lines.empty());
  for (const auto& l : lines) REQUIRE(l.find("sk-or-v1-abcdef123456") == std::string::npos);
}

TEST_CASE("summary connection: separate settings when enabled, else the conversation's") {
  FakeFileSystem fs;
  fs.set_write_policy(WritePolicy({P("D:/r")}, true));
  FakeClock clock;
  SettingsStore game(fs, clock, ulana_catalog(), Scope::Game, P("D:/r/user/games/x/config.ini"), "game");
  game.load();
  REQUIRE(game.set("llm_model", std::string("big")));
  REQUIRE(llm::connection_from_settings(game, nullptr, true).model == "big");
  REQUIRE(game.set("summary_llm_enabled", true));
  REQUIRE(game.set("summary_llm_url", std::string("http://127.0.0.1:8080/v1")));
  REQUIRE(game.set("summary_llm_model", std::string("small")));
  const auto s = llm::connection_from_settings(game, nullptr, true);
  REQUIRE(s.model == "small");
  REQUIRE(s.base_url == "http://127.0.0.1:8080/v1");
  REQUIRE(s.params_json == "{\"max_tokens\": 400}");
  REQUIRE(llm::connection_from_settings(game, nullptr, false).model == "big");
}
