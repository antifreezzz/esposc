#include "acid.h"
#include "acid_link.h"
#include "acid_voice.h"
#include "pl_preset.h"
#include "pl_view.h"
#include "pl_pick.h"
#include "test.h"
#include <string.h>

static acid_synth_t s;
static float buf[32];

static void render(int chunks)
{
    while (chunks--) {
        acid_synth_flush_switches(&s);
        acid_synth_render_voice(&s, 0, buf, 32);
    }
}

static void note(int on)
{
    acid_midi_event_t e = {.type = on ? ACID_MIDI_NOTE_ON : ACID_MIDI_NOTE_OFF, .ch=4, .d1=45, .d2=110};
    acid_synth_midi(&s, &e);
}

TEST(shape_link_pitch_blob)
{
    static acid_link_t link;
    acid_link_ev_t ev;
    acid_link_init(&link);
    acid_synth_init(&s, 48000);
    acid_synth_notes_off(&s);
    CHECK(acid_link_panel_set(&link, &s, PL_SHAPE1, SH_OCT, 65, &ev));
    CHECK(ev.page == PL_SHAPE1 && ev.value == 65);
    CHECK(acid_link_panel_set(&link, &s, PL_SHAPE1, SH_FINE, 76, &ev));
    note(1);
    render(3);
    CHECK_NEAR(s.voice[0].ctl_hz, 220 * exp2(12./1200), .02);
    s.tonal.held_mode = 0;
    acid_synth_set_knob(&s, PL_SHAPE1, SH_OCT, 63);
    render(2);
    CHECK_NEAR(s.voice[0].ctl_hz, 55 * exp2(12./1200), .02);
    acid_synth_set_knob(&s, PL_SHAPE1, SH_FILTER, SH_DIODE);
    acid_synth_set_knob(&s, PL_SHAPE1, SH_FILTER, 127);
    CHECK(acid_synth_knob(&s, PL_SHAPE1, SH_FILTER) == SH_DIODE);
    static uint8_t blob[ACID_SYNTH_BLOB];
    acid_synth_export(&s, blob, sizeof blob);
    acid_synth_init(&s, 48000);
    CHECK(acid_synth_import(&s, blob, sizeof blob));
    CHECK(acid_synth_knob(&s, PL_SHAPE1, SH_OCT) == 63);
    CHECK(acid_synth_knob(&s, PL_SHAPE1, SH_FILTER) == SH_DIODE);
    blob[3] = 13;
    CHECK(acid_synth_import(&s, blob, ACID_SYNTH_BLOB_V13));
    CHECK(acid_synth_knob(&s, PL_SHAPE1, SH_OCT) == 64);
    CHECK(acid_synth_knob(&s, PL_SHAPE1, SH_FILTER) == SH_NATIVE);
}

TEST(shape_filters)
{
    const int types[] = {0, 11, 25, 26, 27, 28};
    for (unsigned t=0; t<sizeof types/sizeof types[0]; t++) {
        acid_synth_init(&s, 48000);
        acid_synth_notes_off(&s);
        acid_synth_set_knob(&s, 6, 1, types[t]);
        render(24);
        for (int mode=SH_NATIVE; mode<SH_MODES; mode++) {
            acid_synth_set_knob(&s, PL_SHAPE1, SH_FILTER, mode);
            note(1);
            float peak=0;
            for (int i=0; i<128; i++) {
                render(1);
                for (int j=0; j<32; j++) {
                    if (!isfinite(buf[j])) { CHECK(0); return; }
                    if (i>12) peak=fmaxf(peak,fabsf(buf[j]));
                }
            }
            CHECK(s.voice[0].shape.mode == mode);
            CHECK(peak > 1e-6f && peak < 6);
            note(0);
            render(40);
        }
    }
}

static pl_model_t m;
static pl_proj_blob_t project;

static void legacy(void *p, size_t offset, int version)
{
    uint8_t *b = p;
    b[3] = (uint8_t)version;
    uint32_t crc = pl_crc32(b, offset);
    memcpy(b + offset, &crc, sizeof crc);
}

TEST(panel_roundtrip)
{
    pl_proj_init_model(&m);
    m.have = 1;
    pl_cell_t cell;
    int tp, te;
    CHECK(pl_pick_view(&m, PL_SHAPE1, SH_FILTER, &tp, &te) == PL_PICK_GRID);
    CHECK(pl_pick_count(tp, te, m.shape[0]) == SH_MODES);
    CHECK(pl_pick_value(tp, te, m.shape[0], SH_DIODE) == SH_DIODE);
    CHECK(pl_pick_count(PL_SHAPE1, SH_OCT, m.shape[0]) == 7);
    CHECK(pl_model_local_set(&m, PL_SHAPE1, SH_FILTER, SH_DIODE));
    CHECK(!pl_model_local_set(&m, PL_SHAPE1, SH_OCT, 1));
    CHECK(pl_model_local_set(&m, PL_SHAPE1, SH_OCT, 63));
    pl_view_cell(&m, PL_SHAPE1, SH_FILTER, &cell);
    CHECK(cell.text && !strcmp(cell.text, "DIODE"));
    m.raw[6][1] = 0;
    m.raw[6][2] = 51;
    pl_view_cell(&m, PL_SHAPE1, SH_CUT, &cell);
    CHECK(cell.v == 51);
    uint8_t frame[PL_FRAME_MAX], type = 0;
    size_t n = pl_encode(PL_SHAPE_STATE, m.shape, sizeof m.shape, frame);
    CHECK(n == sizeof m.shape + 4);
    m.shape[0][SH_FILTER] = SH_NATIVE;
    pl_rx_t rx;
    pl_rx_init(&rx);
    const uint8_t *payload;
    size_t len;
    for (size_t i = 0; i < n; i++)
        if (pl_rx_feed(&rx, frame[i], &type, &payload, &len)) pl_model_apply(&m, type, payload, len, 10);
    CHECK(m.shape[0][SH_FILTER] == SH_DIODE);
    pl_patch_t patch;
    CHECK(pl_patch_capture(&patch, &m, 0));
    CHECK(pl_patch_apply_model(&m, &patch, 1));
    CHECK(m.shape[1][SH_FILTER] == SH_DIODE);
    legacy(&patch, offsetof(pl_patch_t, shape), 2);
    patch.sound[4] ^= 1;
    CHECK(!pl_patch_unpack(&patch));
    patch.sound[4] ^= 1;
    CHECK(pl_patch_unpack(&patch));
    CHECK(patch.shape[SH_FILTER] == SH_NATIVE && patch.shape[SH_OCT] == 64);
    CHECK(pl_proj_capture(&project, &m));
    CHECK(pl_proj_apply_model(&m, &project));
    CHECK(m.shape[0][SH_OCT] == 63 && m.shape[1][SH_FILTER] == SH_DIODE);
    legacy(&project, offsetof(pl_proj_blob_t, shape), 5);
    project.raw[6][2] ^= 1;
    CHECK(!pl_proj_unpack(&project));
    project.raw[6][2] ^= 1;
    CHECK(pl_proj_unpack(&project));
    CHECK(project.shape[0][SH_OCT] == 64 && project.shape[1][SH_FILTER] == SH_NATIVE);
    CHECK(project.raw[6][2] == 51);
}

TEST(poly_size)
{
    acid_synth_init(&s, 48000);
    acid_synth_notes_off(&s);
    int v2 = s.voice[1].sel_type;
    CHECK(!acid_link_poly_size(&s, 0, 4));
    CHECK(acid_link_poly_size(&s, 0, 3));
    CHECK(s.route[2].mode == ACID_ROUTE_POLY && s.route[3].mode == ACID_ROUTE_POLY);
    acid_synth_set_knob(&s, PL_SHAPE1, SH_FILTER, SH_FAT);
    for (int i = 0; i < 32; i++) {
        acid_synth_flush_switches(&s);
        for (int k = 0; k < 4; k++) acid_synth_render_voice(&s, k, buf, 32);
    }
    CHECK(s.voice[2].shape.mode == SH_FAT && s.voice[3].shape.mode == SH_FAT);
    for (int i = 0; i < 3; i++) {
        acid_midi_event_t e = {.type = ACID_MIDI_NOTE_ON, .ch=4, .d1=45+3*i, .d2=100};
        acid_synth_midi(&s, &e);
    }
    CHECK(s.voice[0].nheld && s.voice[2].nheld && s.voice[3].nheld);
    CHECK(acid_link_poly_size(&s, 0, 1));
    CHECK(s.voice[2].sel_type == ACID_TYPE_OFF && s.voice[3].sel_type == ACID_TYPE_OFF);
    CHECK(s.voice[0].sel_type == 0 && s.voice[1].sel_type == v2);
    acid_synth_set_route(&s, 2, ACID_ROUTE_DUO, 0);
    CHECK(!acid_link_poly_size(&s, 0, 2));
    CHECK(!acid_link_poly_size(&s, 7, 2));
}

TEST(filter_handoff)
{
    acid_synth_init(&s, 48000);
    acid_synth_notes_off(&s);
    note(1);
    render(50);
    for (int i = 1; i <= SH_MODES; i++) {
        acid_synth_set_knob(&s, PL_SHAPE1, SH_FILTER, i % SH_MODES);
        int chunks = 0;
        while (s.voice[0].shape.mode != i % SH_MODES && chunks++ < 10) render(1);
        CHECK(chunks >= 2 && chunks < 10);
        CHECK_NEAR(buf[31], 0, 0.00001);
        render(1);
        CHECK(fabsf(buf[0]) < 0.05f);
        render(20);
        CHECK(s.voice[0].shape.wet == 1);
    }
}

// Малая амплитуда, без резонанса. Лестница даёт по одному полюсу
// на ступень, FAT меняет компенсацию баса при поднятом резонансе.
static float response(int mode, float hz, float res)
{
    acid_shape_t f;
    acid_shape_init(&f);
    f.mode = mode;
    acid_shape_prepare(&f, 750, res, 48000, 8, 16);
    double energy = 0;
    for (int i = 0; i < 8192; i++) {
        float x = 0.001f * sinf(i * (6.283185307f / 48000) * hz);
        float y = acid_shape_tick(&f, x);
        if (i >= 4096) energy += y * y;
    }
    return sqrt(energy / 2048) * 1000;
}

TEST(four_poles)
{
    CHECK_NEAR(response(SH_LADDER, 750, 0), 0.25, 0.002);
    CHECK_NEAR(response(SH_LP24, 750, 0), 0.5, 0.002);
    CHECK(response(SH_FAT, 46.875f, 0.85f) > 1.25f * response(SH_LADDER, 46.875f, 0.85f));
    for (int mode = SH_LP24; mode <= SH_DIODE; mode++) {
        float rolloff = 20 * log10f(response(mode, 3000, 0) / response(mode, 6000, 0));
        CHECK(rolloff > 21 && rolloff < 27);
    }
}

TEST(filter_sweep)
{
    for (int sr = 24000; sr <= 48000; sr *= 2) {
        for (int mode = SH_LP; mode < SH_MODES; mode++) {
            acid_shape_t f;
            acid_shape_init(&f);
            f.mode = mode;
            for (int block = 0; block < 1200; block++) {
                f.raw[SH_SAT] = (block / 123) % 2 ? 127 : 0;
                acid_shape_prepare(&f, block % 100 < 50 ? 20 : 35000, 1.15f, sr, 8, 16);
                for (int j = 0; j < 16; j++) {
                    float y = acid_shape_tick(&f, sinf((block * 16 + j) * 0.13f));
                    if (!isfinite(y) || fabsf(y) > 16) { CHECK(0); return; }
                }
            }
        }
    }
}

int main(void)
{
    RUN(shape_link_pitch_blob);
    RUN(shape_filters);
    RUN(panel_roundtrip);
    RUN(poly_size);
    RUN(filter_handoff);
    RUN(filter_sweep);
    RUN(four_poles);
    TEST_MAIN_END();
}
