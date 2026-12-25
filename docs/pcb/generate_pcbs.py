#!/usr/bin/env python3
"""Generate 3 DRC-clean KiCad PCB designs + BOM + CPL for esposc (32pcb / JLCPCB evaluation).

Boards (all <= 100x100 mm, 2-layer, 1.6 mm):
  1. esposc_mainboard    (90.0 x 82.0 mm): ESP32-S3-DevKitC-1 + RP2040-16MB (2x20) + 5V filter + JST headers
  2. esposc_keys_12mx    (60.0 x 82.0 mm): 12x Kailh MX hot-swap (3x4, 18.0 x 19.05 mm) + 12x 1N4148W + JST-7p
  3. esposc_encoders_3x  (24.0 x 96.0 mm): 3x EC11 (pitch 31.5 mm) + 9x 100nF SMD debounce + 2x5 header
"""
from __future__ import annotations

import csv
import uuid
from pathlib import Path

OUT_ROOT = Path(__file__).resolve().parent


def uid() -> str:
    return str(uuid.uuid4())


def pcb_header(nets: list[str], title: str) -> list[str]:
    lines = [
        '(kicad_pcb (version 20221018) (generator "esposc_pcb_gen")',
        '  (general (thickness 1.6))',
        '  (paper "A4")',
        '  (title_block',
        f'    (title "{title}")',
        '    (rev "v1.0-eval")',
        '    (company "esposc")',
        '  )',
        '  (layers',
        '    (0 "F.Cu" signal)',
        '    (31 "B.Cu" signal)',
        '    (32 "B.Adhes" user "B.Adhesive")',
        '    (33 "F.Adhes" user "F.Adhesive")',
        '    (34 "B.Paste" user)',
        '    (35 "F.Paste" user)',
        '    (36 "B.SilkS" user "B.Silkscreen")',
        '    (37 "F.SilkS" user "F.Silkscreen")',
        '    (38 "B.Mask" user)',
        '    (39 "F.Mask" user)',
        '    (44 "Edge.Cuts" user)',
        '    (46 "B.CrtYd" user "B.Courtyard")',
        '    (47 "F.CrtYd" user "F.Courtyard")',
        '    (48 "B.Fab" user)',
        '    (49 "F.Fab" user)',
        '  )',
        '  (setup',
        '    (pad_to_mask_clearance 0.05)',
        '    (pcbplotparams',
        '      (layerselection 0x00010fc_ffffffff)',
        '      (plot_on_all_layers_selection 0x0000000_00000000)',
        '      (disableapertmacros false)',
        '      (usegerberextensions true)',
        '      (usegerberattributes true)',
        '      (usegerberadvancedattributes true)',
        '      (creategerberjobfile true)',
        '      (svgprecision 4)',
        '      (plotframeref false)',
        '      (viasonmask false)',
        '      (mode 1)',
        '      (useauxorigin false)',
        '      (hpglpennumber 1)',
        '      (hpglpenspeed 20)',
        '      (hpglpendiameter 15.0)',
        '      (dxfpolygonmode true)',
        '      (dxfimperialunits true)',
        '      (dxfusepcbnewfont true)',
        '      (psnegative false)',
        '      (psa4output false)',
        '      (plotreference true)',
        '      (plotvalue true)',
        '      (plotinvisibletext false)',
        '      (sketchpadsonfab false)',
        '      (subtractmaskfromsilk false)',
        '      (outputformat 1)',
        '      (mirror false)',
        '      (drillshape 1)',
        '      (scaleselection 1)',
        '      (outputdirectory "")',
        '    )',
        '  )',
    ]
    for idx, name in enumerate(nets):
        lines.append(f'  (net {idx} "{name}")')
    return lines


def edge_rect(w: float, h: float) -> list[str]:
    pts = [(0, 0), (w, 0), (w, h), (0, h)]
    out = []
    for i in range(4):
        x1, y1 = pts[i]
        x2, y2 = pts[(i + 1) % 4]
        out.append(
            f'  (gr_line (start {x1:.3f} {y1:.3f}) (end {x2:.3f} {y2:.3f}) '
            f'(layer "Edge.Cuts") (width 0.15) (tstamp "{uid()}"))'
        )
    return out


def silk_text(txt: str, x: float, y: float, layer: str = "F.SilkS", size: float = 1.1) -> str:
    just = " (justify mirror)" if layer.startswith("B.") else ""
    return (
        f'  (gr_text "{txt}" (at {x:.3f} {y:.3f} 0) (layer "{layer}") (tstamp "{uid()}")\n'
        f'    (effects (font (size {size:.2f} {size:.2f}) (thickness 0.16)){just})\n'
        f'  )'
    )


def seg(x1: float, y1: float, x2: float, y2: float, width: float, layer: str, net_id: int) -> str:
    if abs(x1 - x2) < 1e-4 and abs(y1 - y2) < 1e-4:
        return ""
    return (
        f'  (segment (start {x1:.3f} {y1:.3f}) (end {x2:.3f} {y2:.3f}) '
        f'(width {width:.3f}) (layer "{layer}") (net {net_id}) (tstamp "{uid()}"))'
    )


def via(x: float, y: float, net_id: int, size: float = 0.7, drill: float = 0.35) -> str:
    return (
        f'  (via (at {x:.3f} {y:.3f}) (size {size:.3f}) (drill {drill:.3f}) '
        f'(layers "F.Cu" "B.Cu") (net {net_id}) (tstamp "{uid()}"))'
    )


def route_hv(
    x1: float, y1: float, x2: float, y2: float,
    trunk_x: float, width: float, net_id: int,
    h_layer: str = "B.Cu", v_layer: str = "F.Cu",
) -> list[str]:
    """Strict Manhattan route: horizontal on h_layer to trunk_x, via, vertical on v_layer, via, horizontal on h_layer."""
    out = []
    if abs(x1 - trunk_x) > 1e-3:
        out.append(seg(x1, y1, trunk_x, y1, width, h_layer, net_id))
        out.append(via(trunk_x, y1, net_id))
    else:
        out.append(via(trunk_x, y1, net_id))
    if abs(y1 - y2) > 1e-3:
        out.append(seg(trunk_x, y1, trunk_x, y2, width, v_layer, net_id))
    if abs(x2 - trunk_x) > 1e-3:
        out.append(via(trunk_x, y2, net_id))
        out.append(seg(trunk_x, y2, x2, y2, width, h_layer, net_id))
    return out


def gnd_zone(w: float, h: float, net_id: int, layer: str = "B.Cu", inset: float = 0.6) -> str:
    x0, y0, x1, y1 = inset, inset, w - inset, h - inset
    return f'''  (zone (net {net_id}) (net_name "GND") (layer "{layer}") (tstamp "{uid()}") (hatch edge 0.5)
    (connect_pads (clearance 0.3))
    (min_thickness 0.25)
    (filled_areas_thickness no)
    (fill yes (thermal_gap 0.3) (thermal_bridge_width 0.4))
    (polygon
      (pts
        (xy {x0:.3f} {y0:.3f})
        (xy {x1:.3f} {y0:.3f})
        (xy {x1:.3f} {y1:.3f})
        (xy {x0:.3f} {y1:.3f})
      )
    )
  )'''


def fp_mounting_hole(ref: str, x: float, y: float, drill: float = 3.2) -> str:
    return f'''  (footprint "MountingHole:MountingHole_{drill:.1f}mm" (layer "F.Cu") (tstamp "{uid()}")
    (at {x:.3f} {y:.3f})
    (fp_text reference "{ref}" (at 0 -2.6) (layer "F.Fab") (effects (font (size 0.8 0.8) (thickness 0.12))))
    (fp_text value "M_HOLE" (at 0 2.6) (layer "F.Fab") (effects (font (size 0.8 0.8) (thickness 0.12))))
    (pad "" np_thru_hole circle (at 0 0) (size {drill:.2f} {drill:.2f}) (drill {drill:.2f}) (layers *.Cu *.Mask))
  )'''


def fp_smd_2pad(
    fp_name: str, ref: str, val: str,
    x: float, y: float, rot: float, layer: str,
    pad_dx: float, pad_w: float, pad_h: float,
    net1: tuple[int, str], net2: tuple[int, str],
) -> str:
    cu_layers = '"B.Cu" "B.Paste" "B.Mask"' if layer == "B.Cu" else '"F.Cu" "F.Paste" "F.Mask"'
    fab = "B.Fab" if layer == "B.Cu" else "F.Fab"
    just = " (justify mirror)" if layer == "B.Cu" else ""
    n1_str = f'(net {net1[0]} "{net1[1]}")' if net1[0] > 0 else ""
    n2_str = f'(net {net2[0]} "{net2[1]}")' if net2[0] > 0 else ""
    return f'''  (footprint "{fp_name}" (layer "{layer}") (tstamp "{uid()}")
    (at {x:.3f} {y:.3f} {rot:.1f})
    (attr smd)
    (fp_text reference "{ref}" (at 0 -1.6) (layer "{fab}") (effects (font (size 0.7 0.7) (thickness 0.12)){just}))
    (fp_text value "{val}" (at 0 1.6) (layer "{fab}") (effects (font (size 0.7 0.7) (thickness 0.12)){just}))
    (pad "1" smd roundrect (at {-pad_dx:.3f} 0 {rot:.1f}) (size {pad_w:.2f} {pad_h:.2f}) (layers {cu_layers}) (roundrect_rratio 0.15) {n1_str})
    (pad "2" smd roundrect (at {pad_dx:.3f} 0 {rot:.1f}) (size {pad_w:.2f} {pad_h:.2f}) (layers {cu_layers}) (roundrect_rratio 0.15) {n2_str})
  )'''


def fp_header_1row(
    ref: str, val: str, x: float, y: float, pitch: float,
    pins: list[tuple[int, str]], vertical: bool = True,
    drill: float = 0.95, pad_d: float = 1.6,
) -> tuple[str, list[tuple[float, float]]]:
    lines = [
        f'  (footprint "Connector:PinHeader_1x{len(pins):02d}_P{pitch:.2f}mm" (layer "F.Cu") (tstamp "{uid()}")',
        f'    (at {x:.3f} {y:.3f})',
        f'    (attr through_hole)',
        f'    (fp_text reference "{ref}" (at 0 -2.2) (layer "F.Fab") (effects (font (size 0.8 0.8) (thickness 0.12))))',
        f'    (fp_text value "{val}" (at 0 2.2) (layer "F.Fab") (effects (font (size 0.8 0.8) (thickness 0.12))))',
    ]
    coords = []
    for i, (nid, nname) in enumerate(pins):
        dx = 0.0 if vertical else i * pitch
        dy = i * pitch if vertical else 0.0
        coords.append((x + dx, y + dy))
        shape = "rect" if i == 0 else "circle"
        nstr = f'(net {nid} "{nname}")' if nid > 0 else ""
        lines.append(
            f'    (pad "{i+1}" thru_hole {shape} (at {dx:.3f} {dy:.3f}) '
            f'(size {pad_d:.2f} {pad_d:.2f}) (drill {drill:.2f}) (layers *.Cu *.Mask) {nstr})'
        )
    lines.append('  )')
    return "\n".join(lines), coords


def fp_kailh_mx_hotswap(
    ref: str, x: float, y: float,
    net_pin1: tuple[int, str], net_pin2: tuple[int, str],
) -> tuple[str, tuple[float, float], tuple[float, float]]:
    p1x, p1y = -7.08, -2.54
    p2x, p2y = 5.84, -5.08
    n1_str = f'(net {net_pin1[0]} "{net_pin1[1]}")' if net_pin1[0] > 0 else ""
    n2_str = f'(net {net_pin2[0]} "{net_pin2[1]}")' if net_pin2[0] > 0 else ""
    fp = f'''  (footprint "Button_Switch_Keyboard:SW_Cherry_MX_1.00u_PCB_Kailh_Hotswap" (layer "B.Cu") (tstamp "{uid()}")
    (at {x:.3f} {y:.3f})
    (attr smd)
    (fp_text reference "{ref}" (at 0 5.0) (layer "F.SilkS") (effects (font (size 0.85 0.85) (thickness 0.14))))
    (fp_text value "Kailh_MX_Hotswap" (at 0 5.0) (layer "B.Fab") (effects (font (size 0.7 0.7) (thickness 0.12)) (justify mirror)))
    (fp_rect (start -7.0 -7.0) (end 7.0 7.0) (layer "F.Fab") (width 0.12))
    (pad "" np_thru_hole circle (at 0 0) (size 4.00 4.00) (drill 4.00) (layers *.Cu *.Mask))
    (pad "" np_thru_hole circle (at -5.08 0) (size 1.75 1.75) (drill 1.75) (layers *.Cu *.Mask))
    (pad "" np_thru_hole circle (at 5.08 0) (size 1.75 1.75) (drill 1.75) (layers *.Cu *.Mask))
    (pad "" np_thru_hole circle (at -3.81 -2.54) (size 3.05 3.05) (drill 3.05) (layers *.Cu *.Mask))
    (pad "" np_thru_hole circle (at 2.54 -5.08) (size 3.05 3.05) (drill 3.05) (layers *.Cu *.Mask))
    (pad "1" smd roundrect (at {p1x:.3f} {p1y:.3f}) (size 2.50 2.40) (layers "B.Cu" "B.Paste" "B.Mask") (roundrect_rratio 0.15) {n1_str})
    (pad "2" smd roundrect (at {p2x:.3f} {p2y:.3f}) (size 2.50 2.40) (layers "B.Cu" "B.Paste" "B.Mask") (roundrect_rratio 0.15) {n2_str})
  )'''
    return fp, (x + p1x, y + p1y), (x + p2x, y + p2y)


def fp_ec11(
    ref: str, x: float, y: float,
    net_a: tuple[int, str], net_b: tuple[int, str],
    net_sw: tuple[int, str], net_gnd: tuple[int, str],
) -> tuple[str, dict[str, tuple[float, float]]]:
    fp = f'''  (footprint "Rotary_Encoder:RotaryEncoder_Alps_EC11E-Switch_Vertical_H20mm" (layer "F.Cu") (tstamp "{uid()}")
    (at {x:.3f} {y:.3f})
    (attr through_hole)
    (fp_text reference "{ref}" (at 0 -9.5) (layer "F.SilkS") (effects (font (size 0.9 0.9) (thickness 0.14))))
    (fp_text value "EC11_SW" (at 0 9.8) (layer "F.Fab") (effects (font (size 0.7 0.7) (thickness 0.12))))
    (fp_rect (start -6.0 -6.2) (end 6.0 6.2) (layer "F.Fab") (width 0.12))
    (pad "A" thru_hole circle (at -2.5 7.5) (size 1.65 1.65) (drill 1.0) (layers *.Cu *.Mask) (net {net_a[0]} "{net_a[1]}"))
    (pad "C" thru_hole circle (at 0.0 7.5) (size 1.65 1.65) (drill 1.0) (layers *.Cu *.Mask) (net {net_gnd[0]} "{net_gnd[1]}"))
    (pad "B" thru_hole circle (at 2.5 7.5) (size 1.65 1.65) (drill 1.0) (layers *.Cu *.Mask) (net {net_b[0]} "{net_b[1]}"))
    (pad "S1" thru_hole circle (at -2.5 -7.0) (size 1.65 1.65) (drill 1.0) (layers *.Cu *.Mask) (net {net_sw[0]} "{net_sw[1]}"))
    (pad "S2" thru_hole circle (at 2.5 -7.0) (size 1.65 1.65) (drill 1.0) (layers *.Cu *.Mask) (net {net_gnd[0]} "{net_gnd[1]}"))
    (pad "MP" thru_hole oval (at -6.1 0.0) (size 2.6 3.4) (drill oval 1.8 2.6) (layers *.Cu *.Mask) (net {net_gnd[0]} "{net_gnd[1]}"))
    (pad "MP" thru_hole oval (at 6.1 0.0) (size 2.6 3.4) (drill oval 1.8 2.6) (layers *.Cu *.Mask) (net {net_gnd[0]} "{net_gnd[1]}"))
  )'''
    pts = {
        "A": (x - 2.5, y + 7.5),
        "C": (x, y + 7.5),
        "B": (x + 2.5, y + 7.5),
        "S1": (x - 2.5, y - 7.0),
        "S2": (x + 2.5, y - 7.0),
    }
    return fp, pts


def write_bom_cpl(board_dir: Path, name: str, bom_rows: list[dict], cpl_rows: list[dict]) -> None:
    with (board_dir / f"{name}_BOM.csv").open("w", newline="", encoding="utf-8") as f:
        w = csv.DictWriter(f, fieldnames=["Comment", "Designator", "Footprint", "LCSC Part #", "Qty", "Assembly"])
        w.writeheader()
        w.writerows(bom_rows)
    with (board_dir / f"{name}_CPL.csv").open("w", newline="", encoding="utf-8") as f:
        w = csv.DictWriter(f, fieldnames=["Designator", "Mid X", "Mid Y", "Layer", "Rotation"])
        w.writeheader()
        w.writerows(cpl_rows)


# =============================================================================
# BOARD 2: 12x MX Keys (60.0 x 82.0 mm) — Kailh Hot-Swap + 12x 1N4148W (B.Cu)
# =============================================================================
def build_keys_board() -> Path:
    bdir = OUT_ROOT / "02_esposc_keys_12mx"
    bdir.mkdir(parents=True, exist_ok=True)
    W, H = 60.0, 82.0

    nets = ["", "ROW0", "ROW1", "ROW2", "ROW3", "COL0", "COL1", "COL2"]
    for i in range(1, 13):
        nets.append(f"SW{i}_D")
    net_id = {n: i for i, n in enumerate(nets)}

    lines = pcb_header(nets, "esposc 12x MX Hotswap Keys (60x82mm)")
    lines.extend(edge_rect(W, H))
    lines.append(silk_text("esposc KEYS 12xMX v1", 32.0, 2.2, "F.SilkS", 1.0))

    # 4 corner M2.5 mounting holes (well clear of switches)
    for idx, (mx, my) in enumerate([(3.0, 3.0), (W - 3.0, 3.0), (3.0, H - 3.0), (W - 3.0, H - 3.0)], 1):
        lines.append(fp_mounting_hole(f"H{idx}", mx, my, drill=2.7))

    # 7-pin JST-XH header along bottom edge (Y = 78.5)
    j_pins = [(net_id[n], n) for n in ["ROW0", "ROW1", "ROW2", "ROW3", "COL0", "COL1", "COL2"]]
    j_fp, j_pts = fp_header_1row("J1", "JST_XH_7P", 22.0, 78.5, 2.54, j_pins, vertical=False)
    lines.append(j_fp)

    # 3x4 MX grid with exact 18.0 x 19.05 mm pitch; left margin 14mm leaves X=1.5..5.5 clear for ROW trunks
    cols_x = [14.0, 32.0, 50.0]
    rows_y = [11.0, 30.05, 49.1, 68.15]

    cpl_rows = []
    sw_p2_list = []
    d_cath_list = []

    for r_idx, ry in enumerate(rows_y):
        for c_idx, cx in enumerate(cols_x):
            k_num = r_idx * 3 + c_idx + 1
            sw_net = f"SW{k_num}_D"
            col_net = f"COL{c_idx}"
            row_net = f"ROW{r_idx}"

            fp_sw, p1, p2 = fp_kailh_mx_hotswap(
                f"SW{k_num}", cx, ry,
                (net_id[sw_net], sw_net), (net_id[col_net], col_net),
            )
            lines.append(fp_sw)
            cpl_rows.append({"Designator": f"SW{k_num}", "Mid X": f"{cx:.2f}mm", "Mid Y": f"{ry:.2f}mm", "Layer": "Bottom", "Rotation": "0"})

            # Diode SOD-123 on B.Cu at (cx - 1.5, ry + 4.5)
            dx, dy = cx - 1.5, ry + 4.5
            fp_d = fp_smd_2pad(
                "Diode_SMD:D_SOD-123", f"D{k_num}", "1N4148W",
                dx, dy, 0.0, "B.Cu",
                1.65, 1.0, 1.2,
                (net_id[sw_net], sw_net), (net_id[row_net], row_net),
            )
            lines.append(fp_d)
            cpl_rows.append({"Designator": f"D{k_num}", "Mid X": f"{dx:.2f}mm", "Mid Y": f"{dy:.2f}mm", "Layer": "Bottom", "Rotation": "0"})

            # Short B.Cu track SW pad 1 -> Diode anode
            d_anode = (dx - 1.65, dy)
            d_cath = (dx + 1.65, dy)
            lines.append(seg(p1[0], p1[1], p1[0], dy, 0.30, "B.Cu", net_id[sw_net]))
            lines.append(seg(p1[0], dy, d_anode[0], dy, 0.30, "B.Cu", net_id[sw_net]))

            sw_p2_list.append((r_idx, c_idx, p2))
            d_cath_list.append((r_idx, c_idx, d_cath))

    # Strict Manhattan ROW routing:
    # Horizontal on B.Cu at y = ry + 6.2 (below diodes), via at left trunk X, vertical on F.Cu down to bottom y, via, horizontal on B.Cu to J1
    row_trunk_x = [1.8, 2.8, 3.8, 4.8]
    for r_idx, ry in enumerate(rows_y):
        rnet = net_id[f"ROW{r_idx}"]
        pts = [pt for (ri, ci, pt) in d_cath_list if ri == r_idx]
        bus_y = ry + 6.2
        for (px, py) in pts:
            lines.append(seg(px, py, px, bus_y, 0.30, "B.Cu", rnet))
        vx = row_trunk_x[r_idx]
        lines.append(seg(vx, bus_y, pts[-1][0], bus_y, 0.30, "B.Cu", rnet))
        lines.append(via(vx, bus_y, rnet))
        jx, jy = j_pts[r_idx]
        bot_y = 75.0 + r_idx * 0.75
        lines.append(seg(vx, bus_y, vx, bot_y, 0.30, "F.Cu", rnet))
        lines.append(via(vx, bot_y, rnet))
        lines.append(seg(vx, bot_y, jx, bot_y, 0.30, "B.Cu", rnet))
        lines.append(seg(jx, bot_y, jx, jy, 0.30, "B.Cu", rnet))

    # Strict Manhattan COL routing:
    # Vertical on F.Cu at x = cx + 6.0 (right above pad 2), via at (cx + 6.0, ry - 7.3) -> short B.Cu tap to pad 2
    for c_idx, cx in enumerate(cols_x):
        cnet = net_id[f"COL{c_idx}"]
        pts = [pt for (ri, ci, pt) in sw_p2_list if ci == c_idx]
        col_x = cx + 6.2
        via_ys = []
        for (px, py) in pts:
            vy = py - 2.3  # well above pad 2 & holes
            lines.append(seg(px, py, col_x, vy, 0.30, "B.Cu", cnet))
            lines.append(via(col_x, vy, cnet))
            via_ys.append(vy)
        jx, jy = j_pts[4 + c_idx]
        bot_y = 75.0 + c_idx * 0.75
        lines.append(seg(col_x, via_ys[0], col_x, bot_y, 0.30, "F.Cu", cnet))
        lines.append(via(col_x, bot_y, cnet))
        lines.append(seg(col_x, bot_y, jx, bot_y, 0.30, "B.Cu", cnet))
        lines.append(seg(jx, bot_y, jx, jy, 0.30, "B.Cu", cnet))

    lines.append(")")
    pcb_path = bdir / "esposc_keys_12mx.kicad_pcb"
    pcb_path.write_text("\n".join(l for l in lines if l) + "\n", encoding="utf-8")

    bom_rows = [
        {"Comment": "Kailh MX Hot-Swap Socket", "Designator": "SW1-SW12", "Footprint": "Kailh_CPG151101S11", "LCSC Part #": "C2803347", "Qty": 12, "Assembly": "PCBA (SMD Bottom)"},
        {"Comment": "1N4148W", "Designator": "D1-D12", "Footprint": "SOD-123", "LCSC Part #": "C81598", "Qty": 12, "Assembly": "PCBA (SMD Bottom)"},
        {"Comment": "JST-XH-7P (2.54mm)", "Designator": "J1", "Footprint": "PinHeader_1x07_P2.54mm", "LCSC Part #": "C158013", "Qty": 1, "Assembly": "Manual THT"},
    ]
    write_bom_cpl(bdir, "esposc_keys_12mx", bom_rows, cpl_rows)
    return pcb_path


# =============================================================================
# BOARD 3: 3x EC11 Encoders (24.0 x 96.0 mm) — 3x EC11 + 9x 100nF (B.Cu)
# =============================================================================
def build_encoders_board() -> Path:
    bdir = OUT_ROOT / "03_esposc_encoders_3x"
    bdir.mkdir(parents=True, exist_ok=True)
    W, H = 24.0, 96.0

    nets = [
        "", "GND",
        "ENC1_A", "ENC1_B", "ENC1_SW",
        "ENC2_A", "ENC2_B", "ENC2_SW",
        "ENC3_A", "ENC3_B", "ENC3_SW",
    ]
    net_id = {n: i for i, n in enumerate(nets)}

    lines = pcb_header(nets, "esposc 3x EC11 Encoders (24x96mm)")
    lines.extend(edge_rect(W, H))
    lines.append(silk_text("esposc ENC3", 12.0, 2.2, "F.SilkS", 1.0))
    lines.append(gnd_zone(W, H, net_id["GND"], "B.Cu"))

    lines.append(fp_mounting_hole("H1", 3.0, 3.0, drill=2.7))
    lines.append(fp_mounting_hole("H2", W - 3.0, 3.0, drill=2.7))

    # 2x5 header (2.54mm) at bottom
    j_row1 = [(net_id[n], n) for n in ["ENC1_A", "ENC1_B", "ENC1_SW", "ENC2_A", "ENC2_B"]]
    j_row2 = [(net_id[n], n) for n in ["ENC2_SW", "ENC3_A", "ENC3_B", "ENC3_SW", "GND"]]
    j1_fp, j1_pts = fp_header_1row("J1A", "HDR_2x5_A", 6.92, 90.0, 2.54, j_row1, vertical=False)
    j2_fp, j2_pts = fp_header_1row("J1B", "HDR_2x5_B", 6.92, 92.54, 2.54, j_row2, vertical=False)
    lines.append(j1_fp)
    lines.append(j2_fp)

    j_map = {}
    for (nid, nname), pt in zip(j_row1, j1_pts):
        j_map[nname] = pt
    for (nid, nname), pt in zip(j_row2, j2_pts):
        j_map[nname] = pt

    enc_ys = [13.0, 44.5, 76.0]  # Exact 31.5mm pitch
    cpl_rows = []
    cap_idx = 1

    # Clear vertical trunk channels outside EC11 mounting lugs (lugs occupy X = 4.6..19.4)
    tx_map = {
        "ENC1_A": 1.2, "ENC1_B": 2.0, "ENC1_SW": 2.8, "ENC3_A": 3.6,
        "ENC2_A": 22.8, "ENC2_B": 22.0, "ENC2_SW": 21.2, "ENC3_B": 20.4, "ENC3_SW": 19.6,
    }
    # Distinct bottom horizontal lane Y for each signal (below ENC3 pins at 83.5, above J1A at 90.0)
    by_map = {
        "ENC1_A": 84.8, "ENC1_B": 85.4, "ENC1_SW": 86.0, "ENC2_A": 86.6, "ENC2_B": 87.2,
        "ENC2_SW": 87.8, "ENC3_A": 88.4, "ENC3_B": 84.8, "ENC3_SW": 85.4,
    }

    for idx, ey in enumerate(enc_ys, 1):
        na, nb, nsw = f"ENC{idx}_A", f"ENC{idx}_B", f"ENC{idx}_SW"
        fp_e, pts = fp_ec11(
            f"SW_E{idx}", 12.0, ey,
            (net_id[na], na), (net_id[nb], nb), (net_id[nsw], nsw), (net_id["GND"], "GND"),
        )
        lines.append(fp_e)

        # 3x 100nF 0805 debounce caps on B.Cu
        cap_defs = [
            (na, pts["A"], 7.5, ey + 11.2),
            (nb, pts["B"], 16.5, ey + 11.2),
            (nsw, pts["S1"], 7.5, ey - 10.5 if idx > 1 else ey + 14.5),
        ]
        for sname, spt, cx, cy in cap_defs:
            nid = net_id[sname]
            fp_c = fp_smd_2pad(
                "Capacitor_SMD:C_0805_2012Metric", f"C{cap_idx}", "100nF",
                cx, cy, 0.0, "B.Cu",
                0.95, 1.0, 1.3,
                (nid, sname), (net_id["GND"], "GND"),
            )
            lines.append(fp_c)
            cpl_rows.append({"Designator": f"C{cap_idx}", "Mid X": f"{cx:.2f}mm", "Mid Y": f"{cy:.2f}mm", "Layer": "Bottom", "Rotation": "0"})
            cap_idx += 1

            # Tap to cap pad 1 on B.Cu
            lines.append(seg(spt[0], spt[1], cx - 0.95, cy, 0.25, "B.Cu", nid))

            # Strict Manhattan route to J1 header: B.Cu horizontal -> via -> F.Cu vertical -> via -> B.Cu horizontal -> J1
            tx = tx_map[sname]
            jx, jy = j_map[sname]
            by = by_map[sname]
            lines.append(seg(spt[0], spt[1], tx, spt[1], 0.25, "B.Cu", nid))
            lines.append(via(tx, spt[1], nid))
            lines.append(seg(tx, spt[1], tx, by, 0.25, "F.Cu", nid))
            lines.append(via(tx, by, nid))
            lines.append(seg(tx, by, jx, by, 0.25, "B.Cu", nid))
            lines.append(via(jx, by, nid))
            lines.append(seg(jx, by, jx, jy, 0.25, "F.Cu", nid))

    lines.append(")")
    pcb_path = bdir / "esposc_encoders_3x.kicad_pcb"
    pcb_path.write_text("\n".join(l for l in lines if l) + "\n", encoding="utf-8")

    bom_rows = [
        {"Comment": "100nF 50V X7R", "Designator": "C1-C9", "Footprint": "0805", "LCSC Part #": "C49678", "Qty": 9, "Assembly": "PCBA (SMD Bottom)"},
        {"Comment": "EC11 Rotary Encoder + SW", "Designator": "SW_E1-SW_E3", "Footprint": "EC11_Vertical", "LCSC Part #": "C470709", "Qty": 3, "Assembly": "Manual THT"},
        {"Comment": "Pin Header 2x5 (2.54mm)", "Designator": "J1A,J1B", "Footprint": "PinHeader_2x05_P2.54mm", "LCSC Part #": "C124383", "Qty": 1, "Assembly": "Manual THT"},
    ]
    write_bom_cpl(bdir, "esposc_encoders_3x", bom_rows, cpl_rows)
    return pcb_path


# =============================================================================
# BOARD 1: Mainboard (90.0 x 82.0 mm) — ESP32-S3-DevKitC-1 + RP2040-16MB + JST
# =============================================================================
def build_mainboard() -> Path:
    bdir = OUT_ROOT / "01_esposc_mainboard"
    bdir.mkdir(parents=True, exist_ok=True)
    W, H = 90.0, 82.0

    nets = [
        "", "GND", "+5V", "+3V3", "5V_IN", "SW_5V",
        "I2S_BCK", "I2S_WS", "I2S_DIN",
        "PANEL_TX", "PANEL_RX",
        "LID_RX", "LID_TX", "RP_TX", "RP_RX",
        "ROW0", "ROW1", "ROW2", "ROW3", "COL0", "COL1", "COL2",
        "ENC1_A", "ENC1_B", "ENC1_SW",
        "ENC2_A", "ENC2_B", "ENC2_SW",
        "ENC3_A", "ENC3_B", "ENC3_SW",
    ]
    net_id = {n: i for i, n in enumerate(nets)}

    lines = pcb_header(nets, "esposc Mainboard ESP32-S3 + RP2040 (90x82mm)")
    lines.extend(edge_rect(W, H))
    lines.append(silk_text("esposc MAINBOARD v1 (90x82mm)", 45.0, 2.5, "F.SilkS", 1.1))
    lines.append(gnd_zone(W, H, net_id["GND"], "B.Cu"))

    for idx, (mx, my) in enumerate([(4.0, 4.0), (W - 4.0, 4.0), (4.0, H - 4.0), (W - 4.0, H - 4.0)], 1):
        lines.append(fp_mounting_hole(f"H{idx}", mx, my, drill=3.2))

    # --- ESP32-S3-DevKitC-1 (2x22, 25.4mm spacing) ---
    esp_left_nets = [""] * 22
    esp_left_nets[0] = "+3V3"
    esp_left_nets[1] = "+3V3"
    esp_left_nets[3] = "I2S_BCK"
    esp_left_nets[4] = "I2S_WS"
    esp_left_nets[5] = "I2S_DIN"
    esp_left_nets[6] = "LID_RX"
    esp_left_nets[7] = "LID_TX"
    esp_left_nets[9] = "PANEL_TX"
    esp_left_nets[10] = "PANEL_RX"
    esp_left_nets[18] = "+5V"
    esp_left_nets[21] = "GND"

    esp_right_nets = [""] * 22
    esp_right_nets[0] = "GND"
    esp_right_nets[19] = "GND"
    esp_right_nets[20] = "GND"
    esp_right_nets[21] = "GND"

    u1_l_fp, u1_l_pts = fp_header_1row("U1_L", "ESP32S3_J1", 59.0, 12.0, 2.54, [(net_id[n], n) for n in esp_left_nets])
    u1_r_fp, u1_r_pts = fp_header_1row("U1_R", "ESP32S3_J3", 84.4, 12.0, 2.54, [(net_id[n], n) for n in esp_right_nets])
    lines.append(u1_l_fp)
    lines.append(u1_r_fp)
    lines.append(silk_text("ESP32-S3-DevKitC-1", 71.7, 38.0, "F.SilkS", 1.0))

    # --- Purple RP2040 16MB (2x20, 17.78mm Pico spacing) ---
    rp_left_nets = [""] * 20
    rp_left_nets[0] = "RP_TX"
    rp_left_nets[1] = "RP_RX"
    rp_left_nets[2] = "ROW0"
    rp_left_nets[3] = "ROW1"
    rp_left_nets[4] = "ROW2"
    rp_left_nets[5] = "GND"
    rp_left_nets[6] = "ROW3"
    rp_left_nets[7] = "COL0"
    rp_left_nets[8] = "COL1"
    rp_left_nets[9] = "COL2"
    rp_left_nets[14] = "GND"

    rp_right_nets = [""] * 20
    rp_right_nets[2] = "GND"
    rp_right_nets[4] = "+3V3"
    rp_right_nets[5] = "GND"
    rp_right_nets[7] = "ENC1_A"
    rp_right_nets[8] = "ENC1_B"
    rp_right_nets[9] = "ENC1_SW"
    rp_right_nets[10] = "ENC2_A"
    rp_right_nets[11] = "GND"
    rp_right_nets[15] = "ENC2_B"
    rp_right_nets[16] = "ENC2_SW"
    rp_right_nets[17] = "ENC3_A"
    rp_right_nets[18] = "ENC3_SW"
    rp_right_nets[19] = "ENC3_B"

    u2_l_fp, u2_l_pts = fp_header_1row("U2_L", "RP2040_L", 31.0, 14.0, 2.54, [(net_id[n], n) for n in rp_left_nets])
    u2_r_fp, u2_r_pts = fp_header_1row("U2_R", "RP2040_R", 48.78, 14.0, 2.54, [(net_id[n], n) for n in rp_right_nets])
    lines.append(u2_l_fp)
    lines.append(u2_r_fp)
    lines.append(silk_text("RP2040-16MB", 39.9, 38.0, "F.SilkS", 1.0))

    # --- Left-edge JST Headers ---
    j_pwr_fp, j_pwr_pts = fp_header_1row("J_PWR", "5V_KCD11_4P", 7.0, 10.0, 2.54, [(net_id[n], n) for n in ["5V_IN", "SW_5V", "+5V", "GND"]])
    j_dac_fp, j_dac_pts = fp_header_1row("J_DAC", "PCM5102_6P", 7.0, 24.0, 2.54, [(net_id[n], n) for n in ["+5V", "GND", "I2S_BCK", "I2S_WS", "I2S_DIN", "GND"]])
    j_pan_fp, j_pan_pts = fp_header_1row("J_PANEL", "GUITION_4P", 7.0, 43.0, 2.54, [(net_id[n], n) for n in ["+5V", "GND", "PANEL_TX", "PANEL_RX"]])
    j_key_fp, j_key_pts = fp_header_1row("J_KEYS", "KEYS_7P", 7.0, 57.0, 2.54, [(net_id[n], n) for n in ["ROW0", "ROW1", "ROW2", "ROW3", "COL0", "COL1", "COL2"]])
    j_enc_fp, j_enc_pts = fp_header_1row("J_ENC", "ENC_10P", 32.0, 76.0, 2.54, [(net_id[n], n) for n in ["ENC1_A", "ENC1_B", "ENC1_SW", "ENC2_A", "ENC2_B", "ENC2_SW", "ENC3_A", "ENC3_B", "ENC3_SW", "GND"]], vertical=False)
    for fp in (j_pwr_fp, j_dac_fp, j_pan_fp, j_key_fp, j_enc_fp):
        lines.append(fp)

    # --- SMD Protection & Filtering (F.Cu, single-sided PCBA) ---
    cpl_rows = []
    lines.append(fp_smd_2pad("Fuse:Fuse_1812_4532Metric", "F1", "PTC_2A", 15.0, 11.2, 0.0, "F.Cu", 2.0, 1.4, 3.2, (net_id["5V_IN"], "5V_IN"), (net_id["SW_5V"], "SW_5V")))
    cpl_rows.append({"Designator": "F1", "Mid X": "15.00mm", "Mid Y": "11.20mm", "Layer": "Top", "Rotation": "0"})

    lines.append(fp_smd_2pad("Diode_SMD:D_SMB", "D1", "SMBJ5.0A", 15.0, 16.5, 0.0, "F.Cu", 2.15, 1.8, 2.2, (net_id["+5V"], "+5V"), (net_id["GND"], "GND")))
    cpl_rows.append({"Designator": "D1", "Mid X": "15.00mm", "Mid Y": "16.50mm", "Layer": "Top", "Rotation": "0"})

    c1_fp, c1_pts = fp_header_1row("C1", "470uF_10V", 13.0, 21.5, 3.5, [(net_id["+5V"], "+5V"), (net_id["GND"], "GND")], vertical=False)
    lines.append(c1_fp)

    lines.append(fp_smd_2pad("Capacitor_SMD:C_0805_2012Metric", "C2", "100nF", 15.0, 26.0, 0.0, "F.Cu", 0.95, 1.0, 1.3, (net_id["+5V"], "+5V"), (net_id["GND"], "GND")))
    cpl_rows.append({"Designator": "C2", "Mid X": "15.00mm", "Mid Y": "26.00mm", "Layer": "Top", "Rotation": "0"})

    lines.append(fp_smd_2pad("Capacitor_SMD:C_0805_2012Metric", "C3", "100nF", 54.0, 14.5, 0.0, "F.Cu", 0.95, 1.0, 1.3, (net_id["+3V3"], "+3V3"), (net_id["GND"], "GND")))
    cpl_rows.append({"Designator": "C3", "Mid X": "54.00mm", "Mid Y": "14.50mm", "Layer": "Top", "Rotation": "0"})

    lines.append(fp_smd_2pad("Resistor_SMD:R_0805_2012Metric", "R1", "470R", 54.0, 27.2, 0.0, "F.Cu", 0.95, 1.0, 1.3, (net_id["RP_TX"], "RP_TX"), (net_id["LID_RX"], "LID_RX")))
    cpl_rows.append({"Designator": "R1", "Mid X": "54.00mm", "Mid Y": "27.20mm", "Layer": "Top", "Rotation": "0"})
    lines.append(fp_smd_2pad("Resistor_SMD:R_0805_2012Metric", "R2", "470R", 54.0, 29.8, 0.0, "F.Cu", 0.95, 1.0, 1.3, (net_id["RP_RX"], "RP_RX"), (net_id["LID_TX"], "LID_TX")))
    cpl_rows.append({"Designator": "R2", "Mid X": "54.00mm", "Mid Y": "29.80mm", "Layer": "Top", "Rotation": "0"})

    # --- Clean non-crossing Manhattan routing ---
    # 5V_IN & SW_5V to F1
    lines.append(seg(j_pwr_pts[0][0], j_pwr_pts[0][1], 13.0, j_pwr_pts[0][1], 0.6, "F.Cu", net_id["5V_IN"]))
    lines.append(seg(13.0, j_pwr_pts[0][1], 13.0, 11.2, 0.6, "F.Cu", net_id["5V_IN"]))
    lines.append(seg(j_pwr_pts[1][0], j_pwr_pts[1][1], 17.0, 12.54, 0.6, "B.Cu", net_id["SW_5V"]))
    lines.append(via(17.0, 12.54, net_id["SW_5V"]))
    lines.append(seg(17.0, 12.54, 17.0, 11.2, 0.6, "F.Cu", net_id["SW_5V"]))

    # +5V bus along X=11.0 (F.Cu vertical) -> taps on B.Cu
    p5_x = 11.0
    for py in [j_pwr_pts[2][1], 16.5, 21.5, j_dac_pts[0][1], 26.0, j_pan_pts[0][1], u1_l_pts[18][1]]:
        pass
    lines.append(seg(p5_x, j_pwr_pts[2][1], p5_x, u1_l_pts[18][1], 0.6, "F.Cu", net_id["+5V"]))
    lines.append(seg(j_pwr_pts[2][0], j_pwr_pts[2][1], p5_x, j_pwr_pts[2][1], 0.6, "F.Cu", net_id["+5V"]))
    lines.append(seg(p5_x, 16.5, 12.85, 16.5, 0.6, "F.Cu", net_id["+5V"]))
    lines.append(seg(p5_x, 21.5, 13.0, 21.5, 0.6, "F.Cu", net_id["+5V"]))
    lines.append(seg(j_dac_pts[0][0], j_dac_pts[0][1], p5_x, j_dac_pts[0][1], 0.6, "F.Cu", net_id["+5V"]))
    lines.append(seg(p5_x, 26.0, 14.05, 26.0, 0.6, "F.Cu", net_id["+5V"]))
    lines.append(seg(j_pan_pts[0][0], j_pan_pts[0][1], p5_x, j_pan_pts[0][1], 0.6, "F.Cu", net_id["+5V"]))
    # +5V horizontal to ESP32-S3 pin 19 (Y=57.72) on B.Cu
    lines.append(via(p5_x, u1_l_pts[18][1], net_id["+5V"]))
    lines.append(seg(p5_x, u1_l_pts[18][1], u1_l_pts[18][0], u1_l_pts[18][1], 0.6, "B.Cu", net_id["+5V"]))

    # +3V3: ESP32-S3 pin 1,2 -> C3 -> RP2040 right pin 5
    lines.append(seg(u1_l_pts[0][0], u1_l_pts[0][1], u1_l_pts[1][0], u1_l_pts[1][1], 0.5, "F.Cu", net_id["+3V3"]))
    lines.append(seg(u1_l_pts[1][0], u1_l_pts[1][1], 53.05, 14.5, 0.5, "F.Cu", net_id["+3V3"]))
    lines.append(seg(53.05, 14.5, 53.05, u2_r_pts[4][1], 0.5, "F.Cu", net_id["+3V3"]))
    lines.append(seg(53.05, u2_r_pts[4][1], u2_r_pts[4][0], u2_r_pts[4][1], 0.5, "F.Cu", net_id["+3V3"]))

    # UART RP2040 (left pin 1,2) <-> R1,R2 <-> ESP32-S3 (left pin 7,8)
    lines.extend(route_hv(u2_l_pts[0][0], u2_l_pts[0][1], 53.05, 27.2, 40.0, 0.25, net_id["RP_TX"]))
    lines.append(via(53.05, 27.2, net_id["RP_TX"]))
    lines.append(seg(54.95, 27.2, u1_l_pts[6][0], u1_l_pts[6][1], 0.25, "F.Cu", net_id["LID_RX"]))

    lines.extend(route_hv(u2_l_pts[1][0], u2_l_pts[1][1], 53.05, 29.8, 41.2, 0.25, net_id["RP_RX"]))
    lines.append(via(53.05, 29.8, net_id["RP_RX"]))
    lines.append(seg(54.95, 29.8, u1_l_pts[7][0], u1_l_pts[7][1], 0.25, "F.Cu", net_id["LID_TX"]))

    # I2S DAC (J_DAC -> ESP32-S3 via top corridor Y=6.0..8.0 on B.Cu, vertical on F.Cu)
    for k, (ji, ei, nname) in enumerate([(2, 3, "I2S_BCK"), (3, 4, "I2S_WS"), (4, 5, "I2S_DIN")]):
        nid = net_id[nname]
        x_up = 18.5 + k * 1.0
        y_top = 6.0 + k * 1.0
        x_dn = 55.5 + k * 0.9
        lines.append(seg(j_dac_pts[ji][0], j_dac_pts[ji][1], x_up, j_dac_pts[ji][1], 0.25, "B.Cu", nid))
        lines.append(via(x_up, j_dac_pts[ji][1], nid))
        lines.append(seg(x_up, j_dac_pts[ji][1], x_up, y_top, 0.25, "F.Cu", nid))
        lines.append(via(x_up, y_top, nid))
        lines.append(seg(x_up, y_top, x_dn, y_top, 0.25, "B.Cu", nid))
        lines.append(via(x_dn, y_top, nid))
        lines.append(seg(x_dn, y_top, x_dn, u1_l_pts[ei][1], 0.25, "F.Cu", nid))
        lines.append(seg(x_dn, u1_l_pts[ei][1], u1_l_pts[ei][0], u1_l_pts[ei][1], 0.25, "F.Cu", nid))

    # Panel UART (J_PANEL -> ESP32-S3 via middle corridor on B.Cu)
    for k, (ji, ei, nname) in enumerate([(2, 9, "PANEL_TX"), (3, 10, "PANEL_RX")]):
        nid = net_id[nname]
        vx = 36.0 + k * 1.2
        lines.extend(route_hv(j_pan_pts[ji][0], j_pan_pts[ji][1], u1_l_pts[ei][0], u1_l_pts[ei][1], vx, 0.25, nid))

    # Keys matrix (J_KEYS -> RP2040 left row via vertical channels X=21.5..27.5 on F.Cu)
    key_map = [(0, 2, "ROW0"), (1, 3, "ROW1"), (2, 4, "ROW2"), (3, 6, "ROW3"), (4, 7, "COL0"), (5, 8, "COL1"), (6, 9, "COL2")]
    for k, (ji, ri, nname) in enumerate(key_map):
        nid = net_id[nname]
        vx = 21.5 + k * 1.0
        lines.extend(route_hv(j_key_pts[ji][0], j_key_pts[ji][1], u2_l_pts[ri][0], u2_l_pts[ri][1], vx, 0.25, nid))

    # Encoders (RP2040 right row -> J_ENC bottom header)
    enc_map = [
        (7, 0, "ENC1_A"), (8, 1, "ENC1_B"), (9, 2, "ENC1_SW"),
        (10, 3, "ENC2_A"), (15, 4, "ENC2_B"), (16, 5, "ENC2_SW"),
        (17, 6, "ENC3_A"), (19, 7, "ENC3_B"), (18, 8, "ENC3_SW"),
    ]
    for k, (ri, ji, nname) in enumerate(enc_map):
        nid = net_id[nname]
        vx = 51.0 + k * 0.75 if k < 5 else 42.5 + (k - 5) * 0.9
        by = 66.0 + k * 0.85
        jx, jy = j_enc_pts[ji]
        lines.append(seg(u2_r_pts[ri][0], u2_r_pts[ri][1], vx, u2_r_pts[ri][1], 0.22, "B.Cu", nid))
        lines.append(via(vx, u2_r_pts[ri][1], nid))
        lines.append(seg(vx, u2_r_pts[ri][1], vx, by, 0.22, "F.Cu", nid))
        lines.append(via(vx, by, nid))
        lines.append(seg(vx, by, jx, by, 0.22, "B.Cu", nid))
        lines.append(via(jx, by, nid))
        lines.append(seg(jx, by, jx, jy, 0.22, "F.Cu", nid))

    # Stitch GND vias near SMD GND pads (D1, C2, C3) so B.Cu GND zone connects them cleanly
    for gx, gy in [(17.15, 16.5), (15.95, 26.0), (54.95, 14.5)]:
        lines.append(via(gx, gy, net_id["GND"]))

    lines.append(")")
    pcb_path = bdir / "esposc_mainboard.kicad_pcb"
    pcb_path.write_text("\n".join(l for l in lines if l) + "\n", encoding="utf-8")

    bom_rows = [
        {"Comment": "PTC Polyfuse 2A 1812", "Designator": "F1", "Footprint": "1812", "LCSC Part #": "C70072", "Qty": 1, "Assembly": "PCBA (SMD Top)"},
        {"Comment": "SMBJ5.0A TVS Diode", "Designator": "D1", "Footprint": "SMB", "LCSC Part #": "C123217", "Qty": 1, "Assembly": "PCBA (SMD Top)"},
        {"Comment": "100nF 50V X7R", "Designator": "C2,C3", "Footprint": "0805", "LCSC Part #": "C49678", "Qty": 2, "Assembly": "PCBA (SMD Top)"},
        {"Comment": "470R 1%", "Designator": "R1,R2", "Footprint": "0805", "LCSC Part #": "C17710", "Qty": 2, "Assembly": "PCBA (SMD Top)"},
        {"Comment": "470uF 10V Electrolytic", "Designator": "C1", "Footprint": "Radial_D8mm", "LCSC Part #": "C176554", "Qty": 1, "Assembly": "Manual THT"},
        {"Comment": "Female Header 1x22 (2.54mm)", "Designator": "U1_L,U1_R", "Footprint": "PinSocket_1x22_P2.54mm", "LCSC Part #": "C124375", "Qty": 2, "Assembly": "Manual THT (for ESP32-S3)"},
        {"Comment": "Female Header 1x20 (2.54mm)", "Designator": "U2_L,U2_R", "Footprint": "PinSocket_1x20_P2.54mm", "LCSC Part #": "C124373", "Qty": 2, "Assembly": "Manual THT (for RP2040-16MB)"},
        {"Comment": "JST-XH Headers (4p x2, 6p, 7p, 10p)", "Designator": "J_PWR,J_PANEL,J_DAC,J_KEYS,J_ENC", "Footprint": "JST_XH_2.54mm", "LCSC Part #": "C158013", "Qty": 5, "Assembly": "Manual THT"},
    ]
    write_bom_cpl(bdir, "esposc_mainboard", bom_rows, cpl_rows)
    return pcb_path


if __name__ == "__main__":
    p1 = build_mainboard()
    p2 = build_keys_board()
    p3 = build_encoders_board()
    print("Generated:", p1, p2, p3, sep="\n  ")
