// 2D-вейвтейбл 4x4 (pl_wt): инициализация, билинейное заполнение от углов, спектр (ДПФ/ОДПФ), XY-петля, кадр PL_WT.
#include <math.h>
#include <string.h>

#include "pl_model.h"
#include "pl_preset.h"
#include "pl_proto.h"
#include "pl_view.h"
#include "pl_wave.h"
#include "pl_wt.h"
#include "test.h"

static uint8_t wt_[PL_WT_CELLS][PL_WT_POINTS];

TEST(test_wt_init_and_corners)
{
    pl_wt_init(wt_);
    uint8_t ref[PL_WT_POINTS];
    pl_wave_preset(ref, PL_WAVE_SIN);
    CHECK(memcmp(wt_[pl_wt_cell(0, 0)], ref, PL_WT_POINTS) == 0);
    pl_wave_preset(ref, PL_WAVE_TRI);
    CHECK(memcmp(wt_[pl_wt_cell(3, 0)], ref, PL_WT_POINTS) == 0);
    pl_wave_preset(ref, PL_WAVE_SAW);
    CHECK(memcmp(wt_[pl_wt_cell(0, 3)], ref, PL_WT_POINTS) == 0);
    pl_wave_preset(ref, PL_WAVE_SQR);
    CHECK(memcmp(wt_[pl_wt_cell(3, 3)], ref, PL_WT_POINTS) == 0);

    // Внутренняя ячейка (1,1) лежит строго между углами (не равна ни одному углу).
    CHECK(memcmp(wt_[pl_wt_cell(1, 1)], wt_[pl_wt_cell(0, 0)], PL_WT_POINTS) != 0);
    CHECK(memcmp(wt_[pl_wt_cell(1, 1)], wt_[pl_wt_cell(3, 3)], PL_WT_POINTS) != 0);
}

TEST(test_wt_fill_corners_bilinear)
{
    memset(wt_, 128, sizeof wt_);
    memset(wt_[pl_wt_cell(0, 0)], 0, PL_WT_POINTS);
    memset(wt_[pl_wt_cell(3, 0)], 90, PL_WT_POINTS);
    memset(wt_[pl_wt_cell(0, 3)], 180, PL_WT_POINTS);
    memset(wt_[pl_wt_cell(3, 3)], 240, PL_WT_POINTS);

    pl_wt_fill_corners(wt_);

    // Углы сохранились, промежуточные точки точны по билинейной формуле.
    CHECK(wt_[pl_wt_cell(0, 0)][0] == 0);
    CHECK(wt_[pl_wt_cell(1, 0)][0] == 30);
    CHECK(wt_[pl_wt_cell(2, 0)][0] == 60);
    CHECK(wt_[pl_wt_cell(3, 0)][0] == 90);
    CHECK(wt_[pl_wt_cell(0, 1)][0] == 60);
    CHECK(wt_[pl_wt_cell(0, 2)][0] == 120);
    CHECK(wt_[pl_wt_cell(0, 3)][0] == 180);
    // (1, 1): 4/9*0 + 2/9*90 + 2/9*180 + 1/9*240 = 0 + 20 + 40 + 26.67 = 87.
    CHECK(wt_[pl_wt_cell(1, 1)][0] >= 86 && wt_[pl_wt_cell(1, 1)][0] <= 88);
}

TEST(test_wt_spec_roundtrip)
{
    uint8_t pt[PL_WT_POINTS];
    uint8_t harms[PL_WT_HARMS];
    pl_wave_preset(pt, PL_WAVE_SIN);
    pl_wt_to_spec(pt, harms);
    // У синуса 1-я гармоника максимальна, остальные почти ноль.
    CHECK(harms[0] >= 245);
    for (int k = 1; k < PL_WT_HARMS; k++) {
        CHECK(harms[k] <= 6);
    }

    // Синтез из спектра: 1-я + 3-я гармоника -> обратный анализ находит обе.
    memset(harms, 0, sizeof harms);
    harms[0] = 255;
    harms[2] = 128;
    pl_wt_from_spec(harms, pt);
    uint8_t back[PL_WT_HARMS];
    pl_wt_to_spec(pt, back);
    CHECK(back[0] >= 245);
    CHECK(back[2] >= 115 && back[2] <= 140);
    CHECK(back[1] <= 8 && back[3] <= 8);

    // Нулевой спектр даёт ровный ноль (128).
    memset(harms, 0, sizeof harms);
    pl_wt_from_spec(harms, pt);
    for (int i = 0; i < PL_WT_POINTS; i++) {
        CHECK(pt[i] == 128);
    }
}

TEST(test_wt_from_xy_circle_and_fig8)
{
    int16_t xs[64], ys[64];
    for (int i = 0; i < 64; i++) {
        float a = 2.0f * (float)M_PI * (float)i / 64.0f;
        xs[i] = (int16_t)lrintf(100.0f * cosf(a));
        ys[i] = (int16_t)lrintf(100.0f * sinf(a));
    }
    uint8_t pt0[PL_WT_POINTS], pt90[PL_WT_POINTS];
    pl_wt_from_xy(xs, ys, 64, 0.0f, pt0);
    pl_wt_from_xy(xs, ys, 64, (float)M_PI * 0.5f, pt90);

    // Круг даёт чистую первую гармонику, а поворот на 90 градусов сдвигает фазу.
    uint8_t h[PL_WT_HARMS];
    pl_wt_to_spec(pt0, h);
    CHECK(h[0] >= 240);
    CHECK(h[1] <= 12 && h[2] <= 12);
    CHECK(memcmp(pt0, pt90, PL_WT_POINTS) != 0);

    // Восьмёрка (sin(t), sin(2t)) под углом 90 градусов (ось Y) имеет доминирующую 2-ю гармонику.
    for (int i = 0; i < 64; i++) {
        float a = 2.0f * (float)M_PI * (float)i / 64.0f;
        xs[i] = (int16_t)lrintf(100.0f * sinf(a));
        ys[i] = (int16_t)lrintf(100.0f * sinf(2.0f * a));
    }
    pl_wt_from_xy(xs, ys, 64, (float)M_PI * 0.5f, pt90);
    pl_wt_to_spec(pt90, h);
    CHECK(h[1] >= 200);

    // Меньше 2 точек -> тишина (128).
    pl_wt_from_xy(xs, ys, 1, 0.0f, pt0);
    for (int i = 0; i < PL_WT_POINTS; i++) {
        CHECK(pt0[i] == 128);
    }
}

TEST(test_wt_proto_frame)
{
    CHECK(sizeof(pl_wt_frame_t) == 1 + PL_WT_POINTS);
    pl_wt_frame_t f = {.cell = 7};
    for (int i = 0; i < PL_WT_POINTS; i++) {
        f.pt[i] = (uint8_t)(i * 2);
    }
    uint8_t wire[PL_FRAME_MAX];
    size_t n = pl_encode(PL_WT, &f, sizeof f, wire);
    CHECK(n == sizeof f + 4);

    pl_rx_t rx;
    pl_rx_init(&rx);
    uint8_t type = 0;
    const uint8_t *pl = NULL;
    size_t len = 0;
    int got = 0;
    for (size_t i = 0; i < n; i++) {
        if (pl_rx_feed(&rx, wire[i], &type, &pl, &len)) {
            got++;
        }
    }
    CHECK(got == 1 && type == PL_WT && len == sizeof(pl_wt_frame_t));
    CHECK(memcmp(pl, &f, sizeof f) == 0);
}

static pl_model_t m_, m2_;
static pl_proj_blob_t proj_;
static int sync_wt_count_;

static void sync_emit_(uint8_t type, const void *payload, size_t len, void *ctx)
{
    (void)ctx;
    if (type == PL_WT && len == sizeof(pl_wt_frame_t)) {
        sync_wt_count_++;
        pl_model_apply(&m2_, type, payload, len, 100);
    }
}

TEST(test_wt_model_view_and_preset)
{
    pl_model_init(&m_);
    m_.have = 1;
    // Кнопка DRAW появляется только когда у V1..V4 выбран тип DRAW.
    CHECK(!pl_view_draw(&m_, PL_PAGE_SYNTH1));
    m_.raw[PL_PAGE_SYNTH1][1] = PL_TYPE_DRAW;
    CHECK(pl_view_draw(&m_, PL_PAGE_SYNTH1));
    m_.raw[PL_PAGE_LAYER1][1] = PL_TYPE_DRAW;
    CHECK(pl_view_draw(&m_, PL_PAGE_LAYER1));
    CHECK(!pl_view_draw(&m_, PL_PAGE_PETRI));

    // Локальная правка и приём PL_WT.
    uint8_t pt[PL_WT_POINTS];
    for (int i = 0; i < PL_WT_POINTS; i++) {
        pt[i] = (uint8_t)(255 - i);
    }
    uint32_t rev0 = m_.wt_rev;
    CHECK(pl_model_wt_set(&m_, 9, pt));
    CHECK(m_.wt_rev == rev0 + 1 && memcmp(m_.wt[9], pt, PL_WT_POINTS) == 0);
    CHECK(!pl_model_wt_set(&m_, PL_WT_CELLS, pt));

    // Проект PJ1 v4 сохраняет 2D-вейвтейбл и рассылает 16 кадров PL_WT при синхронизации.
    CHECK(pl_proj_capture(&proj_, &m_));
    CHECK(pl_proj_valid(&proj_));
    pl_model_init(&m2_);
    CHECK(pl_proj_apply_model(&m2_, &proj_));
    CHECK(memcmp(m2_.wt[9], pt, PL_WT_POINTS) == 0);

    pl_model_init(&m2_);
    m2_.have = 1;
    pl_proj_sync_t sync;
    pl_proj_sync_start(&sync, &proj_);
    sync_wt_count_ = 0;
    while (pl_proj_sync_active(&sync)) {
        pl_proj_sync_step(&sync, sync_emit_, NULL);
    }
    CHECK(sync_wt_count_ == PL_WT_CELLS);
    CHECK(memcmp(m2_.wt[9], pt, PL_WT_POINTS) == 0);
}

int main(void)
{
    RUN(test_wt_init_and_corners);
    RUN(test_wt_fill_corners_bilinear);
    RUN(test_wt_spec_roundtrip);
    RUN(test_wt_from_xy_circle_and_fig8);
    RUN(test_wt_proto_frame);
    RUN(test_wt_model_view_and_preset);
    TEST_MAIN_END();
}
