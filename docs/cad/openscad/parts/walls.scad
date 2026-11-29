// =============================================================================
// parts/walls.scad — Три абсолютно плоские стенки (левая, правая, передняя)
// Можно вырезать из листа 3 мм (wall_mode = "sheet") или печатать с фасками ("printed").
// =============================================================================

function _wall_ch() = (wall_mode == "printed") ? wall_chamfer : 0;

module left_wall_flat() {
    chamfered_block_xy(wall_span_y, wall_h, wall_t, _wall_ch());
}

module right_wall_flat() {
    chamfered_block_xy(wall_span_y, wall_h, wall_t, _wall_ch());
}

module front_wall_flat() {
    chamfered_block_xy(wall_span_x, wall_h, wall_t, _wall_ch());
}

// Сборка в координатах корпуса
module left_wall() {
    translate([wall_left_x, wall_y0, z_floor])
        rotate([90, 0, 90])
            left_wall_flat();
}

module right_wall() {
    translate([wall_right_x, wall_y0, z_floor])
        rotate([90, 0, 90])
            right_wall_flat();
}

module front_wall() {
    translate([wall_x0, wall_front_y + wall_t, z_floor])
        rotate([90, 0, 0])
            front_wall_flat();
}

// Печатные позы (плоско на Z = 0)
module left_wall_print()  { left_wall_flat(); }
module right_wall_print() { right_wall_flat(); }
module front_wall_print() { front_wall_flat(); }
