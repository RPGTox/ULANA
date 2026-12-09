// Engine outputs. The app's adapters post to the UI thread;
// the engine never touches the voice system, the overlay or the game directly.
#pragma once

#include <optional>
#include <string>

#include "core/engine/commands.hpp"

namespace ulana::engine {

class IVoiceSink {
 public:
  virtual ~IVoiceSink() = default;
  virtual void speak(const SpeakLine& line) = 0;
  // Stops speech now: every queued line (who = nullopt) or one character's lines.
  virtual void stop(std::optional<std::string> who = std::nullopt) = 0;
};

class IOverlaySink {
 public:
  virtual ~IOverlaySink() = default;
  virtual void subtitle(const std::string& speaker, const std::string& text) = 0;
  virtual void clear_subtitle() = 0;
  virtual void status(const StatusInfo& s) = 0;
  virtual void history(const HistoryEntry& e) = 0;
  virtual void history_clear() = 0;
  virtual void notify(Severity severity, const std::string& text) = 0;
};

class IGameSink {
 public:
  virtual ~IGameSink() = default;
  virtual void send(const GameCommand& c) = 0;
};

// The microphone session (MicSession) as the engine sees it.
class IMicControl {
 public:
  virtual ~IMicControl() = default;
  virtual void cancel_listening() = 0;  // Start / end cancel any wait for the mic
};

}  // namespace ulana::engine
