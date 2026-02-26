/**
 * RC Car — Transmitter (TX)
 *
 * Reads a dual-axis analog joystick, maps ADC values to -1000..+1000,
 * and sends a ControlPacket at 50 Hz via:
 *   1. ESP-NOW broadcast to the car's RX board
 *   2. Wired UART (Serial2 on D27) to the CYD telemetry display
 *
 * Status LED: solid = RX heartbeat OK, blink = RX heartbeat lost.
 */

#include <Arduino.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include "soc/soc.h"
#include "soc/rtc_cntl_reg.h"
#include "tx_config.h"

/* ── State ───────────────────────────────────────────────────────── */

static uint16_t            s_seq    = 0;
static volatile bool       s_sendOk = false;
static esp_now_peer_info_t s_peer;

// EMA filter state — smoothed output values (as float for precision)
static float s_smoothThrottle = 0.0f;
static float s_smoothSteering = 0.0f;

// UART wire-send verification counters
static uint32_t s_wireBytesSent = 0;   // total bytes written to Serial2
static uint32_t s_wireFramesSent = 0;  // total 9-byte frames sent

// Heartbeat from RX — tracks whether the car is actually receiving
static volatile uint32_t s_lastHbMs   = 0;   // millis() of last HeartbeatPacket
static volatile uint16_t s_hbEchoSeq  = 0;   // last seq echoed by RX
static volatile uint32_t s_hbCount    = 0;   // total heartbeats received

/* ── ESP-NOW callbacks ───────────────────────────────────────────── */

static void onSendDone(const uint8_t *, esp_now_send_status_t status)
{
    s_sendOk = (status == ESP_NOW_SEND_SUCCESS);
}

/**
 * Handle incoming HeartbeatPacket from RX.
 * Updates s_lastHbMs so the LED logic knows the car is alive.
 */
static inline void handleHeartbeat(const uint8_t *data, int len)
{
    if (len != (int)sizeof(HeartbeatPacket)) return;
    HeartbeatPacket hb;
    memcpy(&hb, data, sizeof(hb));
    s_lastHbMs  = millis();
    s_hbEchoSeq = hb.echoSeq;
    s_hbCount++;
}

// ESP-NOW receive callback — signature changed in Arduino-ESP32 v3.
#ifndef ESP_ARDUINO_VERSION_MAJOR
  #define ESP_ARDUINO_VERSION_MAJOR 2
#endif

#if ESP_ARDUINO_VERSION_MAJOR >= 3
void onTxReceive(const esp_now_recv_info_t *info,
                 const uint8_t *data, int len)
{
    (void)info;
    handleHeartbeat(data, len);
}
#else
void onTxReceive(const uint8_t *mac,
                 const uint8_t *data, int len)
{
    (void)mac;
    handleHeartbeat(data, len);
}
#endif

/* ── Joystick ────────────────────────────────────────────────────── */

/**
 * Apply RC-style expo curve: out = (1-expo)*in + expo*in^3
 * Keeps -1000..+1000 range, softens response near center.
 */
static int16_t applyExpo(int16_t val, float expo)
{
    if (expo <= 0.0f) return val;
    float x = val / 1000.0f;                          // normalize to -1..+1
    float y = (1.0f - expo) * x + expo * x * x * x;   // expo blend
    return (int16_t)constrain((long)(y * 1000.0f), -1000, 1000);
}

/**
 * Read one axis with deadzone, map to -1000..+1000, apply expo.
 */
static int16_t readAxis(uint8_t pin, int16_t center,
                        int16_t lo, int16_t hi, int16_t dz, float expo)
{
    int raw = analogRead(pin);
    if (abs(raw - center) <= dz) return 0;

    long mapped = (raw < center)
        ? map((long)raw, (long)lo, (long)center, -1000L, 0L)
        : map((long)raw, (long)center, (long)hi, 0L, 1000L);

    int16_t linear = (int16_t)constrain(mapped, -1000, 1000);
    return applyExpo(linear, expo);
}

/** EMA low-pass filter: smooths out ADC jitter between frames. */
static float smooth(float prev, float input, float factor)
{
    float alpha = 1.0f - factor;
    return alpha * input + factor * prev;
}

/* ── Setup ───────────────────────────────────────────────────────── */

void setup()
{
    // Disable brownout detector — ESP-NOW TX spikes cause nuisance resets
    // on boards with marginal power supplies.
    WRITE_PERI_REG(RTC_CNTL_BROWN_OUT_REG, 0);

    Serial.begin(115200);
    pinMode(LED_PIN, OUTPUT);

    // ESP-NOW
    WiFi.mode(WIFI_STA);
    WiFi.disconnect(true, true);

    // Lock channel via WiFi.begin() — sets sta.channel in hardware config
    // (the old promiscuous trick doesn't work on this Arduino-ESP32 version)
    WiFi.begin("", "", ESPNOW_CHANNEL, NULL, false);
    delay(100);

    // Lower TX power: 34 = 8.5 dBm (default 78 = 19.5 dBm).
    // Halves radio peak current draw.  Plenty of range for RC use.
    esp_wifi_set_max_tx_power(34);

    // Connection stability: disable Wi-Fi power save (prevents the radio from
    // sleeping between beacons — eliminates periodic deaf windows that cause
    // missed heartbeats from the car).
    esp_wifi_set_ps(WIFI_PS_NONE);

    // Enable ESP-NOW long-range mode (802.11 LR PHY with coding gain).
    // Both TX and RX must enable LR for the link to use it.  Trades throughput
    // for ~2x range and better noise immunity — ideal for tiny RC packets.
    esp_wifi_set_protocol(WIFI_IF_STA, WIFI_PROTOCOL_11B | WIFI_PROTOCOL_11G
                                     | WIFI_PROTOCOL_11N | WIFI_PROTOCOL_LR);

    if (esp_now_init() != ESP_OK) {
        Serial.println("ESP-NOW init failed");
        while (true) delay(100);
    }
    esp_now_register_send_cb(onSendDone);
    esp_now_register_recv_cb(onTxReceive);

    memset(&s_peer, 0, sizeof(s_peer));
    memcpy(s_peer.peer_addr, RX_MAC, 6);
    s_peer.channel = 0;               // 0 = use interface channel (already locked)
    s_peer.encrypt = false;
    esp_now_add_peer(&s_peer);

    // Wired UART to CYD telemetry display (TX-only on D27)
    Serial2.begin(TELEM_UART_BAUD, SERIAL_8N1, -1, TELEM_UART_TX_PIN);

    // Boot diagnostics
    Serial.printf("TX MAC: %s\n", WiFi.macAddress().c_str());
    uint8_t priCh = 0;
    wifi_second_chan_t secCh;
    esp_wifi_get_channel(&priCh, &secCh);
    Serial.printf("Wi-Fi channel: %d (wanted %d)\n", priCh, ESPNOW_CHANNEL);
    Serial.println("TX ready.");
}

/* ── Loop ────────────────────────────────────────────────────────── */

void loop()
{
    // Status LED: solid = RX heartbeat OK, blink = RX heartbeat lost
    static uint32_t lastBlink = 0;
    static bool     ledOn     = false;
    bool rxAlive = (millis() - s_lastHbMs) < HEARTBEAT_TIMEOUT_MS;

    if (rxAlive) {
        digitalWrite(LED_PIN, HIGH);
        ledOn = true;
    } else if (millis() - lastBlink >= BLINK_INTERVAL_MS) {
        lastBlink = millis();
        ledOn = !ledOn;
        digitalWrite(LED_PIN, ledOn);
    }

    // Send at 50 Hz
    static uint32_t lastSend = 0;
    if (millis() - lastSend >= TX_INTERVAL_MS) {
        lastSend = millis();

        int16_t rawThr = readAxis(JOY_THROTTLE_PIN, JOY_THROTTLE_CENTER,
                                   JOY_THROTTLE_LO, JOY_THROTTLE_HI,
                                   JOY_THROTTLE_DZ, JOY_THROTTLE_EXPO);
        int16_t rawStr = readAxis(JOY_STEERING_PIN, JOY_STEERING_CENTER,
                                   JOY_STEERING_LO, JOY_STEERING_HI,
                                   JOY_STEERING_DZ, JOY_STEERING_EXPO);

        // Smooth out ADC jitter
        s_smoothThrottle = smooth(s_smoothThrottle, rawThr, JOY_SMOOTHING);
        s_smoothSteering = smooth(s_smoothSteering, rawStr, JOY_SMOOTHING);

        int16_t throttle = (int16_t)s_smoothThrottle;
        int16_t steering = (int16_t)s_smoothSteering;

        ControlPacket pkt = { s_seq++, throttle, steering, 0 };

        // Wireless to car
        if (esp_now_send(RX_MAC, (const uint8_t *)&pkt, sizeof(pkt)) != ESP_OK)
            s_sendOk = false;

        // Wired to CYD display: [magic 'R''C'] [packet]
        size_t n1 = Serial2.write(TELEM_MAGIC, sizeof(TELEM_MAGIC));
        size_t n2 = Serial2.write((const uint8_t *)&pkt, sizeof(pkt));
        s_wireBytesSent += n1 + n2;
        s_wireFramesSent++;
    }

    // Debug (10 Hz) — raw ADC + smoothed output so you can calibrate LO/HI
    static uint32_t lastPrint = 0;
    if (millis() - lastPrint > DEBUG_PRINT_INTERVAL_MS) {
        lastPrint = millis();
        int rawTh = analogRead(JOY_THROTTLE_PIN);
        int rawSt = analogRead(JOY_STEERING_PIN);
        Serial.printf("raw[th=%d st=%d] out[th=%d str=%d] seq=%u  espnow=%s  rx=%s hb=%u  wire[bytes=%u frames=%u]\n",
                      rawTh, rawSt,
                      (int)s_smoothThrottle, (int)s_smoothSteering, s_seq,
                      s_sendOk ? "OK" : "FAIL",
                      rxAlive ? "ALIVE" : "LOST", s_hbCount,
                      s_wireBytesSent, s_wireFramesSent);
    }

    yield();
}
