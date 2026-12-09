#include "ui/wordmark.hpp"

#include <imgui.h>
#include <imgui_internal.h>

#include <cmath>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>

namespace ulana::ui {

Wordmark::Wordmark() = default;

// The textures belong to the window's ImGui context: its renderer backend frees their GPU side at
// shutdown (before this object goes); only the CPU structures are deleted here.
Wordmark::~Wordmark() {
  delete texture_;
  for (ImTextureData* t : retired_) delete t;
}

bool Wordmark::load(const std::filesystem::path& tga) {
  if (load_tried_) return loaded();
  load_tried_ = true;
  std::ifstream in(tga, std::ios::binary);
  if (!in) return false;
  const std::string bytes((std::istreambuf_iterator<char>(in)), {});
  if (auto img = decode_tga(bytes)) source_ = std::move(*img);
  return loaded();
}

float Wordmark::width_for(float height) const {
  return loaded() ? height * static_cast<float>(source_.width) / static_cast<float>(source_.height) : 0.0f;
}

void Wordmark::draw(const ImVec2& pos, float height) {
  if (!loaded() || height < 4) return;
  // Textures replaced earlier: forgotten once the backend has freed them.
  for (auto it = retired_.begin(); it != retired_.end();) {
    if ((*it)->Status == ImTextureStatus_Destroyed) {
      ImGui::UnregisterUserTexture(*it);
      delete *it;
      it = retired_.erase(it);
    } else {
      ++it;
    }
  }
  const int h = static_cast<int>(std::lround(height));
  if (texture_ && texture_height_ != h) {  // display scale changed: a new texture at the new size
    texture_->DestroyPixels();  // else ImGui turns "destroyed" back into "want create"
    texture_->SetStatus(ImTextureStatus_WantDestroy);
    retired_.push_back(texture_);
    texture_ = nullptr;
  }
  if (!texture_) {
    const int w = static_cast<int>(std::lround(width_for(static_cast<float>(h))));
    Image img = resize_area(source_, w, h);
    sharpen(img, 0.6f);  // the text stays readable at a few dozen pixels
    texture_ = new ImTextureData();
    texture_->Create(ImTextureFormat_RGBA32, img.width, img.height);
    std::memcpy(texture_->GetPixels(), img.rgba.data(), img.rgba.size());
    ImGui::RegisterUserTexture(texture_);
    texture_height_ = h;
  }
  const ImVec2 size(static_cast<float>(texture_->Width), static_cast<float>(texture_->Height));
  ImGui::GetWindowDrawList()->AddImage(texture_->GetTexRef(), pos, ImVec2(pos.x + size.x, pos.y + size.y));
}

}  // namespace ulana::ui
