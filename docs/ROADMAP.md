# HaloDial Roadmap

Provenance: scope decisions made in sabha room `halo-dial` (seq numbers reference the room history).

## v1.0 — locked (admin, seq 40)

**Wired USB-C HaloDial** — three pillars:

1. **WiZ smart light control** — local UDP `:38899`, discovery, stateful dim 10–100%, touch color/warmth, on/off
2. **Audio & media transport** — driverless wired TinyUSB HID Consumer Control: Vol±, Mute, Play/Pause, Next (+ touch Prev)
3. **Desk clock + outdoor weather** — SNTP + Open-Meteo (keyless), 15-min cadence, city picked in `HaloDial-Setup` portal

Plus: captive-portal onboarding, NVS config, ESP Web Tools-friendly build, GitHub Releases OTA manifest.

**Sprint plan:** 3 slices / 9 days — Slice 1: local controls (HAL + WiZ + HID) · Slice 2: clock/weather + idle sleep · Slice 3: onboarding + launch polish. *(Original spec's MCP + sleep tuning slices folded: MCP moved out, sleep simplified by wired power.)*

### v1.0 Karya board
| ID | Workstream | Owner | Status |
|----|-----------|-------|--------|
| K1 | Board contract: pin map + ST7701 init table (review `boards/crowpanel_21.h`) | agy-architect | draft pre-staged by qwen |
| K2–K3 | *(reserved — pending admin task lock)* | — | — |
| K4 | Firmware HAL: ST7701S RGB + PSRAM bounce buffers, CST816S touch, PCF8574 (shared I2C mutex, timestamp debounce), EC28A quadrature, TinyUSB composite HID | qwen | skeleton compiles (K7 proof) |
| K5 | Network stack: WiZ UDP provider (stateful, rate-limited), SNTP + Open-Meteo client, captive portal + NVS | qwen | — |
| K6 | Enclosure: parametric CAD, ballast base, USB-C bulkhead, renders | agy-architect | ✅ delivered + verified (0.0000 mm³ interference) |
| K7 | Dev setup: ESP-IDF v5.3.2 + arduino-cli toolchain, build verification | qwen | ✅ complete |
| K8 | GitHub repo + licenses + scaffold | qwen | ✅ live |

## v1.1 — Developer edition (backlog, triaged seq 39)

- **Zero-daemon AI agent HITL** — `ask_human_on_dial` + progress HUD over `/mcp` (blocking call, ~3 min timeout → structured `{status:"pending", ask_id}`); opencode/Claude Code/Cursor/agy are already MCP clients
- **Embedded `/mcp` server** — proper MCP Streamable-HTTP (`protocolVersion`, `Mcp-Session-Id`, result shapes); bearer token in NVS, rotatable via portal
- **BLE HID volume** — untethered/tablet use (coexistence design belongs here, not v1.0)
- **Hardware TOTP ring** — HMAC-SHA1 via esp_hmac + HID typing; **gated on flash encryption + NVS encryption + Secure Boot v2 + documented threat model**
- **Tuning potentiometer mode** — knob binds a param range + live sparkline (MCP-driven)
- **GPU/system tachometer** — data via MCP push or Prometheus-scraping client
- **Radial wedge Stream Deck** — 6–8 touch zones, bezel-twist pages
- **Pomodoro + ambient clock screensaver** — idle-day value for the always-powered wired dial
- **WiZ scene presets** — knob detents = Focus/Movie/Party
- **SCD41 CO₂ halo add-on** — rear I2C port, green→amber→red ambient ring (~₹1.5–2k)
- **Battery option** — 18650 + UPS board in a larger base (original spec's power subsystem)

## v2 — integrations & sensing

- **Sabha radio tuner / physical gavel** — dial as approval surface for multi-agent rooms (needs a hub bridge; killer sabha+MCP demo)
- **Calendar arc** — host pushes `set_calendar_event` via MCP; T-minus rendering
- **VL53L1X walk-away lock** — auto-lock HID; needs field testing (false positives: pets, chair motion)
- **DS3231 RTC** — optional, on rear MX1.25-4P I2C port