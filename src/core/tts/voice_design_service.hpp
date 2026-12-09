// VoiceDesignService: designs brand new original voices
// for voice names that have no clip, on its own worker (below-normal priority). One job per
// (game, folded voice name): later requests wait for the running one. The description file is
// written before the clip (a .json without .wav is an incomplete design, ignored).
// Regenerate writes <Name>.new.json / .wav; keep() moves the old voice to .previous/, discard()
// deletes the candidate.
#pragma once

#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/app/messages.hpp"
#include "core/clock.hpp"
#include "core/fs/fs.hpp"
#include "core/games/profile.hpp"
#include "core/tts/designed_voice.hpp"
#include "core/tts/voice_designer.hpp"
#include "core/util/worker.hpp"

namespace ulana {

enum class DesignKind { Missing, Regenerate, BlendEditor };
std::string_view design_kind_name(DesignKind k);

struct DesignJobRequest {
  std::string game_id;
  std::filesystem::path designed_dir;   // user/games/<id>/voices/designed
  std::string voice_name;
  CharacterVoiceFacts facts;
  LanguageCode language = "en";
  DesignKind kind = DesignKind::Missing;
  std::string designer_id = "kokoro";
  std::optional<BlendSpec> blend;        // blend editor
  std::optional<std::string> description;  // Qwen3 VoiceDesign (filled template)
  ProfileVoices profile;                 // Kokoro preferences
};

struct DesignOutcome {
  std::string voice_name;
  bool ok = false;
  std::string error;
  VoiceRef voice;                       // the clip written (candidate for Regenerate)
  DesignedVoiceDescription description;
  double design_ms = 0;
};

class VoiceDesignService {
 public:
  using Factory = std::function<std::unique_ptr<IVoiceDesigner>(std::string_view designer_id)>;
  struct Deps {
    IFileSystem& fs;
    const IClock& clock;
    PostToUi post;
    Factory factory;
    IThreadControl* threads = nullptr;
    std::filesystem::path root;  // ULANA root (espeak-ng data, GGML backends)
    std::function<std::filesystem::path(std::string_view designer_id)> model_dir;
    std::string ulana_version;
  };

  explicit VoiceDesignService(Deps deps);
  ~VoiceDesignService();

  // `done` is called on the UI thread when the voice exists (or failed). A second request for the
  // same (game, name) while one runs only adds its `done`.
  void request(DesignJobRequest r, std::function<void(const DesignOutcome&)> done);
  bool designing(std::string_view game_id, std::string_view voice_name) const;
  std::size_t pending() const { return waiters_.size(); }

  // Regenerate candidates.
  bool has_candidate(const std::filesystem::path& designed_dir, std::string_view voice_name) const;
  bool keep(const std::filesystem::path& designed_dir, std::string_view voice_name);
  bool discard(const std::filesystem::path& designed_dir, std::string_view voice_name);

  // Kokoro presets (blend editor); filled after the first design or warm().
  const std::vector<KokoroPreset>& presets() const { return presets_; }
  void warm(std::string designer_id);  // creates the designer on the worker (presets list)

  void cancel_all();
  void wait_idle() { worker_.wait_idle(); }

 private:
  static std::string key(std::string_view game, std::string_view name);
  DesignOutcome run(const DesignJobRequest& r, const CancelToken& cancel);  // worker
  IVoiceDesigner* designer(const std::string& id);                         // worker

  Deps deps_;
  std::map<std::string, std::vector<std::function<void(const DesignOutcome&)>>> waiters_;  // UI thread
  std::vector<KokoroPreset> presets_;  // UI copy
  CancelToken cancel_;
  // Worker-owned.
  std::map<std::string, std::unique_ptr<IVoiceDesigner>> designers_;
  Worker worker_;
};

}  // namespace ulana
