// The ULANA wordmark (images/ulana_wordmark.tga) drawn in the settings window header. Loaded once,
// resized on the CPU to the exact pixel height (sharp at every display scale), and uploaded through
// Dear ImGui's texture API: the renderer backend creates the GPU texture, so this stays OS-free.
#pragma once

#include <filesystem>
#include <memory>
#include <vector>

#include "ui/image.hpp"

struct ImTextureData;
struct ImVec2;

namespace ulana::ui {

class Wordmark {
 public:
  Wordmark();
  ~Wordmark();
  Wordmark(const Wordmark&) = delete;
  Wordmark& operator=(const Wordmark&) = delete;

  // Reads the image file (once; later calls do nothing). False when missing or not a 32-bit TGA.
  bool load(const std::filesystem::path& tga);
  bool loaded() const { return source_.width > 0; }
  // Width for a given height, in pixels (keeps the image's aspect).
  float width_for(float height) const;
  // Draws it with its top-left corner at `pos` (screen coordinates), `height` pixels tall, in the
  // current window. Needs the current ImGui context (the one of the window it is drawn in).
  void draw(const ImVec2& pos, float height);

 private:
  Image source_;
  ImTextureData* texture_ = nullptr;            // registered with the ImGui context
  std::vector<ImTextureData*> retired_;         // waiting for the backend to free them
  int texture_height_ = 0;
  bool load_tried_ = false;
};

}  // namespace ulana::ui
