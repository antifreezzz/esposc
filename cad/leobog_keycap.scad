// Параметрический 1u кейкап со стемом под свитчи Leobog / MX
// Размеры стема сняты с проверенного keycap_small_nozzle_test.stl (Ø5.20 мм, крест 4.20x1.20 мм).
//
// Пресеты (переменная preset):
//   "cube_foam" — скруглённый кубик с фаской 45° под матрицу esposc 3x4 (16.6 x 17.6 x 7.8 мм, равные зазоры ~1.4 мм, карман под пенку 1.5–2 мм)
//   "compact"   — низкая компактная кнопка под панель/контроллер (17.0 x 17.0 x 6.2 мм, тихая)
//   "quiet"     — стандартная по ширине, но ниже и тише оригинала (18.0 x 18.0 x 8.5 мм)
//   "original"  — точная геометрия исходного STL (18.0 x 18.0 x 11.0 мм)
//   "custom"    — использовать ручные параметры ниже

preset = "cube_foam"; // "cube_foam" | "compact" | "quiet" | "original" | "custom"

// --- Ручные параметры (работают при preset = "custom") ---
custom_bottom_size_x  = 16.6;
custom_bottom_size_y  = 17.6;
custom_top_size_x     = 16.6;
custom_top_size_y     = 17.6;
custom_total_height   = 7.8;
custom_bottom_radius  = 2.2;
custom_top_radius     = 2.2;
custom_top_chamfer    = 1.1;  // верхняя фаска 45° (>0 включает прямой корпус-кубик с фаской сверху)
custom_side_curve     = 0.35;
custom_top_thickness  = 1.8;
custom_wall_thickness = 1.3;
custom_stem_recess    = 0.0;
custom_cross_depth    = 4.2;
custom_dish_depth     = 0.0;

// --- Стем под Leobog (проверенная посадка) ---
stem_outer_d  = 5.40;  // наружный диаметр цилиндра (5.40 = стенка >0.51 мм у углов креста под сопло 0.4, при этом влезает в пылезащитный бортик Leobog)
cross_length  = 4.20;  // длина лучей креста
cross_width_x = 1.20;  // толщина горизонтального луча
cross_width_y = 1.20;  // толщина вертикального луча
stem_chamfer  = 0.0;   // 0 = строго как в оригинальном STL (без ступеньки и утончения стенки)

// --- Опции печати и рендера ---
print_upside_down = true; // true = верхом на стол, без поддержек
slices            = 24;   // плавность боковин
$fn               = 64;
stem_fn           = 128;  // гладкость цилиндра стема

// ============================================================
// Выбор параметров по пресету
// ============================================================
bottom_size_x  = preset == "cube_foam" ? 16.6 :
                 preset == "compact"   ? 17.0 :
                 preset == "quiet"     ? 18.0 :
                 preset == "original"  ? 18.0 : custom_bottom_size_x;

bottom_size_y  = preset == "cube_foam" ? 17.6 :
                 preset == "compact"   ? 17.0 :
                 preset == "quiet"     ? 18.0 :
                 preset == "original"  ? 18.0 : custom_bottom_size_y;

top_size_x     = preset == "cube_foam" ? 16.6 :
                 preset == "compact"   ? 14.2 :
                 preset == "quiet"     ? 14.5 :
                 preset == "original"  ? 14.5 : custom_top_size_x;

top_size_y     = preset == "cube_foam" ? 17.6 :
                 preset == "compact"   ? 14.2 :
                 preset == "quiet"     ? 14.5 :
                 preset == "original"  ? 14.5 : custom_top_size_y;

total_height   = preset == "cube_foam" ? 7.8  :
                 preset == "compact"   ? 6.2  :
                 preset == "quiet"     ? 8.5  :
                 preset == "original"  ? 11.0 : custom_total_height;

bottom_radius  = preset == "cube_foam" ? 2.2  :
                 preset == "compact"   ? 1.2  :
                 preset == "quiet"     ? 1.0  :
                 preset == "original"  ? 1.0  : custom_bottom_radius;

top_radius     = preset == "cube_foam" ? 2.2  :
                 preset == "compact"   ? 2.6  :
                 preset == "quiet"     ? 3.8  :
                 preset == "original"  ? 4.0  : custom_top_radius;

top_chamfer    = preset == "cube_foam" ? 1.1  :
                 preset == "custom"    ? custom_top_chamfer : 0.0;

side_curve     = preset == "cube_foam" ? 0.0  :
                 preset == "compact"   ? 0.35 :
                 preset == "quiet"     ? 0.55 :
                 preset == "original"  ? 0.55 : custom_side_curve;

top_thickness  = preset == "cube_foam" ? 1.8  :
                 preset == "compact"   ? 2.0  :
                 preset == "quiet"     ? 3.0  :
                 preset == "original"  ? 1.0  : custom_top_thickness;

wall_thickness = preset == "cube_foam" ? 1.3  :
                 preset == "compact"   ? 1.8  :
                 preset == "quiet"     ? 1.8  :
                 preset == "original"  ? 1.3  : custom_wall_thickness;

stem_recess    = preset == "cube_foam" ? 0.0  :
                 preset == "compact"   ? 0.0  :
                 preset == "quiet"     ? 0.8  :
                 preset == "original"  ? 1.0  : custom_stem_recess;

cross_depth    = preset == "cube_foam" ? 4.2  :
                 preset == "compact"   ? 4.2  :
                 preset == "quiet"     ? 4.7  :
                 preset == "original"  ? 9.0  : custom_cross_depth;

dish_depth     = preset == "custom"    ? custom_dish_depth : 0.0;

// Защита от пробивания крышки вырезом креста
safe_cross_depth = min(cross_depth, total_height - stem_recess - max(1.0, top_thickness - 0.2));

// ============================================================
// Геометрия
// ============================================================
module rounded_rect(sx, sy, r) {
    rr = min(r, min(sx, sy) / 2 - 0.05);
    offset(r = rr)
        square([sx - 2 * rr, sy - 2 * rr], center = true);
}

module outer_shell() {
    if (top_chamfer > 0) {
        c = min(top_chamfer, total_height - 0.5);
        body_h = total_height - c;

        // Прямые вертикальные стенки (кубик со скруглёнными углами)
        linear_extrude(height = body_h + 0.01)
            rounded_rect(bottom_size_x, bottom_size_y, bottom_radius);

        // Точная верхняя фаска 45° по всему периметру (печатается лицом вниз без провисов)
        hull() {
            translate([0, 0, body_h])
                linear_extrude(height = 0.01)
                    rounded_rect(bottom_size_x, bottom_size_y, bottom_radius);
            translate([0, 0, total_height - 0.01])
                linear_extrude(height = 0.01)
                    rounded_rect(bottom_size_x - 2 * c, bottom_size_y - 2 * c, max(0.4, bottom_radius - c));
        }
    } else {
        dz = total_height / slices;
        for (i = [0 : slices - 1]) {
            t0 = i / slices;
            t1 = (i + 1) / slices;

            k0 = pow(t0, 1 + side_curve);
            k1 = pow(t1, 1 + side_curve);

            sx0 = bottom_size_x + (top_size_x - bottom_size_x) * k0;
            sx1 = bottom_size_x + (top_size_x - bottom_size_x) * k1;
            sy0 = bottom_size_y + (top_size_y - bottom_size_y) * k0;
            sy1 = bottom_size_y + (top_size_y - bottom_size_y) * k1;
            r0  = bottom_radius + (top_radius - bottom_radius) * pow(t0, 2);
            r1  = bottom_radius + (top_radius - bottom_radius) * pow(t1, 2);

            hull() {
                translate([0, 0, i * dz])
                    linear_extrude(height = 0.01)
                        rounded_rect(sx0, sy0, r0);
                translate([0, 0, (i + 1) * dz - 0.01])
                    linear_extrude(height = 0.01)
                        rounded_rect(sx1, sy1, r1);
            }
        }
    }
}

module inner_cavity() {
    cavity_h = total_height - top_thickness;
    bot_in_x = bottom_size_x - 2 * wall_thickness;
    bot_in_y = bottom_size_y - 2 * wall_thickness;
    top_in_x = top_size_x - 2 * wall_thickness;
    top_in_y = top_size_y - 2 * wall_thickness;

    if (cavity_h > 0.2) {
        if (top_chamfer > 0) {
            // Прямая ровная полость под вкладыш из пенки (14.0 x 15.0 x 6.0 мм)
            translate([0, 0, -0.05])
                linear_extrude(height = cavity_h + 0.05)
                    rounded_rect(bot_in_x, bot_in_y, max(0.5, bottom_radius - wall_thickness));
        } else {
            hull() {
                translate([0, 0, -0.05])
                    linear_extrude(height = 0.05)
                        rounded_rect(bot_in_x, bot_in_y, max(0.5, bottom_radius - 0.3));
                translate([0, 0, cavity_h - 0.01])
                    linear_extrude(height = 0.01)
                        rounded_rect(top_in_x, top_in_y, max(0.6, top_radius - 1.2));
            }
        }
    }
}

module cross_2d(extra = 0) {
    square([cross_length + 2 * extra, cross_width_x + 2 * extra], center = true);
    square([cross_width_y + 2 * extra, cross_length + 2 * extra], center = true);
}

module mx_stem() {
    stem_top = total_height - top_thickness + 0.5;
    stem_h   = stem_top - stem_recess;

    difference() {
        translate([0, 0, stem_recess])
            cylinder(d = stem_outer_d, h = stem_h, $fn = stem_fn);

        // Вырез креста (ровный, как в оригинальном STL)
        translate([0, 0, stem_recess - 0.05])
            linear_extrude(height = safe_cross_depth + 0.05)
                cross_2d(0);

        // Опциональная корректная фаска (только если stem_chamfer > 0)
        if (stem_chamfer > 0) {
            hull() {
                translate([0, 0, stem_recess - 0.05])
                    linear_extrude(height = 0.05)
                        cross_2d(stem_chamfer);
                translate([0, 0, stem_recess + stem_chamfer])
                    linear_extrude(height = 0.01)
                        cross_2d(0);
            }
        }
    }
}

module keycap() {
    difference() {
        union() {
            difference() {
                outer_shell();
                inner_cavity();
            }
            mx_stem();
        }
        // Опциональное сферическое углубление сверху (лучше печатать обычной стороной вверх)
        if (dish_depth > 0) {
            top_min = min(top_size_x, top_size_y);
            r_dish = (pow(top_min * 0.45, 2) + pow(dish_depth, 2)) / (2 * dish_depth);
            translate([0, 0, total_height + r_dish - dish_depth])
                sphere(r = r_dish, $fn = 64);
        }
    }
}

if (print_upside_down) {
    translate([0, 0, total_height])
        rotate([180, 0, 0])
            keycap();
} else {
    keycap();
}
