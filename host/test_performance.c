#include "test.h"
#include "acid_lid.h"
#include "pl_live.h"
#include "pl_preset.h"
#include <string.h>
static acid_lid_t l;
static acid_synth_t s;
static acid_link_t link;
static acid_seq_t q;
static acid_dseq_t d;
static acid_scene_t sc;
static acid_custom_t custom;
static void init(void)
{
    acid_synth_init(&s, 48000);
    acid_seq_init(&q);
    acid_dseq_init(&d);
    acid_synth_use_seq(&s, &q);
    acid_synth_use_dseq(&s, &d);
    acid_link_init(&link);
    acid_custom_init(&custom);
    acid_link_use_custom(&link, &custom);
    acid_scene_init(&sc);
    acid_lid_init(&l,&s,&link,&q,&d,&sc);
}
static void cmd(int op,int i)
{
    acid_lid_cmd(&l,&(pl_lid_cmd_t){.op=op,.arg=i},100);
}
TEST(launch)
{
    init();
    acid_synth_seq_run(&s,0,1);
    cmd(LC_LAUNCH,2);
    cmd(LC_LAUNCH,5);
    CHECK(q.t[0].edit==5 && q.t[0].cur_pat==0);
    cmd(LC_LAUNCH,5);
    CHECK(!q.t[0].live_pat && !q.t[0].queue.next && !q.t[0].edit);
    cmd(LC_LAUNCH,3);
    acid_seq_rewind(&q);
    CHECK(q.t[0].cur_pat==3 && !q.t[0].queue.next);
    cmd(LC_LAUNCH,8);
    CHECK(!q.t[0].live_pat);
    cmd(LC_LAUNCH,9);
    CHECK(q.t[0].live_pat==4);
    acid_synth_dseq_run(&s,1);
    cmd(LC_LAUNCH,42);
    CHECK(d.edit==2 && d.queue.next==3);
    cmd(LC_LAUNCH,49);
    CHECK(!d.edit && !d.live_pat);
}
TEST(point)
{
    init();
    uint8_t before[ACID_SCENE_BLOB],after[ACID_SCENE_BLOB];
    acid_scene_store(&sc,3,&s,&custom);
    acid_scene_export(&sc,before,sizeof before);
    cmd(LC_LAUNCH,1);
    cmd(LC_MUTE_TRACK,4);
    acid_synth_set_knob(&s,ACID_PAGE_REVERB,2,47);
    acid_synth_set_knob(&s,ACID_PAGE_PITCH,4,39);
    cmd(LC_SNAP,0);
    acid_synth_set_knob(&s,ACID_PAGE_REVERB,2,97);
    acid_synth_set_knob(&s,ACID_PAGE_PITCH,4,89);
    int val=acid_synth_user_knob(&s,0,11);
    acid_synth_set_knob(&s,0,11,101);
    cmd(LC_LAUNCH,5);
    cmd(LC_SOLO_TRACK,1);
    cmd(LC_MUTE_TRACK,4);
    acid_seq_set_step(&q,0,0,2,7);
    acid_seq_set_bpm(&q,145);
    cmd(LC_RETURN,0);
    for(int i=0;i<80;i++){
        acid_lid_tick(&l,101+i);
        acid_scene_step(&sc,&link,&s);
    }
    CHECK(q.t[0].edit==1 && q.t[0].live_pat==2 && q.t[0].pat[0][2]==7 && q.bpm==145);
    CHECK(s.lid_mute==0xff0 && l.state.solo==LC_NONE);
    CHECK(acid_synth_user_knob(&s,0,11)==val);
    CHECK(acid_synth_knob(&s,ACID_PAGE_REVERB,2)==47);
    CHECK(acid_synth_knob(&s,ACID_PAGE_PITCH,4)==39);
    acid_scene_export(&sc,after,sizeof after);
    CHECK(!memcmp(before,after,sizeof before));
    acid_synth_seq_run(&s,0,1);
    s.tonal.phase=75;
    cmd(LC_MUTE_TRACK,0);
    cmd(LC_RETURN,0);
    acid_lid_tick(&l,300);
    CHECK(s.lid_mute==0xff1);
    s.tonal.phase=0;
    acid_lid_tick(&l,301);
    CHECK(s.lid_mute==0xff0 && q.t[0].run);
}
TEST(follow)
{
    init();
    pl_lid_cmd_t c={.op=LC_CONTEXT,.layout=5,.track=1,.follow=1,.screen={{7,2},{7,3},{7,4}}};
    acid_lid_cmd(&l,&c,100);
    CHECK(l.state.page==5 && l.state.voice==1 && l.state.turn[0].page==7);
    cmd(LC_PIN,1);
    c.track=0;c.screen[0].page=6;
    acid_lid_cmd(&l,&c,110);
    CHECK(l.state.voice==1 && l.state.turn[0].page==6);
    cmd(LC_PIN,2);
    cmd(LC_PIN,1);
    c.track=2;c.screen[0].page=10;
    acid_lid_cmd(&l,&c,120);
    CHECK(l.state.voice==2 && l.state.turn[0].page==6);
    CHECK(pl_live_hit(450,90,0)==LIVE_SOLO+4);
    CHECK(pl_live_hit(192,145,0)==LIVE_PAT+0);
    CHECK(pl_live_hit(10,432,0)==-1);
}
TEST(step)
{
    init();
    pl_lid_cmd_t c={.op=LC_CONTEXT,.layout=2,.track=2,.follow=1,.step=255,
                    .screen={{LC_STEP,1},{LC_STEP,2},{LC_STEP,3}}};
    acid_lid_cmd(&l,&c,100);
    acid_lid_input(&l,3,1,1,105);
    CHECK(q.t[2].pat[0][255]==0);
    acid_lid_input(&l,3,2,1,110);
    CHECK(q.t[2].pat[0][255]==ACID_SEQ_ACC);
    acid_link_use_seq(&link,&q);
    acid_synth_set_knob(&s,ACID_PAGE_LAYER1,1,0);
    acid_link_seq_hold(&link,2,0,255);
    acid_lid_input(&l,3,1,1,115);
    CHECK(q.t[2].nlocks[0]==1 && q.t[2].pat[0][255]==ACID_SEQ_ACC);
    acid_link_seq_hold(&link,255,0,0);
    c.track=4;c.step=16;c.drum=2;
    acid_lid_cmd(&l,&c,115);
    acid_lid_input(&l,3,1,1,120);
    CHECK(d.pat[0][2][16]==1 && l.state.edits[2].step==16);
    cmd(LC_PIN,2);
    c.track=0;c.step=2;
    acid_lid_cmd(&l,&c,125);
    acid_lid_input(&l,3,1,1,130);
    CHECK(d.pat[0][2][16]==2 && q.t[0].pat[0][2]==ACID_SEQ_REST);
    cmd(LC_AUTO,0);
    CHECK(!l.state.pins && l.state.manual && !l.state.automatic);
    cmd(LC_AUTO,1);
    CHECK(l.state.voice==0 && l.state.automatic);

}
TEST(boundary)
{
    init();
    cmd(LC_LAUNCH,2);
    cmd(LC_SNAP,0);
    cmd(LC_LAUNCH,4);
    acid_synth_seq_run(&s,0,1);
    s.tonal.phase=94;
    cmd(LC_RETURN,0);
    acid_lid_before_clock(&l);
    CHECK(q.t[0].cur_pat==4);
    s.tonal.phase=95;
    acid_lid_before_clock(&l);
    CHECK(q.t[0].cur_pat==2 && q.t[0].run);
}
TEST(geometry)
{
    for(int row=0; row<5; row++) {
        int y=84+row*46, track=(row+4)%5;
        CHECK(pl_live_hit(0,y,0)==LIVE_PAT+track);
        CHECK(pl_live_hit(365,y+22,0)==LIVE_MUTE+track);
        CHECK(pl_live_hit(479,y+45,0)==LIVE_SOLO+track);
    }
    for(int i=0;i<8;i++) {
        CHECK(pl_live_hit(120*(i%4)+60,130+(i/4)*68,1)==LIVE_PICK+i);
        CHECK(pl_live_hit(i*50+25,335,0)==LIVE_SCENE+i);
    }
    CHECK(pl_live_hit(0,39,0)==-1 && pl_live_hit(480,70,0)==-1);
    CHECK(pl_live_hit(450,305,1)==LIVE_CANCEL);
    CHECK(pl_live_hit(0,305,1)==LIVE_SONG);
    pl_lid_cmd_t c={0};
    pl_live_context(&c,PL_GRP_PERF,0,0);
    CHECK(c.screen[1].page==8 && c.screen[1].enc==7);
    pl_live_context(&c,PL_GRP_V4,0,0);
    CHECK(c.track==3 && c.layout==5);
    pl_live_context(&c,PL_GRP_DRUMS,1,1);
    CHECK(c.track==4 && c.layout==4);
    pl_live_context(&c,PL_GRP_V2,1,1);
    CHECK(c.track==1 && c.layout==2);
    pl_live_context(&c,PL_GRP_DRUMS,1,0);
    CHECK(c.track==4 && c.layout==2);
}
TEST(drone_perf)
{
    init();
    for (int v = 0; v < 4; v++) {
        int y = 84 + 46 * v;
        CHECK(pl_drone_hit(0,y) == LIVE_SOUND + v);
        CHECK(pl_drone_hit(160,y+22) == LIVE_GAIN + v);
        CHECK(pl_drone_hit(363,y+45) == LIVE_GAIN + v);
        CHECK(pl_drone_hit(364,y) == LIVE_MUTE + v);
        CHECK(pl_drone_hit(479,y+45) == LIVE_SOLO + v);
        pl_lid_cmd_t c;
        pl_drone_context(&c,v);
        acid_lid_cmd(&l,&c,100);
        CHECK(l.state.page == 3);
        for (int i = 0; i < 3; i++)
            CHECK(l.state.turn[i].page == PL_PAGE_BUS && l.state.turn[i].enc == 1+3*v+i);
    }
    CHECK(pl_drone_hit(0,268)==LIVE_TONAL && pl_drone_hit(190,313)==LIVE_TONAL);
    CHECK(pl_drone_hit(230,300)==LIVE_MOD && pl_drone_hit(325,300)==LIVE_MACRO);
    CHECK(pl_drone_hit(450,300)==LIVE_FX);
    CHECK(pl_drone_hit(200,40)==LIVE_EPIN && pl_drone_hit(0,314)==LIVE_SCENE);
    CHECK(pl_drone_hit(0,432)==-1 && pl_drone_hit(-1,200)==-1);
    pl_lid_cmd_t c;
    cmd(LC_PIN,2);
    pl_drone_context(&c,-1);
    acid_lid_cmd(&l,&c,150);
    CHECK(l.state.turn[0].page == PL_PAGE_BUS && l.state.turn[0].enc == 10);
    cmd(LC_PIN,2);
    CHECK(l.state.turn[0].page == 0 && l.state.turn[0].enc == 11);
}

TEST(return_hold)
{
    init();
    pl_lid_config_t base = l.cfg;
    pl_lid_hold_apply(&l.cfg,&base,&pl_lid_hold_default);
    cmd(LC_SNAP,0);
    acid_lid_input(&l,1,1,1,100);
    acid_lid_input(&l,1,10,1,101);
    cmd(LC_RETURN,0);
    for (int i=0;i<80;i++) {
        acid_lid_tick(&l,102+i);
        acid_scene_step(&sc,&link,&s);
    }
    acid_lid_sync(&l,513,0);
    CHECK(l.state.turn[0].page==8 && l.state.turn[0].enc==6);
    acid_lid_input(&l,1,10,0,200);
    CHECK(l.state.turn[0].page==PL_PAGE_BUS && l.state.turn[0].enc==1);
    acid_lid_input(&l,1,1,0,201);
    CHECK(!l.count && l.state.turn[0].enc==11);
}
TEST(return_slide)
{
    init();
    acid_seq_set_step(&q,0,1,15,ACID_SEQ_SLIDE);
    cmd(LC_SNAP,0);
    cmd(LC_LAUNCH,1);
    acid_synth_seq_run(&s,0,1);
    acid_synth_midi(&s,&(acid_midi_event_t){.type=ACID_MIDI_START});
    for(int i=0;i<=96;i++) {
        if(i==63) cmd(LC_RETURN,0);
        acid_lid_before_clock(&l);
        acid_synth_midi(&s,&(acid_midi_event_t){.type=ACID_MIDI_CLOCK});
        acid_lid_tick(&l,101+i);
        acid_scene_step(&sc,&link,&s);
        if(i==95) CHECK(q.t[0].slid && s.voice[0].nheld);
    }
    CHECK(q.t[0].cur_pat==0 && !q.t[0].slid && q.t[0].sounding<0 && !s.voice[0].nheld);
}
TEST(return_roll)
{
    init();
    acid_dseq_set_cfg(&d,1,15,ACID_DSEQ_DIV_16,3);
    acid_dseq_set_step(&d,1,0,0,acid_dseq_make_step(2,0,1));
    cmd(LC_SNAP,0);
    cmd(LC_LAUNCH,41);
    acid_dseq_run(&d,1,0);
    acid_hit_t hits[16];
    for (int i=0;i<96;i++) acid_dseq_clock(&d,0,hits);
    CHECK(d.roll[0].left && d.step_ticks==9);
    s.tonal.phase=95;
    cmd(LC_RETURN,0);
    acid_lid_before_clock(&l);
    CHECK(!d.cur_pat && !d.roll[0].left && d.step_ticks==6);
    for (int i=0;i<10;i++) CHECK(!acid_dseq_clock(&d,0,hits));
}
TEST(screen_hold)
{
    init();
    pl_lid_config_t orig=l.cfg;
    pl_lid_hold_t h=pl_lid_hold_default;
    h.turn[0][0]=(pl_lid_target_t){LC_SCREEN,1};
    pl_lid_hold_apply(&l.cfg,&orig,&h);
    pl_lid_cmd_t sound={.op=LC_CONTEXT,.layout=5,.track=0,.follow=1,.screen={{6,2}}};
    pl_lid_cmd_t step={.op=LC_CONTEXT,.layout=2,.track=1,.follow=1,.step=4,.screen={{LC_STEP,1}}};
    acid_lid_cmd(&l,&sound,100);
    cmd(LC_PIN,2);
    acid_lid_cmd(&l,&step,200);
    acid_lid_input(&l,1,1,1,300);
    acid_lid_input(&l,3,1,1,400);
    CHECK(q.t[0].pat[0][0]==ACID_SEQ_REST && q.t[1].pat[0][4]==0);
    acid_lid_cmd(&l,&sound,500);
    CHECK(l.state.turn[0].page==6 && l.state.turn[0].enc==2);
    acid_lid_input(&l,3,1,1,600);
    CHECK(q.t[0].pat[0][0]==ACID_SEQ_REST);
}
TEST(hold_label)
{
    init();
    pl_lid_config_t orig=l.cfg;
    pl_lid_hold_apply(&l.cfg,&orig,&pl_lid_hold_default);
    acid_lid_input(&l,1,10,1,100);
    acid_lid_input(&l,1,9,1,110);
    acid_lid_input(&l,3,1,1,120);
    acid_lid_input(&l,1,9,0,130);
    CHECK(pl_lid_feedback(&l.state,1,0)==LC_HINT);
    CHECK(pl_lid_feedback(&l.state,0,1000)==LC_HINT);
    CHECK(l.state.turn[0].page==8);
    CHECK(l.state.readout.page==0 && l.state.readout.enc==11);
    acid_lid_input(&l,3,1,1,150);
    acid_lid_input(&l,1,10,0,155);
    CHECK(pl_lid_feedback(&l.state,1,0)==LC_READOUT);
    CHECK(l.state.readout.page==8 && l.state.readout.enc==6);
    CHECK(l.state.turn[0].page==0 && l.state.turn[0].enc==11);
}

TEST(switch_guard)
{
    init();
    pl_lid_config_t base=l.cfg, wire;
    pl_lid_hold_apply(&wire,&base,&pl_lid_hold_default);
    pl_lid_sync_t rx={0};
    pl_lid_cmd_t c;
    pl_drone_context(&c,-1);
    for(int rev=1;rev<=2;rev++) {
        for(int i=0;i<LC_PARTS;i++) {
            pl_lid_part_t part;
            pl_lid_pack(&part,rev==1?&base:&wire,rev,i);
            acid_lid_part(&l,&rx,&part,100+i);
            if(!i && rev==1) acid_lid_cmd(&l,&c,101);
            if(!i && rev==2) {
                acid_lid_input(&l,1,7,1,101);
                acid_lid_input(&l,1,7,0,102);
                CHECK(!l.state.muted && !l.count);
            }
        }
        acid_lid_cmd(&l,&c,110);
        CHECK(l.state.page==(rev==1?3:0) && l.state.automatic && l.state.next==LC_PARTS);
        cmd(LC_SELECT,0);
    }
    pl_lid_part_t part;
    pl_lid_pack(&part,&base,3,0);
    acid_lid_part(&l,&rx,&part,120);
    acid_lid_tick(&l,1321);
    acid_lid_input(&l,1,1,1,1322);
    CHECK(l.state.turn[0].page==PL_PAGE_BUS);
}
TEST(step_delivery)
{
    init();
    static pl_model_t m;
    static pl_proj_blob_t blob;
    pl_model_init(&m);
    pl_proj_init_model(&m);
    m.have=1;
    pl_lid_cmd_t c={.op=LC_CONTEXT,.layout=2,.track=0,.follow=1,.screen={{LC_STEP,1}}};
    acid_lid_cmd(&l,&c,100);
    pl_lid_state_t before=l.state;
    acid_lid_input(&l,3,1,1,102);
    acid_lid_input(&l,1,2,1,106);
    acid_lid_input(&l,3,1,1,109);
    c.track=4; c.step=18; c.drum=2;
    acid_lid_cmd(&l,&c,110);
    acid_lid_input(&l,3,1,1,111);
    CHECK(pl_model_lid_edits(&m,&before,&l.state));
    CHECK(pl_proj_capture(&blob,&m));
    CHECK(blob.seq[0].pat[0][0]==0 && blob.seq[0].pat[1][0]==0 && m.dseq.pat[0][2][18]==1);
    before=l.state;
    for(int i=0;i<LC_EDITS+1;i++) acid_lid_input(&l,3,1,i%2?1:-1,200+i);
    CHECK(!pl_model_lid_edits(&m,&before,&l.state));
    l.state.step_seq=l.state.step_hi=255;
    before=l.state;
    c.step=19;
    acid_lid_cmd(&l,&c,300);
    acid_lid_input(&l,3,1,1,310);
    CHECK(!pl_lid_revision(&l.state) && pl_model_lid_edits(&m,&before,&l.state));
    CHECK(m.dseq.pat[0][2][19]==1);
    CHECK(pl_live_pattern(0,0,1)==1 && pl_live_pattern(1,0,1)==0);
}

TEST(step_cursor)
{
    init();
    pl_lid_cmd_t c={.op=LC_CONTEXT,.layout=2,.track=1,.follow=1,.step=15,.cursor_id=42,
                    .screen={{LC_STEP,1},{LC_STEP,2},{LC_STEP,LC_CURSOR}}};
    acid_seq_set_len(&q,1,0,24);
    acid_lid_cmd(&l,&c,1);
    acid_lid_input(&l,3,3,1,2);
    CHECK(l.state.focus[0].step==16 && l.state.cursor_id==42 && l.state.cursor_step==16);
    CHECK(l.state.value==17 && !l.seq_save && !pl_lid_revision(&l.state));
    acid_lid_cmd(&l,&c,3); // периодический старый контекст
    acid_lid_input(&l,3,2,1,4);
    CHECK(l.state.edits[0].step==16 && (q.t[1].pat[0][16]&ACID_SEQ_ACC));
    acid_lid_input(&l,3,3,9,5);
    CHECK(l.state.focus[0].step==1);
    acid_lid_input(&l,3,3,-2,6);
    CHECK(l.state.focus[1].step==23);
    c.cursor_id++;
    c.step=0;
    acid_lid_cmd(&l,&c,7);
    CHECK(l.state.focus[0].step==0);
    acid_seq_set_len(&q,1,0,256);
    acid_lid_input(&l,3,3,-1,8);
    CHECK(l.state.focus[0].step==255 && l.state.value==0);
    cmd(LC_PIN,2);
    c.track=0;
    c.cursor_id++;
    acid_lid_cmd(&l,&c,9);
    acid_lid_input(&l,3,3,2,10);
    CHECK(l.state.focus[0].step==1 && l.state.focus[0].track==1 && l.context.step==0);
    link.hold_step=1;
    link.hold_synth=1;
    acid_lid_input(&l,3,3,1,11);
    CHECK(l.state.turn[2].page!=LC_STEP && l.state.turn[2].enc==4);
}

int main(void)
{
    RUN(step_cursor);
    RUN(switch_guard);
    RUN(step_delivery);
    RUN(return_hold);
    RUN(return_slide);
    RUN(return_roll);
    RUN(screen_hold);
    RUN(hold_label);
    RUN(drone_perf);
    RUN(boundary);
    RUN(geometry);
    RUN(step);
    RUN(launch);
    RUN(point);
    RUN(follow);
    TEST_MAIN_END();
}
