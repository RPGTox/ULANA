#include "core/audio/speaker_positions.hpp"

#include <cmath>

#include "core/text.hpp"

namespace ulana {

void SpeakerPositions::update(const std::string& who, std::optional<SpeakerPosition> player, std::optional<SpeakerPosition> camera) {
  if (who.empty()) return;
  Entry& e = entries_[ascii_lower(who)];
  if (player) e.player = player;
  if (camera) e.camera = camera;
}

const SpeakerPositions::Entry* SpeakerPositions::find(const std::string& who) const {
  const auto it = entries_.find(ascii_lower(who));
  return it == entries_.end() ? nullptr : &it->second;
}

std::optional<SpeakerPosition> SpeakerPositions::voice_position(const std::string& who) const {
  const Entry* e = find(who);
  if (!e) return std::nullopt;
  if (reference_ == Reference::Camera && e->camera) return e->camera;
  return e->player;
}

std::optional<double> SpeakerPositions::distance(const std::string& who) const {
  const Entry* e = find(who);
  if (!e || !e->player) return std::nullopt;
  const auto& p = *e->player;
  return std::sqrt(double(p.x) * p.x + double(p.y) * p.y + double(p.z) * p.z);
}

}  // namespace ulana
