// =============================================================================
// params.scad — Производные координаты и цвета (исходные параметры — в esposc_frame.scad)
// Система координат прибора (правосторонняя):
//   X: 0 .. frame_w (слева направо при взгляде спереди: экран слева, начинка справа)
//   Y: 0 .. frame_d (спереди назад: Y=0 — передняя стенка, Y=frame_d — задняя панель)
//   Z: 0 .. z_top   (снизу вверх: дно -> стенки -> крышка)
// =============================================================================

z_floor = base_t;
z_lid = z_floor + wall_h;
z_top = z_lid + lid_t;

// Границы стенок и задней панели
wall_left_x = wall_margin;
wall_right_x = frame_w - wall_margin - wall_t;
wall_front_y = wall_margin;
rear_y = frame_d - wall_margin - rear_t;
rear_outer_y = rear_y + rear_t;

wall_span_x = frame_w - 2 * (post_size - post_slot_depth + wall_end_clear);
wall_span_y = frame_d - 2 * (post_size - post_slot_depth + wall_end_clear);
wall_x0 = post_size - post_slot_depth + wall_end_clear;
wall_y0 = post_size - post_slot_depth + wall_end_clear;

// Дисплей и стойки прижима (4 стойки по передней и задней граням экрана)
disp_cx = disp_x + disp_size / 2;
disp_cy = disp_y + disp_size / 2;
z_disp_front = z_top - bezel_t - disp_gasket;
z_disp_back = z_disp_front - disp_depth;
z_disp_pillar = z_disp_back + disp_clamp_gap;
disp_pillar_x1 = disp_x + disp_pillar_inset_x;
disp_pillar_x2 = disp_x + disp_size - disp_pillar_inset_x;
disp_pillar_yf = disp_y - disp_clear - 3.1;
disp_pillar_yr = disp_y + disp_size + disp_clear + 3.1;

// ЦАП GY-PCM5102 (32 x 17 мм: джек 3.5 мм слева у задней стенки, 6 пинов I2S справа)
dac_y = rear_y - dac_rear_gap - dac_d;
out_x = dac_x + dac_jack_dx;
out_z = z_floor + dac_standoff_h + dac_pcb_t + dac_jack_z_off;

// Носитель и ESP32-S3-DevKitC-1 N8R2 (в правом отсеке, 44 мм до задней панели)
dev_w = 25.4;
dev_l = 62.74;
dev_x0 = car_x0 + dev_in_car_x;
dev_y0 = car_y0 + 4.0;
dev_y1 = dev_y0 + dev_l;
otg_x = dev_x0 + 6.8;
dev_com_x = dev_x0 + dev_w - 6.8;
dev_usb_z = z_floor + car_standoff_h + car_t + 8.5 + 1.6 + 1.63;

// Задние разъёмы: удлинитель COM, USB-A BSP, вход 5V M11 и кнопка KCD11
com_z = z_floor + com_z_off;
bsp_y = rear_y - bsp_rear_gap - bsp_pcb_d;
bsp_z = z_floor + bsp_standoff_h + bsp_pcb_t + 2.9;
pwr_z = z_floor + pwr_z_off;
kcd_z = z_floor + kcd_z_off;

// Центры угловых винтов M3
post_screw_pts = [
    [post_screw_off, post_screw_off],
    [frame_w - post_screw_off, post_screw_off],
    [post_screw_off, frame_d - post_screw_off],
    [frame_w - post_screw_off, frame_d - post_screw_off]
];

// Разрезы на направляющих дна и крышки под задние разъёмы и ложементы (отсортированы по X)
rear_inner_gaps = [
    [dac_x - 2.5, dac_x + dac_w + 1.5],
    [com_x - 7.5, com_x + 7.5],
    [bsp_x - bsp_pcb_w / 2 - 1.0, bsp_x + bsp_pcb_w / 2 + 1.0],
    [pwr_x - 9.0, pwr_x + 9.0]
];
rear_outer_gaps = [
    [out_x - 6.0, out_x + 6.0],
    [com_x - 7.5, com_x + 7.5],
    [bsp_x - 9.0, bsp_x + 9.0],
    [pwr_x - 9.0, pwr_x + 9.0]
];
lid_rear_gaps = [];

// Палитра (для превью)
col_base    = [0.22, 0.24, 0.29];
col_post    = [0.28, 0.31, 0.37];
col_rear    = [0.25, 0.28, 0.34];
col_wall    = [0.85, 0.83, 0.72, 0.85];
col_wall_3d = [0.30, 0.33, 0.39];
col_door    = [0.40, 0.45, 0.52];
col_lid     = [0.27, 0.30, 0.36];
col_clamp   = [0.92, 0.55, 0.18];

$fn = 40;
