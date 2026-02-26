#pragma once
#include <lvgl.h>
#include "ui_theme.h"

namespace ui::settings {

/// Orientation choices for the rotation toggle.
enum class Orientation : uint8_t { Portrait = 0, Landscape = 1 };

/// Callback fired when the user toggles theme.
using ThemeChangedCb       = void (*)(ui::theme::Mode mode);
/// Callback fired when the user toggles orientation.
using OrientationChangedCb = void (*)(Orientation orient);

/// Register callbacks (call once in setup, before show).
void set_on_theme_changed(ThemeChangedCb cb);
void set_on_orientation_changed(OrientationChangedCb cb);

/// Show the settings modal overlay on the active screen.
void show();

/// Hide and destroy the modal.
void hide();

/// Returns true if the modal is currently visible.
bool is_visible();

} // namespace ui::settings
