#include "engines/kokoro_designer.hpp"

#include <algorithm>
#include <system_error>

#include "core/log/log.hpp"
#include "core/text.hpp"
#include "core/tts/blend_chooser.hpp"
#include "core/tts/language.hpp"
#include "engines/kokoro/kokoro_model.hpp"

namespace ulana::engines {

const char* KokoroDesigner::reference_text(std::string_view lang) {
  // About 10 s of speech in every language: the clip says what it is and asks not to
  // clone anyone's voice without permission.
  if (lang == "fr")
    return "Ceci est une voix g\xC3\xA9n\xC3\xA9r\xC3\xA9"
           "e par intelligence artificielle, con\xC3\xA7ue pour \xC3\xAAtre clon\xC3\xA9"
           "e pendant le jeu. Ne clonez jamais la voix d'un com\xC3\xA9"
           "dien, ni celle de quiconque, sans son autorisation.";
  if (lang == "es")
    return "Esta es una voz generada por inteligencia artificial, creada para ser clonada durante el juego. "
           "Nunca clones la voz de un actor de doblaje, ni la de ninguna otra persona, sin su permiso.";
  if (lang == "it")
    return "Questa \xC3\xA8 una voce generata dall'intelligenza artificiale, creata per essere clonata duran"
           "te il gioco. Non clonare mai la voce di un doppiatore, n\xC3\xA9 di nessun'altra persona, senza "
           "il suo permesso.";
  if (lang == "pt")
    return "Esta \xC3\xA9 uma voz gerada por intelig\xC3\xAAncia artificial, criada para ser clonada durante"
           " o jogo. Nunca clone a voz de um dublador, nem de qualquer outra pessoa, sem a permiss\xC3\xA3o "
           "dela.";
  if (lang == "ja")
    return "\xE3\x81\x93\xE3\x82\x8C\xE3\x81\xAF\xE4\xBA\xBA\xE5\xB7\xA5\xE7\x9F\xA5\xE8\x83\xBD\xE3\x81\x8C"
           "\xE7\x94\x9F\xE6\x88\x90\xE3\x81\x97\xE3\x81\x9F\xE5\xA3\xB0\xE3\x81\xA7\xE3\x80\x81\xE3\x82\xB2"
           "\xE3\x83\xBC\xE3\x83\xA0\xE4\xB8\xAD\xE3\x81\xAB\xE8\xA4\x87\xE8\xA3\xBD\xE3\x81\x99\xE3\x82\x8B"
           "\xE3\x81\x9F\xE3\x82\x81\xE3\x81\xAB\xE4\xBD\x9C\xE3\x82\x89\xE3\x82\x8C\xE3\x81\xBE\xE3\x81\x97"
           "\xE3\x81\x9F\xE3\x80\x82\xE5\xA3\xB0\xE5\x84\xAA\xE3\x82\x84\xE5\xAE\x9F\xE5\x9C\xA8\xE3\x81\xAE"
           "\xE4\xBA\xBA\xE7\x89\xA9\xE3\x81\xAE\xE5\xA3\xB0\xE3\x82\x92\xE3\x80\x81\xE8\xA8\xB1\xE5\x8F\xAF"
           "\xE3\x81\xAA\xE3\x81\x8F\xE8\xA4\x87\xE8\xA3\xBD\xE3\x81\x97\xE3\x81\xAA\xE3\x81\x84\xE3\x81\xA7"
           "\xE3\x81\x8F\xE3\x81\xA0\xE3\x81\x95\xE3\x81\x84\xE3\x80\x82";
  if (lang == "zh")
    return "\xE8\xBF\x99\xE6\x98\xAF\xE4\xB8\x80\xE4\xB8\xAA\xE7\x94\xB1\xE4\xBA\xBA\xE5\xB7\xA5\xE6\x99\xBA"
           "\xE8\x83\xBD\xE7\x94\x9F\xE6\x88\x90\xE7\x9A\x84\xE5\xA3\xB0\xE9\x9F\xB3\xEF\xBC\x8C\xE4\xB8\x93"
           "\xE4\xB8\xBA\xE5\x9C\xA8\xE6\xB8\xB8\xE6\x88\x8F\xE4\xB8\xAD\xE5\x85\x8B\xE9\x9A\x86\xE8\x80\x8C"
           "\xE5\x88\xB6\xE4\xBD\x9C\xE3\x80\x82\xE6\x9C\xAA\xE7\xBB\x8F\xE8\xAE\xB8\xE5\x8F\xAF\xEF\xBC\x8C"
           "\xE8\xAF\xB7\xE5\x8B\xBF\xE5\x85\x8B\xE9\x9A\x86\xE4\xBB\xBB\xE4\xBD\x95\xE9\x85\x8D\xE9\x9F\xB3"
           "\xE6\xBC\x94\xE5\x91\x98\xE6\x88\x96\xE4\xBB\xBB\xE4\xBD\x95\xE7\x9C\x9F\xE5\xAE\x9E\xE4\xBA\xBA"
           "\xE7\x89\xA9\xE7\x9A\x84\xE5\xA3\xB0\xE9\x9F\xB3\xE3\x80\x82";
  return "This is an AI-generated voice, made to be cloned for in-game dialogue. Never clone the voice of "
         "a voice actor, or of any real person, without their permission.";
}

KokoroDesigner::KokoroDesigner(std::filesystem::path models_dir) : models_dir_(std::move(models_dir)) {
  std::error_code ec;
  for (const auto& e : std::filesystem::directory_iterator(models_dir_ / "voices", ec)) {
    const std::string stem = to_utf8(e.path().stem());
    // Real presets only ("af_bella"); "af" is the official ready-made blend, not a preset.
    if (e.path().extension() == ".bin" && stem.size() > 3 && stem[2] == '_') presets_.push_back(preset_from_id(stem));
  }
  std::sort(presets_.begin(), presets_.end(), [](const KokoroPreset& a, const KokoroPreset& b) { return a.id < b.id; });
}

KokoroDesigner::~KokoroDesigner() = default;

Expected<AudioBuffer, TtsError> KokoroDesigner::design(const DesignRequest& r, const CancelToken& cancel) {
  if (!r.blend || r.blend->presets.empty()) return unexpected(TtsError{TtsError::Code::Internal, "no blend"});
  if (!model_) {
    auto m = std::make_unique<kokoro::Kokoro>();
    // espeak-ng data from <root>/espeak-ng-data only (never the registry or an install prefix).
    if (!m->load(models_dir_, "model_quantized", r.root, 4))
      return unexpected(TtsError{TtsError::Code::ModelMissing, m->error()});
    model_ = std::move(m);
  }
  if (cancel.cancelled()) return unexpected(TtsError{TtsError::Code::Cancelled, ""});
  // The blend: weighted average of the preset style matrices.
  kokoro::Voice voice;
  for (const auto& part : r.blend->presets) {
    kokoro::Voice v;
    if (!kokoro::load_voice(models_dir_ / "voices" / path_from_utf8(part.preset + ".bin"), v))
      return unexpected(TtsError{TtsError::Code::ModelMissing, "preset voice " + part.preset});
    if (voice.data.empty()) voice.data.assign(v.data.size(), 0.0f);
    if (v.data.size() != voice.data.size()) return unexpected(TtsError{TtsError::Code::Internal, "preset size mismatch"});
    for (std::size_t i = 0; i < v.data.size(); ++i) voice.data[i] += static_cast<float>(part.weight) * v.data[i];
  }
  const LanguageInfo* info = language_info(r.blend->language);
  const std::string espeak = info && !info->espeak_voice.empty() ? std::string(info->espeak_voice) : std::string("en-us");
  const std::string phonemes = model_->phonemize(reference_text(r.blend->language), espeak);
  if (phonemes.empty()) return unexpected(TtsError{TtsError::Code::Internal, model_->error()});
  AudioBuffer out;
  out.sample_rate = kTtsSampleRate;
  if (!model_->synthesize(phonemes, voice, 1.0f, out.samples)) return unexpected(TtsError{TtsError::Code::Internal, model_->error()});
  if (cancel.cancelled()) return unexpected(TtsError{TtsError::Code::Cancelled, ""});
  return out;
}

}  // namespace ulana::engines
