// ULANA's UI colours: dark grey surfaces with dark purple accents, matching the
// logo. Used by the settings window and the overlay's widgets.
#pragma once

struct ImGuiStyle;

namespace ulana::ui {

// Sets the colours and the shapes (roundings) of `style`; sizes are scaled afterwards by the caller.
void apply_theme(ImGuiStyle& style);

}  // namespace ulana::ui
