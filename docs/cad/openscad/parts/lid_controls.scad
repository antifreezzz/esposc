// =============================================================================
// parts/lid_controls.scad — Вариант 3 наполнения крышки:
//   - 3× энкодера KY-040 (HW-040) вертикально вдоль правой кромки экрана
//   - 12× механических клавиш MX (матрица 3×4 справа от энкодеров)
//   - Отдельный тестовый блок controls_test_block() для примерки на корпусе
//
// Печатается лицом вниз (z_top на столе) без единой поддержки:
//   - под энкодерами толщина крышки 2.5 мм (гайка M7 накручивается с запасом),
//   - под матрицей MX снизу локальное утолщение +1.0 мм (итого 3.5 мм, как в
//     mx_switch_test.scad): верхняя полка 1.5 мм под защёлки + нижний карман 2.0 мм.
// =============================================================================

function _enc_y_pts() = [
    for (i = [0 : enc_count - 1]) enc_y0 + i * enc_pitch_y
];

function _mx_x_pts() = [
    for (c = [0 : mx_cols - 1]) mx_x0 + c * mx_pitch_x
];

function _mx_y_pts() = [
    for (r = [0 : mx_rows - 1]) mx_y0 + r * mx_pitch_y
];

// Границы локального утолщения снизу под матрицу MX (Z = z_lid - mx_boss_extra_t .. z_lid)
function _mx_boss_bounds() = [
    mx_x0 - (mx_cutout / 2 + mx_clip_relief) - 0.8,
    mx_y0 - (mx_cutout / 2 + mx_clip_relief) - 1.2,
    mx_x0 + (mx_cols - 1) * mx_pitch_x + (mx_cutout / 2 + mx_clip_relief) + 0.5,
    mx_y0 + (mx_rows - 1) * mx_pitch_y + (mx_cutout / 2 + mx_clip_relief) + 1.2
];

// Локальное утолщение под MX-свитчи (добавляется к крышке снизу)
module lid_controls_bosses(x1_override = -1) {
    if (mx_boss_extra_t > 0.01) {
        b = _mx_boss_bounds();
        bx1 = (x1_override > 0) ? x1_override : b[2];
        rbox(b[0], b[1], z_lid - mx_boss_extra_t, bx1, b[3], z_lid + eps, 1.0);
    }
}

// Сквозной вырез и нижний карман защёлок одного MX-свитча
module _mx_switch_cutout(cx, cy) {
    z_bot = z_lid - mx_boss_extra_t;
    relief_top = z_top - mx_ledge_t;

    // 1. Верхнее сквозное окно 13.9 x 13.9 мм
    translate([cx, cy, z_bot - eps])
        linear_extrude(height = (z_top - z_bot) + 2 * eps)
            square([mx_cutout, mx_cutout], center = true);

    // 2. Нижний карман под защёлки (расширение снизу до z_top - 1.5 мм, без нависаний при печати лицом вниз)
    if (relief_top > z_bot + 0.05) {
        translate([cx, cy, z_bot - eps])
            linear_extrude(height = (relief_top - z_bot) + eps)
                square([mx_cutout + 2 * mx_clip_relief, mx_cutout + 2 * mx_clip_relief], center = true);
    }
}

// Все вырезы органов управления (вычитаются из крышки или тестового блока)
module lid_controls_cutouts(include_touch_strip = true) {
    z_bot = z_lid - mx_boss_extra_t;

    // 1. Отверстия Ø7.4 мм под втулки M7 энкодеров KY-040 (HW-040)
    for (ey = _enc_y_pts()) {
        translate([enc_x, ey, z_bot - eps])
            cylinder(d = enc_hole_d, h = (z_top - z_bot) + 2 * eps);
    }

    // 2. Матрица 12 MX-свитчей (3 x 4)
    for (kx = _mx_x_pts(), ky = _mx_y_pts()) {
        _mx_switch_cutout(kx, ky);
    }

    // 3. Полоса-карман изнутри над клавишами под сенсоры TTP223 (11x15 мм, 3 или 4 шт.)
    // Оставляет тонкую стенку touch_skin_t (0.8 мм) сверху — печатается лицом вниз без поддержек.
    if (include_touch_strip && touch_strip_enabled) {
        rbox(touch_strip_x0, touch_strip_y0, z_lid - eps,
             touch_strip_x1, touch_strip_y1, z_top - touch_skin_t, 1.0);
    }
}

// ---------- Отдельный блок для примерки на корпусе ----------
// Если энкодеры и клавиши рядом справа — одна пластина;
// если энкодеры слева от экрана (Вариант 4) — две аккуратные планки (левая под 3×KY-040 и правая под 12×MX).
ctrl_blk_x0 = (enc_x < disp_x) ? (enc_x - 10.0) : 99.0;
ctrl_blk_x1 = 173.0;
ctrl_blk_y0 = 10.5;
ctrl_blk_y1 = 104.5;

module controls_test_block() {
    difference() {
        union() {
            if (enc_x < disp_x) {
                // Левая планка под 3× KY-040 (20 x 94 x 2.5 мм)
                rbox(enc_x - 10.0, ctrl_blk_y0, z_lid, enc_x + 10.0, ctrl_blk_y1, z_top, 2.0);
                // Правая планка под 12× MX (54.5 x 76.0 x 3.5 мм)
                b = _mx_boss_bounds();
                rbox(b[0], b[1], z_lid - mx_boss_extra_t, ctrl_blk_x1, b[3], z_top, 2.0);
            } else {
                // Единая правая пластина 2.5 мм + утолщение +1.0 мм под 12 MX-свитчей
                rbox(ctrl_blk_x0, ctrl_blk_y0, z_lid, ctrl_blk_x1, ctrl_blk_y1, z_top, 2.0);
                lid_controls_bosses(x1_override = ctrl_blk_x1 - 1.0);
            }
        }
        lid_controls_cutouts(include_touch_strip = false);
    }
}

// Ориентация отдельного блока на печать: лицом вниз (z_top -> Z = 0), без поддержек
module controls_test_block_print() {
    translate([-ctrl_blk_x0, ctrl_blk_y1, z_top])
        rotate([180, 0, 0])
            controls_test_block();
}

// ---------- 3D-призраки электроники (для превью сборки и проверки коллизий) ----------
module elec_ky040_module(cx, cy, solid_only = false) {
    pcb_w = 18.5;
    pcb_l = 26.0;
    pcb_t = 1.3;
    ax_from_rear = 8.5;  // ось в 8.5 мм от короткого (+Y) края платы
    body_h = 6.2;        // высота корпуса EC11 под крышкой

    // Плата KY-040 (HW-040): 18.5 x 26.0 x 1.3 мм (пины смотрят вперёд -Y)
    color([0.11, 0.31, 0.53])
        translate([cx - pcb_w / 2, cy - (pcb_l - ax_from_rear), z_lid - body_h - pcb_t])
            cube([pcb_w, pcb_l, pcb_t]);

    // 5 площадок пайки у переднего края (-Y)
    if (!solid_only) {
        color([0.85, 0.70, 0.25])
            for (i = [0 : 4])
                translate([cx - 5.08 + i * 2.54, cy - (pcb_l - ax_from_rear) + 1.8, z_lid - body_h - pcb_t - 0.1])
                    cylinder(d = 1.6, h = 0.2);
    }

    // Металлический корпус EC11 (12.4 x 13.2 x 6.2 мм)
    color([0.62, 0.65, 0.69])
        translate([cx - 6.2, cy - 6.6, z_lid - body_h])
            cube([12.4, 13.2, body_h - 0.02]);

    // Втулка M7 + гайка сверху
    color([0.78, 0.80, 0.84]) {
        translate([cx, cy, z_lid])
            cylinder(d = 7.0, h = lid_t + 4.0);
        if (!solid_only) {
            translate([cx, cy, z_top])
                cylinder(d = 11.2, h = 1.6, $fn = 6);
        }
    }

    // Ручка энкодера Ø15 x 13 мм
    if (!solid_only) {
        color([0.12, 0.13, 0.15])
            translate([cx, cy, z_top + 1.8])
                cylinder(d = 15.0, h = 13.0);
        color([0.95, 0.70, 0.25])
            translate([cx - 0.5, cy + 1.5, z_top + 14.8])
                cube([1.0, 5.2, 0.15]);
    }
}

module elec_mx_switch(cx, cy, solid_only = false) {
    // Нижний корпус свитча под верхней гранью крышки (~5.0 мм + 3.3 мм пины)
    color([0.15, 0.16, 0.18])
        translate([cx - 6.9, cy - 6.9, z_top - 5.0])
            cube([13.8, 13.8, 5.0]);
    color([0.78, 0.65, 0.25])
        translate([cx - 4.0, cy - 3.5, z_top - 8.3])
            cube([8.0, 7.0, 3.3]);

    // Верхняя часть корпуса свитча + компактный кейкап 17 x 17 x 6.2 мм
    if (!solid_only) {
        color([0.22, 0.24, 0.28])
            translate([cx - 6.8, cy - 6.8, z_top])
                cube([13.6, 13.6, 4.5]);
        color([0.26, 0.29, 0.35])
            hull() {
                translate([cx, cy, z_top + 4.0])
                    linear_extrude(height = 0.2)
                        offset(r = 1.2) square([17.0 - 2.4, 17.0 - 2.4], center = true);
                translate([cx, cy, z_top + 10.0])
                    linear_extrude(height = 0.2)
                        offset(r = 2.4) square([14.2 - 4.8, 14.2 - 4.8], center = true);
            }
    }
}

module elec_lid_controls(solid_only = false) {
    for (ey = _enc_y_pts()) {
        elec_ky040_module(enc_x, ey, solid_only = solid_only);
    }
    for (kx = _mx_x_pts(), ky = _mx_y_pts()) {
        elec_mx_switch(kx, ky, solid_only = solid_only);
    }
}
