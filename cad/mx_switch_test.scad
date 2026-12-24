// Тестовый модуль / плейт под MX-свитчи (универсальный: 3-pin и 5-pin)
// Сначала распечатай 1x1 для проверки посадки свитча,
// потом просто поменяй cols = 4; rows = 3; под матрицу 3x4 (79.2 x 60.15 мм).

cols = 1;               // Количество столбцов (для 3x4 поставь 4)
rows = 1;               // Количество строк (для 3x4 поставь 3)

pitch = 19.05;          // Стандартный шаг MX-клавиш (1U)
cutout = 13.9;          // Окно под свитч (подгони 13.9..14.2 под усадку своего принтера)
plate_thickness = 3.5;  // Общая толщина плейта (жёсткость для 3D-печати)
ledge_thickness = 1.5;  // Толщина верхней полки под защёлки свитча (стандарт MX = 1.5 мм)
clip_relief = 1.0;      // Расширение снизу с каждой стороны, чтобы защёлки чётко раскрылись
border = 1.5;           // Бортик по краям пластины

eps = 0.05;

module mx_cutout() {
    // Верхнее сквозное окно 14x14 мм под корпус свитча
    translate([0, 0, -eps])
        linear_extrude(plate_thickness + 2 * eps)
            square([cutout, cutout], center = true);

    // Нижний карман под защёлки (по X и Y, чтобы свитч можно было вставить любой стороной)
    relief_h = plate_thickness - ledge_thickness;
    if (relief_h > 0) {
        translate([0, 0, -eps])
            linear_extrude(relief_h + eps)
                square([cutout + 2 * clip_relief, cutout + 2 * clip_relief], center = true);
    }
}

module mx_plate(cols, rows) {
    total_w = cols * pitch + 2 * border;
    total_h = rows * pitch + 2 * border;

    difference() {
        linear_extrude(plate_thickness)
            square([total_w, total_h], center = true);

        for (c = [0 : cols - 1]) {
            for (r = [0 : rows - 1]) {
                x = (c - (cols - 1) / 2) * pitch;
                y = (r - (rows - 1) / 2) * pitch;
                translate([x, y, 0])
                    mx_cutout();
            }
        }
    }
}

mx_plate(cols, rows);
