# Matrix Rain Clock (ESP32 CYD / `TFT_eSPI`)

A Matrix-style digital rain sketch for the **ESP32 Cheap Yellow Display (CYD, 320×240)** that periodically reveals the current `HH:MM` time as falling rain streams pass through a bitmap mask.

## Features

- **Matrix Digital Rain:** Independent falling columns with bright head characters (`COL_REGEN_HEAD`) and green trailing characters (`COL_REGEN_TAIL`).
- **Progressive Clock Reveal:** Every `TIME_EVERY_MS` (default `20` seconds), a 4-digit (`HH:MM`) mask is generated from NTP time and revealed column-by-column as each stream's `revealY` advances.
- **Mask Protection:** Eraser and rain passes check `timeMask` so active clock cells are protected while non-clock cells are cleared and redrawn.
- **Onboard RGB LED Status:** Configures the CYD RGB LED pins (`RED = 4`, `GREEN = 16`, `BLUE = 17`) with green active on startup.

## Hardware & Libraries

- **Board:** ESP32 Cheap Yellow Display (CYD) — `320×240` landscape (`tft.setRotation(1)`), `6×8` character grid (`53` columns × `31` rows).
- **Libraries:**
  - `WiFi.h` & `time.h` (ESP32 Arduino core)
  - `TFT_eSPI` (configured for your CYD display driver and pins)
  - `SPI.h`

## Configuration

Update the values near the top of the `.ino` file before flashing:

```cpp
// Wi-Fi credentials
const char *ssid = "YOUR_SSID";
const char *password = "YOUR_PASSWORD";# Matrix-Rain-Clock
Matrix Rain with time display
```
*Created for the ESP32 Cheap Yellow Display (CYD) by SanDutchmanCode.*

