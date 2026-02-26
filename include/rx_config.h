/**
 * RC Car — Receiver (RX) hardware configuration.
 *
 * Pin assignments, PWM parameters, and motor tuning constants for the
 * car-side ESP32 driving an L298N dual H-bridge.
 *
 * Motor A = steering (front axle left/right)
 * Motor B = drive    (rear axle forward/reverse)
 *
 * All logic lives in src/rx/main.cpp — this file is constants only.
 */

#pragma once
#include "rc_protocol.h"

// =====================
// Status LED
// =====================
static constexpr uint8_t LED_PIN = 2;

// =====================
// L298N motor driver pins
// =====================

// Motor A — STEERING
static constexpr uint8_t MOTOR_STEER_IN1 = 27;   // direction pin 1
static constexpr uint8_t MOTOR_STEER_IN2 = 26;   // direction pin 2
static constexpr uint8_t MOTOR_STEER_EN  = 25;   // PWM enable

// Motor B — DRIVE (rear axle)
static constexpr uint8_t MOTOR_DRIVE_IN1 = 33;   // direction pin 1
static constexpr uint8_t MOTOR_DRIVE_IN2 = 32;   // direction pin 2
static constexpr uint8_t MOTOR_DRIVE_EN  = 14;   // PWM enable

// =====================
// PWM configuration
// =====================
static constexpr uint32_t PWM_FREQ = 20000;   // 20 kHz — above audible range
static constexpr uint8_t  PWM_RES  = 8;       // 8-bit resolution (0..255)

// =====================
// Motor tuning
// =====================

/// Deadzone: inputs below this magnitude are snapped to zero so the car
/// sits still when the joystick is near center.  Values are in the
/// -1000..+1000 control range.
static constexpr int16_t DEADZONE_THROTTLE = 80;
static constexpr int16_t DEADZONE_STEER    = 120;   // steering usually needs more

/// Minimum start duty: the smallest PWM value that reliably overcomes
/// static friction in the drive motor.  Any non-zero command below this
/// threshold is bumped up so the motor actually starts spinning.
static constexpr uint8_t MIN_START_DRIVE = 70;

/// Fixed steering duty cycle (0..255).  Steering motor always runs at
/// this power — joystick only selects direction (left/right).
static constexpr uint8_t STEER_FIXED_DUTY = 255;   // 100%

// =====================
// Timing
// =====================

/// How long the LED stays solid before we consider the link "connected".
/// Used purely for the status LED — failsafe uses FAILSAFE_MS from
/// rc_protocol.h (much shorter).
static constexpr uint32_t CONNECTED_TIMEOUT_MS    = 2000;

/// LED blink interval when disconnected (ms).
static constexpr uint32_t BLINK_INTERVAL_MS        = 300;

/// Heartbeat send interval (ms).  RX sends HeartbeatPacket to TX at this
/// rate so the TX knows the car is alive.  2 Hz is plenty for the TX's
/// 1-second HEARTBEAT_TIMEOUT_MS.
static constexpr uint32_t HEARTBEAT_INTERVAL_MS    = 500;

/// Serial debug print rate (ms).  10 Hz is enough to watch values change
/// without flooding the console.
static constexpr uint32_t DEBUG_PRINT_INTERVAL_MS  = 100;
