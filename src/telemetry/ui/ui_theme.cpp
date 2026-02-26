#include "ui_theme.h"
#include <Preferences.h>

namespace ui::theme {

// ── NVS constants ──────────────────────────────────────────────────
static constexpr const char* NVS_NS       = "rc_telem";
static constexpr const char* KEY_THEME    = "theme";
static constexpr const char* KEY_ORIENT   = "orient";

// ── Dark theme ──────────────────────────────────────────────────────
static const Theme THEME_DARK = {
  // Core backgrounds
  .bg                  = COLOR_BG_DARK,
  .card                = COLOR_SURFACE_DARK,
  .text                = COLOR_TEXT_DARK,
  .label               = COLOR_TEXT_SEC_DARK,
  .inactive            = lv_color_hex(0x2C2C2E),
  .accent              = COLOR_TEAL_DARK,

  // Status indicators
  .status_connected    = COLOR_GREEN_DARK,
  .status_disconnected = COLOR_RED_DARK,
  .status_warning      = COLOR_ORANGE_DARK,

  // Gauge colors
  .throttle_forward    = COLOR_TEAL_DARK,
  .throttle_reverse    = COLOR_ORANGE_DARK,
  .steering_active     = COLOR_PURPLE_DARK,

  // UI chrome
  .border_color        = COLOR_SEPARATOR_DARK,
  .status_bar_bg       = lv_color_hex(0x0A0A0A),
  .track               = lv_color_hex(0x2C2C2E),
  .dim_text            = lv_color_hex(0x636366),

  // Modal / settings
  .modal_bg            = COLOR_SURFACE_DARK,
  .modal_well          = lv_color_hex(0x2C2C2E),

  // Toggle switch
  .toggle_on           = COLOR_PRIMARY_DARK,
  .toggle_off          = COLOR_TOGGLE_OFF_DARK,
  .toggle_knob         = lv_color_hex(0xFFFFFF),
};

// ── Light theme — bright sunlight readable ────────────────────────
static const Theme THEME_LIGHT = {
  // Core backgrounds
  .bg                  = COLOR_BG_LIGHT,
  .card                = COLOR_SURFACE_LIGHT,
  .text                = COLOR_TEXT_LIGHT,
  .label               = COLOR_TEXT_SEC_LIGHT,
  .inactive            = lv_color_hex(0xE5E5EA),
  .accent              = COLOR_TEAL_LIGHT,

  // Status indicators
  .status_connected    = COLOR_GREEN_LIGHT,
  .status_disconnected = COLOR_RED_LIGHT,
  .status_warning      = COLOR_ORANGE_LIGHT,

  // Gauge colors
  .throttle_forward    = COLOR_PRIMARY_LIGHT,
  .throttle_reverse    = COLOR_ORANGE_LIGHT,
  .steering_active     = COLOR_PURPLE_LIGHT,

  // UI chrome
  .border_color        = COLOR_SEPARATOR_LIGHT,
  .status_bar_bg       = COLOR_BG_LIGHT,          // match screen bg for seamless bar
  .track               = lv_color_hex(0xD1D1D6),
  .dim_text            = lv_color_hex(0xAEAEB2),

  // Modal / settings
  .modal_bg            = COLOR_SURFACE_LIGHT,
  .modal_well          = COLOR_GROUPED_LIGHT,

  // Toggle switch
  .toggle_on           = COLOR_PRIMARY_LIGHT,
  .toggle_off          = COLOR_TOGGLE_OFF_LIGHT,
  .toggle_knob         = lv_color_hex(0xFFFFFF),
};

// ── Accessors ─────────────────────────────────────────────────────
const Theme& light() { return THEME_LIGHT; }
const Theme& dark()  { return THEME_DARK; }

const Theme& get(Mode mode) {
  return (mode == Mode::Dark) ? THEME_DARK : THEME_LIGHT;
}

// ── NVS persistence ───────────────────────────────────────────────

void save_mode(Mode mode) {
  Preferences prefs;
  prefs.begin(NVS_NS, false);
  prefs.putUChar(KEY_THEME, static_cast<uint8_t>(mode));
  prefs.end();
}

Mode load_mode() {
  Preferences prefs;
  prefs.begin(NVS_NS, true);
  uint8_t val = prefs.getUChar(KEY_THEME, static_cast<uint8_t>(Mode::Dark));
  prefs.end();
  return (val == 0) ? Mode::Light : Mode::Dark;
}

void save_orientation(uint8_t orient) {
  Preferences prefs;
  prefs.begin(NVS_NS, false);
  prefs.putUChar(KEY_ORIENT, orient);
  prefs.end();
}

uint8_t load_orientation() {
  Preferences prefs;
  prefs.begin(NVS_NS, true);
  uint8_t val = prefs.getUChar(KEY_ORIENT, 0);  // 0 = portrait
  prefs.end();
  return val;
}

} // namespace ui::theme
