#include "acid_beat.h"

void acid_beat_init(acid_beat_t *b)
{
    acid_beat_start(b);
}

void acid_beat_start(acid_beat_t *b)
{
    *b = (acid_beat_t){0};
}

void acid_beat_continue(acid_beat_t *b)
{
    b->stopped = 0;
}

void acid_beat_stop(acid_beat_t *b)
{
    b->stopped = 1;
}

int acid_beat_tick(acid_beat_t *b)
{
    if (b->stopped) {
        return 0;
    }
    if (b->tick == ACID_BEAT_TICKS) {
        b->tick = 0;
        if (++b->step == ACID_BEAT_STEPS) {
            b->step = 0;
            b->bar++;
        }
    }
    return b->tick++ == 0;
}

int acid_beat_grid_due(const acid_beat_t *b, int grid, int swing)
{
    if (b->stopped || b->tick == 0) {
        return -1;
    }
    int t = b->step * ACID_BEAT_TICKS + b->tick - 1; // тик в такте: acid_beat_tick уже шагнул дальше
    if (grid) {
        return t % 8 == 0 ? t / 8 : -1;
    }
    return b->tick - 1 == ((b->step & 1) ? swing : 0) ? b->step : -1;
}

int acid_beat_grid_due_speed(const acid_beat_t *b, int grid, int swing, int speed, uint32_t *out_bar)
{
    if (b->stopped || b->tick == 0) {
        return -1;
    }
    if (speed == ACID_BEAT_SPEED_1X) {
        if (out_bar) {
            *out_bar = b->bar;
        }
        return acid_beat_grid_due(b, grid, swing);
    }
    uint32_t total = b->bar * 96u + (uint32_t)(b->step * ACID_BEAT_TICKS + b->tick - 1);
    if (speed == ACID_BEAT_SPEED_2X) {
        if (out_bar) {
            *out_bar = total / 48u;
        }
        int t = (int)(total % 48u);
        if (grid) {
            return t % 4 == 0 ? t / 4 : -1;
        }
        int step = t / 3, rem = t % 3;
        int sw = (step & 1) && swing > 0 ? 1 : 0;
        return rem == sw ? step : -1;
    }
    if (speed == ACID_BEAT_SPEED_HALF) {
        if (out_bar) {
            *out_bar = total / 192u;
        }
        int t = (int)(total % 192u);
        if (grid) {
            return t % 16 == 0 ? t / 16 : -1;
        }
        int step = t / 12, rem = t % 12;
        int sw = (step & 1) ? swing * 2 : 0;
        return rem == sw ? step : -1;
    }
    return -1;
}

