/**
 * RC Car — Shared protocol definitions for TX, RX, and Telemetry.
 *
 * This header is the single source of truth for the over-the-air packet
 * format and ESP-NOW transport parameters.  Every module that sends or
 * receives control data must include this file so the struct layout stays
 * in sync automatically.
 */

#pragma once
#include <stdint.h>

// =====================
// ESP-NOW transport
// =====================

/// Wi-Fi channel used by all ESP-NOW peers (must match on TX, RX, telemetry).
static constexpr uint8_t ESPNOW_CHANNEL = 1;

/// Loss-of-signal timeout (ms).  If the RX receives no packet within this
/// window the failsafe engages and zeros all motor outputs.
static constexpr uint32_t FAILSAFE_MS = 200;

// =====================
// Control packet
// =====================

/**
 * ControlPacket — sent from TX to RX (and optionally to telemetry) via
 * ESP-NOW broadcast.  Packed to guarantee identical layout on all boards.
 *
 * Field ranges:
 *   seq       0..65535   rolling sequence number (wraps)
 *   throttle  -1000..+1000   negative = reverse, positive = forward
 *   steering  -1000..+1000   negative = left,    positive = right
 *   flags     bit field       reserved for future use (headlights, horn, etc.)
 */
typedef struct __attribute__((packed)) {
  uint16_t seq;
  int16_t  throttle;
  int16_t  steering;
  uint8_t  flags;
} ControlPacket;

// =====================
// UART telemetry framing
// =====================

/// Magic bytes prepended to every wired-UART telemetry frame ('R','C').
/// The receiver scans for this two-byte marker to find packet boundaries.
static const uint8_t TELEM_MAGIC[2] = { 0x52, 0x43 };   // ASCII "RC"

// =====================
// Heartbeat packet
// =====================

/**
 * HeartbeatPacket — sent from RX back to TX so the transmitter knows the
 * car is alive and receiving.  Kept tiny to minimise airtime.
 *
 * The RX echoes back the last sequence number it received so the TX can
 * also detect dropped packets in the future.
 */
typedef struct __attribute__((packed)) {
  uint16_t echoSeq;       // last ControlPacket.seq the RX saw
  uint8_t  flags;         // reserved (battery level, error codes, etc.)
} HeartbeatPacket;
