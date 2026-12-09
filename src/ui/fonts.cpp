#include "ui/fonts.hpp"

#include <imgui.h>

#include "core/text.hpp"

namespace ulana::ui {

bool load_fonts(const std::filesystem::path& fonts_dir, Fonts& out) {
  ImGuiIO& io = ImGui::GetIO();
  const std::string regular = to_utf8(fonts_dir / "NotoSans-Regular.ttf");
  const std::string bold = to_utf8(fonts_dir / "NotoSans-Bold.ttf");
  ImFontConfig cfg;
  cfg.OversampleH = 2;
  out.regular = io.Fonts->AddFontFromFileTTF(regular.c_str(), 18.0f, &cfg);
  if (!out.regular) {
    out.regular = io.Fonts->AddFontDefault();
    out.bold = out.regular;
    return false;
  }
  out.bold = io.Fonts->AddFontFromFileTTF(bold.c_str(), 18.0f, &cfg);
  if (!out.bold) out.bold = out.regular;
  return true;
}

}  // namespace ulana::ui
