# HaloDial v1.0 — System Design

**Status:** Scope locked by admin (sabha seq 40). This document is the engineering source-of-truth for the v1.0 build.
**Board:** Elecrow CrowPanel 2.1" Rotary Display (SKU DHE03921D) — ESP32-S3R8, 480×480 round IPS (ST7701S, RGB666), CST816S touch, PCF8574 IO expander, EC28A rotary encoder.
**Power (v1.0):** Wired USB-C 5V only — power + data + serial + JTAG on one cable (admin decision, seq 23). Battery subsystem (18650 / IP5306 / LX-2BUPS) deferred to v1.1.

---

## 1. Feature set (v1.0 lock)

| # | Feature | Transport | Notes |
|---|---------|-----------|-------|
| 1 | WiZ smart light control | Local UDP `:38899` (`setPilot`/`getPilot`) | Subnet-broadcast discovery; stateful dim 10–100% (preserve RGB/HSV on dim — never overwrite with white); touch color wheel + warmth; on/off; 15–20 Hz rate limit |
| 2 | Audio & media transport | **Wired TinyUSB composite HID** Consumer Control on GPIO19/20 | Vol±, Mute, Play/Pause, Next (+ touch Prev). Driverless on Win/mac/Linux. **BLE HID deferred to v1.1** — one radio, no Wi-Fi/BLE coexistence in v1.0 |
| 3 | Desk clock + weather | SNTP + Open-Meteo HTTPS (15-min cadence, **no API key**) | City chosen in portal; conditions cached in NVS; stale-weather fallback = last-known + dimmed "stale" badge (desk furniture never shows errors) |

**Deferred:** embedded `/mcp` server → v1.1 (keep the WebServer + NVS shell from the captive portal so MCP is additive; half-done MCP Streamable-HTTP framing breaks real clients, so v1.1 does it properly).

## 2. Hardware facts (verified traps — see `halodial-firmware/boards/crowpanel_21.h`)

- **GPIO12 is LCD data line G2** — never general IO (the original spec PDF's `BUTTON_PIN=12` snippet is wrong; knob button is PCF8574 **P5**).
- Panel needs **RGB666 (18-bit) pixel mode** — 16-bit renders black as green.
- `LCD.VCC` is **hardwired to 3.3V** — PCF8574 P3 cannot fully cut panel power. Sleep = backlight PWM 0 + panel sleep command; SoC stays awake.
- Board has **no onboard USB-C** — only rear MX1.25-4P pigtail (5V/D+/D−/GND). The stand's 7Semi `CB-10112` breakout (with onboard 5.1k CC pulldowns) provides the robust one-cable port; ESP32-S3 native USB (D+/D−) reaches it through the 12P FPC stack.
- I2C bus 0: SDA=38, SCL=39, 400 kHz — shared by CST816S (0x15) + PCF8574 (0x21) + rear MX1.25 add-on port (SCD41 0x62 / VL53L1X 0x29 planned — no address collisions).
- Encoder: A=GPIO42, B=GPIO4; backlight: GPIO6 LEDC PWM (~19.5 kHz).

## 3. Firmware architecture (ESP-IDF v5.3+)

```
┌────────────────────────── Core 0 / Core 1 task model ──────────────────────────┐
│ main task (LVGL)          │ wiz_task (UDP)         │ hid_task (TinyUSB)        │
│  lv_timer, UI state       │  discovery + setPilot  │  Consumer Control reports │
│  mode switch:             │  15–20 Hz rate limit   │  debounce in input layer  │
│  Clock → Light → Media    │  RGB/HSV state carry   │                           │
├────────────────────────────────────────────────────────────────────────────────┤
│ input_task (shared I2C mutex): CST816S touch polling + PCF8574 P5 knob button  │
│   - timestamp-based debounce (NO blocking delay() in the LVGL loop)            │
│   - suppress false P5 clicks during fast EC28A spin                            │
│ encoder ISR (GPIO42/4 quadrature, resolution 2)                                │
├────────────────────────────────────────────────────────────────────────────────┤
│ ST7701S RGB HAL: PSRAM bounce buffers (double-buffer, tearing-free),           │
│   0xCD=0x08 + COLMOD 18-bit lane alignment locked in init                      │
│ net: WiFi STA + SNTP + Open-Meteo client (NVS cache) + captive portal AP       │
│ storage: NVS via Preferences.h (Wi-Fi creds, city, TZ, bulb list, last state)  │
└────────────────────────────────────────────────────────────────────────────────┘
```

**Sleep model (wired v1):** 25 s idle → backlight timeout + panel sleep; wake < 50 ms on touch/encoder. No deep sleep, no ~50 mA cutoff concerns (no battery).

## 4. UI (LVGL, 480×480 round)

- **Home:** big clock + weather strip; twist → volume overlay (self-dismiss 2 s, shows actual %).
- **Light:** inner color wheel (touch) + outer brightness arc; knob = dim.
- **Media:** transport state + volume arc; knob = volume, press = play/pause.
- Mode-pill tap / short-press cycles screens. **Whole-face press = click** (the Ø79 head plunges ~0.5–1.0 mm as a unit — the entire display face is a push target; debounce must tolerate the travel without double-firing).

## 5. Onboarding (first run)

`HaloDial-Setup` captive portal → Wi-Fi creds + **city + timezone** (SNTP needs TZ) → **WiZ bulb discovery** (getPilot broadcast) runs before first Light-screen use → auto-return to app on 25 s idle.

## 6. Enclosure (K6, delivered by agy-architect — see `halodial-enclosure/`)

3-part support-free FDM assembly (stand body + ballast baseplate + USB-C clamp), 42° glass tilt, 2× DIN 9021 M20 washers (153.7 g ballast, 324 g assembled), exact 3× M3 factory bulkhead (R=5.95 mm BCD), zero-bind plunge clearance (3.90 mm gap), flush rear USB-C port, all B-Rep interference checks at 0.0000 mm³.

## 7. Build & flash

```bash
. ~/esp/esp-idf/export.sh          # ESP-IDF v5.3.2
cd halodial-firmware
idf.py set-target esp32s3 && idf.py build && idf.py flash
```
Toolchain verified 2026-12-29: skeleton compiles clean, 212 KB app, 79% partition free.