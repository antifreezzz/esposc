// Барабанщик: конечности, режимы хэта и времени, сбивки, крэш.
#include "acid_drummer.h"
#include "acid_beat.h"
#include "pl_grids.h"
#include "test.h"

#include <string.h>

#define GOLD_A 0x681deb03u
#define GOLD_B 0x2a02f97du // плотный набор: очереди бочки двумя ногами (до них было 0xc3807805)
#define GOLD_C 0x006aab7bu

static acid_drummer_t d;
static acid_hit_t h[ACID_DRUMMER_MAX];

static int has(const acid_hit_t *x, int n, int note)
{
    for (int i = 0; i < n; i++) {
        if (x[i].note == note) {
            return 1;
        }
    }
    return 0;
}

// Руки - всё, кроме ног: бочка 36 и педаль 44.
static int hands(const acid_hit_t *x, int n)
{
    int c = 0;
    for (int i = 0; i < n; i++) {
        c += x[i].note != 36 && x[i].note != 44;
    }
    return c;
}

// Ручки в умолчания плюс вкл, точка карты, плотности; сбивки выключены.
static void setup(int kx, int ky, int dk, int ds, int dh)
{
    acid_drummer_init(&d);
    acid_drummer_set(&d, DRM_ON, 1);
    acid_drummer_set(&d, DRM_X, kx);
    acid_drummer_set(&d, DRM_Y, ky);
    acid_drummer_set(&d, DRM_KICK, dk);
    acid_drummer_set(&d, DRM_SNARE, ds);
    acid_drummer_set(&d, DRM_HAT, dh);
    acid_drummer_set(&d, DRM_FILL_EVERY, 0);
}

// Точка карты, где дорожка хэта бьёт (уровень > 0) на всех шагах g0..g1 паттерна из 32.
static int find_hat_point(int g0, int g1, int *kx, int *ky)
{
    for (int x = 0; x < 128; x++) {
        for (int y = 0; y < 128; y++) {
            int ok = 1;
            for (int s = g0; s <= g1 && ok; s++) {
                ok = pl_grids_level(pl_grids_u8(x), pl_grids_u8(y), 2, s) > 0;
            }
            if (ok) {
                *kx = x;
                *ky = y;
                return 1;
            }
        }
    }
    return 0;
}

TEST(test_off_silent)
{
    acid_drummer_init(&d);
    acid_drummer_set(&d, DRM_KICK, 127);
    acid_drummer_set(&d, DRM_SNARE, 127);
    acid_drummer_set(&d, DRM_HAT, 127);
    acid_drummer_set(&d, DRM_FILL_EVERY, 1);
    CHECK(d.knob[DRM_ON] == 0);
    for (int i = 0; i < 64; i++) {
        if (i == 5) {
            acid_drummer_set(&d, DRM_FILL_NOW, 1);
        }
        CHECK(acid_drummer_step(&d, i % 16, (uint32_t)(i / 16), h) == 0);
    }
    CHECK(d.fill_pending == 0 && d.crash_next == 0 && d.fill_from == d.fill_to);
}

TEST(test_limbs)
{
    uint32_t r = 12345;
    for (int c = 0; c < 50; c++) {
        r = r * 1664525u + 1013904223u;
        int x = (int)(r >> 24) & 127;
        r = r * 1664525u + 1013904223u;
        int y = (int)(r >> 24) & 127;
        r = r * 1664525u + 1013904223u;
        setup(x, y, (int)(r >> 24) & 127, (int)(r >> 16) & 127, (int)(r >> 8) & 127);
        r = r * 1664525u + 1013904223u;
        acid_drummer_set(&d, DRM_CHAOS, (int)(r >> 24) & 127);
        acid_drummer_set(&d, DRM_HAT_MODE, (int)(r >> 20) % 3);
        acid_drummer_set(&d, DRM_TIME, (int)(r >> 18) & 1);
        acid_drummer_set(&d, DRM_FILL_EVERY, 1 + (int)(r >> 16) % 3);
        acid_drummer_set(&d, DRM_FILL_LEN, (int)(r >> 14) % 3);
        int press = (int)(r >> 8) % 32;
        for (int i = 0; i < 32; i++) {
            if (i == press) {
                acid_drummer_set(&d, DRM_FILL_NOW, 1);
            }
            int n = acid_drummer_step(&d, i % 16, (uint32_t)(i / 16), h);
            CHECK(n >= 0 && n <= ACID_DRUMMER_MAX);
            CHECK(hands(h, n) <= 2);
            CHECK(!((has(h, n, 42) || has(h, n, 46)) && (has(h, n, 51) || has(h, n, 53))));
        }
    }
    // Сбивка каждые 4 такта на 4 долях, крэш после неё: пройти 5 тактов с максимальными плотностями.
    setup(64, 64, 127, 127, 127);
    acid_drummer_set(&d, DRM_FILL_EVERY, 1);
    acid_drummer_set(&d, DRM_FILL_LEN, 2);
    for (int i = 0; i < 80; i++) {
        int n = acid_drummer_step(&d, i % 16, (uint32_t)(i / 16), h);
        CHECK(n <= ACID_DRUMMER_MAX && hands(h, n) <= 2);
    }
}

TEST(test_hat_modes)
{
    setup(64, 64, 0, 0, 127);
    uint8_t xs = pl_grids_u8(64);
    const uint8_t dens[3] = {0, 0, 255}, none[3] = {0, 0, 0};
    int accents = 0, plain = 0;
    for (int mode = 0; mode < 3; mode++) {
        setup(64, 64, 0, 0, 127);
        acid_drummer_set(&d, DRM_HAT_MODE, mode);
        for (int i = 0; i < 32; i++) {
            uint8_t m = pl_grids_step(xs, xs, dens, none, i);
            int hit = (m >> 2) & 1, acc = (m >> 5) & 1;
            int n = acid_drummer_step(&d, i % 16, (uint32_t)(i / 16), h);
            if (mode == DRM_HAT_CLOSED) {
                CHECK(!has(h, n, 46) && has(h, n, 42) == hit);
                accents += acc;
                plain += hit && !acc;
            } else if (mode == DRM_HAT_OPEN) {
                CHECK(!has(h, n, 42) && has(h, n, 46) == hit);
            } else {
                CHECK(has(h, n, 46) == acc);
                CHECK(has(h, n, 42) == (hit && !acc));
            }
            for (int k = 0; k < n; k++) {
                if (h[k].note == 42 || h[k].note == 46) {
                    CHECK(h[k].vel >= (acc ? 112 : 82) && h[k].vel <= (acc ? 128 : 98));
                }
            }
        }
    }
    CHECK(accents > 0 && plain > 0); // точка карты годится: есть и акценты, и обычные удары
}

TEST(test_ride)
{
    setup(64, 64, 0, 0, 127);
    acid_drummer_set(&d, DRM_TIME, DRM_TIME_RIDE);
    uint8_t xs = pl_grids_u8(64);
    const uint8_t dens[3] = {0, 0, 255}, none[3] = {0, 0, 0};
    int rides = 0;
    for (int i = 0; i < 32; i++) {
        uint8_t m = pl_grids_step(xs, xs, dens, none, i);
        int hit = (m >> 2) & 1, acc = (m >> 5) & 1;
        int n = acid_drummer_step(&d, i % 16, (uint32_t)(i / 16), h);
        CHECK(!has(h, n, 42) && !has(h, n, 46));
        CHECK(has(h, n, 51) == (hit && !acc));
        CHECK(has(h, n, 53) == acc);
        CHECK(has(h, n, 44) == ((i % 16) == 4 || (i % 16) == 12));
        rides += has(h, n, 51) + has(h, n, 53);
    }
    CHECK(rides > 0);
}

TEST(test_auto_fill)
{
    int kx = 64, ky = 64;
    CHECK(find_hat_point(28, 31, &kx, &ky)); // такт 3 - вторая половина паттерна, шаги 28..31
    setup(kx, ky, 127, 127, 127);
    acid_drummer_set(&d, DRM_FILL_EVERY, 1); // каждые 4 такта
    acid_drummer_set(&d, DRM_FILL_LEN, 0);   // 1 доля
    static const int TOMS[4] = {50, 48, 45, 43}; // индекс 6 * k / 4: 0, 1, 3, 4
    int hat_before = 0;
    for (int bar = 0; bar < 5; bar++) {
        for (int s = 0; s < 16; s++) {
            int n = acid_drummer_step(&d, s, (uint32_t)bar, h);
            if (bar == 3 && s < 12) {
                hat_before += has(h, n, 42);
            }
            if (bar == 3 && s >= 12) {
                CHECK(d.fill_from == 12 && d.fill_to == 16);
                CHECK(!has(h, n, 42) && !has(h, n, 46));
                CHECK(has(h, n, TOMS[s - 12]));
                CHECK(hands(h, n) <= 2);
            }
            if (bar == 4 && s == 0) {
                CHECK(has(h, n, 49) && has(h, n, 36));
                CHECK(!has(h, n, 42) && !has(h, n, 46));
            }
            if (bar < 3) {
                CHECK(d.fill_from == d.fill_to);
            }
            if (bar == 4 && s == 1) {
                CHECK(d.crash_next == 0);
            }
        }
    }
    CHECK(hat_before > 0); // вне сбивки время играет
}

TEST(test_fill_now)
{
    int kx = 64, ky = 64, toms = 0;
    // Нажали на шаге 5: сбивка с ближайшей доли, 8..15.
    setup(kx, ky, 127, 127, 127);
    for (int s = 0; s < 16; s++) {
        int n = acid_drummer_step(&d, s, 0, h);
        if (s == 5) {
            CHECK(d.fill_from == d.fill_to);
            acid_drummer_set(&d, DRM_FILL_NOW, 1);
        }
        if (s >= 8) {
            CHECK(d.fill_from == 8 && d.fill_to == 16);
            CHECK(!has(h, n, 42) && !has(h, n, 46));
            int tom = has(h, n, 50) || has(h, n, 48) || has(h, n, 47) || has(h, n, 45) || has(h, n, 43)
                      || has(h, n, 41);
            // Том там, где дорожка хэта бьёт при плотности +128 (уровень > 0).
            CHECK(tom == (pl_grids_level(pl_grids_u8(kx), pl_grids_u8(ky), 2, s) > 0));
            toms += tom;
        }
        if (s == 9) { // повторное нажатие внутри сбивки ничего не меняет
            acid_drummer_set(&d, DRM_FILL_NOW, 0);
            acid_drummer_set(&d, DRM_FILL_NOW, 1);
            CHECK(d.fill_pending == 0);
            CHECK(d.fill_from == 8 && d.fill_to == 16);
        }
    }
    CHECK(toms > 0);
    for (int s = 0; s < 16; s++) {
        int n = acid_drummer_step(&d, s, 1, h);
        CHECK(d.fill_from == d.fill_to);
        if (s == 0) {
            CHECK(has(h, n, 49) && has(h, n, 36));
        }
    }

    // Нажали на последней доле (шаг 13): сбивка начинается в следующем такте с шага 0, на весь такт.
    setup(kx, ky, 127, 127, 127);
    for (int s = 0; s < 16; s++) {
        acid_drummer_step(&d, s, 0, h);
        CHECK(d.fill_from == d.fill_to);
        if (s == 13) {
            acid_drummer_set(&d, DRM_FILL_NOW, 1);
            CHECK(d.fill_pending == 1);
        }
    }
    CHECK(d.fill_pending == 1);
    for (int s = 0; s < 16; s++) {
        int n = acid_drummer_step(&d, s, 1, h);
        CHECK(d.fill_from == 0 && d.fill_to == 16);
        CHECK(d.fill_pending == 0);
        CHECK(!has(h, n, 42) && !has(h, n, 46));
        CHECK(hands(h, n) <= 2);
    }
    for (int s = 0; s < 16; s++) { // не дублируется: в такте 2 крэш и никакой новой сбивки
        int n = acid_drummer_step(&d, s, 2, h);
        CHECK(d.fill_from == d.fill_to);
        if (s == 0) {
            CHECK(has(h, n, 49) && has(h, n, 36));
        }
    }
}

TEST(test_fill_now_needs_release)
{
    setup(64, 64, 127, 127, 127);
    for (int s = 0; s < 4; s++) {
        acid_drummer_step(&d, s, 0, h);
    }
    acid_drummer_set(&d, DRM_FILL_NOW, 1);
    CHECK(d.fill_pending == 1);
    for (int s = 4; s < 16; s++) {
        acid_drummer_step(&d, s, 0, h);
    }
    CHECK(d.fill_from == 4 && d.fill_to == 16);
    for (int s = 0; s < 16; s++) {
        acid_drummer_step(&d, s, 1, h);
        if (s == 0) {
            acid_drummer_set(&d, DRM_FILL_NOW, 1); // 1 -> 1: не отпускали, второй сбивки нет
            CHECK(d.fill_pending == 0);
        }
        CHECK(d.fill_from == d.fill_to);
    }
    for (int s = 0; s < 16; s++) {
        acid_drummer_step(&d, s, 2, h);
        if (s == 1) {
            acid_drummer_set(&d, DRM_FILL_NOW, 0);
            acid_drummer_set(&d, DRM_FILL_NOW, 1); // 1 -> 0 -> 1: запускается
            CHECK(d.fill_pending == 1);
        }
        if (s >= 4) {
            CHECK(d.fill_from == 4 && d.fill_to == 16);
        }
    }
}

TEST(test_list_ignore)
{
    acid_drummer_init(&d);
    CHECK(acid_drummer_set(&d, DRM_HAT_MODE, 1) == 1);
    CHECK(acid_drummer_set(&d, DRM_HAT_MODE, 3) == 0 && d.knob[DRM_HAT_MODE] == 1);
    CHECK(acid_drummer_set(&d, DRM_TIME, 1) == 1);
    CHECK(acid_drummer_set(&d, DRM_TIME, 2) == 0 && d.knob[DRM_TIME] == 1);
    CHECK(acid_drummer_set(&d, DRM_FILL_EVERY, 3) == 1);
    CHECK(acid_drummer_set(&d, DRM_FILL_EVERY, 4) == 0 && d.knob[DRM_FILL_EVERY] == 3);
    CHECK(acid_drummer_set(&d, DRM_FILL_LEN, 2) == 1);
    CHECK(acid_drummer_set(&d, DRM_FILL_LEN, 3) == 0 && d.knob[DRM_FILL_LEN] == 2);
    CHECK(acid_drummer_set(&d, 0, 5) == 0);
    CHECK(acid_drummer_set(&d, DRM_SRC, PL_GRIDS_SRCS - 1) == 1);
    CHECK(acid_drummer_set(&d, DRM_SRC, PL_GRIDS_SRCS) == 0 && d.knob[DRM_SRC] == PL_GRIDS_SRCS - 1);
    CHECK(acid_drummer_set(&d, DRM_SWING, 3) == 1);
    CHECK(acid_drummer_set(&d, DRM_SWING, 4) == 0 && d.knob[DRM_SWING] == 3);
    CHECK(acid_drummer_set(&d, DRM_ROLL, 127) == 1 && d.knob[DRM_ROLL] == 127);
    CHECK(acid_drummer_set(&d, DRM_ROLL, 128) == 0 && acid_drummer_set(&d, DRM_SPEED + 1, 1) == 0);
}

TEST(test_defaults)
{
    acid_drummer_init(&d);
    CHECK(d.knob[DRM_ON] == 0 && d.knob[DRM_X] == 64 && d.knob[DRM_Y] == 64);
    CHECK(d.knob[DRM_KICK] == 80 && d.knob[DRM_SNARE] == 70 && d.knob[DRM_HAT] == 90);
    CHECK(d.knob[DRM_CHAOS] == 0 && d.knob[DRM_HAT_MODE] == 0 && d.knob[DRM_TIME] == 0);
    CHECK(d.knob[DRM_FILL_EVERY] == 2 && d.knob[DRM_FILL_LEN] == 0 && d.knob[DRM_FILL_NOW] == 0);
    CHECK(d.knob[DRM_SRC] == PL_GRIDS_SRC_MAP && d.knob[DRM_SWING] == 0 && acid_drummer_grid(&d) == PL_GRIDS_16);
    CHECK(DRM_ROLL == 15 && d.knob[DRM_ROLL] == 0);
}

TEST(test_deterministic)
{
    acid_hit_t a[64][ACID_DRUMMER_MAX], b[64][ACID_DRUMMER_MAX];
    int na[64], nb[64];
    for (int run = 0; run < 2; run++) {
        setup(40, 90, 100, 90, 110);
        acid_drummer_set(&d, DRM_CHAOS, 127);
        for (int i = 0; i < 64; i++) {
            if (run == 0) {
                na[i] = acid_drummer_step(&d, i % 16, (uint32_t)(i / 16), a[i]);
            } else {
                nb[i] = acid_drummer_step(&d, i % 16, (uint32_t)(i / 16), b[i]);
            }
        }
    }
    CHECK(memcmp(na, nb, sizeof na) == 0);
    for (int i = 0; i < 64; i++) {
        CHECK(memcmp(a[i], b[i], sizeof(acid_hit_t) * (size_t)na[i]) == 0);
    }
}

// Источник MAP играет как до банка: контрольная сумма нот и силы по трём наборам ручек (снята до правки;
// набор B пересчитан после двух ног - там бочка идёт очередями).
static uint32_t run_sum(void)
{
    uint32_t sum = 2166136261u;
    for (int i = 0; i < 16 * 16; i++) {
        if (i == 37) {
            acid_drummer_set(&d, DRM_FILL_NOW, 1);
        }
        int n = acid_drummer_step(&d, i % 16, (uint32_t)(i / 16), h);
        sum = (sum ^ (uint32_t)n) * 16777619u;
        for (int k = 0; k < n; k++) {
            sum = (sum ^ h[k].note) * 16777619u;
            sum = (sum ^ h[k].vel) * 16777619u;
        }
    }
    return sum;
}

TEST(test_map_golden)
{
    setup(40, 90, 100, 90, 110);
    acid_drummer_set(&d, DRM_CHAOS, 100);
    acid_drummer_set(&d, DRM_FILL_EVERY, 1);
    acid_drummer_set(&d, DRM_FILL_LEN, 2);
    acid_drummer_set(&d, DRM_HAT_MODE, DRM_HAT_MIX);
    uint32_t a = run_sum();
    setup(100, 20, 127, 127, 127);
    acid_drummer_set(&d, DRM_TIME, DRM_TIME_RIDE);
    acid_drummer_set(&d, DRM_FILL_EVERY, 2);
    uint32_t b = run_sum();
    setup(64, 64, 80, 70, 90);
    uint32_t c = run_sum();
    if (a != GOLD_A || b != GOLD_B || c != GOLD_C) {
        printf("  golden: 0x%08xu 0x%08xu 0x%08xu\n", (unsigned)a, (unsigned)b, (unsigned)c);
    }
    CHECK(a == GOLD_A && b == GOLD_B && c == GOLD_C);
}

static int vel_of_note(const acid_hit_t *x, int n, int note)
{
    for (int i = 0; i < n; i++) {
        if (x[i].note == note) {
            return x[i].vel;
        }
    }
    return -1;
}

// Банк: FOUR FLOOR при умолчаниях плотности - бочка на каждую долю, малый на 2 и 4, точка карты не важна.
TEST(test_bank_source)
{
    for (int pt = 0; pt < 2; pt++) {
        setup(pt ? 3 : 120, pt ? 99 : 7, 80, 70, 90);
        acid_drummer_set(&d, DRM_SRC, 1);
        CHECK(strcmp(pl_grids_bank[0].name, "FOUR FLOOR") == 0);
        for (int i = 0; i < 32; i++) {
            int n = acid_drummer_step(&d, i % 16, (uint32_t)(i / 16), h);
            CHECK(has(h, n, 36) == (i % 4 == 0));
            CHECK(has(h, n, 38) == (i % 16 == 4 || i % 16 == 12));
            CHECK(has(h, n, 42) == (i % 4 == 2)); // украшения хэта при плотности 90 молчат
            if (i % 4 == 0) {
                CHECK(vel_of_note(h, n, 36) >= 112);
            }
        }
    }
}

// Свой рисунок: три силы удара, плотность убирает госты первыми.
TEST(test_user_ghosts)
{
    static pl_grids_pat_t u[PL_GRIDS_USER];
    memset(u, 0, sizeof u);
    u[0].lv[32 + 0] = PL_GRIDS_LV_ACC;
    u[0].lv[32 + 1] = PL_GRIDS_LV_HIT;
    u[0].lv[32 + 2] = PL_GRIDS_LV_GHOST;
    setup(64, 64, 80, 70, 90);
    acid_drummer_use_user(&d, u);
    acid_drummer_set(&d, DRM_SRC, PL_GRIDS_SRC_USER);
    for (int rep = 0; rep < 8; rep++) {
        int n = acid_drummer_step(&d, 0, 0, h);
        int v = vel_of_note(h, n, 38);
        CHECK(n == 1 && v >= 112 && v <= 128);
        n = acid_drummer_step(&d, 1, 0, h);
        v = vel_of_note(h, n, 38);
        CHECK(n == 1 && v >= 82 && v <= 98);
        n = acid_drummer_step(&d, 2, 0, h);
        v = vel_of_note(h, n, 38);
        CHECK(n == 1 && v >= 37 && v <= 53);
        CHECK(acid_drummer_step(&d, 3, 0, h) == 0);
    }
    acid_drummer_set(&d, DRM_SNARE, 50);
    CHECK(acid_drummer_step(&d, 1, 0, h) == 1);
    CHECK(acid_drummer_step(&d, 2, 0, h) == 0); // гост ушёл
    // Без своих рисунков источник молчит.
    acid_drummer_use_user(&d, NULL);
    acid_drummer_set(&d, DRM_SNARE, 127);
    CHECK(acid_drummer_step(&d, 0, 0, h) == 0);
}

// Триольная сетка: 12 шагов в такте, доля - 3 шага; сбивка, педаль и крэш считаются от неё.
TEST(test_triplet_grid)
{
    setup(64, 64, 80, 70, 90);
    acid_drummer_set(&d, DRM_SRC, PL_GRIDS_BANK); // последний в банке: триольный
    CHECK(strcmp(pl_grids_bank[PL_GRIDS_BANK - 1].name, "SHUFFLE") == 0);
    CHECK(acid_drummer_grid(&d) == PL_GRIDS_12T);
    acid_drummer_set(&d, DRM_TIME, DRM_TIME_RIDE);
    acid_drummer_set(&d, DRM_FILL_EVERY, 1); // каждые 4 такта
    acid_drummer_set(&d, DRM_FILL_LEN, 0);   // 1 доля
    for (int bar = 0; bar < 5; bar++) {
        for (int st = 0; st < 12; st++) {
            int n = acid_drummer_step(&d, st, (uint32_t)bar, h);
            CHECK(has(h, n, 44) == (st == 3 || st == 9));
            int in_fill = bar == 3 && st >= 9;
            CHECK((d.fill_from < d.fill_to && st >= d.fill_from && st < d.fill_to) == in_fill);
            if (in_fill) {
                CHECK(!has(h, n, 51) && !has(h, n, 53)); // рука времени в сбивке молчит
            }
            CHECK(has(h, n, 49) == (bar == 4 && st == 0)); // крэш после сбивки
        }
    }
    // «Сейчас» - с ближайшей доли триольной сетки.
    acid_drummer_set(&d, DRM_FILL_EVERY, 0);
    acid_drummer_step(&d, 0, 8, h);
    acid_drummer_set(&d, DRM_FILL_NOW, 1);
    acid_drummer_step(&d, 4, 8, h);
    CHECK(d.fill_from == d.fill_to);
    acid_drummer_step(&d, 5, 8, h);
    CHECK(d.fill_from == d.fill_to);
    acid_drummer_step(&d, 6, 8, h);
    CHECK(d.fill_from == 6 && d.fill_to == 12);
}

// Две ноги: бочка на соседних шагах чередует правую и левую (левая слабее), в очереди удары вне доли легче,
// первая доля группы - в полную силу. Одиночные удары не трогаем.
TEST(test_two_feet)
{
    setup(64, 64, 80, 70, 90);
    acid_drummer_set(&d, DRM_SRC, 16); // BOMB BLAST: бочка XxxxXxxx
    CHECK(strcmp(pl_grids_bank[15].name, "BOMB BLAST") == 0);
    int sum[4] = {0, 0, 0, 0}, n_sum = 0;
    for (int i = 0; i < 64; i++) {
        int n = acid_drummer_step(&d, i % 16, (uint32_t)(i / 16), h);
        int v = vel_of_note(h, n, 36);
        CHECK(v > 0);
        if (i >= 4) { // первая доля - ещё не очередь
            sum[i % 4] += v;
            n_sum += i % 4 == 0;
        }
    }
    int beat = sum[0] / n_sum, l1 = sum[1] / n_sum, r = sum[2] / n_sum, l2 = sum[3] / n_sum;
    CHECK(beat > 112);              // доля: акцент в полную силу
    CHECK(r < 90 && r > 76);        // правая вне доли: чуть легче обычного
    CHECK(l1 < r - 6 && l2 < r - 6); // левая слабее правой
    CHECK(l1 > 60 && l2 > 60);

    // Одиночные удары (FOUR FLOOR) - как раньше.
    setup(64, 64, 80, 70, 90);
    acid_drummer_set(&d, DRM_SRC, 1);
    for (int i = 0; i < 32; i++) {
        int n = acid_drummer_step(&d, i % 16, (uint32_t)(i / 16), h);
        if (i % 4 == 0) {
            CHECK(vel_of_note(h, n, 36) >= 112);
        }
    }
    // Стоп сбрасывает очередь: первый удар после него - правая в полную силу.
    setup(64, 64, 80, 70, 90);
    acid_drummer_set(&d, DRM_SRC, 16);
    acid_drummer_step(&d, 0, 0, h);
    acid_drummer_reset(&d);
    int n = acid_drummer_step(&d, 1, 0, h);
    CHECK(vel_of_note(h, n, 36) >= 82);
}

// Дробь (ROLL): свой рисунок - хэт на каждом шаге (акцент на долях), малый на 2 и 4 долях, бочка на долях.
static pl_grids_pat_t roll_pat[PL_GRIDS_USER];
static acid_hit_t rh[ACID_DRUMMER_ROLLS];
// Журнал такта: на каждый шаг до 24 тиков, в ячейке - число повторов ноты note на этом тике после шага.
static uint8_t roll_at[32][24];
static int roll_vel_bad, roll_foreign, roll_total;

static void roll_setup(int grid, int roll, int swing)
{
    memset(roll_pat, 0, sizeof roll_pat);
    roll_pat[0].grid = (uint8_t)grid;
    for (int g = 0; g < 32; g++) {
        roll_pat[0].lv[0 * 32 + g] = g % 4 == 0 ? PL_GRIDS_LV_ACC : 0;
        roll_pat[0].lv[1 * 32 + g] = g % 8 == 4 ? PL_GRIDS_LV_HIT : 0;
        roll_pat[0].lv[2 * 32 + g] = g % 4 == 0 ? PL_GRIDS_LV_ACC : PL_GRIDS_LV_HIT;
    }
    setup(64, 64, 80, 70, 90);
    acid_drummer_use_user(&d, roll_pat);
    acid_drummer_set(&d, DRM_SRC, PL_GRIDS_SRC_USER);
    acid_drummer_set(&d, DRM_SWING, swing);
    acid_drummer_set(&d, DRM_ROLL, roll);
}

// Два такта: шаг, потом тики до следующего шага (len[step & 1] - 1 штук). Считает повторы ноты note.
static void roll_run(int steps, const int len[2], int note)
{
    memset(roll_at, 0, sizeof roll_at);
    roll_vel_bad = roll_foreign = roll_total = 0;
    for (int g = 0; g < 2 * steps; g++) {
        int n = acid_drummer_step(&d, g % steps, (uint32_t)(g / steps), h);
        for (int t = 1; t < len[g & 1]; t++) {
            int k = acid_drummer_tick(&d, rh);
            roll_total += k;
            for (int i = 0; i < k; i++) {
                int first = vel_of_note(h, n, rh[i].note);
                roll_foreign += first < 0 || (rh[i].note != 38 && rh[i].note != 42 && rh[i].note != 51);
                roll_vel_bad += rh[i].vel >= first || rh[i].vel == 0;
                roll_at[g][t] += rh[i].note == note;
            }
        }
    }
}

TEST(test_roll_off_silent)
{
    static const int len[2] = {6, 6};
    roll_setup(PL_GRIDS_16, 0, 0);
    uint32_t rnd0 = d.rnd;
    roll_run(16, len, 42);
    CHECK(roll_total == 0);
    // Без дроби генератор случайных чисел идёт как раньше: хаос такта 0 (3) и по числу на удар -
    // 4 бочки, 2 малых, 16 хэтов на такт.
    acid_drummer_t ref;
    acid_drummer_init(&ref);
    ref.rnd = rnd0;
    for (int i = 0; i < 3 + 2 * (4 + 2 + 16); i++) {
        ref.rnd = ref.rnd * 1664525u + 1013904223u;
    }
    CHECK(d.rnd == ref.rnd);
}

TEST(test_roll_max)
{
    static const int len[2] = {6, 6};
    roll_setup(PL_GRIDS_16, 127, 0);
    roll_run(16, len, 42);
    CHECK(roll_foreign == 0 && roll_vel_bad == 0);
    int x2 = 0, x3 = 0, other = 0;
    for (int g = 0; g < 32; g++) {
        const uint8_t *a = roll_at[g];
        int two = a[3] == 1 && !a[1] && !a[2] && !a[4] && !a[5];
        int three = a[2] == 1 && a[4] == 1 && !a[1] && !a[3] && !a[5];
        int none = !a[1] && !a[2] && !a[3] && !a[4] && !a[5];
        x2 += two, x3 += three, other += !two && !three && !none;
        if (g % 4 == 0) {
            CHECK(none); // акцент не дробится
        }
    }
    CHECK(other == 0);
    CHECK(x2 >= 10 && x3 >= 2 && x2 + x3 >= 20); // на максимуме почти каждый обычный удар; x3 - примерно четверть
    roll_setup(PL_GRIDS_16, 127, 0);
    roll_run(16, len, 38);
    int snare = 0;
    for (int g = 0; g < 32; g++) {
        for (int t = 1; t < 6; t++) {
            snare += roll_at[g][t];
            CHECK(g % 8 == 4 || roll_at[g][t] == 0);
        }
    }
    CHECK(snare >= 3); // малый дробится тоже
}

TEST(test_roll_amount)
{
    static const int len[2] = {6, 6};
    int total[3];
    static const int knob[3] = {20, 64, 127};
    for (int i = 0; i < 3; i++) {
        roll_setup(PL_GRIDS_16, knob[i], 0);
        total[i] = 0;
        for (int rep = 0; rep < 8; rep++) {
            roll_run(16, len, 42);
            total[i] += roll_total;
        }
    }
    CHECK(total[0] > 0 && total[0] < total[1] && total[1] < total[2]);
}

// Свинг 3: чётный шаг длится 9 тиков, нечётный - 3. Повторы делят свой шаг ровно; в короткий не влезают.
TEST(test_roll_swing)
{
    static const int len[2] = {9, 3};
    roll_setup(PL_GRIDS_16, 127, 3);
    roll_run(16, len, 42);
    int rolled = 0;
    for (int g = 0; g < 32; g++) {
        const uint8_t *a = roll_at[g];
        if (g & 1) {
            CHECK(!a[1] && !a[2]);
            continue;
        }
        int two = a[4] == 1 && a[3] + a[6] == 0;
        int three = a[3] == 1 && a[6] == 1 && a[4] == 0;
        int sum = 0;
        for (int t = 1; t < 9; t++) {
            sum += a[t];
        }
        CHECK(sum == 0 || (two && sum == 1) || (three && sum == 2));
        rolled += sum > 0;
    }
    CHECK(rolled >= 6);
}

// Триольная сетка: шаг 8 тиков, дробь - 2 или 4 удара.
TEST(test_roll_triplet)
{
    static const int len[2] = {8, 8};
    roll_setup(PL_GRIDS_12T, 127, 0);
    roll_run(12, len, 42);
    int x2 = 0, x4 = 0;
    for (int g = 0; g < 24; g++) {
        const uint8_t *a = roll_at[g];
        int two = a[4] == 1 && a[2] + a[6] == 0;
        int four = a[2] == 1 && a[4] == 1 && a[6] == 1;
        int sum = 0;
        for (int t = 1; t < 8; t++) {
            sum += a[t];
        }
        CHECK(sum == 0 || (two && sum == 1) || (four && sum == 3));
        x2 += two && sum == 1, x4 += four;
    }
    CHECK(x2 >= 6 && x4 >= 1);
}

// Новый шаг и сброс обрывают недоигранную дробь.
TEST(test_roll_cancel)
{
    roll_setup(PL_GRIDS_16, 127, 0);
    int pending = 0;
    for (int g = 0; g < 32 && !pending; g++) {
        acid_drummer_step(&d, g % 16, (uint32_t)(g / 16), h);
        acid_drummer_t copy = d;
        for (int t = 1; t < 6; t++) {
            pending += acid_drummer_tick(&copy, rh);
        }
        if (pending) {
            acid_drummer_reset(&d);
            for (int t = 1; t < 6; t++) {
                CHECK(acid_drummer_tick(&d, rh) == 0);
            }
        }
    }
    CHECK(pending > 0);
    // Выключенный барабанщик не дробит.
    roll_setup(PL_GRIDS_16, 127, 0);
    acid_drummer_step(&d, 1, 0, h);
    acid_drummer_set(&d, DRM_ON, 0);
    for (int t = 1; t < 6; t++) {
        CHECK(acid_drummer_tick(&d, rh) == 0);
    }
}

TEST(test_drummer_speed)
{
    acid_drummer_t drummer;
    acid_drummer_init(&drummer);
    CHECK(acid_drummer_set(&drummer, DRM_SPEED, 0) == 1);
    CHECK(acid_drummer_set(&drummer, DRM_SPEED, 1) == 1);
    CHECK(acid_drummer_set(&drummer, DRM_SPEED, 2) == 1);
    CHECK(acid_drummer_set(&drummer, DRM_SPEED, 3) == 0);
}

// Дробь при скорости 2x и 0.5x: шаг и деление масштабируются.
TEST(test_roll_speed_2x_and_half)
{
    // 2x: триольная сетка, шаг 4 тика, повтор на тике 2.
    static const int len_2x_trip[2] = {4, 4};
    roll_setup(PL_GRIDS_12T, 127, 0);
    acid_drummer_set(&d, DRM_SPEED, ACID_BEAT_SPEED_2X);
    roll_run(12, len_2x_trip, 42);
    int x2_trip = 0;
    for (int g = 0; g < 24; g++) {
        const uint8_t *a = roll_at[g];
        int two = a[2] == 1 && !a[1] && !a[3];
        int sum = a[1] + a[2] + a[3];
        CHECK(sum == 0 || (two && sum == 1));
        x2_trip += two;
    }
    CHECK(x2_trip >= 4);

    // 2x: шестнадцатые со свингом 1, чётный шаг 4 тика (дробь на тике 2), нечётный 2 тика (без дроби).
    static const int len_2x_sw[2] = {4, 2};
    roll_setup(PL_GRIDS_16, 127, 1);
    acid_drummer_set(&d, DRM_SPEED, ACID_BEAT_SPEED_2X);
    roll_run(16, len_2x_sw, 42);
    int x2_sw = 0;
    for (int g = 0; g < 32; g++) {
        const uint8_t *a = roll_at[g];
        if (g & 1) {
            CHECK(!a[1]);
            continue;
        }
        int two = a[2] == 1 && !a[1] && !a[3];
        int sum = a[1] + a[2] + a[3];
        CHECK(sum == 0 || (two && sum == 1));
        x2_sw += two;
    }
    CHECK(x2_sw >= 4);

    // 0.5x: шестнадцатые, шаг 12 тиков. Дробь на 2 удара (тик 6) или на 6 ударов (тики 2, 4, 6, 8, 10).
    static const int len_half[2] = {12, 12};
    roll_setup(PL_GRIDS_16, 127, 0);
    acid_drummer_set(&d, DRM_SPEED, ACID_BEAT_SPEED_HALF);
    roll_run(16, len_half, 42);
    int x2_half = 0, x6_half = 0;
    for (int g = 0; g < 32; g++) {
        const uint8_t *a = roll_at[g];
        int two = a[6] == 1 && !a[1] && !a[2] && !a[3] && !a[4] && !a[5] && !a[7] && !a[8] && !a[9] && !a[10] && !a[11];
        int six = a[2] == 1 && a[4] == 1 && a[6] == 1 && a[8] == 1 && a[10] == 1 &&
                  !a[1] && !a[3] && !a[5] && !a[7] && !a[9] && !a[11];
        int sum = 0;
        for (int t = 1; t < 12; t++) {
            sum += a[t];
        }
        CHECK(sum == 0 || (two && sum == 1) || (six && sum == 5));
        x2_half += two;
        x6_half += six;
    }
    CHECK(x2_half >= 6 && x6_half >= 1);
}

TEST(test_user_polymetric_cycle)
{
    pl_grids_pat_t user[PL_GRIDS_USER];
    pl_grids_user_init(user);
    user[0].len = 7;
    user[0].lv[0] = 255;
    setup(0, 0, 127, 0, 0);
    acid_drummer_use_user(&d, user);
    acid_drummer_set(&d, DRM_SRC, PL_GRIDS_SRC_USER);
    for (int i = 0; i < 70; i++) {
        int n = acid_drummer_step(&d, i % 16, i / 16, h);
        CHECK(has(h, n, 36) == (i % 7 == 0));
    }
}

int main(void)
{
    RUN(test_user_polymetric_cycle);
    RUN(test_two_feet);
    RUN(test_off_silent);
    RUN(test_limbs);
    RUN(test_hat_modes);
    RUN(test_ride);
    RUN(test_auto_fill);
    RUN(test_fill_now);
    RUN(test_fill_now_needs_release);
    RUN(test_list_ignore);
    RUN(test_defaults);
    RUN(test_deterministic);
    RUN(test_map_golden);
    RUN(test_bank_source);
    RUN(test_user_ghosts);
    RUN(test_triplet_grid);
    RUN(test_roll_off_silent);
    RUN(test_roll_max);
    RUN(test_roll_amount);
    RUN(test_roll_swing);
    RUN(test_roll_triplet);
    RUN(test_roll_cancel);
    RUN(test_drummer_speed);
    RUN(test_roll_speed_2x_and_half);
    TEST_MAIN_END();
}
