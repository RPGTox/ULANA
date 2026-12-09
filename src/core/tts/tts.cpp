#include "core/tts/tts.hpp"

namespace ulana {

std::string_view tts_error_name(TtsError::Code c) {
  switch (c) {
    case TtsError::Code::ModelMissing: return "models missing";
    case TtsError::Code::NoDevice: return "no usable graphics device";
    case TtsError::Code::OutOfMemory: return "not enough memory";
    case TtsError::Code::BadClip: return "voice clip not usable";
    case TtsError::Code::Cancelled: return "cancelled";
    case TtsError::Code::Internal: return "engine error";
  }
  return "engine error";
}

}  // namespace ulana
