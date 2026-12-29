#!/usr/bin/env python3
"""
HaloDial Parametric B-Rep CAD Generator (CERN-OHL-P v2)
=======================================================
Generates the 3-part, 100% support-free, weighted ergonomic desk enclosure
for the Elecrow CrowPanel 2.1" Rotary Display (SKU: DHE03921D) and
7Semi CB-10112 USB-C Female Breakout.

Outputs (in dist/):
  - halodial_stand_body.step / .stl
  - halodial_baseplate.step / .stl
  - halodial_usb_clamp.step / .stl
  - halodial_enclosure_all.3mf (multi-part print-bed / assembly)
"""

from __future__ import annotations

import math
from pathlib import Path
import trimesh
from build123d import (
    BuildPart,
    BuildSketch,
    Circle,
    Locations,
    Mode,
    Plane,
    Rectangle,
    RectangleRounded,
    SlotOverall,
    Vector,
    extrude,
    export_step,
    export_stl,
    loft,
)

# ==============================================================================
# Paths
# ==============================================================================
ROOT_DIR = Path(__file__).resolve().parent.parent
DIST_DIR = ROOT_DIR / "dist"
DIST_DIR.mkdir(parents=True, exist_ok=True)

# ==============================================================================
# Parametric Design Constants (mm & degrees)
# ==============================================================================

# --- Ergonomic Display Placement ---
# Screen glass tilted 42.0 deg from horizontal -> display normal 48.0 deg above horizontal
# Directs 5.0 N top-rim push line-of-action cleanly inside the weighted base (>= 2.5x SF)
GLASS_TILT_DEG = 42.0
NORMAL_ELEV_DEG = 90.0 - GLASS_TILT_DEG  # 48.0 deg

# CrowPanel origin (0,0,0 in 00-irad-21.stp) in World Frame:
#   +Z = UP, Z=0 = desk surface (baseplate bottom)
#   +Y = FORWARD (toward user), -Y = REARWARD (toward USB-C)
#   +X = RIGHT in rear view (LEFT in front view)
CP_ORIGIN = Vector(0.0, 22.0, 46.5)

# --- CrowPanel 2.1" Metrology (00-irad-21.stp) ---
CP_PCB_A_DIA = 48.00
CP_M3_DATUM_Y = -19.5000
CP_M3_BCD_R = 5.9500
CP_M3_COORDS_STP = [
    (0.0000, +5.9500),     # M3_RIGHT (3 o'clock rear view)
    (-5.1529, -2.9750),    # M3_UPPER_LEFT (11 o'clock rear view)
    (+5.1529, -2.9750),    # M3_LOWER_LEFT (7 o'clock rear view)
]
CP_RESET_STP = (+16.000, -5.000)
CP_BOOT_STP = (+16.000, +5.000)

# --- Protective Collar & Mounting Bulkhead ---
COLLAR_ID = 49.40
COLLAR_WALL = 3.00
COLLAR_OD = COLLAR_ID + 2.0 * COLLAR_WALL  # 55.40 mm
COLLAR_FRONT_Y_STP = -5.50                 # 3.90 mm axial gap behind Y_stp = -1.60
BULKHEAD_THK = 3.60                        # Y_stp = -19.50 to -23.10 mm
BULKHEAD_REAR_Y_STP = CP_M3_DATUM_Y - BULKHEAD_THK  # -23.10 mm

M3_CLEAR_DIA = 3.50
M3_DRIVER_SHAFT_DIA = 7.20

# --- Base Plinth Footprint (88.0 x 154.0 mm weighted studio plinth) ---
BASE_W = 88.0          # X in [-44.0, +44.0]
BASE_D = 154.0         # Y in [-104.0, +50.0]
BASE_Y_CENTER = -27.0
BASE_CORNER_R = 26.0
BASE_PLINTH_H = 16.0

# --- Full-Footprint Bottom Baseplate & Silicone Pad (Z = 0 to 3.50 mm) ---
BASEPLATE_THK = 3.50
BASEPLATE_W = BASE_W
BASEPLATE_D = BASE_D
BASEPLATE_CORNER_R = BASE_CORNER_R
PAD_RECESS_DEPTH = 1.20
PAD_RIM_W = 2.00

# --- Ballast Pocket (2 x DIN 9021 M20: OD 60.0 x ID 22.0 x t 4.0 mm = 153.7 g) ---
BALLAST_CENTER_Y = 0.0
BALLAST_POCKET_DIA = 61.20
BALLAST_POCKET_DEPTH = 8.80  # Z = 3.50 to 12.30 mm
BALLAST_POST_DIA = 21.20
BALLAST_POST_H = 8.20        # Rises from Z=3.50 to Z=11.70 mm
BALLAST_PRELOAD_RIB_H = 0.70 # Clamps 8.00 mm washer stack against Z=12.30

# --- M2.5 Heat-Set Inserts (Baseplate & USB-C Clamp) ---
M25_INSERT_BORE_DIA = 3.30
M25_INSERT_CHAMFER_DIA = 3.65
M25_INSERT_DEPTH = 5.80
M25_BOSS_OD = 7.50
M25_CLEAR_DIA = 2.85
M25_HEAD_CB_DIA = 5.50
M25_HEAD_CB_DEPTH = 2.00

BASEPLATE_BOSS_XY = [
    (-35.0, +30.0),
    (+35.0, +30.0),
    (-35.0, -88.0),
    (+35.0, -88.0),
]

# --- 7Semi CB-10112 USB-C Breakout Pocket (Rear Y = -104.0 mm) ---
USBC_REAR_Y = BASE_Y_CENTER - BASE_D / 2.0  # -104.00 mm
USBC_OVERMOLD_DEPTH = 1.10
USBC_LOCAL_LIP = 1.00
USBC_FRONT_WALL = USBC_OVERMOLD_DEPTH + USBC_LOCAL_LIP  # 2.10 mm total -> 1.00 mm lip
USBC_PCB_W = 16.00
USBC_PCB_L = 20.00
USBC_PCB_THK = 1.64
USBC_POCKET_W = 16.30
USBC_POCKET_L = 20.25
USBC_POCKET_Y_FRONT = USBC_REAR_Y + USBC_FRONT_WALL            # -101.90 mm
USBC_POCKET_Y_BACK = USBC_POCKET_Y_FRONT + USBC_POCKET_L       # -81.65 mm
USBC_POCKET_Y_CENTER = 0.5 * (USBC_POCKET_Y_FRONT + USBC_POCKET_Y_BACK)

# PCB bottom sits at Z = 6.50 mm so clamp (Z = 4.00..6.50) clears baseplate (Z = 3.50) by 0.50 mm
USBC_PCB_Z_BOTTOM = 6.50
USBC_PCB_Z_TOP = USBC_PCB_Z_BOTTOM + USBC_PCB_THK  # 8.14 mm
USBC_SNOUT_Z_CENTER = USBC_PCB_Z_TOP + 1.6695      # 9.81 mm
USBC_APERTURE_W = 9.35
USBC_APERTURE_H = 3.55
USBC_OVERMOLD_W = 12.80
USBC_OVERMOLD_H = 7.00

USBC_CLAMP_BOSS_PITCH = 24.00  # X = +/- 12.00 mm (clears 16.30 mm cradle)
USBC_CLAMP_BOSS_Y = USBC_POCKET_Y_CENTER


# ==============================================================================
# Coordinate Transform Helpers
# ==============================================================================
def cp_plane() -> Plane:
    elev = math.radians(NORMAL_ELEV_DEG)
    x_dir = Vector(1.0, 0.0, 0.0)
    z_dir = Vector(0.0, math.cos(elev), math.sin(elev))
    return Plane(origin=CP_ORIGIN, x_dir=x_dir, z_dir=z_dir)


def stp_to_world_plane(y_stp: float = 0.0) -> Plane:
    return cp_plane().offset(y_stp)


def stp_pt_to_plane_xy(x_stp: float, z_stp: float) -> tuple[float, float]:
    # In cp_plane(), y_dir = z_dir x x_dir = (0, +sin(elev), -cos(elev)) = +X_stp
    return (z_stp, x_stp)


# ==============================================================================
# Part 1: halodial_stand_body (prints flat on Z = BASEPLATE_THK = 3.50 mm)
# ==============================================================================
def build_stand_body():
    p_bulkhead = stp_to_world_plane(BULKHEAD_REAR_Y_STP)
    p_datum = stp_to_world_plane(CP_M3_DATUM_Y)

    with BuildPart() as part:
        # ------------------------------------------------------------------
        # 1. Base Plinth (Z = 3.50 to 16.0 mm)
        # ------------------------------------------------------------------
        with BuildSketch(Plane.XY.offset(BASEPLATE_THK)) as sk_base:
            with Locations((0.0, BASE_Y_CENTER)):
                RectangleRounded(BASE_W, BASE_D, BASE_CORNER_R)
        extrude(sk_base.sketch, amount=13.0 - BASEPLATE_THK)

        with BuildSketch(Plane.XY.offset(13.0)) as sk_plinth_b:
            with Locations((0.0, BASE_Y_CENTER)):
                RectangleRounded(BASE_W, BASE_D, BASE_CORNER_R)
        with BuildSketch(Plane.XY.offset(16.0)) as sk_plinth_t:
            with Locations((0.0, BASE_Y_CENTER)):
                RectangleRounded(BASE_W - 10.0, BASE_D - 10.0, BASE_CORNER_R - 5.0)
        loft([sk_plinth_b.sketch, sk_plinth_t.sketch])

        # ------------------------------------------------------------------
        # 2. Sculpted Pedestal Neck (Plinth Z=13.0 mm -> Bulkhead Rear)
        # ------------------------------------------------------------------
        with BuildSketch(Plane.XY.offset(13.0)) as sk_neck_bot:
            with Locations((0.0, -2.0)):
                RectangleRounded(66.0, 68.0, 28.0)
        with BuildSketch(p_bulkhead) as sk_neck_top:
            Circle(COLLAR_OD / 2.0)
        loft([sk_neck_bot.sketch, sk_neck_top.sketch])

        # ------------------------------------------------------------------
        # 3. Protective Collar (Y_stp = -23.10 to -5.50 mm)
        # ------------------------------------------------------------------
        collar_total_len = COLLAR_FRONT_Y_STP - BULKHEAD_REAR_Y_STP  # 17.60 mm
        with BuildSketch(p_bulkhead) as sk_col_outer:
            Circle(COLLAR_OD / 2.0)
        extrude(sk_col_outer.sketch, amount=collar_total_len)

        collar_cup_len = COLLAR_FRONT_Y_STP - CP_M3_DATUM_Y  # 14.00 mm
        with BuildSketch(p_datum) as sk_col_inner:
            Circle(COLLAR_ID / 2.0)
        extrude(sk_col_inner.sketch, amount=collar_cup_len + 1.0, mode=Mode.SUBTRACT)

        # ------------------------------------------------------------------
        # 4. Bulkhead: 3 x M3 Holes, Spotfaces & Straight-Line Driver Channels
        # ------------------------------------------------------------------
        for x_stp, z_stp in CP_M3_COORDS_STP:
            px, py = stp_pt_to_plane_xy(x_stp, z_stp)
            with BuildSketch(p_datum) as sk_m3:
                with Locations((px, py)):
                    Circle(M3_CLEAR_DIA / 2.0)
            extrude(sk_m3.sketch, amount=-(BULKHEAD_THK + 1.0), mode=Mode.SUBTRACT)

            with BuildSketch(p_bulkhead) as sk_drv:
                with Locations((px, py)):
                    Circle(M3_DRIVER_SHAFT_DIA / 2.0)
            extrude(sk_drv.sketch, amount=-48.0, mode=Mode.SUBTRACT)

        # ------------------------------------------------------------------
        # 5. Bulkhead Mandatory Connector & Button Clearances
        # ------------------------------------------------------------------
        # A. USB-5V-IN (12 o'clock)
        u_cx, u_cy = stp_pt_to_plane_xy(-12.75, 0.0)
        with BuildSketch(p_datum.offset(1.0)) as sk_usb5v:
            with Locations((u_cx, u_cy)):
                RectangleRounded(14.0, 10.0, 2.0)
        extrude(sk_usb5v.sketch, amount=-28.0, mode=Mode.SUBTRACT)

        # B. UART & I2C (3 o'clock)
        ui_cx, ui_cy = stp_pt_to_plane_xy(0.0, +16.5)
        with BuildSketch(p_datum.offset(0.5)) as sk_uart_i2c:
            with Locations((ui_cx, ui_cy)):
                RectangleRounded(7.5, 20.0, 2.0)
        extrude(sk_uart_i2c.sketch, amount=-6.0, mode=Mode.SUBTRACT)

        # C. RESET & BOOT (6 o'clock)
        rb_cx, rb_cy = stp_pt_to_plane_xy(+16.15, 0.0)
        with BuildSketch(p_datum.offset(0.5)) as sk_rb_pocket:
            with Locations((rb_cx, rb_cy)):
                RectangleRounded(17.6, 6.7, 1.5)
        extrude(sk_rb_pocket.sketch, amount=-3.0, mode=Mode.SUBTRACT)

        for x_stp, z_stp in [CP_RESET_STP, CP_BOOT_STP]:
            px, py = stp_pt_to_plane_xy(x_stp, z_stp)
            with BuildSketch(p_datum) as sk_pin:
                with Locations((px, py)):
                    Circle(1.30)
            extrude(sk_pin.sketch, amount=-25.0, mode=Mode.SUBTRACT)

        # ------------------------------------------------------------------
        # 6. Internal Neck Cable Tunnel
        # ------------------------------------------------------------------
        with BuildSketch(Plane.XY.offset(12.0)) as sk_tun_b:
            with Locations((0.0, -5.0)):
                RectangleRounded(22.0, 20.0, 8.0)
        with BuildSketch(Plane.XY.offset(30.0)) as sk_tun_t:
            with Locations((0.0, -8.0)):
                RectangleRounded(16.0, 14.0, 6.0)
        loft([sk_tun_b.sketch, sk_tun_t.sketch], mode=Mode.SUBTRACT)

        # ------------------------------------------------------------------
        # 7. Ballast Pocket (Ø61.20 mm, Z = 3.50 to 12.30 mm) + <=48 deg Support-Free Roof
        # ------------------------------------------------------------------
        bal_r = BALLAST_POCKET_DIA / 2.0  # 30.60 mm
        cone_base_z = BASEPLATE_THK + BALLAST_POCKET_DEPTH  # 12.30 mm
        with BuildSketch(Plane.XY.offset(BASEPLATE_THK - 0.1)) as sk_bal_cyl:
            with Locations((0.0, BALLAST_CENTER_Y)):
                Circle(bal_r)
        extrude(sk_bal_cyl.sketch, amount=BALLAST_POCKET_DEPTH + 0.1, mode=Mode.SUBTRACT)

        with BuildSketch(Plane.XY.offset(cone_base_z - 0.1)) as sk_cone_b:
            with Locations((0.0, BALLAST_CENTER_Y)):
                Circle(bal_r - 0.05)
        with BuildSketch(Plane.XY.offset(39.0)) as sk_cone_t:
            with Locations((0.0, -4.0)):
                Circle(6.0)
        loft([sk_cone_b.sketch, sk_cone_t.sketch], mode=Mode.SUBTRACT)

        # ------------------------------------------------------------------
        # 8. 4 x M2.5 Heat-Set Insert Bores for Baseplate (at Z = 3.50 mm)
        # ------------------------------------------------------------------
        for bx, by in BASEPLATE_BOSS_XY:
            with BuildSketch(Plane.XY.offset(BASEPLATE_THK - 0.1)) as sk_bore:
                with Locations((bx, by)):
                    Circle(M25_INSERT_BORE_DIA / 2.0)
            extrude(sk_bore.sketch, amount=M25_INSERT_DEPTH + 0.1, mode=Mode.SUBTRACT)

            with BuildSketch(Plane.XY.offset(BASEPLATE_THK - 0.1)) as sk_lead:
                with Locations((bx, by)):
                    Circle(M25_INSERT_CHAMFER_DIA / 2.0)
            extrude(sk_lead.sketch, amount=0.60, mode=Mode.SUBTRACT)

        # ------------------------------------------------------------------
        # 9. Rear Flush 7Semi CB-10112 USB-C Pocket & Clamp Bosses
        # ------------------------------------------------------------------
        for ux in (-USBC_CLAMP_BOSS_PITCH / 2.0, +USBC_CLAMP_BOSS_PITCH / 2.0):
            with BuildSketch(Plane.XY.offset(USBC_PCB_Z_BOTTOM)) as sk_uboss:
                with Locations((ux, USBC_CLAMP_BOSS_Y)):
                    Circle(M25_BOSS_OD / 2.0)
            extrude(sk_uboss.sketch, amount=M25_INSERT_DEPTH + 1.5, mode=Mode.ADD)

        # Clamp Recess (33.5 x 20.25 mm, Z = 3.50 to 6.50 mm)
        with BuildSketch(Plane.XY.offset(BASEPLATE_THK - 0.1)) as sk_usbc_clamp_rec:
            with Locations((0.0, USBC_POCKET_Y_CENTER)):
                Rectangle(33.5, USBC_POCKET_L)
        extrude(sk_usbc_clamp_rec.sketch, amount=USBC_PCB_Z_BOTTOM - BASEPLATE_THK + 0.1, mode=Mode.SUBTRACT)

        # PCB Cradle (16.30 x 20.25 mm, Z = 6.50 to 8.29 mm)
        with BuildSketch(Plane.XY.offset(USBC_PCB_Z_BOTTOM - 0.1)) as sk_usbc_pcb:
            with Locations((0.0, USBC_POCKET_Y_CENTER)):
                Rectangle(USBC_POCKET_W, USBC_POCKET_L)
        extrude(sk_usbc_pcb.sketch, amount=USBC_PCB_THK + 0.25, mode=Mode.SUBTRACT)

        # Component & 0603 CC Resistor Relief Pocket (13.5 x 20.25 mm, Z = 8.14 to 11.94 mm)
        with BuildSketch(Plane.XY.offset(USBC_PCB_Z_TOP)) as sk_usbc_comp:
            with Locations((0.0, USBC_POCKET_Y_CENTER)):
                Rectangle(13.5, USBC_POCKET_L)
        extrude(sk_usbc_comp.sketch, amount=3.80, mode=Mode.SUBTRACT)

        # Internal 4-Wire Cable Routing Channel from USB-C Pocket (-82) to Ballast Cavity (-30)
        with BuildSketch(Plane.XY.offset(BASEPLATE_THK - 0.1)) as sk_cable_ch:
            with Locations((0.0, -56.0)):
                Rectangle(9.0, 56.0)
        extrude(sk_cable_ch.sketch, amount=7.5, mode=Mode.SUBTRACT)

        # USB-C Snout Stadium Aperture (9.35 x 3.55 mm) through 1.00 mm rear lip
        p_rear = Plane(origin=(0.0, USBC_REAR_Y - 0.1, USBC_SNOUT_Z_CENTER), x_dir=(1, 0, 0), z_dir=(0, -1, 0))
        with BuildSketch(p_rear) as sk_snout:
            SlotOverall(USBC_APERTURE_W, USBC_APERTURE_H)
        extrude(sk_snout.sketch, amount=-2.5, mode=Mode.SUBTRACT)

        # Exterior Cable-Overmold Counterbore (12.8 x 7.0 x 1.1 mm)
        with BuildSketch(p_rear) as sk_overmold:
            SlotOverall(USBC_OVERMOLD_W, USBC_OVERMOLD_H)
        extrude(sk_overmold.sketch, amount=-USBC_OVERMOLD_DEPTH, mode=Mode.SUBTRACT)

        # 2 x M2.5 Heat-Set Insert Bores for USB-C Clamp
        for ux in (-USBC_CLAMP_BOSS_PITCH / 2.0, +USBC_CLAMP_BOSS_PITCH / 2.0):
            with BuildSketch(Plane.XY.offset(USBC_PCB_Z_BOTTOM - 0.1)) as sk_ubore:
                with Locations((ux, USBC_CLAMP_BOSS_Y)):
                    Circle(M25_INSERT_BORE_DIA / 2.0)
            extrude(sk_ubore.sketch, amount=M25_INSERT_DEPTH + 0.1, mode=Mode.SUBTRACT)

            with BuildSketch(Plane.XY.offset(USBC_PCB_Z_BOTTOM - 0.1)) as sk_ulead:
                with Locations((ux, USBC_CLAMP_BOSS_Y)):
                    Circle(M25_INSERT_CHAMFER_DIA / 2.0)
            extrude(sk_ulead.sketch, amount=0.60, mode=Mode.SUBTRACT)

    return part.part


# ==============================================================================
# Part 2: halodial_baseplate
# ==============================================================================
def build_baseplate():
    with BuildPart() as part:
        with BuildSketch(Plane.XY) as sk_bp:
            with Locations((0.0, BASE_Y_CENTER)):
                RectangleRounded(BASEPLATE_W, BASEPLATE_D, BASEPLATE_CORNER_R)
        extrude(sk_bp.sketch, amount=BASEPLATE_THK)

        # Bottom 1.20 mm deep silicone anti-slip pad recess (2.0 mm perimeter rim)
        # with 1.2 mm bridge-breaker ribs every 9.0 mm (all bridges < 7.8 mm -> 0% overhang!)
        with BuildSketch(Plane.XY.offset(-0.05)) as sk_pad:
            with Locations((0.0, BASE_Y_CENTER)):
                RectangleRounded(
                    BASEPLATE_W - 2.0 * PAD_RIM_W,
                    BASEPLATE_D - 2.0 * PAD_RIM_W,
                    BASEPLATE_CORNER_R - PAD_RIM_W,
                )
            for ry in range(-72, 73, 9):
                with Locations((0.0, BASE_Y_CENTER + ry)):
                    Rectangle(BASEPLATE_W, 1.2, mode=Mode.SUBTRACT)
        extrude(sk_pad.sketch, amount=PAD_RECESS_DEPTH + 0.05, mode=Mode.SUBTRACT)

        # Center Ø21.2 mm ballast washer locating post (rises Z = 3.50 to 11.70 mm)
        with BuildSketch(Plane.XY.offset(BASEPLATE_THK - 0.2)) as sk_post:
            with Locations((0.0, BALLAST_CENTER_Y)):
                Circle(BALLAST_POST_DIA / 2.0)
        extrude(sk_post.sketch, amount=BALLAST_POST_H + 0.2)

        # Axial preload ring (Z = 3.50 to 4.20 mm)
        with BuildSketch(Plane.XY.offset(BASEPLATE_THK - 0.2)) as sk_rib:
            with Locations((0.0, BALLAST_CENTER_Y)):
                Circle(28.0)
                Circle(13.0, mode=Mode.SUBTRACT)
        extrude(sk_rib.sketch, amount=BALLAST_PRELOAD_RIB_H + 0.2)

        # 4 x M2.5 Clearance holes (Ø2.85 mm) + bottom counterbores (Ø5.50 x 2.0 mm)
        for bx, by in BASEPLATE_BOSS_XY:
            with BuildSketch(Plane.XY.offset(-0.1)) as sk_h:
                with Locations((bx, by)):
                    Circle(M25_CLEAR_DIA / 2.0)
            extrude(sk_h.sketch, amount=BASEPLATE_THK + 0.5, mode=Mode.SUBTRACT)

            with BuildSketch(Plane.XY.offset(-0.1)) as sk_cb:
                with Locations((bx, by)):
                    Circle(M25_HEAD_CB_DIA / 2.0)
            extrude(sk_cb.sketch, amount=M25_HEAD_CB_DEPTH + 0.1, mode=Mode.SUBTRACT)

    return part.part


# ==============================================================================
# Part 3: halodial_usb_clamp
# ==============================================================================
def build_usb_clamp():
    clamp_w = 32.0
    clamp_l = 12.0
    clamp_thk = 2.50

    with BuildPart() as part:
        with BuildSketch(Plane.XY) as sk_bar:
            RectangleRounded(clamp_w, clamp_l, 3.0)
        extrude(sk_bar.sketch, amount=clamp_thk)

        # Rear tongue + strain-relief arch behind PCB rear edge (Y_local = +11.5..+14.0 mm)
        with BuildSketch(Plane.XY) as sk_tongue:
            with Locations((0.0, 9.0)):
                RectangleRounded(8.6, 10.0, 1.5)
        extrude(sk_tongue.sketch, amount=clamp_thk)

        with BuildSketch(Plane.XY.offset(clamp_thk - 0.1)) as sk_arch:
            with Locations((0.0, 12.2)):
                RectangleRounded(8.6, 3.0, 1.0)
        extrude(sk_arch.sketch, amount=1.3)

        for ux in (-USBC_CLAMP_BOSS_PITCH / 2.0, +USBC_CLAMP_BOSS_PITCH / 2.0):
            with BuildSketch(Plane.XY.offset(-0.1)) as sk_ch:
                with Locations((ux, 0.0)):
                    Circle(M25_CLEAR_DIA / 2.0)
            extrude(sk_ch.sketch, amount=clamp_thk + 2.0, mode=Mode.SUBTRACT)

    return part.part


def export_3mf_bundle(named_meshes: list[tuple[str, trimesh.Trimesh]], out_path: Path) -> None:
    import zipfile
    from xml.sax.saxutils import escape

    content_types = (
        '<?xml version="1.0" encoding="UTF-8"?>\n'
        '<Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types">\n'
        '  <Default Extension="rels" ContentType="application/vnd.openxmlformats-package.relationships+xml"/>\n'
        '  <Default Extension="model" ContentType="application/vnd.ms-package.3dmanufacturing-3dmodel+xml"/>\n'
        '</Types>\n'
    )
    rels = (
        '<?xml version="1.0" encoding="UTF-8"?>\n'
        '<Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships">\n'
        '  <Relationship Target="/3D/3dmodel.model" Id="rel0" Type="http://schemas.microsoft.com/3dmanufacturing/2013/01/3dmodel"/>\n'
        '</Relationships>\n'
    )

    lines = [
        '<?xml version="1.0" encoding="UTF-8"?>',
        '<model unit="millimeter" xml:lang="en-US" xmlns="http://schemas.microsoft.com/3dmanufacturing/core/2015/02">',
        '  <resources>',
    ]
    build_items = []
    for idx, (name, mesh) in enumerate(named_meshes, start=1):
        lines.append(f'    <object id="{idx}" name="{escape(name)}" type="model">')
        lines.append('      <mesh>')
        lines.append('        <vertices>')
        for v in mesh.vertices:
            lines.append(f'          <vertex x="{v[0]:.5f}" y="{v[1]:.5f}" z="{v[2]:.5f}"/>')
        lines.append('        </vertices>')
        lines.append('        <triangles>')
        for f in mesh.faces:
            lines.append(f'          <triangle v1="{int(f[0])}" v2="{int(f[1])}" v3="{int(f[2])}"/>')
        lines.append('        </triangles>')
        lines.append('      </mesh>')
        lines.append('    </object>')
        build_items.append(f'    <item objectid="{idx}"/>')
    lines.append('  </resources>')
    lines.append('  <build>')
    lines.extend(build_items)
    lines.append('  </build>')
    lines.append('</model>')

    with zipfile.ZipFile(out_path, "w", zipfile.ZIP_DEFLATED) as zf:
        zf.writestr("[Content_Types].xml", content_types)
        zf.writestr("_rels/.rels", rels)
        zf.writestr("3D/3dmodel.model", "\n".join(lines))


def main():
    print("Building HaloDial 3-part parametric enclosure...")
    stand = build_stand_body()
    baseplate = build_baseplate()
    usb_clamp = build_usb_clamp()

    parts = {
        "halodial_stand_body": stand,
        "halodial_baseplate": baseplate,
        "halodial_usb_clamp": usb_clamp,
    }

    meshes = []
    for name, solid in parts.items():
        step_path = DIST_DIR / f"{name}.step"
        stl_path = DIST_DIR / f"{name}.stl"
        export_step(solid, str(step_path))
        export_stl(solid, str(stl_path), tolerance=0.02, angular_tolerance=0.1)
        m = trimesh.load(str(stl_path))
        print(f"  {name}: vol={solid.volume:.1f} mm3, watertight={m.is_watertight}, bodies={len(m.split())}")
        meshes.append(m)

    m_stand, m_base, m_clamp = meshes
    m_stand_bed = m_stand.copy()
    m_stand_bed.apply_translation([0.0, 0.0, -BASEPLATE_THK])
    m_base_bed = m_base.copy()
    m_base_bed.apply_translation([95.0, 0.0, 0.0])
    m_clamp_bed = m_clamp.copy()
    m_clamp_bed.apply_translation([95.0, 90.0, 0.0])
    export_3mf_bundle(
        [
            ("halodial_stand_body", m_stand_bed),
            ("halodial_baseplate", m_base_bed),
            ("halodial_usb_clamp", m_clamp_bed),
        ],
        DIST_DIR / "halodial_enclosure_all.3mf",
    )
    print(f"Exported STEP, STL, and 3MF to {DIST_DIR}")


if __name__ == "__main__":
    main()
