#pragma once
#include <stdint.h>

// Канал консоли по UART. Счётчики сохраняют короткие нажатия между двумя кадрами панели.
typedef struct {
    uint8_t active, keys[2], press[12], fx[3];
} pl_game_pad_t;
typedef struct {
    uint8_t motor, event, serial, track, intensity;
} pl_game_sound_t;
enum { GAME_CRASH=1, GAME_SHOT, GAME_HIT, GAME_CLEAR, GAME_BOOST };
enum { GAME_MENU, GAME_RACE, GAME_ARENA };
enum { GAME_PLAY, GAME_WIN, GAME_LOSS };
enum { JOY_LEFT=1, JOY_RIGHT=2, JOY_UP=4, JOY_DOWN=8, JOY_A=16, JOY_L=32, JOY_R=64, JOY_PAUSE=128 };
enum { GAME_W=160, GAME_PIXELS=GAME_W*GAME_W, GAME_FINISH=155000, GAME_BOTS=6 };
typedef struct {
    int mode, rotation, paused, result, fps, online, ticks, flash, time;
    int speed, distance, lane, boost, crash, chain, score, bonus;
    float x,y,angle;
    int hp,kills,fire,wave,break_time,turn,impact;
    struct { float x,y,tx,ty; int alive,charge; } bot[GAME_BOTS];
    uint8_t fx[3], muted;
    pl_game_sound_t sound;
} pl_game_t;

int pl_game_slot(int key,int rotation);
int pl_game_joy(unsigned keys,int rotation);
void pl_game_touch(int *x,int *y,int rotation);
void pl_game_zoom(const uint16_t *src,uint16_t *fb,int rotation);
void pl_game_start(pl_game_t *g,int mode);
void pl_game_tick(pl_game_t *g,int joy);
void pl_game_draw(const pl_game_t *g,uint16_t *screen);
