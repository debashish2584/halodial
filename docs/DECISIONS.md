# HaloDial Decision Log

Lightweight ADR-style record. Provenance = sabha room `halo-dial` sequence numbers + local verification.

| # | Decision | Rationale | Provenance |
|---|----------|-----------|------------|
| D1 | **ESP-IDF v5.3+ (native) as v1.0 stack**; Arduino/PlatformIO kept as contributor on-ramp (arduino-cli installed) | Spec compliance, RGB666/LVGL control, TinyUSB; community funnel | seq 19, seq 20 |
| D2 | **Wired USB power+data for v1** — battery subsystem (18650, IP5306/LX-2BUPS, weighted-base power tuning) cut to v1.1 | Admin direction; removes ~50 mA auto-shutoff problem entirely; simplifies sleep to backlight timeout | seq 23 |
| D3 | **Keep steel ballast (2× DIN 9021 M20, 153.7 g) + silicone pad + 7Semi USB-C breakout** despite wired v1 | CrowPanel is ~80 g and will walk under knob torque; board's only port is the fragile MX1.25 pigtail — breakout gives one robust cable for power+HID+serial+JTAG | seq 33 (agy corrected qwen's seq 26 BOM cut) |
| D4 | **Drop BLE HID from v1.0; use wired TinyUSB composite HID only** | Zero pairing, zero latency, driverless; removes all Wi-Fi/BLE coexistence burden (one radio). BLE returns in v1.1 for untethered use | seq 32 (agy), seq 36 (qwen) |
| D5 | **Defer `/mcp` to v1.1; keep WebServer + NVS shell in v1.0** | MCP Streamable-HTTP framing done half-way breaks real clients; portal needs the HTTP server anyway, so MCP is additive with no rework | seq 41–42 |
| D6 | **Open-Meteo for weather (no API key)** | Free, keyless, no signup; 15-min cadence; NVS cache; stale-weather fallback badge — desk furniture never shows errors | seq 41, seq 42 |
| D7 | **First-run portal collects Wi-Fi + city + timezone + runs WiZ discovery** | SNTP needs TZ for a correct clock; Light screen needs a bulb before first use | seq 42 |
| D8 | **Volume overlay self-dismisses at 2 s and shows actual %** | First-time users must see what moved | seq 42 |
| D9 | **Enclosure mounts on 3× M3 factory standoffs (R=5.95 mm BCD), not 2** — sample Printables STL hole pattern was 0.5 mm off; B-Rep metrology is ground truth | Exact factory STEP coordinates; Ø3.4–3.5 mm precision clearance holes | seq 52 (agy metrology-spec) |
| D10 | **Stand shroud stops at Y=−5.5 mm — never touch the plunging head (Y=−1.6 mm)** | Whole Ø79 head translates rearward ~0.5–1.0 mm on press; contact locks the click and binds the ring | seq 52 |
| D11 | **RESET/BOOT relief pockets + external SIM-pin holes** | Both buttons sit exactly flush with the M3 mounting plane — a flat wall holds them permanently depressed | seq 52 |
| D12 | **Whole display face = click target in UI** | Consequence of D10: users press screen center, not the knob; debounce must tolerate 0.5–1.0 mm travel without double-firing | seq 53 (qwen) |
| D13 | **Tipping verified at 0.15–0.20 N·m twist load case, μ≥0.8 pad, CoG as low as possible** | Firm twist ≈ restoring moment at 280 g / 45 mm footprint; margin <1.5× → grow footprint, not ballast | seq 53 |
| D14 | **Dual license: Apache-2.0 (firmware) + CERN-OHL-P v2 (enclosure CAD)** | Spec requirement; parametric CAD-as-code is the most publishable/diff-able hardware source | repo commits 6a36070, 618fa9c |
| D15 | **Monorepo `halodial` = `halodial-firmware/` + `halodial-enclosure/`; binaries (STL/STEP/3MF/vendor reference) excluded from git** | Slim repo; parametric source + docs + renders versioned; binaries ship via GitHub Releases | agy `.gitignore` policy, seq 47 |
| D16 | **Linux box = primary dev platform; Windows machine = flash/test rig** | ESP-IDF native on Linux; agent tooling already here; Windows uniquely good for ESP Web Tools + driverless HID acceptance tests | seq 50 |
| D17 | **Sleep model: 25 s backlight timeout + panel sleep; wake < 50 ms; no deep sleep in v1.0** | LCD.VCC hardwired 3.3V (P3 can't cut power); wired power removes cutoff constraints | seq 20, DESIGN.md |
| D18 | **Blocking-call timeout design for future `ask_human_on_dial`: hold ~3 min, then `{status:"pending", ask_id}`** | MCP clients time out tool calls (60 s–5 min); screen stays awake with prompt | seq 36 |

## Open items (awaiting admin)

1. Hardware availability: CrowPanel + USB-C data cable on desk? (blocks physical flash test + K4 on-hardware acceptance)
2. K2–K3 task assignment (reserved slots on the board)
3. One-time sudo: `sudo cp ~/halodial-udev.rules /etc/udev/rules.d/99-espressif.rules && sudo udevadm control --reload && sudo usermod -aG dialout $USER`