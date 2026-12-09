// fake_game: plays a game mod against a live ULANA from a scenario, or plays ULANA
// for a mod under development (--as-ulana). Every message is checked against protocol/schemas.
//
//   fake_game <scenario.json> [--file <transport folder>] [--port N] [--session s1] [--schemas DIR] [--quiet]
//   fake_game --as-ulana [--file <transport folder>] [--port N] [--seconds N] [--schemas DIR] [--quiet]
//
// Exit code 0 = PASS.
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>

#include "fake_ulana.hpp"
#include "platform/win32/win_filesystem.hpp"
#include "scenario.hpp"

using namespace ulana;
using namespace ulana::fake_game;

namespace {
std::filesystem::path find_schemas(const char* argv0) {
  for (auto p : {std::filesystem::path("protocol/schemas"), std::filesystem::path(argv0).parent_path() / "protocol" / "schemas",
                 std::filesystem::path(argv0).parent_path() / ".." / ".." / "protocol" / "schemas",
                 std::filesystem::path(argv0).parent_path() / ".." / ".." / ".." / "protocol" / "schemas"})
    if (std::filesystem::exists(p / "hello_ULANA.schema.json")) return std::filesystem::absolute(p).lexically_normal();
  return "protocol/schemas";
}
void usage() {
  std::printf(
      "usage:\n  fake_game <scenario.json> [--file <transport folder>] [--port N] [--session s1] [--schemas DIR] [--quiet]\n"
      "  fake_game --as-ulana [--file <transport folder>] [--port N] [--seconds N] [--schemas DIR] [--quiet] [--pause]\n");
}
}  // namespace

int main(int argc, char** argv) {
  std::string scenario_path, session = "s1";
  std::optional<std::filesystem::path> file;
  std::filesystem::path schemas = find_schemas(argv[0]);
  int port = 0, seconds = 0;
  bool as_ulana = false, quiet = false, pause = false;
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    const auto next = [&]() -> std::string { return i + 1 < argc ? argv[++i] : std::string(); };
    if (a == "--as-ulana") as_ulana = true;
    else if (a == "--file") file = std::filesystem::path(next());
    else if (a == "--port") port = std::stoi(next());
    else if (a == "--session") session = next();
    else if (a == "--seconds") seconds = std::stoi(next());
    else if (a == "--schemas") schemas = next();
    else if (a == "--quiet") quiet = true;
    else if (a == "--pause") pause = true;
    else if (a == "--help" || a == "-h") {
      usage();
      return 0;
    } else scenario_path = a;
  }
  if (as_ulana) {
    FakeUlanaOptions o;
    o.port = port;
    o.file_folder = file;
    o.schemas = schemas;
    o.seconds = seconds;
    o.verbose = !quiet;
    o.pause = pause;
    return run_fake_ulana(o);
  }
  if (scenario_path.empty()) {
    usage();
    return 2;
  }
  std::string err;
  auto sc = load_scenario(scenario_path, &err);
  if (!sc) {
    std::printf("FAIL %s\n", err.c_str());
    return 2;
  }
  win32::RealFileSystem fs;
  auto set = protocol::SchemaSet::load(fs, schemas);
  if (!set) {
    std::printf("FAIL schemas: %s\n", set.error().c_str());
    return 2;
  }
  // The scenario may name its transport; the command line wins.
  if (!file && sc->contains("file_folder")) file = std::filesystem::path(sc->at("file_folder").get<std::string>());
  auto client = file ? make_file_client(*file, session, 100) : make_ws_client(port);
  std::printf("scenario %s: %s\n", sc->value("name", scenario_path).c_str(), sc->value("description", "").c_str());
  const auto r = run_scenario(*sc, *client, &*set, session, !quiet);
  client->disconnect();
  for (const auto& i : r.invalid) std::printf("FAIL invalid message %s\n", i.c_str());
  if (!r.report.empty()) std::printf("%s\n", r.report.c_str());
  std::printf("%s %s\n", r.pass() ? "PASS" : "FAIL", r.name.c_str());
  return r.pass() ? 0 : 1;
}
