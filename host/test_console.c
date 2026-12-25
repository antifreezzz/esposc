#include "test.h"
#include "pl_console.h"
#include "acid_console.h"
#include "acid_lid.h"
#include <math.h>
#include <string.h>

static pl_game_t game;
static uint16_t screen[GAME_PIXELS];
static uint16_t fb[480*480];
static acid_console_t audio;
static acid_console_mem_t memory;
static acid_lid_t lid;
static acid_synth_t synth;
static acid_link_t link;
static acid_seq_t q;
static acid_dseq_t d;
static acid_scene_t sc;

TEST(controls)
{
    acid_synth_init(&synth,48000);
    acid_link_init(&link);
    acid_lid_init(&lid,&synth,&link,&q,&d,&sc);
    pl_lid_cmd_t c={.op=LC_GAME,.arg=1};
    acid_lid_cmd(&lid,&c,100);
    acid_lid_input(&lid,1,1,1,110);
    acid_lid_input(&lid,1,12,1,111);
    acid_lid_input(&lid,3,1,99,112);
    acid_lid_input(&lid,3,3,-99,113);
    CHECK(lid.state.game.keys[0]==1 && lid.state.game.keys[1]==8);
    CHECK(lid.state.game.fx[0]==100 && lid.state.game.fx[2]==0);
    CHECK(lid.state.game.press[0]==1 && !lid.state.keys && !lid.count && !lid.state.serial);
    acid_lid_sync(&lid,1,0);
    CHECK(!lid.state.game.keys[1]);
    acid_lid_tick(&lid,1301);
    CHECK(!lid.state.game.active && !lid.state.game.keys[0]);
    acid_lid_cmd(&lid,&c,1400);
    c.arg=0;
    acid_lid_cmd(&lid,&c,1401);
    CHECK(!lid.state.game.active);
    acid_lid_input(&lid,1,1,1,1500);
    CHECK(lid.count==1 && lid.state.serial==1);
    acid_lid_cmd(&lid,&(pl_lid_cmd_t){.op=LC_GAME,.arg=1},1501);
    CHECK(!lid.count && !lid.state.keys && lid.state.game.active);
    CHECK(sizeof(pl_lid_state_t)<=PL_PAYLOAD_MAX);
}
TEST(rotation)
{
    for (int r=0;r<4;r++) {
        unsigned mask=0;
        for(int i=0;i<12;i++) mask|=1u<<pl_game_slot(i,r);
        CHECK(mask==4095);
        for(int i=0;i<GAME_PIXELS;i++) screen[i]=i;
        pl_game_zoom(screen,fb,r);
        for(int y=0;y<480;y+=37) for(int x=0;x<480;x+=23) {
            int a=x,b=y;
            pl_game_touch(&a,&b,r);
            CHECK(fb[(479-x)*480+y]==b*GAME_W+a);
        }
    }
    for (int r=0;r<4;r++) {
        unsigned by_slot[12]={0};
        for(int k=0;k<12;k++) by_slot[pl_game_slot(k,r)]=pl_game_joy(1u<<k,r);
        int start=(r&1)?4:3;
        CHECK(by_slot[start]==JOY_LEFT && by_slot[start+1]==JOY_RIGHT);
        CHECK(by_slot[(r&1)?6:9]==JOY_UP && by_slot[(r&1)?7:10]==JOY_A);
        CHECK(by_slot[2]==JOY_DOWN);
        if(r&1) CHECK(by_slot[8]==JOY_LEFT && by_slot[9]==JOY_RIGHT &&
                      by_slot[10]==JOY_UP && by_slot[11]==JOY_A);
    }
    CHECK(pl_game_slot(0,0)==0 && pl_game_slot(0,2)==11);
}
TEST(race)
{
    pl_game_start(&game,GAME_RACE);
    for(int i=0;i<60;i++) pl_game_tick(&game,JOY_UP);
    CHECK(game.speed>0 && game.distance>0);
    int speed=game.speed;
    for(int i=0;i<12;i++) pl_game_tick(&game,JOY_DOWN|JOY_LEFT);
    CHECK(game.speed<speed && game.lane<0);
    game.paused=1;
    int pos=game.distance;
    pl_game_tick(&game,JOY_UP);
    CHECK(game.distance==pos);
    game.paused=0;
    game.time=1;
    pl_game_tick(&game,JOY_UP);
    CHECK(game.result==GAME_LOSS);
    pl_game_start(&game,GAME_RACE);
    game.distance=GAME_FINISH-1;
    game.speed=100;
    pl_game_tick(&game,JOY_UP);
    CHECK(game.result==GAME_WIN);
}
TEST(arena)
{
    pl_game_start(&game,GAME_ARENA);
    pl_game_tick(&game,JOY_A);
    CHECK(game.kills==1 && game.sound.event);
    for(int i=0;i<120;i++) pl_game_tick(&game,JOY_UP);
    CHECK(game.x>2 && game.x<15 && game.y>=1);
    for(int i=0;i<5000;i++) {
        if(game.result) pl_game_start(&game,(i&1)?GAME_RACE:GAME_ARENA);
        pl_game_tick(&game,(i*73)%128);
        pl_game_draw(&game,screen);
    }
}
TEST(challenges)
{
    pl_game_start(&game,GAME_RACE);
    game.distance=3100-5;
    game.lane=-55;
    game.speed=100;
    pl_game_tick(&game,JOY_UP);
    CHECK(game.chain==1 && game.score>0);
    game.distance=6200-5;
    game.lane=0;
    pl_game_tick(&game,JOY_UP);
    CHECK(game.crash==1 && !game.chain);
    pl_game_start(&game,GAME_ARENA);
    for(int k=1;k<GAME_BOTS;k++) game.bot[k].alive=0;
    game.kills=5;
    pl_game_tick(&game,JOY_A);
    CHECK(game.kills==6 && !game.result && game.break_time);
    for(int i=0;i<75;i++) pl_game_tick(&game,0);
    CHECK(game.wave==2 && !game.result && game.bot[0].alive);
    for(int i=0;i<100;i++) pl_game_tick(&game,0);
    CHECK(game.hp<100);
    game.wave=3;
    game.kills=17;
    for(int k=1;k<GAME_BOTS;k++) game.bot[k].alive=0;
    game.bot[0].x=game.x+1;
    game.bot[0].y=game.y;
    pl_game_tick(&game,JOY_A);
    CHECK(game.result==GAME_WIN && game.kills==18);
}
TEST(music)
{
    float first[3]={0};
    for(int k=0;k<3;k++){
        acid_console_init(&audio,&memory);
        pl_game_pad_t p={.active=1,.fx={0,0,85}};
        pl_game_sound_t s={.track=k ? GAME_ARENA : GAME_RACE,.intensity=k==2 ? 2 : 0};
        float energy=0;
        for(int j=0;j<8000;j++){
            float l[96]={0},r[96]={0};
            acid_console_mix(&audio,&p,&s,l,r,96);
            for(int i=0;i<96;i++){
                CHECK(isfinite(l[i]) && fabsf(l[i])<0.9f);
                energy+=l[i]*l[i];
            }
            if(j==0) CHECK(acid_poly_va_active(&memory.va) && acid_poly_ep_active(&memory.ep) && memory.kick.amp_env>0);
            if(j==150) first[k]=l[42];
        }
        CHECK(energy>20 && audio.sample==0);
        s.track=0;
        float l[96]={0},r[96]={0};
        for(int i=0;i<40;i++) acid_console_mix(&audio,&p,&s,l,r,96);
        CHECK(fabsf(l[95])<0.0001f);
        p.active=0;
        for(int i=0;i<12;i++) acid_console_mix(&audio,&p,&s,l,r,96);
        CHECK(audio.mem==&memory && !audio.mix);
    }
    CHECK(first[0]!=first[1] && first[1]!=first[2]);
}
TEST(sound)
{
    float l[96]={0},r[96]={0};
    pl_game_pad_t p={.active=1,.fx={100,100,100}};
    pl_game_sound_t s={.motor=127,.event=GAME_CRASH,.serial=1};
    audio.mem=&memory;
    float peak=0;
    for(int j=0;j<600;j++) {
        acid_console_mix(&audio,&p,&s,l,r,96);
        for(int i=0;i<96;i++){
            CHECK(isfinite(l[i]) && isfinite(r[i]) && fabsf(l[i])<1 && fabsf(r[i])<1);
            peak=fmaxf(peak,fabsf(l[i]));
            l[i]=r[i]=0;
        }
    }
    CHECK(peak>0.02f);
    p.active=0;
    for(int j=0;j<40;j++) acid_console_mix(&audio,&p,&s,l,r,96);
    l[0]=0.13f;
    acid_console_mix(&audio,&p,&s,l,r,96);
    CHECK(l[0]==0.13f);
}
TEST(fx)
{
    // Один импульс после кроссфейда. Сравниваем фильтр, раннее отражение и повтор через 240 мс.
    static float segment[4][3];
    for(int k=0;k<4;k++){
        pl_game_pad_t p={.active=1,.fx={k==1 ? 100 : 0,k==2 ? 100 : 0,k==3 ? 0 : 100}};
        pl_game_sound_t s={.event=GAME_SHOT,.serial=1};
        audio=(acid_console_t){.mem=&memory,.mix=1};
        for(int j=0;j<125;j++){
            float l[96]={0},r[96]={0};
            acid_console_mix(&audio,&p,&s,l,r,96);
            for(int i=0;i<96;i++)
                segment[k][j<12 ? 0 : j<110 ? 1 : 2]+=fabsf(l[i]-l[i?i-1:0]);
        }
    }
    CHECK(segment[0][0]>segment[3][0]*2);
    CHECK(segment[1][1]>segment[0][1]);
    CHECK(segment[2][2]>segment[0][2]+1);
}
int main(void)
{
    RUN(controls);
    RUN(rotation);
    RUN(race);
    RUN(arena);
    RUN(challenges);
    RUN(music);
    RUN(sound);
    RUN(fx);
    TEST_MAIN_END();
}
