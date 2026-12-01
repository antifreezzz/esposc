// =============================================================================
// parts/walls.scad — Три стенки (левая, правая, передняя)
// Можно вырезать из листа 3 мм (wall_mode = "sheet") или печатать с фасками ("printed").
// Левая и правая стенки — одна и та же деталь. При side_wall_service = true
// (только для печати) в них есть окно доступа и дверца на петле, см.
// parts/side_wall_door.scad. Правая стенка ставится той же деталью, но
// повёрнутой на 180° вокруг локальной оси Y, чтобы дверца осталась снаружи.
// =============================================================================

function _wall_ch() = (wall_mode == "printed") ? wall_chamfer : 0;

function _wall_service() = side_wall_service && wall_mode == "printed";

module left_wall_flat() {
    if (_wall_service())
        side_wall_service_flat();
    else
        chamfered_block_xy(wall_span_y, wall_h, wall_t, _wall_ch());
}

module right_wall_flat() {
    left_wall_flat();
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
    if (_wall_service())
        translate([wall_right_x + wall_t, wall_y0 + wall_span_y, z_floor])
            rotate([90, 0, 90])
                rotate([0, 180, 0])
                    right_wall_flat();
    else
        translate([wall_right_x, wall_y0, z_floor])
            rotate([90, 0, 90])
                right_wall_flat();
}

module front_wall() {
    translate([wall_x0, wall_front_y + wall_t, z_floor])
        rotate([90, 0, 0])
            front_wall_flat();
}

// Дверцы (отдельные детали) в тех же системах координат, что и стенки
module left_wall_door() {
    translate([wall_left_x, wall_y0, z_floor])
        rotate([90, 0, 90])
            side_wall_door_assembled();
}

module right_wall_door() {
    translate([wall_right_x + wall_t, wall_y0 + wall_span_y, z_floor])
        rotate([90, 0, 90])
            rotate([0, 180, 0])
                side_wall_door_assembled();
}

// Для автопроверки пересечений: в режиме листа дверец нет
module left_wall_door_check()  { if (_wall_service()) left_wall_door(); }
module right_wall_door_check() { if (_wall_service()) right_wall_door(); }

// Печатные позы (плоско на Z = 0)
module left_wall_print() {
    if (_wall_service())
        side_wall_service_print();
    else
        left_wall_flat();
}

module right_wall_print() { left_wall_print(); }
module front_wall_print() { front_wall_flat(); }
