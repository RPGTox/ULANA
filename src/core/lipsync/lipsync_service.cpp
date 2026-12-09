#include "core/lipsync/lipsync_service.hpp"

#include "core/lipsync/ls_format.hpp"
#include "core/log/log.hpp"

namespace ulana::lipsync {

LipsyncService::LipsyncService(IFileSystem& fs, IThreadControl* threads, std::unique_ptr<IPhonemeAligner> aligner,
                               PostToUi post)
    : fs_(fs), aligner_(std::move(aligner)), post_(std::move(post)), worker_(threads) {}

LipsyncService::~LipsyncService() {
  cancel_all();
  worker_.wait_idle();
}

void LipsyncService::request(Job job, std::function<void(LipsyncResult)> done) {
  CancelToken token;
  {
    std::lock_guard lock(mu_);
    if (auto it = jobs_.find(job.queue_id); it != jobs_.end()) it->second.cancel();
    jobs_[job.queue_id] = token;
  }
  worker_.post([this, job = std::move(job), token, done = std::move(done)] { run(job, token, done); });
}

void LipsyncService::cancel(std::uint64_t queue_id) {
  std::lock_guard lock(mu_);
  if (auto it = jobs_.find(queue_id); it != jobs_.end()) {
    it->second.cancel();
    jobs_.erase(it);
  }
}

void LipsyncService::cancel_all() {
  std::lock_guard lock(mu_);
  for (auto& [id, t] : jobs_) t.cancel();
  jobs_.clear();
}

bool LipsyncService::has_language(const LanguageCode& lang) {
  {
    std::lock_guard lock(mu_);
    if (auto it = languages_.find(lang); it != languages_.end()) return it->second;
  }
  const bool ok = aligner_ && aligner_->has_language(lang);  // thread-safe by contract, never waits for a job
  std::lock_guard lock(mu_);
  languages_[lang] = ok;
  return ok;
}

void LipsyncService::wait_idle() { worker_.wait_idle(); }

void LipsyncService::warm_up(const LanguageCode& lang) {
  worker_.post([this, lang] {
    std::lock_guard lock(aligner_mu_);
    if (aligner_) aligner_->warm_up(lang);
  });
}

void LipsyncService::run(const Job& job, const CancelToken& cancel, const std::function<void(LipsyncResult)>& done) {
  if (cancel.cancelled()) return;
  LipsyncResult r;
  r.queue_id = job.queue_id;
  Expected<LipTimings, AlignFailure> t = unexpected(AlignFailure::NoModel);
  {
    std::lock_guard lock(aligner_mu_);
    if (aligner_) t = aligner_->align(job.request, cancel, &r.stats);
  }
  if (cancel.cancelled()) return;
  if (t) {
    LsHeader h;
    h.audio = job.audio_name;
    h.line_id = job.line_id;
    h.text = job.request.text;
    if (auto w = fs_.write_atomic(job.out_file, write_ls(*t, h), "lipsync"); w) {
      if (cancel.cancelled()) {  // dropped while writing: the file is not kept
        (void)fs_.remove(job.out_file, "lipsync");
        return;
      }
      r.file = job.out_file;
      r.timings = std::move(*t);
      log::debug("lipsync", "line {}: {} written ({:.1f} ms align, {:.1f} ms convert, {} added words)", job.queue_id,
                 job.out_file.generic_string(), r.stats.align_ms, r.stats.convert_ms, r.stats.added_words);
    } else {
      r.reason = "failed";
      r.stats.detail = "write failed: " + w.error().detail;
    }
  } else {
    if (t.error() == AlignFailure::Cancelled) return;
    r.reason = reason_of(t.error());
  }
  if (!r.file)  // Logged with the line and the reason, no notification here
    log::info("lipsync", "line {}: no phoneme timings ({}): {}", job.queue_id, r.reason, r.stats.detail);
  {
    std::lock_guard lock(mu_);
    const auto it = jobs_.find(job.queue_id);
    if (it == jobs_.end() || it->second.cancelled()) {  // cancelled after the result: discarded
      if (r.file) (void)fs_.remove(*r.file, "lipsync");
      return;
    }
    jobs_.erase(it);
  }
  if (post_) post_(UiTask{[done, r = std::move(r)] { done(r); }});
}

}  // namespace ulana::lipsync
