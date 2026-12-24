// =============================================================================
// parts/lid.scad — Верхняя крышка корпуса (версия 1: только окно экрана, справа гладко)
// Печатается лицом вниз (Z = z_top на столе) без единой поддержки:
//   - передний буртик вокруг экрана (стекло ставится изнутри),
//   - 4 стойки прижима экрана по передней и задней граням с зазором преднатяга 0.6 мм,
//   - 2 низких продольных ребра жёсткости под гладкой правой зоной,
//   - 4 угловых потайных винта M3,
//   - направляющие пазов для стенок и задней панели с заходными фасками.
// =============================================================================

module lid() {
    x_g0 = post_size + guide_post_gap;
    x_g1 = frame_w - post_size - guide_post_gap;
    y_g0 = post_size + guide_post_gap;
    y_g1 = frame_d - post_size - guide_post_gap;

    pillar_h = z_lid - z_disp_pillar;

    difference() {
        union() {
            // 1. Основная плита крышки (z_lid .. z_top)
            rbox(0, 0, z_lid, frame_w, frame_d, z_top, corner_r);

            // 2. Центрирующая рамка вокруг посадочной ниши дисплея (z_lid - cradle_h .. z_lid)
            translate([0, 0, z_lid - cradle_h])
                linear_extrude(height = cradle_h)
                    difference() {
                        rrect_2d(disp_x - disp_clear - cradle_wall,
                                 disp_y - disp_clear - cradle_wall,
                                 disp_x + disp_size + disp_clear + cradle_wall,
                                 disp_y + disp_size + disp_clear + cradle_wall,
                                 disp_r + disp_clear + cradle_wall);
                        rrect_2d(disp_x - disp_clear,
                                 disp_y - disp_clear,
                                 disp_x + disp_size + disp_clear,
                                 disp_y + disp_size + disp_clear,
                                 disp_r + disp_clear);
                    }

            // 3. Четыре вертикальные стойки прижима экрана (спереди и сзади от стекла)
            for (px = [disp_pillar_x1, disp_pillar_x2],
                 py = [disp_pillar_yf, disp_pillar_yr]) {
                translate([px, py, z_disp_pillar])
                    cylinder(d = disp_pillar_d, h = pillar_h);
                // Ребро-перемычка вдоль Y к стенке центрирующей рамки (не заходит в проём!)
                bridge_y = (py < disp_cy)
                    ? (disp_y - disp_clear - cradle_wall * 0.5)
                    : (disp_y + disp_size + disp_clear + cradle_wall * 0.5);
                hull() {
                    translate([px, py, z_disp_pillar])
                        cylinder(d = 3.0, h = pillar_h);
                    translate([px, bridge_y, z_disp_pillar])
                        cylinder(d = 1.4, h = pillar_h);
                }
            }

            // 4. В чистой версии v1 — два низких продольных ребра жёсткости на изнанке правой половины.
            // В версии enc3_keys12 вместо них — локальное утолщение под 12 MX-свитчей.
            if (lid_layout == "enc3_keys12") {
                lid_controls_bosses();
            } else {
                for (ry = [38.0, 86.0]) {
                    hull() {
                        translate([108.0, ry - 2.5, z_lid - 0.1])
                            cube([58.0, 5.0, 0.1]);
                        translate([108.0, ry - 1.0, z_lid - 2.0])
                            cube([58.0, 2.0, 0.1]);
                    }
                }
            }

            // 5. Направляющие стенок и задней панели на крышке (растут вниз на guide_h)
            guide_rail_y(y_g0, y_g1, wall_left_x - wall_clear - guide_t / 2,
                         guide_t, guide_h, z_lid, -1, +1, guide_chamfer);
            guide_rail_y(y_g0, y_g1, wall_left_x + wall_t + wall_clear + guide_t / 2,
                         guide_t, guide_h, z_lid, -1, -1, guide_chamfer);

            guide_rail_y(y_g0, y_g1, wall_right_x - wall_clear - guide_t / 2,
                         guide_t, guide_h, z_lid, -1, +1, guide_chamfer);
            guide_rail_y(y_g0, y_g1, wall_right_x + wall_t + wall_clear + guide_t / 2,
                         guide_t, guide_h, z_lid, -1, -1, guide_chamfer);

            guide_rail_x(x_g0, x_g1, wall_front_y - wall_clear - guide_t / 2,
                         guide_t, guide_h, z_lid, -1, +1, guide_chamfer);
            guide_rail_x(x_g0, x_g1, wall_front_y + wall_t + wall_clear + guide_t / 2,
                         guide_t, guide_h, z_lid, -1, -1, guide_chamfer);

            for (seg = subtract_gaps(x_g0, x_g1, lid_rear_gaps)) {
                guide_rail_x(seg[0], seg[1], rear_y - wall_clear - guide_t / 2,
                             guide_t, guide_h, z_lid, -1, +1, guide_chamfer);
                guide_rail_x(seg[0], seg[1], rear_outer_y + wall_clear + guide_t / 2,
                             guide_t, guide_h, z_lid, -1, -1, guide_chamfer);
            }
        }

        // Вырез 1: Сквозное видимое окно экрана (передний буртик перекрывает край стекла на bezel_lip)
        translate([0, 0, z_lid - eps])
            linear_extrude(height = lid_t + 2 * eps)
                rrect_2d(disp_x + bezel_lip, disp_y + bezel_lip,
                         disp_x + disp_size - bezel_lip, disp_y + disp_size - bezel_lip,
                         disp_r);

        // Вырез 2: Посадочная ниша под сам дисплей (изнутри до буртика z_top - bezel_t)
        translate([0, 0, z_disp_back - eps])
            linear_extrude(height = (z_top - bezel_t) - (z_disp_back - eps) + eps)
                rrect_2d(disp_x - disp_clear, disp_y - disp_clear,
                         disp_x + disp_size + disp_clear, disp_y + disp_size + disp_clear,
                         disp_r + disp_clear);

        // Вырез 3: 4 угловых потайных винта M3 в стойки
        for (p = post_screw_pts) {
            translate([p[0], p[1], z_lid - eps])
                cylinder(d = m3_clear_d, h = lid_t + 2 * eps);
            countersink_up_z(p[0], p[1], z_top, 5.8, m3_clear_d, 1.4);
        }

        // Вырез 4: Пилотные отверстия M3 в стойках прижима экрана (глухие 9 мм от z_disp_pillar)
        for (px = [disp_pillar_x1, disp_pillar_x2],
             py = [disp_pillar_yf, disp_pillar_yr]) {
            translate([px, py, z_disp_pillar - eps])
                cylinder(d = m3_tap_d, h = 9.0 + eps);
            countersink_down_z(px, py, z_disp_pillar, m3_tap_d + 1.0, m3_tap_d, 0.5);
        }

        // Вырез 5: Органы управления на правой половине (Вариант 3: 3× KY-040 + 12× MX)
        if (lid_layout == "enc3_keys12") {
            lid_controls_cutouts();
        }
    }
}

module lid_print() {
    translate([0, frame_d, z_top])
        rotate([180, 0, 0])
            lid();
}
