#include "pl_live.h"

int pl_live_pattern(int run, int playing, int edit)
{
    int p = run && playing >= 0 && playing < PL_SEQ_PATS ? playing : edit;
    return p >= 0 && p < PL_SEQ_PATS ? p : 0;
}

int pl_live_hit(int x, int y, int picker)
{
    if (x < 0 || x >= 480 || y < 40 || y >= 432) return -1;
    if (y < 84) return x / 69;
    if (y < 314) {
        if (picker) {
            if (y < 130) return LIVE_CLOSE;
            if (y < 266) return LIVE_PICK + (y - 130) / 68 * 4 + x / 120;
            return x < 240 ? LIVE_SONG : LIVE_CANCEL;
        }
        int track = ((y - 84) / 46 + 4) % 5;
        return (x < 364 ? LIVE_PAT : x < 422 ? LIVE_MUTE : LIVE_SOLO) + track;
    }
    if (y < 370) return x < 400 ? LIVE_SCENE + x / 50 : LIVE_MORPH;
    return -1;
}

void pl_live_context(pl_lid_cmd_t *c, int group, int tab, int grids)
{
    *c = (pl_lid_cmd_t){.op=LC_CONTEXT, .follow=1};
    c->track = LC_NONE;
    if (group == PL_GRP_PERF) {
        c->layout = 0;
        c->screen[0] = (pl_lid_target_t){0,11};
        c->screen[1] = (pl_lid_target_t){8,7};
        c->screen[2] = (pl_lid_target_t){8,15};
    } else if (group == PL_GRP_FX) {
        c->layout = 6;
    } else {
        c->track = group == PL_GRP_DRUMS ? 4 : group - PL_GRP_V1;
        c->layout = tab == 2 ? 1 : tab == 1 && (group != PL_GRP_DRUMS || !grids) ? 2 : c->track == 4 ? 4 : 5;
    }
}

// DRONE: четыре шины вместо очередей паттернов. Команды и сцены остаются на своих местах.
int pl_drone_hit(int x, int y)
{
    if (x < 0 || x >= 480 || y < 84 || y >= 314) return pl_live_hit(x, y, 0);
    if (y >= 268) return x < 192 ? LIVE_TONAL : x < 288 ? LIVE_MOD : x < 384 ? LIVE_MACRO : LIVE_FX;
    int v = (y - 84) / 46;
    return (x < 144 ? LIVE_SOUND : x < 364 ? LIVE_GAIN : x < 422 ? LIVE_MUTE : LIVE_SOLO) + v;
}

void pl_drone_context(pl_lid_cmd_t *c, int voice)
{
    pl_live_context(c, PL_GRP_PERF, 0, 0);
    c->layout = 3; // SCENE
    if (voice < 0 || voice >= 4) return;
    c->track = voice;
    for (int i = 0; i < 3; i++)
        c->screen[i] = (pl_lid_target_t){PL_PAGE_BUS, 1 + 3 * voice + i};
}
