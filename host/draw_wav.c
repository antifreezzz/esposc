// draw_wav <out.wav> [секунды]: прослушка типа DRAW (26) - 2D-вейвтейбл 4x4 и wavefolder.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "acid.h"
#include "acid_plaits.h"
#include "acid_wt.h"
#include "wav.h"

#define SR 48000.0f
#define SR_I 48000
#define BLOCK 48

static acid_synth_t s;
static acid_wt_t wt;
static _Alignas(4) uint8_t tables[ACID_WT_OSC_SIZE];
static float lbuf[SR_I * 16], rbuf[SR_I * 16];
static int16_t pcm[SR_I * 16 * 2];

static void note(int on, int n)
{
    acid_midi_event_t e = {(uint8_t)(on ? ACID_MIDI_NOTE_ON : ACID_MIDI_NOTE_OFF), 4, (uint8_t)n, 100};
    acid_synth_midi(&s, &e);
}

static void knob(int page, int enc, int v)
{
    acid_synth_set_knob(&s, page, enc, v);
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: %s <out.wav> [seconds]\n", argv[0]);
        return 1;
    }
    double secs = argc > 2 ? atof(argv[2]) : 8.0;
    if (secs > 16.0) {
        secs = 16.0;
    }
    size_t frames = (size_t)(secs * SR);

    acid_wt_init(&wt);
    acid_wt_osc_build(&wt, tables);
    acid_plaits_set_draw_data(tables);
    acid_synth_init(&s, SR);
    knob(6, 1, ACID_TYPE_DRAW);
    knob(6, 5, 80);
    knob(6, 6, 100);

    struct step {
        float at;
        int note;
        int wx, wy, fold;
    } plan[] = {
        {0.00f, 45, 0, 0, 0},     // (0,0) SIN
        {0.16f, 52, 127, 0, 0},   // (3,0) TRI
        {0.32f, 57, 0, 127, 0},   // (0,3) SAW
        {0.48f, 60, 127, 127, 0}, // (3,3) SQR
        {0.62f, 45, 64, 64, 0},   // центр 2D-плоскости
        {0.76f, 45, 0, 0, 80},    // синус + wavefolder
        {0.88f, 45, 64, 64, 127}, // центр + полный wavefolder
    };
    const int nsteps = (int)(sizeof plan / sizeof plan[0]);

    size_t done = 0;
    int cur = 0;
    int held = 0;
    while (done < frames) {
        size_t m = frames - done < BLOCK ? frames - done : BLOCK;
        while (cur < nsteps && (size_t)(plan[cur].at * (float)frames) <= done) {
            if (held) {
                note(0, held);
                held = 0;
            }
            knob(6, 2, plan[cur].fold); // HARMONICS - FOLD
            knob(6, 3, plan[cur].wx);   // TIMBRE - WAVE X
            knob(6, 4, plan[cur].wy);   // MORPH - WAVE Y
            note(1, plan[cur].note);
            held = plan[cur].note;
            cur++;
        }
        acid_synth_render_lr(&s, lbuf + done, rbuf + done, m);
        done += m;
    }
    if (held) {
        note(0, held);
    }

    acid_pcm_lr_to_s16(lbuf, rbuf, pcm, frames);
    return acid_write_wav(argv[1], pcm, frames) ? 1 : 0;
}
