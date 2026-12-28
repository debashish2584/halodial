# HaloDial

**Open-source wireless desk controller** — a rotary dial + round touch display that lives on your desk and controls your lights, media, and time. Completely standalone (no cloud, no hub).

| | |
|---|---|
| Core board | Elecrow CrowPanel 2.1" Rotary Display (ESP32-S3R8, 480×480 round IPS) |
| Firmware | ESP-IDF v5.3+ (C) + LVGL — Arduino/PlatformIO as contributor on-ramp |
| Connectivity | Wi-Fi (Philips WiZ local UDP control), wired USB-C (TinyUSB HID) |
| Power | USB-C 5V (wired v1) |

## v1.0 features
- **WiZ smart light control** — local UDP `:38899`, discovery, stateful dimming 10–100%, touch color/warmth, on/off
- **Audio & media transport** — driverless USB HID Consumer Control: Vol±, Mute, Play/Pause, Next, Prev
- **Desk clock + weather** — SNTP clock, Open-Meteo outdoor conditions (no API key)

## Repository layout
```
halodial-firmware/    ESP-IDF firmware (Apache-2.0)
  boards/             board abstraction (CrowPanel 2.1" pin map, verified traps)
halodial-enclosure/   parametric CAD + prints (CERN-OHL-P v2)
```

## Build (firmware)
```bash
. $HOME/esp/esp-idf/export.sh
cd halodial-firmware
idf.py set-target esp32s3 && idf.py build
```

## Status
🚧 Sprint in progress — see the project board for slice status.

## License
- Firmware: Apache-2.0 (see `halodial-firmware/LICENSE`)
- Enclosure CAD: CERN-OHL-P v2 (see `halodial-enclosure/LICENSE.md`)
