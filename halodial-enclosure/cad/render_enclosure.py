#!/usr/bin/env python3
"""
HaloDial High-Resolution Engineering Visual Renderer
=====================================================
Generates:
  1. renders/01_assembled_hero_4view.png
  2. renders/02_midplane_cross_section.png
  3. renders/03_exploded_assembly_and_print_bed.png
"""

from __future__ import annotations

import math
import sys
from pathlib import Path

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
from matplotlib.collections import PolyCollection
import numpy as np
import trimesh
from build123d import import_step, export_stl, Compound

ROOT_DIR = Path(__file__).resolve().parent.parent
CAD_DIR = ROOT_DIR / "cad"
DIST_DIR = ROOT_DIR / "dist"
REF_DIR = ROOT_DIR / "reference"
RENDERS_DIR = ROOT_DIR / "renders"
RENDERS_DIR.mkdir(parents=True, exist_ok=True)

sys.path.insert(0, str(CAD_DIR))
import halodial_enclosure as he  # noqa: E402
import verify_enclosure as ve  # noqa: E402


def load_assembled_meshes() -> dict[str, tuple[trimesh.Trimesh, tuple[float, float, float]]]:
    stand = trimesh.load(str(DIST_DIR / "halodial_stand_body.stl"))
    base = trimesh.load(str(DIST_DIR / "halodial_baseplate.stl"))
    clamp = trimesh.load(str(DIST_DIR / "halodial_usb_clamp.stl"))
    clamp.apply_translation([0.0, he.USBC_CLAMP_BOSS_Y, he.USBC_PCB_Z_BOTTOM - 2.50])

    # CrowPanel reference STL transformed into world frame
    cp = trimesh.load(str(REF_DIR / "crowpanel_21_reference.stl"))
    mat_y90 = trimesh.transformations.rotation_matrix(math.radians(90.0), [0, 1, 0])
    mat_x48 = trimesh.transformations.rotation_matrix(math.radians(he.NORMAL_ELEV_DEG), [1, 0, 0])
    mat_tr = trimesh.transformations.translation_matrix([he.CP_ORIGIN.X, he.CP_ORIGIN.Y, he.CP_ORIGIN.Z])
    cp.apply_transform(mat_tr @ mat_x48 @ mat_y90)

    # 2 x DIN 9021 M20 washers
    w1 = trimesh.creation.annulus(r_min=11.0, r_max=30.0, height=4.0, sections=64)
    w1.apply_translation([0.0, he.BALLAST_CENTER_Y, 6.20])
    w2 = trimesh.creation.annulus(r_min=11.0, r_max=30.0, height=4.0, sections=64)
    w2.apply_translation([0.0, he.BALLAST_CENTER_Y, 10.20])

    # 7Semi CB-10112 USB-C Breakout (export temp STL from STEP if needed)
    uc_stl = DIST_DIR / "_tmp_usbc.stl"
    uc_raw = import_step(str(REF_DIR / "7Semi_CB-10112_USB-C_Breakout.step"))
    uc_asm = Compound(children=uc_raw.solids()).locate(ve.usbc_location())
    export_stl(uc_asm, str(uc_stl), tolerance=0.05, angular_tolerance=0.2)
    uc = trimesh.load(str(uc_stl))
    uc_stl.unlink(missing_ok=True)

    return {
        "stand": (stand, (0.20, 0.24, 0.30)),
        "base": (base, (0.35, 0.40, 0.46)),
        "clamp": (clamp, (0.85, 0.45, 0.15)),
        "cp": (cp, (0.14, 0.15, 0.18)),
        "w1": (w1, (0.65, 0.68, 0.72)),
        "w2": (w2, (0.58, 0.61, 0.65)),
        "usbc": (uc, (0.10, 0.55, 0.32)),
    }


def render_meshes_shaded(
    ax: plt.Axes,
    items: list[tuple[trimesh.Trimesh, tuple[float, float, float]]],
    azim_deg: float,
    elev_deg: float,
    title: str = "",
) -> None:
    az = math.radians(azim_deg)
    el = math.radians(elev_deg)
    # Camera view basis: cam_dir points FROM origin TO camera
    cam_dir = np.array([math.cos(el) * math.cos(az), math.cos(el) * math.sin(az), math.sin(el)])
    right = np.array([-math.sin(az), math.cos(az), 0.0])
    up = np.cross(cam_dir, right)
    light_dir = cam_dir * 0.7 + up * 0.5 + right * 0.3
    light_dir /= np.linalg.norm(light_dir)

    all_polys = []
    all_colors = []
    all_depths = []

    for mesh, base_rgb in items:
        verts = mesh.vertices
        faces = mesh.faces
        normals = mesh.face_normals
        # Backface cull
        facing = normals @ cam_dir
        vis = facing > -0.05
        if not np.any(vis):
            continue
        f_vis = faces[vis]
        n_vis = normals[vis]

        tri_v = verts[f_vis]  # (N, 3, 3)
        proj_x = tri_v @ right
        proj_y = tri_v @ up
        depth = (tri_v @ cam_dir).mean(axis=1)

        # Lambert + ambient shading
        diff = np.clip(n_vis @ light_dir, 0.0, 1.0)
        shade = 0.28 + 0.72 * diff
        rgb = np.clip(np.outer(shade, base_rgb), 0.0, 1.0)

        polys = np.stack([proj_x, proj_y], axis=-1)
        all_polys.append(polys)
        all_colors.append(rgb)
        all_depths.append(depth)

    polys_cat = np.concatenate(all_polys, axis=0)
    colors_cat = np.concatenate(all_colors, axis=0)
    depths_cat = np.concatenate(all_depths, axis=0)

    order = np.argsort(depths_cat)
    pc = PolyCollection(
        polys_cat[order],
        facecolors=colors_cat[order],
        edgecolors="none",
        antialiaseds=False,
    )
    ax.add_collection(pc)
    xs = polys_cat[:, :, 0]
    ys = polys_cat[:, :, 1]
    pad = 8.0
    ax.set_xlim(xs.min() - pad, xs.max() + pad)
    ax.set_ylim(ys.min() - pad, ys.max() + pad)
    ax.set_aspect("equal")
    ax.axis("off")
    if title:
        ax.set_title(title, fontsize=11, fontweight="bold", pad=6)


def render_01_hero_4view(parts: dict) -> None:
    fig, axes = plt.subplots(2, 2, figsize=(14, 11), dpi=180, facecolor="#F7F8FA")
    items = [parts["base"], parts["stand"], parts["cp"], parts["usbc"]]
    render_meshes_shaded(axes[0, 0], items, azim_deg=38, elev_deg=24, title="Front-Right Isometric (42° Glass Tilt)")
    render_meshes_shaded(axes[0, 1], items, azim_deg=-142, elev_deg=22, title="Rear-Left Isometric (USB-C & Sim-Pin Access)")
    render_meshes_shaded(axes[1, 0], items, azim_deg=0, elev_deg=0, title="Right Side Profile (18.88 mm Finger Clearance)")
    render_meshes_shaded(axes[1, 1], items, azim_deg=90, elev_deg=12, title="Front Elevation (88 x 154 mm Plinth)")

    fig.suptitle(
        "HaloDial Desk Enclosure — Assembled 4-View Engineering Render",
        fontsize=15,
        fontweight="bold",
        y=0.97,
    )
    plt.tight_layout(rect=[0, 0, 1, 0.94])
    out = RENDERS_DIR / "01_assembled_hero_4view.png"
    fig.savefig(out, dpi=180)
    plt.close(fig)
    print(f"Saved {out}")


def render_02_cross_section(parts: dict) -> None:
    fig, ax = plt.subplots(figsize=(13, 8.5), dpi=180, facecolor="#FFFFFF")

    section_specs = [
        ("stand", "#2F3B4C", "Stand Body (PETG)"),
        ("base", "#6E7B8B", "Baseplate + Pad Recess"),
        ("w1", "#B0B8C2", "2x DIN 9021 M20 Ballast (153.7 g)"),
        ("w2", "#9AA3AE", None),
        ("usbc", "#1B8A4B", "7Semi CB-10112 USB-C"),
        ("clamp", "#D97228", "USB-C Clamp + Strain Relief"),
        ("cp", "#1E2228", "CrowPanel 2.1\" (00-irad-21.stp)"),
    ]

    plane_origin = np.array([0.0, 0.0, 0.0])
    plane_normal = np.array([1.0, 0.0, 0.0])  # Sagittal X = 0

    for key, color, label in section_specs:
        mesh, _ = parts[key]
        sec = mesh.section(plane_origin=plane_origin, plane_normal=plane_normal)
        if sec is None:
            continue
        first = True
        for entity in sec.entities:
            pts = sec.vertices[entity.points]
            ys = pts[:, 1]
            zs = pts[:, 2]
            ax.plot(ys, zs, color=color, linewidth=1.8, label=label if first else None)
            first = False

    ax.axhline(0.0, color="#444444", linestyle="--", linewidth=1.0, label="Desk Surface (Z = 0)")
    ax.annotate("USB-C Flush Port\n(Y = -103.1 mm)", xy=(-103, 9.8), xytext=(-102, 26),
                arrowprops=dict(arrowstyle="->", color="#1B8A4B"), fontsize=9, fontweight="bold", color="#1B8A4B")
    ax.annotate("2x M20 Ballast\n(153.7 g)", xy=(0, 8.2), xytext=(-38, 42),
                arrowprops=dict(arrowstyle="->", color="#555555"), fontsize=9, fontweight="bold", color="#444444")
    ax.annotate("3.90 mm Plunge Gap\n& Ø55.4 Collar", xy=(25, 33), xytext=(36, 18),
                arrowprops=dict(arrowstyle="->", color="#2F3B4C"), fontsize=9, fontweight="bold", color="#2F3B4C")

    ax.set_xlabel("Y (mm) — Rear (-Y) to Front (+Y)", fontsize=11)
    ax.set_ylabel("Z (mm) — Height above Desk", fontsize=11)
    ax.set_title("HaloDial Sagittal Midplane Cross-Section (X = 0)", fontsize=14, fontweight="bold")
    ax.set_aspect("equal")
    ax.grid(True, linestyle=":", alpha=0.5)
    ax.legend(loc="upper left", fontsize=9, framealpha=0.95)
    plt.tight_layout()
    out = RENDERS_DIR / "02_midplane_cross_section.png"
    fig.savefig(out, dpi=180)
    plt.close(fig)
    print(f"Saved {out}")


def render_03_exploded_and_bed(parts: dict) -> None:
    fig, axes = plt.subplots(1, 2, figsize=(15, 7.5), dpi=180, facecolor="#F7F8FA")

    # Left: Exploded Assembly
    exploded = []
    for key, dz, dy in [
        ("base", -22.0, 0.0),
        ("w1", -10.0, 0.0),
        ("w2", -2.0, 0.0),
        ("clamp", -14.0, 0.0),
        ("usbc", -4.0, 0.0),
        ("stand", 10.0, 0.0),
        ("cp", 34.0, 22.0),
    ]:
        m, col = parts[key]
        mc = m.copy()
        mc.apply_translation([0.0, dy, dz])
        exploded.append((mc, col))
    render_meshes_shaded(axes[0], exploded, azim_deg=35, elev_deg=22, title="Exploded 7-Component Assembly")

    # Right: Flat Zero-Support Print Bed Layout
    stand_bed = parts["stand"][0].copy()
    stand_bed.apply_translation([0.0, 0.0, -he.BASEPLATE_THK])
    base_bed = parts["base"][0].copy()
    base_bed.apply_translation([95.0, 0.0, 0.0])
    clamp_bed = trimesh.load(str(DIST_DIR / "halodial_usb_clamp.stl"))
    clamp_bed.apply_translation([95.0, 95.0, 0.0])
    bed_items = [
        (stand_bed, parts["stand"][1]),
        (base_bed, parts["base"][1]),
        (clamp_bed, parts["clamp"][1]),
    ]
    render_meshes_shaded(axes[1], bed_items, azim_deg=45, elev_deg=35, title="Zero-Support Print Bed Layout (Z = 0)")

    fig.suptitle(
        "HaloDial — Exploded Assembly & Support-Free Print Bed Layout",
        fontsize=15,
        fontweight="bold",
        y=0.97,
    )
    plt.tight_layout(rect=[0, 0, 1, 0.93])
    out = RENDERS_DIR / "03_exploded_assembly_and_print_bed.png"
    fig.savefig(out, dpi=180)
    plt.close(fig)
    print(f"Saved {out}")


def main():
    parts = load_assembled_meshes()
    render_01_hero_4view(parts)
    render_02_cross_section(parts)
    render_03_exploded_and_bed(parts)


if __name__ == "__main__":
    main()
