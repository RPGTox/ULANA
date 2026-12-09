// The app's LLM service (key storage, connection test).
#include <catch2/catch_test_macros.hpp>

#include "core/app/llm_service.hpp"
#include "core/clock.hpp"
#include "core/config/catalog.hpp"
#include "core/fs/fake_filesystem.hpp"
#include "core/llm/fake_llm.hpp"
#include "test_support.hpp"

using namespace ulana;

TEST_CASE("key names come from the server") {
  REQUIRE(LlmService::key_name_for("https://openrouter.ai/api/v1") == "openrouter");
  REQUIRE(LlmService::key_name_for("https://api.openai.com/v1") == "openai");
  REQUIRE(LlmService::key_name_for("https://my.Host-1.example:8443/v1") == "llm_my_host_1_example_8443");
}

TEST_CASE("a key typed in the tab is stored as a secret; the setting keeps its name") {
  FakeFileSystem fs;
  fs.set_write_policy(WritePolicy({P("D:/r")}, true));
  FakeClock clock;
  SecretStore secrets(fs, P("D:/r/user/secrets"));
  SettingsStore game(fs, clock, ulana_catalog(), Scope::Game, P("D:/r/user/games/x/config.ini"), "game");
  game.load();
  REQUIRE(game.set("llm_url", std::string("https://openrouter.ai/api/v1")));
  llm::FakeLlm fake;
  LlmService svc(&fake, &secrets, nullptr, nullptr);
  REQUIRE_FALSE(svc.has_key(game));
  REQUIRE(svc.set_key(game, "  sk-or-123456  "));
  REQUIRE(svc.has_key(game));
  REQUIRE(game.get_string("llm_api_key") == "openrouter");
  REQUIRE(secrets.get("openrouter")->reveal() == "sk-or-123456");
}

TEST_CASE("connection test: OK with the model, or the reason") {
  FakeFileSystem fs;
  fs.set_write_policy(WritePolicy({P("D:/r")}, true));
  FakeClock clock;
  SettingsStore game(fs, clock, ulana_catalog(), Scope::Game, P("D:/r/user/games/x/config.ini"), "game");
  game.load();
  llm::FakeLlm fake;
  fake.context_size = 16384;
  {
    LlmService svc(&fake, nullptr, nullptr, nullptr);  // no post: the result applies on the worker
    svc.test(game);
    for (int i = 0; i < 200 && svc.test_state().running; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    REQUIRE(svc.test_state().ok == true);
    REQUIRE(svc.test_state().text.find("OK - fake-model") == 0);
    REQUIRE(svc.server_context_size() == 16384);
  }
  fake.test_error = llm::Error{llm::Error::Code::Auth, 401, "HTTP 401: User not found."};
  LlmService bad(&fake, nullptr, nullptr, nullptr);
  bad.test(game);
  for (int i = 0; i < 200 && bad.test_state().running; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(5));
  REQUIRE(bad.test_state().ok == false);
  REQUIRE(bad.test_state().text.find("refused the API key") != std::string::npos);
}
