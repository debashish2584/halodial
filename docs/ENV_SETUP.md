# HaloDial Development Environment Setup

Reproducible setup guide for building, flashing, debugging, and working on the **HaloDial** firmware (`halodial-firmware/`) and parametric enclosure (`halodial-enclosure/`).

> **Reference Hardware:** Elecrow CrowPanel 2.1" Rotary Display (`SKU: DHE03921D`)
> - MCU: `ESP32-S3 (QFN56, rev v0.2)` — Wi-Fi + BLE, **8 MB embedded PSRAM**, **16 MB quad flash (3.3 V)**, 40 MHz crystal
> - USB: Native **USB-Serial/JTAG** (`VID_303A&PID_1001`) — no external CP210x/CH340 bridge chip required

---

## 1. Prerequisites

| Tool | Version / Notes |
|---|---|
| **Git** | 2.x |
| **Python** | 3.13 (64-bit) — also used for the enclosure CAD venv |
| **VS Code** | With the official **Espressif ESP-IDF** extension (`espressif.esp-idf-extension`) |
| **ESP-IDF** | **v5.3.2** targeting `esp32s3` |

---

## 2. Firmware Toolchain Setup (Windows — Recommended via EIM)

1. Install **VS Code ESP-IDF Extension**:
   ```powershell
   code --install-extension espressif.esp-idf-extension
   ```
2. Install **Espressif ESP-IDF Installation Manager CLI (`eim`)**:
   ```powershell
   winget install --id Espressif.EIM-CLI --exact --accept-package-agreements --accept-source-agreements
   ```
3. Install **ESP-IDF v5.3.2** for `esp32s3` (includes `xtensa-esp-elf`, `cmake`, `ninja`, `ccache`, `openocd-esp32`, `esptool`, and Python venv):
   ```powershell
   eim install -p C:\Espressif -i v5.3.2 -t esp32s3 -n true -a true --do-not-track true --cleanup true --create-bat-activation-script true
   ```
   *(A PowerShell profile script is created at `C:\Espressif\tools\Microsoft.v5.3.2.PowerShell_profile.ps1`, and EIM also places a shortcut on your Desktop.)*

### Activate ESP-IDF in PowerShell
Run this at the start of each new terminal session:
```powershell
. "C:\Espressif\tools\Microsoft.v5.3.2.PowerShell_profile.ps1"
```

### Build the Firmware
```powershell
cd D:\halodial\halodial-firmware
idf.py set-target esp32s3   # only needed once per clean tree
idf.py build
```

> **Note:** On **Linux/macOS**, use `. ~/esp/esp-idf/export.sh` instead of the PowerShell profile script. On Linux, also install the Espressif udev rules and add your user to `dialout` (see [`docs/DECISIONS.md`](DECISIONS.md) open items).

---

## 3. USB Drivers & Device Verification

The CrowPanel 2.1" uses the **ESP32-S3's native USB-Serial/JTAG controller** (`VID_303A&PID_1001`). On Windows 10/11, both interfaces enumerate automatically using built-in Microsoft drivers:

- **Interface 0 (`MI_00`):** `USB Serial Device (COMx)` — flashing & serial monitor
- **Interface 2 (`MI_02`):** `USB JTAG/serial debug unit` — hardware debugging (no external probe needed)

### Verify Device Enumeration (PowerShell)
```powershell
Get-PnpDevice -PresentOnly | Where-Object { $_.InstanceId -match '303A' } |
  Select-Object Status, Class, FriendlyName, InstanceId | Format-Table -AutoSize
```

### Verify Live Communication with `esptool` (Read-Only)
Replace `COM6` with your assigned port:
```powershell
C:\Espressif\tools\python\v5.3.2\venv\Scripts\python.exe -m esptool --port COM6 --no-stub chip_id
C:\Espressif\tools\python\v5.3.2\venv\Scripts\python.exe -m esptool --port COM6 flash_id
```

Expected output:
- `Detecting chip type... ESP32-S3`
- `Features: WiFi, BLE, Embedded PSRAM 8MB (AP_3v3)`
- `Detected flash size: 16MB`

*(If the board ever stops responding on USB, hold **BOOT**, tap **RESET**, and release **BOOT** to force download mode.)*

---

## 4. Flash, Monitor & Debug

### From CLI
```powershell
. "C:\Espressif\tools\Microsoft.v5.3.2.PowerShell_profile.ps1"
cd D:\halodial\halodial-firmware
idf.py -p COM6 flash monitor
```
*(Press `Ctrl+]` to exit the serial monitor.)*

### From VS Code
1. Open `D:\halodial\halodial-firmware` in VS Code.
2. In the bottom status bar of the **ESP-IDF** extension:
   - Select **ESP-IDF version**: `v5.3.2` (`C:\Espressif\v5.3.2\esp-idf`)
   - Select **Target**: `esp32s3`
   - Select **Port**: `COM6` (your CrowPanel port)
   - Select **Flash method**: `UART` or `JTAG`
3. Use the status bar buttons to **Build**, **Flash**, **Monitor**, and **Start Debug (OpenOCD / USB-JTAG)**.

---

## 5. Enclosure CAD Setup (Optional)

Only needed if modifying or regenerating the 3D-printable enclosure (`halodial-enclosure/`). The virtual environment `.venv/` is already ignored by `.gitignore`.

```powershell
cd D:\halodial\halodial-enclosure
python -m venv .venv
.\.venv\Scripts\python.exe -m pip install --upgrade pip
.\.venv\Scripts\pip.exe install build123d trimesh numpy matplotlib
```

Verify imports:
```powershell
.\.venv\Scripts\python.exe -c "import build123d, trimesh, numpy, matplotlib; print('CAD OK:', build123d.__version__, trimesh.__version__, numpy.__version__, matplotlib.__version__)"
```

Regenerate & verify enclosure artifacts:
```powershell
.\.venv\Scripts\python.exe cad\halodial_enclosure.py   # generates dist/*.step, *.stl, *.3mf
.\.venv\Scripts\python.exe cad\verify_enclosure.py     # runs interference & overhang audit
.\.venv\Scripts\python.exe cad\render_enclosure.py     # generates renders/*.png
```

---

## 6. UI Development (480×480 Round LVGL)

- **Code-first (recommended):** Edit LVGL C code in VS Code and optionally run the **LVGL PC Simulator (SDL2)** for fast desktop previews before flashing.
- **Visual drag-and-drop (optional):** **EEZ Studio** (free/open-source) or **SquareLine Studio** (free personal tier), exporting C code for ESP-IDF.

---

## 7. Quick Checklist (Verified Baseline — 2026-12-29)

- [x] `git clone https://github.com/debashish2584/halodial.git D:\halodial`
- [x] `espressif.esp-idf-extension` v2.3.0 installed in VS Code
- [x] `ESP-IDF v5.3.2` installed via `eim` in `C:\Espressif` (`esp32s3` target)
- [x] Native USB drivers verified (`COM6` serial + `USB JTAG/serial debug unit`, `VID_303A&PID_1001`)
- [x] `esptool` read-only check passed (`ESP32-S3 rev v0.2`, 8 MB PSRAM, 16 MB flash, MAC `a4:cb:8f:dc:cb:5c`)
- [x] CAD venv verified (`build123d 0.15.0`, `trimesh 5.2.6`, `numpy 2.6.0`, `matplotlib 3.11.2`)
- [x] Firmware build (`idf.py build`) passed — `halodial.bin` `0x34e40` bytes (79% app partition free), `bootloader.bin` `0x5490` bytes (34% free)

> **Known starter warning:** `CONFIG_TINYUSB=y` in `sdkconfig.defaults` logs `unknown kconfig symbol 'TINYUSB'` until `espressif/esp_tinyusb` is added as a managed component (`idf_component.yml`) during K4.
