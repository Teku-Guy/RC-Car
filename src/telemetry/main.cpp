/**
 * RC Car Telemetry Display
 *
 * Hardware: ESP32-2432S028R "Cheap Yellow Display" (CYD)
 *   - 2.8" ILI9341 TFT (240x320) on HSPI
 *   - XPT2046 resistive touch on VSPI
 *
 * Receives live joystick data from the TX controller over a one-way
 * UART link and renders throttle/steering gauges via LVGL.
 *
 * Features:
 *   - Dark / Light theme switching (NVS-persisted)
 *   - Portrait (240x320) / Landscape (320x240) rotation (NVS-persisted)
 *   - Settings modal via triple-tap
 *   - Failsafe visual overlay when TX signal is lost
 *
 * UART + power wiring (single 4P cable via CYD UART Connector):
 *   TX ESP32 D27   ───>  CYD UART Connector pin 1  IO3 (RXD0)  ← data
 *   TX ESP32 3.3V  ───>  CYD UART Connector pin 4  3.3V        ← power
 *   TX ESP32 GND   ───>  CYD UART Connector pin 3  GND         ← ground
 *                        CYD UART Connector pin 2  IO1 (TXD0)  ← unused
 *
 * CYD UART Connector pinout (1.25mm 4P): RXD0/IO3, TXD0/IO1, GND, 3.3V
 *
 * IMPORTANT: CYD must NOT be connected to USB while powered this way.
 * The CH340C USB-serial chip drives GPIO 3 when USB is plugged in,
 * blocking the external UART signal.  Powering the CYD from the TX
 * ESP32's 3.3V rail keeps the CH340 unpowered, freeing GPIO 3.
 *
 * IO3 is shared with UART0 (USB Serial RX).  We disable UART0 RX so
 * Serial2 can claim GPIO 3 for telemetry.
 */

#include <Arduino.h>
#include <SPI.h>
#include <TFT_eSPI.h>
#include <lvgl.h>
#include "ui/ui_dashboard.h"
#include "ui/ui_theme.h"
#include "ui/ui_settings.h"
#include "rc_protocol.h"

/* ── Display ─────────────────────────────────────────────────────── */

static TFT_eSPI tft;

/* ── Touch (XPT2046 on dedicated VSPI bus) ───────────────────────
 *
 * Display HSPI: MISO=12  MOSI=13  SCLK=14  CS=15  DC=2  BL=21
 * Touch   VSPI: MISO=39  MOSI=32  SCLK=25  CS=33  IRQ=36
 */

static constexpr uint8_t TOUCH_CS_PIN   = 33;
static constexpr uint8_t TOUCH_IRQ_PIN  = 36;
static constexpr uint8_t TOUCH_MOSI = 32;
static constexpr uint8_t TOUCH_MISO = 39;
static constexpr uint8_t TOUCH_CLK  = 25;

static constexpr int16_t XPT_Z_THRESHOLD = 400;

// ── Touch calibration ───────────────────────────────────────────
// The XPT2046 X/Y channels are transposed on the CYD board, so we
// swap them in xpt2046_read().  After the swap the effective ranges
// (in portrait, rotation 0) are:
//   rx (from chip Y cmd): ~430..3700   high=left, low=right (inverted)
//   ry (from chip X cmd): ~300..3560   low=top,  high=bottom
static constexpr int16_t RAW_X_MIN = 430,  RAW_X_MAX = 3700;   // high=left, low=right
static constexpr int16_t RAW_Y_MIN = 300,  RAW_Y_MAX = 3560;   // low=top, high=bottom

// Runtime state
static int16_t s_screenW = 240, s_screenH = 320;
static bool    s_landscape = false;

static SPIClass touchSPI(VSPI);
static const SPISettings TOUCH_SPI_CFG(2000000, MSBFIRST, SPI_MODE0);

/** Median-of-three: average the two closest samples, reject outlier. */
static int16_t bestTwoAvg(int16_t a, int16_t b, int16_t c)
{
    int16_t ab = abs(a - b), ac = abs(a - c), bc = abs(b - c);
    if (ab <= ac && ab <= bc) return (a + b) / 2;
    if (ac <= ab && ac <= bc) return (a + c) / 2;
    return (b + c) / 2;
}

/**
 * Send an 8-bit XPT2046 command and read back the 12-bit ADC result.
 *
 * Protocol: 8-bit command → conversion → 12 bits clocked out in next 16 bits.
 * The result is right-aligned in the 16-bit read, top 12 bits valid.
 */
static int16_t xpt_cmd(uint8_t cmd)
{
    touchSPI.transfer(cmd);
    return (int16_t)(touchSPI.transfer16(0x0000) >> 3);   // 12-bit result
}

/**
 * Read raw X/Y from the XPT2046 via VSPI.
 * Takes 3 samples each axis, uses median-of-three for noise rejection.
 * Returns false if touch pressure is below threshold.
 */
static bool xpt2046_read(int16_t *rx, int16_t *ry)
{
    touchSPI.beginTransaction(TOUCH_SPI_CFG);
    digitalWrite(TOUCH_CS_PIN, LOW);
    delayMicroseconds(5);

    // Z-axis pressure check
    int16_t z1 = xpt_cmd(0xB1);   // Z1
    int16_t z2 = xpt_cmd(0xC1);   // Z2
    int z = z1 + 4095 - z2;

    if (z < XPT_Z_THRESHOLD) {
        // Power-down the ADC and release CS
        xpt_cmd(0x90);   // X cmd with power-down bits (PD0=0)
        digitalWrite(TOUCH_CS_PIN, HIGH);
        touchSPI.endTransaction();
        return false;
    }

    // 3 samples of X (cmd 0x91 = X, no power-down, differential ref)
    int16_t x1 = xpt_cmd(0x91);
    int16_t x2 = xpt_cmd(0x91);
    int16_t x3 = xpt_cmd(0x91);

    // 3 samples of Y (cmd 0xD1 = Y, no power-down, differential ref)
    int16_t y1 = xpt_cmd(0xD1);
    int16_t y2 = xpt_cmd(0xD1);
    int16_t y3 = xpt_cmd(0xD1);

    // Power-down ADC (PD1=0, PD0=0 in 0x90)
    xpt_cmd(0x90);

    digitalWrite(TOUCH_CS_PIN, HIGH);
    touchSPI.endTransaction();

    // NOTE: On the CYD board the XPT2046 X/Y channels are physically
    // transposed relative to the ILI9341 display axes.  Swap here so
    // that 'rx' aligns with display-horizontal and 'ry' with display-vertical.
    *rx = bestTwoAvg(y1, y2, y3);   // chip Y → display X axis
    *ry = bestTwoAvg(x1, x2, x3);   // chip X → display Y axis
    return true;
}

/* ── LVGL drivers ────────────────────────────────────────────────── */

static lv_color_t     s_dispBuf[320 * 24];    // sized for landscape width
static lv_display_t  *s_disp;
static lv_indev_t    *s_indev;

static void flushCb(lv_display_t *, const lv_area_t *a, uint8_t *px)
{
    uint32_t w = a->x2 - a->x1 + 1;
    uint32_t h = a->y2 - a->y1 + 1;
    tft.startWrite();
    tft.setAddrWindow(a->x1, a->y1, w, h);
    tft.pushColors((uint16_t *)px, w * h, true);
    tft.endWrite();
    lv_display_flush_ready(s_disp);
}

// Shared touch state — written by touchCb, read by checkTripleTap.
// This prevents double SPI reads that cause bus contention and lost events.
static volatile bool s_touchIsPressed = false;

/**
 * Map raw XPT2046 values to screen coordinates.
 *
 * After the XY swap in xpt2046_read():
 *   rx: low (~430) = LEFT,  high (~3700) = RIGHT
 *   ry: low (~300) = TOP,   high (~3560) = BOTTOM
 *
 * Portrait screen (240×320): x 0=left→239=right, y 0=top→319=bottom
 *   Both axes are same direction — straightforward map.
 *
 * Landscape screen (320×240, rotation 1 = 90° CW):
 *   portrait-left → landscape-top,  portrait-right → landscape-bottom
 *   portrait-top  → landscape-right, portrait-bottom → landscape-left
 *   scrX = map(ry, RAW_Y_MIN, RAW_Y_MAX, 0, 319)   top→left(0), bottom→right(319)
 *     Wait — rotation 1 means portrait-top becomes landscape-RIGHT.
 *     So scrX = map(ry, RAW_Y_MAX, RAW_Y_MIN, 0, 319)  bottom→left, top→right
 *   scrY = map(rx, RAW_X_MIN, RAW_X_MAX, 0, 239)   left→top(0), right→bottom(239)
 */
static void touchCb(lv_indev_t *, lv_indev_data_t *d)
{
    int16_t rx, ry;
    if (xpt2046_read(&rx, &ry)) {
        int16_t scrX, scrY;

        if (s_landscape) {
            // Landscape (320×240, rotation 1 = 90° CW)
            // portrait-TOP→landscape-LEFT, portrait-BOT→landscape-RIGHT
            // portrait-LEFT→landscape-BOT, portrait-RIGHT→landscape-TOP
            // ry low=portrait-TOP=landscape-LEFT(0), ry high=portrait-BOT=landscape-RIGHT(319)
            // rx high=portrait-LEFT=landscape-BOT(239), rx low=portrait-RIGHT=landscape-TOP(0)
            scrX = constrain(map(ry, RAW_Y_MIN, RAW_Y_MAX, 0, 319), 0, 319);
            scrY = constrain(map(rx, RAW_X_MIN, RAW_X_MAX, 0, 239), 0, 239);
        } else {
            // Portrait (240×320, rotation 0) — X inverted: high raw = left
            scrX = constrain(map(rx, RAW_X_MAX, RAW_X_MIN, 0, 239), 0, 239);
            scrY = constrain(map(ry, RAW_Y_MIN, RAW_Y_MAX, 0, 319), 0, 319);
        }

        d->point.x = scrX;
        d->point.y = scrY;
        // BUG FIX: Removed debug crosshair (tft.drawLine) that bypassed LVGL
        // rendering pipeline and corrupted the display buffer on partial flushes.

        d->state = LV_INDEV_STATE_PRESSED;
        s_touchIsPressed = true;
    } else {
        d->state = LV_INDEV_STATE_RELEASED;
        s_touchIsPressed = false;
    }
}

/* ── Telemetry state ─────────────────────────────────────────────── */

static volatile int16_t g_throttle = 0;   // -1000..+1000
static volatile int16_t g_steering = 0;   // -1000..+1000

static void onNewTelemetry(int16_t throttle, int16_t steering)
{
    g_throttle = throttle;
    g_steering = steering;
}

/* ── UART receiver (Serial2 RX on GPIO 3 via UART Connector) ─────
 *
 * Frame on wire: [0x52 'R'] [0x43 'C'] [7-byte ControlPacket]
 * State machine syncs on the two-byte magic header, then reads
 * exactly sizeof(ControlPacket) body bytes.
 */

static constexpr uint8_t  TELEM_RX_PIN     = 3;    // UART connector RXD0 pin
static constexpr uint32_t TELEM_BAUD       = 115200;
static constexpr uint32_t FAILSAFE_TIMEOUT = 500;   // ms without data -> failsafe

static constexpr uint8_t MAGIC_0 = 0x52;   // 'R'
static constexpr uint8_t MAGIC_1 = 0x43;   // 'C'

enum RxState : uint8_t { WAIT_MAGIC0, WAIT_MAGIC1, READING_BODY };

static RxState  s_rxState = WAIT_MAGIC0;
static uint8_t  s_rxBuf[sizeof(ControlPacket)];
static uint8_t  s_rxIdx   = 0;
static uint32_t s_lastRxMs = 0;
static bool     s_connected = false;

// Debug counters — track UART health at a glance
static uint32_t s_dbgRxBytes = 0;
static uint32_t s_dbgRxPkts  = 0;

/** Drain Serial2 and parse any complete framed packets. */
static bool readPackets()
{
    bool got = false;

    while (Serial2.available()) {
        uint8_t b = Serial2.read();
        s_dbgRxBytes++;

        // Hex dump first 32 bytes so we can verify wire signal
        if (s_dbgRxBytes <= 32) {
            Serial.printf("[HEX] %02X ", b);
            if (s_dbgRxBytes == 16 || s_dbgRxBytes == 32)
                Serial.println();
        }

        switch (s_rxState) {
        case WAIT_MAGIC0:
            if (b == MAGIC_0) s_rxState = WAIT_MAGIC1;
            break;

        case WAIT_MAGIC1:
            if (b == MAGIC_1) {
                s_rxState = READING_BODY;
                s_rxIdx   = 0;
            } else {
                s_rxState = (b == MAGIC_0) ? WAIT_MAGIC1 : WAIT_MAGIC0;
            }
            break;

        case READING_BODY:
            s_rxBuf[s_rxIdx++] = b;
            if (s_rxIdx >= sizeof(ControlPacket)) {
                ControlPacket pkt;
                memcpy(&pkt, s_rxBuf, sizeof(pkt));
                onNewTelemetry(pkt.throttle, pkt.steering);
                s_dbgRxPkts++;
                got = true;
                s_rxState = WAIT_MAGIC0;
            }
            break;
        }
    }

    return got;
}

/** Read UART, apply failsafe if TX goes silent, update connection state. */
static void feedTelemetry()
{
    if (readPackets()) {
        s_lastRxMs = millis();
        if (!s_connected) {
            s_connected = true;
            ui::dashboard::set_connection(true);
            ui::dashboard::set_failsafe(false);
        }
    }

    if (s_lastRxMs && (millis() - s_lastRxMs > FAILSAFE_TIMEOUT)) {
        onNewTelemetry(0, 0);
        if (s_connected) {
            s_connected = false;
            ui::dashboard::set_connection(false);
            ui::dashboard::set_failsafe(true);
        }
    }
}

/* ── Triple-tap settings trigger ─────────────────────────────────── */

static constexpr uint32_t TRIPLE_TAP_WINDOW = 600;  // ms for all 3 taps
static uint8_t  s_tapCount   = 0;
static uint32_t s_firstTapMs = 0;
static bool     s_wasTouched = false;

static void checkTripleTap()
{
    // Use shared touch state from touchCb — NEVER do a second SPI read,
    // as it causes bus contention and makes LVGL miss click events.
    bool touching = s_touchIsPressed;

    // Detect rising edge (finger down)
    if (touching && !s_wasTouched) {
        uint32_t now = millis();
        if (s_tapCount == 0 || (now - s_firstTapMs > TRIPLE_TAP_WINDOW)) {
            s_tapCount   = 1;
            s_firstTapMs = now;
        } else {
            s_tapCount++;
        }
        if (s_tapCount >= 3) {
            s_tapCount = 0;
            if (!ui::settings::is_visible())
                ui::settings::show();
        }
    }
    s_wasTouched = touching;
}

/* ── Rotation ────────────────────────────────────────────────────── */

static ui::theme::Mode s_themeMode = ui::theme::Mode::Dark;

static void setCalibration(bool landscape)
{
    s_screenW = landscape ? 320 : 240;
    s_screenH = landscape ? 240 : 320;
    Serial.printf("CAL: %s  scr %dx%d\n",
                  landscape ? "LANDSCAPE" : "PORTRAIT",
                  s_screenW, s_screenH);
}

static void applyRotation(ui::settings::Orientation orient)
{
    bool landscape = (orient == ui::settings::Orientation::Landscape);
    if (landscape == s_landscape) return;
    s_landscape = landscape;

    // Tear down current UI
    ui::dashboard::destroy();

    // Hardware rotation
    tft.setRotation(landscape ? 1 : 0);

    // Update LVGL display dimensions
    lv_display_set_resolution(s_disp, landscape ? 320 : 240, landscape ? 240 : 320);

    // Touch recalibration
    setCalibration(landscape);

    // Rebuild dashboard
    if (landscape)
        ui::dashboard::init_320x240(s_themeMode);
    else
        ui::dashboard::init_240x320(s_themeMode);

    // Restore connection state
    ui::dashboard::set_connection(s_connected);
}

/* ── Boot self-test ──────────────────────────────────────────────── */

/** Sweep gauges from min to max and back to verify the display works. */
static void selfTestSweep()
{
    for (int v = -1000; v <= 1000; v += 100) {
        ui::dashboard::set_throttle(v);
        ui::dashboard::set_steering(-v);
        lv_tick_inc(20);
        lv_timer_handler();
        delay(30);
    }
    for (int v = 1000; v >= 0; v -= 100) {
        ui::dashboard::set_throttle(v);
        ui::dashboard::set_steering(-v);
        lv_tick_inc(20);
        lv_timer_handler();
        delay(30);
    }
    ui::dashboard::set_throttle(0);
    ui::dashboard::set_steering(0);
}

/* ── Arduino entry points ────────────────────────────────────────── */

void setup()
{
    // USB debug: keep TX on GPIO 1, release RX (GPIO 3) for telemetry UART
    Serial.begin(115200, SERIAL_8N1, -1, 1);

    // Load saved preferences
    s_themeMode = ui::theme::load_mode();
    uint8_t savedOrient = ui::theme::load_orientation();
    s_landscape = (savedOrient == 1);

    // Display (HSPI, pin mapping in User_Setup.h)
    tft.init();
    tft.setRotation(s_landscape ? 1 : 0);

    // Touch (dedicated VSPI bus)
    touchSPI.begin(TOUCH_CLK, TOUCH_MISO, TOUCH_MOSI, TOUCH_CS_PIN);
    pinMode(TOUCH_CS_PIN, OUTPUT);
    digitalWrite(TOUCH_CS_PIN, HIGH);
    pinMode(TOUCH_IRQ_PIN, INPUT);

    // Set touch calibration for current orientation
    setCalibration(s_landscape);

    // LVGL
    lv_init();
    s_disp = lv_display_create(s_screenW, s_screenH);
    lv_display_set_flush_cb(s_disp, flushCb);
    lv_display_set_buffers(s_disp, s_dispBuf, nullptr,
                           sizeof(s_dispBuf), LV_DISPLAY_RENDER_MODE_PARTIAL);
    s_indev = lv_indev_create();
    lv_indev_set_type(s_indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(s_indev, touchCb);

    // Dashboard UI
    if (s_landscape)
        ui::dashboard::init_320x240(s_themeMode);
    else
        ui::dashboard::init_240x320(s_themeMode);

    selfTestSweep();

    // Register settings callbacks
    ui::settings::set_on_theme_changed([](ui::theme::Mode mode) {
        s_themeMode = mode;
        ui::dashboard::set_theme(mode);
    });
    ui::settings::set_on_orientation_changed([](ui::settings::Orientation orient) {
        applyRotation(orient);
    });

    // UART RX from TX controller (one-way, RX-only on GPIO 3 via UART connector)
    Serial2.begin(TELEM_BAUD, SERIAL_8N1, TELEM_RX_PIN, -1);

    Serial.printf("RC Telemetry Display ready  [%s %s]\n",
                  (s_themeMode == ui::theme::Mode::Dark) ? "Dark" : "Light",
                  s_landscape ? "Landscape" : "Portrait");
}

void loop()
{
    // LVGL tick
    static uint32_t prevTick = millis();
    uint32_t now = millis();
    lv_tick_inc(now - prevTick);
    prevTick = now;
    lv_timer_handler();

    // Receive joystick data from TX controller
    feedTelemetry();

    // Update gauges at 20 Hz
    static uint32_t prevUi = 0;
    if (now - prevUi >= 50) {
        prevUi = now;
        ui::dashboard::set_throttle(g_throttle);
        ui::dashboard::set_steering(g_steering);
    }

    // Debug: UART link status (1 Hz)
    static uint32_t prevDbg = 0;
    if (now - prevDbg >= 1000) {
        prevDbg = now;
        Serial.printf("[UART] bytes=%lu pkts=%lu conn=%d thr=%d str=%d lastRx=%lums ago\n",
                      s_dbgRxBytes, s_dbgRxPkts, s_connected,
                      (int)g_throttle, (int)g_steering,
                      s_lastRxMs ? (now - s_lastRxMs) : 0);
    }

    // Triple-tap settings trigger (check at ~20 Hz to save CPU)
    static uint32_t prevTap = 0;
    if (now - prevTap >= 50) {
        prevTap = now;
        checkTripleTap();
    }

    yield();
}
