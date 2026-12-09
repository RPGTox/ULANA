// Validated values applied by "Apply recommended
// settings". Add a row here each time a value is validated by measurement or listening.
#include <cstdint>

#include "core/config/catalog.hpp"

namespace ulana {

void register_recommended_values(Catalog& c) {
  c.set_recommended("tts_precision", std::string("fp32"),
                    "int8 voices crackle on some voices and words (listening test).");
  c.set_recommended("tts_threads", std::int64_t{0},
                    "Automatic: 2 threads while a game runs keep its frame rate drop under 12 %.");
  c.set_recommended("stt_model", std::string("small-q5_1"),
                    "base-q5_1 got 2 French sentences out of 10 right, small-q5_1 9 out of 10.");
  c.set_recommended("stt_use_gpu", true,
                    "About 0.3 s on the graphics card instead of 3 s on the processor with a game running.");
}

}  // namespace ulana
