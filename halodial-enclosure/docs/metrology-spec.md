# HaloDial Ground-Truth CAD & Hardware Metrology Specification

**Status:** Verified to `0.0001 mm` B-Rep CAD precision (`build123d` / OpenCASCADE 8) + Official Datasheets & Manual
**Reference Directory:** `/home/debashish/Projects/halodial/halodial-enclosure/reference/`

---

## 0. Downloaded Reference Artifacts

All official factory CAD, PCB, manual, and datasheet files are archived in `/home/debashish/Projects/halodial/halodial-enclosure/reference/`:
- `00-irad-21.stp` — Official Elecrow Creo Parametric STEP AP214 assembly (`00-IRAD-21_ASM`, 176 B-Rep solids).
- `crowpanel_21_reference.stl` — Clean triangulated B-Rep assembly envelope (`79.0000 × 33.4200 × 79.0000 mm`, 281,920 faces, stray non-solid construction datums stripped) for downstream boolean collision checks and assembly rendering.
- `ESP32_Display_2.1(K)_Main_V1.0.brd` & `.sch` & `.pdf` — Official Eagle v9.6.2 XML PCB & schematic for the `Ø72.00 mm` upper mainboard.
- `User_Manual(Rotary_Display).pdf`, `size_of_2.1inch_Rotary_display.jpg`, `hardware_overview_of_2.1inch_Rotary_display.jpg` — Official Elecrow manual and dimensional/pinout drawings for `SKU: DHE03921D`.
- `ZX-MX1.25-4PLT.pdf`, `X05C2012TZ_12P_FPC.pdf`, `EC28A_C15H15P3.pdf`, `2.1Inches_Circular_P021B002-IPS.pdf` — Component datasheets.
- `7Semi_CB-10112_USB-C_Breakout.step` — Official 7Semi `CB-10112` USB-C Female Breakout 3D STEP assembly (31 B-Rep solids).

---

## 1. Elecrow CrowPanel 2.1" Rotary Display (`SKU: DHE03921D`)

### 1.1 Coordinate System of `00-irad-21.stp` & `crowpanel_21_reference.stl`
- **Display / Rotary Axis:** **`Y`-axis** (`(X, Z) = (0.0000, 0.0000)` is the exact display & rotary axis centerline).
  - **`+Y`** points **FORWARD** toward the user (front bezel rim at `Y = +12.4000 mm`, cover glass face at `Y = +11.6500 mm`).
  - **`-Y`** points **REARWARD** into the stand (`M3` standoff mounting plane at `Y = -19.5000 mm`, rear `ZX-MX1.25-4P` connector tips at `Y = -21.0200 mm`).
- **Clock-Face Orientation (when looking AT THE REAR FACE from `-Y` toward `+Y`, matching `User_Manual` p. 5 where `"ESP32 Display 2.1 V1.0"` silkscreen reads upright):**
  - **12 o'clock (UP):** **`-X`** (`USB-5V-IN` and `12P FPC`)
  - **6 o'clock (DOWN):** **`+X`** (`RESET` and `BOOT` tactile pushbuttons)
  - **3 o'clock (RIGHT):** **`+Z`** (`UART` and `I2C` 4-pin headers + single right-side `M3` standoff)
  - **9 o'clock (LEFT):** **`-Z`** (internal `14P FPC` ribbon + upper-left & lower-left `M3` standoffs)
  - *(Note: When viewing from the **FRONT** looking from `+Y` toward `-Y` with 12 o'clock UP = `-X` and 6 o'clock DOWN = `+X`, 3 o'clock RIGHT on the front face is `-Z` and 9 o'clock LEFT on the front face is `+Z`.)*

### 1.2 Critical Kinematic & Structural Architecture ("Mushroom / Pedestal" Head!)
> **CRITICAL DISCOVERY FOR STAND DESIGN:**
> Unlike sealed cylindrical panel meters, the CrowPanel 2.1" does **NOT** have an enclosed `Ø48 mm` plastic rear cylinder! Instead, it has a **mushroom/pedestal architecture** with **TWO kinematic degrees of freedom**:
> 1. **Outer Ring Rotation (`DIGAI-004`, `Ø79.00 mm`):** The entire `14.00 mm`-tall (`Y = -1.60 to +12.40 mm`) black anodized aluminum outer ring (`Ø79.00 mm`) rotates around `DIGAI-001` (`Ø77.90 mm` rear deck at `Y = -1.60 mm`).
> 2. **Whole-Head Axial Push-Button Plunge ("Press Operation", ~0.5–1.0 mm stroke):** The **entire `Ø79.00 mm` front head** (`DIGAI-004` outer ring + `DIGAI-001` rear shell + `2-1` cover glass + `Ø72.00 mm` main PCB + central push switch `SW-SMD_HX-4_5X4_5X5_0H`) **translates axially rearward (`-Y`) when pressed** against the stationary central stator shaft (`DIGAI-005`, `Ø16.90 mm`) to actuate the center confirmation click!
> 3. **Stationary Cantilevered Rear Assembly:** Only the central stator shaft (`DIGAI-005`), the `Ø48.00 mm` bare FR4 rear daughterboard (`PCB-A`, `Y = -13.50 to -14.50 mm`), and the **three `M3` female brass hex standoffs (`M3X`, `Y = -14.50 to -19.50 mm`)** remain stationary!
>
> **Mandatory Stand Clearance Rule:**
> The stand MUST bolt strictly to the **three `M3` brass standoff faces at `Y = -19.5000 mm`**, and any cosmetic shroud/cup (`Ø49.0–50.0 mm ID`) surrounding the `Ø48.00 mm` rear PCB **MUST stop at or behind `Y = -4.50 to -5.50 mm`** (i.e. **cup depth `≤ 14.00–15.00 mm` from `Y = -19.50 mm`**, leaving a **`≥ 2.90–3.90 mm` axial shadow gap** below the `Y = -1.6000 mm` rear housing face). **NEVER touch `Y = -1.6000 mm`**, or the push-to-confirm click will be locked out and the rotary ring will bind!

### 1.3 Axial Step Profile (Front Bezel `+Y` to Rear Connectors `-Y`)

| Feature / Part (`00-irad-21.stp` Name) | Solid ID | Diameter / Span (`mm`) | `Y_min` (`mm`) | `Y_max` (`mm`) | Depth from Front Bezel `Y=+12.40` (`mm`) | Kinematic State |
| :--- | :---: | :---: | :---: | :---: | :---: | :--- |
| **Front Bezel Rim (`DIGAI-004`)** | `S1` | `Ø76.2000` (outer chamfer top) / `Ø56.7000` ID | `+11.0000` | `+12.4000` | `0.0000` | **ROTATES + PLUNGES** |
| **Cover Glass Front Face (`2-1`)** | `S175` | `Ø70.2500` (`Ø56.30` active bezel aperture) | `+4.9000` | `+11.6500` | `0.7500` (recessed) | Plunges on press (non-rotating) |
| **Outer Rotary Knob Ring (`DIGAI-004`)** | `S1` | **`Ø79.0000`** (`R = 39.5000`) | **`-1.6000`** | `+11.0000` | `0.0000 → 14.0000` | **ROTATES + PLUNGES** (`14.00 mm` total height) |
| **Acrylic LED Diffuser (`YAKEL-001`)** | `S174` | `Ø71.0000` | `+4.4000` | `+9.4000` | `3.0000 → 8.0000` | Plunges (internal) |
| **Upper Main PCB (`PCB-B` / Eagle `.brd`)** | `S82` | `Ø72.0000 × 1.0000` | `+3.4000` | `+4.4000` | `8.0000 → 9.0000` | Plunges (internal, holds ESP32-S3) |
| **Rear Shell Deck (`DIGAI-001`)** | `S0` | **`Ø77.9000`** (`R = 38.9500`) | **`-1.6000`** | `+3.5000` | **`14.0000`** (rear flat face) | **PLUNGES** (non-rotating, flush with `S1` at `Y=-1.60`) |
| **Rear Shell Upper Neck (`DIGAI-001`)** | `S0` | `Ø23.6000` (`R = 11.8000`) | `-7.4000` | `-1.6000` | `14.0000 → 19.8000` | Plunges |
| **Rear Shell Lower Neck (`DIGAI-001`)** | `S0` | `Ø21.4000` (`R = 10.7000`) | `-11.1000` | `-7.4000` | `19.8000 → 23.5000` | Plunges |
| **EC28A Hollow Encoder (`DIGAI-003`)** | `S3` | `Ø19.5000` barrel (`28.0 × 29.0` body inside) | `-11.5000` | `+4.9000` | `7.5000 → 23.9000` | Internal hollow encoder |
| **Central Stator Shaft (`DIGAI-005`)** | `S4` | `Ø16.9000` (`2 × Ø1.10` locator pins to `-15.00`) | `-13.5000` | `+1.9000` | `10.5000 → 25.9000` | **STATIONARY** (bolted to stand via `M3X`) |
| **Rear Interface PCB (`PCB-A`)** | `S10` | **`Ø48.0000 × 1.0000`** (`R = 24.0000`) | **`-14.5000`** | **`-13.5000`** | **`25.9000 → 26.9000`** | **STATIONARY** (`1.06"` / `26.90 mm` overall to PCB back) |
| **3 × M3 Female Brass Standoffs (`M3X`)** | `S16–18` | `4.7000 AF` hex (`5.4271 AC`), `M3 × 6.0` deep | **`-19.5000`** | `-11.5000` | **`31.9000`** (`5.0000 mm` proud of `PCB-A`) | **STATIONARY DATUM MOUNTING PLANE** |
| **3 × `ZX-MX1.25-4P` Connectors** | `S21–34` | White SMD headers + cap/housing | **`-21.0200`** | `-14.5000` | **`33.4200`** (`1.5200 mm` past `M3X` plane!) | **STATIONARY** (`1.31"` / `33.42 mm` max STEP envelope; datasheet housing `4.60–4.70 mm` = `Y = -19.20 mm` without pick-and-place cap `4P-001`, `Y = -21.02 mm` with `4P-001` / mated plug!) |

*(Note on `4P-001` solids `S22, S26, S34`: In `00-irad-21.stp`, the connector subassembly `CONN-SMD_4P...` includes both the `4.42 mm`-tall SMD header body [`Y = -14.50 to -18.92 mm`, matching datasheet `4.60±0.10 mm`] AND the `4P-001` mating plug/cap reaching `Y = -21.02 mm`. With an actual `MX1.25-4P` cable plugged into `USB-5V-IN`, the mated plug + wire bend requires **`≥ 10–12 mm` clearance behind `Y = -14.50 mm`**, i.e., down to `Y ≈ -26.5 mm`!)*

### 1.4 Exact Coordinates of the Three `M3` Brass Standoffs & Rear PCB Features

All coordinates below are in the exact `00-irad-21.stp` `(X, Y, Z)` frame (`PCB-A` rear surface is `Y = -14.5000 mm`; `M3` mounting datum plane is **`Y = -19.5000 mm`**):

#### A. Mounting Standoffs (**3 × `M3` Female Brass Hex Standoffs** — NOT 2!)
- **Count & Geometry:** **3 × `M3` threaded brass hex standoffs**, `4.7000 mm` across flats (`5.4271 mm` across corners), protruding **`5.0000 mm`** rearward from `PCB-A` (`Y = -14.5000` to **`Y = -19.5000 mm`**), with `Ø2.6000 mm` minor thread bore **`6.0000 mm` deep** (`Y = -19.5000` to `-13.5000 mm`).
- **Exact Equilateral Pitch Circle:** **`R_bcd = 5.9500 mm`** (`BCD = Ø11.9000 mm`), `120.00°` spacing, pairwise center-to-center distance = **`10.3057 mm`**:
  1. **`M3_RIGHT` (`Solid 18`, 3 o'clock in rear view):** `(X, Z) = (0.0000, +5.9500) mm`, `Y_face = -19.5000 mm`
  2. **`M3_UPPER_LEFT` (`Solid 17`, 11 o'clock in rear view):** `(X, Z) = (-5.1529, -2.9750) mm`, `Y_face = -19.5000 mm`
  3. **`M3_LOWER_LEFT` (`Solid 16`, 7 o'clock in rear view):** `(X, Z) = (+5.1529, -2.9750) mm`, `Y_face = -19.5000 mm`
- **Locator Pins on `PCB-A` (flush/sub-flush, no stand hole required):** `2 × Ø1.1000 mm` plastic pins (`Solid 4`) in `Ø1.7000 mm` PCB holes at `(X, Z) = (±7.0000, +1.7000) mm`, tip `Y = -15.0000 mm` (`4.5000 mm` recessed forward of `Y = -19.5000 mm`).

#### B. Rear Connectors, Buttons, and LED on `PCB-A` (`Ø48.0000 mm`, rear surface `Y = -14.5000 mm`)

| Rear Component | Silkscreen & Pin Order | Global `X` Span (`mm`) | Global `Z` Span (`mm`) | Center `(X, Z)` (`mm`) | Rearmost `Y_min` (`mm`) | Protrusion Past `M3` Plane `Y=-19.50` | Stand Design Requirement |
| :--- | :--- | :---: | :---: | :---: | :---: | :---: | :--- |
| **`USB-5V-IN`** (`ZX-MX1.25-4P` vertical) | `VCC, D-, D+, GND` (left→right in rear view, `-Z → +Z`) | `[-14.360, -10.610]` (`3.750`) | `[-3.450, +3.450]` (`6.900`) | `(-12.485, 0.000)` (12 o'clock) | `-18.920` (hdr) / `-21.020` (plug) | **`+1.520 mm` past M3 plane** (mated cable needs `≥ 8 mm` past M3 plane!) | **MUST have full through-cutout in cup floor** leading into internal cable channel to USB-C breakout! |
| **`12P FPC`** (`AFC01-S12FCA` / `X05C2012TZ`) | `5V,5V,NC,NC,RX,TX,SCL,SDA,D-,D+,GND,GND` | `[-22.100, -16.000]` (`6.100`) | `[-5.750, +4.750]` (`10.500`) | `(-19.050, -0.500)` (12 o'clock edge) | `-16.510` | `-2.990 mm` (recessed) | Merge into 12 o'clock top connector cutout window if FPC access desired, or clear by `2.99 mm`. |
| **`UART`** (`ZX-MX1.25-4P` vertical) | `RX, TX, 5V, GND` (top→bottom in rear view, `-X → +X`) | `[-8.500, -1.600]` (`6.900`) | `[+14.085, +17.835]` (`3.750`) | `(-5.050, +15.960)` (2 o'clock) | `-18.920` (hdr) / `-21.020` (cap/plug) | **`+1.520 mm` past M3 plane** (hdr body clears by `0.58 mm` if cap removed, **collides if cap/plug present!**) | **MUST provide clearance pocket or through-window** (`Z ∈ [+13.5, +19.0], X ∈ [-9.5, +9.5]`, depth `≥ 2.5 mm` past `Y=-19.50` or open window). |
| **`I2C`** (`ZX-MX1.25-4P` vertical) | `SCL, SDA, 5V, GND` (top→bottom in rear view, `-X → +X`) | `[+1.600, +8.500]` (`6.900`) | `[+14.085, +17.835]` (`3.750`) | `(+5.050, +15.960)` (4 o'clock) | `-18.920` (hdr) / `-21.020` (cap/plug) | **`+1.520 mm` past M3 plane** | Share 3 o'clock clearance pocket / window with `UART` (`X ∈ [-9.5, +9.5], Z ∈ [+13.5, +19.0]`). |
| **`RESET` Button** (`4.5×4.5×5.0` tact) | `RESET` (6 o'clock left in rear view) | `[+13.745, +18.255]` (`4.510`) | `[-7.750, -2.250]` (`5.500`) | `(+16.000, -5.000)` | **`-19.500`** | **`0.000 mm` (EXACTLY FLUSH with M3 plane!)** | **CRITICAL:** Button tip sits at `Y = -19.500 mm`! A flat solid floor at `Y = -19.500` **will hold `RESET` permanently depressed** unless relieved by a pocket (`≥ 1.5 mm` deep) or open rear access hole! |
| **`BOOT` Button** (`4.5×4.5×5.0` tact) | `BOOT` (6 o'clock right in rear view) | `[+13.745, +18.255]` (`4.510`) | `[+2.250, +7.750]` (`5.500`) | `(+16.000, +5.000)` | **`-19.500`** | **`0.000 mm` (EXACTLY FLUSH with M3 plane!)** | **CRITICAL:** Same as `RESET` — MUST have `≥ 1.5 mm` relief or rear pinhole/finger window so `BOOT` is never pressed by the mounting plate! |
| **`PWR` LED** (SMD LED) | `PWR` | `[+12.675, +14.325]` | `[+4.643, +5.368]` | `(+13.500, +5.005)` | `-15.175` | `-4.325 mm` (recessed) | Clears solid floor by `4.33 mm`. |
| **Internal `14P FPC`** (`HC-FPC-05-20`) | Connects ribbon up to `Ø72 mm` Main PCB | `[-4.740, +5.840]` (`10.580`) | `[-20.500, -14.600]` (`5.900`) | `(+0.550, -17.550)` (9 o'clock) | `-16.500` | `-3.000 mm` (recessed) | Clears `Y = -19.500` floor by `3.00 mm` (ribbon arches **forward** `+Y` into neck, zero rearward protrusion). |

### 1.5 Cross-Check Against Sample `/home/debashish/Downloads/elecrow-2-1-rotatory-display-stand.stl`
De-rotating the sample STL by its `35.00°` display tilt angle revealed why the sample STL was modeled the way it was — and exposed **0.5–0.7 mm hand-measurement errors** in the sample STL's M3 hole pattern that we MUST NOT copy:
- **Sample STL Cup Dimensions:** `Ø49.00 mm ID` (`0.50 mm` radial clearance around `Ø48.00 mm` `PCB-A`), `Ø53.00 mm OD` (`2.00 mm` wall), **`14.00 mm` cup depth** (`W = -22.417` rim to `W = -36.417` inner floor), `2.00 mm` floor thickness (`W = -38.417` back face).
  - *Verification:* `14.00 mm` cup depth places the cup rim at `Y = -19.50 + 14.00 = -5.50 mm`, preserving a **`3.90 mm` plunge + rotation clearance gap** below the `Y = -1.60 mm` rear shell deck!
- **Sample STL M3 Hole Error (DO NOT COPY SAMPLE STL HOLE COORDS!):** The sample STL placed three `Ø4.00 mm` holes at hand-rounded `0.5 mm` coordinates `(+5.99, +0.50)`, `(-3.51, +5.00)`, `(-3.01, -5.50)` (`0.50–0.55 mm` off true `00-irad-21.stp` centers `(0.000, +5.950)`, `(-5.1529, -2.9750)`, `(+5.1529, -2.9750)`), forcing oversized `Ø4.0 mm` holes. Using the **exact `R = 5.9500 mm` equilateral triangle** from `00-irad-21.stp` lets us use precision **`Ø3.40 mm` M3 clearance holes** for dead-concentric alignment!
- **Sample STL Floor Cutouts:** Used three wide open windows at 12 o'clock (`USB-5V-IN` + `12P FPC`), 3 o'clock (`UART` + `I2C`), and 6 o'clock (`RESET` + `BOOT`), validating our exact collision analysis above (especially that `RESET` & `BOOT` sit flush at `Y = -19.500 mm` and `UART`/`I2C`/`USB-5V-IN` protrude past `Y = -19.500 mm`).

---

## 2. 7Semi USB-C Female Breakout (`MPN: CB-10112`) & Indian Breakout Tolerance Envelope

Measured directly from 7Semi's official 3D CAD assembly `7Semi_CB-10112_USB-C_Breakout.step` (plus cross-checked against Robu/Evelta generic 6-pin/16-pin breakouts):

### 2.1 Exact CAD Dimensions of 7Semi `CB-10112` (USB 2.0 Data + Power with 2 × `5.1 kΩ` CC Pull-Downs)
- **Pinout (`6 × 2.54 mm` pitch header along rear edge):** `VBUS, GND, CC1, CC2, D+, D-` (with **onboard `R1, R2` 0603 `5.1 kΩ` CC pull-down resistors** so smart USB-C PD/C-to-C hosts always supply 5V VBUS + USB 2.0 data!).
- **FR4 PCB Dimensions (`Solid 0`):**
  - **PCB Length (`X`, front-to-back):** **`20.0000 mm`** (`X = 0.0000` front edge to `X = 20.0000 mm` rear edge)
  - **PCB Width (`Y`, left-to-right):** **`16.0000 mm`** (`Y = -16.0000` to `0.0000 mm`, centerline `Y = -8.0000 mm`)
  - **PCB Thickness (`Z`):** **`1.6400 mm`** in CAD (`1.60 mm ± 0.10 mm` standard FR4)
- **Mounting Holes on `CB-10112`:** **NONE (`0` screw holes on PCB!)**
  - **CRITICAL DESIGN FINDING:** None of the compact 7Semi USB-C breakouts (`CB-10112` 6-pin, `CB-10115` 24-pin) have M2/M2.5 through-board screw holes — they only have the `6 × Ø1.0160 mm` header holes along the rear edge (`X = 17.9680 mm`, `2.0320 mm` from rear edge, centered symmetrically at `Y = -8.0000 ± {1.27, 3.81, 6.35} mm`) plus two `Ø0.7000 mm` receptacle locator pin holes at `X = 5.2608 mm`.
  - **Implication for Retainer Clamp Design:** The USB-C PCB retainer in HaloDial **MUST clamp the PCB perimeter & top surface** (cradle pocket capturing the `16.00 mm` width, front wall stopping the `X = 0.00 mm` PCB front shoulders on either side of the `8.94 mm` USB-C snout, rear ledge/rib stopping the `X = 20.00 mm` rear PCB edge against plug insertion force, and a top clamp bar fastened by **2 × M2.5 screws into M2.5 heat-set inserts placed outside the `16.00 mm` PCB width**, e.g. at **`22.0–24.0 mm` lateral pitch**!). Because plug insertion thrust (`~30–50 N`) is taken directly in compression by a solid printed rear stop behind `X = 20.00 mm` (with a relief notch/slot at `X = 16.5–19.5 mm` for top- or bottom-soldered 28–24 AWG wires!), there is **zero shear stress on solder joints** and zero dependence on PCB mounting holes!
- **USB-C Female Receptacle Shell (`Solid 22`, `J3`):**
  - **Front Snout Overhang Past Front PCB Edge (`X = 0.0000`):** **`1.1657 mm`** (`X_min = -1.1657 mm`; bringing total module length `PCB + overhang` to **`21.1657 mm`**, reported on 7Semi's website as `21 × 16 × 5.17 mm`).
  - **Front Oval Snout Cross-Section (at `X = -0.50 mm`):**
    - **Snout Width:** **`8.9400 mm`** (`Y = [-12.5041, -3.5641]`, center `Y = -8.0341 mm` — within `0.034 mm` of exact PCB centerline `-8.0000 mm`).
    - **Snout Height:** **`3.1600 mm`** (`Z = [+0.9095, +4.0695]`; standard USB-IF receptacle shell spec `8.94 × 3.26 mm ± 0.04 mm`).
    - **Snout Elevation Above PCB Top Surface (`Z = +0.8200`):** Bottom of oval sits **`+0.0895 mm`** above PCB top; center of oval sits **`+1.6695 mm`** above PCB top; top of oval sits **`+3.2495 mm`** above PCB top.
    - **Receptacle Body Rear Footprint (including SMD shield tabs):** `9.5800 mm` wide × `7.7082 mm` long (`X = -1.1657` to `+6.5425 mm`).
  - **0603 `5.1 kΩ` CC Resistors (`R1, R2` on PCB Top):** Sit at `X = [8.41, 9.35] mm`, `Z_top = +1.3800 mm` (`0.5600 mm` above PCB top) — leave `≥ 0.8 mm` clearance pocket under the top clamp bar over `X ∈ [0, 15.5] mm`, clamping down firmly on the bare PCB side rails or rear `X ∈ [10.0, 16.5] mm` zones!
  - **Recommended Enclosure Exterior USB-C Port Cutout & Wall Setback:**
    - **Thin Front Wall at Snout (`1.00–1.10 mm` local lip thickness):** With `1.17 mm` front overhang, a **`1.00 mm`** local front bezel lip around the USB-C snout puts the snout tip practically **flush (`+0.17 mm` proud / `0.00 mm` with `0.15 mm` gasket tolerance)** with the outer rear surface of the stand, AND recessing the outer surface around the port with a **`12.6 × 6.8 mm` stadium overmold counterbore** (`0.8–1.2 mm` deep) guarantees even thick third-party USB-C cable boots (`≤ 12.4 × 6.5 mm` USB-IF max overmold) click home 100% reliably!
    - **Snout Through-Aperture:** **`9.35 × 3.55 mm` stadium (full-round ends `R = 1.775 mm`)** (`+0.20 mm` per-side FDM clearance around `8.94 × 3.16–3.26 mm` metal shell).

### 2.2 Cross-Compatibility With Generic Indian USB-C Breakouts (Robu / Evelta)
| Breakout Variant (India Market) | PCB Width (`mm`) | PCB Length (`mm`) | PCB Thickness (`mm`) | Front Overhang (`mm`) | Screw Holes |
| :--- | :---: | :---: | :---: | :---: | :---: |
| **7Semi `CB-10112` (Primary Target, 6-pin + CC 5.1k)** | **`16.00`** | **`20.00`** (`21.17` OA) | `1.60–1.64` | **`1.17`** | None (`6 × 2.54 mm` hdr) |
| **Robu Red Type-C 6-Pin DIP Female Test Board** | **`14.20`** | **`21.60`** | `1.60` | `~1.2–1.5` | None (`6 × 2.54 mm` hdr) |
| **Generic Green 16P/6P Type-C Female Breakout** | `12.00–15.00` | `14.00–21.50` | `1.60` | `~1.2–1.6` | None or `2 × Ø2.0` |

- *Tolerance Design Tip:* Size the primary PCB cradle precisely for the **7Semi `CB-10112`** (`16.30 mm` pocket width × `20.25 mm` pocket length, `+0.15 mm/side` FDM slip fit) with external M2.5 clamp bosses at **`23.00 mm` center-to-center pitch** (`3.35 mm` outboard of the `16.30 mm` pocket walls). Any narrower `14.2 mm` Robu board can also drop in with a simple `1 mm` printed shim if ever substituted.

---

## 3. Ballast Steel Washers & Fastener Hardware Metrology

### 3.1 Off-the-Shelf Indian/ISO Metric Steel Washers (`ρ_steel = 7.85 g/cm³`)

Exact theoretical mass per washer computed via $m = \frac{\pi}{4}(OD^2 - ID^2) \cdot t \cdot 7.85 \times 10^{-3}\text{ g}$:

| Standard & Size | Nominal ID $d_1$ (`mm`) | Max ID (`mm`) | Nominal OD $d_2$ (`mm`) | Thickness $s$ (`mm`) | Steel Volume (`cm³`) | Exact Mass / Washer (`g`) | Practical Stack Options for **`130–160 g`** Ballast | Recommended Cavity Bore / Width (`mm`) |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: | :--- | :---: |
| **DIN 125A M20** *(Plain Flat)* | `21.00` | `21.33` | **`37.00`** | **`3.00`** | `2.1865` | **`17.16 g`** | • **8 pcs (`2 × 4` twin stacks) = `137.3 g`** (`12.0 mm` tall × `75 mm` span)<br>• **9 pcs (`3 × 3` or single) = `154.5 g`** (`27.0 mm` single / `9.0 mm` triple) | **`Ø38.00 mm`** bore (+ center **`Ø20.2 mm`** anti-rattle locating post!) |
| **DIN 125A M24** *(Plain Flat)* | `25.00` | `25.33` | **`44.00`** | **`4.00`** | `4.1186` | **`32.33 g`** | • **4 pcs (single stack) = `129.3 g`** (`16.0 mm` tall)<br>• **5 pcs (single stack) = `161.7 g`** (`20.0 mm` tall)<br>• **4 pcs (`2 × 2` twin stacks) = `129.3 g`** (`8.0 mm` tall × `89 mm` span) | **`Ø45.00 mm`** bore (+ center **`Ø24.2 mm`** anti-rattle locating post!) |
| **DIN 9021 M20** *(Fender / Large OD — **BEST COMPACT SINGLE-STACK!**)* | `22.00` | `22.52` | **`60.00`** | **`4.00`** | `9.7892` | **`76.85 g`** | • **2 pcs (single low-profile stack!) = `153.7 g`** at **only `8.00 mm` nominal stack height!** | **`Ø61.20 mm`** bore × **`8.80 mm` depth** (+ center **`Ø21.2 mm`** post + `1.0 mm` foam/TPU crush pad = **ZERO rattle!**) |
| **DIN 9021 M24** *(Fender / Large OD)* | `26.00` | `26.84` | **`72.00`** | **`5.00`** | `17.7029` | **`138.97 g`** | • **1 pc = `139.0 g`** at **only `5.00 mm` thickness!** | **`Ø73.20 mm`** bore × **`5.80 mm` depth** (+ center **`Ø25.2 mm`** post) |
| **Solid Mild Steel Disc (`Ø65 × 5 mm`)** *(Laser/lathe blank)* | `0.00` | — | **`65.00`** | **`5.00`** | `16.5916` | **`130.24 g`** | • **1 disc = `130.2 g`** (`Ø70 × 5 mm` = **`151.1 g`**) | `Ø66.00 mm` / `Ø71.00 mm` bore |

> **Hardware Recommendation for Zero-Rattle Base Ballast:**
> 1. **Option A (Ultra-low-profile cylindrical base, `≥ Ø76–85 mm` footprint):** **`2 × DIN 9021 M20` fender washers (`Ø60 × Ø22 × 4 mm`) = `153.7 g`** in a single **`Ø61.2 mm` × `8.8 mm` deep** pocket with an integral **`Ø21.2 mm` center boss** (through which a central base-plate screw or wiring channel can pass!) and a `0.8–1.0 mm` EVA/silicone/printed-spring axial pre-load gap so the bottom cover clamps the washers tight with zero rattle.
> 2. **Option B (Universal hardware-store compatibility if only standard `DIN 125A` washers are locally stocked):** If the cavity is **`Ø61.2 mm`** (or a stepped coaxial cavity **`Ø61.2 mm` upper / `Ø45.0 mm` or `Ø38.0 mm` dual-post**), note that **`5 × DIN 125A M24` (`Ø44 × 4 mm`, `20.0 mm` tall = `161.7 g`)** or **`8 × DIN 125A M20` (`2 × 4` stacks = `137.3 g`, `12.0 mm` tall in a `38.0 × 76.0 × 12.8 mm` racetrack cavity)** are universally stocked at every Indian fastener shop. Check base height & footprint envelope during CAD layout to pick `2 × DIN 9021 M20` (`Ø61.2 × 8.8 mm`, `153.7 g`) vs `8 × DIN 125A M20` twin-stack racetrack (`38.0 × 76.0 × 12.8 mm`, `137.3 g`)!

### 3.2 Heat-Set Inserts (`M2.5`) & Display Mounting Fasteners (`M3`)

#### A. `M2.5` Brass Heat-Set Inserts (for Base Cover & USB-C Retainer Clamp)
- **Standard Insert Size:** **`M2.5 × L4.0 × OD3.5 mm`** (or `OD3.6 mm` Indian knurled brass standard, e.g. 3DPrintronics / Robu).
- **Recommended FDM Printed Bore:**
  - **Entry chamfer / lead-in:** `Ø3.65 mm × 0.50 mm` deep (centers insert cleanly before soldering iron tip presses in).
  - **Main Melt Zone Bore:** **`Ø3.25 mm`** (for `OD 3.5 mm`) or **`Ø3.30 mm`** (universal sweet spot accommodating both `OD 3.5 mm` and `OD 3.6 mm` without over-overflow).
  - **Blind Relief Bore Below Insert:** `Ø2.70 mm` extending **`≥ 1.50–2.00 mm` deeper** than the `4.00 mm` insert (`total hole depth ≥ 5.80 mm`) to trap displaced molten plastic and allow screw tip over-travel.
- **Minimum Boss OD / Radial Wall Thickness:** **`Ø7.00 mm` minimum boss OD** (`1.85 mm` radial wall around `Ø3.30 mm` bore; **`Ø7.50 mm`** preferred where space allows = 4+ perimeters at `0.4 mm` nozzle).

#### B. `M3` Display Mounting Bolts & Washers (Bolting Stand into CrowPanel's `3 × M3X` Standoffs)
- **Critical Thread Engagement Calculation:**
  - CrowPanel's three `M3X` brass standoffs (`Solids 16, 17, 18`) have **`6.00 mm` usable female thread depth** (`Y = -19.50` to `-13.50 mm`, stopping against `Solid 4` stator plastic at `Y = -13.50 mm`).
  - **Target Thread Engagement inside `M3X`:** **`3.50 to 4.50 mm`** (`NEVER exceed 5.50 mm` protruding past the stand's inner cup floor `Y = -19.50 mm`, or the bolt will bottom out before clamping!).
  - Example: With a **`3.00 mm` thick mounting flange** + **`0.50 mm` M3 DIN 125A washer** (`3.50 mm` stack), a standard **`M3 × 8 mm` screw** gives **`8.0 - 3.5 = 4.50 mm` thread engagement** (ideal!). Without a washer, **`M3 × 6 mm`** through a **`2.20–2.50 mm` flange** gives **`3.50–3.80 mm` engagement** (also ideal!).
- **M3 Screw Head & Washer Dimensions (note tight `10.3057 mm` pairwise center-to-center spacing on `R = 5.9500 mm` BCD!):**
  - *Crucial Spatial Constraint:* Because the three M3 holes are only **`10.3057 mm` apart center-to-center**, any counterbore around each screw head **MUST have `OD ≤ 9.00 mm`** (otherwise adjacent counterbores merge — or merge all three into a single **`Ø22.0 mm` central recessed tri-lobe / circular bolt pocket** on the back of the cup floor!).
  - **DIN 912 / ISO 4762 (M3 Socket Head Cap Screw — Recommended):** Head OD $d_k = 5.50\text{ mm}$ (`max 5.68 mm`), Head Height $k = 3.00\text{ mm}$, `2.5 mm` hex key, **Counterbore: `Ø6.20–6.50 mm`**.
  - **ISO 7380-1 (M3 Button Head Hex):** Head OD $d_k = 5.70\text{ mm}$, Head Height $k = 1.65\text{ mm}$, `2.0 mm` hex key, **Counterbore: `Ø6.40 mm`**.
  - **DIN 7985 / ISO 7045 (M3 Pan Head Phillips):** Head OD $d_k = 6.00\text{ mm}$, Head Height $k = 2.40\text{ mm}$, PH1, **Counterbore: `Ø6.60 mm`**.
  - **DIN 125A M3 Flat Washer:** ID `3.20 mm`, **OD `7.00 mm`**, Thickness **`0.50 mm`** (fits cleanly inside `10.31 mm` center spacing with `3.31 mm` clearance between adjacent washers; if used inside individual counterbores, use **`Ø7.60 mm`** counterbore or a unified central recess).
  - **Recommended Stand Through-Hole Diameter for `3 × M3`:** **`Ø3.40 mm`** (ISO 273 medium-close FDM clearance — centers smoothly on the exact `R = 5.9500 mm` equilateral triangle without slop).
