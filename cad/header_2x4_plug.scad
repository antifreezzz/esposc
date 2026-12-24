// Параметрическая «вилка» с юбкой под гребёнку 2x4 (шаг 2.54 мм)
// Предназначена для стыковки с голой розеткой (мамой) 2x4 на плате экрана
// без зацепов — внешняя юбка обхватывает корпус мамы и полностью убирает люфт.
//
// Сборка:
//   1. Припаяйте провода к прямой гребёнке-папе 2x4.
//   2. Проденьте провода через крышку (для прямого выхода) и вставьте гребёнку
//      в корпус до упора в перегородку.
//   3. (Опционально) капните термоклей в полость пайки для разгрузки проводов.
//   4. Закройте заднюю крышку (упоры на крышке прижимают гребёнку к перегородке).
//
// Печать: без поддержек, слой 0.16–0.20 мм, сопло 0.4 мм, PLA / PETG.

/* [Основные настройки] */
// Направление выхода кабеля: "straight" (прямой) или "90deg" (вбок на 90°)
cable_exit = "straight"; // [straight, 90deg]

// Что рендерить: "both" (корпус + крышка), "body", "cap"
part = "both"; // [both, body, cap]

/* [Размеры розетки (мамы) 2x4 на плате] */
female_w = 10.6;      // Длина корпуса мамы (вдоль 4 пинов), обычно 10.5..10.7 мм
female_d = 5.1;       // Ширина корпуса мамы (2 ряда), обычно 5.0..5.2 мм
skirt_tol = 0.20;     // Зазор юбки на сторону (подберите 0.15..0.30 под ваш принтер)
skirt_h = 6.5;        // Глубина юбки (при высоте мамы 8.5 мм остаётся ~2 мм до платы)

/* [Размеры гребёнки (папы) 2x4 внутри вилки] */
male_w = 10.16;       // Длина пластикового изолятора папы (4 * 2.54)
male_d = 5.08;        // Ширина пластикового изолятора папы (2 * 2.54)
male_h = 2.55;        // Толщина пластикового изолятора папы
male_tol = 0.18;      // Зазор посадки папы на сторону (плотная посадка)

/* [Конструкция корпуса и крышки] */
wall = 1.3;           // Толщина стенки юбки (выступает на ~1.5 мм от мамы)
corner_r = 0.9;       // Скругление внешних углов
septum_h = 0.8;       // Толщина внутренней перегородки (удерживает папу от вытягивания)
pin_win_w = 9.2;      // Окно в перегородке под штырьки (4 пина: 8.26 мм + запас)
pin_win_d = 4.0;      // Окно в перегородке под штырьки (2 ряда: 3.18 мм + запас)

solder_cavity_h = 7.5; // Высота полости пайки и загиба проводов
cap_thickness = 1.8;   // Толщина задней крышки
cap_plug_h = 2.4;      // Глубина посадочного пояска крышки
cap_tol = 0.15;        // Зазор посадки крышки в корпус
cap_hold_legs = true;  // Угловые упоры на крышке (прижимают пластик папы от вдавливания)

// Размеры окна вывода кабеля
cable_straight_w = 6.4;
cable_straight_d = 4.0;
cable_side_w = 4.4;    // Ширина бокового выхода (по Y)
cable_side_h = 5.2;    // Высота бокового выхода (по Z)

$fn = 36;
eps = 0.05;

// Расчётные размеры
inner_skirt_w = female_w + 2 * skirt_tol;
inner_skirt_d = female_d + 2 * skirt_tol;

outer_w = inner_skirt_w + 2 * wall;
outer_d = inner_skirt_d + 2 * wall;

cavity_w = max(male_w + 2 * male_tol + 0.3, 10.8);
cavity_d = max(male_d + 2 * male_tol + 0.2, 5.6);

z_septum = skirt_h;
z_male   = z_septum + septum_h;
z_cavity = z_male + male_h;
total_h  = z_cavity + solder_cavity_h;

module rounded_rect(w, d, r) {
    rr = min(r, min(w, d) / 2 - 0.01);
    offset(r = rr)
        square([w - 2 * rr, d - 2 * rr], center = true);
}

module rounded_box(w, d, h, r) {
    linear_extrude(height = h)
        rounded_rect(w, d, r);
}

module pin1_marker(z_start, h) {
    // Треугольная метка 1-го пина на торце -X
    translate([-outer_w / 2, -outer_d / 4, z_start])
        linear_extrude(height = h)
            polygon(points = [
                [0.1, -0.9],
                [-0.55, 0],
                [0.1, 0.9]
            ]);
}

module grip_ribs() {
    // Небольшие рёбра хвата на длинных гранях в верхней части корпуса
    rib_count = 3;
    rib_spacing = 2.0;
    z0 = z_male + 2.0;
    for (s = [-1, 1]) {
        for (i = [0 : rib_count - 1]) {
            translate([0, s * (outer_d / 2), z0 + i * rib_spacing])
                rotate([0, 90, 0])
                    cylinder(h = outer_w - 3.6, r = 0.38, center = true);
        }
    }
}

module plug_body() {
    difference() {
        union() {
            // Основной корпус
            rounded_box(outer_w, outer_d, total_h, corner_r);
            // Рёбра хвата (выше зоны юбки, чтобы не мешать деталям на плате)
            grip_ribs();
            // Метка 1-го пина
            pin1_marker(z_male, total_h - z_male - 1.0);
        }

        // 1. Полость юбки (надевается на корпус мамы 2x4 на плате)
        translate([0, 0, -eps])
            rounded_box(inner_skirt_w, inner_skirt_d, skirt_h + eps, 0.25);

        // Заходная фаска на входе юбки (легче надевать + компенсация «слоновьей ноги»)
        translate([0, 0, -eps])
            hull() {
                linear_extrude(0.05)
                    rounded_rect(inner_skirt_w + 0.7, inner_skirt_d + 0.7, 0.35);
                translate([0, 0, 0.8])
                    linear_extrude(0.05)
                        rounded_rect(inner_skirt_w, inner_skirt_d, 0.25);
            }

        // Небольшая фаска под перегородкой (улучшает печать без поддержек)
        translate([0, 0, z_septum - 0.35])
            hull() {
                linear_extrude(0.05)
                    rounded_rect(inner_skirt_w, inner_skirt_d, 0.25);
                translate([0, 0, 0.35 + eps])
                    linear_extrude(0.05)
                        rounded_rect(pin_win_w, pin_win_d, 0.2);
            }

        // 2. Окно в перегородке под штырьки папы
        translate([0, 0, z_septum - eps])
            rounded_box(pin_win_w, pin_win_d, septum_h + 2 * eps, 0.2);

        // 3. Карман под пластиковый изолятор папы 2x4
        translate([0, 0, z_male - eps])
            rounded_box(male_w + 2 * male_tol, male_d + 2 * male_tol, male_h + 2 * eps, 0.2);

        // 4. Верхняя полость для пайки проводов и посадки крышки
        translate([0, 0, z_cavity - eps])
            rounded_box(cavity_w, cavity_d, solder_cavity_h + 2 * eps, 0.3);

        // 5. Если выбран угловой выход 90° — U-образный вырез в стенке +X
        if (cable_exit == "90deg") {
            slot_r = cable_side_w / 2;
            slot_z_bottom = total_h - cable_side_h;
            translate([outer_w / 2 - wall - 1.0, 0, slot_z_bottom + slot_r])
                rotate([0, 90, 0])
                    hull() {
                        cylinder(h = wall + 2.5, r = slot_r);
                        translate([-(cable_side_h + 1.0), 0, 0])
                            cylinder(h = wall + 2.5, r = slot_r);
                    }
        }
    }
}

module plug_cap() {
    // Крышка печатается плоской стороной вниз (Z = 0)
    plug_w = cavity_w - 2 * cap_tol;
    plug_d = cavity_d - 2 * cap_tol;

    difference() {
        union() {
            // Внешняя крышка
            rounded_box(outer_w, outer_d, cap_thickness, corner_r);

            // Посадочный поясок (входит внутрь полости пайки)
            if (cable_exit == "straight") {
                translate([0, 0, cap_thickness - eps])
                    rounded_box(plug_w, plug_d, cap_plug_h + eps, 0.25);
            } else {
                // Для 90° укорачиваем поясок со стороны выхода кабеля (+X), чтобы не было тонких стенок
                cut_x = 2.6;
                translate([-cut_x / 2, 0, cap_thickness - eps])
                    rounded_box(plug_w - cut_x, plug_d, cap_plug_h + eps, 0.25);
            }

            // Прочные торцевые рёбра-упоры (прижимают пластик папы к перегородке мимо паек)
            if (cap_hold_legs) {
                leg_h = solder_cavity_h - 0.15;
                leg_t = 0.80; // Толщина ребра по X (проходит по краю пластика папы, минуя пины)
                leg_w = plug_d - 0.2; // Во всю ширину по Y — не обламывается при печати
                for (sx = [-1, 1]) {
                    // В варианте 90° со стороны выхода кабеля (+X) ребро не ставим
                    if (!(cable_exit == "90deg" && sx == 1)) {
                        translate([
                            sx * (plug_w / 2 - leg_t / 2),
                            0,
                            cap_thickness - eps
                        ])
                            rounded_box(leg_t, leg_w, leg_h + eps, 0.2);
                    }
                }
            }
        }

        // Вырез под прямой выход кабеля через центр крышки
        if (cable_exit == "straight") {
            translate([0, 0, -eps])
                rounded_box(cable_straight_w, cable_straight_d, cap_thickness + cap_plug_h + 2 * eps, cable_straight_d / 2 - 0.05);
            // Лёгкая фаска на выходе кабеля, чтобы не перетиралась изоляция
            translate([0, 0, -eps])
                hull() {
                    linear_extrude(0.05)
                        rounded_rect(cable_straight_w + 0.8, cable_straight_d + 0.8, cable_straight_d / 2 + 0.35);
                    translate([0, 0, 0.5])
                        linear_extrude(0.05)
                            rounded_rect(cable_straight_w, cable_straight_d, cable_straight_d / 2 - 0.05);
                }
        }
    }
}

// Раскладка на столе печати
if (part == "body" || part == "both") {
    plug_body();
}
if (part == "cap" || part == "both") {
    translate([part == "both" ? outer_w + 4.0 : 0, 0, 0])
        plug_cap();
}
