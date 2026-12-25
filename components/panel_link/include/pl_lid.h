#pragma once
#include "pl_proto.h"
#include "pl_console.h"

// В конфигурации и протоколе только байты. Номер ручки внутренний, с единицы.
enum { LC_PAGES = 8, LC_BANKS = 6, LC_KEYS = 12, LC_ENCS = 3, LC_MENU = 8, LC_NONE = 255 };
enum {
    LC_OFF,
    LC_MUTE,
    LC_SOLO,
    LC_SCENE,
    LC_PAT,
    LC_DRUM,
    LC_NOTE,
    LC_TARGET,
    LC_KEY_PAGE,
    LC_BANK,
    LC_CTL,
    LC_HOLD,
    LC_SET,
    LC_TOGGLE,
    LC_NAV,
    LC_ACTIONS
};
enum { LC_NEXT, LC_LAST, LC_PLAY, LC_STOP, LC_START, LC_TAP, LC_OCT_DOWN, LC_OCT_UP, LC_PANIC, LC_CONTROLS };
enum { LC_FOLLOW = 32, LC_BUS, LC_SYSTEM, LC_SCREEN, LC_STEP };
enum { LC_CURSOR = 4 }; // четвёртая цель LC_STEP для мелодических дорожек
enum { LC_BPM = 1, LC_MASTER_BANK, LC_OCT, LC_VEL, LC_MORPH };
enum { LC_SELECT, LC_SELECT_BANK, LC_SELECT_TARGET, LC_CAPTURE, LC_CONTEXT, LC_CANCEL,
       LC_PIN, LC_AUTO, LC_LAUNCH, LC_MUTE_TRACK, LC_SOLO_TRACK, LC_SNAP, LC_RETURN, LC_GAME };
enum { LC_OK, LC_UNAVAILABLE, LC_EXT, LC_EMPTY, LC_NO_SEQ, LC_LOCK_FULL };
typedef struct {
    uint8_t page, enc;
} pl_lid_target_t;
typedef struct {
    uint8_t kind, id, enc, lo, hi;
} pl_lid_action_t;
typedef struct {
    pl_lid_action_t action;
    pl_lid_target_t turn[3];
} pl_lid_key_t;
typedef struct {
    pl_lid_target_t turn[LC_BANKS][3], push[3];
    pl_lid_action_t click[3];
    uint8_t hold[3], start_page, start_bank;
} pl_lid_banks_t;
typedef struct {
    uint8_t magic[4];
    pl_lid_key_t key[LC_PAGES][LC_KEYS];
    pl_lid_banks_t banks;
} pl_lid_config_t;

// Отдельная карта панели, не меняет формат профилей и UART.
typedef struct {
    pl_lid_target_t turn[LC_KEYS][LC_ENCS];
} pl_lid_hold_t;
extern const pl_lid_hold_t pl_lid_hold_default;
int pl_lid_hold_valid(const pl_lid_hold_t *h);
void pl_lid_hold_apply(pl_lid_config_t *dst, const pl_lid_config_t *base, const pl_lid_hold_t *h);

// Передача в теневую копию, затем атомарная смена карты между блоками.
enum { LC_PART_BYTES = 160, LC_PARTS = (sizeof(pl_lid_config_t) + LC_PART_BYTES - 1) / LC_PART_BYTES };
typedef struct {
    uint8_t rev, index, data[LC_PART_BYTES];
} pl_lid_part_t;
typedef struct {
    // LC_LAUNCH: arg = дорожка * 10 + команда (0..7, SONG 8, отмена 9).
    // LC_CONTEXT: follow 0 - только цели, 1 - AUTO, 2 - MAN.
    uint8_t op, arg, follow, layout, track, step, drum;
    pl_lid_target_t screen[3];
    uint8_t cursor_id;
    pl_game_sound_t sound;
} pl_lid_cmd_t;
typedef struct {
    uint8_t track, drum, step;
} pl_lid_focus_t;

enum { LC_EDITS = 16 };
typedef struct {
    uint8_t track, pat, step, drum, value;
} pl_lid_edit_t;
typedef struct {
    uint8_t rev, next, page, bank, layer, voice, target, octave, velocity, morph;
    uint8_t keys, keys_hi, buttons, muted, muted_hi, solo, capture, input, serial, error;
    uint8_t nav, nav_seq, changed, value, online, pat[5], pat_seq, bpm;
    pl_lid_target_t turn[3];
    // pins: бит 0 - клавиши, бит 1 - ручки. snap: 0 пусто, 1 готов, 2 ждём такт.
    // queued: 0 пусто, 1..8 паттерн, 9 SONG. Сначала V1..V4, затем ударка.
    uint8_t pins, manual, automatic, ext, snap, queued[5], overrides, drum_mute;
    pl_lid_focus_t focus[LC_ENCS];
    pl_lid_target_t readout;
    uint8_t readout_track;
    uint8_t cursor_id, cursor_step, cursor_seq;
    // Последние правки передаются вместе со счётчиком даже при объединении статусов.
    uint8_t step_seq, step_hi;
    pl_lid_edit_t edits[LC_EDITS];
    pl_game_pad_t game;
} pl_lid_state_t;

static inline uint16_t pl_lid_revision(const pl_lid_state_t *s)
{
    return (uint16_t)s->step_hi << 8 | s->step_seq;
}
typedef struct {
    pl_lid_config_t next;
    uint8_t rev, count;
} pl_lid_sync_t;

extern const char *const pl_lid_page[LC_PAGES], *const pl_lid_bank[LC_BANKS];
extern const char *const pl_lid_control[LC_CONTROLS], *const pl_lid_drum[16];
extern const uint8_t pl_lid_midi[16];
void pl_lid_init(pl_lid_config_t *c);
int pl_lid_valid(const pl_lid_config_t *c);
int pl_lid_target_ok(pl_lid_target_t t);
void pl_lid_pack(pl_lid_part_t *p, const pl_lid_config_t *c, uint8_t rev, int index);
int pl_lid_accept(pl_lid_sync_t *sync, const pl_lid_part_t *p);
pl_lid_action_t pl_lid_menu(int k);

// Поворот меняет только заголовок. Карта по удержанию и подсказка клавиши остаются отдельными.
enum { LC_QUIET, LC_READOUT, LC_HINT, LC_PREVIEW };
int pl_lid_feedback(const pl_lid_state_t *s, int recent, uint32_t button_ms);
