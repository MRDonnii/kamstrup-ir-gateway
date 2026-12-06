# Changelog

## 1.3.0-beta.1 (2026-12-06)

- **Decoded Multical 21 alarm flags (register `99`):** Active meter alarms (`DRY`, `REVERSE`, `LEAK`, `BURST`) are decoded in plain text in the web UI (with a prominent warning banner when tripped) and published to MQTT (`<prefix>/reading/alarms` and `<prefix>/reading/leak_burst`) as well as `/kamst-ir/api/read` (`active_alarms`). Register `113` (`infoevent`) is clarified as the lifetime info-event counter.
- **24-hour & 7-day water consumption chart:** Built-in interactive bar chart in the web UI persisted in flash across reboots and OTA updates.
- **Monthly temperature min/max & meter date:** Added monthly min/max water and ambient meter temperatures (registers `293`, `294`, `300`, `301`) and meter date (`1003`) while staying within 2 KMP optical frames per readout to preserve meter battery life.
- **Prebuilt standalone release image:** Added `kamstrup-ir-standalone.yaml` so prebuilt `.factory.bin` / `.ota.bin` binaries can be flashed and configured purely through the setup WiFi AP and web UI without compiling locally.

## 1.2.0 (2026-12-06)

- Full runtime configuration in the web UI persisted in flash: MQTT broker/auth/prefix, optional Home Assistant MQTT discovery, WiFi SSID/password, static IP with automatic 5-minute DHCP fallback, custom NTP server, readout interval, `.ota.bin` firmware upload, and factory reset.
- Persistent login sessions (up to 4 devices remembered for 30 days across restarts) with brute-force lockout.
- Drop-in read-only JSON endpoint at `/kamst-ir/api/read` and paced MQTT outbox.

## 1.1.0 (2026-12-06)

- Responsive light/dark web UI with password change, monotonic/glitch protection on cumulative meter counters, and drop-in `<prefix>/reading/<key>` MQTT topics.

## 1.0.0 (2026-12-06)

- Initial ESPHome ESP-IDF `kmp_gateway` custom component with automatic optical IR TX/RX pin discovery and KMP CRC-16 protocol implementation for Kamstrup Multical 21.
