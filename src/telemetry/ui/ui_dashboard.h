#pragma once
#include <lvgl.h>
#include <stdint.h>
#include "ui_theme.h"

namespace ui::dashboard {

// ── Layout init / teardown ──────────────────────────────────────────

/// Build the portrait 240x320 dashboard.  Call once after LVGL display init.
void init_240x320(ui::theme::Mode mode = ui::theme::Mode::Dark);

/// Build the landscape 320x240 dashboard.  Call once after rotation.
void init_320x240(ui::theme::Mode mode = ui::theme::Mode::Dark);

/// Destroy all dashboard widgets (call before re-init after rotation).
void destroy();

// ── Gauge updates ───────────────────────────────────────────────────

/// Update throttle gauge.  Range: -1000 (full reverse) to +1000 (full forward).
void set_throttle(int16_t throttle);

/// Update steering bar.   Range: -1000 (full left) to +1000 (full right).
void set_steering(int16_t steering);

// ── Theme ───────────────────────────────────────────────────────────

/// Switch theme and re-color all widgets without rebuilding UI.
void set_theme(ui::theme::Mode mode);

// ── Status bar ──────────────────────────────────────────────────────

/// Update connection indicator (green dot vs red dot).
void set_connection(bool connected);

/// Update signal strength display.  percent 0..100, or -1 for unknown.
void set_signal(int8_t percent);

/// Update latency display (color-coded).  ms 0..999, or -1 for unknown.
void set_latency(int16_t ms);

/// Update battery voltage display (color-coded).  Negative = unknown.
void set_battery(float voltage);

// ── Failsafe ────────────────────────────────────────────────────────

/// Enter or exit failsafe (disconnected) visual state.
void set_failsafe(bool active);

/// @deprecated  No-op, kept for API compat.
void set_status(const char* text);

} // namespace ui::dashboard
