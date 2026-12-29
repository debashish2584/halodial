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

## Documentation
- [`docs/DESIGN.md`](docs/DESIGN.md) — v1.0 system design (architecture, hardware traps, UI, task model)
- [`docs/ROADMAP.md`](docs/ROADMAP.md) — v1.0 lock + v1.1/v2 backlog + Karya board
- [`docs/DECISIONS.md`](docs/DECISIONS.md) — decision log with provenance (18 decisions)
- [`halodial-enclosure/docs/metrology-spec.md`](halodial-enclosure/docs/metrology-spec.md) — ground-truth B-Rep hardware metrology (0.0001 mm precision)
- [`halodial-enclosure/docs/verification-report.md`](halodial-enclosure/docs/verification-report.md) — enclosure verification (all checks passed)

## Repository layout
```
docs/                 design, roadmap, decision log
halodial-firmware/    ESP-IDF firmware (Apache-2.0)
  boards/             board abstraction (CrowPanel 2.1" pin map, verified traps)
  main/               application skeleton
halodial-enclosure/   parametric build123d CAD + renders (CERN-OHL-P v2)
  cad/                parametric source (.py)
  docs/               metrology spec + verification report
  renders/            assembly + cross-section renders
```
Binary artifacts (STL/STEP/3MF, vendor reference CAD) are excluded from git — they ship via GitHub Releases.

## Build (firmware)
```bash
. $HOME/esp/esp-idf/export.sh
cd halodial-firmware
idf.py set-target esp32s3 && idf.py build
```

## Status
🚧 Sprint in progress.
- ✅ K6 enclosure: parametric CAD delivered + verified (0.0000 mm³ interference, all mesh checks passed)
- ✅ K7 toolchain: ESP-IDF v5.3.2 + arduino-cli verified with a real esp32s3 build (212 KB app, 79% partition free)
- ✅ K8 repo: live with dual licensing + scaffold
- 🚧 K4/K5 firmware: HAL + network stack (skeleton compiles; on-hardware bring-up pending board availability)

## License
- Firmware: Apache-2.0 (see `halodial-firmware/LICENSE`)
- Enclosure CAD: CERN-OHL-P v2 (see `halodial-enclosure/LICENSE.md`)
