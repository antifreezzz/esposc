// Перегруз синта: чистый саб, обертоны по ручке, свист на гармонике ноты, тишина после ноты, мало алиасинга.
#include "acid_drive.h"
#include "test.h"

#include <math.h>
#include <string.h>

#define SR 48000.0f
#define N 24000
#define PI_D 3.14159265358979
#define TMAX (ACID_DRIVE_SLEEP + 4096)

static acid_drive_t d;
static float out[N];
static float in_buf[TMAX];
static float ref_buf[TMAX];
static float vec_buf[TMAX];

// Амплитуда частоты f в куске сигнала (Гёрцель).
static double amp_at(const float *x, int n, double f)
{
    double w = 2.0 * PI_D * f / SR, c = 2.0 * cos(w), s1 = 0.0, s2 = 0.0;
    for (int i = 0; i < n; i++) {
        double s0 = x[i] + c * s1 - s2;
        s2 = s1;
        s1 = s0;
    }
    return 2.0 * sqrt(s1 * s1 + s2 * s2 - c * s1 * s2) / n;
}

static double rms(const float *x, int n)
{
    double e = 0.0;
    for (int i = 0; i < n; i++) {
        e += (double)x[i] * x[i];
    }
    return sqrt(e / n);
}

// Синус f0 амплитуды a через перегруз; ручки заданы до вызова.
static void run_sine(double f0, float a, int n)
{
    acid_drive_pitch(&d, (float)f0);
    for (int i = 0; i < n; i++) {
        out[i] = acid_drive_run(&d, a * (float)sin(2.0 * PI_D * f0 * i / SR));
    }
}

// Самый сильный пик в +-5% от частоты f: свист захватывается ближайшей гармоникой ноты.
static double peak_near(double f)
{
    double best = 0.0;
    for (double x = 0.95 * f; x <= 1.05 * f; x += 2.0) {
        double a = amp_at(out + N / 2, N / 2, x);
        best = a > best ? a : best;
    }
    return best;
}

static void setup(int drive, int tone, int howl)
{
    acid_drive_init(&d, SR);
    acid_drive_set(&d, drive, tone, howl);
}

TEST(test_drive_zero_is_off)
{
    setup(0, 64, 0);
    CHECK(!acid_drive_on(&d));
    acid_drive_set(&d, 1, 64, 0);
    CHECK(acid_drive_on(&d));
}

// Саб 50 Гц проходит мимо перегруза: основной тон на месте и не гасится искажённым остатком
// (обертоны выше раздела - это и есть хруст поверх чистого низа).
TEST(test_drive_keeps_sub)
{
    setup(127, 64, 0);
    run_sine(50.0, 0.5f, N);
    double a1 = amp_at(out + N / 2, N / 2, 50.0);
    CHECK(a1 > 0.4 && a1 < 0.75);
}

// Больше ручки - больше обертонов на 220 Гц.
TEST(test_drive_more_knob_more_harmonics)
{
    double thd[3];
    int knob[3] = {10, 50, 127};
    for (int k = 0; k < 3; k++) {
        setup(knob[k], 30, 0);
        run_sine(220.0, 0.5f, N);
        const float *t = out + N / 2;
        double h = 0.0;
        for (int m = 2; m <= 7; m++) {
            h += amp_at(t, N / 2, 220.0 * m);
        }
        thd[k] = h / amp_at(t, N / 2, 220.0);
    }
    CHECK(thd[0] < thd[1]);
    CHECK(thd[1] < thd[2]);
    CHECK(thd[2] > 0.5);
}

// Громкость по ручке не прыгает: от слабого до максимума в пределах +-6 дБ от входа.
TEST(test_drive_level_stays_close)
{
    int knob[3] = {1, 64, 127};
    for (int k = 0; k < 3; k++) {
        setup(knob[k], 64, 0);
        run_sine(220.0, 0.5f, N);
        double r = rms(out + N / 2, N / 2) / (0.5 / sqrt(2.0));
        CHECK(r > 0.5 && r < 2.0);
    }
}

// Выход ограничен и без NaN даже на всём максимуме и громком входе.
TEST(test_drive_bounded)
{
    setup(127, 127, 127);
    run_sine(110.0, 2.0f, N);
    float pk = 0.0f;
    int finite = 1;
    for (int i = 0; i < N; i++) {
        finite &= isfinite(out[i]);
        pk = fabsf(out[i]) > pk ? fabsf(out[i]) : pk;
    }
    CHECK(finite);
    CHECK(pk < 3.5f);
}

// Вой: тихий синус заводит свист на гармонике ноты (тон), и свист едет за нотой.
TEST(test_drive_howl_follows_note)
{
    setup(80, 64, 127);
    float h = d.harm;
    CHECK(h > 2.0f && h < 6.0f);
    run_sine(200.0, 0.05f, N);
    double at1 = peak_near(200.0 * h);
    run_sine(300.0, 0.05f, N);
    double at1_after = peak_near(200.0 * h);
    double at2 = peak_near(300.0 * h);
    CHECK(at1 > 0.1);
    CHECK(at2 > 0.1);
    CHECK(at1_after < 0.3 * at2);

    setup(80, 64, 0); // без воя на той же гармонике почти пусто
    run_sine(200.0, 0.05f, N);
    CHECK(peak_near(200.0 * h) < 0.3 * at1);
}

// Слой на половинной частоте: коэффициенты как у перегруза, заведённого на 24 кГц, состояние (история фильтров,
// ручки) не обнуляется - переход без щелчка. Вой на той же гармонике ноты.
TEST(test_drive_set_rate_keeps_state)
{
    setup(100, 80, 60);
    run_sine(200.0, 0.3f, 4800);
    acid_drive_t fresh;
    acid_drive_init(&fresh, SR / 2);
    acid_drive_set(&fresh, 100, 80, 60);
    acid_drive_pitch(&fresh, 200.0f);
    float ic1 = d.xover.ic1, fb = d.fb, env = d.env;
    acid_drive_set_rate(&d, SR / 2);
    acid_drive_pitch(&d, 200.0f);
    CHECK(d.sr == SR / 2);
    CHECK(fabsf(d.xover.g - fresh.xover.g) < 1e-7f);
    CHECK(fabsf(d.post_hp.a3 - fresh.post_hp.a3) < 1e-7f);
    CHECK(fabsf(d.env_rel - fresh.env_rel) < 1e-7f);
    CHECK(fabsf(d.bp.g - fresh.bp.g) < 1e-7f);
    CHECK(d.drive == 100 && d.tone == 80 && d.howl == 60);
    CHECK(d.xover.ic1 == ic1 && d.fb == fb && d.env == env);
    CHECK(ic1 != 0.0f);
}

// Нота кончилась - вой затихает за ~0.3 с, петля не свистит сама по себе.
TEST(test_drive_howl_dies_after_note)
{
    setup(127, 64, 127);
    run_sine(200.0, 0.3f, N / 2);
    for (int i = 0; i < N; i++) {
        out[i] = acid_drive_run(&d, 0.0f);
    }
    CHECK(rms(out + 3 * N / 4, N / 4) < 1e-4);
}

// После 0.5 с точных нулей на входе перегруз засыпает: выход ровно 0, состояние как у свежего (следующая нота
// бит в бит как у нового перегруза), хвост к этому времени ниже -80 дБ.
TEST(test_drive_sleeps_after_silence)
{
    setup(127, 64, 127);
    run_sine(200.0, 0.3f, N / 2);
    float tail = 0.0f;
    for (int i = 0; i < ACID_DRIVE_SLEEP; i++) {
        float y = acid_drive_run(&d, 0.0f);
        tail = i > ACID_DRIVE_SLEEP - 480 && fabsf(y) > tail ? fabsf(y) : tail;
    }
    CHECK(tail < 1e-4f);
    int zeros = 1;
    for (int i = 0; i < 4800; i++) {
        zeros &= acid_drive_run(&d, 0.0f) == 0.0f;
    }
    CHECK(zeros);

    static acid_drive_t fresh;
    acid_drive_init(&fresh, SR);
    acid_drive_set(&fresh, 127, 64, 127);
    acid_drive_pitch(&fresh, 300.0f);
    acid_drive_pitch(&d, 300.0f);
    int same = 1;
    for (int i = 0; i < 4800; i++) {
        float x = 0.4f * (float)sin(2.0 * PI_D * 300.0 * i / SR);
        same &= acid_drive_run(&d, x) == acid_drive_run(&fresh, x);
    }
    CHECK(same);
}

// 2x оверсемплинг: гармоники 7 кГц выше Найквиста почти не заворачиваются (35 кГц в 13 кГц, 49 кГц в 1 кГц).
// Без него на 13 кГц ~0.2 от основного, с ним ~0.03.
TEST(test_drive_low_alias)
{
    setup(127, 0, 0);
    run_sine(7000.0, 0.5f, N);
    const float *t = out + N / 2;
    double a1 = amp_at(t, N / 2, 7000.0);
    CHECK(a1 > 0.1);
    CHECK(amp_at(t, N / 2, 13000.0) < 0.05 * a1);
    CHECK(amp_at(t, N / 2, 1000.0) < 0.05 * a1);
}

// Побитовая сверка кускового перегруза с поштучным: выход (включая знак нуля) и всё состояние.
static void check_run_n(const char *name, const acid_drive_t *start, const float *in, int n, int chunk)
{
    acid_drive_t a = *start, b = *start;
    for (int i = 0; i < n; i++) {
        ref_buf[i] = acid_drive_run(&a, in[i]);
    }
    for (int off = 0; off < n; off += chunk) {
        int m = n - off < chunk ? n - off : chunk;
        memcpy(vec_buf + off, in + off, (size_t)m * sizeof vec_buf[0]);
        acid_drive_run_n(&b, vec_buf + off, m);
    }
    int diff = -1;
    for (int i = 0; i < n; i++) {
        if (memcmp(&ref_buf[i], &vec_buf[i], sizeof ref_buf[i]) != 0) {
            diff = i;
            break;
        }
    }
    int state_diff = memcmp(&a, &b, sizeof a) != 0;
    if (diff >= 0) {
        printf("  diff %s chunk %d at sample %d\n", name, chunk, diff);
    }
    if (state_diff) {
        printf("  state diff %s chunk %d\n", name, chunk);
    }
    CHECK(diff < 0);
    CHECK(!state_diff);
}

static void fill_sine(int start, int end, double f, float a)
{
    for (int i = start; i < end; i++) {
        in_buf[i] = a * (float)sin(2.0 * PI_D * f * i / SR);
    }
}

// Кусковой перегруз обязан быть бит в бит как n вызовов acid_drive_run во всех режимах.
TEST(test_drive_run_n_bit_exact)
{
    static acid_drive_t d0;
    const int chunks[5] = {1, 7, 16, 32, 64};

    // Сон без перегруза, отрицательный ноль на входе и пробуждение посреди куска.
    acid_drive_init(&d0, SR);
    int n = 3000;
    for (int i = 0; i < n; i++) {
        in_buf[i] = (i < 50) ? -0.0f : 0.0f;
    }
    fill_sine(101, n, 220.0, 0.6f);
    for (int k = 0; k < 5; k++) {
        check_run_n("off wake", &d0, in_buf, n, chunks[k]);
    }

    // Спящий перегруз включается: тишина, потом звук с пробуждением посреди куска.
    acid_drive_init(&d0, SR);
    acid_drive_set(&d0, 100, 64, 40);
    for (int i = 0; i < n; i++) {
        in_buf[i] = 0.0f;
    }
    fill_sine(101, n, 220.0, 0.6f);
    for (int k = 0; k < 5; k++) {
        check_run_n("sleep wake", &d0, in_buf, n, chunks[k]);
    }

    // Активный перегруз на разных размерах куска, с отрицательным нулём во входе.
    acid_drive_init(&d0, SR);
    acid_drive_set(&d0, 90, 64, 30);
    acid_drive_pitch(&d0, 220.0f);
    for (int i = 0; i < 1200; i++) {
        (void)acid_drive_run(&d0, 0.5f * (float)sin(2.0 * PI_D * 220.0 * i / SR));
    }
    n = 4096;
    fill_sine(0, n, 330.0, 0.45f);
    in_buf[123] = -0.0f;
    for (int k = 0; k < 5; k++) {
        check_run_n("active", &d0, in_buf, n, chunks[k]);
    }

    // Включение: плавный вход wet от 0 до 1 посреди кусков.
    acid_drive_init(&d0, SR);
    acid_drive_set(&d0, 110, 70, 50);
    n = 2000;
    fill_sine(0, n, 200.0, 0.4f);
    for (int k = 0; k < 5; k++) {
        check_run_n("ramp up", &d0, in_buf, n, chunks[k]);
    }

    // Выключение: wet плавно уходит в 0 и перегруз засыпает посреди куска.
    acid_drive_init(&d0, SR);
    acid_drive_set(&d0, 100, 64, 40);
    for (int i = 0; i < 600; i++) {
        (void)acid_drive_run(&d0, 0.4f * (float)sin(2.0 * PI_D * 250.0 * i / SR));
    }
    acid_drive_set(&d0, 0, 64, 40);
    n = 1500;
    fill_sine(0, n, 250.0, 0.35f);
    for (int k = 0; k < 5; k++) {
        check_run_n("ramp down", &d0, in_buf, n, chunks[k]);
    }

    // Сглаживание ручек drive/tone/howl при активном перегрузе.
    acid_drive_init(&d0, SR);
    acid_drive_set(&d0, 60, 40, 20);
    for (int i = 0; i < 800; i++) {
        (void)acid_drive_run(&d0, 0.4f * (float)sin(2.0 * PI_D * 200.0 * i / SR));
    }
    acid_drive_set(&d0, 100, 100, 80);
    acid_drive_pitch(&d0, 250.0f);
    n = 1000;
    fill_sine(0, n, 250.0, 0.3f);
    for (int k = 0; k < 5; k++) {
        check_run_n("param smooth", &d0, in_buf, n, chunks[k]);
    }

    // Вой howl=127 и переход в сон ровно на границе ACID_DRIVE_SLEEP посреди куска.
    acid_drive_init(&d0, SR);
    acid_drive_set(&d0, 127, 64, 127);
    acid_drive_pitch(&d0, 200.0f);
    int warm = 2004;
    fill_sine(0, warm, 200.0, 0.3f);
    n = warm + ACID_DRIVE_SLEEP + 1000;
    for (int i = warm; i < n; i++) {
        in_buf[i] = 0.0f;
    }
    for (int k = 0; k < 5; k++) {
        check_run_n("howl sleep", &d0, in_buf, n, chunks[k]);
    }
}

static float naive_cubic(float x)
{
    x = x > 1.5f ? 1.5f : (x < -1.5f ? -1.5f : x);
    return x - 0.14814815f * x * x * x;
}

// ADAA1 нелинейных ступеней: верхняя гармоника 7 кГц заворачивается слабее, чем у наивного клиппера 1x;
// на всём максимуме и резких входах нет NaN/Inf, а после точных нулей перегруз засыпает чисто.
TEST(test_drive_adaa1_alias_and_stability)
{
    static float naive[N];
    double ratio_knob[2];
    const int knobs[2] = {64, 127};
    for (int k = 0; k < 2; k++) {
        setup(knobs[k], 0, 0);
        run_sine(7000.0, 0.5f, N);
        const float *t = out + N / 2;
        double fun = amp_at(t, N / 2, 7000.0);
        double alias = amp_at(t, N / 2, 13000.0) + amp_at(t, N / 2, 1000.0);
        ratio_knob[k] = alias / fun;
        for (int i = 0; i < N; i++) {
            naive[i] = naive_cubic(10.0f * 0.5f * (float)sin(2.0 * PI_D * 7000.0 * i / SR));
        }
        double nf = amp_at(naive + N / 2, N / 2, 7000.0);
        double na = amp_at(naive + N / 2, N / 2, 13000.0) + amp_at(naive + N / 2, N / 2, 1000.0);
        double nratio = na / nf;
        printf("  drive %d: alias ratio %.4f, naive %.4f\n", knobs[k], ratio_knob[k], nratio);
        CHECK(fun > 0.03);
        CHECK(ratio_knob[k] < nratio);
        CHECK(ratio_knob[k] < 0.05);
    }
    // Ступени на пределе и резкий скачок: без NaN/Inf, выход ограничен.
    setup(127, 127, 127);
    int finite = 1;
    for (int i = 0; i < 4000; i++) {
        float x = (i % 97 == 0) ? 4.0f : -0.35f * (float)sin(2.0 * PI_D * 900.0 * i / SR);
        float y = acid_drive_run(&d, x);
        finite &= isfinite(y) != 0;
    }
    CHECK(finite);
    // Точные нули: перегруз засыпает и не выдаёт ненулевых хвостов.
    for (int i = 0; i < ACID_DRIVE_SLEEP + 64; i++) {
        float y = acid_drive_run(&d, 0.0f);
        finite &= isfinite(y) != 0;
    }
    int zero = 1;
    for (int i = 0; i < 256; i++) {
        zero &= acid_drive_run(&d, 0.0f) == 0.0f;
    }
    CHECK(finite);
    CHECK(zero);
}

int main(void)
{
    RUN(test_drive_zero_is_off);
    RUN(test_drive_keeps_sub);
    RUN(test_drive_more_knob_more_harmonics);
    RUN(test_drive_level_stays_close);
    RUN(test_drive_bounded);
    RUN(test_drive_howl_follows_note);
    RUN(test_drive_howl_dies_after_note);
    RUN(test_drive_set_rate_keeps_state);
    RUN(test_drive_low_alias);
    RUN(test_drive_sleeps_after_silence);
    RUN(test_drive_run_n_bit_exact);
    RUN(test_drive_adaa1_alias_and_stability);
    TEST_MAIN_END();
}
