// =============================================================================
// lib.scad — Базовые примитивы и вспомогательные модули (совместимы с Manifold)
// =============================================================================

eps = 0.02;

// 2D-прямоугольник со скруглёнными углами (от [x0, y0] до [x1, y1])
module rrect_2d(x0, y0, x1, y1, r = 0) {
    w = x1 - x0;
    h = y1 - y0;
    if (r <= 0.001) {
        translate([x0, y0]) square([w, h]);
    } else {
        rr = min(r, min(w, h) / 2 - 0.001);
        translate([x0 + rr, y0 + rr])
            offset(r = rr)
                square([w - 2 * rr, h - 2 * rr]);
    }
}

// 2D-стадион (овал-щель под USB-C), центрированный в (0, 0)
module stadium_2d(w, h) {
    r = h / 2;
    dx = max(0, w / 2 - r);
    hull() {
        translate([-dx, 0]) circle(r = r);
        translate([ dx, 0]) circle(r = r);
    }
}

// 3D-призма со скруглением в XY от [x0, y0, z0] до [x1, y1, z1]
module rbox(x0, y0, z0, x1, y1, z1, r = 0) {
    translate([0, 0, z0])
        linear_extrude(height = z1 - z0)
            rrect_2d(x0, y0, x1, y1, r);
}

// Зенковка по оси Z вверх от z_bot (потай под углом 90°, конус расширяется вниз к z_bot)
module countersink_down_z(x, y, z_bot, cs_d, clear_d, cs_h) {
    translate([x, y, z_bot - eps])
        cylinder(d1 = cs_d, d2 = clear_d, h = cs_h + eps);
}

// Зенковка по оси Z сверху вниз от z_top (потай под углом 90°, конус расширяется вверх к z_top)
module countersink_up_z(x, y, z_top, cs_d, clear_d, cs_h) {
    translate([x, y, z_top - cs_h])
        cylinder(d1 = clear_d, d2 = cs_d, h = cs_h + eps);
}

// Цилиндрическая бобышка/стойка с пилотным отверстием (от z0 до z0+h)
module standoff_pillar(x, y, z0, h, od, pilot_d, pilot_depth = -1) {
    pd = pilot_depth < 0 ? h : pilot_depth;
    difference() {
        translate([x, y, z0])
            cylinder(d = od, h = h);
        if (pilot_d > 0 && pd > 0) {
            translate([x, y, z0 + h - pd])
                cylinder(d = pilot_d, h = pd + eps);
        }
    }
}

function _rail_pts(hy, h, dir_z, slot_side, c) =
    dir_z > 0
        ? (slot_side > 0
            ? [[-hy, 0], [hy, 0], [hy, h - c], [hy - c, h], [-hy, h]]
            : [[-hy, 0], [hy, 0], [hy, h], [-hy + c, h], [-hy, h - c]])
        : (slot_side > 0
            ? [[-hy, -h], [hy - c, -h], [hy, -h + c], [hy, 0], [-hy, 0]]
            : [[-hy + c, -h], [hy, -h], [hy, 0], [-hy, 0], [-hy, -h + c]]);

// Направляющая вдоль X с заходной фаской на входном ребре со стороны паза.
// slot_side = +1 (паз в сторону +Y) или -1 (паз в сторону -Y).
// dir_z = +1 (растёт вверх от z0 — для дна) или -1 (растёт вниз от z0 — для крышки).
module guide_rail_x(x0, x1, y_center, t, h, z0, dir_z = 1, slot_side = 1, ch = 0.6) {
    if (x1 > x0 + 0.5) {
        c = min(ch, min(t * 0.45, h * 0.45));
        hy = t / 2;
        translate([x0, y_center, z0])
            rotate([90, 0, 90])
                linear_extrude(height = x1 - x0)
                    polygon(_rail_pts(hy, h, dir_z, slot_side, c));
    }
}

// Направляющая вдоль Y с заходной фаской на входном ребре со стороны паза.
// slot_side = +1 (паз в сторону +X) или -1 (паз в сторону -X).
module guide_rail_y(y0, y1, x_center, t, h, z0, dir_z = 1, slot_side = 1, ch = 0.6) {
    if (y1 > y0 + 0.5) {
        c = min(ch, min(t * 0.45, h * 0.45));
        hx = t / 2;
        translate([x_center, y1, z0])
            rotate([90, 0, 0])
                linear_extrude(height = y1 - y0)
                    polygon(_rail_pts(hx, h, dir_z, slot_side, c));
    }
}

// Вычитание списка интервалов gaps [[a, b], ...] из отрезка [start, end]
function subtract_gaps(start, end, gaps, idx = 0) =
    idx >= len(gaps) ? [[start, end]] :
    let(
        g0 = gaps[idx][0],
        g1 = gaps[idx][1],
        left = g0 > start + 0.5 ? [[start, min(end, g0)]] : [],
        right = g1 < end - 0.5 ? subtract_gaps(max(start, g1), end, gaps, idx + 1) : []
    )
    (g1 <= start || g0 >= end) ? subtract_gaps(start, end, gaps, idx + 1)
                               : concat(left, right);

// Прямоугольная пластина со скруглением/фаской на всех рёбрах (по толщине t вдоль Z)
// При ch > 0 делает аккуратную заходную фаску на верхнем и нижнем периметрах.
module chamfered_block_xy(w, h, t, ch = 0) {
    if (ch <= 0.001) {
        cube([w, h, t]);
    } else {
        c = min(ch, t * 0.25);
        hull() {
            translate([c, c, 0]) cube([w - 2 * c, h - 2 * c, t]);
            translate([0, 0, c]) cube([w, h, t - 2 * c]);
        }
    }
}
