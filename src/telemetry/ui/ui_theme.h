#pragma once
#include <lvgl.h>
#include <stdint.h>

namespace ui::theme {

enum class Mode : uint8_t { Light = 0, Dark = 1 };

// ── Flat color palette ──────────────────────────────────────────────
// No gradients, no shadows — crisp flat surfaces optimized for ILI9341.

// Light Mode palette
#define COLOR_BG_LIGHT        lv_color_hex(0xF2F2F7)
#define COLOR_SURFACE_LIGHT   lv_color_hex(0xFFFFFF)
#define COLOR_PRIMARY_LIGHT   lv_color_hex(0x007AFF)
#define COLOR_TEXT_LIGHT       lv_color_hex(0x000000)
#define COLOR_TEXT_SEC_LIGHT   lv_color_hex(0x8E8E93)
#define COLOR_SEPARATOR_LIGHT lv_color_hex(0xC6C6C8)
#define COLOR_GROUPED_LIGHT   lv_color_hex(0xF2F2F7)
#define COLOR_GREEN_LIGHT     lv_color_hex(0x34C759)
#define COLOR_RED_LIGHT       lv_color_hex(0xFF3B30)
#define COLOR_ORANGE_LIGHT    lv_color_hex(0xFF9500)
#define COLOR_TEAL_LIGHT      lv_color_hex(0x5AC8FA)
#define COLOR_PURPLE_LIGHT    lv_color_hex(0xAF52DE)
#define COLOR_TOGGLE_OFF_LIGHT lv_color_hex(0xE9E9EB)

// Dark Mode palette
#define COLOR_BG_DARK         lv_color_hex(0x000000)
#define COLOR_SURFACE_DARK    lv_color_hex(0x1C1C1E)
#define COLOR_PRIMARY_DARK    lv_color_hex(0x0A84FF)
#define COLOR_TEXT_DARK        lv_color_hex(0xFFFFFF)
#define COLOR_TEXT_SEC_DARK    lv_color_hex(0x8E8E93)
#define COLOR_SEPARATOR_DARK  lv_color_hex(0x38383A)
#define COLOR_GROUPED_DARK    lv_color_hex(0x1C1C1E)
#define COLOR_GREEN_DARK      lv_color_hex(0x30D158)
#define COLOR_RED_DARK        lv_color_hex(0xFF453A)
#define COLOR_ORANGE_DARK     lv_color_hex(0xFF9F0A)
#define COLOR_TEAL_DARK       lv_color_hex(0x64D2FF)
#define COLOR_PURPLE_DARK     lv_color_hex(0xBF5AF2)
#define COLOR_TOGGLE_OFF_DARK lv_color_hex(0x39393D)

struct Theme {
  // ── Core backgrounds ──
  lv_color_t bg;              // main screen background
  lv_color_t card;            // panel / readout box background
  lv_color_t text;            // primary text (values, titles)
  lv_color_t label;           // secondary text (section headers)
  lv_color_t inactive;        // inactive surface (close btn bg, etc.)
  lv_color_t accent;          // primary accent (default arc fill)

  // ── Status indicators ──
  lv_color_t status_connected;    // green — link OK
  lv_color_t status_disconnected; // red — link lost
  lv_color_t status_warning;      // amber — degraded

  // ── Gauge colors ──
  lv_color_t throttle_forward;    // arc fill when forward
  lv_color_t throttle_reverse;    // arc fill when reverse
  lv_color_t steering_active;     // steering bar fill

  // ── UI chrome ──
  lv_color_t border_color;        // panel borders (readout box, settings)
  lv_color_t status_bar_bg;       // status bar background
  lv_color_t track;               // track / rail background
  lv_color_t dim_text;            // dimmed labels (REV, FWD, L, R)

  // ── Modal / settings ──
  lv_color_t modal_bg;            // settings card background
  lv_color_t modal_well;          // inset container bg (toggle groups)

  // ── Toggle switch ──
  lv_color_t toggle_on;           // active toggle track color
  lv_color_t toggle_off;          // inactive toggle track color
  lv_color_t toggle_knob;         // knob color (always white)
};

// ── Theme accessors ──
const Theme& light();
const Theme& dark();
const Theme& get(Mode mode);

// ── NVS persistence (uses Arduino Preferences) ──
void    save_mode(Mode mode);
Mode    load_mode();                     // default: Dark
void    save_orientation(uint8_t orient); // 0=portrait, 1=landscape
uint8_t load_orientation();              // default: 0

} // namespace ui::theme
