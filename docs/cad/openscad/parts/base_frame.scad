// =============================================================================
// parts/base_frame.scad — Нижний каркас (равномерное дно 3 мм с потаями под
// винты и ножки, направляющие с заходными фасками, рёбра жёсткости под экраном,
// стойки носителя DevKitC и ложементы под GY-PCM5102 и USB-A BSP)
// =============================================================================

module base_frame() {
    difference() {
        union() {
            // 1. Основная плита дна (Z = 0 .. base_t)
            rbox(0, 0, 0, frame_w, frame_d, base_t, corner_r);

            // 2. Направляющие стенок и задней панели (Z = z_floor .. z_floor + guide_h)
            x_g0 = post_size + guide_post_gap;
            x_g1 = frame_w - post_size - guide_post_gap;
            y_g0 = post_size + guide_post_gap;
            y_g1 = frame_d - post_size - guide_post_gap;

            // Левая стенка
            guide_rail_y(y_g0, y_g1, wall_left_x - wall_clear - guide_t / 2,
                         guide_t, guide_h, z_floor, 1, +1, guide_chamfer);
            guide_rail_y(y_g0, y_g1, wall_left_x + wall_t + wall_clear + guide_t / 2,
                         guide_t, guide_h, z_floor, 1, -1, guide_chamfer);

            // Правая стенка
            guide_rail_y(y_g0, y_g1, wall_right_x - wall_clear - guide_t / 2,
                         guide_t, guide_h, z_floor, 1, +1, guide_chamfer);
            guide_rail_y(y_g0, y_g1, wall_right_x + wall_t + wall_clear + guide_t / 2,
                         guide_t, guide_h, z_floor, 1, -1, guide_chamfer);

            // Передняя стенка (Y = wall_front_y .. wall_front_y + wall_t)
            guide_rail_x(x_g0, x_g1, wall_front_y - wall_clear - guide_t / 2,
                         guide_t, guide_h, z_floor, 1, +1, guide_chamfer);
            guide_rail_x(x_g0, x_g1, wall_front_y + wall_t + wall_clear + guide_t / 2,
                         guide_t, guide_h, z_floor, 1, -1, guide_chamfer);

            // Задняя панель (Y = rear_y .. rear_outer_y, с выборками под разъёмы и ложементы)
            for (seg = subtract_gaps(x_g0, x_g1, rear_inner_gaps))
                guide_rail_x(seg[0], seg[1], rear_y - wall_clear - guide_t / 2,
                             guide_t, guide_h, z_floor, 1, +1, guide_chamfer);
            for (seg = subtract_gaps(x_g0, x_g1, rear_outer_gaps))
                guide_rail_x(seg[0], seg[1], rear_outer_y + wall_clear + guide_t / 2,
                             guide_t, guide_h, z_floor, 1, -1, guide_chamfer);

            // 3. Два низких продольных ребра жёсткости под пустой зоной экрана (100% свободно сверху)
            for (ry = [38.0, 78.0]) {
                hull() {
                    translate([18.0, ry - 2.4, z_floor])
                        cube([74.0, 4.8, 0.1]);
                    translate([18.0, ry - 1.0, z_floor + 1.8 - 0.1])
                        cube([74.0, 2.0, 0.1]);
                }
            }

            // 4. Стойки носителя ESP32-S3-DevKitC-1 (4x M2.5 прямо в PETG)
            for (px = [car_x0 + 2.5, car_x0 + car_w - 2.5],
                 py = [car_y0 + 2.5, car_y0 + car_d - 2.5]) {
                standoff_pillar(px, py, z_floor, car_standoff_h,
                                od = 6.0, pilot_d = m25_tap_d, pilot_depth = car_standoff_h);
            }

            // 5. Ложемент под фиолетовый ЦАП GY-PCM5102 (32 x 17 мм: джек 3.5 слева сзади, 6 пинов справа)
            // Справа под 6 пинами VIN..SCK и спереди под 9 контактами L..1 опоры убраны внутрь — пайка полностью свободна!
            // Левая полка под глухой край LINE
            translate([dac_x, dac_y + 4.2, z_floor])
                cube([2.2, dac_d - 4.2, dac_standoff_h]);
            // Правые внутренние опоры (в 4.2 мм левее ряда 6 пинов VIN..SCK)
            translate([dac_x + dac_w - 8.0, dac_y + dac_d - 2.8, z_floor])
                cube([3.8, 2.8, dac_standoff_h]);
            translate([dac_x + dac_w - 8.0, dac_y, z_floor])
                cube([3.8, 2.5, dac_standoff_h]);

            dac_stop_h = dac_standoff_h + dac_pcb_t + 1.4;
            // Левый боковой бортик вдоль края LINE
            translate([dac_x - dac_clear - 1.8, dac_y - dac_clear - 2.0, z_floor])
                cube([1.8, 2.0 + dac_clear + dac_d, dac_stop_h]);
            // Передний левый упор напротив оси джека 3.5 мм (снаружи края, не перекрывает пайку L..1)
            translate([dac_x - dac_clear - 1.8, dac_y - dac_clear - 2.0, z_floor])
                cube([1.8 + dac_clear + 9.5, 2.0, dac_stop_h]);
            // Передний правый упор на глухом участке левее SCK
            translate([dac_x + dac_w - 8.0, dac_y - dac_clear - 2.0, z_floor])
                cube([4.2, 2.0, dac_stop_h]);

            // 6. Опоры и упор-ложемент под платку USB-A BSP (18 x 18 мм)
            for (px = [bsp_x - bsp_pcb_w / 2 + 2.5, bsp_x + bsp_pcb_w / 2 - 2.5],
                 py = [bsp_y + 2.5, bsp_y + bsp_pcb_d - 2.5]) {
                translate([px, py, z_floor])
                    cylinder(d = 4.6, h = bsp_standoff_h);
            }
            bsp_stop_h = bsp_standoff_h + bsp_pcb_t + 1.2;
            // Передний упор от выталкивания при втыкании штекера BSP (центр свободен под 4 провода)
            translate([bsp_x - bsp_pcb_w / 2 + 0.5, bsp_y - 0.25 - 2.0, z_floor])
                cube([4.5, 2.0, bsp_stop_h]);
            translate([bsp_x + bsp_pcb_w / 2 - 5.0, bsp_y - 0.25 - 2.0, z_floor])
                cube([4.5, 2.0, bsp_stop_h]);
            // Боковые ограничители
            translate([bsp_x - bsp_pcb_w / 2 - 0.25 - 1.8, bsp_y + 3.0, z_floor])
                cube([1.8, 9.5, bsp_stop_h]);
            translate([bsp_x + bsp_pcb_w / 2 + 0.25, bsp_y + 3.0, z_floor])
                cube([1.8, 9.5, bsp_stop_h]);
        }

        // Вырез 1: 4 угловых отверстия под нижние винты M3 (с потаем/цековкой)
        for (p = post_screw_pts) {
            translate([p[0], p[1], -eps])
                cylinder(d = m3_clear_d, h = base_t + 2 * eps);
            if (bottom_screw_head == "countersunk") {
                countersink_down_z(p[0], p[1], 0, m3_csink_d, m3_clear_d, m3_csink_h);
            } else if (bottom_screw_head == "counterbore") {
                translate([p[0], p[1], -eps])
                    cylinder(d = 6.0, h = 1.7 + eps);
            }
        }

        // Вырез 2: 4 углубления на дне под резиновые ножки Ø10 мм
        for (px = [foot_inset, frame_w - foot_inset],
             py = [foot_inset, frame_d - foot_inset]) {
            translate([px, py, -eps])
                cylinder(d = foot_d, h = foot_pocket_h + eps);
        }
    }
}

module base_frame_print() {
    base_frame();
}
