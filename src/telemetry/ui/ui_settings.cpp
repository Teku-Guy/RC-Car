/**
 * Settings modal overlay — theme + orientation toggles.
 *
 * Opens over the dashboard, dims the background, and provides
 * pill toggle switches with slide/drag gesture support
 * and animated knob transitions (lv_anim_t).
 *
 * Flat design: no gradients, no shadows, crisp geometry.
 * Modal slides up from bottom with ease-out curve.
 * Theme change re-colors in place; orientation triggers rebuild.
 * No accent bar, no footer — toggle positions ARE the status.
 */

#include "ui_settings.h"
#include "ui_theme.h"
#include <stdio.h>

namespace ui::settings {

// ── Callbacks ─────────────────────────────────────────────────────
static ThemeChangedCb       s_themeCb  = nullptr;
static OrientationChangedCb s_orientCb = nullptr;

// ── Current state ────────────────────────────────────────────────
static ui::theme::Mode s_curMode   = ui::theme::Mode::Dark;
static uint8_t         s_curOrient = 0;  // 0=portrait, 1=landscape

// ── Widget handles ────────────────────────────────────────────────
static lv_obj_t* s_overlay       = nullptr;
static lv_obj_t* s_card          = nullptr;

// Theme toggle (pill switch)
static lv_obj_t* s_themeTrack    = nullptr;  // pill background
static lv_obj_t* s_themeKnob     = nullptr;  // sliding knob
static lv_obj_t* s_themeLblOff   = nullptr;  // "Light" label
static lv_obj_t* s_themeLblOn    = nullptr;   // "Dark" label
static lv_obj_t* s_themeSectLbl  = nullptr;  // "THEME" section label

// Orientation toggle (pill switch)
static lv_obj_t* s_orientTrack   = nullptr;
static lv_obj_t* s_orientKnob    = nullptr;
static lv_obj_t* s_orientLblOff  = nullptr;  // "Portrait"
static lv_obj_t* s_orientLblOn   = nullptr;   // "Landscape"
static lv_obj_t* s_orientSectLbl = nullptr;  // "ORIENTATION" section label

// Card chrome — no accent bar, no footer
static lv_obj_t* s_titleLbl     = nullptr;
static lv_obj_t* s_closeBtn     = nullptr;
static lv_obj_t* s_closeLbl     = nullptr;

// ── Toggle geometry constants ────────────────────────────────────
static constexpr int TOGGLE_W     = 52;     // track width
static constexpr int TOGGLE_H     = 28;     // track height
static constexpr int KNOB_SIZE    = 24;     // knob diameter
static constexpr int KNOB_PAD     = 2;      // inset from track edge
static constexpr int KNOB_TRAVEL  = TOGGLE_W - KNOB_SIZE - 2 * KNOB_PAD;
static constexpr int ANIM_DURATION = 200;   // ms for knob slide

// ── Modal animation ──────────────────────────────────────────────
static constexpr int MODAL_SLIDE_MS = 200;  // slide-up duration

// ── Forward declarations ──────────────────────────────────────────
static void overlay_click_cb(lv_event_t* e);
static void close_click_cb(lv_event_t* e);
static void theme_toggle_cb(lv_event_t* e);
static void orient_toggle_cb(lv_event_t* e);
static void knob_drag_cb(lv_event_t* e);
static void knob_release_cb(lv_event_t* e);
static void animate_knob(lv_obj_t* knob, bool toRight);
static void recolor_modal();

// ── Animation callbacks ──────────────────────────────────────────

static void knob_anim_exec(void* obj, int32_t val) {
  lv_obj_set_x((lv_obj_t*)obj, val);
}

static void card_y_anim_exec(void* obj, int32_t val) {
  lv_obj_set_y((lv_obj_t*)obj, val);
}

/** Animate a knob to its target position. */
static void animate_knob(lv_obj_t* knob, bool toRight) {
  int startX = lv_obj_get_x(knob);
  int endX   = toRight ? (KNOB_PAD + KNOB_TRAVEL) : KNOB_PAD;

  lv_anim_t a;
  lv_anim_init(&a);
  lv_anim_set_var(&a, knob);
  lv_anim_set_exec_cb(&a, knob_anim_exec);
  lv_anim_set_values(&a, startX, endX);
  lv_anim_set_duration(&a, ANIM_DURATION);
  lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
  lv_anim_start(&a);
}

/** Set knob position instantly (no animation). */
static void set_knob_pos(lv_obj_t* knob, bool toRight) {
  int x = toRight ? (KNOB_PAD + KNOB_TRAVEL) : KNOB_PAD;
  lv_obj_set_pos(knob, x, KNOB_PAD);
}

// =====================================================================
// Build a single pill-shaped toggle switch
// =====================================================================

static void build_toggle(lv_obj_t* parent, int x, int y, bool isOn,
                          lv_obj_t** trackOut, lv_obj_t** knobOut,
                          lv_event_cb_t toggleCb)
{
  const auto& t = ui::theme::get(s_curMode);

  // Track (pill background)
  lv_obj_t* track = lv_obj_create(parent);
  lv_obj_set_size(track, TOGGLE_W, TOGGLE_H);
  lv_obj_set_pos(track, x, y);
  lv_obj_set_style_radius(track, TOGGLE_H / 2, 0);
  lv_obj_set_style_bg_color(track, isOn ? t.toggle_on : t.toggle_off, 0);
  lv_obj_set_style_bg_opa(track, LV_OPA_COVER, 0);
  lv_obj_set_style_border_width(track, 0, 0);
  lv_obj_set_style_shadow_width(track, 0, 0);
  lv_obj_set_style_pad_all(track, 0, 0);
  lv_obj_clear_flag(track, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(track, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(track, toggleCb, LV_EVENT_SHORT_CLICKED, nullptr);

  // Knob (white circle)
  lv_obj_t* knob = lv_obj_create(track);
  lv_obj_set_size(knob, KNOB_SIZE, KNOB_SIZE);
  lv_obj_set_style_radius(knob, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(knob, t.toggle_knob, 0);
  lv_obj_set_style_bg_opa(knob, LV_OPA_COVER, 0);
  lv_obj_set_style_border_width(knob, 0, 0);
  lv_obj_set_style_shadow_width(knob, 0, 0);
  lv_obj_set_style_pad_all(knob, 0, 0);
  lv_obj_clear_flag(knob, LV_OBJ_FLAG_SCROLLABLE);

  // Enable drag on the knob for slide gesture
  lv_obj_add_flag(knob, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(knob, knob_drag_cb, LV_EVENT_PRESSING, track);
  lv_obj_add_event_cb(knob, knob_release_cb, LV_EVENT_RELEASED, track);

  // Set initial knob position
  set_knob_pos(knob, isOn);

  *trackOut = track;
  *knobOut  = knob;
}

// =====================================================================
// Public API
// =====================================================================

void set_on_theme_changed(ThemeChangedCb cb)       { s_themeCb  = cb; }
void set_on_orientation_changed(OrientationChangedCb cb) { s_orientCb = cb; }

bool is_visible() { return s_overlay != nullptr; }

void hide() {
  if (s_overlay) {
    lv_obj_del(s_overlay);
    s_overlay = s_card = nullptr;
    s_themeTrack = s_themeKnob = nullptr;
    s_themeLblOff = s_themeLblOn = s_themeSectLbl = nullptr;
    s_orientTrack = s_orientKnob = nullptr;
    s_orientLblOff = s_orientLblOn = s_orientSectLbl = nullptr;
    s_titleLbl = s_closeBtn = s_closeLbl = nullptr;
  }
}

void show() {
  if (s_overlay) return;  // already open

  s_curMode   = ui::theme::load_mode();
  s_curOrient = ui::theme::load_orientation();
  const auto& t = ui::theme::get(s_curMode);
  bool isDark = (s_curMode == ui::theme::Mode::Dark);

  lv_obj_t* scr = lv_scr_act();
  int scrW = (int)lv_obj_get_width(scr);
  int scrH = (int)lv_obj_get_height(scr);

  // ── Dimmed overlay ──────────────────────────────────────────────
  s_overlay = lv_obj_create(scr);
  lv_obj_set_size(s_overlay, scrW, scrH);
  lv_obj_set_pos(s_overlay, 0, 0);
  lv_obj_set_style_bg_color(s_overlay, lv_color_hex(0x000000), 0);
  lv_obj_set_style_bg_opa(s_overlay, LV_OPA_50, 0);
  lv_obj_set_style_border_width(s_overlay, 0, 0);
  lv_obj_set_style_radius(s_overlay, 0, 0);
  lv_obj_set_style_pad_all(s_overlay, 0, 0);
  lv_obj_set_style_shadow_width(s_overlay, 0, 0);
  lv_obj_clear_flag(s_overlay, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(s_overlay, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(s_overlay, overlay_click_cb, LV_EVENT_SHORT_CLICKED, nullptr);

  // ── Modal card — no accent bar, no footer ──────────────────────
  int cardW = (scrW < 280) ? scrW - 20 : 260;
  int cardH = 160;   // shorter: no accent bar, no footer

  s_card = lv_obj_create(s_overlay);
  lv_obj_set_size(s_card, cardW, cardH);
  lv_obj_set_style_bg_color(s_card, t.modal_bg, 0);
  lv_obj_set_style_bg_opa(s_card, LV_OPA_COVER, 0);
  lv_obj_set_style_border_color(s_card, t.border_color, 0);
  lv_obj_set_style_border_width(s_card, 1, 0);
  lv_obj_set_style_radius(s_card, 16, 0);
  lv_obj_set_style_shadow_width(s_card, 0, 0);
  lv_obj_set_style_pad_all(s_card, 0, 0);
  lv_obj_clear_flag(s_card, LV_OBJ_FLAG_SCROLLABLE);

  // Slide-up animation: start from below center, animate to center
  int centerY = (scrH - cardH) / 2;
  int startY  = centerY + 60;   // 60px below final position
  lv_obj_set_pos(s_card, (scrW - cardW) / 2, startY);

  lv_anim_t slideAnim;
  lv_anim_init(&slideAnim);
  lv_anim_set_var(&slideAnim, s_card);
  lv_anim_set_exec_cb(&slideAnim, card_y_anim_exec);
  lv_anim_set_values(&slideAnim, startY, centerY);
  lv_anim_set_duration(&slideAnim, MODAL_SLIDE_MS);
  lv_anim_set_path_cb(&slideAnim, lv_anim_path_ease_out);
  lv_anim_start(&slideAnim);

  // Title — shorter: "Settings"
  s_titleLbl = lv_label_create(s_card);
  lv_label_set_text(s_titleLbl, "Settings");
  lv_obj_set_style_text_font(s_titleLbl, &lv_font_montserrat_14, 0);
  lv_obj_set_style_text_color(s_titleLbl, t.text, 0);
  lv_obj_align(s_titleLbl, LV_ALIGN_TOP_MID, 0, 12);

  // Close button — ethereal: reduced opacity bg + icon
  s_closeBtn = lv_obj_create(s_card);
  lv_obj_set_size(s_closeBtn, 28, 28);
  lv_obj_set_pos(s_closeBtn, cardW - 36, 8);
  lv_obj_set_style_bg_color(s_closeBtn, t.inactive, 0);
  lv_obj_set_style_bg_opa(s_closeBtn, LV_OPA_60, 0);   // subtle
  lv_obj_set_style_radius(s_closeBtn, 14, 0);
  lv_obj_set_style_border_width(s_closeBtn, 0, 0);
  lv_obj_set_style_shadow_width(s_closeBtn, 0, 0);
  lv_obj_set_style_pad_all(s_closeBtn, 0, 0);
  lv_obj_clear_flag(s_closeBtn, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(s_closeBtn, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(s_closeBtn, close_click_cb, LV_EVENT_SHORT_CLICKED, nullptr);

  s_closeLbl = lv_label_create(s_closeBtn);
  lv_label_set_text(s_closeLbl, LV_SYMBOL_CLOSE);
  lv_obj_set_style_text_color(s_closeLbl, t.text, 0);
  lv_obj_set_style_text_opa(s_closeLbl, LV_OPA_80, 0);  // slightly dimmed
  lv_obj_set_style_text_font(s_closeLbl, &lv_font_montserrat_12, 0);
  lv_obj_align(s_closeLbl, LV_ALIGN_CENTER, 0, 0);

  // ── THEME section ──────────────────────────────────────────────
  constexpr int SEC_X = 16;

  s_themeSectLbl = lv_label_create(s_card);
  lv_label_set_text(s_themeSectLbl, "THEME");
  lv_obj_set_pos(s_themeSectLbl, SEC_X, 36);
  lv_obj_set_style_text_font(s_themeSectLbl, &lv_font_montserrat_10, 0);
  lv_obj_set_style_text_color(s_themeSectLbl, t.label, 0);

  // Row: "Light" [toggle] "Dark"
  int rowY = 52;
  int toggleX = SEC_X + 50;

  s_themeLblOff = lv_label_create(s_card);
  lv_label_set_text(s_themeLblOff, "Light");
  lv_obj_set_pos(s_themeLblOff, SEC_X, rowY + 6);
  lv_obj_set_style_text_font(s_themeLblOff, &lv_font_montserrat_12, 0);
  lv_obj_set_style_text_color(s_themeLblOff, isDark ? t.dim_text : t.text, 0);

  build_toggle(s_card, toggleX, rowY, isDark,
               &s_themeTrack, &s_themeKnob, theme_toggle_cb);

  s_themeLblOn = lv_label_create(s_card);
  lv_label_set_text(s_themeLblOn, "Dark");
  lv_obj_set_pos(s_themeLblOn, toggleX + TOGGLE_W + 8, rowY + 6);
  lv_obj_set_style_text_font(s_themeLblOn, &lv_font_montserrat_12, 0);
  lv_obj_set_style_text_color(s_themeLblOn, isDark ? t.text : t.dim_text, 0);

  // ── ORIENTATION section ────────────────────────────────────────
  s_orientSectLbl = lv_label_create(s_card);
  lv_label_set_text(s_orientSectLbl, "ORIENTATION");
  lv_obj_set_pos(s_orientSectLbl, SEC_X, 88);
  lv_obj_set_style_text_font(s_orientSectLbl, &lv_font_montserrat_10, 0);
  lv_obj_set_style_text_color(s_orientSectLbl, t.label, 0);

  int oRowY = 104;
  bool isLand = (s_curOrient == 1);

  s_orientLblOff = lv_label_create(s_card);
  lv_label_set_text(s_orientLblOff, "Portrait");  // spelled out
  lv_obj_set_pos(s_orientLblOff, SEC_X, oRowY + 6);
  lv_obj_set_style_text_font(s_orientLblOff, &lv_font_montserrat_12, 0);
  lv_obj_set_style_text_color(s_orientLblOff, isLand ? t.dim_text : t.text, 0);

  // Toggle pushed right to accommodate "Portrait" text width
  int oToggleX = SEC_X + 68;
  build_toggle(s_card, oToggleX, oRowY, isLand,
               &s_orientTrack, &s_orientKnob, orient_toggle_cb);

  s_orientLblOn = lv_label_create(s_card);
  lv_label_set_text(s_orientLblOn, "Landscape");  // spelled out
  lv_obj_set_pos(s_orientLblOn, oToggleX + TOGGLE_W + 8, oRowY + 6);
  lv_obj_set_style_text_font(s_orientLblOn, &lv_font_montserrat_12, 0);
  lv_obj_set_style_text_color(s_orientLblOn, isLand ? t.text : t.dim_text, 0);
}

// =====================================================================
// recolor_modal — re-theme all modal widgets in place
// =====================================================================

static void recolor_modal() {
  if (!s_card) return;
  const auto& t = ui::theme::get(s_curMode);
  bool isDark = (s_curMode == ui::theme::Mode::Dark);
  bool isLand = (s_curOrient == 1);

  // Card
  lv_obj_set_style_bg_color(s_card, t.modal_bg, 0);
  lv_obj_set_style_border_color(s_card, t.border_color, 0);

  // Title
  if (s_titleLbl) lv_obj_set_style_text_color(s_titleLbl, t.text, 0);

  // Close button
  if (s_closeBtn) lv_obj_set_style_bg_color(s_closeBtn, t.inactive, 0);
  if (s_closeLbl) lv_obj_set_style_text_color(s_closeLbl, t.text, 0);

  // Theme toggle
  if (s_themeTrack)
    lv_obj_set_style_bg_color(s_themeTrack, isDark ? t.toggle_on : t.toggle_off, 0);
  if (s_themeKnob)
    lv_obj_set_style_bg_color(s_themeKnob, t.toggle_knob, 0);
  if (s_themeLblOff)
    lv_obj_set_style_text_color(s_themeLblOff, isDark ? t.dim_text : t.text, 0);
  if (s_themeLblOn)
    lv_obj_set_style_text_color(s_themeLblOn, isDark ? t.text : t.dim_text, 0);
  if (s_themeSectLbl)
    lv_obj_set_style_text_color(s_themeSectLbl, t.label, 0);

  // Orientation toggle
  if (s_orientTrack)
    lv_obj_set_style_bg_color(s_orientTrack, isLand ? t.toggle_on : t.toggle_off, 0);
  if (s_orientKnob)
    lv_obj_set_style_bg_color(s_orientKnob, t.toggle_knob, 0);
  if (s_orientLblOff)
    lv_obj_set_style_text_color(s_orientLblOff, isLand ? t.dim_text : t.text, 0);
  if (s_orientLblOn)
    lv_obj_set_style_text_color(s_orientLblOn, isLand ? t.text : t.dim_text, 0);
  if (s_orientSectLbl)
    lv_obj_set_style_text_color(s_orientSectLbl, t.label, 0);
}

// =====================================================================
// Internal callbacks
// =====================================================================

static void overlay_click_cb(lv_event_t* e) {
  lv_obj_t* target = (lv_obj_t*)lv_event_get_target(e);
  if (target == s_overlay) hide();
}

static void close_click_cb(lv_event_t*) {
  hide();
}

/** Theme toggle: tap track to switch Dark <-> Light. */
static void theme_toggle_cb(lv_event_t*) {
  bool wasDark = (s_curMode == ui::theme::Mode::Dark);
  bool nowDark = !wasDark;

  s_curMode = nowDark ? ui::theme::Mode::Dark : ui::theme::Mode::Light;
  ui::theme::save_mode(s_curMode);

  // Animate knob to new position
  if (s_themeKnob) animate_knob(s_themeKnob, nowDark);

  // Fire dashboard callback (re-themes dashboard underneath)
  if (s_themeCb) s_themeCb(s_curMode);

  // Re-color modal itself to match new theme
  recolor_modal();
}

/** Orientation toggle: tap track to switch Portrait <-> Landscape. */
static void orient_toggle_cb(lv_event_t*) {
  bool wasLand = (s_curOrient == 1);
  bool nowLand = !wasLand;

  s_curOrient = nowLand ? 1 : 0;
  ui::theme::save_orientation(s_curOrient);

  // Orientation change requires full UI rebuild — hide modal first.
  hide();

  if (s_orientCb)
    s_orientCb(nowLand ? Orientation::Landscape : Orientation::Portrait);
}

/**
 * Knob drag handler — slide the knob horizontally within the track.
 */
static void knob_drag_cb(lv_event_t* e) {
  lv_obj_t* knob = (lv_obj_t*)lv_event_get_target(e);
  lv_indev_t* indev = lv_indev_active();
  if (!indev) return;

  lv_point_t vect;
  lv_indev_get_vect(indev, &vect);

  int curX = lv_obj_get_x(knob);
  int newX = curX + vect.x;

  // Clamp within track bounds
  if (newX < KNOB_PAD) newX = KNOB_PAD;
  if (newX > KNOB_PAD + KNOB_TRAVEL) newX = KNOB_PAD + KNOB_TRAVEL;

  lv_obj_set_x(knob, newX);
}

/**
 * Knob release handler — snap to nearest side and fire toggle action.
 */
static void knob_release_cb(lv_event_t* e) {
  lv_obj_t* knob = (lv_obj_t*)lv_event_get_target(e);
  int curX = lv_obj_get_x(knob);
  int midpoint = KNOB_PAD + KNOB_TRAVEL / 2;
  bool snappedRight = (curX >= midpoint);

  // Determine which toggle this is and whether state changed
  if (knob == s_themeKnob) {
    bool wasDark = (s_curMode == ui::theme::Mode::Dark);
    if (snappedRight != wasDark) {
      // State changed via drag — trigger toggle
      s_curMode = snappedRight ? ui::theme::Mode::Dark : ui::theme::Mode::Light;
      ui::theme::save_mode(s_curMode);
      if (s_themeCb) s_themeCb(s_curMode);
      recolor_modal();
    }
    // Snap knob to final position (animate from wherever it was released)
    animate_knob(knob, snappedRight);

  } else if (knob == s_orientKnob) {
    bool wasLand = (s_curOrient == 1);
    if (snappedRight != wasLand) {
      // State changed via drag
      s_curOrient = snappedRight ? 1 : 0;
      ui::theme::save_orientation(s_curOrient);
      hide();
      if (s_orientCb)
        s_orientCb(snappedRight ? Orientation::Landscape : Orientation::Portrait);
      return;  // modal destroyed, don't touch anything
    }
    // No state change, snap back
    animate_knob(knob, snappedRight);
  }
}

} // namespace ui::settings
