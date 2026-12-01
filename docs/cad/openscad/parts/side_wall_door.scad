// =============================================================================
// parts/side_wall_door.scad — Боковая стенка с дверцей доступа (левая/правая)
//
// Одна и та же деталь ставится на любую сторону: у левой стенки дверца снаружи
// при локальном Z = -3..0, у правой — та же деталь повёрнута на 180° вокруг
// локальной оси Y (см. right_wall() в walls.scad), поэтому наружная грань
// всегда смотрит из корпуса.
//
// Локальные координаты стенки (как у left_wall_flat()):
//   X — вдоль стенки (в сборке это Y корпуса), 0..wall_span_y
//   Y — вверх (в сборке это Z корпуса), 0..wall_h
//   Z — толщина, 0 — наружная грань, wall_t — внутренняя
//
// Петля: ось вдоль Y на 1 мм внутрь от наружной грани (Z = sw_hinge_z), палец — филамент
// 1.75 мм. Три кулачка: нижний и верхний — у стенки, средний — у дверцы.
// Дверца держится одним винтом M3 снаружи (потай в дверце, резьба в стенке).
// =============================================================================

// Производные размеры окна и петли от длины стенки (работает и для 135, и для 120 мм)
sw_win_x0      = (wall_span_y - sw_win_w) / 2;
sw_win_x1      = sw_win_x0 + sw_win_w;
sw_hinge_x     = sw_win_x0 - sw_hinge_gap;
sw_door_x0     = sw_hinge_x + 1.0;      // кромка полотна на 1 мм от оси петли
sw_door_x1     = sw_win_x1 + sw_latch_gap;
sw_door_y0     = sw_win_y0 - 3.0;
sw_door_y1     = sw_win_y1 + 2.0;
sw_latch_x     = sw_win_x1 + sw_latch_offset;
sw_latch_y     = (sw_door_y0 + sw_door_y1) / 2;

// Производные размеры петли
sw_win_r       = 2.0;
sw_door_r      = 2.5;
sw_hinge_z     = 1.0;   // ось петли от наружной грани (палец не выступает наружу)
sw_knuckle_h   = (sw_win_y1 - sw_win_y0) / 3;
sw_kb0         = sw_win_y0;
sw_kb1         = sw_win_y0 + sw_knuckle_h - sw_knuckle_clear;
sw_kd0         = sw_kb1 + 2 * sw_knuckle_clear;
sw_kd1         = sw_kd0 + sw_knuckle_h - 2 * sw_knuckle_clear;
sw_kt0         = sw_kd1 + 2 * sw_knuckle_clear;
sw_kt1         = sw_win_y1;
sw_pin_y0      = sw_kb0 + 0.5;          // глухое дно отверстия
sw_pin_y1      = wall_h;                // выход через верхнюю кромку, под крышкой
sw_notch_x     = sw_hinge_x + sw_knuckle_d / 2 + sw_knuckle_clear + 0.15;

// ---------- Стенка (каркас с окном и кулачками петли) ----------
module side_wall_service_flat() {
    ch = (wall_mode == "printed") ? wall_chamfer : 0;

    difference() {
        union() {
            difference() {
                chamfered_block_xy(wall_span_y, wall_h, wall_t, ch);

                // Окно доступа (сквозное)
                translate([0, 0, -eps])
                    linear_extrude(height = wall_t + 2 * eps)
                        rrect_2d(sw_win_x0, sw_win_y0, sw_win_x1, sw_win_y1, sw_win_r);

                // Гнездо под средний кулачок дверцы
                translate([sw_hinge_x, sw_kd0 - sw_knuckle_clear, sw_hinge_z])
                    rotate([-90, 0, 0])
                        cylinder(d = sw_knuckle_d + 2 * sw_knuckle_clear,
                                 h = (sw_kd1 - sw_kd0) + 2 * sw_knuckle_clear);
            }

            // Два кулачка стенки: бобышки только на наружной грани (Z <= 0)
            for (yy = [[sw_kb0, sw_kb1], [sw_kt0, sw_kt1]])
                difference() {
                    translate([sw_hinge_x, yy[0], sw_hinge_z])
                        rotate([-90, 0, 0])
                            cylinder(d = sw_knuckle_d, h = yy[1] - yy[0]);
                    translate([0, 0, 0])
                        cube([wall_span_y, wall_h, 10]);
                }
        }

        // Отверстие под палец петли: от глухого дна в нижнем кулачке
        // до верхней кромки стенки (палец вставляется сверху, под крышкой)
        translate([sw_hinge_x, sw_pin_y0, sw_hinge_z])
            rotate([-90, 0, 0])
                cylinder(d = sw_pin_hole_d, h = sw_pin_y1 - sw_pin_y0 + eps);

        // Пилот под винт защёлки M3 (резьба в 3 мм стенки)
        translate([sw_latch_x, sw_latch_y, -eps])
            cylinder(d = m3_tap_d, h = wall_t + 2 * eps);
        // Заходная фаска на входе в пилот с наружной стороны
        translate([sw_latch_x, sw_latch_y, -eps])
            cylinder(d1 = m3_tap_d + 1.0, d2 = m3_tap_d, h = 0.5);
    }
}

// ---------- Дверца (отдельная печатная деталь) ----------
module side_wall_door_flat() {
    difference() {
        union() {
            // Полотно дверцы снаружи стенки: локально Z = -wall_t .. 0
            translate([0, 0, -wall_t])
                linear_extrude(height = wall_t)
                    rrect_2d(sw_door_x0, sw_door_y0, sw_door_x1, sw_door_y1, sw_door_r);

            // Средний кулачок петли, входит в гнездо стенки
            translate([sw_hinge_x, sw_kd0, sw_hinge_z])
                rotate([-90, 0, 0])
                    cylinder(d = sw_knuckle_d, h = sw_kd1 - sw_kd0);
        }

        // Вырезы под кулачки стенки (сквозь полотно, до кулачка дверцы)
        for (yy = [[sw_kb0 - 0.2, sw_kd0], [sw_kd1, sw_kt1 + 0.2]])
            translate([sw_door_x0 - eps, yy[0], -wall_t - eps])
                cube([sw_notch_x - sw_door_x0 + eps, yy[1] - yy[0], wall_t + 2 * eps]);

        // Сквозное отверстие под винт защёлки + потай снаружи
        translate([sw_latch_x, sw_latch_y, -wall_t - eps])
            cylinder(d = m3_clear_d, h = wall_t + 2 * eps);
        countersink_down_z(sw_latch_x, sw_latch_y, -wall_t,
                           m3_csink_d, m3_clear_d, m3_csink_h);

        // Отверстие под палец петли в среднем кулачке
        translate([sw_hinge_x, sw_kd0 - eps, sw_hinge_z])
            rotate([-90, 0, 0])
                cylinder(d = sw_pin_hole_d, h = (sw_kd1 - sw_kd0) + 2 * eps);
    }
}

// ---------- Сборка: дверца на петле, угол открытия из параметра ----------
module side_wall_door_assembled() {
    translate([sw_hinge_x, 0, sw_hinge_z])
        rotate([0, side_wall_door_open, 0])
            translate([-sw_hinge_x, 0, -sw_hinge_z])
                side_wall_door_flat();
}

// ---------- Печатные позы ----------
// Стенка: наружная грань вверх (кулачки петли сверху), внутренняя — на столе.
module side_wall_service_print() {
    translate([0, wall_h, wall_t])
        rotate([180, 0, 0])
            side_wall_service_flat();
}

// Дверца: наружная грань на столе, кулачок и потай сверху.
module side_wall_door_print() {
    translate([0, 0, wall_t])
        side_wall_door_flat();
}
