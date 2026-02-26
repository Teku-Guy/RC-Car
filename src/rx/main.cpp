/**
 * RC Car — Receiver (RX) firmware.
 *
 * Runs on the car-side ESP32.  Receives ControlPacket via ESP-NOW,
 * applies deadzone and minimum-start compensation, then drives two
 * L298N motor channels:
 *
 *   Motor A (steering) — turns the front wheels left/right
 *   Motor B (drive)    — spins the rear axle forward/reverse
 *
 * Failsafe: if no packet arrives within FAILSAFE_MS both motors stop.
 * Status LED: solid = connected, blink = disconnected.
 *
 * Debug output at 10 Hz on Serial (115200 baud).
 */

#include <Arduino.h>
#include "rx_config.h"        // pins, tuning, protocol (via rc_protocol.h)
#include <esp_now.h>
#include <WiFi.h>
#include <esp_wifi.h>
#include "soc/soc.h"
#include "soc/rtc_cntl_reg.h"
#include "freertos/FreeRTOS.h"
#include "freertos/timers.h"

// =====================
// LEDC compatibility shim
// =====================
// Newer Arduino-ESP32 cores (v3+) support pin-based LEDC:
//   ledcAttach(pin, freq, res)  +  ledcWrite(pin, duty)
// Older cores (v2.x) are channel-based:
//   ledcSetup(ch, freq, res) + ledcAttachPin(pin, ch) + ledcWrite(ch, duty)
//
// This shim lets us write pin-based code that compiles on both.

#ifndef ESP_ARDUINO_VERSION_MAJOR
  #define ESP_ARDUINO_VERSION_MAJOR 2
#endif

#if ESP_ARDUINO_VERSION_MAJOR < 3
  #ifndef ledcAttach
    static int8_t _ledcPinToCh[48];

    static inline void _initLedcMapOnce() {
      static bool inited = false;
      if (!inited) {
        for (int i = 0; i < 48; i++) _ledcPinToCh[i] = -1;
        inited = true;
      }
    }

    static inline int ledcAttach(uint8_t pin, uint32_t freq, uint8_t res) {
      _initLedcMapOnce();
      static int nextCh = 0;
      int ch = nextCh++;
      ledcSetup(ch, freq, res);
      ledcAttachPin(pin, ch);
      if (pin < 48) _ledcPinToCh[pin] = ch;
      return ch;
    }

    static inline void _ledcWritePin(uint8_t pin, uint32_t duty) {
      _initLedcMapOnce();
      int ch = (pin < 48) ? _ledcPinToCh[pin] : -1;
      if (ch >= 0) ::ledcWrite(ch, duty);
    }

    #undef  ledcWrite
    #define ledcWrite(pin, duty) _ledcWritePin((pin), (duty))
  #endif
#endif

// =====================
// Module-private state
// =====================
static ControlPacket  s_lastPkt   = {};          // most recent received packet
static volatile uint32_t s_lastRxMs = 0;         // millis() of last good receive
static volatile uint32_t s_rxPktCount = 0;       // total packets received (diagnostic)
static portMUX_TYPE   s_rxMux     = portMUX_INITIALIZER_UNLOCKED;
static bool           s_pwmOk     = false;       // true if both PWM channels attached

// Heartbeat — sent back to TX so it knows we're alive
static esp_now_peer_info_t s_txPeer;             // broadcast peer for heartbeat

// Motor watchdog — FreeRTOS timer kills motors if loop() stops running.
// This catches the case where a brownout/crash hangs the CPU but the LEDC
// hardware peripheral keeps outputting the last PWM duty cycle.
static volatile uint32_t s_loopAliveMs    = 0;
static TimerHandle_t     s_motorWdtTimer  = NULL;

static void motorWatchdogCb(TimerHandle_t) {
  // If loop() hasn't run in over FAILSAFE_MS + margin, force-stop motors
  if (millis() - s_loopAliveMs > FAILSAFE_MS + 100) {
    digitalWrite(MOTOR_STEER_IN1, LOW);
    digitalWrite(MOTOR_STEER_IN2, LOW);
    digitalWrite(MOTOR_DRIVE_IN1, LOW);
    digitalWrite(MOTOR_DRIVE_IN2, LOW);
    ledcWrite(MOTOR_STEER_EN, 0);
    ledcWrite(MOTOR_DRIVE_EN, 0);
  }
}

// =====================
// Motor helpers
// =====================

/**
 * Attach PWM to both motor enable pins.
 * Sets s_pwmOk to true only if both channels succeed.
 */
static void pwmInit() {
  int chA = ledcAttach(MOTOR_STEER_EN, PWM_FREQ, PWM_RES);
  int chB = ledcAttach(MOTOR_DRIVE_EN, PWM_FREQ, PWM_RES);
  s_pwmOk = (chA >= 0 && chB >= 0);
  Serial.printf("PWM attach: chA=%d chB=%d ok=%d\n", chA, chB, s_pwmOk);
}

/**
 * Drive one L298N motor channel.
 *
 * @param in1    direction pin 1
 * @param in2    direction pin 2
 * @param enPin  PWM enable pin
 * @param cmd    duty cycle, -255..+255 (negative = reverse)
 */
static void setMotor(uint8_t in1, uint8_t in2, uint8_t enPin, int cmd) {
  cmd = constrain(cmd, -255, 255);

  if (cmd > 0) {
    digitalWrite(in1, HIGH);
    digitalWrite(in2, LOW);
    ledcWrite(enPin, cmd);
  } else if (cmd < 0) {
    digitalWrite(in1, LOW);
    digitalWrite(in2, HIGH);
    ledcWrite(enPin, -cmd);
  } else {
    digitalWrite(in1, LOW);
    digitalWrite(in2, LOW);
    ledcWrite(enPin, 0);
  }
}

// =====================
// Signal processing
// =====================

/**
 * Snap values inside the deadzone to zero.
 *
 * @param v   raw value (-1000..+1000)
 * @param dz  deadzone half-width (positive)
 * @return    0 if |v| <= dz, otherwise v unchanged
 */
static inline int16_t applyDeadzone(int16_t v, int16_t dz) {
  return (abs(v) <= dz) ? 0 : v;
}

/**
 * Scale -1000..+1000 control range to -255..+255 PWM duty.
 *
 * @param v1000  control value
 * @return       PWM duty cycle (-255..+255)
 */
static int toPWM(int16_t v1000) {
  long pwm = (long)v1000 * 255L / 1000L;
  return (int)constrain(pwm, -255, 255);
}

/**
 * Ensure any non-zero PWM meets the motor's minimum start threshold.
 * Values below minStart are bumped up so the motor actually moves.
 *
 * @param pwm       duty cycle (-255..+255)
 * @param minStart  minimum magnitude that overcomes static friction
 * @return          adjusted duty cycle
 */
static int applyMinStart(int pwm, uint8_t minStart) {
  if (pwm == 0) return 0;
  int sign = (pwm > 0) ? 1 : -1;
  int mag  = abs(pwm);
  if (mag < minStart) mag = minStart;
  return sign * mag;
}

// =====================
// ESP-NOW receive callback
// =====================

/**
 * Copy incoming data into s_lastPkt under a critical section.
 * Called from the Wi-Fi task context (ISR-safe critical section required).
 */
static inline void handleReceive(const uint8_t* data, int len) {
  if (len != (int)sizeof(ControlPacket)) return;

  portENTER_CRITICAL_ISR(&s_rxMux);
  memcpy(&s_lastPkt, data, sizeof(ControlPacket));
  s_lastRxMs = millis();
  s_rxPktCount++;
  portEXIT_CRITICAL_ISR(&s_rxMux);
}

// ESP-NOW callback signature changed in Arduino-ESP32 v3.
// These must NOT be static — esp_now_register_recv_cb() stores the
// function pointer, so the symbol needs external linkage.
#if ESP_ARDUINO_VERSION_MAJOR >= 3
void onReceive(const esp_now_recv_info_t* info,
               const uint8_t* data, int len) {
  (void)info;
  handleReceive(data, len);
}
#else
void onReceive(const uint8_t* mac,
               const uint8_t* data, int len) {
  (void)mac;
  handleReceive(data, len);
}
#endif

// =====================
// Arduino entry points
// =====================

void setup() {
  // Disable brownout detector — ESP-NOW TX spikes + motor PWM cause
  // nuisance resets on boards with marginal power supplies.
  WRITE_PERI_REG(RTC_CNTL_BROWN_OUT_REG, 0);

  Serial.begin(115200);

  // Configure motor direction pins as outputs
  pinMode(LED_PIN, OUTPUT);
  digitalWrite(LED_PIN, LOW);

  pinMode(MOTOR_STEER_IN1, OUTPUT);
  pinMode(MOTOR_STEER_IN2, OUTPUT);
  pinMode(MOTOR_DRIVE_IN1, OUTPUT);
  pinMode(MOTOR_DRIVE_IN2, OUTPUT);

  // Attach PWM to enable pins
  pwmInit();

  // Stop both motors on boot
  if (s_pwmOk) {
    setMotor(MOTOR_STEER_IN1, MOTOR_STEER_IN2, MOTOR_STEER_EN, 0);
    setMotor(MOTOR_DRIVE_IN1, MOTOR_DRIVE_IN2, MOTOR_DRIVE_EN, 0);
  }

  // Motor watchdog: independent FreeRTOS timer kills motors if loop() hangs.
  // Runs every 250ms in the timer-service task — survives loop() stalls.
  s_loopAliveMs  = millis();
  s_motorWdtTimer = xTimerCreate("mwdt", pdMS_TO_TICKS(250), pdTRUE, NULL, motorWatchdogCb);
  if (s_motorWdtTimer) xTimerStart(s_motorWdtTimer, 0);

  // -------- ESP-NOW init --------
  WiFi.mode(WIFI_STA);
  WiFi.disconnect(true, true);

  // Lock channel via WiFi.begin() — sets sta.channel in hardware config
  // (the old promiscuous trick doesn't work on this Arduino-ESP32 version)
  WiFi.begin("", "", ESPNOW_CHANNEL, NULL, false);
  delay(100);

  // Lower TX power: 34 = 8.5 dBm (default is 78 = 19.5 dBm).
  // Halves radio peak current (~120mA vs ~300mA), reducing voltage sag
  // when motors are drawing from the same supply.  8.5 dBm is plenty for
  // the few meters between TX and RX in a typical RC car setup.
  esp_wifi_set_max_tx_power(34);

  // Connection stability: disable Wi-Fi power save (prevents the radio from
  // sleeping between beacons — eliminates 50-100ms periodic deaf windows
  // that cause dropped packets when the car is moving).
  esp_wifi_set_ps(WIFI_PS_NONE);

  // Enable ESP-NOW long-range mode (uses 802.11 LR PHY with coding gain).
  // Trades throughput for ~2x range and better noise immunity.  Our packets
  // are tiny (7-byte control, 3-byte heartbeat) so throughput doesn't matter.
  esp_wifi_set_protocol(WIFI_IF_STA, WIFI_PROTOCOL_11B | WIFI_PROTOCOL_11G
                                   | WIFI_PROTOCOL_11N | WIFI_PROTOCOL_LR);

  if (esp_now_init() != ESP_OK) {
    Serial.println("ESP-NOW init failed");
    while (true) delay(100);   // halt — nothing else to do
  }

  esp_now_register_recv_cb(onReceive);
  s_lastRxMs = millis();

  // Add broadcast peer so we can send heartbeats back to TX
  memset(&s_txPeer, 0, sizeof(s_txPeer));
  memset(s_txPeer.peer_addr, 0xFF, 6);   // broadcast
  s_txPeer.channel = 0;                  // use interface channel
  s_txPeer.encrypt = false;
  esp_now_add_peer(&s_txPeer);

  // Boot diagnostics
  Serial.printf("RX MAC: %s\n", WiFi.macAddress().c_str());
  uint8_t priCh = 0;
  wifi_second_chan_t secCh;
  esp_wifi_get_channel(&priCh, &secCh);
  Serial.printf("Wi-Fi channel: %d (wanted %d)\n", priCh, ESPNOW_CHANNEL);
  Serial.println("RX ready. Waiting for TX...");
  Serial.println("TIP: Add 100uF cap across 3.3V/GND near ESP32 for stability");
}

void loop() {
  s_loopAliveMs = millis();   // feed motor watchdog — proves loop() is alive

  // -------- Read latest packet (thread-safe copy) --------
  // Must come first — both LED and failsafe use rxTime from this snapshot.
  ControlPacket pkt;
  uint32_t      rxTime;
  uint32_t      pktCount;

  portENTER_CRITICAL(&s_rxMux);
  pkt      = s_lastPkt;
  rxTime   = s_lastRxMs;
  pktCount = s_rxPktCount;
  portEXIT_CRITICAL(&s_rxMux);

  uint32_t now = millis();

  // -------- Status LED --------
  // connected (2s timeout) = cosmetic LED indicator, generous so LED stays solid
  // linkOk   (200ms timeout) = safety-critical failsafe, kills motors fast
  static uint32_t lastBlink = 0;
  static bool     ledState  = false;
  bool connected = (now - rxTime) < CONNECTED_TIMEOUT_MS;

  if (connected) {
    digitalWrite(LED_PIN, HIGH);
  } else if (now - lastBlink >= BLINK_INTERVAL_MS) {
    lastBlink = now;
    ledState  = !ledState;
    digitalWrite(LED_PIN, ledState);
  }

  // -------- Failsafe: zero outputs on link loss --------
  bool linkOk = (now - rxTime) <= FAILSAFE_MS;

  int16_t throttle = linkOk ? pkt.throttle : 0;
  int16_t steering = linkOk ? pkt.steering : 0;

  // -------- Signal processing --------
  throttle = applyDeadzone(throttle, DEADZONE_THROTTLE);
  steering = applyDeadzone(steering, DEADZONE_STEER);

  int drivePWM = toPWM(throttle);
  drivePWM = applyMinStart(drivePWM, MIN_START_DRIVE);

  // Steering: fixed 50% duty, joystick only picks direction (left/right).
  // Deadzone already applied above, so steering==0 means stick is centered.
  int steerPWM = 0;
  if (steering > 0)       steerPWM =  STEER_FIXED_DUTY;   // right
  else if (steering < 0)  steerPWM = -STEER_FIXED_DUTY;   // left

  // -------- Motor output --------
  // Car-style: steering motor only turns wheels, drive motor only drives
  if (s_pwmOk) {
    setMotor(MOTOR_STEER_IN1, MOTOR_STEER_IN2, MOTOR_STEER_EN, steerPWM);
    setMotor(MOTOR_DRIVE_IN1, MOTOR_DRIVE_IN2, MOTOR_DRIVE_EN, drivePWM);
  }

  // -------- Heartbeat back to TX (2 Hz) --------
  // Only send when we're actually receiving control packets so the TX
  // can tell the difference between "RX is alive" and "RX is gone".
  static uint32_t lastHbSend = 0;
  if (linkOk && now - lastHbSend >= HEARTBEAT_INTERVAL_MS) {
    lastHbSend = now;
    HeartbeatPacket hb = { pkt.seq, 0 };
    static const uint8_t bcast[6] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
    esp_now_send(bcast, (const uint8_t *)&hb, sizeof(hb));
  }

  // -------- Debug output (10 Hz) --------
  static uint32_t lastPrint = 0;
  if (now - lastPrint > DEBUG_PRINT_INTERVAL_MS) {
    lastPrint = now;
    Serial.printf("RX | link=%d pkts=%u seq=%u th=%d st=%d -> steerPWM=%d drivePWM=%d\n",
                  linkOk, pktCount, pkt.seq, throttle, steering, steerPWM, drivePWM);
  }

  yield();   // feed watchdog, no wasted delay
}
