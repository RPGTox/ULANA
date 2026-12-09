// SpeakerPositions: where each character is, as the game reports it in
// `positions`. Two spaces per entry: relative to the player and, optionally, to the camera. The reference chooses
// which one places the voices; near / far decisions always use the player space. UI thread only.
#pragma once

#include <map>
#include <optional>
#include <string>

#include "core/audio/spatializer.hpp"

namespace ulana {

class SpeakerPositions {
 public:
  enum class Reference { Player, Camera };

  void set_reference(Reference r) { reference_ = r; }
  Reference reference() const { return reference_; }
  // `who`: the character's unique id or name, as the game sent it.
  void update(const std::string& who, std::optional<SpeakerPosition> player, std::optional<SpeakerPosition> camera);
  // The voice's position under the reference (camera space falls back to player space); nullopt: unknown.
  std::optional<SpeakerPosition> voice_position(const std::string& who) const;
  // Distance from the player (meters): never from the camera.
  std::optional<double> distance(const std::string& who) const;
  void clear() { entries_.clear(); }
  bool empty() const { return entries_.empty(); }

 private:
  struct Entry {
    std::optional<SpeakerPosition> player, camera;
  };
  const Entry* find(const std::string& who) const;
  std::map<std::string, Entry> entries_;  // key: folded who
  Reference reference_ = Reference::Player;
};

}  // namespace ulana
