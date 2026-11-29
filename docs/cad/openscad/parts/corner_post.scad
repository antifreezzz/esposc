// =============================================================================
// parts/corner_post.scad — Угловая стойка 10.5 x 10.5 x 38 мм
// Все 4 стойки полностью симметричны и взаимозаменяемы (один STL x4).
// =============================================================================

module corner_post_local() {
    difference() {
        // Тело стойки со скруглённым внешним углом (0,0) и прямыми внутренними углами
        linear_extrude(height = wall_h)
            union() {
                rrect_2d(0, 0, post_size, post_size, corner_r);
                translate([corner_r, 0]) square([post_size - corner_r, post_size]);
                translate([0, corner_r]) square([post_size, post_size - corner_r]);
            }

        // Паз вдоль оси X (под переднюю стенку или заднюю панель)
        translate([post_size - post_slot_depth, wall_margin - wall_clear, -eps])
            cube([post_slot_depth + eps, wall_t + 2 * wall_clear, wall_h + 2 * eps]);

        // Паз вдоль оси Y (под левую или правую стенку)
        translate([wall_margin - wall_clear, post_size - post_slot_depth, -eps])
            cube([wall_t + 2 * wall_clear, post_slot_depth + eps, wall_h + 2 * eps]);

        // Сквозное отверстие Ø2.6 мм под саморез/винт M3 в PETG + заходные фаски
        translate([post_screw_off, post_screw_off, -eps])
            cylinder(d = m3_tap_d, h = wall_h + 2 * eps);
        countersink_down_z(post_screw_off, post_screw_off, 0,
                           m3_tap_d + 1.0, m3_tap_d, 0.5);
        countersink_up_z(post_screw_off, post_screw_off, wall_h,
                         m3_tap_d + 1.0, m3_tap_d, 0.5);
    }
}

module corner_posts_assembled(ex = 0) {
    dx = 35 * ex;
    dy = 35 * ex;
    dz = 15 * ex;

    translate([-dx, -dy, z_floor + dz])
        corner_post_local();
    translate([frame_w + dx, -dy, z_floor + dz])
        rotate([0, 0, 90]) corner_post_local();
    translate([frame_w + dx, frame_d + dy, z_floor + dz])
        rotate([0, 0, 180]) corner_post_local();
    translate([-dx, frame_d + dy, z_floor + dz])
        rotate([0, 0, 270]) corner_post_local();
}

module corner_post_print() {
    corner_post_local();
}
