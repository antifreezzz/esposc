// =============================================================================
// parts/rear_panel.scad — Задняя панель разъёмов (2.5 мм, 5 вырезов + подписи)
// В печати лежит внутренней стороной вниз (z=0), наружной вверх (z=rear_t), без поддержек.
// Все разъёмы разнесены по всей ширине 180 мм: OUT, COM, BSP, 5V + PWR.
// =============================================================================

module rear_panel_flat() {
    w = wall_span_x;
    h = wall_h;

    // Локальные координаты (lx = (frame_w - wall_x0) - world_x, ly = world_z - z_floor)
    lx_out = (frame_w - wall_x0) - out_x;  ly_out = out_z - z_floor;
    lx_com = (frame_w - wall_x0) - com_x;  ly_com = com_z - z_floor;
    lx_bsp = (frame_w - wall_x0) - bsp_x;  ly_bsp = bsp_z - z_floor;
    lx_pwr = (frame_w - wall_x0) - pwr_x;  ly_pwr = pwr_z - z_floor;
    lx_kcd = (frame_w - wall_x0) - kcd_x;  ly_kcd = kcd_z - z_floor;

    difference() {
        cube([w, h, rear_t]);

        // 1. Аудиовыход OUT 3.5 мм + наружная цековка под юбку штекера
        translate([lx_out, ly_out, -eps])
            cylinder(d = dac_out_d, h = rear_t + 2 * eps);
        translate([lx_out, ly_out, rear_t - dac_plug_recess_h])
            cylinder(d = dac_plug_recess_d, h = dac_plug_recess_h + eps);

        // 2. USB-C COM (ступенчатый вырез под панельный удлинитель)
        translate([lx_com, ly_com, -eps])
            linear_extrude(height = rear_t + 2 * eps)
                stadium_2d(com_inner_w, com_inner_h);
        translate([lx_com, ly_com, rear_t - com_pocket_d])
            linear_extrude(height = com_pocket_d + eps)
                stadium_2d(com_pocket_w, com_pocket_h);

        // 3. USB-A для BeatStep Pro
        translate([0, 0, -eps])
            linear_extrude(height = rear_t + 2 * eps)
                rrect_2d(lx_bsp - bsp_hole_w / 2, ly_bsp - bsp_hole_h / 2,
                         lx_bsp + bsp_hole_w / 2, ly_bsp + bsp_hole_h / 2, 0.5);

        // 4. Вход 5V USB-C M11
        translate([lx_pwr, ly_pwr, -eps])
            cylinder(d = pwr_hole_d, h = rear_t + 2 * eps);

        // 5. Выключатель питания KCD11 (Ø12.5 + заходная фаска 45° изнутри под защёлки)
        translate([lx_kcd, ly_kcd, -eps])
            cylinder(d = kcd_hole_d, h = rear_t + 2 * eps);
        countersink_down_z(lx_kcd, ly_kcd, 0, kcd_hole_d + 1.8, kcd_hole_d, 0.9);

        // Рельефные утопленные подписи на наружной грани (глубина 0.4 мм)
        if (rear_labels) {
            label_depth = 0.4;
            labels = [
                [lx_out, ly_out + 7.2, "OUT"],
                [lx_com, ly_com + 6.5, "COM"],
                [lx_bsp, ly_bsp + 6.5, "BSP"],
                [lx_pwr + 12.5, ly_pwr, "5V"],
                [lx_kcd + 13.5, ly_kcd, "PWR"]
            ];
            for (item = labels) {
                translate([item[0], item[1], rear_t - label_depth])
                    linear_extrude(height = label_depth + eps)
                        text(item[2], size = 3.2, halign = "center", valign = "center",
                             font = "Liberation Sans:style=Bold");
            }
        }
    }
}

module rear_panel() {
    translate([frame_w - wall_x0, rear_y, z_floor])
        rotate([90, 0, 180])
            rear_panel_flat();
}

module rear_panel_print() {
    rear_panel_flat();
}
