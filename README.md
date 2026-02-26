# RC-Car
ESP32 RC car system using ESP-NOW for low-latency wireless control. Three-board architecture: TX (joystick controller), RX (car with L298N motor driver), and CYD telemetry display. Features bidirectional heartbeat, FreeRTOS motor watchdog failsafe, long-range PHY mode, expo curves, EMA smoothing, and LEDC PWM with v2/v3 compatibility.
