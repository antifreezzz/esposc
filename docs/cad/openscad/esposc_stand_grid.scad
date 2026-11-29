// =============================================================================
// esposc_stand_grid.scad - Отдельный просмотр и экспорт усиливающей решётки дна
// со встроенными откидными стойками (подставкой) для корпуса esposc.
// Та же деталь подключена и в esposc_frame.scad (галочка show_stand).
// =============================================================================

/* [Вариант подставки и отображение] */
// Конструкция откидных стоек
stand_style = "dual_stage"; // [flip_feet:1. Откидные ножки (1 угол), dual_stage:2. Двухступенчатые ножки (8 и 18 град), u_bail:3. Широкая П-образная рамка, dual_orient:4. Под оба разворота (гориз + верт)]
// Режим просмотра и экспорта
view_mode = "assembly_open"; // [assembly_open:Сборка (стойки открыты), assembly_folded:Сборка (стойки сложены), print_all:Раскладка для печати (без поддержек), grid_only:Только решётка (печать), legs_only:Только стойки (печать)]
// Узор усиливающей решётки
stand_grid_pattern = "x_brace"; // [x_brace:Х-ферма (быстрая печать), hex:Соты, diag:Диагональная ферма, rect:Прямоугольная]
// Облегчённый режим (тонкая рама + локальные подушки под шарниры и углы)
stand_lightweight = true;
// Толщина тонкой рамы в облегчённом режиме (мм)
stand_thin_t = 2.4; // [1.6:0.2:4.0]
// В режиме dual_stage: какая ступень открыта на превью
stand_dual_stage = "high"; // [low:Малый угол (рядом с BSP), high:Большой угол (стендэлон)]
// В режиме dual_orient: какая пара стоек открыта на превью
stand_orient = "landscape"; // [landscape:Горизонтально (стол), portrait:Вертикально (экран сверху), both:Обе пары (обзор)]

/* [Углы наклона] */
stand_tilt_deg = 12.0;        // [6:1:22]
stand_tilt_low_deg = 8.0;     // [5:1:14]
stand_tilt_high_deg = 18.0;   // [12:1:24]
stand_over_center_deg = 10.0; // [5:1:15]

/* [Габариты решётки (под esposc_frame.scad)] */
frame_w = 180.0;
frame_d = 135.0;
corner_r = 1.5;
stand_grid_t = 6.0;           // [5:0.5:8]
stand_rim_w = 9.0;
stand_rib_w = 2.8;
stand_cell_pitch = 22.0;

/* [Крепёж и шарниры] */
post_screw_off = 4.6;
m3_clear_d = 3.4;
m3_csink_d = 6.4;
m3_csink_h = 1.8;
bottom_screw_head = "countersunk"; // [countersunk:Потай 90 град (DIN 7991), counterbore:Цилиндрическая (DIN 912), flat:Без углубления]
stand_hinge_pin_d = 3.2;      // [1.9:0.1:3.5]
stand_hinge_clear = 0.35;

/* [Резиновые ножки снизу] */
foot_d = 10.4;
foot_pocket_h = 0.8;
foot_inset = 16.0;

$fn = 40;

post_screw_pts = [
    [post_screw_off, post_screw_off],
    [frame_w - post_screw_off, post_screw_off],
    [post_screw_off, frame_d - post_screw_off],
    [frame_w - post_screw_off, frame_d - post_screw_off]
];

include <lib.scad>
include <parts/stand_grid.scad>

if (view_mode == "assembly_open") {
    color(_st_col_grid) stand_grid_plate();
    stand_legs_assembled(deployed = true);
} else if (view_mode == "assembly_folded") {
    color(_st_col_grid) stand_grid_plate();
    stand_legs_assembled(deployed = false);
} else if (view_mode == "print_all") {
    color(_st_col_grid) stand_grid_print();
    translate([0, frame_d + 10.0, 0]) stand_legs_print();
} else if (view_mode == "grid_only") {
    color(_st_col_grid) stand_grid_print();
} else if (view_mode == "legs_only") {
    stand_legs_print();
}
