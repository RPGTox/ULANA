// Model jobs: one job at a time downloads a model's sources into
// models/.downloads/<job>/, checks each against its SHA-256, converts them when the model needs it, checks every
// output against the catalog, then moves the outputs into models/ (a missing model folder is moved whole, by one
// rename) and records them in the engine's manifest. job.json keeps the state after every file, so a cancelled or
// interrupted job resumes without downloading checked files again. The Hugging Face token is never saved there.
#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "core/clock.hpp"
#include "core/models/catalog.hpp"
#include "core/models/downloader.hpp"

namespace ulana::models {

enum class JobState { Queued, Downloading, Verifying, Converting, Installing, Ready, Failed, Cancelled };
enum class JobError { None, TokenInvalid, TermsNotAccepted, NotFound, Network, Checksum, DiskFull, OutputMismatch, Busy,
                      ReadOnly, Convert, Other };

std::string_view job_state_name(JobState s);

struct JobRequest {
  std::string model;
  std::vector<std::string> variants;  // empty = the default variant
  std::optional<Secret> token;        // gated sources (Pocket TTS)
};

struct JobView {
  std::string id, model;
  std::vector<std::string> variants;
  JobState state = JobState::Queued;
  JobError error = JobError::None;
  std::string message;  // what happened and what to do (failures), or the current step
  std::uint64_t done_bytes = 0, total_bytes = 0;
  double bytes_per_s = 0;
  double convert_fraction = -1;  // 0..1 while converting, when the converter tells
  bool sources_checked = false;  // all sources downloaded and checked (the conversion steps follow)
  bool resumable = false;  // cancelled / failed with files kept
};

// Converts the checked sources (in `src_dir`, at their source paths) into the outputs (in `out_dir`, at their output
// paths under models/). Implemented by the Pocket TTS and Qwen3-TTS converters; tests use fakes.
class IConverter {
 public:
  virtual ~IConverter() = default;
  // Empty string = success, else the reason.
  virtual std::string convert(const CatalogModel& model, const std::vector<std::string>& variants,
                              const std::filesystem::path& src_dir, const std::filesystem::path& out_dir,
                              const CancelToken& cancel, const std::function<void(double)>& progress) = 0;
};

class ModelJobs {
 public:
  struct Deps {
    IFileSystem& fs;
    IDownloader& downloader;
    const Catalog& catalog;
    std::filesystem::path models_dir;
    const IClock& clock;
    // Runs a job body off the UI thread (the jobs worker); tests run it at once.
    std::function<void(std::function<void()>)> run;
    // Back on the UI thread: a job changed (progress, state).
    std::function<void(std::function<void()>)> post;
    std::function<void(const JobView&)> on_event;
    std::map<Kind, IConverter*> converters;
  };

  explicit ModelJobs(Deps deps);
  ~ModelJobs();

  // Queues a job (refused with the reason: unknown model, conversion during a conversation, read-only folder,
  // not enough disk space). Returns the job id.
  Expected<std::string, std::string> start(JobRequest request, bool conversation_running);
  void cancel(const std::string& job_id);
  // Jobs left in models/.downloads by an earlier run, offered for resume (never started on their own).
  void load_pending();
  // Resumes a pending / cancelled / failed job (a gated one needs the token again).
  Expected<std::string, std::string> resume(const std::string& job_id, std::optional<Secret> token, bool conversation_running);

  std::vector<JobView> jobs() const;
  std::optional<JobView> job_for(std::string_view model) const;  // the latest job of a model
  bool busy() const;        // a job runs or waits
  bool converting() const;  // a conversion runs or waits (no conversation may start)

  std::filesystem::path downloads_dir() const { return deps_.models_dir / ".downloads"; }

 private:
  struct Job {
    JobView view;
    std::optional<Secret> token;
    CancelToken cancel;
    std::vector<bool> verified;  // per source
  };

  void run_next();
  void body(std::shared_ptr<Job> job);
  void publish(const std::shared_ptr<Job>& job);
  bool save_state(const Job& job);
  std::string fail(Job& job, JobError e, std::string message);
  std::string install(Job& job, const CatalogModel& m, const std::filesystem::path& dir);
  std::string write_manifest(const CatalogModel& m);
  bool is_convert(const std::string& model) const;

  Deps deps_;
  mutable std::mutex mu_;
  std::vector<std::shared_ptr<Job>> jobs_;
  bool running_ = false;
  std::shared_ptr<std::atomic<bool>> alive_ = std::make_shared<std::atomic<bool>>(true);
};

// User-facing text of an error (what happened and what to do).
std::string job_error_text(JobError e, const CatalogModel* m);

}  // namespace ulana::models
