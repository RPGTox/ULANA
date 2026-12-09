#include "core/tts/voice_cache_key.hpp"

#include "core/util/sha256.hpp"

namespace ulana {

std::string voice_cache_key(std::string_view engine_id, std::string_view model_id, std::string_view precision,
                            std::string_view clip_sha256_hex) {
  Sha256 h;
  for (std::string_view part : {engine_id, model_id, precision, clip_sha256_hex}) {
    h.update(part);
    h.update("|");
  }
  const auto d = h.finish();
  return to_hex(d.data(), 8);  // 16 hex characters
}

std::filesystem::path voice_cache_dir(const std::filesystem::path& user_root, std::string_view engine_id, std::string_view key) {
  return user_root / "voice_cache" / std::string(engine_id) / std::string(key);
}

std::optional<std::string> ClipHasher::sha256_of(const std::filesystem::path& clip) {
  auto st = fs_.stat(clip);
  if (!st || st->is_directory) return std::nullopt;
  if (auto it = memo_.find(clip); it != memo_.end() && it->second.size == st->size && it->second.time == st->write_time)
    return it->second.sha;
  auto bytes = fs_.read_bytes(clip);
  if (!bytes) return std::nullopt;
  Entry e{st->size, st->write_time, sha256_hex(*bytes)};
  memo_[clip] = e;
  return e.sha;
}

}  // namespace ulana
