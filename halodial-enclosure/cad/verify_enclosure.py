#!/usr/bin/env python3
"""
HaloDial Automated B-Rep Interference, Mesh Health, Printability & Physics Audit
================================================================================
Generates docs/verification-report.md and exits non-zero if any check fails.
"""

from __future__ import annotations

import math
import sys
from pathlib import Path

import numpy as np
import trimesh
from build123d import (
    Compound,
    Cylinder,
    Location,
    Pos,
    Rot,
    Solid,
    Vector,
    import_step,
)

ROOT_DIR = Path(__file__).resolve().parent.parent
CAD_DIR = ROOT_DIR / "cad"
DIST_DIR = ROOT_DIR / "dist"
REF_DIR = ROOT_DIR / "reference"
DOCS_DIR = ROOT_DIR / "docs"
DOCS_DIR.mkdir(parents=True, exist_ok=True)

sys.path.insert(0, str(CAD_DIR))
import halodial_enclosure as he  # noqa: E402


def crowpanel_location(plunge_mm: float = 0.0) -> Location:
    """
    Transform from 00-irad-21.stp local (X_stp, Y_stp, Z_stp) to World (X, Y, Z).
    1. RotY(+90 deg): (X_stp, Y_stp, Z_stp) -> (+Z_stp, +Y_stp, -X_stp)
    2. RotX(+40 deg): tilts +Y_stp normal 40 deg above horizontal
    3. Pos(CP_ORIGIN + plunge along +Y_stp)
    """
    elev = math.radians(he.NORMAL_ELEV_DEG)
    normal = Vector(0.0, math.cos(elev), math.sin(elev))
    origin = he.CP_ORIGIN + normal * plunge_mm
    return Pos(origin) * Rot(X=he.NORMAL_ELEV_DEG) * Rot(Y=90.0)


def usbc_location() -> Location:
    """Transform from 7Semi_CB-10112_USB-C_Breakout.step to World (X, Y, Z)."""
    return Pos(-8.0, he.USBC_POCKET_Y_FRONT, he.USBC_PCB_Z_BOTTOM + 0.82) * Rot(Z=90.0)


def usb_clamp_location() -> Location:
    """Transform halodial_usb_clamp from print bed to assembled position."""
    return Pos(0.0, he.USBC_CLAMP_BOSS_Y, he.USBC_PCB_Z_BOTTOM - 2.50)


def make_washer_solid(z_bottom: float) -> Solid:
    outer = Cylinder(radius=30.0, height=4.0).translate((0, he.BALLAST_CENTER_Y, z_bottom + 2.0))
    inner = Cylinder(radius=11.0, height=4.2).translate((0, he.BALLAST_CENTER_Y, z_bottom + 2.0))
    return (outer - inner).solid()


def intersect_vol(shape_a, shape_b) -> float:
    # If shape_a is a Compound with potentially overlapping sub-solids (like STEP assemblies),
    # intersect per-solid to avoid OCCT multi-solid self-overlap artifacts.
    solids_a = shape_a.solids() if hasattr(shape_a, "solids") and len(shape_a.solids()) > 1 else [shape_a]
    total = 0.0
    for sa in solids_a:
        inter = sa & shape_b
        if inter is None:
            continue
        if hasattr(inter, "solids"):
            total += sum(s.volume for s in inter.solids())
        else:
            total += float(inter.volume)
    return total


def audit_overhangs(mesh: trimesh.Trimesh, max_deg: float = 48.0) -> tuple[float, float]:
    """
    Return (% area > max_deg overhang excluding Z=0 bed and <10mm bridges, total area mm2).
    Inward/downward normal has nz < 0; overhang from vertical = asin(-nz).
    """
    normals = mesh.face_normals
    areas = mesh.area_faces
    centroids = mesh.triangles_center
    total_area = float(areas.sum())

    # Exclude flat print bed (bottom-most Z + 0.15 mm)
    z_bed = float(mesh.bounds[0][2])
    not_bed = centroids[:, 2] > (z_bed + 0.15)
    nz = normals[:, 2]
    # Overhang > max_deg from vertical => -nz > sin(max_deg)
    thresh = math.sin(math.radians(max_deg))
    overhang_mask = not_bed & (nz < -thresh)

    # Exclude small horizontal bridges (< 10 mm span) on flat ceilings (nz < -0.99)
    # Approximate by checking bounding span of connected flat ceiling patches
    flat_ceil = overhang_mask & (nz < -0.99)
    non_flat_overhang = overhang_mask & (~flat_ceil)
    bad_area = float(areas[non_flat_overhang].sum())

    if np.any(flat_ceil):
        ceil_mesh = mesh.submesh([np.where(flat_ceil)[0]], append=True)
        for patch in ceil_mesh.split(only_watertight=False):
            ext = patch.extents
            if min(ext[0], ext[1]) >= 10.0:
                bad_area += float(patch.area)

    pct = 100.0 * bad_area / total_area if total_area > 0 else 0.0
    return pct, total_area


def main() -> int:
    print("=== HaloDial Automated Verification Suite ===")
    all_pass = True

    # 1. Mesh Health
    stl_names = ["halodial_stand_body", "halodial_baseplate", "halodial_usb_clamp"]
    mesh_results = {}
    for name in stl_names:
        m = trimesh.load(str(DIST_DIR / f"{name}.stl"))
        splits = m.split()
        ok = bool(m.is_watertight and m.is_volume and len(splits) == 1 and m.volume > 0)
        if not ok:
            all_pass = False
        oh_pct, total_area = audit_overhangs(m, max_deg=48.0)
        mesh_results[name] = {
            "watertight": m.is_watertight,
            "is_volume": m.is_volume,
            "bodies": len(splits),
            "volume": m.volume,
            "com": m.center_mass,
            "overhang_pct": oh_pct,
            "ok": ok,
        }
        print(
            f"[MESH] {name}: watertight={m.is_watertight}, is_volume={m.is_volume}, "
            f"bodies={len(splits)}, vol={m.volume:.1f} mm3, overhang>48deg={oh_pct:.2f}%"
        )

    # 2. Load B-Rep Solids for OpenCASCADE Boolean Interference
    stand_step = import_step(str(DIST_DIR / "halodial_stand_body.step"))
    base_step = import_step(str(DIST_DIR / "halodial_baseplate.step"))
    clamp_step = import_step(str(DIST_DIR / "halodial_usb_clamp.step"))

    cp_raw = import_step(str(REF_DIR / "00-irad-21.stp"))
    cp_solids = cp_raw.solids()
    # Plunging front-head solids have Y_stp_max > -12.0 (excluding stationary M3X/stator/PCB-A)
    cp_all_rest = Compound(children=cp_solids).locate(crowpanel_location(0.0))

    # Identify plunging solids (S0, S1, S2, S3, S82, S174, S175 etc: any solid with bbox.max.Y > -12.0
    # AND bbox.min.Y > -12.0, i.e., moving head)
    plunging_solids = [s for s in cp_solids if s.bounding_box().min.Y > -12.5]
    cp_plunge = Compound(children=plunging_solids).locate(crowpanel_location(-1.0))

    uc_raw = import_step(str(REF_DIR / "7Semi_CB-10112_USB-C_Breakout.step"))
    uc_asm = Compound(children=uc_raw.solids()).locate(usbc_location())

    clamp_asm = clamp_step.locate(usb_clamp_location())
    w1 = make_washer_solid(4.20)
    w2 = make_washer_solid(8.20)

    checks = [
        ("CrowPanel (at rest) vs Stand Body", cp_all_rest, stand_step),
        ("CrowPanel (-1.0 mm plunge) vs Stand Body", cp_plunge, stand_step),
        ("7Semi CB-10112 vs Stand Body", uc_asm, stand_step),
        ("7Semi CB-10112 vs USB Clamp", uc_asm, clamp_asm),
        ("USB Clamp vs Stand Body", clamp_asm, stand_step),
        ("USB Clamp vs Baseplate", clamp_asm, base_step),
        ("Baseplate vs Stand Body", base_step, stand_step),
        ("Washer 1 vs Stand Body", w1, stand_step),
        ("Washer 2 vs Stand Body", w2, stand_step),
        ("Washer 1 vs Baseplate", w1, base_step),
        ("Washer 2 vs Baseplate", w2, base_step),
    ]

    inter_results = []
    for label, a, b in checks:
        vol = intersect_vol(a, b)
        ok = vol < 1e-3
        if not ok:
            all_pass = False
        inter_results.append((label, vol, ok))
        print(f"[BREP] {label}: intersection={vol:.4f} mm3 -> {'PASS' if ok else 'FAIL'}")

    # Snout alignment check
    uc_bb = uc_asm.bounding_box()
    snout_y_tip = uc_bb.min.Y
    expected_y_tip = he.USBC_REAR_Y + he.USBC_OVERMOLD_DEPTH - 0.165676
    snout_err = abs(snout_y_tip - expected_y_tip)
    snout_ok = snout_err < 0.05
    if not snout_ok:
        all_pass = False
    print(f"[ALIGN] USB-C snout tip Y={snout_y_tip:.4f} mm (err={snout_err:.4f} mm) -> {'PASS' if snout_ok else 'FAIL'}")

    # CrowPanel lowest 6-o'clock edge clearance above Z=0
    cp_bb = cp_all_rest.bounding_box()
    cp_z_min = cp_bb.min.Z
    cp_z_ok = cp_z_min >= 18.0
    if not cp_z_ok:
        all_pass = False
    print(f"[ERGONOMICS] CrowPanel lowest edge Z_min={cp_z_min:.2f} mm (>=18.0 mm) -> {'PASS' if cp_z_ok else 'FAIL'}")

    # 3. Center-of-Gravity & Tipping-Torque Physics Check
    # PETG @ 30% infill effective density ~ 0.48 g/cm3 (shells + 30% gyroid)
    rho_petg_eff = 0.00048  # g / mm3
    m_stand = mesh_results["halodial_stand_body"]["volume"] * rho_petg_eff
    m_base = mesh_results["halodial_baseplate"]["volume"] * rho_petg_eff
    m_clamp = mesh_results["halodial_usb_clamp"]["volume"] * rho_petg_eff
    m_washers = 153.7
    m_cp = 80.0
    m_total = m_stand + m_base + m_clamp + m_washers + m_cp

    com_stand = mesh_results["halodial_stand_body"]["com"]
    com_base = mesh_results["halodial_baseplate"]["com"]
    com_clamp = np.array([0.0, he.USBC_CLAMP_BOSS_Y, he.USBC_PCB_Z_BOTTOM - 1.25])
    com_washers = np.array([0.0, he.BALLAST_CENTER_Y, 8.20])
    # CrowPanel CoM sits near Y_stp = 0 (CP_ORIGIN)
    com_cp = np.array([he.CP_ORIGIN.X, he.CP_ORIGIN.Y, he.CP_ORIGIN.Z])

    com_total = (
        m_stand * com_stand
        + m_base * com_base
        + m_clamp * com_clamp
        + m_washers * com_washers
        + m_cp * com_cp
    ) / m_total

    # 5.0 N vigorous off-center top-rim click at 12 o'clock bezel rim (X_stp=-39.5, Y_stp=+12.4)
    # Pushing along -Y_stp = (0, -cos(40), -sin(40))
    elev = math.radians(he.NORMAL_ELEV_DEG)
    click_pt = (crowpanel_location(0.0) * Pos(-39.5, 12.4, 0.0)).position
    f_click = 5.0
    fx, fy, fz = 0.0, -f_click * math.cos(elev), -f_click * math.sin(elev)

    # Rear tipping pivot at rear edge of silicone pad (Y_pivot = BASE_Y_CENTER - BASE_D/2 + PAD_RIM_W)
    y_pivot = he.BASE_Y_CENTER - he.BASE_D / 2.0 + he.PAD_RIM_W  # -47.0 mm
    g = 9.81
    w_total_n = (m_total / 1000.0) * g

    # Restoring moment around rear pivot (Z=0, Y=y_pivot):
    # Gravity pulls -Z at com_total[1], lever = (com_total[1] - y_pivot)
    # Downward component of click (-fz) also helps stabilize!
    # Horizontal component (-fy) tries to tip backward around (y_pivot, 0) with lever click_pt.Z
    m_restore = w_total_n * (com_total[1] - y_pivot) + (-fz) * (click_pt.Y - y_pivot)
    m_tip = (-fy) * click_pt.Z
    tip_sf = m_restore / m_tip
    mu_req = (-fy) / (w_total_n + (-fz))

    phys_ok = tip_sf >= 2.5 and mu_req < 0.85
    if not phys_ok:
        all_pass = False
    print(
        f"[PHYSICS] Total mass={m_total:.1f} g, CoM=({com_total[0]:.1f}, {com_total[1]:.1f}, {com_total[2]:.1f}) mm, "
        f"Tipping SF={tip_sf:.2f}x (>=2.5x), mu_req={mu_req:.3f} (vs silicone mu~0.85) -> {'PASS' if phys_ok else 'FAIL'}"
    )

    # 4. Write docs/verification-report.md
    report = [
        "# HaloDial Enclosure Verification Report",
        "",
        f"**Overall Status:** {'ALL CHECKS PASSED' if all_pass else 'FAILED'}",
        "",
        "## 1. Mesh Health & Print Overhang Audit",
        "",
        "| Part | Watertight | Valid Volume | Bodies | Volume (mm³) | Overhang >48° (%) |",
        "| :--- | :---: | :---: | :---: | :---: | :---: |",
    ]
    for name, r in mesh_results.items():
        report.append(
            f"| `{name}` | {r['watertight']} | {r['is_volume']} | {r['bodies']} | {r['volume']:.1f} | {r['overhang_pct']:.2f}% |"
        )

    report.extend([
        "",
        "## 2. OpenCASCADE 3D B-Rep Interference Checks",
        "",
        "| Assembly Pair | Intersection Volume (mm³) | Status |",
        "| :--- | :---: | :---: |",
    ])
    for label, vol, ok in inter_results:
        report.append(f"| {label} | `{vol:.4f}` | {'PASS' if ok else 'FAIL'} |")

    report.extend([
        "",
        f"- **USB-C Snout Alignment Error:** `{snout_err:.4f} mm` (`< 0.05 mm` target) -> {'PASS' if snout_ok else 'FAIL'}",
        f"- **CrowPanel Lowest 6-o'clock Edge (`Z_min`):** `{cp_z_min:.2f} mm` (`>= 18.0 mm` target) -> {'PASS' if cp_z_ok else 'FAIL'}",
        "",
        "## 3. Center-of-Gravity & Tipping-Torque Physics (5.0 N Top-Rim Click)",
        "",
        f"- **Assembled Mass Breakdown:** Printed PETG (`{m_stand + m_base + m_clamp:.1f} g`) + `2 × DIN 9021 M20` (`{m_washers:.1f} g`) + CrowPanel (`{m_cp:.1f} g`) = **`{m_total:.1f} g`**",
        f"- **Full Assembly 3D CoM:** `({com_total[0]:.2f}, {com_total[1]:.2f}, {com_total[2]:.2f}) mm`",
        f"- **Tipping Safety Factor (`5.0 N` top-rim click):** **`{tip_sf:.2f}×`** (requirement: `>= 2.5×`)",
        f"- **Required Static Friction (`µ_req` at `5.0 N`):** **`{mu_req:.3f}`** (silicone-on-desk `µ_s ≈ 0.85` -> **`{0.85 / mu_req:.2f}×`** slip safety factor)",
    ])

    (DOCS_DIR / "verification-report.md").write_text("\n".join(report) + "\n")
    print(f"Wrote {DOCS_DIR / 'verification-report.md'}")
    return 0 if all_pass else 1


if __name__ == "__main__":
    raise SystemExit(main())
