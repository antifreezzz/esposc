#include "ui_console.h"
#include "display.h"
#include "ui_lid.h"
#include "link.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include <string.h>

// Тач и UART опрашивает обычный цикл UI. Рисует задача LVGL, пока остановлен её таймер обновления.
static struct {
    lv_timer_t *timer;
    uint16_t *pixels;
    pl_game_t game;
    uint8_t press[12];
    int down, ready, pending;
    int x,y,frames;
    uint32_t last, total, stat, sent;
    int64_t due;
    pl_game_sound_t sound;
} u;

static void draw(lv_timer_t *timer)
{
    (void)timer;
    int64_t now=esp_timer_get_time();
    if (now<u.due || !display_game_frame(&u.game,u.pixels)) return;
    u.frames++;
    u.due+=33333;
    if (u.due<now) u.due=now+33333;
}

int ui_console_active(void) { return u.timer!=NULL; }

static void send_sound(int active,uint32_t ms)
{
    pl_game_sound_t s=u.game.sound;
    if (u.game.paused || !active) s.motor=0;
    s.track=active && !u.game.paused && !u.game.muted && !u.game.result ? u.game.mode : 0;
    s.intensity=u.game.mode==GAME_RACE ? (u.game.speed>155 ? 2 : u.game.speed>85)
                                           : u.game.mode==GAME_ARENA ? u.game.wave-1 : 0;
    if (active && ms-u.sent<200 && !memcmp(&s,&u.sound,sizeof s)) return;
    u.sent=ms;
    u.sound=s;
    pl_lid_cmd_t c={.op=LC_GAME,.arg=active,.sound=s};
    link_raw(PL_LID_CMD,&c,sizeof c);
}

void ui_console_open(uint32_t ms)
{
    int r=u.game.rotation, muted=u.game.muted;
    memset(&u,0,sizeof u);
    u.game.rotation=r;
    u.game.muted=muted;
    u.pixels=heap_caps_malloc(2*GAME_PIXELS,MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!u.pixels) {
        ESP_LOGE("console","no frame memory");
        return;
    }
    u.last=u.stat=ms;
    u.sent=ms-200;
    u.due=esp_timer_get_time();
    lvgl_port_lock(0);
    u.timer=lv_timer_create(draw,5,NULL);
    if (u.timer) {
        lv_timer_pause(lv_display_get_refr_timer(lv_display_get_default()));
        send_sound(1,ms);
    } else {
        heap_caps_free(u.pixels);
    }
    lvgl_port_unlock();
}

static int tap(int x,int y)
{
    pl_game_t *g=&u.game;
    if (y<16) {
        if (x<36) {
            if (g->mode==GAME_MENU) return 1;
            pl_game_start(g,GAME_MENU);
        } else if (x>=120) {
            g->rotation=(g->rotation+1)%4;
        } else if (x<80 && !g->mode) g->muted^=1;
        else if (x<80 && !g->result) g->paused^=1;
    } else if (g->mode==GAME_MENU) {
        if (y>=47 && y<85) pl_game_start(g,x<80 ? GAME_RACE : GAME_ARENA);
    } else if (g->paused && x>=38 && x<122 && y>=96 && y<117) g->muted^=1;
    else if (g->result) pl_game_start(g,g->mode);
    else if (g->paused) g->paused=0;
    return 0;
}

int ui_console_step(int touch,int x,int y,uint32_t ms)
{
    if (!u.timer) return 0;
    lvgl_port_lock(0);
    if (touch && !u.down) {
        pl_game_touch(&x,&y,u.game.rotation);
        u.x=x;
        u.y=y;
    }
    if (!touch && u.down && tap(u.x,u.y)) {
        send_sound(0,ms);
        lv_timer_delete(u.timer);
        u.timer=NULL;
        heap_caps_free(u.pixels);
        lv_timer_resume(lv_display_get_refr_timer(lv_display_get_default()));
        lv_obj_invalidate(lv_screen_active());
        lvgl_port_unlock();
        return 1;
    }
    u.down=!!touch;
    const pl_lid_state_t *st=ul_state();
    const pl_game_pad_t *p=&st->game;
    pl_game_t *g=&u.game;
    g->online=ul_fresh(ms) && p->active && st->online;
    int keys=0,pressed=0;
    if (g->online) {
        keys=p->keys[0]+256*p->keys[1];
        for (int i=0;i<12;i++)
            if (u.ready && p->press[i]!=u.press[i]) pressed|=1<<i;
        memcpy(u.press,p->press,sizeof u.press);
        memcpy(g->fx,p->fx,sizeof g->fx);
    } else if (u.ready && g->mode && !g->result) {
        g->paused=1;
        u.pending=0;
    }
    u.ready=g->online;
    int hit=pl_game_joy(pressed,g->rotation);
    if (!g->mode) {
        if (pressed&3) pl_game_start(g,pressed&1 ? GAME_RACE : GAME_ARENA);
    } else if (g->result) {
        if (hit&JOY_A) pl_game_start(g,g->mode);
    } else if (hit&JOY_PAUSE) g->paused^=1;
    u.pending|=hit;
    u.total+=(ms-u.last)*30;
    u.last=ms;
    if (u.total>3000) u.total=3000;
    while (u.total>=1000) {
        pl_game_tick(g,pl_game_joy(keys,g->rotation)|u.pending);
        u.pending=0;
        u.total-=1000;
    }
    if (ms-u.stat>=1000) {
        g->fps=(u.frames*1000+(ms-u.stat)/2)/(ms-u.stat);
        u.stat=ms;
        u.frames=0;
    }
    send_sound(1,ms);
    lvgl_port_unlock();
    return 1;
}
