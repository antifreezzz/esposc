#include "pl_lid.h"
#include <string.h>

const char *const pl_lid_page[] = {"JAM", "MUTE", "PAT", "SCENE", "DRUMS", "NOTES", "FX", "USER"};
const char *const pl_lid_bank[] = {"FX", "SOUND", "MIX", "GRIDS", "MACRO", "USER"};
const char *const pl_lid_control[] = {"NEXT V",  "LAST",  "PLAY/STOP", "STOP", "PLAY",
                                      "TAP BPM", "OCT -", "OCT +",     "PANIC"};
const char *const pl_lid_drum[] = {"CRASH", "RIDE", "BELL",  "TOM 1", "TOM 3",   "TOM 6", "CLAP",  "RIM",
                                   "OPEN",  "KICK", "SNARE", "HAT",   "COWBELL", "TOM 2", "TOM 4", "TOM 5"};
const uint8_t pl_lid_midi[] = {49, 51, 53, 41, 45, 50, 39, 37, 46, 36, 38, 42, 56, 43, 47, 48};
static const uint8_t magic[4] = {'L', 'I', 'D', 1};

pl_lid_action_t pl_lid_menu(int k)
{
    return (pl_lid_action_t){.kind = k < 6 ? LC_KEY_PAGE : LC_BANK, .id = k % 6};
}

void pl_lid_init(pl_lid_config_t *c)
{
    memset(c, 0, sizeof *c);
    memcpy(c->magic, magic, sizeof magic);
    c->banks =
        (pl_lid_banks_t){.turn = {{{0, 11}, {8, 7}, {8, 15}},
                                  {{LC_FOLLOW, 2}, {LC_FOLLOW, 3}, {LC_FOLLOW, 4}},
                                  {{LC_BUS, 1}, {LC_BUS, 2}, {LC_BUS, 3}},
                                  {{12, 2}, {12, 3}, {12, 7}},
                                  {{15, 1}, {15, 2}, {15, 3}},
                                  {{0, 1}, {0, 9}, {0, 2}}},
                         .push = {{0, 1}, {LC_SYSTEM, LC_MASTER_BANK}, {LC_SYSTEM, LC_BPM}},
                         .click = {{LC_CTL, LC_NEXT, 0, 0, 0}, {LC_CTL, LC_LAST, 0, 0, 0}, {LC_CTL, LC_PLAY, 0, 0, 0}},
                         .hold = {1, LC_MENU, 3}};
    static const uint8_t tracks[] = {0, 1, 2, 3, 9, 8, 6, 10, 11, 4, 5, 7};
    static const pl_lid_target_t drum[8][3] = {
        {{0, 5}, {1, 4}, {1, 1}}, {{0, 8}, {1, 12}, {1, 10}}, {{0, 7}, {1, 9}, {1, 8}},  {{0, 6}, {1, 6}, {1, 7}},
        {{2, 5}, {2, 6}, {2, 7}}, {{3, 11}, {3, 3}, {3, 2}},  {{4, 11}, {4, 3}, {4, 2}}, {{5, 11}, {5, 3}, {5, 2}}};
    for (int k = 0; k < 12; k++) {
        int t = tracks[k];
        pl_lid_key_t *m = &c->key[1][k];
        m->action = (pl_lid_action_t){.kind = LC_MUTE, .id = t};
        if (t < 4)
            for (int j = 0; j < 3; j++)
                m->turn[j] = (pl_lid_target_t){14, 1 + t * 3 + j};
        else
            memcpy(m->turn, drum[t - 4], sizeof m->turn);
        c->key[2][k].action = (pl_lid_action_t){.kind = k < 8 ? LC_PAT : LC_TARGET,
                                                .id = k < 8    ? k
                                                      : k == 8 ? 4
                                                               : k - 9};
        c->key[3][k].action = k < 8    ? (pl_lid_action_t){.kind = LC_SCENE, .id = k}
                              : k == 8 ? (pl_lid_action_t){LC_HOLD, 12, 12, 0, 1}
                                       : (pl_lid_action_t){LC_HOLD, 8, 9, 0, k - 7};
        c->key[4][k].action = (pl_lid_action_t){.kind = LC_DRUM, .id = k};
        c->key[5][k].action = (pl_lid_action_t){.kind = LC_NOTE, .id = 9 - 3 * (k / 3) + k % 3};
        if (k >= 8) c->key[6][k] = c->key[3][k];
    }
    static const pl_lid_action_t effects[] = {
        {LC_HOLD, 0, 11, 0, 25}, {LC_HOLD, 0, 11, 0, 64}, {LC_HOLD, 0, 11, 0, 103}, {LC_HOLD, 0, 9, 0, 110},
        {LC_HOLD, 8, 7, 0, 90},  {LC_HOLD, 8, 15, 0, 98}, {LC_HOLD, 15, 1, 0, 127}, {LC_HOLD, 15, 2, 0, 127}};
    for (int k = 0; k < 8; k++)
        c->key[6][k].action = effects[k];
    pl_lid_key_t *jam = c->key[0];
    for (int k = 0; k < 3; k++) {
        jam[k] = c->key[3][k];
        jam[9 + k] = c->key[1][9 + k];
    }
    for (int k = 0; k < 2; k++) {
        jam[3 + k] = c->key[2][k];
        jam[6 + k] = c->key[1][k];
    }
    jam[5] = c->key[3][8];
    jam[8] = c->key[3][10];
}

int pl_lid_target_ok(pl_lid_target_t t)
{
    int p = t.page, e = t.enc;
    if (!e || e >= PL_KNOBS) return 0;
    if (p == LC_SYSTEM) return e <= LC_MORPH;
    if (p == LC_BUS || p == LC_SCREEN) return e <= 3;
    if (p == LC_FOLLOW || p == 6 || p == 7 || p == 10 || p == 11) return e >= 2;
    if (p == PL_PAGE_REVERB) return e <= PL_REVERB_KNOBS;
    if (p == PL_PAGE_PITCH) return e <= PL_PITCH_KNOBS;
    if (p >= PL_PAGE_MOD1 && p < PL_PAGE_MOD1 + 4) return e <= 12;
    return p < PL_USER_FIRST + PL_USER_PAGES;
}

static int action_ok(pl_lid_action_t a, int button)
{
    static const uint8_t counts[LC_ACTIONS] = {1, 12, 12, 8, 8, 16, 12, 5, LC_PAGES, LC_BANKS, LC_CONTROLS, 0, 0, 0, 7};
    if (a.kind >= LC_ACTIONS || (button && (a.kind == LC_HOLD || a.kind == LC_NOTE))) return 0;
    if (counts[a.kind]) return a.id < counts[a.kind];
    return a.hi <= 127 && a.lo <= 127 && a.id != LC_SYSTEM && pl_lid_target_ok((pl_lid_target_t){a.id, a.enc});
}

static int target_ok(pl_lid_target_t t)
{
    return (!t.page && !t.enc) || pl_lid_target_ok(t);
}

int pl_lid_valid(const pl_lid_config_t *c)
{
    const pl_lid_banks_t *b = &c->banks;
    if (memcmp(c->magic, magic, 4) || b->start_page >= LC_PAGES || b->start_bank >= LC_BANKS) return 0;
    for (int i = 0; i < 3; i++) {
        if (!action_ok(b->click[i], 1) || !target_ok(b->push[i]) || (b->hold[i] > LC_MENU && b->hold[i] != LC_NONE))
            return 0;
        for (int k = 0; k < LC_BANKS; k++)
            if (!target_ok(b->turn[k][i])) return 0;
    }
    for (int p = 0; p < LC_PAGES; p++)
        for (int k = 0; k < LC_KEYS; k++) {
            const pl_lid_key_t *key = &c->key[p][k];
            if (!action_ok(key->action, 0)) return 0;
            for (int i = 0; i < 3; i++)
                if (!target_ok(key->turn[i])) return 0;
        }
    return 1;
}

static size_t part_size(int i)
{
    size_t n = sizeof(pl_lid_config_t) - i * LC_PART_BYTES;
    return n < LC_PART_BYTES ? n : LC_PART_BYTES;
}

void pl_lid_pack(pl_lid_part_t *p, const pl_lid_config_t *c, uint8_t rev, int i)
{
    *p = (pl_lid_part_t){.rev = rev, .index = i};
    if (i >= 0 && i < LC_PARTS) memcpy(p->data, (const uint8_t *)c + i * LC_PART_BYTES, part_size(i));
}

int pl_lid_accept(pl_lid_sync_t *sync, const pl_lid_part_t *p)
{
    if (!p->rev || p->index >= LC_PARTS) return 0;
    if (sync->rev != p->rev) {
        sync->rev = p->rev;
        sync->count = 0;
    }
    if (p->index != sync->count) return 0;
    memcpy((uint8_t *)&sync->next + p->index * LC_PART_BYTES, p->data, part_size(p->index));
    if (++sync->count != LC_PARTS) return 0;
    if (pl_lid_valid(&sync->next)) return 1;
    sync->count = 0;
    return 0;
}
