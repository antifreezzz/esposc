#pragma once
#include "acid_scene.h"
#include "pl_lid.h"

typedef struct {
    pl_lid_key_t key;
    uint8_t down, pending, used, voice, note, n;
    struct {
        pl_lid_target_t target;
        uint8_t base, value, type;
    } tmp[ACID_USER_TARGETS];
} acid_lid_press_t;

typedef struct {
    pl_lid_config_t cfg;
    pl_lid_state_t state;
    pl_game_sound_t sound;
    uint32_t game_ms;
    pl_lid_target_t screen[3], pinned[3];
    pl_lid_cmd_t context, pinned_context;
    struct {
        uint8_t edit[5], live[5], solo, drum_mute, phase;
        int scene;
        uint16_t mute;
    } point;
    acid_lid_press_t press[LC_KEYS];
    uint8_t order[LC_KEYS], count, last, button, used, turned, ext, dirty, temporary;
    uint32_t since, tapped, lease, last_turn[3], sync_ms;
    uint8_t installed, syncing, focus_pinned;
    pl_lid_target_t previous[3];
    int8_t direction[3];
    uint16_t mute;
    int seq_save, dseq_save;
    acid_synth_t *s;
    acid_link_t *link;
    acid_seq_t *seq;
    acid_dseq_t *drums;
    acid_scene_t *scene;
    void (*report)(const acid_link_ev_t *);
} acid_lid_t;

void acid_lid_init(acid_lid_t *, acid_synth_t *, acid_link_t *, acid_seq_t *, acid_dseq_t *, acid_scene_t *);
void acid_lid_part(acid_lid_t *, pl_lid_sync_t *, const pl_lid_part_t *, uint32_t ms);
void acid_lid_input(acid_lid_t *, int kind, int id, int value, uint32_t ms);
void acid_lid_sync(acid_lid_t *, unsigned keys, unsigned buttons);
void acid_lid_cmd(acid_lid_t *, const pl_lid_cmd_t *, uint32_t ms);
void acid_lid_before_clock(acid_lid_t *);
void acid_lid_tick(acid_lid_t *, uint32_t ms);
void acid_lid_release(acid_lid_t *);
