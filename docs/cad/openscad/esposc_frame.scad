// =============================================================================
// esposc_frame.scad — Главный файл каркасного корпуса esposc v1 (OpenSCAD + Customizer)
// Версия 1: на верхней панели только экран Guition 4848S040 (слева), справа панель чистая,
// под экраном (Y = 15.5..102) полностью пусто. Задние разъёмы равномерно разнесены по всей
// ширине 180 мм, перед носителем DevKitC — свободный коридор ~44 мм под проводку и пайку.
// =============================================================================
// Быстрая шпаргалка в OpenSCAD:
//   F5 — мгновенный предпросмотр (Customizer и ПКМ -> строка кода)
//   F6 — финальный просчёт геометрии (Manifold)
//   F7 — экспорт текущего view_mode в STL
// Для пакетного экспорта всех 8 STL с автопроверкой коллизий:
//   python3 docs/cad/openscad/export_stl.py

/* [Сборка и отображение] */
// Режим просмотра и экспорта
view_mode = "assembly"; // [assembly:Сборка, print_all:Раскладка для печати, base_frame:Нижний каркас (печать), corner_post:Угловая стойка (печать x4), rear_panel:Задняя панель (печать), left_wall:Левая стенка (печать), right_wall:Правая стенка (печать), side_wall_door:Дверца боковой стенки (печать), front_wall:Передняя стенка (печать), lid:Крышка (печать), display_clamp:Прижим экрана (печать x4), lid_underside:Крышка изнутри, controls_block:Отдельный блок 3×KY-040 + 12×MX (печать), controls_block_preview:Отдельный блок с электроникой (обзор), stand_grid:Решётка-подставка (печать), stand_legs:Стойки подставки (печать), stand_print_all:Решётка + стойки (печать)]
// Разнесение деталей (0 = собрано, 1 = разобрано)
explode = 0.0; // [0:0.05:1]
// Исполнение 3 стенок (печатные с заходными фасками или ровный лист 3 мм)
wall_mode = "printed"; // [printed:3D-печать (с фасками), sheet:Лист 3 мм (без фасок)]
// Показывать электронику, экран и разъёмы
show_electronics = true;
// Показывать верхнюю крышку и прижимы экрана
show_lid = true;
// Показывать три боковые/переднюю стенки
show_walls = true;
// Рельефные подписи на задней панели
rear_labels = true;

/* [Усиливающая решётка дна и подставка] */
// Прикрепить снизу усиливающую решётку со стойками
show_stand = false;
// Вариант стоек подставки
stand_style = "dual_stage"; // [flip_feet:1. Откидные ножки (1 угол), dual_stage:2. Двухступенчатые ножки (8 и 18 град), u_bail:3. Широкая П-образная рамка, dual_orient:4. Под оба разворота (гориз + верт)]
// Узор усиливающей решётки
stand_grid_pattern = "x_brace"; // [x_brace:Х-ферма (быстрая печать), hex:Соты, diag:Диагональная ферма, rect:Прямоугольная]
// Облегчённый режим (тонкая рама + локальные подушки под шарниры и углы)
stand_lightweight = true;
// Толщина тонкой рамы в облегчённом режиме (мм)
stand_thin_t = 2.4; // [1.6:0.2:4.0]
// Разложить стойки на сборке
stand_deployed = true;
// Наклонить весь корпус на разложенные стойки (примерка на столе)
stand_tilt_case = false;
// В режиме dual_stage: какая ступень разложена
stand_dual_stage = "high"; // [low:Малый угол, high:Большой угол]
// В режиме dual_orient: какая пара стоек разложена
stand_orient = "landscape"; // [landscape:Горизонтально, portrait:Вертикально (экран сверху), both:Обе пары]
// Угол наклона для flip_feet, u_bail, dual_orient (град)
stand_tilt_deg = 12.0; // [6:1:22]
// Малый угол для dual_stage (град)
stand_tilt_low_deg = 8.0; // [5:1:14]
// Большой угол для dual_stage (град)
stand_tilt_high_deg = 18.0; // [12:1:24]
// Угол упора ножки за вертикалью (град)
stand_over_center_deg = 10.0; // [5:1:15]
// Толщина решётки (мм)
stand_grid_t = 6.0; // [5:0.5:8]
stand_rim_w = 9.0;
stand_rib_w = 2.8;
stand_cell_pitch = 22.0;
// Диаметр оси шарнира (3.2 под M3, 2.0 под филамент 1.75)
stand_hinge_pin_d = 3.2; // [1.9:0.1:3.5]
stand_hinge_clear = 0.35;

/* [Основные габариты каркаса] */
frame_w = 180.0;       // Наружная ширина, X (слева направо)
frame_d = 135.0;       // Наружная глубина, Y (спереди к задней панели)
base_t = 3.0;          // Толщина дна (равномерная, с потаями)
wall_h = 38.0;         // Внутренняя высота от верха дна до низа крышки
lid_t = 2.5;           // Толщина крышки
corner_r = 1.5;        // Наружное скругление углов дна, крышки и стоек

/* [Стенки, задняя панель и угловые стойки] */
wall_margin = 3.0;     // Отступ наружной грани стенок/панели от края корпуса
wall_t = 3.0;          // Толщина левой, правой и передней стенок
rear_t = 2.5;          // Толщина задней панели с разъёмами
wall_clear = 0.25;     // Зазор на сторону в пазах направляющих и стоек
wall_end_clear = 0.3;  // Торцевой зазор стенки/панели в пазу стойки
wall_chamfer = 0.5;    // Заходная фаска на печатных стенках

/* [Боковые стенки с дверцей доступа] */
// Левая и правая стенки с окном и открывающейся дверцей (только wall_mode = printed).
// Дверца держится одним винтом M3 снаружи; ось петли — филамент 1.75 мм.
side_wall_service = true;
// Угол открытия дверцы в превью и на сборке (0 — закрыта)
side_wall_door_open = 0; // [0:5:110]
// Окно доступа (локальные координаты стенки: X вдоль, Y вверх). Окно по центру.
sw_win_w = 70.0;
sw_win_y0 = 16.0;
sw_win_y1 = 31.0;
// Петля и защёлка считаются от краёв окна, чтобы деталь работала при любой длине стенки
sw_hinge_gap = 6.0;    // от переднего края окна до оси петли
sw_latch_gap = 8.0;    // от заднего края окна до свободного края дверцы
sw_latch_offset = 3.5; // от заднего края окна до винта защёлки
// Диаметр кулачка, зазор и отверстие под палец
sw_knuckle_d = 5.0;
sw_knuckle_clear = 0.25;
sw_pin_hole_d = 2.2;

post_size = 10.5;      // Сечение угловой стойки (все 4 стойки одинаковые)
post_slot_depth = 2.3; // Глубина паза в стойке под стенки/панель
post_screw_off = 4.6;  // Отступ центра винта M3 от наружных граней стойки

guide_t = 1.8;         // Толщина бортика направляющей паза
guide_h = 4.5;         // Высота направляющей на дне и крышке
guide_chamfer = 0.6;   // Заходная фаска на входе в паз направляющих
guide_post_gap = 1.0;  // Зазор между направляющими и угловыми стойками

/* [Крепёж (винты/саморезы прямо в PETG, без втулок и гаек)] */
m3_tap_d = 2.6;        // Пилотное отверстие под M3 в PETG
m3_clear_d = 3.4;      // Сквозное отверстие под M3
m3_csink_d = 6.4;      // Потай под DIN 7991 M3 (90°)
m3_csink_h = 1.8;      // Глубина конуса потая M3
// Тип головки нижних винтов M3
bottom_screw_head = "countersunk"; // [countersunk:Потай 90° (DIN 7991), counterbore:Цилиндрическая (DIN 912), flat:Без углубления]

m25_tap_d = 2.1;       // Пилот под M2.5 (стойки носителя)

/* [Ножки на дне] */
foot_d = 10.4;         // Посадка под резиновую ножку Ø10 мм (+0.4)
foot_pocket_h = 0.8;   // Глубина углубления в дне под ножку
foot_inset = 16.0;     // Отступ центра ножки от краёв корпуса

/* [Дисплей Guition ESP32-S3-4848S040 (слева, панель v1 без доп. элементов)] */
disp_x = 12.0;
disp_y = 15.5;
disp_size = 86.5;
disp_active = 71.8;
disp_r = 2.0;
disp_clear = 0.3;
disp_depth = 12.0;
disp_gasket = 0.5;
bezel_t = 1.2;
bezel_lip = 1.7;
cradle_wall = 1.5;
cradle_h = 4.0;
disp_pillar_d = 6.0;
disp_clamp_gap = 0.6;  // Зазор преднатяга между стойкой и прижимом экрана
disp_clamp_w = 9.0;    // Ширина прижима (по X)
disp_clamp_l = 10.0;   // Длина прижима (по Y, на передней и задней гранях экрана)
disp_clamp_t = 3.0;
disp_pillar_inset_x = 20.0;

/* [ЦАП GY-PCM5102 (32 x 17 мм: джек 3.5 мм слева у задней стенки, 6 пинов I2S справа)] */
// Длина платы ЦАП вдоль задней панели (X)
dac_w = 32.0;          // [20:0.5:45]
// Глубина платы ЦАП внутрь корпуса (Y)
dac_d = 17.0;          // [14:0.5:35]
// Толщина текстолита ЦАП
dac_pcb_t = 1.6;
// Высота опор под ЦАП над дном (запас под пайку снизу)
dac_standoff_h = 3.5;  // [2:0.5:8]
// Зазор в ложементе на сторону
dac_clear = 0.25;
// Координата X левого края платы ЦАП
dac_x = 26.0;          // [16:0.5:55]
// Зазор от заднего края платы ЦАП до внутренней грани задней панели
dac_rear_gap = 0.4;    // [0:0.1:5]
// Смещение центра джека 3.5 мм от левого края платы ЦАП (X)
dac_jack_dx = 6.0;     // [3:0.25:25]
// Высота центра джека 3.5 мм над верхом платы ЦАП (Z)
dac_jack_z_off = 2.5;  // [1:0.25:6]
// Диаметр отверстия под штекер 3.5 мм в задней панели
dac_out_d = 6.4;
// Наружная цековка вокруг OUT под юбку штекера 3.5 мм
dac_plug_recess_d = 10.6;
dac_plug_recess_h = 1.0;

/* [Носитель и ESP32-S3-DevKitC-1 (в правом отсеке, 44 мм до задней панели)] */
car_x0 = 116.0;
car_y0 = 18.0;
car_w = 40.4;
car_d = 64.0;
car_t = 1.6;
car_standoff_h = 3.0;
dev_in_car_x = 7.0;

/* [Задние разъёмы (COM по центру, BSP правее, 5V + KCD11 справа)] */
com_x = 92.0;
com_z_off = 9.5;
com_inner_w = 9.4;
com_inner_h = 3.8;
com_pocket_w = 12.8;
com_pocket_h = 7.2;
com_pocket_d = 1.8;

bsp_x = 124.0;
bsp_pcb_w = 18.0;
bsp_pcb_d = 18.0;
bsp_pcb_t = 1.6;
bsp_standoff_h = 2.5;
bsp_rear_gap = 2.3;
bsp_hole_w = 13.8;
bsp_hole_h = 6.4;

pwr_x = 154.0;
pwr_z_off = 9.5;
pwr_hole_d = 11.6;

kcd_x = 154.0;
kcd_z_off = 25.5;
kcd_hole_d = 12.5;

/* [Управление на крышке (Вариант 4: 3× KY-040 слева | экран по центру | 12× MX 3×4 справа)] */
// Вариант наполнения крышки (для enc3_keys12 задайте disp_x = 30.5)
lid_layout = "blank"; // [blank:Чистая (v1, только экран), enc3_keys12:3× KY-040 слева + экран по центру + 12× MX (3×4) справа]
// 3× энкодера KY-040 (HW-040) вертикально слева от экрана
enc_count = 3;
enc_x = 18.5;          // X осей энкодеров (плата 18.5 мм -> X = 9.25..27.75)
enc_y0 = 29.0;         // Y оси переднего энкодера
enc_pitch_y = 31.5;    // Шаг энкодеров по Y (центры 29.0, 60.5, 92.0; зазор между платами 5.5 мм)
enc_hole_d = 7.4;      // Отверстие под втулку M7 (крышка 2.5 мм -> гайка закручивается свободно)
// Матрица 12× механических клавиш MX (3 столбца × 4 строки)
mx_cols = 3;
mx_rows = 4;
mx_x0 = 127.5;         // X центра левого столбца клавиш
mx_y0 = 25.0;          // Y центра переднего ряда клавиш
mx_pitch_x = 18.0;     // Шаг по X (под компактные кейкапы 17 мм -> зазор 1 мм)
mx_pitch_y = 19.05;    // Шаг по Y (стандарт 1U)
mx_cutout = 14.0;      // Окно под свитч MX (+0.1 мм после примерки, без подпилки)
mx_ledge_t = 1.5;      // Толщина верхней полки под защёлки свитча
mx_clip_relief = 1.0;  // Расширение нижнего кармана под защёлки на сторону
mx_boss_extra_t = 1.0; // Локальное утолщение снизу под MX (2.5 + 1.0 = 3.5 мм жёсткости)
// Полоса-карман изнутри над клавишами под TTP223 (3 или 4 шт. 11×15 мм)
touch_strip_enabled = true;
touch_strip_x0 = 119.8;
touch_strip_x1 = 171.0;
touch_strip_y0 = 93.0;
touch_strip_y1 = 109.0;
touch_skin_t = 0.8;    // Толщина стенки над сенсором (0.8 мм)

include <params.scad>
include <lib.scad>
include <electronics.scad>
include <parts/base_frame.scad>
include <parts/corner_post.scad>
include <parts/rear_panel.scad>
include <parts/side_wall_door.scad>
include <parts/walls.scad>
include <parts/lid_controls.scad>
include <parts/lid.scad>
include <parts/display_clamp.scad>
include <parts/stand_grid.scad>

module _assembly_contents() {
    ex = explode;
    wc = (wall_mode == "printed") ? col_wall_3d : col_wall;

    color(col_base) translate([0, 0, -25 * ex]) base_frame();
    color(col_post) corner_posts_assembled(ex);
    color(col_rear) translate([0, 35 * ex, 8 * ex]) rear_panel();

    if (show_stand) {
        stand_grid_assembled(deployed = stand_deployed, ex = ex);
    }

    if (show_walls) {
        color(wc) translate([-35 * ex, 0, 8 * ex]) left_wall();
        color(wc) translate([ 35 * ex, 0, 8 * ex]) right_wall();
        color(wc) translate([0, -35 * ex, 8 * ex]) front_wall();
        if (side_wall_service && wall_mode == "printed") {
            color(col_door) translate([-35 * ex, 0, 8 * ex]) left_wall_door();
            color(col_door) translate([ 35 * ex, 0, 8 * ex]) right_wall_door();
        }
    }

    if (show_lid) {
        dz_lid = 55 * ex;
        color(col_lid) translate([0, 0, dz_lid]) lid();
        color(col_clamp) translate([0, 0, dz_lid]) display_clamps_assembled(ex);

        if (show_electronics) {
            translate([0, 0, dz_lid + 12 * ex]) elec_guition_panel();
            if (lid_layout == "enc3_keys12") {
                translate([0, 0, dz_lid]) elec_lid_controls();
            }
        }
    }

    if (show_electronics) {
        elec_devkit_carrier();
        elec_dac_pcm5102();
        elec_usb_bsp();
        elec_rear_connectors();
        if (show_stand) {
            translate([0, 0, -stand_grid_t - 48 * ex]) elec_rubber_feet();
        } else {
            translate([0, 0, -32 * ex]) elec_rubber_feet();
        }
    }
}

module assembly_view() {
    if (show_stand && stand_deployed && stand_tilt_case && explode == 0) {
        tilt = stand_active_tilt_deg();
        if (stand_style == "dual_orient" && stand_orient == "portrait") {
            translate([frame_w, 0, 0])
                rotate([0, -tilt, 0])
                    translate([-frame_w, 0, stand_grid_t])
                        _assembly_contents();
        } else {
            rotate([tilt, 0, 0])
                translate([0, 0, stand_grid_t])
                    _assembly_contents();
        }
    } else {
        _assembly_contents();
    }
}

module print_all_view() {
    gap = 10;
    color(col_base) base_frame_print();
    color(col_lid) translate([frame_w + gap, 0, 0]) lid_print();

    color(col_rear) translate([0, frame_d + gap, 0]) rear_panel_print();
    color(col_wall_3d) translate([wall_span_x + gap, frame_d + gap, 0]) front_wall_print();
    color(col_wall_3d) translate([0, frame_d + gap + wall_h + gap, 0]) left_wall_print();
    color(col_wall_3d) translate([wall_span_y + gap, frame_d + gap + wall_h + gap, 0]) right_wall_print();
    color(col_door) translate([0, frame_d + gap + 2 * (wall_h + gap), 0]) side_wall_door_print();

    for (i = [0:3])
        color(col_post) translate([2 * wall_span_y + 2 * gap + i * (post_size + 5), frame_d + gap + wall_h + gap, 0])
            corner_post_print();

    for (i = [0:3])
        color(col_clamp) translate([2 * wall_span_y + 2 * gap + i * (disp_clamp_w + 5), frame_d + gap + wall_h + gap + post_size + 8, 0])
            display_clamp_print();
}

// ---------- Выбор режима рендера ----------
if (view_mode == "assembly") {
    assembly_view();
} else if (view_mode == "print_all") {
    print_all_view();
} else if (view_mode == "base_frame") {
    base_frame_print();
} else if (view_mode == "corner_post") {
    corner_post_print();
} else if (view_mode == "rear_panel") {
    rear_panel_print();
} else if (view_mode == "left_wall") {
    left_wall_print();
} else if (view_mode == "right_wall") {
    right_wall_print();
} else if (view_mode == "side_wall_door") {
    side_wall_door_print();
} else if (view_mode == "front_wall") {
    front_wall_print();
} else if (view_mode == "lid") {
    lid_print();
} else if (view_mode == "display_clamp") {
    display_clamp_print();
} else if (view_mode == "lid_underside") {
    translate([0, frame_d, z_top])
        rotate([180, 0, 0]) {
            color(col_lid) lid();
            color(col_clamp) display_clamps_assembled(0.15);
        }
} else if (view_mode == "controls_block") {
    color(col_lid) controls_test_block_print();
} else if (view_mode == "controls_block_preview") {
    translate([-ctrl_blk_x0, -ctrl_blk_y0, -z_lid]) {
        color(col_lid) controls_test_block();
        if (show_electronics) {
            elec_lid_controls();
        }
    }
} else if (view_mode == "stand_grid") {
    color(_st_col_grid) stand_grid_print();
} else if (view_mode == "stand_legs") {
    stand_legs_print();
} else if (view_mode == "stand_print_all") {
    color(_st_col_grid) stand_grid_print();
    translate([0, frame_d + 10, 0]) stand_legs_print();
} else if (view_mode == "none") {
    // Используется скриптом автоматической проверки пересечений
}
