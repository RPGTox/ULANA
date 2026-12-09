// Fonts: Noto Sans from <root>/fonts, loaded into the current ImGui
// context's atlas. ImGui 1.92+ dynamic fonts bake glyphs on demand: no glyph ranges, and
// scaling is a size change. OS-free (ImGui opens the file with UTF-8 paths).
#pragma once

#include <filesystem>

struct ImFont;

namespace ulana::ui {

struct Fonts {
  ImFont* regular = nullptr;
  ImFont* bold = nullptr;
};

// Loads into ImGui::GetIO().Fonts of the current context. Falls back to ImGui's default font
// (ASCII only) when the files are missing; returns false in that case.
bool load_fonts(const std::filesystem::path& fonts_dir, Fonts& out);

}  // namespace ulana::ui
