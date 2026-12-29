# HaloDial Parametric Desk Enclosure (`halodial-enclosure`)

**License:** CERN-OHL-P v2 (Permissive Hardware License)
**CAD Kernel:** `build123d` (OpenCASCADE B-Rep)

An ergonomic, weighted, **100% support-free** 3-part 3D-printable desk enclosure for the **Elecrow CrowPanel 2.1" Rotary Display (`SKU: DHE03921D`)** and **7Semi `CB-10112` USB-C Female Breakout**.

---

## 1. Key Mechanical & Ergonomic Features

- **Ergonomic `42.0°` Glass Tilt (`48.0°` Display Normal):** Aligns the circular IPS display with a seated user's eye gaze while directing face-click push forces downward through the weighted base footprint (`2.55×` tipping safety factor under a `5.0 N` top-rim click).
- **Zero-Bind Kinematic Clearance:** `Ø49.40 mm ID / Ø55.40 mm OD` protective collar stops at `Y_local = -5.50 mm`, preserving a **`3.90 mm` axial air gap** behind the `Ø79.00 mm` rotating/plunging head (`Y_local = -1.60 mm`) and **`18.88 mm` minimum finger clearance** above the desk (`Z = 0`).
- **Exact Factory `3 × M3` Bulkhead:** Matches the `00-irad-21.stp` equilateral pitch circle (`R = 5.9500 mm`) with `Ø3.50 mm` clearance holes, straight-line `Ø7.20 mm` hex-driver access tunnels, `USB-5V-IN` pass-through, `UART/I2C` relief pocket, and `RESET`/`BOOT` relief + `Ø2.60 mm` external SIM-pin access holes.
- **Flush Rear 7Semi `CB-10112` USB-C Port:** Precision `16.30 × 20.25 mm` cradle behind a `1.00 mm` rear lip (`0.0000 mm` snout alignment error) with `12.8 × 7.0 × 1.1 mm` cable-overmold counterbore and screw-down strain-relief clamp (`halodial_usb_clamp`).
- **Rattle-Free Steel Ballast:** `Ø61.20 × 8.80 mm` bottom pocket houses `2 × DIN 9021 M20` fender washers (`153.7 g`) clamped on an integral `Ø21.2 mm` locating post and axial preload ring (`324.0 g` total assembled mass).

---

## 2. Enclosure Dimensions & Printed Parts (`dist/`)

| File | Description | Volume (`mm³`) | Overhang `> 48°` |
| :--- | :--- | :---: | :---: |
| `halodial_stand_body.step` / `.stl` | Main `88.0 × 154.0 mm` plinth, neck, collar & bulkhead | `149,958` | `0.84%` |
| `halodial_baseplate.step` / `.stl` | `3.50 mm` bottom plate w/ `1.20 mm` pad recess & washer post | `36,956` | `0.00%` |
| `halodial_usb_clamp.step` / `.stl` | Screw-down `CB-10112` retainer bar & wire strain relief | `1,108` | `0.00%` |
| `halodial_enclosure_all.3mf` | Combined zero-support print bed layout | — | — |

---

## 3. Bill of Materials (BOM)

| Qty | Item | Specification |
| :---: | :--- | :--- |
| 1 | Elecrow CrowPanel 2.1" Rotary Display | `SKU: DHE03921D` |
| 1 | 7Semi USB-C Female Breakout | `MPN: CB-10112` (6-pin + onboard `5.1 kΩ` CC pull-downs) |
| 1 | 4-Pin `MX1.25` Cable Harness | `ZX-MX1.25-4P` plug (`120–150 mm`, 26–28 AWG) |
| 2 | Heavy Steel Fender Washers | `DIN 9021 M20` (`OD 60 × ID 22 × t 4.0 mm`, `76.85 g` each) |
| 3 | Display Mounting Screws | `M3 × 8 mm` DIN 912 socket-head (or ISO 7380 button-head) |
| 6 | Heat-Set Brass Inserts | `M2.5 × L4.0 × OD3.5 mm` |
| 6 | Baseplate & Clamp Screws | `M2.5 × 8 mm` DIN 912 / ISO 7380 |
| 1 | Anti-Slip Silicone Pad | `2.0 mm` thick self-adhesive silicone sheet (trimmed to `84 × 150 mm` recess) |

---

## 4. Recommended Print Settings

- **Material:** PETG (recommended) or PLA+
- **Supports:** **NONE (0% supports)** — all 3 parts print flat on `Z = 0`
- **Layer Height:** `0.20 mm` (`0.40 mm` nozzle)
- **Perimeters / Walls:** `4` perimeters (`1.6 mm`)
- **Infill:** `30%` Gyroid

---

## 5. Wiring Guide (`USB-5V-IN` ↔ `7Semi CB-10112`)

Solder the 4-wire `MX1.25-4P` harness from the CrowPanel `USB-5V-IN` header to the `CB-10112` rear 6-pin pads:

| CrowPanel `USB-5V-IN` (Left → Right, Rear View) | Wire Function | `7Semi CB-10112` Pad |
| :---: | :---: | :---: |
| Pin 1 (`VCC`) | `+5V` Power | `VBUS` |
| Pin 2 (`D-`) | USB Data `-` | `D-` |
| Pin 3 (`D+`) | USB Data `+` | `D+` |
| Pin 4 (`GND`) | Ground | `GND` |

*(Leave `CC1` and `CC2` unconnected — `CB-10112` already includes onboard `5.1 kΩ` pull-down resistors `R1, R2`.)*

---

## 6. Assembly Order

1. Press all `6 × M2.5` heat-set inserts into `halodial_stand_body` (`4×` baseplate perimeter, `2×` USB-C pocket).
2. Plug the `MX1.25-4P` cable into `USB-5V-IN`, route it down the internal neck channel, and bolt the CrowPanel to the `3 × M3` standoffs using `3 × M3 × 8 mm` screws through the straight bottom access tunnels (`2.5 mm` hex driver).
3. Drop the soldered `7Semi CB-10112` PCB into the rear cradle (components up, snout flush) and secure with `halodial_usb_clamp` + `2 × M2.5 × 8 mm` screws.
4. Place the `2 × DIN 9021 M20` washers onto `halodial_baseplate`'s center post, close the baseplate, and fasten with `4 × M2.5 × 8 mm` screws. Apply the `2.0 mm` silicone pad to the bottom recess.

---

## 7. Regeneration & Verification Commands

```bash
python3 cad/halodial_enclosure.py      # Generate dist/*.step, *.stl, *.3mf
python3 cad/verify_enclosure.py        # Run B-Rep collision, overhang & physics audit
python3 cad/render_enclosure.py        # Generate renders/*.png
```
