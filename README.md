# HaloDial

**Open-source standalone wireless desk controller** — a 480×480 round touch display + rotary dial that lives on your desk and controls your lights, media, photos, and time. **No cloud, no hub.**

🌐 **Live Website & Interactive Simulator:** [debashish2584.github.io/halodial](https://debashish2584.github.io/halodial/)

| | |
|---|---|
| Core board | Elecrow CrowPanel 2.1" Rotary Display (`ESP32-S3R8`, 8 MB PSRAM, 16 MB flash, 480×480 round IPS) |
| Firmware | ESP-IDF v5.3.2 (C) + LVGL v8.3.11 + `esp_tinyusb` + `esp_jpeg` |
| Connectivity | Wi-Fi (local Philips WiZ UDP, SNTP, Open-Meteo, Geo-IP, Web UI), wired USB-C (composite HID + CDC + MSC) |
| Power | USB-C 5V (wired v1.0) |

## v1.0 Features (Live & Verified on Hardware)
- **Home — Clock, Weather & Auto Geo-IP** — SNTP clock, automatic city/coordinate detection via keyless Geo-IP (on connect + every 2 h), Open-Meteo weather (15-min cadence + NVS cache + dimmed `stale` badge), `Setup` IP popup
- **20-Photo Background Slideshow + Always-On Screen** — upload photos via the web dashboard (browser HTML5 `<canvas>` circular-crops & resizes to 480×480 JPEG), stored on a dedicated `4 MB` SPIFFS partition, decoded into PSRAM behind a dark readability scrim; NVS `Always-On` toggle (default `OFF` = 25 s idle sleep)
- **Light — Philips WiZ Smart Light Control** — local UDP `:38899`, auto-discovery, MAC-keyed NVS naming (survives DHCP/power cuts), adaptive UI (**RGB color wheel** for RGB+TW bulbs, **Warm ↔ Cool 2700–6500 K slider** for TW bulbs), ~16 Hz rate-limited knob dimming preserving color/warmth
- **Media — Driverless USB HID + Live Now Playing** — TinyUSB composite **HID Consumer Control** (`Vol±`, `Mute`, `Play/Pause`, `Prev`, `Next`) on Windows/macOS/Linux, plus optional cross-platform CDC bridge ([`tools/halodial_media_bridge.py`](tools/halodial_media_bridge.py)) for **live song title, artist, exact host volume %, and mute state**
- **Built-in `HALODIAL` Virtual USB Drive** — read-only 32 KB FAT12 drive (TinyUSB MSC) carrying `README.HTM` and consent-based `INSTALL.CMD` / `INSTALL.SH` installers (auto-start on login)
- **Router-Style Web Dashboard (`http://<device-ip>/`)** — live status, JSON `/api/status`, WiZ light renaming & re-scan, Always-On & slideshow controls, 20-photo manager, and one-click installer downloads

## Documentation
- [`docs/DESIGN.md`](docs/DESIGN.md) — v1.0 system design, hardware traps, partition layout & firmware modules
- [`docs/ENV_SETUP.md`](docs/ENV_SETUP.md) — reproducible development environment & flashing guide
- [`docs/ROADMAP.md`](docs/ROADMAP.md) — v1.0 lock + v1.1/v2 backlog
- [`docs/DECISIONS.md`](docs/DECISIONS.md) — decision log with provenance
- [`halodial-enclosure/docs/metrology-spec.md`](halodial-enclosure/docs/metrology-spec.md) — ground-truth B-Rep hardware metrology
- [`halodial-enclosure/docs/verification-report.md`](halodial-enclosure/docs/verification-report.md) — enclosure verification report

## Repository Layout
```
docs/                 design, env setup, roadmap, decision log
tools/                cross-platform media bridge, OS installers, FAT12 MSC disk generator
halodial-firmware/    ESP-IDF firmware (Apache-2.0)
  boards/             CrowPanel 2.1" pin map + verified ST7701S init table
  main/               HAL, Wi-Fi/portal/Geo-IP/weather, WiZ, TinyUSB HID+CDC+MSC, photos, web UI, LVGL UI
halodial-enclosure/   parametric build123d CAD + renders (CERN-OHL-P v2)
```

## Build & Flash (Windows / ESP-IDF v5.3.2)
```powershell
. "C:\Espressif\tools\Microsoft.v5.3.2.PowerShell_profile.ps1"
cd halodial-firmware
idf.py build
# Hold BOOT, tap RESET, release BOOT for download mode
idf.py -p COM6 flash
```

## Status
- ✅ **v1.0 Firmware:** Live & verified on CrowPanel 2.1" (all 3 pills, photo slideshow, Always-On, virtual USB drive, router dashboard)
- ✅ **Enclosure CAD (K6):** Parametric CAD delivered + verified (`0.0000 mm³` interference)
- ✅ **Environment Setup:** Verified on Windows (`COM6` JTAG / `COM7` CDC / `HALODIAL` MSC)

## License
- Firmware: Apache-2.0 (see `halodial-firmware/LICENSE`)
- Enclosure CAD: CERN-OHL-P v2 (see `halodial-enclosure/LICENSE.md`)
