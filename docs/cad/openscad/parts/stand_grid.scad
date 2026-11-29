// =============================================================================
// parts/stand_grid.scad - Усиливающая решётка дна со встроенными откидными
// стойками (подставкой) для каркасного корпуса esposc.
// Использует общие габариты и крепёж из esposc_frame.scad / params.scad / lib.scad.
// Локальная СК решётки: Z = 0 (низ к столу) .. stand_grid_t (верх к дну корпуса).
// В сборке с корпусом располагается на Z = -stand_grid_t .. 0.
// =============================================================================

_st_leg_t   = stand_grid_t - 1.0;
_st_leg_r   = _st_leg_t / 2;
_st_z_hinge = _st_leg_r + 0.3;
_st_open_ang = -(90 + stand_over_center_deg);

// Позиция шарнира задних ножек параметрически от frame_d (работает и для 120, и для 135 мм)
_st_y_hinge_rear = frame_d - 43.0;
_st_max_rear_leg = frame_d - stand_rim_w - _st_y_hinge_rear - 2.0;

function _st_calc_leg_len(lever_arm, deg) =
    let(
        ta = tan(deg),
        co = cos(stand_over_center_deg),
        so = sin(stand_over_center_deg)
    )
    (_st_z_hinge + lever_arm * ta) / (co + so * ta);

_st_L_single = min(_st_calc_leg_len(_st_y_hinge_rear, stand_tilt_deg),      _st_max_rear_leg);
_st_L_low    = min(_st_calc_leg_len(_st_y_hinge_rear, stand_tilt_low_deg),  _st_max_rear_leg - 6.0);
_st_L_high   = min(_st_calc_leg_len(_st_y_hinge_rear, stand_tilt_high_deg), _st_max_rear_leg);

// Для вертикального разворота (экран слева, стоит на правом крае X = frame_w)
_st_x_hinge_port = 44.0;
_st_max_port_leg = _st_x_hinge_port - stand_rim_w - 2.0;
_st_L_port = min(_st_calc_leg_len(frame_w - _st_x_hinge_port, stand_tilt_deg), _st_max_port_leg);

_st_feet_x_single = [34.0, frame_w - 34.0];
_st_feet_x_dual   = [40.0, frame_w - 40.0];
_st_feet_x_orient = [64.0, frame_w - 36.0];
_st_port_y_orient = [30.0, frame_d - 30.0];

_st_w_single = 14.0;
_st_w_outer  = 24.0;
_st_w_arm    = 4.5;
_st_w_inner  = _st_w_outer - 2 * _st_w_arm - 2 * stand_hinge_clear;

_st_bail_x0    = 26.0;
_st_bail_x1    = frame_w - 26.0;
_st_bail_arm_w = 8.0;
_st_bail_bar_w = 8.0;

_st_col_grid = [0.20, 0.23, 0.28];
_st_col_leg1 = [0.92, 0.55, 0.18];
_st_col_leg2 = [0.20, 0.68, 0.85];

// Ниша шарнира с наклонным упором (100 град) и глухими U-пазами оси сверху
module _st_hinge_pocket_cutout(w, L, finger_notch = true) {
    c = stand_hinge_clear;
    pw = w + 2 * c;

    y_stop_h = -(_st_leg_r / cos(stand_over_center_deg));
    y_stop_0 = y_stop_h - _st_z_hinge * tan(stand_over_center_deg);
    y_stop_t = y_stop_h + (stand_grid_t - _st_z_hinge) * tan(stand_over_center_deg);
    y_front_top = min(y_stop_t, -(_st_leg_r + c));

    translate([-pw / 2, 0, 0])
        rotate([90, 0, 90])
            linear_extrude(height = pw)
                polygon([
                    [y_stop_0,    -eps],
                    [L + c + 1.0, -eps],
                    [L + c + 1.0, stand_grid_t + eps],
                    [y_front_top, stand_grid_t + eps],
                    [y_stop_h,    _st_z_hinge]
                ]);

    if (finger_notch) {
        translate([0, L + c + 1.0, -eps])
            cylinder(d = min(pw * 0.85, 11.0), h = stand_grid_t * 0.65);
    }

    // Глухие U-пазы под ось шарнира (открыты вверх к Z = stand_grid_t, запираются дном корпуса)
    pin_seat = 4.0;
    pin_slot_d = stand_hinge_pin_d + 0.25;
    translate([-(pw / 2 + pin_seat), 0, 0])
        rotate([90, 0, 90])
            linear_extrude(height = pw + 2 * pin_seat)
                union() {
                    translate([0, _st_z_hinge]) circle(d = pin_slot_d);
                    translate([-pin_slot_d / 2, _st_z_hinge])
                        square([pin_slot_d, stand_grid_t - _st_z_hinge + eps]);
                }
}

module _st_hinge_keepout_2d(w, L, wall = 5.5) {
    c = stand_hinge_clear;
    rrect_2d(-w / 2 - c - wall, -(_st_leg_r + 3.5 + wall),
              w / 2 + c + wall,  L + c + 4.5 + wall, r = 2.0);
}

module _st_simple_leg_3d(w, L) {
    tip_r = 2.0;
    difference() {
        translate([-w / 2, 0, _st_z_hinge])
            rotate([90, 0, 90])
                linear_extrude(height = w)
                    hull() {
                        circle(r = _st_leg_r);
                        translate([L - tip_r, -_st_leg_r + tip_r]) circle(r = tip_r);
                        translate([L - tip_r,  _st_leg_r - tip_r]) circle(r = tip_r);
                    }
        translate([-w / 2 - eps, 0, _st_z_hinge])
            rotate([0, 90, 0])
                cylinder(d = stand_hinge_pin_d + 0.3, h = w + 2 * eps);
    }
}

module _st_dual_outer_leg_3d(L_out, L_in) {
    c = stand_hinge_clear;
    inner_slot_w = _st_w_inner + 2 * c;
    tip_bar = max(5.5, L_out - L_in - 1.2);
    difference() {
        _st_simple_leg_3d(_st_w_outer, L_out);
        translate([-inner_slot_w / 2, -(_st_leg_r + 1.0), -eps])
            cube([inner_slot_w, _st_leg_r + 1.0 + L_out - tip_bar, stand_grid_t + 2 * eps]);
    }
}

module _st_u_bail_3d(L) {
    translate([_st_bail_x0 + _st_bail_arm_w / 2, _st_y_hinge_rear, 0])
        _st_simple_leg_3d(_st_bail_arm_w, L);
    translate([_st_bail_x1 - _st_bail_arm_w / 2, _st_y_hinge_rear, 0])
        _st_simple_leg_3d(_st_bail_arm_w, L);
    translate([_st_bail_x0, _st_y_hinge_rear + L - _st_bail_bar_w, _st_z_hinge - _st_leg_r])
        rbox(0, 0, 0, _st_bail_x1 - _st_bail_x0, _st_bail_bar_w, _st_leg_t, r = 1.5);
}

module _st_grid_cutouts_2d() {
    if (stand_grid_pattern == "x_brace") {
        // Крупные треугольные окна (Х-ферма + центральная перемычка):
        // длинные прямые линии, минимум ретрактов, максимальная скорость печати
        difference() {
            rrect_2d(stand_rim_w, stand_rim_w,
                     frame_w - stand_rim_w, frame_d - stand_rim_w, r = 2.0);
            // Диагонали X
            hull() {
                translate([stand_rim_w, stand_rim_w]) circle(d = stand_rib_w * 1.4);
                translate([frame_w - stand_rim_w, frame_d - stand_rim_w]) circle(d = stand_rib_w * 1.4);
            }
            hull() {
                translate([stand_rim_w, frame_d - stand_rim_w]) circle(d = stand_rib_w * 1.4);
                translate([frame_w - stand_rim_w, stand_rim_w]) circle(d = stand_rib_w * 1.4);
            }
            // Продольное и поперечное ребро по центру + центральный узел
            translate([frame_w / 2 - stand_rib_w / 2, 0])
                square([stand_rib_w, frame_d]);
            translate([0, frame_d / 2 - stand_rib_w / 2])
                square([frame_w, stand_rib_w]);
            translate([frame_w / 2, frame_d / 2])
                circle(d = 12.0);
        }
    } else if (stand_grid_pattern == "hex") {
        dx = stand_cell_pitch;
        dy = stand_cell_pitch * sqrt(3) / 2;
        hex_r = (stand_cell_pitch - stand_rib_w) / sqrt(3);
        cols = ceil(frame_w / dx) + 2;
        rows = ceil(frame_d / dy) + 2;
        for (r = [-1 : rows]) {
            for (c = [-1 : cols]) {
                cx = c * dx + (r % 2 == 0 ? 0 : dx / 2);
                cy = r * dy;
                translate([cx, cy])
                    rotate([0, 0, 30])
                        circle(r = hex_r, $fn = 6);
            }
        }
    } else if (stand_grid_pattern == "diag") {
        step = stand_cell_pitch * 0.9;
        hole = (step - stand_rib_w * 1.414) / 1.414;
        cols = ceil((frame_w + frame_d) / step) + 2;
        translate([frame_w / 2, frame_d / 2])
            rotate([0, 0, 45])
                for (ix = [-cols : cols], iy = [-cols : cols]) {
                    translate([ix * step, iy * step])
                        offset(r = 1.2)
                            square([hole - 2.4, hole - 2.4], center = true);
                }
    } else {
        step = stand_cell_pitch;
        hole = step - stand_rib_w;
        cols = floor((frame_w - 2 * stand_rim_w) / step);
        rows = floor((frame_d - 2 * stand_rim_w) / step);
        x_start = (frame_w - cols * step) / 2;
        y_start = (frame_d - rows * step) / 2;
        for (ix = [0 : cols - 1], iy = [0 : rows - 1]) {
            translate([x_start + ix * step + stand_rib_w / 2, y_start + iy * step + stand_rib_w / 2])
                rrect_2d(0, 0, hole, hole, r = 2.0);
        }
    }
}

module _st_solid_keepouts_2d() {
    // 4 угловые площадки (объединяют винт M3 и резиновую ножку D10 в одну крепкую опору)
    corner_pairs = [
        [[post_screw_off, post_screw_off],                       [foot_inset, foot_inset]],
        [[frame_w - post_screw_off, post_screw_off],             [frame_w - foot_inset, foot_inset]],
        [[post_screw_off, frame_d - post_screw_off],             [foot_inset, frame_d - foot_inset]],
        [[frame_w - post_screw_off, frame_d - post_screw_off],   [frame_w - foot_inset, frame_d - foot_inset]]
    ];
    for (cp = corner_pairs) {
        hull() {
            translate(cp[0]) circle(r = 7.0);
            translate(cp[1]) circle(r = foot_d / 2 + 2.2);
        }
    }

    if (stand_style == "flip_feet") {
        for (fx = _st_feet_x_single)
            translate([fx, _st_y_hinge_rear])
                _st_hinge_keepout_2d(_st_w_single, _st_L_single);
    } else if (stand_style == "dual_stage") {
        for (fx = _st_feet_x_dual)
            translate([fx, _st_y_hinge_rear])
                _st_hinge_keepout_2d(_st_w_outer, _st_L_high);
    } else if (stand_style == "u_bail") {
        translate([_st_bail_x0 + _st_bail_arm_w / 2, _st_y_hinge_rear])
            _st_hinge_keepout_2d(_st_bail_arm_w, _st_L_single);
        translate([_st_bail_x1 - _st_bail_arm_w / 2, _st_y_hinge_rear])
            _st_hinge_keepout_2d(_st_bail_arm_w, _st_L_single);
        rrect_2d(_st_bail_x0 - 4.0, _st_y_hinge_rear + _st_L_single - _st_bail_bar_w - 3.5,
                 _st_bail_x1 + 4.0, _st_y_hinge_rear + _st_L_single + 4.5, r = 2.0);
    } else if (stand_style == "dual_orient") {
        for (fx = _st_feet_x_orient)
            translate([fx, _st_y_hinge_rear])
                _st_hinge_keepout_2d(_st_w_single, _st_L_single);
        for (py = _st_port_y_orient)
            translate([_st_x_hinge_port, py])
                rotate([0, 0, 90])
                    _st_hinge_keepout_2d(_st_w_single, _st_L_port);
    }
}

// =============================================================================
// Публичные модули (Z = 0 .. stand_grid_t)
// =============================================================================
module stand_grid_plate() {
    rim = stand_lightweight ? min(stand_rim_w, 6.0) : stand_rim_w;
    difference() {
        union() {
            if (stand_lightweight) {
                // Облегчённый режим: сама рама-решётка тонкая (stand_thin_t у дна корпуса),
                // а полная толщина stand_grid_t остаётся только у 4 углов и подушек шарниров.
                translate([0, 0, stand_grid_t - stand_thin_t])
                    linear_extrude(height = stand_thin_t)
                        difference() {
                            rrect_2d(0, 0, frame_w, frame_d, corner_r);
                            difference() {
                                intersection() {
                                    rrect_2d(rim, rim, frame_w - rim, frame_d - rim, r = 2.0);
                                    _st_grid_cutouts_2d();
                                }
                                _st_solid_keepouts_2d();
                            }
                        }
                // Полноразмерные (Z = 0 .. stand_grid_t) площадки углов и шарниров
                linear_extrude(height = stand_grid_t)
                    intersection() {
                        rrect_2d(0, 0, frame_w, frame_d, corner_r);
                        _st_solid_keepouts_2d();
                    }
            } else {
                // Полная решётка одинаковой толщины stand_grid_t по всей площади
                difference() {
                    rbox(0, 0, 0, frame_w, frame_d, stand_grid_t, corner_r);
                    translate([0, 0, -eps])
                        linear_extrude(height = stand_grid_t + 2 * eps)
                            difference() {
                                intersection() {
                                    rrect_2d(rim, rim, frame_w - rim, frame_d - rim, r = 2.0);
                                    _st_grid_cutouts_2d();
                                }
                                _st_solid_keepouts_2d();
                            }
                }
            }
        }

        if (stand_style == "flip_feet") {
            for (fx = _st_feet_x_single)
                translate([fx, _st_y_hinge_rear, 0])
                    _st_hinge_pocket_cutout(_st_w_single, _st_L_single);
        } else if (stand_style == "dual_stage") {
            for (fx = _st_feet_x_dual)
                translate([fx, _st_y_hinge_rear, 0])
                    _st_hinge_pocket_cutout(_st_w_outer, _st_L_high);
        } else if (stand_style == "u_bail") {
            translate([_st_bail_x0 + _st_bail_arm_w / 2, _st_y_hinge_rear, 0])
                _st_hinge_pocket_cutout(_st_bail_arm_w, _st_L_single, finger_notch = false);
            translate([_st_bail_x1 - _st_bail_arm_w / 2, _st_y_hinge_rear, 0])
                _st_hinge_pocket_cutout(_st_bail_arm_w, _st_L_single, finger_notch = false);
            c = stand_hinge_clear;
            translate([_st_bail_x0 - c, _st_y_hinge_rear + _st_L_single - _st_bail_bar_w - c, -eps])
                cube([_st_bail_x1 - _st_bail_x0 + 2 * c, _st_bail_bar_w + 2 * c, stand_grid_t + 2 * eps]);
            translate([(_st_bail_x0 + _st_bail_x1) / 2, _st_y_hinge_rear + _st_L_single + 1.5, -eps])
                cylinder(d = 14.0, h = stand_grid_t * 0.7);
        } else if (stand_style == "dual_orient") {
            for (fx = _st_feet_x_orient)
                translate([fx, _st_y_hinge_rear, 0])
                    _st_hinge_pocket_cutout(_st_w_single, _st_L_single);
            for (py = _st_port_y_orient)
                translate([_st_x_hinge_port, py, 0])
                    rotate([0, 0, 90])
                        _st_hinge_pocket_cutout(_st_w_single, _st_L_port);
        }

        // 4 угловых отверстия под нижние винты M3
        for (p = post_screw_pts) {
            translate([p[0], p[1], -eps])
                cylinder(d = m3_clear_d, h = stand_grid_t + 2 * eps);
            if (bottom_screw_head == "countersunk") {
                countersink_down_z(p[0], p[1], 0, m3_csink_d, m3_clear_d, m3_csink_h);
            } else if (bottom_screw_head == "counterbore") {
                translate([p[0], p[1], -eps])
                    cylinder(d = 6.2, h = 2.4 + eps);
            }
        }

        // 4 углубления снизу под резиновые ножки D10 мм
        for (px = [foot_inset, frame_w - foot_inset],
             py = [foot_inset, frame_d - foot_inset]) {
            translate([px, py, -eps])
                cylinder(d = foot_d, h = foot_pocket_h + eps);
        }
    }
}

module stand_legs_assembled(deployed = true) {
    ang = deployed ? _st_open_ang : 0;

    if (stand_style == "flip_feet") {
        color(_st_col_leg1)
        for (fx = _st_feet_x_single)
            translate([fx, _st_y_hinge_rear, _st_z_hinge])
                rotate([ang, 0, 0])
                    translate([0, 0, -_st_z_hinge])
                        _st_simple_leg_3d(_st_w_single, _st_L_single);
    } else if (stand_style == "dual_stage") {
        ang_out = (deployed && stand_dual_stage == "high") ? _st_open_ang : 0;
        ang_in  = (deployed && stand_dual_stage == "low")  ? _st_open_ang : 0;
        for (fx = _st_feet_x_dual) {
            color(_st_col_leg1)
            translate([fx, _st_y_hinge_rear, _st_z_hinge])
                rotate([ang_out, 0, 0])
                    translate([0, 0, -_st_z_hinge])
                        _st_dual_outer_leg_3d(_st_L_high, _st_L_low);

            color(_st_col_leg2)
            translate([fx, _st_y_hinge_rear, _st_z_hinge])
                rotate([ang_in, 0, 0])
                    translate([0, 0, -_st_z_hinge])
                        _st_simple_leg_3d(_st_w_inner, _st_L_low);
        }
    } else if (stand_style == "u_bail") {
        color(_st_col_leg1)
        translate([0, _st_y_hinge_rear, _st_z_hinge])
            rotate([ang, 0, 0])
                translate([0, -_st_y_hinge_rear, -_st_z_hinge])
                    _st_u_bail_3d(_st_L_single);
    } else if (stand_style == "dual_orient") {
        ang_land = (deployed && (stand_orient == "landscape" || stand_orient == "both")) ? _st_open_ang : 0;
        ang_port = (deployed && (stand_orient == "portrait"  || stand_orient == "both")) ? _st_open_ang : 0;

        color(_st_col_leg1)
        for (fx = _st_feet_x_orient)
            translate([fx, _st_y_hinge_rear, _st_z_hinge])
                rotate([ang_land, 0, 0])
                    translate([0, 0, -_st_z_hinge])
                        _st_simple_leg_3d(_st_w_single, _st_L_single);

        color(_st_col_leg2)
        for (py = _st_port_y_orient)
            translate([_st_x_hinge_port, py, _st_z_hinge])
                rotate([0, 0, 90])
                    rotate([ang_port, 0, 0])
                        translate([0, 0, -_st_z_hinge])
                            _st_simple_leg_3d(_st_w_single, _st_L_port);
    }
}

// Сборка подставки целиком под дном корпуса (Z = -stand_grid_t .. 0)
module stand_grid_assembled(deployed = true, ex = 0) {
    translate([0, 0, -stand_grid_t - 40 * ex]) {
        color(_st_col_grid) stand_grid_plate();
        stand_legs_assembled(deployed = deployed);
    }
}

// Ориентации для печати (Z = 0 на столе, 0 поддержек)
module stand_grid_print() {
    translate([0, frame_d, stand_grid_t])
        rotate([180, 0, 0])
            stand_grid_plate();
}

module stand_legs_print() {
    gap = 6.0;
    if (stand_style == "flip_feet") {
        color(_st_col_leg1)
        for (i = [0 : 1])
            translate([i * (_st_w_single + gap) + _st_w_single / 2, _st_leg_r, -(_st_z_hinge - _st_leg_r)])
                _st_simple_leg_3d(_st_w_single, _st_L_single);
    } else if (stand_style == "dual_stage") {
        for (i = [0 : 1]) {
            color(_st_col_leg1)
            translate([i * (_st_w_outer + gap) + _st_w_outer / 2, _st_leg_r, -(_st_z_hinge - _st_leg_r)])
                _st_dual_outer_leg_3d(_st_L_high, _st_L_low);
            color(_st_col_leg2)
            translate([i * (_st_w_inner + gap) + _st_w_inner / 2, _st_L_high + gap + _st_leg_r + 2.0, -(_st_z_hinge - _st_leg_r)])
                _st_simple_leg_3d(_st_w_inner, _st_L_low);
        }
    } else if (stand_style == "u_bail") {
        color(_st_col_leg1)
        translate([-_st_bail_x0, -(_st_y_hinge_rear - _st_leg_r), -(_st_z_hinge - _st_leg_r)])
            _st_u_bail_3d(_st_L_single);
    } else if (stand_style == "dual_orient") {
        color(_st_col_leg1)
        for (i = [0 : 1])
            translate([i * (_st_w_single + gap) + _st_w_single / 2, _st_leg_r, -(_st_z_hinge - _st_leg_r)])
                _st_simple_leg_3d(_st_w_single, _st_L_single);
        color(_st_col_leg2)
        for (i = [0 : 1])
            translate([(i + 2) * (_st_w_single + gap) + _st_w_single / 2, _st_leg_r, -(_st_z_hinge - _st_leg_r)])
                _st_simple_leg_3d(_st_w_single, _st_L_port);
    }
}

// Угол наклона корпуса для режима примерки на столе
function stand_active_tilt_deg() =
    (stand_style == "dual_stage")
        ? (stand_dual_stage == "high" ? stand_tilt_high_deg : stand_tilt_low_deg)
        : stand_tilt_deg;
