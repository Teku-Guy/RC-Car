/**
 * Dashboard UI — racing HUD with arc throttle gauge and center-fill steering bar.
 *
 * Supports two orientations:
 *   - Portrait  240×320: vertical stack (status bar → arc → steering)
 *   - Landscape 320×240: centered vertical stack, tighter spacing
 *
 * Runtime theme switching via gTheme pointer — no UI rebuild needed.
 * Direction-aware arc coloring (forward/reverse/neutral).
 * Failsafe overlay dims gauges and shows "NO SIGNAL" banner.
 *
 * Flat design: no gradients, no shadows, crisp geometry.
 * All spacing on a 4pt grid.  Secondary labels are dim, uppercase,
 * letter-spaced — they annotate without competing with data.
 */

#include "ui_dashboard.h"
#include "ui_settings.h"
#include <math.h>
#include <stdio.h>

namespace ui::dashboard {

// ── Runtime state ────────────────────────────────────────────────────

static const ui::theme::Theme* gTheme = &ui::theme::dark();
static ui::theme::Mode gMode  = ui::theme::Mode::Dark;
static bool gLandscape        = false;
static bool gConnected        = false;
static bool gFailsafe         = false;

// ── Gauge smoothing ──────────────────────────────────────────────────

static float smoothedAbsVal = 0.0f;
static constexpr float SMOOTH_ALPHA = 0.25f;
static int8_t gThrottleSign = 0;   // -1/0/+1 — cached to skip redundant color updates

// ── Widget handles ───────────────────────────────────────────────────

// Status bar
static lv_obj_t* sbarBg         = nullptr;
static lv_obj_t* connDot        = nullptr;
static lv_obj_t* lblSignal      = nullptr;
static lv_obj_t* lblLatency     = nullptr;
static lv_obj_t* lblBattery     = nullptr;
static lv_obj_t* btnGear        = nullptr;
static lv_obj_t* lblGear        = nullptr;

// Throttle arc + readout
static lv_obj_t* arcAccel       = nullptr;
static lv_obj_t* readoutBox     = nullptr;
static lv_obj_t* lblThrottleSub = nullptr;   // "THROTTLE" subtitle
static lv_obj_t* lblThrottleVal = nullptr;   // numeric value
static lv_obj_t* lblArcRev      = nullptr;   // "REV" at arc left endpoint
static lv_obj_t* lblArcFwd      = nullptr;   // "FWD" at arc right endpoint
static lv_obj_t* lblArcZero     = nullptr;   // "0" at arc bottom center

// Steering bar
static lv_obj_t* steerTrack      = nullptr;  // capsule track background
static lv_obj_t* steerFillL      = nullptr;  // floating indicator pill
static lv_obj_t* steerFillR      = nullptr;  // unused — always nullptr, kept for destroy() compat
static lv_obj_t* steerCenterLine = nullptr;  // center notch marker
static lv_obj_t* lblSteerTitle   = nullptr;  // "STEERING" section title

// Failsafe overlay
static lv_obj_t* failsafeBanner = nullptr;
static lv_obj_t* failsafeLabel  = nullptr;

// ── Cached steering geometry ─────────────────────────────────────────

static lv_coord_t steerTrackW = 0;
static lv_coord_t steerHalfW  = 0;
static constexpr int STEER_BAR_H = 22;
static constexpr int INDICATOR_INSET = 3;

// ── Per-orientation arc/readout params ────────────────────────────────

static int arcSize  = 200;
static int arcThick = 16;
static int readoutW = 90;
static int readoutH = 48;

// ── Helpers ──────────────────────────────────────────────────────────

static inline int clampi(int v, int lo, int hi) {
  return (v < lo) ? lo : (v > hi) ? hi : v;
}

/** Strip all default LVGL chrome from an object. */
static void make_flat(lv_obj_t* o) {
  lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_style_border_width(o, 0, 0);
  lv_obj_set_style_pad_all(o, 0, 0);
  lv_obj_set_style_radius(o, 0, 0);
  lv_obj_set_style_shadow_width(o, 0, 0);
}

// ── Failsafe animation callback ─────────────────────────────────────

static void banner_opa_anim_cb(void* obj, int32_t val) {
  lv_obj_set_style_opa((lv_obj_t*)obj, (lv_opa_t)val, 0);
}

// ── theme_apply — re-color all widgets from gTheme ──────────────────

static void theme_apply() {
  const auto& t = *gTheme;
  lv_obj_t* scr = lv_scr_act();

  lv_obj_set_style_bg_color(scr, t.bg, 0);

  // Status bar
  if (sbarBg && !gFailsafe)
    lv_obj_set_style_bg_color(sbarBg, t.status_bar_bg, 0);
  {
    lv_color_t col = gConnected ? t.status_connected : t.status_disconnected;
    if (connDot) lv_obj_set_style_bg_color(connDot, col, 0);
  }
  if (lblSignal)  lv_obj_set_style_text_color(lblSignal,  t.text, 0);
  if (lblLatency) lv_obj_set_style_text_color(lblLatency, t.text, 0);
  if (lblBattery) lv_obj_set_style_text_color(lblBattery, t.text, 0);
  if (lblGear)    lv_obj_set_style_text_color(lblGear,    t.accent, 0);

  // Arc
  if (arcAccel)     lv_obj_set_style_arc_color(arcAccel, t.track, LV_PART_MAIN);
  if (readoutBox) {
    lv_obj_set_style_bg_color(readoutBox,     t.card, 0);
    lv_obj_set_style_border_color(readoutBox,  t.border_color, 0);
  }
  if (lblThrottleSub) lv_obj_set_style_text_color(lblThrottleSub, t.dim_text, 0);
  if (lblArcRev)      lv_obj_set_style_text_color(lblArcRev,      t.dim_text, 0);
  if (lblArcFwd)      lv_obj_set_style_text_color(lblArcFwd,      t.dim_text, 0);
  if (lblArcZero)     lv_obj_set_style_text_color(lblArcZero,     t.dim_text, 0);

  // Steering
  if (steerTrack)      lv_obj_set_style_bg_color(steerTrack,      t.track, 0);
  if (steerFillL)      lv_obj_set_style_bg_color(steerFillL,      t.steering_active, 0);
  if (steerCenterLine) lv_obj_set_style_bg_color(steerCenterLine,  t.dim_text, 0);
  if (lblSteerTitle)   lv_obj_set_style_text_color(lblSteerTitle,  t.dim_text, 0);
}

// ── Settings gear callback ───────────────────────────────────────────

static void gearBtnCb(lv_event_t* e) {
  (void)e;
  if (!ui::settings::is_visible())
    ui::settings::show();
}

// ── build_status_bar ─────────────────────────────────────────────────

static void build_status_bar(lv_obj_t* scr, int screenW) {
  const auto& t = *gTheme;
  constexpr int SBAR_H = 24;

  sbarBg = lv_obj_create(scr);
  lv_obj_set_pos(sbarBg, 0, 0);
  lv_obj_set_size(sbarBg, screenW, SBAR_H);
  make_flat(sbarBg);
  lv_obj_set_style_bg_color(sbarBg, t.status_bar_bg, 0);
  lv_obj_set_style_bg_opa(sbarBg, LV_OPA_COVER, 0);

  // Connection dot
  connDot = lv_obj_create(sbarBg);
  lv_obj_set_size(connDot, 8, 8);
  lv_obj_set_pos(connDot, 8, (SBAR_H - 8) / 2);
  lv_obj_set_style_radius(connDot, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(connDot, t.status_disconnected, 0);
  lv_obj_set_style_bg_opa(connDot, LV_OPA_COVER, 0);
  lv_obj_set_style_border_width(connDot, 0, 0);
  lv_obj_clear_flag(connDot, LV_OBJ_FLAG_SCROLLABLE);

  constexpr int LBL_Y     = (SBAR_H - 10) / 2;
  constexpr int LBL_START = 20;

  // Signal %
  lblSignal = lv_label_create(sbarBg);
  lv_label_set_text(lblSignal, "\xE2\x80\x94%");
  lv_obj_set_pos(lblSignal, LBL_START, LBL_Y);
  lv_obj_set_style_text_color(lblSignal, t.text, 0);
  lv_obj_set_style_text_font(lblSignal, &lv_font_montserrat_10, 0);

  // Latency
  lblLatency = lv_label_create(sbarBg);
  lv_label_set_text(lblLatency, "\xE2\x80\x94ms");
  lv_obj_set_pos(lblLatency, LBL_START + 36, LBL_Y);
  lv_obj_set_style_text_color(lblLatency, t.text, 0);
  lv_obj_set_style_text_font(lblLatency, &lv_font_montserrat_10, 0);

  // Battery voltage
  lblBattery = lv_label_create(sbarBg);
  lv_label_set_text(lblBattery, "\xE2\x80\x94V");
  lv_obj_set_pos(lblBattery, screenW - 76, LBL_Y);
  lv_obj_set_style_text_color(lblBattery, t.text, 0);
  lv_obj_set_style_text_font(lblBattery, &lv_font_montserrat_10, 0);

  // Gear icon (opens settings)
  btnGear = lv_btn_create(sbarBg);
  lv_obj_set_size(btnGear, 40, SBAR_H);
  lv_obj_align(btnGear, LV_ALIGN_RIGHT_MID, 0, 0);
  lv_obj_set_style_bg_opa(btnGear, LV_OPA_TRANSP, 0);
  lv_obj_set_style_bg_opa(btnGear, LV_OPA_20, LV_STATE_PRESSED);
  lv_obj_set_style_shadow_width(btnGear, 0, 0);
  lv_obj_set_style_border_width(btnGear, 0, 0);
  lv_obj_set_style_pad_all(btnGear, 0, 0);
  lv_obj_set_style_radius(btnGear, 0, 0);
  lv_obj_add_event_cb(btnGear, gearBtnCb, LV_EVENT_SHORT_CLICKED, nullptr);

  lblGear = lv_label_create(btnGear);
  lv_label_set_text(lblGear, LV_SYMBOL_SETTINGS);
  lv_obj_center(lblGear);
  lv_obj_set_style_text_color(lblGear, t.accent, 0);
  lv_obj_set_style_text_font(lblGear, &lv_font_montserrat_12, 0);

  // 1px divider below status bar
  lv_obj_t* divider = lv_obj_create(scr);
  lv_obj_set_pos(divider, 0, SBAR_H);
  lv_obj_set_size(divider, screenW, 1);
  make_flat(divider);
  lv_obj_set_style_bg_color(divider, t.border_color, 0);
  lv_obj_set_style_bg_opa(divider, LV_OPA_40, 0);
}

// ── build_throttle_arc ───────────────────────────────────────────────
// Creates arc gauge, centered readout box, and REV/0/FWD endpoint labels.
// Label positions are computed from arc geometry using trig so they
// sit just outside the arc track at the correct angles.

static void build_throttle_arc(lv_obj_t* scr, int arcCx, int arcCy) {
  const auto& t = *gTheme;

  // Arc widget
  arcAccel = lv_arc_create(scr);
  lv_obj_set_size(arcAccel, arcSize, arcSize);
  lv_obj_set_pos(arcAccel, arcCx - arcSize / 2, arcCy - arcSize / 2);
  lv_arc_set_rotation(arcAccel, 150);
  lv_arc_set_bg_angles(arcAccel, 0, 240);
  lv_arc_set_range(arcAccel, 0, 1000);
  lv_arc_set_value(arcAccel, 0);
  lv_obj_remove_style(arcAccel, NULL, LV_PART_KNOB);
  lv_obj_clear_flag(arcAccel, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_style_bg_opa(arcAccel, LV_OPA_TRANSP, 0);

  // Track (background arc)
  lv_obj_set_style_arc_color(arcAccel, t.track, LV_PART_MAIN);
  lv_obj_set_style_arc_width(arcAccel, arcThick, LV_PART_MAIN);
  lv_obj_set_style_arc_opa(arcAccel, LV_OPA_COVER, LV_PART_MAIN);
  lv_obj_set_style_arc_rounded(arcAccel, true, LV_PART_MAIN);

  // Indicator (filled arc)
  lv_obj_set_style_arc_color(arcAccel, t.accent, LV_PART_INDICATOR);
  lv_obj_set_style_arc_width(arcAccel, arcThick, LV_PART_INDICATOR);
  lv_obj_set_style_arc_opa(arcAccel, LV_OPA_COVER, LV_PART_INDICATOR);
  lv_obj_set_style_arc_rounded(arcAccel, true, LV_PART_INDICATOR);

  // Readout box centered inside the arc — subtle border, rounded pill shape
  readoutBox = lv_obj_create(scr);
  lv_obj_set_size(readoutBox, readoutW, readoutH);
  lv_obj_set_pos(readoutBox, arcCx - readoutW / 2, arcCy - readoutH / 2);
  lv_obj_clear_flag(readoutBox, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_style_bg_color(readoutBox, t.card, 0);
  lv_obj_set_style_bg_opa(readoutBox, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(readoutBox, 10, 0);
  lv_obj_set_style_border_width(readoutBox, 1, 0);
  lv_obj_set_style_border_color(readoutBox, t.border_color, 0);
  lv_obj_set_style_border_opa(readoutBox, LV_OPA_40, 0);
  lv_obj_set_style_shadow_width(readoutBox, 0, 0);
  lv_obj_set_style_pad_all(readoutBox, 0, 0);

  // "THROTTLE" subtitle — uppercase, letter-spaced, subdued
  lblThrottleSub = lv_label_create(readoutBox);
  lv_label_set_text(lblThrottleSub, "THROTTLE");
  lv_obj_align(lblThrottleSub, LV_ALIGN_TOP_MID, 0, 5);
  lv_obj_set_style_text_color(lblThrottleSub, t.dim_text, 0);
  lv_obj_set_style_text_font(lblThrottleSub, &lv_font_montserrat_10, 0);
  lv_obj_set_style_text_letter_space(lblThrottleSub, 2, 0);

  // Numeric value — large, accent-colored, vertically centered
  lblThrottleVal = lv_label_create(readoutBox);
  lv_label_set_text(lblThrottleVal, "0");
  lv_obj_align(lblThrottleVal, LV_ALIGN_CENTER, 0, 5);
  lv_obj_set_style_text_color(lblThrottleVal, t.accent, 0);
  lv_obj_set_style_text_font(lblThrottleVal, &lv_font_montserrat_22, 0);

  // Endpoint labels positioned using trig.
  // Arc sweep: 240° starting at 150° LVGL rotation (0° = 3 o'clock).
  // LVGL angles are CW from 3 o'clock.  To get screen coords we convert
  // to "screen radians" where 0° = right, CW positive, y-down:
  //   screen_x = arcCx + cos(angle) * R
  //   screen_y = arcCy + sin(angle) * R
  //
  // Endpoint angles (LVGL CW):
  //   Start (REV) : 150°
  //   End   (FWD) : 150+240 = 390° = 30°
  //   Gap mid (0) : midpoint of open gap (30°→150° CW) = 90° (straight down)
  constexpr float DEG2RAD = 3.14159265f / 180.0f;
  int labelR = arcSize / 2 + 6;   // just outside the arc track

  // Approximate label pixel widths at montserrat_10 + letter-spacing
  constexpr int CHAR_H = 10;
  constexpr int REV_W  = 20;   // "REV" with 1px letter-spacing
  constexpr int ZERO_W = 6;    // "0"

  // REV label — at start angle (150° LVGL CW = lower-left of arc)
  {
    float ang = 150.0f * DEG2RAD;
    int px = arcCx + (int)(cosf(ang) * (float)labelR);
    int py = arcCy + (int)(sinf(ang) * (float)labelR);
    // Anchor: right-center of label against the arc edge
    lblArcRev = lv_label_create(scr);
    lv_label_set_text(lblArcRev, "REV");
    lv_obj_set_style_text_color(lblArcRev, t.dim_text, 0);
    lv_obj_set_style_text_font(lblArcRev, &lv_font_montserrat_10, 0);
    lv_obj_set_style_text_letter_space(lblArcRev, 1, 0);
    lv_obj_set_pos(lblArcRev, px - REV_W - 2, py - CHAR_H / 2);
  }

  // FWD label — at end angle (30° LVGL CW = lower-right of arc)
  {
    float ang = 30.0f * DEG2RAD;
    int px = arcCx + (int)(cosf(ang) * (float)labelR);
    int py = arcCy + (int)(sinf(ang) * (float)labelR);
    // Anchor: left-center of label against the arc edge
    lblArcFwd = lv_label_create(scr);
    lv_label_set_text(lblArcFwd, "FWD");
    lv_obj_set_style_text_color(lblArcFwd, t.dim_text, 0);
    lv_obj_set_style_text_font(lblArcFwd, &lv_font_montserrat_10, 0);
    lv_obj_set_style_text_letter_space(lblArcFwd, 1, 0);
    lv_obj_set_pos(lblArcFwd, px + 2, py - CHAR_H / 2);
  }

  // 0 label — at midpoint of gap (90° CW from 3 o'clock = straight down).
  // Hidden in landscape where steering bar occupies this space.
  {
    float ang = 90.0f * DEG2RAD;
    int px = arcCx + (int)(cosf(ang) * (float)labelR);
    int py = arcCy + (int)(sinf(ang) * (float)labelR);
    lblArcZero = lv_label_create(scr);
    lv_label_set_text(lblArcZero, "0");
    lv_obj_set_style_text_color(lblArcZero, t.dim_text, 0);
    lv_obj_set_style_text_font(lblArcZero, &lv_font_montserrat_10, 0);
    lv_obj_set_pos(lblArcZero, px - ZERO_W / 2, py + 2);
    if (gLandscape) lv_obj_add_flag(lblArcZero, LV_OBJ_FLAG_HIDDEN);
  }
}

// ── build_steering_bar ───────────────────────────────────────────────
// Apple-style steering indicator.  A slim capsule track with a floating
// indicator pill that slides left/right from center.  The indicator pill
// grows in width and opacity as the steering angle increases, giving a
// direct, glanceable sense of direction and magnitude.  A subtle center
// notch marks the neutral point.  No text labels inside the bar — the
// position IS the information.

static void build_steering_bar(lv_obj_t* scr, int x, int y, int barW) {
  const auto& t = *gTheme;

  // "STEERING" section title — centered, uppercase, letter-spaced, subdued
  lblSteerTitle = lv_label_create(scr);
  lv_label_set_text(lblSteerTitle, "STEERING");
  lv_obj_set_pos(lblSteerTitle, x, y - 14);
  lv_obj_set_size(lblSteerTitle, barW, LV_SIZE_CONTENT);
  lv_obj_set_style_text_align(lblSteerTitle, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_style_text_color(lblSteerTitle, t.dim_text, 0);
  lv_obj_set_style_text_font(lblSteerTitle, &lv_font_montserrat_10, 0);
  lv_obj_set_style_text_letter_space(lblSteerTitle, 2, 0);

  // Slim capsule track — thinner than before for a lighter feel
  steerTrack = lv_obj_create(scr);
  lv_obj_set_pos(steerTrack, x, y);
  lv_obj_set_size(steerTrack, barW, STEER_BAR_H);
  lv_obj_clear_flag(steerTrack, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_style_bg_color(steerTrack, t.track, 0);
  lv_obj_set_style_bg_opa(steerTrack, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(steerTrack, STEER_BAR_H / 2, 0);
  lv_obj_set_style_border_width(steerTrack, 0, 0);
  lv_obj_set_style_shadow_width(steerTrack, 0, 0);
  lv_obj_set_style_pad_all(steerTrack, 0, 0);

  // Resolve geometry
  lv_obj_update_layout(scr);
  steerTrackW = lv_obj_get_width(steerTrack);
  steerHalfW  = steerTrackW / 2;

  // Floating indicator pill — sits at center when neutral, slides L/R
  int indicH = STEER_BAR_H - 2 * INDICATOR_INSET;
  steerFillL = lv_obj_create(steerTrack);
  lv_obj_set_size(steerFillL, indicH, indicH);   // start as small circle at center
  make_flat(steerFillL);
  lv_obj_set_style_bg_color(steerFillL, t.steering_active, 0);
  lv_obj_set_style_bg_opa(steerFillL, LV_OPA_70, 0);
  lv_obj_set_style_radius(steerFillL, indicH / 2, 0);
  lv_obj_set_pos(steerFillL, steerHalfW - indicH / 2, INDICATOR_INSET);

  // Center notch — subtle 2px tick at neutral point
  steerCenterLine = lv_obj_create(steerTrack);
  lv_obj_set_size(steerCenterLine, 2, STEER_BAR_H - 8);
  lv_obj_set_pos(steerCenterLine, steerHalfW - 1, 4);
  lv_obj_clear_flag(steerCenterLine, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_style_bg_color(steerCenterLine, t.dim_text, 0);
  lv_obj_set_style_bg_opa(steerCenterLine, LV_OPA_40, 0);
  lv_obj_set_style_radius(steerCenterLine, 1, 0);
  lv_obj_set_style_border_width(steerCenterLine, 0, 0);
  lv_obj_set_style_pad_all(steerCenterLine, 0, 0);
  lv_obj_set_style_shadow_width(steerCenterLine, 0, 0);
}

// ── Public API — init / destroy / theme ──────────────────────────────

void init_240x320(ui::theme::Mode mode) {
  gMode = mode;
  gTheme = &ui::theme::get(mode);
  gLandscape = false;

  arcSize   = 190;
  arcThick  = 16;
  readoutW  = 88;
  readoutH  = 44;

  constexpr int SCREEN_W = 240;
  constexpr int SCREEN_H = 320;
  constexpr int SBAR_H   = 24;

  lv_obj_t* scr = lv_scr_act();
  lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_style_bg_color(scr, gTheme->bg, 0);
  lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);

  build_status_bar(scr, SCREEN_W);

  // Vertical centering: arc above, steering near bottom
  constexpr int STEER_PAD = 20;
  constexpr int STEER_BOT = 28;
  int steerAreaTop = SCREEN_H - STEER_BAR_H - STEER_BOT - 16;
  int arcAreaH = steerAreaTop - (SBAR_H + 1);
  int arcCx = SCREEN_W / 2;
  int arcCy = SBAR_H + 1 + arcAreaH / 2;
  build_throttle_arc(scr, arcCx, arcCy);

  int steerY = SCREEN_H - STEER_BAR_H - STEER_BOT;
  build_steering_bar(scr, STEER_PAD, steerY, SCREEN_W - 2 * STEER_PAD);
}

void init_320x240(ui::theme::Mode mode) {
  gMode = mode;
  gTheme = &ui::theme::get(mode);
  gLandscape = true;

  arcSize   = 200;
  arcThick  = 16;
  readoutW  = 90;
  readoutH  = 48;

  constexpr int SCREEN_W = 320;
  constexpr int SCREEN_H = 240;
  constexpr int SBAR_H   = 24;

  lv_obj_t* scr = lv_scr_act();
  lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_style_bg_color(scr, gTheme->bg, 0);
  lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);

  build_status_bar(scr, SCREEN_W);

  // The 240° arc (rotation 150°) has a 120° open gap at the bottom.
  // The lowest visible arc pixel is at arcCy + R*sin(30°) = arcCy + R/2.
  // The "0" label is hidden in landscape, so steering tucks directly into
  // the open gap below the arc endpoints.

  int arcR       = arcSize / 2;                // 100
  int availH     = SCREEN_H - SBAR_H - 1;     // 215
  int arcVisBot  = arcR / 2 + 8;              // arc endpoint + small clearance (58px below center)
  constexpr int STEER_GAP = 4;                 // breathing room before steering title
  int steerSection = 14 + STEER_BAR_H;           // title (14) + bar (22) = 36

  // Total visible height: from arc top edge to bottom of steering bar
  int visH       = arcR + arcVisBot + STEER_GAP + steerSection;  // 100+58+4+36 = 198
  // Center that visible block vertically in available space
  int contentTop = SBAR_H + 1 + (availH - visH) / 2;            // 25 + (215-198)/2 = 33

  int arcCx = SCREEN_W / 2;
  int arcCy = contentTop + arcR;               // center of arc = 33+100 = 133
  build_throttle_arc(scr, arcCx, arcCy);

  // Steering bar tucked into the arc's open bottom gap
  constexpr int STEER_PAD = 25;
  int steerW = SCREEN_W - 2 * STEER_PAD;
  int steerY = arcCy + arcVisBot + STEER_GAP + 14;   // 133+58+4+14 = 209, bar bottom = 209+22 = 231 ✓
  build_steering_bar(scr, STEER_PAD, steerY, steerW);
}

void destroy() {
  ui::settings::hide();
  lv_obj_clean(lv_scr_act());

  sbarBg = connDot = lblSignal = lblLatency = lblBattery = nullptr;
  btnGear = lblGear = nullptr;
  arcAccel = readoutBox = nullptr;
  lblThrottleSub = lblThrottleVal = nullptr;
  lblArcRev = lblArcFwd = lblArcZero = nullptr;
  steerTrack = steerFillL = steerFillR = steerCenterLine = nullptr;
  lblSteerTitle = nullptr;
  failsafeBanner = failsafeLabel = nullptr;

  smoothedAbsVal = 0.0f;
  gThrottleSign = 0;
  gFailsafe = false;
  steerTrackW = steerHalfW = 0;
}

void set_theme(ui::theme::Mode mode) {
  if (mode == gMode) return;   // skip redundant recoloring
  gMode = mode;
  gTheme = &ui::theme::get(mode);
  theme_apply();
}

void set_status(const char* text) {
  (void)text;
}

// ── Throttle gauge update ────────────────────────────────────────────

void set_throttle(int16_t throttle) {
  if (gFailsafe) return;
  if (!arcAccel) return;    // not yet initialized or already destroyed

  throttle = (int16_t)clampi(throttle, -1000, 1000);
  const auto& t = *gTheme;

  // Smooth the absolute magnitude for arc animation
  float targetAbs = (float)((throttle < 0) ? -throttle : throttle);
  smoothedAbsVal += SMOOTH_ALPHA * (targetAbs - smoothedAbsVal);

  int16_t arcVal = (int16_t)(smoothedAbsVal + 0.5f);
  if (arcVal > 1000) arcVal = 1000;
  if (arcAccel) lv_arc_set_value(arcAccel, arcVal);

  // Update digital readout
  if (lblThrottleVal) {
    char buf[16];
    if (throttle > 0)
      snprintf(buf, sizeof(buf), "+%d", (int)throttle);
    else
      snprintf(buf, sizeof(buf), "%d", (int)throttle);
    lv_label_set_text(lblThrottleVal, buf);
  }

  // Direction-aware coloring — only update when sign changes
  int8_t newSign = (throttle > 0) ? 1 : (throttle < 0) ? -1 : 0;
  if (newSign != gThrottleSign) {
    gThrottleSign = newSign;
    lv_color_t col = (newSign > 0) ? t.throttle_forward
                   : (newSign < 0) ? t.throttle_reverse
                   : t.accent;
    if (arcAccel)       lv_obj_set_style_arc_color(arcAccel, col, LV_PART_INDICATOR);
    if (lblThrottleVal) lv_obj_set_style_text_color(lblThrottleVal, col, 0);
  }
}

// ── Steering bar update ──────────────────────────────────────────────
// Center-fill: the pill's inner edge anchors at center and extends
// outward in the direction of turn.  At neutral it collapses to a small
// circle sitting right on the center notch.  Opacity ramps with magnitude.

void set_steering(int16_t steering) {
  if (gFailsafe) return;
  if (!steerFillL) return;

  steering = (int16_t)clampi(steering, -1000, 1000);

  constexpr int EDGE_PAD = 3;        // margin from track pill edge
  int indicH   = STEER_BAR_H - 2 * INDICATOR_INSET;
  int indicRad = indicH / 2;

  int absSteering = (steering < 0) ? -steering : steering;

  // Usable half-width from center to track edge (minus padding)
  int maxExtent = steerHalfW - EDGE_PAD;

  // How far the pill extends from center (in px) — integer math
  int extent = absSteering * maxExtent / 1000;

  // Minimum pill width: small circle when centered
  int indicW = (extent < indicH) ? indicH : extent;

  // Position: inner edge at center, extending outward
  int indicX;
  if (steering < 0) {
    // Extends left: right edge anchored at center
    indicX = steerHalfW - indicW;
  } else if (steering > 0) {
    // Extends right: left edge anchored at center
    indicX = steerHalfW;
  } else {
    // Centered circle on the notch
    indicX = steerHalfW - indicH / 2;
  }

  // Clamp to track bounds
  indicX = clampi(indicX, EDGE_PAD, steerTrackW - indicW - EDGE_PAD);

  // Opacity: subtle at center → vivid at extremes (integer math)
  lv_opa_t opa = (lv_opa_t)(LV_OPA_60 + absSteering * (LV_OPA_COVER - LV_OPA_60) / 1000);

  lv_obj_set_size(steerFillL, indicW, indicH);
  lv_obj_set_pos(steerFillL, indicX, INDICATOR_INSET);
  lv_obj_set_style_bg_opa(steerFillL, opa, 0);
  lv_obj_set_style_radius(steerFillL, indicRad, 0);

  // Bring indicator in front of center notch when steering is active
  if (steering != 0)
    lv_obj_move_foreground(steerFillL);
  else
    lv_obj_move_foreground(steerCenterLine);
}

// ── Status bar updaters ──────────────────────────────────────────────

void set_connection(bool connected) {
  gConnected = connected;
  const auto& t = *gTheme;
  lv_color_t col = connected ? t.status_connected : t.status_disconnected;
  if (connDot) lv_obj_set_style_bg_color(connDot, col, 0);
}

void set_signal(int8_t percent) {
  if (!lblSignal) return;
  char buf[8];
  if (percent < 0)
    snprintf(buf, sizeof(buf), "\xE2\x80\x94%%");
  else
    snprintf(buf, sizeof(buf), "%d%%", clampi(percent, 0, 100));
  lv_label_set_text(lblSignal, buf);
}

void set_latency(int16_t ms) {
  if (!lblLatency) return;
  const auto& t = *gTheme;
  char buf[10];
  if (ms < 0) {
    snprintf(buf, sizeof(buf), "\xE2\x80\x94ms");
    lv_obj_set_style_text_color(lblLatency, t.text, 0);
  } else {
    snprintf(buf, sizeof(buf), "%dms", clampi(ms, 0, 999));
    if (ms < 50)
      lv_obj_set_style_text_color(lblLatency, t.status_connected, 0);
    else if (ms < 100)
      lv_obj_set_style_text_color(lblLatency, t.status_warning, 0);
    else
      lv_obj_set_style_text_color(lblLatency, t.status_disconnected, 0);
  }
  lv_label_set_text(lblLatency, buf);
}

void set_battery(float voltage) {
  if (!lblBattery) return;
  const auto& t = *gTheme;
  char buf[8];
  if (voltage < 0.0f) {
    snprintf(buf, sizeof(buf), "\xE2\x80\x94V");
    lv_obj_set_style_text_color(lblBattery, t.text, 0);
  } else {
    snprintf(buf, sizeof(buf), "%.1fV", (double)voltage);
    if (voltage > 7.4f)
      lv_obj_set_style_text_color(lblBattery, t.status_connected, 0);
    else if (voltage > 6.8f)
      lv_obj_set_style_text_color(lblBattery, t.status_warning, 0);
    else
      lv_obj_set_style_text_color(lblBattery, t.status_disconnected, 0);
  }
  lv_label_set_text(lblBattery, buf);
}

// ── Failsafe state ───────────────────────────────────────────────────

void set_failsafe(bool active) {
  gFailsafe = active;
  const auto& t = *gTheme;

  if (active) {
    // Tint status bar red
    if (sbarBg) lv_obj_set_style_bg_color(sbarBg, lv_color_hex(0x3A0000), 0);

    // Dim all gauges and labels
    if (arcAccel)        lv_obj_set_style_opa(arcAccel, LV_OPA_30, 0);
    if (steerTrack)      lv_obj_set_style_opa(steerTrack, LV_OPA_30, 0);
    if (steerCenterLine) lv_obj_set_style_opa(steerCenterLine, LV_OPA_10, 0);
    if (readoutBox)      lv_obj_set_style_opa(readoutBox, LV_OPA_30, 0);
    if (lblSteerTitle)   lv_obj_set_style_text_opa(lblSteerTitle, LV_OPA_30, 0);
    if (lblArcRev)       lv_obj_set_style_text_opa(lblArcRev, LV_OPA_20, 0);
    if (lblArcFwd)       lv_obj_set_style_text_opa(lblArcFwd, LV_OPA_20, 0);
    if (lblArcZero)      lv_obj_set_style_text_opa(lblArcZero, LV_OPA_20, 0);

    // Replace value with "LOCKED" in smaller red font
    if (lblThrottleVal) {
      lv_label_set_text(lblThrottleVal, "LOCKED");
      lv_obj_set_style_text_font(lblThrottleVal, &lv_font_montserrat_14, 0);
      lv_obj_set_style_text_color(lblThrottleVal, t.status_disconnected, 0);
    }

    // Zero the arc
    if (arcAccel) lv_arc_set_value(arcAccel, 0);
    smoothedAbsVal = 0.0f;

    // "NO SIGNAL" warning banner with fade-in
    if (!failsafeBanner) {
      failsafeBanner = lv_obj_create(lv_scr_act());
      lv_obj_set_size(failsafeBanner, gLandscape ? 260 : 200, 40);
      lv_obj_align(failsafeBanner, LV_ALIGN_CENTER, 0, 0);
      lv_obj_set_style_bg_color(failsafeBanner, lv_color_hex(0x8B0000), 0);
      lv_obj_set_style_bg_opa(failsafeBanner, LV_OPA_90, 0);
      lv_obj_set_style_radius(failsafeBanner, 12, 0);
      lv_obj_set_style_border_width(failsafeBanner, 0, 0);
      lv_obj_set_style_shadow_width(failsafeBanner, 0, 0);
      lv_obj_set_style_pad_all(failsafeBanner, 0, 0);
      lv_obj_clear_flag(failsafeBanner, LV_OBJ_FLAG_SCROLLABLE);

      failsafeLabel = lv_label_create(failsafeBanner);
      lv_label_set_text(failsafeLabel, "NO SIGNAL");
      lv_obj_set_style_text_color(failsafeLabel, lv_color_hex(0xFFFFFF), 0);
      lv_obj_set_style_text_font(failsafeLabel, &lv_font_montserrat_16, 0);
      lv_obj_align(failsafeLabel, LV_ALIGN_CENTER, 0, 0);
    }

    // Cancel any in-flight banner animation before starting a new one
    lv_anim_delete(failsafeBanner, banner_opa_anim_cb);

    // Fade in (transparent → opaque over 200ms)
    lv_obj_set_style_opa(failsafeBanner, LV_OPA_TRANSP, 0);
    lv_obj_clear_flag(failsafeBanner, LV_OBJ_FLAG_HIDDEN);

    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, failsafeBanner);
    lv_anim_set_exec_cb(&a, banner_opa_anim_cb);
    lv_anim_set_values(&a, LV_OPA_TRANSP, LV_OPA_COVER);
    lv_anim_set_duration(&a, 200);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_start(&a);

  } else {
    // Restore status bar
    if (sbarBg) lv_obj_set_style_bg_color(sbarBg, t.status_bar_bg, 0);

    // Restore full opacity on gauges and labels
    if (arcAccel)        lv_obj_set_style_opa(arcAccel, LV_OPA_COVER, 0);
    if (steerTrack)      lv_obj_set_style_opa(steerTrack, LV_OPA_COVER, 0);
    if (steerCenterLine) lv_obj_set_style_opa(steerCenterLine, LV_OPA_40, 0);
    if (readoutBox)      lv_obj_set_style_opa(readoutBox, LV_OPA_COVER, 0);
    if (lblSteerTitle)   lv_obj_set_style_text_opa(lblSteerTitle, LV_OPA_COVER, 0);
    if (lblArcRev)       lv_obj_set_style_text_opa(lblArcRev, LV_OPA_COVER, 0);
    if (lblArcFwd)       lv_obj_set_style_text_opa(lblArcFwd, LV_OPA_COVER, 0);
    if (lblArcZero)      lv_obj_set_style_text_opa(lblArcZero, LV_OPA_COVER, 0);

    // Restore throttle value font
    if (lblThrottleVal)
      lv_obj_set_style_text_font(lblThrottleVal, &lv_font_montserrat_22, 0);

    // Hide warning banner
    if (failsafeBanner)
      lv_obj_add_flag(failsafeBanner, LV_OBJ_FLAG_HIDDEN);
  }
}

} // namespace ui::dashboard
