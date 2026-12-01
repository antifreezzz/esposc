#!/usr/bin/env python3
"""Экспорт всех деталей каркаса esposc v1 в STL, проверка коллизий и рендер превью."""
import argparse
import json
import re
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
SCAD_MAIN = HERE / "esposc_frame.scad"
SCAD_JSON = HERE / "esposc_frame.json"

EXPORT_JOBS = [
    # (filename, view_mode, extra_defines, qty, print_note)
    ("base-frame.stl",    "base_frame",    {}, 1, "дном вниз, 0 поддержек"),
    ("corner-post.stl",   "corner_post",   {}, 4, "вертикально, 0 поддержек"),
    ("rear-panel.stl",    "rear_panel",    {}, 1, "наружной стороной вверх, 0 поддержек"),
    ("left-wall.stl",     "left_wall",     {}, 1, "плашмя, 0 поддержек"),
    ("right-wall.stl",    "right_wall",    {}, 1, "плашмя, 0 поддержек"),
    ("side-wall-door.stl", "side_wall_door", {}, 2, "плашмя, кулачком вверх, 0 поддержек"),
    ("front-wall.stl",    "front_wall",    {}, 1, "плашмя, 0 поддержек"),
    ("lid.stl",           "lid",           {}, 1, "лицом вниз, 0 поддержек"),
    ("display-clamp.stl", "display_clamp", {}, 4, "плашмя, 0 поддержек"),
]

DIM_VARS = (
    "frame_w", "frame_d", "base_t", "wall_h", "lid_t",
    "wall_margin", "wall_t", "post_size", "post_slot_depth", "wall_end_clear",
)


def run_openscad(args: list[str], check: bool = True) -> subprocess.CompletedProcess:
    cmd = ["openscad", "--backend=manifold", *args]
    res = subprocess.run(cmd, capture_output=True, text=True)
    if check and res.returncode != 0:
        raise RuntimeError(f"OpenSCAD error ({res.returncode}):\n{res.stderr}\n{res.stdout}")
    return res


def load_presets() -> dict[str, dict[str, str]]:
    if not SCAD_JSON.exists():
        return {}
    data = json.loads(SCAD_JSON.read_text(encoding="utf-8"))
    sets = data.get("parameterSets", {})
    return sets if isinstance(sets, dict) else {}


def read_scad_defaults() -> dict[str, float]:
    text = SCAD_MAIN.read_text(encoding="utf-8")
    nums: dict[str, float] = {}
    for var in DIM_VARS:
        m = re.search(rf"^{var}\s*=\s*([0-9.]+)", text, re.M)
        if m:
            nums[var] = float(m.group(1))
    return nums


def effective_dims(preset: str | None, presets: dict[str, dict[str, str]]) -> dict[str, float]:
    dims = read_scad_defaults()
    if preset and preset in presets:
        for var in DIM_VARS:
            if var in presets[preset]:
                try:
                    dims[var] = float(presets[preset][var])
                except (TypeError, ValueError):
                    pass
    return dims


def format_dims_summary(dims: dict[str, float]) -> str:
    w = dims.get("frame_w", 0.0)
    d = dims.get("frame_d", 0.0)
    h = dims.get("base_t", 0.0) + dims.get("wall_h", 0.0) + dims.get("lid_t", 0.0)
    return f"{w:g} x {d:g} x {h:g} мм (wall_h={dims.get('wall_h', 0.0):g})"


def choose_preset(cli_preset: str | None, presets: dict[str, dict[str, str]]) -> str | None:
    names = list(presets.keys())
    if cli_preset is not None:
        if cli_preset in ("", "0", "default", "defaults"):
            return None
        if cli_preset in presets:
            return cli_preset
        if cli_preset.isdigit() and 1 <= int(cli_preset) <= len(names):
            return names[int(cli_preset) - 1]
        raise SystemExit(f"Неизвестный пресет '{cli_preset}'. Доступные: 0 (default), {', '.join(names)}")

    if not names:
        return None

    print("=== Выбор конфигурации (пресета) ===")
    print(f"  0) По умолчанию из esposc_frame.scad  [{format_dims_summary(effective_dims(None, presets))}]")
    for idx, name in enumerate(names, 1):
        print(f"  {idx}) {name:30s} [{format_dims_summary(effective_dims(name, presets))}]")

    while True:
        try:
            raw = input(f"Введите номер [0-{len(names)}] или имя пресета (Enter = 0): ").strip()
        except EOFError:
            print("  (EOF на вводе — используется 0: базовые параметры esposc_frame.scad)")
            return None
        if raw in ("", "0", "default", "defaults"):
            return None
        if raw.isdigit() and 1 <= int(raw) <= len(names):
            return names[int(raw) - 1]
        if raw in presets:
            return raw
        print(f"  Неверный выбор '{raw}'. Введите число 0..{len(names)} или точное имя пресета.")


def preset_cli_args(preset: str | None) -> list[str]:
    if not preset:
        return []
    return ["-p", str(SCAD_JSON), "-P", preset]


def stl_stats(path: Path) -> tuple[int, tuple[float, float, float, float, float, float], float]:
    data = path.read_bytes()
    if len(data) < 84:
        raise ValueError(f"{path}: invalid binary STL (size={len(data)})")
    count = struct.unpack("<I", data[80:84])[0]
    expected_len = 84 + count * 50
    if len(data) != expected_len:
        text = data.decode("utf-8", errors="ignore")
        if text.lstrip().startswith("solid"):
            verts = re.findall(r"vertex\s+([-\d.eE+]+)\s+([-\d.eE+]+)\s+([-\d.eE+]+)", text)
            xs = [float(v[0]) for v in verts]
            ys = [float(v[1]) for v in verts]
            zs = [float(v[2]) for v in verts]
            vol6 = 0.0
            for idx in range(0, len(verts), 3):
                v0 = [float(c) for c in verts[idx]]
                v1 = [float(c) for c in verts[idx + 1]]
                v2 = [float(c) for c in verts[idx + 2]]
                cx = v1[1] * v2[2] - v1[2] * v2[1]
                cy = v1[2] * v2[0] - v1[0] * v2[2]
                cz = v1[0] * v2[1] - v1[1] * v2[0]
                vol6 += v0[0] * cx + v0[1] * cy + v0[2] * cz
            return len(verts) // 3, (min(xs), max(xs), min(ys), max(ys), min(zs), max(zs)), abs(vol6) / 6.0
        raise ValueError(f"{path}: truncated STL ({len(data)} != {expected_len})")
    xs, ys, zs = [], [], []
    vol6 = 0.0
    off = 84
    for _ in range(count):
        vals = struct.unpack("<12fH", data[off:off + 50])
        for k in (3, 6, 9):
            xs.append(vals[k])
            ys.append(vals[k + 1])
            zs.append(vals[k + 2])
        v0x, v0y, v0z = vals[3], vals[4], vals[5]
        v1x, v1y, v1z = vals[6], vals[7], vals[8]
        v2x, v2y, v2z = vals[9], vals[10], vals[11]
        cx = v1y * v2z - v1z * v2y
        cy = v1z * v2x - v1x * v2z
        cz = v1x * v2y - v1y * v2x
        vol6 += v0x * cx + v0y * cy + v0z * cz
        off += 50
    return count, (min(xs), max(xs), min(ys), max(ys), min(zs), max(zs)), abs(vol6) / 6.0


def export_stls(out_dir: Path, preset: str | None) -> None:
    out_dir.mkdir(parents=True, exist_ok=True)
    label = preset if preset else "esposc_frame.scad (по умолчанию)"
    print(f"\n=== Экспорт STL (Manifold) — пресет: {label} ===")
    p_args = preset_cli_args(preset)
    for filename, view_mode, defines, qty, note in EXPORT_JOBS:
        out_path = out_dir / filename
        args = [*p_args, "-D", f'view_mode="{view_mode}"']
        for k, v in defines.items():
            args.extend(["-D", f"{k}={v}"])
        args.extend(["-o", str(out_path), str(SCAD_MAIN)])
        res = run_openscad(args)
        for line in res.stderr.splitlines():
            if "WARNING" in line or "ERROR" in line:
                print(f"  [!] {filename}: {line}")
        tris, (x0, x1, y0, y1, z0, z1), vol = stl_stats(out_path)
        if tris == 0 or vol <= 0:
            raise RuntimeError(f"{filename}: empty geometry exported")
        if abs(z0) > 1e-3:
            raise RuntimeError(f"{filename}: Z_min={z0:.4f} != 0 (not flat on print bed!)")
        print(
            f"  {filename:20s} x{qty}  tris={tris:5d}  "
            f"({x1 - x0:6.2f} x {y1 - y0:6.2f} x {z1 - z0:5.2f} мм)  [{note}]"
        )


def check_pair(name_a: str, expr_a: str, name_b: str, expr_b: str, tmp_dir: Path, p_args: list[str]) -> tuple[bool, str]:
    scad_file = tmp_dir / "check.scad"
    stl_file = tmp_dir / "check.stl"
    scad_file.write_text(
        f'include <{SCAD_MAIN}>\n'
        f'union() {{\n'
        f'    translate([-100, -100, -100]) cube([1, 1, 1]);\n'
        f'    intersection() {{\n'
        f'        {expr_a};\n'
        f'        {expr_b};\n'
        f'    }}\n'
        f'}}\n',
        encoding="utf-8",
    )
    run_openscad([*p_args, "-D", 'view_mode="none"', "-o", str(stl_file), str(scad_file)])
    tris, (x0, x1, y0, y1, z0, z1), total_vol = stl_stats(stl_file)
    overlap_vol = max(0.0, total_vol - 1.0)
    # Маркерный куб 1x1x1 в [-100,-99]^3 имеет объём ровно 1.0 мм^3; касания по граням имеют объём ~0.
    if overlap_vol <= 1e-3 and (tris <= 12 or x1 <= -98.9 or overlap_vol <= 1e-4):
        return True, ""
    return False, (
        f"COLLISION {name_a} <-> {name_b}: vol={overlap_vol:.4f} mm^3, tris={tris}, "
        f"bbox=({x0:.2f}..{x1:.2f}, {y0:.2f}..{y1:.2f}, {z0:.2f}..{z1:.2f})"
    )


def run_collision_checks(preset: str | None) -> None:
    print("\n=== Проверка пересечений (3D Manifold intersection) ===")
    p_args = preset_cli_args(preset)
    shell_parts = [
        ("base_frame",     "base_frame()"),
        ("corner_posts",   "corner_posts_assembled(0)"),
        ("rear_panel",     "rear_panel()"),
        ("left_wall",      "left_wall()"),
        ("right_wall",     "right_wall()"),
        ("left_wall_door", "left_wall_door_check()"),
        ("right_wall_door", "right_wall_door_check()"),
        ("front_wall",     "front_wall()"),
        ("lid",            "lid()"),
        ("display_clamps", "display_clamps_assembled(0)"),
    ]
    elec_parts = [
        ("guition_panel",  "elec_guition_panel(solid_only = true)"),
        ("devkit_carrier", "elec_devkit_carrier(solid_only = true)"),
        ("dac_pcm5102",    "elec_dac_pcm5102()"),
        ("usb_bsp",        "elec_usb_bsp()"),
        ("rear_conns",     "elec_rear_connectors()"),
    ]

    failures = []
    checks = 0
    with tempfile.TemporaryDirectory() as tmp:
        tmp_dir = Path(tmp)
        for i in range(len(shell_parts)):
            for j in range(i + 1, len(shell_parts)):
                na, ea = shell_parts[i]
                nb, eb = shell_parts[j]
                checks += 1
                ok, msg = check_pair(na, ea, nb, eb, tmp_dir, p_args)
                if not ok:
                    failures.append(msg)
                    print(f"  [FAIL] {msg}")
        for na, ea in shell_parts:
            for nb, eb in elec_parts:
                checks += 1
                ok, msg = check_pair(na, ea, nb, eb, tmp_dir, p_args)
                if not ok:
                    failures.append(msg)
                    print(f"  [FAIL] {msg}")
        for i in range(len(elec_parts)):
            for j in range(i + 1, len(elec_parts)):
                na, ea = elec_parts[i]
                nb, eb = elec_parts[j]
                checks += 1
                ok, msg = check_pair(na, ea, nb, eb, tmp_dir, p_args)
                if not ok:
                    failures.append(msg)
                    print(f"  [FAIL] {msg}")

    if failures:
        raise RuntimeError(f"{len(failures)} collision(s) detected out of {checks} checks")
    print(f"  OK: {checks} проверок (корпус-корпус, корпус-электроника и электроника-электроника) — пересечений НЕТ.")


def render_previews(preview_dir: Path, preset: str | None, dims: dict[str, float]) -> None:
    preview_dir.mkdir(parents=True, exist_ok=True)
    print("\n=== Рендер PNG превью ===")
    p_args = preset_cli_args(preset)
    cx = dims["frame_w"] / 2.0
    cy = dims["frame_d"] / 2.0
    rear_ty = dims["frame_d"] - dims["wall_margin"]
    # OpenSCAD --camera=tx,ty,tz,rx,ry,rz,dist (rz=0: камера со стороны -Y, смотрит в +Y)
    previews = [
        (
            "01_assembly_iso.png",
            [*p_args, "-D", 'view_mode="assembly"', "-D", "explode=0", "-D", "show_electronics=true",
             "-D", "show_lid=true", "-D", "show_walls=true",
             f"--camera={cx:g},{cy:g},22,55,0,325,410"],
        ),
        (
            "02_exploded.png",
            [*p_args, "-D", 'view_mode="assembly"', "-D", "explode=0.7", "-D", "show_electronics=true",
             "-D", "show_lid=true", "-D", "show_walls=true",
             f"--camera={cx:g},{cy:g},28,58,0,325,540"],
        ),
        (
            "03_interior_open.png",
            [*p_args, "-D", 'view_mode="assembly"', "-D", "explode=0", "-D", "show_lid=false",
             "-D", "show_walls=false", "-D", "show_electronics=true",
             f"--camera={cx:g},{cy:g},12,48,0,325,400"],
        ),
        (
            "04_lid_underside.png",
            [*p_args, "-D", 'view_mode="lid_underside"', f"--camera={cx:g},{cy:g},8,52,0,35,390"],
        ),
        (
            "05_rear_panel.png",
            [*p_args, "-D", 'view_mode="assembly"', "-D", "explode=0", "-D", "show_electronics=true",
             "-D", "show_lid=true", "-D", "show_walls=true",
             f"--camera={cx:g},{rear_ty:g},22,82,0,180,350"],
        ),
        (
            "06_side_door_open.png",
            [*p_args, "-D", 'view_mode="assembly"', "-D", "explode=0", "-D", "show_electronics=true",
             "-D", "show_lid=true", "-D", "show_walls=true", "-D", "side_wall_door_open=95",
             f"--camera={cx:g},{cy:g},22,55,0,325,410"],
        ),
    ]
    for name, extra_args in previews:
        out_png = preview_dir / name
        run_openscad([
            "--imgsize=1200,900",
            "--colorscheme=Tomorrow",
            *extra_args,
            "-o", str(out_png),
            str(SCAD_MAIN),
        ])
        print(f"  {name} ({out_png.stat().st_size // 1024} KB)")


def print_bom_and_sheets(dims: dict[str, float]) -> None:
    span_x = dims["frame_w"] - 2 * (dims["post_size"] - dims["post_slot_depth"] + dims["wall_end_clear"])
    span_y = dims["frame_d"] - 2 * (dims["post_size"] - dims["post_slot_depth"] + dims["wall_end_clear"])
    print("\n=== Карта раскроя (если 3 стенки резать из листа 3 мм) ===")
    print(f"  Левая / Правая стенка (2 шт): {span_y:.1f} x {dims['wall_h']:.1f} x {dims['wall_t']:.1f} мм")
    print(f"  Передняя стенка       (1 шт): {span_x:.1f} x {dims['wall_h']:.1f} x {dims['wall_t']:.1f} мм")
    print("\n=== Крепёж (всё вкручивается прямо в PETG) ===")
    print("  8x  M3x10 (или M3x8)  DIN 7991 потай — 4 снизу в дно + 4 сверху в крышку")
    print("  4x  M3x10 (или M3x8)  — прижим экрана (в 4 стойки крышки)")
    print("  4x  M2.5x6 (или M2.5x5) — крепление макетки носителя DevKitC")
    print("  На каждую боковую стенку с дверцей (side_wall_service):")
    print("    1x  M3x6 DIN 7991 потай — защёлка дверцы (резьба в 3 мм стенки, заподлицо)")
    print("    1x  филамент 1.75 мм, 21.5 мм — ось петли")
    print("  4x  Резиновые ножки ⌀10 x 2 мм в углубления на дне")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--preset", help="Имя пресета из esposc_frame.json, его номер или '0'/'default'")
    parser.add_argument("--skip-collisions", action="store_true")
    parser.add_argument("--skip-previews", action="store_true")
    args = parser.parse_args()

    presets = load_presets()
    preset = choose_preset(args.preset, presets)
    dims = effective_dims(preset, presets)

    export_stls(HERE / "stl", preset)
    if not args.skip_collisions:
        run_collision_checks(preset)
    if not args.skip_previews:
        render_previews(HERE / "previews", preset, dims)
    print_bom_and_sheets(dims)
    return 0


if __name__ == "__main__":
    sys.exit(main())
