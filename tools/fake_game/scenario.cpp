#include "scenario.hpp"

#include <cmath>

#include "ulana_ls.h"  // the SDK reader (MIT): the files are checked the way a mod reads them

#include <chrono>
#include <cstdio>
#include <format>
#include <fstream>
#include <sstream>
#include <thread>

namespace ulana::fake_game {

namespace {

using Clock = std::chrono::steady_clock;

// `want` is a subset of `got` (objects: every key of want matches; arrays and values: equal).
bool matches(const nlohmann::json& got, const nlohmann::json& want) {
  if (want.is_object()) {
    if (!got.is_object()) return false;
    for (const auto& [k, v] : want.items())
      if (!got.contains(k) || !matches(got[k], v)) return false;
    return true;
  }
  return got == want;
}

void substitute(nlohmann::json& j, const std::string& session) {
  if (j.is_string()) {
    std::string s = j.get<std::string>();
    for (std::size_t p; (p = s.find("${session}")) != std::string::npos;) s.replace(p, 10, session);
    j = s;
  } else if (j.is_object() || j.is_array()) {
    for (auto& v : j) substitute(v, session);
  }
}

std::int64_t wall_ms() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

class Runner {
 public:
  Runner(IGameClient& c, const protocol::SchemaSet* schemas, std::string session, bool verbose)
      : c_(c), schemas_(schemas), session_(std::move(session)), verbose_(verbose) {}

  std::string send(const std::string& type, nlohmann::json data) {
    substitute(data, session_);
    nlohmann::json e{{"type", type}, {"id", std::format("{}_{:06}", session_, ++seq_)}, {"reply_to", ""}, {"session", session_},
                     {"time", wall_ms()}, {"data", std::move(data)}};
    check("out", e);
    const std::string text = e.dump();
    if (verbose_) std::printf("  -> %s\n", text.c_str());
    if (type == "positions") c_.send_positions(text);
    else c_.send(text);
    if (type == "hello_ULANA" || type == "heartbeat" || type == "goodbye_ULANA") c_.flush();
    last_id_ = e["id"];
    last_beat_ = Clock::now();
    return last_id_;
  }

  // Reads until `pred` holds for one message not matched before, or the time is over. Messages are kept until a
  // step matches them, whatever order they came in (ULANA may send conversation_started before the add's result).
  // `from`: only messages that arrived at or after this inbox index (expect_none looks at its own window only).
  std::optional<nlohmann::json> wait_for(const std::function<bool(const nlohmann::json&)>& pred, int ms, std::size_t from = 0) {
    const auto find = [&]() -> std::optional<nlohmann::json> {
      for (std::size_t i = from; i < inbox_.size(); ++i)
        if (!used_[i] && pred(inbox_[i])) {
          used_[i] = true;
          return inbox_[i];
        }
      return std::nullopt;
    };
    if (auto m = find()) return m;
    const auto deadline = Clock::now() + std::chrono::milliseconds(ms);
    while (Clock::now() < deadline) {
      pump(std::min<int>(50, int(std::chrono::duration_cast<std::chrono::milliseconds>(deadline - Clock::now()).count()) + 1));
      if (auto m = find()) return m;
    }
    return std::nullopt;
  }

  void pump(int wait_ms) {
    if (heartbeats_ && c_.connected() && Clock::now() - last_beat_ >= std::chrono::seconds(2)) {
      nlohmann::json d = nlohmann::json::object();
      if (auto lr = c_.last_read()) d["last_read"] = *lr;
      send("heartbeat", d);
    }
    for (const auto& text : c_.receive(wait_ms)) {
      auto j = nlohmann::json::parse(text, nullptr, false);
      if (verbose_) std::printf("  <- %s\n", text.c_str());
      if (!j.is_object()) {
        invalid_.push_back("in: not JSON: " + text.substr(0, 200));
        continue;
      }
      check("in", j);
      inbox_.push_back(std::move(j));
      used_.push_back(false);
    }
  }

  void check(const char* dir, const nlohmann::json& e) {
    if (!schemas_) return;
    std::string err = schemas_->validate_envelope(e);
    const std::string type = e.value("type", "");
    if (err.empty() && schemas_->has(type)) err = schemas_->validate_data(type, e.contains("data") ? e["data"] : nlohmann::json::object());
    if (!err.empty()) invalid_.push_back(std::format("{}: {}: {}", dir, type, err));
  }

  IGameClient& c_;
  const protocol::SchemaSet* schemas_;
  std::string session_;
  bool verbose_;
  int seq_ = 0;
  std::string last_id_;
  bool heartbeats_ = true;
  Clock::time_point last_beat_ = Clock::now();
  std::vector<nlohmann::json> inbox_;
  std::vector<bool> used_;  // matched by a step
  std::vector<std::string> invalid_;
};

}  // namespace

bool RunResult::pass() const {
  if (!invalid.empty()) return false;
  for (const auto& s : steps)
    if (!s.pass) return false;
  return true;
}

std::optional<nlohmann::json> load_scenario(const std::string& path, std::string* error) {
  std::ifstream f(path, std::ios::binary);
  if (!f) {
    if (error) *error = "cannot open " + path;
    return std::nullopt;
  }
  std::stringstream ss;
  ss << f.rdbuf();
  auto j = nlohmann::json::parse(ss.str(), nullptr, false);
  if (!j.is_object() || !j.contains("steps") || !j["steps"].is_array()) {
    if (error) *error = path + ": a scenario is an object with a \"steps\" list";
    return std::nullopt;
  }
  return j;
}

RunResult run_scenario(const nlohmann::json& scenario, IGameClient& client, const protocol::SchemaSet* schemas,
                       const std::string& session, bool verbose) {
  RunResult out;
  out.name = scenario.value("name", "scenario");
  Runner r(client, schemas, session, verbose);
  std::size_t i = 0;
  for (const auto& st : scenario["steps"]) {
    StepResult res;
    res.index = ++i;
    res.pass = true;
    if (st.contains("connect")) {
      res.what = "connect";
      std::string err;
      res.pass = client.connect(&err);
      res.detail = res.pass ? client.describe() : err;
    } else if (st.contains("disconnect")) {
      res.what = "disconnect";
      client.disconnect();
    } else if (st.contains("heartbeats")) {
      r.heartbeats_ = st["heartbeats"].get<bool>();
      res.what = std::string("heartbeats ") + (r.heartbeats_ ? "on" : "off");
    } else if (st.contains("session")) {
      nlohmann::json v = st["session"];
      substitute(v, r.session_);  // "${session}_reloaded" = the current one plus a suffix
      r.session_ = v.get<std::string>();
      res.what = "session " + r.session_;
    } else if (st.contains("raw")) {
      res.what = "raw";
      client.send(st["raw"].get<std::string>());
      client.flush();
    } else if (st.contains("wait_ms")) {
      res.what = std::format("wait {} ms", st["wait_ms"].get<int>());
      const auto end = Clock::now() + std::chrono::milliseconds(st["wait_ms"].get<int>());
      while (Clock::now() < end) r.pump(50);
    } else if (st.contains("send")) {
      const std::string type = st["send"];
      const int times = st.value("repeat", 1);
      const int every = st.value("every_ms", 0);
      res.what = times > 1 ? std::format("send {} x{}", type, times) : "send " + type;
      for (int k = 0; k < times; ++k) {
        r.send(type, st.value("data", nlohmann::json::object()));
        if (every > 0) {
          const auto end = Clock::now() + std::chrono::milliseconds(every);
          while (Clock::now() < end) r.pump(10);
        }
      }
    } else if (st.contains("expect")) {
      const std::string type = st["expect"];
      const nlohmann::json want = st.value("data", nlohmann::json::object());
      const bool reply = st.value("reply_to", std::string()) == "last";
      const std::string reply_id = r.last_id_;
      res.what = "expect " + type + (want.empty() ? "" : " " + want.dump());
      auto got = r.wait_for(
          [&](const nlohmann::json& m) {
            return m.value("type", "") == type && (!reply || m.value("reply_to", "") == reply_id) &&
                   matches(m.contains("data") ? m["data"] : nlohmann::json::object(), want);
          },
          st.value("within_ms", 3000));
      res.pass = got.has_value();
      res.detail = got ? got->dump().substr(0, 300) : "not received in time";
    } else if (st.contains("expect_phonemes")) {
      // The next `n` NPC lines each had their line_phonemes first, with
      // a file the SDK reader accepts (or the expected reason), and npc_line.phonemes says the same.
      const int n = st["expect_phonemes"].is_number() ? st["expect_phonemes"].get<int>() : 1;
      const std::string want_reason = st.value("reason", std::string());  // "" = a file is expected
      const std::string kind = st.value("message", std::string("npc_line"));  // or "player_line" (voiced player lines)
      res.what = std::format("expect phonemes for {} {}(s){}", n, kind, want_reason.empty() ? "" : " (reason " + want_reason + ")");
      for (int k = 0; k < n && res.pass; ++k) {
        auto line = r.wait_for([&kind](const nlohmann::json& m) {
          return m.value("type", "") == kind && m.contains("data") && m["data"].value("part", 1) <= 1 &&
                 (kind != "player_line" || m["data"].contains("audio") || m["data"].contains("phonemes"));  // voiced only
        }, st.value("within_ms", 60000));
        if (!line) {
          res.pass = false;
          res.detail = "no " + kind + " in time";
          break;
        }
        const auto& d = (*line)["data"];
        const auto id = d.value("line_id", std::uint64_t{0});
        std::optional<nlohmann::json> lp;
        for (const auto& m : r.inbox_) {
          if (m.value("id", "") == line->value("id", "")) break;  // only what came before the npc_line
          if (m.value("type", "") == "line_phonemes" && m["data"].value("line_id", std::uint64_t{0}) == id) lp = m["data"];
        }
        const std::string reason = lp && lp->contains("reason") ? (*lp)["reason"].get<std::string>() : std::string();
        nlohmann::json expected = d.contains("phonemes") ? d["phonemes"] : nlohmann::json::object();
        expected["line_id"] = id;
        if (!lp) {
          res.pass = false;
          res.detail = std::format("line {}: no line_phonemes before its {}", id, kind);
        } else if (!d.contains("phonemes")) {
          res.pass = false;
          res.detail = std::format("line {}: {} has no phonemes field", id, kind);
        } else if (*lp != expected) {
          res.pass = false;
          res.detail = std::format("line {}: {}.phonemes {} differs from line_phonemes {}", id, kind, d["phonemes"].dump(), lp->dump());
        } else if (!want_reason.empty()) {
          res.pass = reason == want_reason;
          if (!res.pass) res.detail = std::format("line {}: reason '{}', expected '{}'", id, reason, want_reason);
        } else if (!lp->contains("file")) {
          res.pass = false;
          res.detail = std::format("line {}: no file ({})", id, lp->dump());
        } else {
          char err[256] = {0};
          const std::string file = (*lp)["file"];
          ulana_ls_file* f = ulana_ls_load(file.c_str(), err, sizeof err);
          if (!f) {
            res.pass = false;
            res.detail = std::format("line {}: {}: {}", id, file, err);
          } else {
            int words = 0;
            for (int e = 0; e < f->entry_count; ++e) words += f->entries[e].kind == 'w';
            if (d.contains("duration_s") && std::abs(f->duration_ms - d["duration_s"].get<double>() * 1000.0) > 50.0) {
              res.pass = false;
              res.detail = std::format("line {}: file lasts {} ms, the line {} s", id, f->duration_ms, d["duration_s"].get<double>());
            } else {
              res.detail += std::format("{}line {}: {} words, {} ms", res.detail.empty() ? "" : "; ", id, words, f->duration_ms);
            }
            ulana_ls_free(f);
          }
        }
      }
    } else if (st.contains("say")) {
      // A message for the person running the scenario (a live check that needs them to act).
      res.what = "say";
      std::printf(">>> %s\n", st["say"].get<std::string>().c_str());
      std::fflush(stdout);
    } else if (st.contains("answer_line")) {
      // The game's answer ("line_started" / "line_finished") about the last npc_line received (first part).
      const std::string type = st["answer_line"];
      res.what = "answer " + type;
      std::optional<std::uint64_t> id;
      for (auto m = r.inbox_.rbegin(); m != r.inbox_.rend() && !id; ++m)
        if (m->value("type", "") == "npc_line" && m->contains("data") && (*m)["data"].contains("line_id"))
          id = (*m)["data"]["line_id"].get<std::uint64_t>();
      if (!id) {
        res.pass = false;
        res.detail = "no npc_line received yet";
      } else {
        r.send(type, {{"line_id", *id}});
        res.detail = std::format("line {}", *id);
      }
    } else if (st.contains("expect_none")) {
      const std::string type = st["expect_none"];
      res.what = "expect no " + type;
      const std::size_t from = r.inbox_.size();  // only what arrives during this step
      auto got = r.wait_for([&](const nlohmann::json& m) { return m.value("type", "") == type; }, st.value("for_ms", 1000), from);
      res.pass = !got.has_value();
      if (got) res.detail = "received: " + got->dump().substr(0, 300);
    } else {
      res.pass = false;
      res.what = "unknown step";
      res.detail = st.dump();
    }
    std::printf("%s step %zu: %s%s%s\n", res.pass ? "PASS" : "FAIL", res.index, res.what.c_str(), res.detail.empty() ? "" : " - ",
                res.detail.c_str());
    std::fflush(stdout);
    out.steps.push_back(std::move(res));
    if (!out.steps.back().pass && st.value("stop_on_fail", true)) break;
  }
  out.invalid = r.invalid_;
  out.report = client.report();
  return out;
}

}  // namespace ulana::fake_game
