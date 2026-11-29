// =============================================================================
// parts/display_clamp.scad — Плоский прижим экрана (4 одинаковых детали)
// Прижимает передний и задний края корпуса Guition на уровне z_disp_back;
// до торца стойки крышки остаётся зазор преднатяга disp_clamp_gap (0.6 мм).
// =============================================================================

module display_clamp_local() {
    difference() {
        translate([-disp_clamp_w / 2, -disp_clamp_l / 2, 0])
            linear_extrude(height = disp_clamp_t)
                rrect_2d(0, 0, disp_clamp_w, disp_clamp_l, 1.0);
        translate([0, 0, -eps])
            cylinder(d = m3_clear_d, h = disp_clamp_t + 2 * eps);
        countersink_down_z(0, 0, 0, m3_clear_d + 1.0, m3_clear_d, 0.5);
    }
}

module display_clamps_assembled(ex = 0) {
    dz = -18 * ex;
    for (px = [disp_pillar_x1, disp_pillar_x2],
         py = [disp_pillar_yf, disp_pillar_yr]) {
        translate([px, py, z_disp_back - disp_clamp_t + dz])
            display_clamp_local();
    }
}

module display_clamp_print() {
    translate([disp_clamp_w / 2, disp_clamp_l / 2, 0])
        display_clamp_local();
}
