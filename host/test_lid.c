#include "test.h"
#include <string.h>
#include "acid_lid.h"

static acid_lid_t l;
static acid_synth_t s;
static acid_link_t link;
static acid_seq_t seq;
static acid_dseq_t drums;
static acid_scene_t scenes;
static acid_custom_t custom;
static acid_mod_t mod;
static void init(void)
{
    acid_synth_init(&s, 48000);
    acid_seq_init(&seq);
    acid_dseq_init(&drums);
    acid_synth_use_seq(&s, &seq);
    acid_synth_use_dseq(&s, &drums);
    acid_custom_init(&custom);
    acid_mod_init(&mod, 32.0f / 48000);
    acid_link_init(&link);
    acid_link_use_custom(&link, &custom);
    acid_link_use_mod(&link, &mod);
    acid_scene_init(&scenes);
    acid_lid_init(&l, &s, &link, &seq, &drums, &scenes);
}
static void event(int kind, int id, int value)
{
    acid_lid_input(&l, kind, id, value, 100);
}
TEST(config)
{
    init();
    CHECK(pl_lid_valid(&l.cfg));
    CHECK(sizeof(pl_lid_part_t) <= PL_PAYLOAD_MAX);
    pl_lid_sync_t sync = {0};
    for (int i = 0; i < LC_PARTS; i++) {
        pl_lid_part_t p;
        pl_lid_pack(&p, &l.cfg, 1, i);
        CHECK(pl_lid_accept(&sync, &p) == (i == LC_PARTS - 1));
    }
    CHECK(!memcmp(&sync.next, &l.cfg, sizeof l.cfg));
    l.cfg.key[0][0].action.kind = 250;
    CHECK(!pl_lid_valid(&l.cfg));
}
TEST(gestures)
{
    init();
    event(1, 10, 1);
    CHECK(!s.lid_mute);
    event(1, 10, 0);
    CHECK(s.lid_mute == 1 << 4);
    int was = acid_synth_knob(&s, 0, 5);
    event(1, 10, 1);
    event(3, 1, -1);
    event(1, 10, 0);
    CHECK(acid_synth_knob(&s, 0, 5) == was - 1);
    CHECK(s.lid_mute == 1 << 4);
    event(2, 3, 1);
    event(3, 3, 1);
    event(2, 3, 0);
    CHECK(seq.bpm == 121 && !seq.t[0].run);
    event(2, 3, 1);
    event(1, 11, 1);
    event(2, 3, 0);
    CHECK(acid_synth_knob(&s, 8, 9) == 3 && !seq.t[0].run);
    event(1, 11, 0);
    CHECK(acid_synth_knob(&s, 8, 9) == 0);
}
TEST(release)
{
    init();
    acid_lid_cmd(&l, &(pl_lid_cmd_t){.op = LC_SELECT, .arg = 5}, 100);
    event(1, 10, 1);
    CHECK(s.lid_held[0][1] == (1u << 16));
    event(2, 1, 1);
    event(2, 1, 0);
    acid_lid_cmd(&l, &(pl_lid_cmd_t){.op = LC_SELECT, .arg = 0}, 100);
    event(1, 10, 0);
    CHECK(s.lid_held[0][1] == 0);
    acid_lid_cmd(&l, &(pl_lid_cmd_t){.op = LC_SELECT, .arg = 6}, 100);
    event(1, 1, 1);
    event(1, 3, 1);
    CHECK(acid_synth_knob(&s, 0, 11) == 103);
    event(1, 3, 0);
    CHECK(acid_synth_knob(&s, 0, 11) == 25);
    acid_lid_sync(&l, 0, 0);
    CHECK(acid_synth_knob(&s, 0, 11) == 64);
}
static void select_page(int n)
{
    acid_lid_cmd(&l, &(pl_lid_cmd_t){.op = LC_SELECT, .arg = n}, 100);
}
static void tap_key(int k)
{
    event(1, k, 1);
    event(1, k, 0);
}
TEST(transport_and_capture)
{
    init();
    event(2, 3, 1);
    acid_lid_input(&l, 2, 3, 0, 500);
    CHECK(!seq.t[0].run);
    event(2, 3, 1);
    acid_lid_sync(&l, 0, 0);
    event(2, 3, 0);
    CHECK(!seq.t[0].run);
    l.ext = 1;
    event(2, 3, 1);
    event(3, 3, 4);
    event(2, 3, 0);
    CHECK(seq.bpm == 120 && l.state.error == LC_EXT);
    acid_lid_cmd(&l, &(pl_lid_cmd_t){.op = LC_CAPTURE, .arg = 1}, 200);
    tap_key(10);
    CHECK(!l.mute && l.state.input == 10);
    event(3, 1, 1);
    CHECK(l.state.input == 13 && acid_synth_knob(&s, 0, 11) == 64);
    event(2, 3, 1);
    event(2, 3, 0);
    CHECK(!seq.t[0].run);
    acid_lid_tick(&l, 1400);
    CHECK(!l.state.capture);
    event(2, 3, 1);
    event(2, 3, 0);
    CHECK(seq.t[0].run && drums.run);
    event(2, 3, 1);
    event(2, 3, 0);
    CHECK(!seq.t[0].run && !drums.run);
}
TEST(sources)
{
    init();
    select_page(4);
    tap_key(10);
    CHECK(acid_synth_take_trig(&s) & ACID_TRIG_KICK);
    select_page(5);
    event(1, 10, 1);
    CHECK(s.voice[0].nheld && !s.voice[1].nheld);
    acid_synth_midi(&s, &(acid_midi_event_t){ACID_MIDI_NOTE_ON, 4, 48, 110});
    event(1, 10, 0);
    CHECK(s.voice[0].nheld);
    event(1, 10, 1);
    acid_synth_midi(&s, &(acid_midi_event_t){ACID_MIDI_NOTE_OFF, 4, 48, 0});
    CHECK(s.voice[0].nheld);
    acid_lid_sync(&l, 0, 0);
    CHECK(!s.voice[0].nheld);
    select_page(0);
    tap_key(10);
    select_page(4);
    tap_key(10);
    acid_synth_src_t src;
    acid_synth_render_drums(&s, &src, 32);
    for (int i = 0; i < 32; i++)
        CHECK(src.kick[i] == 0);
}
TEST(dynamic_knobs_and_lock)
{
    init();
    event(2, 2, 1);
    tap_key(8);
    event(2, 2, 0);
    CHECK(l.state.bank == 1 && l.state.page == 0);
    int base = acid_synth_knob(&s, 6, 2);
    acid_link_use_seq(&link, &seq);
    acid_link_seq_hold(&link, 0, 0, 1);
    event(3, 1, -1);
    acid_lid_input(&l, 3, 1, -1, 200);
    CHECK(acid_synth_knob(&s, 6, 2) == base);
    acid_seq_lock_t locks[4];
    CHECK(acid_seq_step_locks(&seq, 0, 0, 1, locks) == 1);
    CHECK(locks[0].val == base - 2 && locks[0].enc == 2);
    CHECK(link.lock_n == 1);
    acid_link_seq_hold(&link, -1, 0, 0);
    event(2, 1, 1);
    event(2, 1, 0);
    CHECK(l.state.turn[0].page == 7);
    l.cfg.banks.turn[1][0] = (pl_lid_target_t){LC_SCREEN, 1};
    acid_lid_cmd(&l, &(pl_lid_cmd_t){.op = LC_CONTEXT, .arg = 4, .screen = {{0, 11}}}, 100);
    CHECK(l.state.morph == 4);
    event(3, 1, 1);
    CHECK(acid_synth_knob(&s, 0, 11) == 65);
    CHECK(acid_synth_knob(&s, 6, 1) == 0);
}
TEST(temporary_macro)
{
    init();
    CHECK(acid_custom_edit(&custom, 0, 1, 0, 0, 11, 0, 127));
    CHECK(acid_custom_edit(&custom, 0, 1, 1, 0, 9, 92, 0));
    int pump = acid_synth_knob(&s, 0, 9);
    select_page(6);
    event(1, 7, 1);
    CHECK(acid_synth_knob(&s, 0, 11) == 127 && acid_synth_knob(&s, 0, 9) == 0);
    event(1, 1, 1);
    event(1, 7, 0);
    CHECK(acid_synth_knob(&s, 0, 11) == 25 && acid_synth_knob(&s, 0, 9) == pump);
    event(1, 1, 0);
    CHECK(acid_synth_knob(&s, 0, 11) == 64 && !l.temporary);
    event(1, 1, 1);
    acid_synth_set_knob(&s, 0, 11, 93);
    event(1, 1, 0);
    CHECK(acid_synth_knob(&s, 0, 11) == 93);
}
TEST(pattern_override)
{
    init();
    uint8_t cells[8] = {5};
    acid_seq_set_row(&seq, 0, 0, cells, 1);
    tap_key(5);
    acid_synth_seq_run(&s, 0, 1);
    CHECK(seq.t[0].cur_pat == 1);
    acid_seq_set_edit(&seq, 0, 0);
    acid_seq_rewind(&seq);
    CHECK(seq.t[0].cur_pat == 5);
    select_page(2);
    tap_key(9);
    tap_key(4);
    acid_synth_dseq_run(&s, 1);
    CHECK(drums.cur_pat == 3);
}
TEST(protocol)
{
    init();
    pl_lid_sync_t rx = {0};
    pl_lid_part_t part;
    pl_lid_pack(&part, &l.cfg, 4, 2);
    CHECK(!pl_lid_accept(&rx, &part) && rx.count == 0);
    pl_lid_pack(&part, &l.cfg, 4, 0);
    CHECK(!pl_lid_accept(&rx, &part) && rx.count == 1);
    CHECK(!pl_lid_accept(&rx, &part) && rx.count == 1);
    pl_lid_pack(&part, &l.cfg, 5, 0);
    CHECK(!pl_lid_accept(&rx, &part) && rx.count == 1 && rx.rev == 5);
    uint8_t frame[PL_FRAME_MAX], type = 0;
    const uint8_t *p = NULL;
    size_t n = 0;
    pl_rx_t parser;
    pl_rx_init(&parser);
    size_t len = pl_encode(PL_LID_PART, &part, sizeof part, frame);
    for (size_t i = 0; i < len; i++)
        CHECK(pl_rx_feed(&parser, frame[i], &type, &p, &n) == (i + 1 == len));
    CHECK(type == PL_LID_PART && n == sizeof part && !memcmp(&part, p, n));
    l.cfg.banks.click[0] = (pl_lid_action_t){LC_NOTE, 0, 0, 0, 0};
    CHECK(!pl_lid_valid(&l.cfg));
    pl_lid_init(&l.cfg);
    l.cfg.banks.turn[0][0] = (pl_lid_target_t){6, 1};
    CHECK(!pl_lid_valid(&l.cfg));
}

TEST(temporary_type_and_acceleration)
{
    init();
    l.cfg.key[0][0].action = (pl_lid_action_t){LC_HOLD, 6, 2, 0, 33};
    int v = acid_synth_user_knob(&s, 6, 2);
    event(1, 1, 1);
    CHECK(acid_synth_user_knob(&s, 6, 2) == 33);
    acid_synth_set_knob(&s, 6, 1, 1);
    int after = acid_synth_user_knob(&s, 6, 2);
    event(1, 1, 0);
    CHECK(acid_synth_user_knob(&s, 6, 2) == after);
    CHECK(s.voice[0].knob[0][2] == v);
    event(3, 1, 1);
    acid_lid_input(&l, 3, 1, 1, 110);
    CHECK(acid_synth_user_knob(&s, 0, 11) == 69);
    acid_lid_input(&l, 3, 1, -1, 115);
    CHECK(acid_synth_user_knob(&s, 0, 11) == 68);
}
TEST(hold_targets)
{
    init();
    pl_lid_config_t base = l.cfg;
    pl_lid_hold_apply(&l.cfg, &base, &pl_lid_hold_default);
    for (int k = 0; k < LC_KEYS; ++k) {
        event(1, k + 1, 1);
        for (int i = 0; i < LC_ENCS; ++i) {
            pl_lid_target_t t = pl_lid_hold_default.turn[k][i];
            CHECK(l.state.turn[i].page == t.page && l.state.turn[i].enc == t.enc);
            // Тембровые ручки зависят от включённого движка.
            if (k >= 4 && k < 8) continue;
            int before = acid_synth_user_knob(&s, t.page, t.enc);
            int delta = before ? -1 : 1;
            event(3, i + 1, delta);
            CHECK(!l.state.error && l.state.changed == i + 1);
            CHECK(acid_synth_user_knob(&s, t.page, t.enc) == before + delta);
        }
        event(1, k + 1, 0);
    }
    // Возврат обычной карты восстанавливает и действие самой клавиши.
    l.cfg = base;
    event(1, 10, 1);
    event(1, 10, 0);
    CHECK(l.mute == 1 << 4);
}

TEST(hold_map)
{
    init();
    pl_lid_config_t original = l.cfg, wire;
    pl_lid_hold_t h = pl_lid_hold_default;
    CHECK(pl_lid_hold_valid(&h));
    pl_lid_hold_apply(&wire, &original, &h);
    CHECK(pl_lid_valid(&wire));
    CHECK(!memcmp(&original, &l.cfg, sizeof original));
    for (int p = 0; p < LC_PAGES; ++p)
        for (int k = 0; k < LC_KEYS; ++k) {
            CHECK(wire.key[p][k].action.kind == LC_OFF);
            CHECK(!memcmp(wire.key[p][k].turn, h.turn[k], sizeof h.turn[k]));
        }
    pl_lid_sync_t rx = {0};
    for (int i = 0; i < LC_PARTS; i++) {
        pl_lid_part_t part;
        pl_lid_pack(&part, &wire, 2, i);
        CHECK(pl_lid_accept(&rx, &part) == (i == LC_PARTS - 1));
    }
    l.cfg = rx.next;
    acid_lid_cmd(&l, &(pl_lid_cmd_t){.op = LC_SELECT, .arg = 1}, 100);
    acid_lid_cmd(&l, &(pl_lid_cmd_t){.op = LC_PIN, .arg = 2}, 100);
    pl_lid_target_t base[3];
    memcpy(base, l.state.turn, sizeof base);
    event(1, 1, 1);
    CHECK(l.state.turn[0].page == PL_PAGE_BUS && l.state.turn[0].enc == 1);
    event(1, 1, 0);
    CHECK(!l.mute && !memcmp(base, l.state.turn, sizeof base));
    event(1, 1, 1);
    int pan = acid_synth_user_knob(&s, PL_PAGE_BUS, 2);
    event(3, 2, 1);
    event(1, 10, 1);
    CHECK(l.state.turn[1].page == 8 && l.state.turn[1].enc == 7);
    event(1, 10, 0);
    CHECK(l.state.turn[1].page == PL_PAGE_BUS && l.state.turn[1].enc == 2);
    acid_lid_sync(&l, 0, 0);
    CHECK(!l.mute && !memcmp(base, l.state.turn, sizeof base));
    CHECK(acid_synth_user_knob(&s, PL_PAGE_BUS, 2) == pan + 1);
    h.turn[1][1] = (pl_lid_target_t){0};
    CHECK(pl_lid_hold_valid(&h));
    pl_lid_hold_apply(&l.cfg, &original, &h);
    event(1, 1, 1);
    event(1, 2, 1);
    CHECK(l.state.turn[0].enc == 4 && l.state.turn[1].enc == 2);
    event(1, 1, 0);
    CHECK(l.state.turn[0].enc == 4 && !memcmp(&l.state.turn[1], &base[1], sizeof base[1]));
    event(1, 2, 0);
    h.turn[1][1] = (pl_lid_target_t){255, 88};
    CHECK(!pl_lid_hold_valid(&h));
}

TEST(encoder_feedback)
{
    pl_lid_state_t st = {.input = 13, .changed = 1};
    CHECK(pl_lid_feedback(&st, 1, 0) == LC_READOUT);
    CHECK(pl_lid_feedback(&st, 0, 0) == LC_QUIET);
    st.buttons = 1;
    CHECK(pl_lid_feedback(&st, 1, 200) == LC_READOUT);
    st.changed = 0;
    CHECK(pl_lid_feedback(&st, 1, 200) == LC_PREVIEW);
    st.buttons = 0;
    st.error = LC_UNAVAILABLE;
    CHECK(pl_lid_feedback(&st, 1, 0) == LC_READOUT);
    st.input = 1;
    CHECK(pl_lid_feedback(&st, 1, 0) == LC_HINT);
    st.keys = 1;
    CHECK(pl_lid_feedback(&st, 0, 0) == LC_HINT);
    st.capture = 1;
    CHECK(pl_lid_feedback(&st, 1, 0) == LC_QUIET);
}

int main(void)
{
    RUN(encoder_feedback);
    RUN(hold_map);
    RUN(hold_targets);
    RUN(config);
    RUN(gestures);
    RUN(release);
    RUN(protocol);
    RUN(transport_and_capture);
    RUN(sources);
    RUN(dynamic_knobs_and_lock);
    RUN(temporary_macro);
    RUN(pattern_override);
    RUN(temporary_type_and_acceleration);
    TEST_MAIN_END();
}
