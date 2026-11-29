// =============================================================================
// electronics.scad — Габаритные «призраки» электроники и модулей для сборки
// и автоматической проверки пересечений (clearance check).
// =============================================================================

// ---------- 1. Дисплей Guition ESP32-S3-4848S040 (поворот на 180° без зеркалирования) ----------
module elec_guition_panel(solid_only = false) {
    translate([disp_x + disp_size, disp_y + disp_size, z_disp_front])
    rotate([0, 0, 180]) {
        // Пластиковый корпус 86.5 x 86.5 x 11 мм (сзади стекла)
        color([0.11, 0.12, 0.14])
        translate([0, 0, -disp_depth])
        linear_extrude(height = disp_depth - 1.0)
            difference() {
                rrect_2d(0, 0, disp_size, disp_size, disp_r);
                rrect_2d(2.0, 2.0, disp_size - 2.0, disp_size - 2.0, max(0.5, disp_r - 1.5));
            }

        // Переднее стекло 86.5 x 86.5 x 1.0 мм
        color([0.05, 0.06, 0.08])
            rbox(0, 0, -1.0, disp_size, disp_size, 0, disp_r);

        // Плата PCB внутри панели
        color([0.85, 0.63, 0.12])
            rbox(3.0, 3.0, -9.6, disp_size - 3.0, disp_size - 3.0, -8.0, 1.0);

        // Экран WROOM, слот TF, разъём P1, USB-C сбоку и гребёнка H1
        color([0.78, 0.80, 0.84]) {
            translate([43 - 9, 63 - 12.75, -11.8]) cube([18, 25.5, 2.2]); // WROOM
            translate([74 - 7, 62 - 7.5, -11.4])  cube([14, 15.0, 1.8]); // TF
            translate([78.7, 43, -10.6])
                rotate([0, 90, 0])
                    linear_extrude(height = 7.35) stadium_2d(8.94, 3.26);
        }
        color([0.92, 0.92, 0.94])
            translate([9 - 2.75, 54 - 4, -11.8]) cube([5.5, 8.0, 2.2]); // P1

        // Гребёнка H1 (2x4, GP.H1 = 15 мм от лица стекла)
        color([0.10, 0.10, 0.12])
            translate([19 - 2.6, 27 - 5.15, -15.0]) cube([5.2, 10.3, 15.0 - 9.6]);

        // Ответное гнездо 1x4 на левом столбце H1 (высота 8.5 мм)
        color([0.15, 0.16, 0.18])
            translate([19 - 1.27 - 1.25, 27 - 5.1, -20.6]) cube([2.5, 10.2, 8.5]);
    }

    if (!solid_only) {
        color([0.08, 0.14, 0.22])
            translate([disp_cx - disp_active / 2, disp_cy - disp_active / 2 - 1.0, z_disp_front + 0.02])
                cube([disp_active, disp_active, 0.05]);
    }
}

// ---------- 2. Носитель (макетка) и ESP32-S3-DevKitC-1 N8R2 (в центре правого отсека) ----------
module elec_devkit_carrier(solid_only = false) {
    z_car = z_floor + car_standoff_h;
    z_hdr = z_car + car_t;
    z_brd = z_hdr + 8.5;
    z_brd_top = z_brd + 1.6;

    if (!solid_only) {
        color([0.78, 0.62, 0.28])
            for (px = [car_x0 + 2.5, car_x0 + car_w - 2.5], py = [car_y0 + 2.5, car_y0 + car_d - 2.5])
                translate([px, py, z_car - car_standoff_h])
                    cylinder(d = 2.4, h = car_standoff_h + car_t + 1.5);
    }

    // Макетка носителя (40.4 x 64.0 мм)
    color([0.26, 0.38, 0.23])
        translate([car_x0, car_y0, z_car])
            cube([car_w, car_d, car_t]);

    // Гребёнки «мама» 1x22 (J3 слева, J1 справа, шаг рядов 22.86 мм)
    x_j3 = dev_x0 + 1.27;
    x_j1 = x_j3 + 22.86;
    pin_y0 = dev_y0 + 5.0 - 1.27;
    color([0.08, 0.08, 0.10]) {
        translate([x_j3 - 1.27, pin_y0, z_hdr]) cube([2.54, 22 * 2.54, 8.5]);
        translate([x_j1 - 1.27, pin_y0, z_hdr]) cube([2.54, 22 * 2.54, 8.5]);
    }

    // Плата ESP32-S3-DevKitC-1 (25.4 x 62.74 x 1.6 мм)
    color([0.09, 0.10, 0.12])
        translate([dev_x0, dev_y0, z_brd])
            cube([dev_w, dev_l, 1.6]);

    // Экран модуля WROOM у переднего торца (-Y)
    color([0.78, 0.80, 0.84])
        translate([dev_x0 + dev_w / 2 - 7.9, dev_y0 + 6.9, z_brd_top])
            cube([15.8, 17.7, 3.1]);

    // Разъёмы USB OTG (слева) и COM (справа) на заднем торце платы (+Y)
    for (xc = [otg_x, dev_com_x]) {
        color([0.78, 0.80, 0.84])
            translate([xc, dev_y1 - 6.4, dev_usb_z])
                rotate([-90, 0, 0])
                    linear_extrude(height = 7.35) stadium_2d(8.94, 3.26);
    }
}

// ---------- 3. Фиолетовый ЦАП GY-PCM5102 (32 x 17 мм: джек слева сзади, 6 пинов справа) ----------
module elec_dac_pcm5102() {
    z_pcb = z_floor + dac_standoff_h;
    z_pcb_top = z_pcb + dac_pcb_t;

    // Текстолит ЦАП (32.0 вдоль задней панели X, 17.0 вглубь Y)
    color([0.30, 0.16, 0.46])
        translate([dac_x, dac_y, z_pcb])
            cube([dac_w, dac_d, dac_pcb_t]);

    // Гнездо 3.5 мм LINE слева у заднего края (+Y)
    color([0.10, 0.10, 0.12]) {
        translate([out_x - 3.25, dac_y + dac_d - 12.0, z_pcb_top])
            cube([6.5, 12.0, 5.0]);
        translate([out_x, dac_y + dac_d, out_z])
            rotate([-90, 0, 0])
                cylinder(d = 5.2, h = 2.0 + eps);
    }

    // Чип PCM5102A по центру
    color([0.12, 0.12, 0.14])
        translate([dac_x + 13.0, dac_y + 5.5, z_pcb_top])
            cube([6.5, 5.5, 1.2]);

    // 6-пиновая колодка I2S (VIN..SCK) вдоль правого короткого торца (+X) + запас под пайку снизу
    color([0.08, 0.08, 0.10])
        translate([dac_x + dac_w - 2.54, dac_y + 2.15, z_pcb_top])
            cube([2.54, 12.7, 2.5]);
    color([0.78, 0.62, 0.28]) {
        translate([dac_x + dac_w - 2.3, dac_y + 2.15, z_pcb - 1.5])
            cube([2.0, 12.7, 1.5]);
        // 9 контактов (L, G, R, G, -, 4, 3, 2, 1) вдоль переднего длинного края (-Y)
        translate([dac_x + 2.0, dac_y + 0.5, z_pcb - 1.5])
            cube([20.5, 2.3, 1.5]);
    }
}

// ---------- 4. Гнездо USB-A для BSP (18 x 18 мм) ----------
module elec_usb_bsp() {
    z_pcb = z_floor + bsp_standoff_h;

    color([0.12, 0.35, 0.22])
        translate([bsp_x - bsp_pcb_w / 2, bsp_y, z_pcb])
            cube([bsp_pcb_w, bsp_pcb_d, bsp_pcb_t]);

    color([0.78, 0.80, 0.84])
        translate([bsp_x - 6.6, rear_outer_y - 14.0, bsp_z - 2.9])
            cube([13.2, 14.0, 5.8]);
}

// ---------- 5. Панельные разъёмы сзади: COM удлинитель, 5V M11 и кнопка KCD11 ----------
module elec_rear_connectors() {
    // COM панельный удлинитель USB-C
    color([0.78, 0.80, 0.84])
        translate([com_x, rear_outer_y - 12.0, com_z])
            rotate([-90, 0, 0])
                linear_extrude(height = 12.0) stadium_2d(8.94, 3.26);

    // 5V вход USB-C M11 (фланец снаружи + корпус M11 + гайка изнутри)
    color([0.12, 0.13, 0.15])
        translate([pwr_x, rear_outer_y, pwr_z])
            rotate([-90, 0, 0])
                cylinder(d = 14.4, h = 2.2);
    color([0.78, 0.80, 0.84])
        translate([pwr_x, rear_outer_y - 14.0, pwr_z])
            rotate([-90, 0, 0])
                cylinder(d = 11.0, h = 14.0);
    color([0.78, 0.62, 0.28])
        translate([pwr_x, rear_y - 3.5, pwr_z])
            rotate([-90, 0, 0])
                cylinder(d = 15.6, h = 3.5, $fn = 6);

    // Кнопка включения KCD11 (кольцо Ø15 снаружи + тело Ø12 внутри над 5V)
    color([0.12, 0.13, 0.15]) {
        translate([kcd_x, rear_outer_y, kcd_z])
            rotate([-90, 0, 0])
                cylinder(d = 15.0, h = 2.2);
        translate([kcd_x, rear_outer_y - 14.5, kcd_z])
            rotate([-90, 0, 0])
                cylinder(d = 12.0, h = 14.5);
    }
}

// ---------- 6. Резиновые ножки на дне ----------
module elec_rubber_feet() {
    color([0.07, 0.07, 0.08])
        for (px = [foot_inset, frame_w - foot_inset], py = [foot_inset, frame_d - foot_inset])
            translate([px, py, -(2.0 - foot_pocket_h)])
                cylinder(d = 10.0, h = 2.0);
}

// ---------- Общие сборки электроники ----------
module all_electronics() {
    elec_guition_panel();
    elec_devkit_carrier();
    elec_dac_pcm5102();
    elec_usb_bsp();
    elec_rear_connectors();
    elec_rubber_feet();
}

module electronics_collision_solids() {
    elec_guition_panel(solid_only = true);
    elec_devkit_carrier(solid_only = true);
    elec_dac_pcm5102();
    elec_usb_bsp();
    elec_rear_connectors();
}
