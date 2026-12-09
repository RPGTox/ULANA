// Recording sinks for tests.
#pragma once

#include <mutex>
#include <string>
#include <vector>

#include "core/engine/sinks.hpp"

namespace ulana::engine {

class RecordingVoiceSink final : public IVoiceSink {
 public:
  void speak(const SpeakLine& line) override {
    std::lock_guard lock(mu_);
    spoken.push_back(line);
  }
  void stop(std::optional<std::string> who) override {
    std::lock_guard lock(mu_);
    stops.push_back(who.value_or("*"));
  }
  std::vector<SpeakLine> spoken;
  std::vector<std::string> stops;

 private:
  std::mutex mu_;
};

class RecordingOverlaySink final : public IOverlaySink {
 public:
  void subtitle(const std::string& speaker, const std::string& text) override { subtitles.push_back(speaker + ": " + text); }
  void clear_subtitle() override { subtitles.push_back(""); }
  void status(const StatusInfo& s) override { statuses.push_back(s); }
  void history(const HistoryEntry& e) override { entries.push_back(e); }
  void history_clear() override { entries.clear(); }
  void notify(Severity severity, const std::string& text) override { notices.push_back({severity, text}); }

  std::vector<std::string> subtitles;
  std::vector<StatusInfo> statuses;
  std::vector<HistoryEntry> entries;
  struct Notice {
    Severity severity;
    std::string text;
  };
  std::vector<Notice> notices;
  bool noticed(std::string_view part) const {
    for (const auto& n : notices)
      if (n.text.find(part) != std::string::npos) return true;
    return false;
  }
};

class RecordingGameSink final : public IGameSink {
 public:
  void send(const GameCommand& c) override { commands.push_back(c); }
  std::vector<GameCommand> commands;
};

class RecordingMic final : public IMicControl {
 public:
  void cancel_listening() override { ++cancels; }
  int cancels = 0;
};

}  // namespace ulana::engine
