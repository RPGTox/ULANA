#include "core/models/model_jobs.hpp"

#include <algorithm>
#include <chrono>

#include <nlohmann/json.hpp>

#include "core/log/log.hpp"
#include "core/text.hpp"
#include "core/util/sha256.hpp"

namespace ulana::models {

namespace {
using json = nlohmann::json;
constexpr const char* kCaller = "model downloads";

std::string mb(std::uint64_t bytes) { return std::to_string((bytes + 500000) / 1000000) + " MB"; }

std::string safe_id(std::string_view model) {
  std::string s(model);
  std::replace(s.begin(), s.end(), ':', '_');
  return s;
}

// SHA-256 of a file read in 16 MB pieces (no whole-file read).
std::optional<std::string> file_sha256(IFileSystem& fs, const std::filesystem::path& p, const CancelToken& cancel) {
  auto h = fs.open_read(p);
  if (!h) return std::nullopt;
  Sha256 sha;
  const std::uint64_t size = (*h)->size();
  constexpr std::size_t kChunk = 16u << 20;
  for (std::uint64_t at = 0; at < size; at += kChunk) {
    if (cancel.cancelled()) return std::nullopt;
    auto part = (*h)->read_at(at, kChunk);
    if (!part) return std::nullopt;
    sha.update(*part);
  }
  const auto d = sha.finish();
  return to_hex(d.data(), d.size());
}
}  // namespace

std::string_view job_state_name(JobState s) {
  switch (s) {
    case JobState::Queued: return "queued";
    case JobState::Downloading: return "downloading";
    case JobState::Verifying: return "checking";
    case JobState::Converting: return "converting";
    case JobState::Installing: return "installing";
    case JobState::Ready: return "ready";
    case JobState::Failed: return "failed";
    case JobState::Cancelled: return "cancelled";
  }
  return "";
}

std::string job_error_text(JobError e, const CatalogModel* m) {
  const std::string name = m ? m->display_name : std::string("the model");
  switch (e) {
    case JobError::None: return {};
    case JobError::TokenInvalid:
      return "Hugging Face refused the token: check it (Hugging Face > Settings > Access Tokens, a \"read\" token) and try again.";
    case JobError::TermsNotAccepted:
      return "This Hugging Face account has not accepted Kyutai's terms for Pocket TTS: open huggingface.co/kyutai/pocket-tts, "
             "accept them with this account, then try again.";
    case JobError::NotFound: return "A file of " + name + " was not found on Hugging Face (ULANA's list is out of date).";
    case JobError::Network:
      return "No connection to Hugging Face: check the network (a proxy or an antivirus may block it), then retry. "
             "What was already downloaded is kept.";
    case JobError::Checksum: return "A downloaded file of " + name + " is not the expected one (twice): retry later.";
    case JobError::DiskFull: return "Not enough free disk space for " + name + ".";
    case JobError::OutputMismatch:
      return "The converted files of " + name + " are not the expected ones: the conversion was stopped and nothing was installed.";
    case JobError::Busy: return "End the conversation first: a conversion uses a lot of processor time.";
    case JobError::ReadOnly: return "The ULANA folder cannot be written to: move ULANA to a folder you can write to.";
    case JobError::Convert: return "The conversion of " + name + " failed.";
    case JobError::Other: return "The download of " + name + " failed.";
  }
  return {};
}

ModelJobs::ModelJobs(Deps deps) : deps_(std::move(deps)) {}

ModelJobs::~ModelJobs() {
  alive_->store(false);
  std::lock_guard lock(mu_);
  for (auto& j : jobs_) j->cancel.cancel();
}

bool ModelJobs::is_convert(const std::string& model) const {
  const CatalogModel* m = deps_.catalog.find(model);
  return m && m->kind != Kind::Download;
}

Expected<std::string, std::string> ModelJobs::start(JobRequest request, bool conversation_running) {
  const CatalogModel* m = deps_.catalog.find(request.model);
  if (!m) return unexpected("Unknown model: " + request.model);
  if (m->kind != Kind::Download && conversation_running) return unexpected(job_error_text(JobError::Busy, m));
  if (!deps_.fs.check_write(downloads_dir() / "x")) {
    log::warn("models", "cannot write to {}", to_utf8(downloads_dir()));
    return unexpected(job_error_text(JobError::ReadOnly, m) + " (" + to_utf8(downloads_dir()) + ")");
  }
  for (const auto& v : request.variants)
    if (!m->variant(v)) return unexpected("Unknown variant " + v + " of " + m->display_name);
  {
    std::lock_guard lock(mu_);
    for (const auto& j : jobs_)
      if (j->view.model == request.model && (j->view.state == JobState::Queued || j->view.state == JobState::Downloading ||
                                             j->view.state == JobState::Verifying || j->view.state == JobState::Converting ||
                                             j->view.state == JobState::Installing))
        return unexpected(m->display_name + " is already being prepared.");
  }
  // Disk: the sources and the outputs side by side at the peak, plus 5 %.
  std::uint64_t need = m->source_bytes();
  if (m->kind != Kind::Download)
    for (const auto& o : m->outputs(request.variants)) need += o.bytes;
  need += need / 20;
  if (auto free = deps_.fs.free_space(deps_.models_dir); free && *free < need)
    return unexpected(job_error_text(JobError::DiskFull, m) + " Needed: " + mb(need) + ", free: " + mb(*free) + ".");

  auto job = std::make_shared<Job>();
  const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(deps_.clock.wall_now().time_since_epoch()).count();
  job->view.id = safe_id(m->id) + "-" + std::to_string(ms);
  job->view.model = m->id;
  job->view.variants = request.variants;
  job->view.total_bytes = m->source_bytes();
  job->view.message = "Waiting";
  job->token = std::move(request.token);
  job->verified.assign(m->sources.size(), false);
  if (!save_state(*job)) return unexpected(job_error_text(JobError::ReadOnly, m));
  {
    std::lock_guard lock(mu_);
    jobs_.push_back(job);
  }
  log::info("models", "job {} queued: {}", job->view.id, m->id);
  publish(job);
  run_next();
  return job->view.id;
}

void ModelJobs::cancel(const std::string& job_id) {
  std::shared_ptr<Job> job;
  {
    std::lock_guard lock(mu_);
    for (auto& j : jobs_)
      if (j->view.id == job_id) job = j;
    if (!job) return;
    if (job->view.state == JobState::Queued) {
      job->view.state = JobState::Cancelled;
      job->view.resumable = true;
      job->view.message = "Cancelled";
    }
  }
  job->cancel.cancel();
  publish(job);
}

void ModelJobs::load_pending() {
  auto entries = deps_.fs.list(downloads_dir());
  if (!entries) return;
  for (const auto& e : *entries) {
    if (!e.is_directory) continue;
    auto text = deps_.fs.read_text(e.path / "job.json");
    if (!text) continue;
    json j = json::parse(*text, nullptr, false);
    if (j.is_discarded()) continue;
    const CatalogModel* m = deps_.catalog.find(j.value("model", ""));
    if (!m) continue;
    auto job = std::make_shared<Job>();
    job->view.id = j.value("id", to_utf8(e.path.filename()));
    job->view.model = m->id;
    if (j.contains("variants"))
      for (const auto& v : j["variants"]) job->view.variants.push_back(v.get<std::string>());
    job->view.state = JobState::Cancelled;
    job->view.resumable = true;
    job->view.total_bytes = m->source_bytes();
    job->view.message = "Interrupted: resume to finish it.";
    job->verified.assign(m->sources.size(), false);
    if (j.contains("verified"))
      for (const auto& p : j["verified"])
        for (std::size_t i = 0; i < m->sources.size(); ++i)
          if (m->sources[i].path == p.get<std::string>()) job->verified[i] = true;
    std::lock_guard lock(mu_);
    if (std::none_of(jobs_.begin(), jobs_.end(), [&](const auto& x) { return x->view.id == job->view.id; })) jobs_.push_back(job);
  }
}

Expected<std::string, std::string> ModelJobs::resume(const std::string& job_id, std::optional<Secret> token,
                                                      bool conversation_running) {
  std::shared_ptr<Job> job;
  {
    std::lock_guard lock(mu_);
    for (auto& j : jobs_)
      if (j->view.id == job_id) job = j;
  }
  if (!job) return unexpected(std::string("No such job."));
  if (job->view.state != JobState::Cancelled && job->view.state != JobState::Failed)
    return unexpected(std::string("The job is not stopped."));
  const CatalogModel* m = deps_.catalog.find(job->view.model);
  if (m && m->kind != Kind::Download && conversation_running) return unexpected(job_error_text(JobError::Busy, m));
  {
    std::lock_guard lock(mu_);
    job->view.state = JobState::Queued;
    job->view.error = JobError::None;
    job->view.message = "Waiting";
    job->view.resumable = false;
    job->view.sources_checked = false;
    job->view.convert_fraction = -1;
    job->cancel = CancelToken();
    if (token) job->token = std::move(token);
  }
  publish(job);
  run_next();
  return job->view.id;
}

std::vector<JobView> ModelJobs::jobs() const {
  std::lock_guard lock(mu_);
  std::vector<JobView> out;
  for (const auto& j : jobs_) out.push_back(j->view);
  return out;
}

std::optional<JobView> ModelJobs::job_for(std::string_view model) const {
  std::lock_guard lock(mu_);
  for (auto it = jobs_.rbegin(); it != jobs_.rend(); ++it)
    if ((*it)->view.model == model) return (*it)->view;
  return std::nullopt;
}

bool ModelJobs::busy() const {
  std::lock_guard lock(mu_);
  return running_ || std::any_of(jobs_.begin(), jobs_.end(), [](const auto& j) { return j->view.state == JobState::Queued; });
}

bool ModelJobs::converting() const {
  std::lock_guard lock(mu_);
  for (const auto& j : jobs_) {
    const auto s = j->view.state;
    const bool active = s == JobState::Queued || s == JobState::Downloading || s == JobState::Verifying ||
                        s == JobState::Converting || s == JobState::Installing;
    if (active && is_convert(j->view.model)) return true;
  }
  return false;
}

void ModelJobs::publish(const std::shared_ptr<Job>& job) {
  JobView v;
  {
    std::lock_guard lock(mu_);
    v = job->view;
  }
  if (!deps_.on_event) return;
  auto alive = alive_;
  auto cb = deps_.on_event;
  deps_.post([alive, cb, v] {
    if (alive->load()) cb(v);
  });
}

bool ModelJobs::save_state(const Job& job) {
  const CatalogModel* m = deps_.catalog.find(job.view.model);
  json j;
  j["format"] = 1;
  j["id"] = job.view.id;
  j["model"] = job.view.model;
  j["variants"] = job.view.variants;
  j["verified"] = json::array();
  if (m)
    for (std::size_t i = 0; i < m->sources.size() && i < job.verified.size(); ++i)
      if (job.verified[i]) j["verified"].push_back(m->sources[i].path);
  const auto dir = downloads_dir() / path_from_utf8(job.view.id);
  (void)deps_.fs.create_directories(dir, kCaller);  // the folder is new for a new job
  auto r = deps_.fs.write_atomic(dir / "job.json", j.dump(2) + "\n", kCaller);
  if (!r) log::warn("models", "job {}: cannot write job.json: {}", job.view.id, r.error().detail);
  return r.has_value();
}

void ModelJobs::run_next() {
  std::shared_ptr<Job> next;
  {
    std::lock_guard lock(mu_);
    if (running_) return;
    for (auto& j : jobs_)
      if (j->view.state == JobState::Queued) {
        next = j;
        break;
      }
    if (!next) return;
    running_ = true;
  }
  auto alive = alive_;
  deps_.run([this, alive, next] {
    if (!alive->load()) return;
    body(next);
    {
      std::lock_guard lock(mu_);
      running_ = false;
    }
    deps_.post([this, alive] {
      if (alive->load()) run_next();
    });
  });
}

std::string ModelJobs::fail(Job& job, JobError e, std::string message) {
  const CatalogModel* m = deps_.catalog.find(job.view.model);
  std::lock_guard lock(mu_);
  job.view.state = e == JobError::None ? JobState::Cancelled : JobState::Failed;
  job.view.error = e;
  job.view.message = message.empty() ? job_error_text(e, m) : std::move(message);
  job.view.resumable = true;
  job.view.bytes_per_s = 0;
  return job.view.message;
}

void ModelJobs::body(std::shared_ptr<Job> job) {
  const CatalogModel* m = deps_.catalog.find(job->view.model);
  if (!m) return;
  const auto dir = downloads_dir() / path_from_utf8(job->view.id);
  const auto set = [&](JobState s, std::string msg) {
    {
      std::lock_guard lock(mu_);
      job->view.state = s;
      job->view.message = std::move(msg);
    }
    publish(job);
  };
  const auto stopped = [&] {
    if (!job->cancel.cancelled()) return false;
    fail(*job, JobError::None, "Cancelled: what was downloaded is kept for a resume.");
    log::info("models", "job {} cancelled", job->view.id);
    publish(job);
    return true;
  };

  // 1. Downloads, smallest gated first (a refused token shows at once), then the rest.
  std::vector<std::size_t> order(m->sources.size());
  for (std::size_t i = 0; i < order.size(); ++i) order[i] = i;
  std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
    if (m->sources[a].gated != m->sources[b].gated) return m->sources[a].gated;
    return m->sources[a].bytes < m->sources[b].bytes;
  });
  std::uint64_t done_before = 0;
  for (std::size_t i : order)
    if (job->verified[i]) done_before += m->sources[i].bytes;
  for (std::size_t i : order) {
    const Source& s = m->sources[i];
    const auto final_path = dir / "src" / path_from_utf8(s.path);
    if (job->verified[i] && deps_.fs.exists(final_path)) continue;
    job->verified[i] = false;
    if (stopped()) return;
    bool ok = false;
    for (int attempt = 0; attempt < 2 && !ok; ++attempt) {
      auto part = final_path;
      part += ".part";
      (void)deps_.fs.create_directories(part.parent_path(), kCaller);
      set(JobState::Downloading, "Downloading " + s.path);
      DownloadRequest rq{s.url(), s.gated ? job->token : std::nullopt, part, s.bytes};
      const std::uint64_t base = done_before;
      const auto r = deps_.downloader.fetch(
          deps_.fs, rq,
          [&](const DownloadProgress& p) {
            {
              std::lock_guard lock(mu_);
              job->view.done_bytes = base + p.done;
              job->view.bytes_per_s = p.bytes_per_s;
            }
            publish(job);
          },
          job->cancel);
      if (r.error == DownloadError::Cancelled || job->cancel.cancelled()) {
        (void)stopped();
        return;
      }
      if (r.error != DownloadError::None) {
        JobError e = JobError::Other;
        switch (r.error) {
          case DownloadError::Unauthorized: e = JobError::TokenInvalid; break;
          case DownloadError::Forbidden: e = s.gated ? JobError::TermsNotAccepted : JobError::Other; break;
          case DownloadError::NotFound: e = JobError::NotFound; break;
          case DownloadError::Network:
          case DownloadError::Stalled: e = JobError::Network; break;
          case DownloadError::DiskFull: e = JobError::DiskFull; break;
          default: break;
        }
        log::warn("models", "job {}: {} failed (HTTP {}): {}", job->view.id, s.path, r.http_status, r.detail);
        fail(*job, e, "");
        (void)save_state(*job);
        publish(job);
        return;
      }
      set(JobState::Verifying, "Checking " + s.path);
      const auto st = deps_.fs.stat(part);
      const auto hash = st && st->size == s.bytes ? file_sha256(deps_.fs, part, job->cancel) : std::nullopt;
      if (job->cancel.cancelled()) {
        (void)stopped();
        return;
      }
      if (hash && *hash == s.sha256) {
        (void)deps_.fs.remove(final_path, kCaller);
        if (!deps_.fs.rename(part, final_path, kCaller)) break;
        ok = true;
      } else {
        log::warn("models", "job {}: {} is not the expected file (attempt {}), downloaded again", job->view.id, s.path, attempt + 1);
        (void)deps_.fs.remove(part, kCaller);
      }
    }
    if (!ok) {
      fail(*job, JobError::Checksum, "");
      (void)save_state(*job);
      publish(job);
      return;
    }
    job->verified[i] = true;
    done_before += s.bytes;
    (void)save_state(*job);
  }

  // 2. Conversion (Pocket TTS, Qwen3-TTS), then every output checked against the catalog.
  const auto outputs = m->outputs(job->view.variants);
  std::filesystem::path out_dir = dir / "out";
  if (m->kind != Kind::Download) {
    if (stopped()) return;
    IConverter* conv = deps_.converters.count(m->kind) ? deps_.converters.at(m->kind) : nullptr;
    if (!conv) {
      fail(*job, JobError::Convert, "This version of ULANA cannot convert " + m->display_name + " yet.");
      publish(job);
      return;
    }
    (void)remove_tree(deps_.fs, out_dir, kCaller);
    {
      std::lock_guard lock(mu_);
      job->view.sources_checked = true;
    }
    set(JobState::Converting, "Converting " + m->display_name);
    const std::string err = conv->convert(*m, job->view.variants, dir / "src", out_dir, job->cancel, [&](double f) {
      {
        std::lock_guard lock(mu_);
        job->view.message = "Converting " + m->display_name + " (" + std::to_string(static_cast<int>(f * 100)) + " %)";
        job->view.convert_fraction = f;
      }
      publish(job);
    });
    if (stopped()) return;
    if (!err.empty()) {
      log::warn("models", "job {}: conversion failed: {}", job->view.id, err);
      fail(*job, JobError::Convert, job_error_text(JobError::Convert, m) + " " + err);
      publish(job);
      return;
    }
    set(JobState::Verifying, "Checking the converted files");
    for (const auto& o : outputs) {
      const auto p = out_dir / path_from_utf8(o.path);
      const auto hash = file_sha256(deps_.fs, p, job->cancel);
      if (stopped()) return;
      if (!hash || *hash != o.sha256) {
        log::warn("models", "job {}: converted {} differs from the catalog ({})", job->view.id, o.path, hash.value_or("missing"));
        fail(*job, JobError::OutputMismatch, "");
        publish(job);
        return;
      }
    }
  }

  // 3. Install.
  set(JobState::Installing, "Installing " + m->display_name);
  if (const std::string err = install(*job, *m, dir); !err.empty()) {
    fail(*job, JobError::Other, "Could not install " + m->display_name + ": " + err);
    publish(job);
    return;
  }
  if (const std::string err = write_manifest(*m); !err.empty()) log::warn("models", "manifest of {} not written: {}", m->id, err);
  (void)remove_tree(deps_.fs, dir, kCaller);
  {
    std::lock_guard lock(mu_);
    job->view.state = JobState::Ready;
    job->view.message = m->display_name + " is ready.";
    job->view.done_bytes = job->view.total_bytes;
    job->view.bytes_per_s = 0;
  }
  log::info("models", "job {}: {} installed", job->view.id, m->id);
  publish(job);
}

std::string ModelJobs::install(Job& job, const CatalogModel& m, const std::filesystem::path& dir) {
  // Where each output comes from: the converter's out/ folder, or (downloads) the source with the same file name.
  const auto outputs = m.outputs(job.view.variants);
  std::vector<std::pair<std::filesystem::path, std::filesystem::path>> moves;  // from, to (under models/)
  for (const auto& o : outputs) {
    std::filesystem::path from;
    if (m.kind == Kind::Download) {
      for (const auto& s : m.sources)
        if (o.path.size() >= s.path.size() && o.path.compare(o.path.size() - s.path.size(), s.path.size(), s.path) == 0)
          from = dir / "src" / path_from_utf8(s.path);
      if (from.empty()) return "no source for " + o.path;
    } else {
      from = dir / "out" / path_from_utf8(o.path);
    }
    moves.emplace_back(from, path_from_utf8(o.path));
  }
  // A model folder that does not exist yet is built aside and moved whole (one rename): never a partial model.
  // Unit folder: pocket_tts/<language>, else the engine folder (kokoro, qwen3_tts, whisper).
  std::filesystem::path unit = path_from_utf8(outputs.front().path).parent_path();
  if (m.kind != Kind::PocketConvert) unit = *path_from_utf8(outputs.front().path).begin();
  const auto target_unit = deps_.models_dir / unit;
  if (!deps_.fs.exists(target_unit)) {
    const auto staging = dir / "install" / unit;
    for (const auto& [from, to] : moves) {
      const auto dest = dir / "install" / to;
      (void)deps_.fs.create_directories(dest.parent_path(), kCaller);
      if (auto r = deps_.fs.rename(from, dest, kCaller); !r) return r.error().detail;
    }
    if (auto r = deps_.fs.create_directories(target_unit.parent_path(), kCaller); !r) return r.error().detail;
    if (auto r = deps_.fs.rename(staging, target_unit, kCaller); !r) return r.error().detail;
    return {};
  }
  for (const auto& [from, to] : moves) {
    const auto dest = deps_.models_dir / to;
    (void)deps_.fs.create_directories(dest.parent_path(), kCaller);
    if (deps_.fs.exists(dest)) (void)deps_.fs.remove(dest, kCaller);
    if (auto r = deps_.fs.rename(from, dest, kCaller); !r) return r.error().detail;
  }
  return {};
}

std::string ModelJobs::write_manifest(const CatalogModel& m) {
  if (!m.manifest.is_object() || !m.manifest.contains("file")) return {};
  const auto file = deps_.models_dir / path_from_utf8(m.manifest["file"].get<std::string>());
  const std::string key = m.manifest.value("key", std::string("file"));
  json list = json::array();
  if (auto text = deps_.fs.read_text(file)) {
    std::string t = *text;
    if (t.rfind("\xEF\xBB\xBF", 0) == 0) t.erase(0, 3);  // older manifests were written with a BOM
    json j = json::parse(t, nullptr, false);
    if (j.is_array()) list = j;
  }
  for (const auto& e : m.manifest.value("entries", json::array())) {
    bool replaced = false;
    for (auto& x : list)
      if (x.is_object() && x.value(key, std::string()) == e.value(key, std::string())) {
        x = e;
        replaced = true;
      }
    if (!replaced) list.push_back(e);
  }
  (void)deps_.fs.create_directories(file.parent_path(), kCaller);
  if (auto r = deps_.fs.write_atomic(file, list.dump(4) + "\n", kCaller); !r) return r.error().detail;
  return {};
}

}  // namespace ulana::models
