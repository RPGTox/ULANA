#include "core/app/game_phonemes.hpp"

#include "core/log/log.hpp"

namespace ulana {

void GamePhonemes::reset() {
  stop_all();
  told_.clear();
}

void GamePhonemes::clip_ready(const VoiceLine& l, std::shared_ptr<const AudioBuffer> audio, const std::filesystem::path& folder,
                              const std::string& wav_name) {
  auto& clip = clips_[l.id];
  clip = Clip{};
  auto* ls = d_.service ? d_.service() : nullptr;
  if (!ls || !ls->has_language(l.language)) {
    clip.reason = "no_model";
    if (told_.insert(l.language).second && d_.no_model) d_.no_model(l.language);
    send(l.id, clip);
    if (d_.ready) d_.ready(l.id);
    return;
  }
  lipsync::LipsyncService::Job job;
  job.queue_id = l.id;
  job.request = {l.text, l.language, std::move(audio)};
  job.out_file = folder / ("line_" + std::to_string(l.id) + ".ulana.ls");
  job.audio_name = wav_name;
  if (d_.line_id) job.line_id = d_.line_id(l.id);
  std::weak_ptr<int> alive = alive_;
  ls->request(std::move(job), [this, alive](lipsync::LipsyncResult r) {
    if (alive.lock()) on_result(r);
    else if (r.file) (void)d_.fs.remove(*r.file, "protocol");
  });
}

void GamePhonemes::on_result(const lipsync::LipsyncResult& r) {
  const auto it = clips_.find(r.queue_id);
  // The line is over, or its turn came first ("late"): this file is never given to the mod.
  if (it == clips_.end() || !it->second.reason.empty() || !it->second.file.empty()) {
    if (r.file) (void)d_.fs.remove(*r.file, "protocol");
    return;
  }
  if (r.file) it->second.file = r.file->generic_string();
  else it->second.reason = r.reason.empty() ? std::string("failed") : r.reason;
  send(r.queue_id, it->second);
  if (d_.ready) d_.ready(r.queue_id);
}

void GamePhonemes::turn(std::uint64_t queue_id) {
  const auto it = clips_.find(queue_id);
  if (it == clips_.end() || !it->second.file.empty() || !it->second.reason.empty()) return;
  it->second.reason = "late";
  if (auto* ls = d_.service ? d_.service() : nullptr) ls->cancel(queue_id);
  log::info("lipsync", "line {}: phoneme timings not ready at its turn (late)", queue_id);
  send(queue_id, it->second);
}

void GamePhonemes::done(std::uint64_t queue_id) {
  const auto it = clips_.find(queue_id);
  if (it == clips_.end()) return;
  if (auto* ls = d_.service ? d_.service() : nullptr) ls->cancel(queue_id);
  if (!it->second.file.empty()) (void)d_.fs.remove(std::filesystem::path(it->second.file), "protocol");
  clips_.erase(it);
}

void GamePhonemes::stop_all() {
  if (clips_.empty()) return;
  if (auto* ls = d_.service ? d_.service() : nullptr) ls->cancel_all();
  for (const auto& [id, c] : clips_)
    if (!c.file.empty()) (void)d_.fs.remove(std::filesystem::path(c.file), "protocol");
  clips_.clear();
}

std::optional<nlohmann::json> GamePhonemes::field(std::uint64_t queue_id) const {
  const auto it = clips_.find(queue_id);
  if (it == clips_.end()) return std::nullopt;
  if (!it->second.file.empty()) return nlohmann::json{{"file", it->second.file}};
  return nlohmann::json{{"reason", it->second.reason.empty() ? std::string("late") : it->second.reason}};
}

void GamePhonemes::send(std::uint64_t queue_id, const Clip& c) {
  if (!d_.send || !d_.line_id) return;
  const auto line = d_.line_id(queue_id);
  if (!line) return;  // like line_audio: only lines the game knows by an id
  nlohmann::json data = {{"line_id", *line}};
  if (!c.file.empty()) data["file"] = c.file;
  else data["reason"] = c.reason;
  d_.send(data);
}

}  // namespace ulana
