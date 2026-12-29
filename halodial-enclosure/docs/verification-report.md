# HaloDial Enclosure Verification Report

**Overall Status:** ALL CHECKS PASSED

## 1. Mesh Health & Print Overhang Audit

| Part | Watertight | Valid Volume | Bodies | Volume (mm³) | Overhang >48° (%) |
| :--- | :---: | :---: | :---: | :---: | :---: |
| `halodial_stand_body` | True | True | 1 | 149957.6 | 0.84% |
| `halodial_baseplate` | True | True | 1 | 36956.2 | 0.00% |
| `halodial_usb_clamp` | True | True | 1 | 1108.3 | 0.00% |

## 2. OpenCASCADE 3D B-Rep Interference Checks

| Assembly Pair | Intersection Volume (mm³) | Status |
| :--- | :---: | :---: |
| CrowPanel (at rest) vs Stand Body | `0.0000` | PASS |
| CrowPanel (-1.0 mm plunge) vs Stand Body | `0.0000` | PASS |
| 7Semi CB-10112 vs Stand Body | `0.0000` | PASS |
| 7Semi CB-10112 vs USB Clamp | `0.0000` | PASS |
| USB Clamp vs Stand Body | `0.0000` | PASS |
| USB Clamp vs Baseplate | `0.0000` | PASS |
| Baseplate vs Stand Body | `0.0000` | PASS |
| Washer 1 vs Stand Body | `0.0000` | PASS |
| Washer 2 vs Stand Body | `0.0000` | PASS |
| Washer 1 vs Baseplate | `0.0000` | PASS |
| Washer 2 vs Baseplate | `0.0000` | PASS |

- **USB-C Snout Alignment Error:** `0.0000 mm` (`< 0.05 mm` target) -> PASS
- **CrowPanel Lowest 6-o'clock Edge (`Z_min`):** `18.88 mm` (`>= 18.0 mm` target) -> PASS

## 3. Center-of-Gravity & Tipping-Torque Physics (5.0 N Top-Rim Click)

- **Assembled Mass Breakdown:** Printed PETG (`90.3 g`) + `2 × DIN 9021 M20` (`153.7 g`) + CrowPanel (`80.0 g`) = **`324.0 g`**
- **Full Assembly 3D CoM:** `(-0.02, -1.74, 18.76) mm`
- **Tipping Safety Factor (`5.0 N` top-rim click):** **`2.55×`** (requirement: `>= 2.5×`)
- **Required Static Friction (`µ_req` at `5.0 N`):** **`0.485`** (silicone-on-desk `µ_s ≈ 0.85` -> **`1.75×`** slip safety factor)
