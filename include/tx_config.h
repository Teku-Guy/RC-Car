/**
 * RC Car — Transmitter (TX) configuration.
 *
 * Pin assignments, joystick calibration, and timing constants for the
 * hand-held controller.  All logic lives in src/tx/main.cpp.
 */

#pragma once
#include "rc_protocol.h"

/* ── Status LED ──────────────────────────────────────────────────── */

static constexpr uint8_t LED_PIN = 2;

/* ── Joystick ADC pins ───────────────────────────────────────────── */

static constexpr uint8_t JOY_THROTTLE_PIN = 32;   // Y-axis
static constexpr uint8_t JOY_STEERING_PIN = 33;   // X-axis

/* ── Joystick calibration ────────────────────────────────────────
 *
 * Read raw ADC with the stick at rest / full deflection, then update:
 *   CENTER = rest position,  LO = full negative,  HI = full positive
 *   DZ     = raw ADC counts around center treated as zero
 */

static constexpr int16_t JOY_THROTTLE_CENTER = 1860;
static constexpr int16_t JOY_THROTTLE_LO     = 0;
static constexpr int16_t JOY_THROTTLE_HI     = 4095;
static constexpr int16_t JOY_THROTTLE_DZ     = 87;

static constexpr int16_t JOY_STEERING_CENTER = 1860;
static constexpr int16_t JOY_STEERING_LO     = 0;
static constexpr int16_t JOY_STEERING_HI     = 4095;
static constexpr int16_t JOY_STEERING_DZ     = 70;

/* ── Expo curve ──────────────────────────────────────────────────
 *
 * Controls the response curve of the joystick.  Applied after the
 * linear -1000..+1000 mapping.
 *
 *   0.0 = fully linear (no expo)
 *   0.3 = mild  — gentle near center, normal at extremes
 *   0.5 = moderate — noticeable soft center, punchy at full throw
 *   0.8 = aggressive — very soft center, snappy response at edges
 *
 * Formula:  out = (1-expo)*in + expo*in^3   (normalized to -1..+1)
 * This is the standard RC transmitter expo curve.
 */

static constexpr float JOY_THROTTLE_EXPO = 0.4f;
static constexpr float JOY_STEERING_EXPO = 0.4f;

/* ── Smoothing ───────────────────────────────────────────────────
 *
 * EMA (exponential moving average) filter applied after expo.
 * Eliminates frame-to-frame ADC jitter for a steady output.
 *
 *   0.0 = no smoothing (raw values, maximum jitter)
 *   0.3 = light  — fast response, slight smoothing
 *   0.5 = medium — balanced, good for driving
 *   0.8 = heavy  — very smooth but sluggish
 *
 * Formula:  output = alpha * newSample + (1-alpha) * prevOutput
 *           where alpha = 1.0 - smoothing
 */

static constexpr float JOY_SMOOTHING = 0.3f;

/* ── Transmit rate ───────────────────────────────────────────────── */

static constexpr uint32_t TX_INTERVAL_MS = 20;   // 50 Hz

/* ── RX peer MAC address ─────────────────────────────────────────── */

// Broadcast — all receivers on the same channel will hear it.
static const uint8_t RX_MAC[6] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };

/* ── UART telemetry to CYD display (Serial2 TX on D27) ───────────
 *
 * Single 4P cable carries data + power to CYD via its UART connector:
 *   TX ESP32 D27   ───>  CYD UART pin 1  IO3 (RXD0)  ← data
 *   TX ESP32 3.3V  ───>  CYD UART pin 4  3.3V        ← power
 *   TX ESP32 GND   ───>  CYD UART pin 3  GND         ← ground
 *                        CYD UART pin 2  IO1 (TXD0)  ← unused
 *
 * CYD UART Connector pinout (1.25mm 4P): RXD0/IO3, TXD0/IO1, GND, 3.3V
 *
 * CYD must NOT have USB plugged in — the CH340C chip drives GPIO 3
 * when powered via USB, blocking our telemetry signal.
 */

static constexpr uint8_t  TELEM_UART_TX_PIN = 27;
static constexpr uint32_t TELEM_UART_BAUD   = 115200;

/* ── Heartbeat / connection status ──────────────────────────────── */

/// If no HeartbeatPacket arrives from the RX within this window the TX
/// considers the link lost and blinks its LED.
static constexpr uint32_t HEARTBEAT_TIMEOUT_MS = 1000;

/// LED blink interval when the RX link is lost (ms).
static constexpr uint32_t BLINK_INTERVAL_MS = 300;

/* ── Debug ───────────────────────────────────────────────────────── */

static constexpr uint32_t DEBUG_PRINT_INTERVAL_MS = 100;   // 10 Hz
