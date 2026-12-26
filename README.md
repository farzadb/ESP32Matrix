# ESP32Matrix

ESP32 firmware for a 16×16 WS2812B LED matrix running Tetris, Snake, Breakout, and a Pixel Art viewer.

Based on the original work by [Scott Marley](https://github.com/s-marley/ESP32Matrix) — see his [YouTube video](https://www.youtube.com/watch?v=apmOSQmeKJA) for a full walkthrough of the original project.

## Changes from the original

- **Bluetooth removed** — replaced with WiFi + WebSocket control
- **Web-based UI** — a browser controller page is served directly from the ESP32 at `http://<device-ip>/`. No app install required, works on any device
- **WiFi setup portal** — no hard-coded credentials; when it can't connect, the matrix opens its own access point for picking a network
- **OTA updates** — flash new firmware over WiFi (hostname: `esp32matrix`, password: `matrix-ota`)
- **Config page** — adjust brightness, milliamps, and voltage at `http://<device-ip>/config`, saved to NVS so settings persist across reboots
- Other small fixes

## Setup

Connect the LED matrix's data wire to GPIO 26. To use a different pin, change `LED_PIN` in `ESP32Matrix.ino` before compiling.

1. Install the required libraries via Arduino Library Manager:
   - FastLED
   - LEDMatrix
   - LEDSprites
   - LEDText
   - ESPAsyncWebServer
   - WebSocketsServer

2. Compile and upload using Arduino IDE or `arduino-cli`:
   ```bash
   arduino-cli compile --fqbn esp32:esp32:d32 ESP32Matrix.ino
   arduino-cli upload -p <PORT> --fqbn esp32:esp32:d32 ESP32Matrix.ino
   ```

3. On first boot the matrix shows an orange WiFi symbol and scrolls `JOIN WIFI: MATRIX-SETUP`. Join that network with your phone (no password). The setup page opens by itself; if it doesn't, go to `http://192.168.16.1/`. Pick your network, enter its password and press Connect.

4. Once connected, the IP address scrolls across the matrix, and does so on every boot. Open that address in a browser to control the device.

The credentials are saved to NVS. If the saved network can't be reached within 20 seconds of booting, the setup network opens again. While nobody is joined to it, the matrix keeps retrying the saved network every 30 seconds, so it recovers by itself after a power cut.

## Controls

The web UI has buttons for up/down/left/right, a menu button, and a reset button. The same inputs work from any WebSocket client sending single characters: `w` `a` `s` `d` `m` `r`.
