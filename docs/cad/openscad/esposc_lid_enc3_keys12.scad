// =============================================================================
// esposc_lid_enc3_keys12.scad — Вариант 4 крышки корпуса esposc (180 × 120 мм):
//   - 3× энкодера KY-040 (HW-040) вертикально СЛЕВА от экрана (X = 18.5 мм)
//   - экран Guition 4848S040 ПО ЦЕНТРУ (disp_x = 30.5 мм)
//   - 12× механических клавиш MX (матрица 3×4 СПРАВА от экрана, шаг 18.0 × 19.05 мм)
//
// Как пользоваться в OpenSCAD:
//   - Выберите view_mode в Customizer:
//       assembly               — сборка корпуса с новой крышкой и электроникой
//       lid                    — крышка на печать (лицом вниз, 0 поддержек)
//       lid_underside          — крышка изнутри (рельеф защёлок MX и прижимы экрана)
//       controls_block         — отдельные тестовые планки (энкодеры + клавиши) на печать
//       controls_block_preview — отдельные тестовые планки с электроникой
//   - F6 -> F7 для экспорта выбранного режима в STL.
// =============================================================================

/* [Режим просмотра и экспорта] */
view_mode = "assembly"; // [assembly:Сборка с новой крышкой, lid:Крышка Вариант 4 (печать), lid_underside:Крышка изнутри, controls_block:Отдельные тестовые блоки (печать), controls_block_preview:Отдельные тестовые блоки с электроникой]
explode = 0.0; // [0:0.05:1]
show_electronics = true;

/* [Габариты корпуса (New set 2: 180 × 120 × 43.5 мм)] */
frame_w = 180.0;
frame_d = 120.0;
disp_x = 30.5;          // Экран по центру (рамка 28.7..118.8 мм)
disp_y = 15.5;

/* [3× KY-040 (HW-040) слева и 12× MX (3×4) справа] */
lid_layout = "enc3_keys12";
enc_count = 3;
enc_x = 18.5;           // X осей энкодеров слева от экрана (плата 18.5 мм -> X = 9.25..27.75)
enc_y0 = 29.0;          // Y переднего энкодера
enc_pitch_y = 31.5;     // Шаг энкодеров по Y (центры 29.0, 60.5, 92.0; зазор между платами 5.5 мм)
enc_hole_d = 7.4;       // Отверстие Ø7.4 под втулку M7

mx_cols = 3;
mx_rows = 4;
mx_x0 = 127.5;          // X левого столбца клавиш
mx_y0 = 25.0;           // Y переднего ряда клавиш
mx_pitch_x = 18.0;      // Шаг по X (под compact кейкап 17 мм)
mx_pitch_y = 19.05;     // Шаг по Y (стандарт 1U)
mx_cutout = 14.0;       // Окно под MX-свитч (+0.1 мм после примерки, чтобы свитч садился без подпилки)
mx_ledge_t = 1.5;       // Верхняя полка под защёлки свитча
mx_clip_relief = 1.0;   // Расширение кармана защёлок снизу на сторону
mx_boss_extra_t = 1.0;  // Утолщение снизу под матрицей MX (2.5 + 1.0 = 3.5 мм)

/* [Полоса-карман изнутри над клавишами под TTP223 (3 или 4 шт.)] */
touch_strip_enabled = true;
touch_strip_x0 = 119.8; // Ширина полосы 51.2 мм (влезает и 3×, и 4× TTP223 11×15 мм)
touch_strip_x1 = 171.0;
touch_strip_y0 = 93.0;  // Высота полосы 16.0 мм (под TTP223 15 мм + запас 1 мм)
touch_strip_y1 = 109.0;
touch_skin_t = 0.8;     // Толщина пластика над сенсором (4 слоя по 0.2 мм)

// Базовые параметры корпуса (совпадают с пресетом New set 2 из esposc_frame.json)
base_t = 3.0;
wall_h = 38.0;
lid_t = 2.5;
corner_r = 1.5;

wall_margin = 3.0;
wall_t = 3.0;
rear_t = 2.5;
wall_clear = 0.25;
wall_end_clear = 0.3;
wall_chamfer = 0.5;
wall_mode = "printed";
show_lid = true;
show_walls = true;
show_stand = false;
rear_labels = true;
side_wall_service = true;
side_wall_door_open = 0;
sw_win_w = 70.0;
sw_win_y0 = 16.0;
sw_win_y1 = 31.0;
sw_hinge_gap = 6.0;
sw_latch_gap = 8.0;
sw_latch_offset = 3.5;
sw_knuckle_d = 5.0;
sw_knuckle_clear = 0.25;
sw_pin_hole_d = 2.2;

post_size = 10.5;
post_slot_depth = 2.3;
post_screw_off = 4.6;
guide_t = 1.8;
guide_h = 4.5;
guide_chamfer = 0.6;
guide_post_gap = 1.0;

m3_tap_d = 2.6;
m3_clear_d = 3.4;
m3_csink_d = 6.4;
m3_csink_h = 1.8;
bottom_screw_head = "countersunk";
m25_tap_d = 2.1;

foot_d = 10.4;
foot_pocket_h = 0.8;
foot_inset = 16.0;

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
disp_clamp_gap = 0.6;
disp_clamp_w = 9.0;
disp_clamp_l = 10.0;
disp_clamp_t = 3.0;
disp_pillar_inset_x = 20.0;

dac_w = 32.0;
dac_d = 17.0;
dac_pcb_t = 1.6;
dac_standoff_h = 3.5;
dac_clear = 0.25;
dac_x = 26.0;
dac_rear_gap = 0.4;
dac_jack_dx = 6.0;
dac_jack_z_off = 2.5;
dac_out_d = 6.4;
dac_plug_recess_d = 10.6;
dac_plug_recess_h = 1.0;

car_x0 = 116.0;
car_y0 = 18.0;
car_w = 40.4;
car_d = 64.0;
car_t = 1.6;
car_standoff_h = 3.0;
dev_in_car_x = 7.0;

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

if (view_mode == "assembly") {
    ex = explode;
    color(col_base) translate([0, 0, -25 * ex]) base_frame();
    color(col_post) corner_posts_assembled(ex);
    color(col_rear) translate([0, 35 * ex, 8 * ex]) rear_panel();
    color(col_wall_3d) translate([-35 * ex, 0, 8 * ex]) left_wall();
    color(col_wall_3d) translate([ 35 * ex, 0, 8 * ex]) right_wall();
    color(col_wall_3d) translate([0, -35 * ex, 8 * ex]) front_wall();
    color(col_door) translate([-35 * ex, 0, 8 * ex]) left_wall_door();
    color(col_door) translate([ 35 * ex, 0, 8 * ex]) right_wall_door();

    dz_lid = 55 * ex;
    color(col_lid) translate([0, 0, dz_lid]) lid();
    color(col_clamp) translate([0, 0, dz_lid]) display_clamps_assembled(ex);

    if (show_electronics) {
        translate([0, 0, dz_lid + 12 * ex]) elec_guition_panel();
        translate([0, 0, dz_lid]) elec_lid_controls();
        elec_devkit_carrier();
        elec_dac_pcm5102();
        elec_usb_bsp();
        elec_rear_connectors();
        translate([0, 0, -32 * ex]) elec_rubber_feet();
    }
} else if (view_mode == "lid") {
    lid_print();
} else if (view_mode == "lid_underside") {
    translate([0, frame_d, z_top])
        rotate([180, 0, 0]) {
            color(col_lid) lid();
            color(col_clamp) display_clamps_assembled(0.15);
        }
} else if (view_mode == "controls_block") {
    controls_test_block_print();
} else if (view_mode == "controls_block_preview") {
    translate([-ctrl_blk_x0, -ctrl_blk_y0, -z_lid]) {
        color(col_lid) controls_test_block();
        if (show_electronics) {
            elec_lid_controls();
        }
    }
}
