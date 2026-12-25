#pragma once
#include "pl_lid.h"
#include "pl_ia.h"

// PERF: полоса команд, пять дорожек, сцены и три назначения.
enum {
    LIVE_KEYS, LIVE_KPIN, LIVE_EPIN, LIVE_AUTO, LIVE_SNAP, LIVE_RETURN, LIVE_MORE,
    LIVE_PAT=10, LIVE_MUTE=20, LIVE_SOLO=30, LIVE_SCENE=40, LIVE_MORPH=48,
    LIVE_PICK=50, LIVE_SONG=58, LIVE_CANCEL, LIVE_CLOSE,
    LIVE_SOUND=64, LIVE_GAIN=68, LIVE_TONAL=72, LIVE_MOD, LIVE_MACRO, LIVE_FX
};
int pl_live_pattern(int run, int playing, int edit);
int pl_live_hit(int x, int y, int picker);
void pl_live_context(pl_lid_cmd_t *c, int group, int tab, int grids);
int pl_drone_hit(int x, int y);
void pl_drone_context(pl_lid_cmd_t *c, int voice);
