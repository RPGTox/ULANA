// LipsyncService: makes .ulana.ls files on its
// own worker thread, one job per playback line, cancellable, results posted to the UI thread. Used by the
// game output (App) and the voice tester. Never blocks its caller.
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>

#include "core/app/messages.hpp"
#include "core/fs/fs.hpp"
#include "core/lipsync/phoneme_aligner.hpp"
#include "core/platform/services.hpp"
#include "core/util/worker.hpp"

namespace ulana::lipsync {

struct LipsyncResult {
  std::uint64_t queue_id = 0;
  std::optional<std::filesystem::path> file;  // written (complete) .ulana.ls
  std::string reason;                         // "no_model" / "failed" when there is no file
  std::optional<LipTimings> timings;          // what was written (voice tester)
  AlignStats stats;
};

class LipsyncService {
 public:
  LipsyncService(IFileSystem& fs, IThreadControl* threads, std::unique_ptr<IPhonemeAligner> aligner, PostToUi post);
  ~LipsyncService();
  LipsyncService(const LipsyncService&) = delete;
  LipsyncService& operator=(const LipsyncService&) = delete;

  struct Job {
    std::uint64_t queue_id = 0;
    AlignRequest request;
    std::filesystem::path out_file;
    std::string audio_name;                    // header "audio" (file name of the clip), may be empty
    std::optional<std::uint64_t> line_id;      // header "line_id"
  };
  // Queues the job; `done` runs on the UI thread, never for a cancelled job.
  void request(Job job, std::function<void(LipsyncResult)> done);
  // A dropped line: its job is removed, or its result discarded and its file not kept.
  void cancel(std::uint64_t queue_id);
  void cancel_all();
  // Loads the language's model on the worker, so the first line does not wait for it.
  void warm_up(const LanguageCode& lang);
  // Whether the aligner has a model for the language (asked on the worker; cached).
  bool has_language(const LanguageCode& lang);
  // Tests / shutdown: blocks until no job is queued or running.
  void wait_idle();

 private:
  void run(const Job& job, const CancelToken& cancel, const std::function<void(LipsyncResult)>& done);

  IFileSystem& fs_;
  std::unique_ptr<IPhonemeAligner> aligner_;
  PostToUi post_;
  std::mutex mu_;
  std::map<std::uint64_t, CancelToken> jobs_;           // queued or running
  std::map<LanguageCode, bool> languages_;              // has_language cache
  std::mutex aligner_mu_;                               // the aligner is used by one thread at a time
  Worker worker_;  // last: joined first
};

}  // namespace ulana::lipsync
