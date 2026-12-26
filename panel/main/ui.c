#include "ui.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "display.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "link.h"
#include "pl_drum.h"
#include "pl_gesture.h"
#include "pl_ia.h"
#include "pl_labels.h"
#include "pl_mix.h"
#include "pl_mod.h"
#include "pl_nav.h"
#include "pl_pick.h"
#include "pl_preset.h"
#include "pl_preset_ui.h"
#include "pl_qmod.h"
#include "pl_seq_ui.h"
#include "pl_sys_ui.h"
#include "pl_view.h"
#include "pstore.h"
#include "sys_cfg.h"
#include "ui_priv.h"
#include "ui_lid.h"
#include "ui_console.h"
#include "pl_live.h"

// Каркас по инструментам: шапка 40 px (группа и сводка, PLAY с темпом, режим, загрузка ядер),
// полоса вкладок 36 px, рабочая область 356 px (у PERF без вкладок - 392 px), док 48 px внизу.
// Шапка, вкладки, док и сетка выбора рисуются сами в LV_EVENT_DRAW_MAIN без россыпи объектов LVGL.

#define W UI_W
#define TOP_H UI_TOP_H
#define WORK_Y UI_WORK_Y
#define WORK_H UI_WORK_H
#define DOCK_Y (W - PL_IA_DOCK_H)
#define RING_DY UI_RING_DY
#define KNOB_D 48   // дуга внутри карточки 150x66
#define BIG_BOX 244 // круглый диск подложки под большую дугу в центре
#define BIG_D 210   // большая дуга захваченной ручки
#define KNOBS 15    // энкодеры 2..16 (ячейки 0..14)
#define DRUM_H 40   // полоса барабанов под вкладками (SOUND и SEQ)
#define DRUM_CARDS PL_DRUM_CARDS // карточек на SOUND: 3 столбца по 4 ряда
#define FLASH_MS 150
#define LOAD_STALE_MS 2000

enum { DRTAB_SOUND, DRTAB_SEQ, DRTAB_MIX };

enum { OVL_NONE, OVL_VAL, OVL_MOD, OVL_USER, OVL_ROUTE, OVL_QMOD, OVL_PROJ, OVL_PATCH, OVL_MODE, OVL_MORPH, OVL_SUB, OVL_KIT, OVL_SYS }; // OVL_SUB - подэкран REVERB или PITCH

typedef struct {
    lv_obj_t *card, *arc, *val, *name, *sub, *pdot, *empty_dot;
    int v, held, grabbed, kind, lit; // нарисовано
    int eff, eff_x, eff_y;           // действующее значение и его точка на дуге, -1 - ручка не цель
    char pill[12]; // подпись кнопки переключателя или триггера (рисует card_draw, без объектов LVGL)
    int lo, hi, bipolar;
    uint32_t color, src_color;
    char srcs[12]; // страница-источник (MIX, своя страница), "" - нет
    char lab[20];  // подпись карточки, "" - пустой слот
} knob_t;

static struct {
    int group;              // открытая группа дока PL_GRP_*
    int tab[PL_GROUPS];     // последняя открытая вкладка каждой группы
    int user;               // активная страница MACRO 0..5
    int mod;                // активный модулятор 0..3 во вкладке FX -> MOD
    int route_idx;          // для OVL_ROUTE: голос 0..3 (V1..V4)
    int qm_vp, qm_venc;     // ручка экрана, из которой открыт OVL_QMOD
    int qm_tp, qm_te;       // модулируемая цель (tpage, tenc) для OVL_QMOD
    int qm_mod;             // выбранный модулятор 0..3 в OVL_QMOD
    int qm_drag, qm_sent;   // активный ползунок в OVL_QMOD
    int mod_arm;            // однопальцевый режим "+MOD": следующий тап по ручке открывает OVL_QMOD
    int cur_proj;           // активный проект 0..15 или -1
    int patch_voice;        // голос 0..3 для OVL_PATCH
    int proj_init_arm;      // подтверждение сброса INIT -> SURE?
    uint32_t proj_init_until;
    int proj_dlg;           // открытый диалог PL_PROJ_DLG_*
    int proj_target;        // слот, к которому относится диалог
    int proj_ui_rev;        // серийник отрисовки сетки проектов и диалога
    char ovl_msg[28];       // вспышка над сеткой пресетов (SAVED P03, NO SYNTH LINK)
    int ovl_msg_ok;
    uint32_t ovl_msg_until;
    pl_proj_sync_t psync;
    pl_kit_sync_t ksync;
    int page;               // открытая страница ручек (0..PL_VIEW_PAGES-1)
    int drum_pg;            // страница карточек SOUND у барабана с > 12 ручками (TOMS, RIM, BELL): 0 или 1
    int drum;               // выбранный барабан 0..7 на вкладках DRUMS SOUND/SEQ
    int drawn_drum;         // нарисованный выбор в полосе барабанов
    int drum_layout;        // раскладка карточек: 0 - обычная, 1+drum - SOUND, -1 - ещё не раскладывали
    int dish;               // 1 - на странице с чашкой открыт экран чашки вместо карточек
    int draw_view;          // 1 - на голосе с типом DRAW открыт редактор 2D-вейвтейбла вместо карточек
    int drums_grids_view;   // DRUMS/SEQ: 0 - шаги секвенсера ударки, 1 - экран Grids (генератор)
    int overlay;            // OVL_* поверх экрана
    int sub;                // страница подэкрана OVL_SUB: PL_PAGE_REVERB, PL_PAGE_PITCH
    int val_back;           // куда вернуться из сетки значений OVL_VAL: OVL_NONE или OVL_SUB
    int focused, focus;
    int grab;               // индекс ручки 0..14 или -1
    pl_press_t press;
    pl_turn_t turn;
    pl_edit_t ed;
    int sent;
    int play_touch, bpm_drag, bpm0;
    int nav_touch; // касание переключило экран по нажатию: до отпускания оно больше ничего не делает
    uint8_t xy_view; // бит своей страницы: вместо сетки XY-пэд
    lv_obj_t *bar, *tabs, *dock, *grid, *pick, *qmod_btn, *learn_btn, *drum_bar;
    knob_t knob[KNOBS];
    lv_obj_t *big_box, *big, *big_val, *big_name, *big_sub, *bsp_mark;
    uint32_t big_color;
    int big_sym, drawn_grab, drawn_qmod_btn;
    lv_obj_t *toast, *toast_name, *toast_val;
    lv_obj_t *chip_page[PL_TARGETS], *chip_val[PL_TARGETS];
    uint32_t toast_color;
    char readout_name[40], readout_value[24];
    int pick_page, pick_enc, pick_tp, pick_te;
    int drawn_tabs, drawn_dock, drawn_pick;
    char drawn_bar[96];
    char qm_act[16];
    char prj_btn[8];
    int flash_cell;
    uint32_t flash_until, now;
    int sys_bl_drag, sys_bl_val, sys_ota_hold, sys_agent_hold;
    uint32_t sys_ota_t0, sys_agent_t0;
} u;

static const pl_model_t *pick_m; // модель для отрисовки в событиях LV_EVENT_DRAW_MAIN

lv_obj_t *ui_label(lv_obj_t *parent, const lv_font_t *font, uint32_t color)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_label_set_text(l, "");
    return l;
}

lv_obj_t *ui_box(lv_obj_t *parent, int x, int y, int w, int h, uint32_t bg)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_bg_color(o, lv_color_hex(bg), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_clickable(o, false);
    lv_obj_set_scrollable(o, false);
    return o;
}

static lv_obj_t *arc(lv_obj_t *parent, int d, int width)
{
    lv_obj_t *a = lv_arc_create(parent);
    lv_obj_set_size(a, d, d);
    lv_arc_set_bg_angles(a, 135, 45);
    lv_obj_remove_style(a, NULL, LV_PART_KNOB);
    lv_obj_set_clickable(a, false);
    lv_obj_set_style_arc_width(a, width, LV_PART_MAIN);
    lv_obj_set_style_arc_width(a, width, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(a, lv_color_hex(C_TRACK), LV_PART_MAIN);
    lv_obj_set_style_arc_color(a, lv_color_hex(C_ACCENT), LV_PART_INDICATOR);
    lv_obj_set_style_pad_all(a, 0, 0);
    return a;
}

void ui_show(lv_obj_t *o, int on)
{
    if (lv_obj_is_hidden(o) == !!on) {
        lv_obj_set_hidden(o, !on);
    }
}

void ui_text(lv_obj_t *l, const char *s)
{
    if (strcmp(lv_label_get_text(l), s) != 0) {
        lv_label_set_text(l, s);
    }
}

static int is_user(int page)
{
    return page >= PL_USER_FIRST && page < PL_USER_FIRST + PL_USER_PAGES;
}

static int is_mod(int page)
{
    return page >= PL_PAGE_MOD1 && page < PL_PAGE_MOD1 + PL_MOD_PAGES;
}

static int editing(void)
{
    return u.ed.state != PL_EDIT_OFF;
}

static int overlay_on(void)
{
    return editing() || u.overlay != OVL_NONE || us_picking() || ud_picking();
}

static int bar_kind(void)
{
    return overlay_on() ? PL_BAR_OVERLAY : PL_BAR_MAIN;
}

static const pl_tab_t *cur_tab(void);

static uint32_t group_color(int g)
{
    switch (g) {
    case PL_GRP_DRUMS: return pl_page_color(1);
    case PL_GRP_V1: return pl_page_color(PL_PAGE_SYNTH1);
    case PL_GRP_V2: return pl_page_color(PL_PAGE_SYNTH1 + 1);
    case PL_GRP_V3: return pl_page_color(PL_PAGE_LAYER1);
    case PL_GRP_V4: return pl_page_color(PL_PAGE_LAYER1 + 1);
    case PL_GRP_FX: {
        const pl_tab_t *t = cur_tab();
        return g == u.group && t && t->kind == PL_TAB_MOD ? C_MOD : pl_page_color(8);
    }
    default: return C_TEXT;
    }
}

static const pl_tab_t *cur_tab(void)
{
    return pl_ia_tab(u.group, u.tab[u.group]);
}

// На экране XY-пэд вместо сетки: вкладка USER с видом XY, не в оверлее.
static int xy_on(void)
{
    const pl_tab_t *t = cur_tab();
    return !overlay_on() && t && t->kind == PL_TAB_USER && (u.xy_view >> u.user & 1);
}

static int view_page(void)
{
    return u.ed.state == PL_EDIT_PICK_KNOB ? u.ed.page : u.overlay == OVL_SUB ? u.sub : u.page;
}

// Вкладки барабанов: 0 SOUND, 1 SEQ (Grids), 2 MIX.
static int drum_tab(void)
{
    return u.group == PL_GRP_DRUMS ? u.tab[PL_GRP_DRUMS] : -1;
}

static int drums_sound_tab(void)
{
    return drum_tab() == DRTAB_SOUND;
}

static int drums_strip_on(void)
{
    // В виде STEPS полоса нужна (выбор барабана), в GRIDS - перекрыла бы верхний ряд.
    return drum_tab() == DRTAB_SOUND || (drum_tab() == DRTAB_SEQ && !u.drums_grids_view && !ud_picking());
}

// Сетка SOUND показывает ручки выбранного барабана, остальные виды - страницу как раньше.
static int in_drums_sound_view(void)
{
    return drums_sound_tab() && !overlay_on() && !u.dish;
}

// Страница и энкодер карточки слота 0..14 на текущем экране: 1 - слот есть.
static int view_slot(int slot, int *page, int *enc)
{
    if (slot < 0 || slot >= KNOBS) {
        return 0;
    }
    if (in_drums_sound_view()) {
        return pl_drum_page_knob(u.drum, u.drum_pg, slot, page, enc);
    }
    *page = view_page();
    *enc = slot + 1;
    return 1;
}

// Ячейка сетки: на SOUND карточки сдвинуты вниз на полосу барабанов.
static int cell_at(int x, int y)
{
    return pl_grid_cell(x, y - (in_drums_sound_view() ? DRUM_H : 0));
}

static void drum_rect(int drum, int *x0, int *x1)
{
    *x0 = W * drum / PL_DRUMS;
    *x1 = W * (drum + 1) / PL_DRUMS;
}

static int drum_at(int x)
{
    return x >= 0 && x < W ? x * PL_DRUMS / W : -1;
}

// Какие кнопки действий стоят правее вкладок у открытой вкладки (до четырёх).
static int tab_actions(const pl_model_t *m, const char *acts[4], int on[4])
{
    const pl_tab_t *t = cur_tab();
    if (!t || !pl_ia_tabs(u.group)) {
        return 0;
    }
    if (t->kind == PL_TAB_USER) {
        acts[0] = "XY", on[0] = (u.xy_view >> u.user & 1) != 0;
        if (m && (m->user_have >> u.user & 1)) {
            acts[1] = "EDIT", on[1] = 0;
            return 2;
        }
        return 1;
    }
    if (t->kind == PL_TAB_MOD) {
        acts[0] = "M-", on[0] = 0;
        acts[1] = "M+", on[1] = 0;
        return 2;
    }
    if (!u.dish && u.group == PL_GRP_DRUMS && drum_tab() == DRTAB_SEQ) {
        acts[0] = "GRIDS GEN";
        on[0] = 0;
        acts[1] = u.drums_grids_view ? "STEPS" : "GRIDS";
        on[1] = u.drums_grids_view;
        return 2;
    }
    if (u.dish || u.draw_view) {
        acts[0] = "KNOBS", on[0] = 0;
        return 1;
    }
    if (u.group >= PL_GRP_V1 && u.group <= PL_GRP_V4) {
        if (t->kind == PL_TAB_SEQ) {
            acts[0] = "ROUTE", on[0] = 0;
            return 1;
        }
        int count = pl_view_voice_actions(m, t->page, acts);
        for (int i = 0; i < count; i++) on[i] = i == count - 1 && u.mod_arm;
        return count;
    }
    int n = 0;
    if (t->kind == PL_TAB_PAGE && m && pl_view_dish(m, t->page)) {
        acts[n] = "DISH", on[n] = 0;
        n++;
    }
    if (u.group == PL_GRP_DRUMS && (drum_tab() == DRTAB_SOUND || drum_tab() == DRTAB_MIX)) {
        acts[n] = "KIT", on[n] = 0;
        n++;
    }
    if ((u.group == PL_GRP_FX && t->page == 8) ||
        (u.group == PL_GRP_DRUMS && drum_tab() == DRTAB_SOUND && t->kind == PL_TAB_PAGE)) {
        acts[n] = "+MOD", on[n] = u.mod_arm;
        n++;
    }
    return n;
}

static void draw_pill(lv_layer_t *layer, const lv_area_t *a, const char *text, int on, uint32_t c, int radius)
{
    lv_draw_fill_dsc_t f;
    lv_draw_fill_dsc_init(&f);
    f.radius = radius;
    f.color = lv_color_hex(C_TILE);
    lv_draw_fill(layer, &f, a);
    lv_draw_border_dsc_t b;
    lv_draw_border_dsc_init(&b);
    b.radius = radius;
    b.width = on ? 2 : 1;
    b.color = lv_color_hex(on ? c : C_TILE_BRD);
    lv_draw_border(layer, &b, a);
    lv_draw_label_dsc_t l;
    lv_draw_label_dsc_init(&l);
    l.font = &bc_17;
    l.align = LV_TEXT_ALIGN_CENTER;
    l.text = text;
    l.text_local = 1;
    l.color = lv_color_hex(on ? c : C_TEXT);
    lv_area_t ta = {a->x1 + 2, a->y1 + (a->y2 - a->y1 + 1 - 16) / 2, a->x2 - 2, a->y2};
    lv_draw_label(layer, &l, &ta);
}

// Короткая метка маршрута голоса для шапки и списков.
static void route_tag(int mode, int target, char buf[12])
{
    static const char *const NAME[PL_ROUTES] = {"LYR", "LYR", "DUO", "POLY"};
    if (mode <= PL_ROUTE_OWN || mode >= PL_ROUTES) {
        snprintf(buf, 12, "OWN");
    } else {
        snprintf(buf, 12, "%s V%d", NAME[mode], target + 1);
    }
}

// Варианты OVL_ROUTE для голоса voice: OWN и LAYER/DUO/POLY на каждый голос в OWN (кроме себя).
typedef struct {
    uint8_t mode, target;
} route_opt_t;

static int route_options(const pl_model_t *m, int voice, route_opt_t out[1 + 4 * PL_VOICES])
{
    int n = 0;
    int was = pl_model_poly_plan(m, voice, 0);
    int sp = voice < 2 ? PL_PAGE_SYNTH1 + voice : PL_PAGE_LAYER1 + voice - 2;
    int built_in = m->raw[sp][1] == PL_TYPE_POLY_VA || m->raw[sp][1] == PL_TYPE_POLY_EP;
    if (was < 0 || built_in) out[n++] = (route_opt_t){PL_ROUTE_OWN, (uint8_t)voice};
    if (was >= 0 && (!built_in || was)) {
        for (int count = 1; count <= PL_VOICES; count++) {
            if (pl_model_poly_plan(m, voice, count) >= 0)
                out[n++] = (route_opt_t){PL_ROUTES, (uint8_t)count};
        }
    }
    for (int t = 0; t < PL_VOICES; t++) {
        if (t == voice || m->route[t].mode != PL_ROUTE_OWN) {
            continue;
        }
        out[n++] = (route_opt_t){PL_ROUTE_LAYER, (uint8_t)t};
        out[n++] = (route_opt_t){PL_ROUTE_DUO, (uint8_t)t};
        out[n++] = (route_opt_t){PL_ROUTE_POLY, (uint8_t)t};
    }
    return n;
}

// Заголовок и сводка в основной шапке: имя группы и что внутри (тип синта, маршрут, модель ударки, дилэй, макро, мод).
static void main_title(const pl_model_t *m, const char **title, char sub[24])
{
    sub[0] = 0;
    const pl_tab_t *t = cur_tab();
    if (u.group >= PL_GRP_V1 && u.group <= PL_GRP_V4) {
        int v = u.group - PL_GRP_V1;
        *title = pl_ia_group_name(u.group);
        int sp = v < 2 ? PL_PAGE_SYNTH1 + v : PL_PAGE_LAYER1 + (v - 2);
        if (m && m->have) {
            char tmp[24]; // сводка пишет в свой буфер: источник и приёмник snprintf не пересекаются
            const char *type = pl_page_summary(sp, m->raw[sp], tmp);
            int mode = m->route[v].mode;
            if (mode != PL_ROUTE_OWN) {
                char rtag[12];
                route_tag(mode, m->route[v].target, rtag);
                if (m->raw[sp][1] == PL_TYPE_OFF) {
                    snprintf(sub, 24, "OFF - %s", rtag);
                } else {
                    snprintf(sub, 24, "%.11s - %.7s", type, rtag);
                }
            } else if (m->raw[sp][1] == PL_TYPE_OFF) {
                snprintf(sub, 24, "OFF");
            } else {
                int mask = pl_model_poly_plan(m, v, 0);
                if (m->raw[sp][1] == PL_TYPE_POLY_VA || m->raw[sp][1] == PL_TYPE_POLY_EP)
                    snprintf(sub, 24, "%.13s / 6 NOTES", type);
                else if (mask > 0) snprintf(sub, 24, "%.12s / POLY %d", type, 1 + __builtin_popcount(mask));
                else snprintf(sub, 24, "%s", type);
            }
        }
        return;
    }
    *title = t && t->kind == PL_TAB_MOD ? "MOD" : pl_ia_group_name(u.group);
    if (!m || !t) {
        return;
    }
    if (t->kind == PL_TAB_MOD && (m->mod_have >> u.mod & 1)) {
        const uint8_t *raw = pl_model_raw(m, u.page);
        char a[12], b[12];
        snprintf(sub, 24, "M%d %s %s", u.mod + 1, pl_value_text(u.page, 1, raw[1], raw, a),
                 pl_value_text(u.page, 4, raw[4], raw, b));
    } else if (t->kind == PL_TAB_USER) {
        snprintf(sub, 24, "MACRO U%d", u.user + 1);
    } else if (m->have) {
        int sp = t->page < PL_PAGES ? t->page : 1;
        char tmp[24];
        snprintf(sub, 24, "%s", pl_page_summary(sp, m->raw[sp], tmp));
    }
}

static int ovl_msg_on(void)
{
    return u.ovl_msg[0] && (int32_t)(u.ovl_msg_until - u.now) > 0;
}

static void overlay_title(const pl_model_t *m, char nav[40], uint32_t *nc, const char **act)
{
    static const char *const STEP[] = {"", "EDIT: TAP A KNOB", "TARGETS", "PICK PAGE", "PICK KNOB", "RANGE"};
    *nc = C_ACCENT;
    *act = "";
    if (editing()) {
        snprintf(nav, 40, "%s", STEP[u.ed.state]);
        if (u.ed.state == PL_EDIT_TARGETS) {
            if (u.ed.mod) {
                snprintf(nav, 40, "M%d TARGETS", u.ed.up + 1);
            } else {
                snprintf(nav, 40, "E%d TARGETS", u.ed.enc + 1);
            }
        } else if (u.ed.state == PL_EDIT_PICK_KNOB) {
            snprintf(nav, 40, "PICK: %s", pl_page_name(u.ed.page));
        }
        *act = u.ed.state == PL_EDIT_SLOTS ? "DONE" : "BACK";
    } else if (u.overlay == OVL_VAL && m) {
        pl_cell_t c;
        pl_view_cell(m, u.pick_page, u.pick_enc, &c);
        snprintf(nav, 40, "%s / %s", pl_view_page_name(u.pick_page), c.label ? c.label : "?");
        *nc = pl_view_page_color(u.pick_page);
    } else if (u.overlay == OVL_USER) {
        snprintf(nav, 40, "MACRO");
        *nc = C_ACCENT;
    } else if (u.overlay == OVL_MOD) {
        snprintf(nav, 40, "MODULATOR");
        *nc = C_MOD;
    } else if (u.overlay == OVL_ROUTE) {
        snprintf(nav, 40, "V%d ROUTE", (u.route_idx & 3) + 1);
        *nc = group_color(PL_GRP_V1 + (u.route_idx & 3));
    } else if (u.overlay == OVL_QMOD && m) {
        pl_cell_t c;
        pl_view_cell(m, u.qm_tp, u.qm_te, &c);
        snprintf(nav, 40, "%.12s / %.14s", pl_view_page_name(u.qm_tp), c.label ? c.label : "?");
        *nc = C_MOD;
        snprintf(u.qm_act, sizeof u.qm_act, "M%u PAGE", (unsigned)(u.qm_mod & 3) + 1);
        *act = u.qm_act;
    } else if (u.overlay == OVL_PROJ) {
        if (ovl_msg_on()) {
            snprintf(nav, 40, "%s", u.ovl_msg);
            *nc = u.ovl_msg_ok ? C_OK : C_WARN;
        } else if (u.cur_proj >= 0 && u.cur_proj < PL_PROJ_SLOTS) {
            snprintf(nav, 40, "P%02u TAP=LOAD HOLD=SAVE", (unsigned)(u.cur_proj & 15) + 1);
            *nc = C_ACCENT;
        } else {
            snprintf(nav, 40, "PRJ TAP=LOAD HOLD=SAVE");
            *nc = C_ACCENT;
        }
        *act = (u.proj_init_arm && (int32_t)(u.proj_init_until - u.now) > 0) ? "SURE?" : "INIT";
    } else if (u.overlay == OVL_PATCH) {
        if (ovl_msg_on()) {
            snprintf(nav, 40, "%s", u.ovl_msg);
            *nc = u.ovl_msg_ok ? C_OK : C_WARN;
        } else {
            snprintf(nav, 40, "V%u TAP=LOAD HOLD=SAVE", (unsigned)(u.patch_voice & 3) + 1);
            *nc = group_color(PL_GRP_V1 + (u.patch_voice & 3));
        }
    } else if (u.overlay == OVL_KIT) {
        if (ovl_msg_on()) {
            snprintf(nav, 40, "%s", u.ovl_msg);
            *nc = u.ovl_msg_ok ? C_OK : C_WARN;
        } else {
            snprintf(nav, 40, "KITS TAP=LOAD HOLD=SAVE");
            *nc = group_color(PL_GRP_DRUMS);
        }
    } else if (u.overlay == OVL_MODE) {
        snprintf(nav, 40, "MODE");
        *nc = C_TEXT;
    } else if (u.overlay == OVL_MORPH) {
        snprintf(nav, 40, "SCENE MORPH");
        *nc = C_ACCENT;
    } else if (u.overlay == OVL_SUB) {
        snprintf(nav, 40, "%s", pl_view_page_name(u.sub));
        *nc = pl_view_page_color(u.sub);
    } else if (u.overlay == OVL_SYS) {
        snprintf(nav, 40, "SETTINGS");
        *act = "CONTROLS";
        *nc = C_ACCENT;
    } else {
        snprintf(nav, 40, "%s", ud_picking() ? "DRUM SEQ" : "SEQ");
        *nc = group_color(u.group);
    }
}

static int seq_running(const pl_model_t *m)
{
    if (m) for (int s = 0; s < PL_SEQ_SYNTHS; s++) if ((m->seq_have >> s & 1) && m->seq[s].run) return 1;
    if (m && m->dseq_have && m->dseq.run) return 1;
    return 0;
}

static int current_tempo(const pl_model_t *m, int *ext)
{
    *ext = 0;
    if (!m) {
        return 0;
    }
    int dump = (m->seq_have & 1) ? m->seq[0].bpm : (m->seq_have & 2) ? m->seq[1].bpm : 0;
    int pos = m->seq_pos[0].bpm ? m->seq_pos[0].bpm : m->seq_pos[1].bpm;
    if (u.bpm_drag && dump > 0) {
        return dump;
    }
    int bpm = pl_nav_tempo(dump, pos, ext);
    *ext = ul_state()->ext;
    return *ext ? bpm : dump;
}

// Для физических регуляторов используем только свободную часть шапки.
static void draw_readout(lv_layer_t *layer, lv_draw_label_dsc_t *l, int x0, int x1)
{
    l->align = LV_TEXT_ALIGN_LEFT;
    l->font = &bc_15;
    l->color = lv_color_hex(C_TEXT);
    l->text = u.readout_name;
    lv_area_t name = {x0, 2, x1 - 1, 17};
    lv_draw_label(layer, l, &name);
    l->font = &bc_17;
    l->color = lv_color_hex(C_BSP);
    l->text = u.readout_value;
    lv_area_t value = {x0, 19, x1 - 1, TOP_H - 2};
    lv_draw_label(layer, l, &value);
}

static void bar_draw(lv_event_t *e)
{
    const pl_model_t *m = pick_m;
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_draw_fill_dsc_t f;
    lv_draw_fill_dsc_init(&f);
    f.color = lv_color_hex(C_TILE_BRD);
    lv_area_t line = {0, TOP_H - 1, W - 1, TOP_H - 1};
    lv_draw_fill(layer, &f, &line);

    lv_draw_label_dsc_t l;
    lv_draw_label_dsc_init(&l);
    l.text_local = 1;

    if (bar_kind() == PL_BAR_OVERLAY) {
        char nav[40];
        uint32_t nc;
        const char *act;
        overlay_title(m, nav, &nc, &act);
        int x0, x1;
        pl_nav_rect(PL_BAR_OVERLAY, PL_NAV_CLOSE, &x0, &x1);
        lv_area_t ca = {x0, 5, x1 - 1, TOP_H - 6};
        draw_pill(layer, &ca, u.overlay == OVL_SUB ? UI_SYM_CLOSE " BACK" : UI_SYM_CLOSE " CLOSE", 0, 0, 8);
        if (act[0]) {
            pl_nav_rect(PL_BAR_OVERLAY, PL_NAV_ACTION, &x0, &x1);
            lv_area_t aa = {x0, 5, x1 - 1, TOP_H - 6};
            draw_pill(layer, &aa, act, 0, 0, 8);
        }
        pl_nav_title(PL_BAR_OVERLAY, &x0, &x1);
        if (u.readout_name[0]) {
            draw_readout(layer, &l, x0, x1);
            return;
        }
        l.font = &bc_22;
        l.align = LV_TEXT_ALIGN_CENTER;
        l.color = lv_color_hex(nc);
        l.text = nav;
        lv_area_t ta = {x0, 8, x1 - 1, TOP_H - 1};
        lv_draw_label(layer, &l, &ta);
        lv_point_t sz;
        lv_text_get_size(&sz, nav, &bc_22, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        if (sz.x > 0) {
            int cx = (x0 + x1) / 2;
            f.color = lv_color_hex(nc);
            f.radius = 2;
            lv_area_t ul = {cx - sz.x / 2, TOP_H - 4, cx + sz.x / 2, TOP_H - 2};
            lv_draw_fill(layer, &f, &ul);
        }
        return;
    }

    const char *title;
    char sub[24];
    int t0, t1;
    pl_nav_title(PL_BAR_MAIN, &t0, &t1);
    main_title(m, &title, sub);
    int lx, rx;
    pl_nav_rect(PL_BAR_MAIN, PL_NAV_LID, &lx, &rx);
    lv_area_t lid = {lx, 6, rx - 1, TOP_H - 7};
    draw_pill(layer, &lid, ul_page(), 1, C_ACCENT, 8);
    if (u.readout_name[0]) {
        draw_readout(layer, &l, t0, t1);
    } else {
        l.font = &bc_22;
        l.align = LV_TEXT_ALIGN_LEFT;
        l.color = lv_color_hex(group_color(u.group));
        l.text = title;
        lv_area_t ta = {t0, 8, t1 - 1, TOP_H - 1};
        lv_draw_label(layer, &l, &ta);
        if (sub[0]) {
            lv_point_t sz;
            lv_text_get_size(&sz, title, &bc_22, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
            l.font = &bc_17;
            l.color = lv_color_hex(C_DIM);
            l.text = sub;
            lv_area_t sa = {t0 + sz.x + 8, 11, t1 - 1, TOP_H - 1};
            if (sa.x1 < sa.x2) lv_draw_label(layer, &l, &sa);
        }
    }

    int px0, px1;
    pl_nav_rect(PL_BAR_MAIN, PL_NAV_PROJ, &px0, &px1);
    lv_area_t pja = {px0, 6, px1 - 1, TOP_H - 7};
    int syncing = pl_proj_sync_active(&u.psync);
    if (u.cur_proj >= 0 && u.cur_proj < PL_PROJ_SLOTS) {
        snprintf(u.prj_btn, sizeof u.prj_btn, "P%02u", (unsigned)(u.cur_proj & 15) + 1);
    } else {
        snprintf(u.prj_btn, sizeof u.prj_btn, "PRJ");
    }
    draw_pill(layer, &pja, u.prj_btn, u.cur_proj >= 0 || syncing, C_ACCENT, 8);

    // Плашка PLAY с треугольником/квадратом и темпом.
    int x0, x1, ext = 0;
    pl_nav_rect(PL_BAR_MAIN, PL_NAV_PLAY, &x0, &x1);
    int run = seq_running(m), bpm = current_tempo(m, &ext);
    lv_area_t pa = {x0, 6, x1 - 1, TOP_H - 7};
    lv_draw_border_dsc_t b;
    lv_draw_border_dsc_init(&b);
    b.radius = 8;
    l.font = &bc_17;
    l.align = LV_TEXT_ALIGN_CENTER;
    if (m && m->demo == PL_DEMO_DRONE) {
        draw_pill(layer, &pa, "BUS", 1, C_ACCENT, 8);
    } else {
        f.radius = 8;
        f.color = lv_color_hex(C_TILE);
        lv_draw_fill(layer, &f, &pa);
        b.width = u.bpm_drag ? 2 : 1;
        b.color = lv_color_hex(u.bpm_drag ? C_ACCENT : run ? C_OK : C_TILE_BRD);
        lv_draw_border(layer, &b, &pa);
        if (run) {
            lv_draw_triangle_dsc_t tri;
            lv_draw_triangle_dsc_init(&tri);
            tri.color = lv_color_hex(C_OK);
            tri.p[0] = (lv_point_precise_t){x0 + 10, 13};
            tri.p[1] = (lv_point_precise_t){x0 + 10, 25};
            tri.p[2] = (lv_point_precise_t){x0 + 21, 19};
            lv_draw_triangle(layer, &tri);
        } else {
            f.radius = 2;
            f.color = lv_color_hex(C_DIM);
            lv_area_t sq = {x0 + 10, 14, x0 + 19, 23};
            lv_draw_fill(layer, &f, &sq);
        }
        char bpm_buf[12];
        snprintf(bpm_buf, sizeof bpm_buf, bpm > 0 ? "%d" : "-", bpm);
        l.color = lv_color_hex(u.bpm_drag ? C_ACCENT : ext ? C_BSP : C_TEXT);
        l.text = bpm_buf;
        lv_area_t ba = {x0 + 24, 11, x1 - 3, TOP_H - 7};
        lv_draw_label(layer, &l, &ba);
    }

    // Плашка режима с цветом статуса.
    pl_nav_rect(PL_BAR_MAIN, PL_NAV_MODE, &x0, &x1);
    lv_area_t ma = {x0, 6, x1 - 1, TOP_H - 7};
    f.radius = 8;
    f.color = lv_color_hex(C_TILE);
    lv_draw_fill(layer, &f, &ma);
    b.width = 1;
    b.color = lv_color_hex(C_TILE_BRD);
    lv_draw_border(layer, &b, &ma);
    int linked = m && pl_model_linked(m, u.now);
    const char *st = m ? pl_view_status(m, linked) : "NO LINK";
    uint32_t sc = !linked ? C_BAD : m->mode || m->demo >= PL_DEMO_DRONE ? C_OK : C_WARN;
    l.color = lv_color_hex(sc);
    l.text = st;
    lv_area_t sta = {x0 + 2, 11, x1 - 3, TOP_H - 7};
    lv_draw_label(layer, &l, &sta);

    // Подробная нагрузка - в SYS, предупреждение всегда видно.
    int sx0, sx1;
    pl_nav_rect(PL_BAR_MAIN,PL_NAV_SYS,&sx0,&sx1);
    lv_area_t sys={sx0,6,sx1-1,TOP_H-7};
    int status = m && m->have_load && u.now-m->load_ms <= LOAD_STALE_MS ? pl_load_status(&m->load) : PL_CPU_OK;
    const char *notice[] = {ext ? "EXT" : "INT", "PEAK", "HIGH", "GUARD", "DROP"};
    uint32_t color = status >= PL_CPU_GUARD ? C_BAD : status ? C_WARN : ext ? C_BSP : C_DIM;
    draw_pill(layer, &sys, notice[status], 1, color, 8);
}

static void tabs_draw(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t base;
    lv_obj_get_coords(u.tabs, &base);
    lv_draw_fill_dsc_t f;
    lv_draw_fill_dsc_init(&f);
    f.color = lv_color_hex(C_TILE_BRD);
    lv_area_t line = {base.x1, base.y2, base.x2, base.y2};
    lv_draw_fill(layer, &f, &line);

    uint32_t pc = group_color(u.group);
    int ntabs = pl_ia_tabs(u.group);
    lv_draw_label_dsc_t l;
    lv_draw_label_dsc_init(&l);
    l.text_local = 1;
    for (int t = 0; t < ntabs; t++) {
        int x0, x1;
        pl_ia_tab_rect(u.group, t, &x0, &x1);
        const pl_tab_t *tab = pl_ia_tab(u.group, t);
        int on = t == u.tab[u.group];
        int sub = tab->kind == PL_TAB_MOD ? u.mod : u.user;
        int bsp = pl_ia_tab_bsp(u.group, t, sub);
        if (u.group == PL_GRP_DRUMS && t == DRTAB_SOUND) {
            bsp = pl_drum_page(u.drum); // страница на BSP - у выбранного барабана
        }
        if (bsp >= 0) {
            char num[16];
            snprintf(num, sizeof num, "%d", bsp);
            lv_point_t nsz, tsz;
            lv_text_get_size(&nsz, num, &bc_15, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
            lv_text_get_size(&tsz, tab->name, &bc_17, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
            int gap = nsz.x + 4 + tsz.x <= x1 - x0 - 2 ? 4 : 2;
            if (nsz.x + gap + tsz.x <= x1 - x0) {
                int sx = x0 + (x1 - x0 - (nsz.x + gap + tsz.x)) / 2;
                l.font = &bc_15;
                l.align = LV_TEXT_ALIGN_LEFT;
                l.color = lv_color_hex(on ? ui_mix(pc, C_BG, 90) : C_MUTED);
                l.text = num;
                lv_area_t na = {sx, base.y1 + 11, sx + nsz.x + gap, base.y2};
                lv_draw_label(layer, &l, &na);
                l.font = &bc_17;
                l.color = lv_color_hex(on ? pc : C_DIM);
                l.text = tab->name;
                lv_area_t ta = {sx + nsz.x + gap, base.y1 + 9, x1 - 1, base.y2};
                lv_draw_label(layer, &l, &ta);
            } else {
                l.font = &bc_17;
                l.align = LV_TEXT_ALIGN_CENTER;
                l.color = lv_color_hex(on ? pc : C_DIM);
                l.text = tab->name;
                lv_area_t ta = {x0, base.y1 + 9, x1 - 1, base.y2};
                lv_draw_label(layer, &l, &ta);
            }
        } else {
            l.font = &bc_17;
            l.align = LV_TEXT_ALIGN_CENTER;
            l.color = lv_color_hex(on ? pc : C_DIM);
            l.text = tab->name;
            lv_area_t ta = {x0, base.y1 + 9, x1 - 1, base.y2};
            lv_draw_label(layer, &l, &ta);
        }
        if (on) {
            f.radius = 2;
            f.color = lv_color_hex(pc);
            lv_area_t ul = {x0 + 8, base.y2 - 3, x1 - 9, base.y2 - 1};
            lv_draw_fill(layer, &f, &ul);
        }
    }
    const char *acts[4];
    int act_on[4];
    int n = tab_actions(pick_m, acts, act_on);
    for (int i = 0; i < n; i++) {
        int x0, x1;
        pl_nav_act_rect(u.group, n, i, &x0, &x1);
        if (x1 > x0) {
            lv_area_t ba = {x0, base.y1 + 4, x1 - 4, base.y2 - 5};
            draw_pill(layer, &ba, acts[i], act_on[i], C_ACCENT, 8);
        }
    }
}

// Бит барабана: в такте экрана есть хоть один удар в пределах длины.
static int dseq_active_mask(const pl_model_t *m)
{
    if (!m || !m->dseq_have) {
        return 0;
    }
    const pl_dseq_dump_t *d = &m->dseq;
    int len = d->len[d->edit];
    int mask = 0;
    for (int dr = 0; dr < PL_DRUMS; dr++) {
        for (int s = 0; s < len && s < PL_DSEQ_STEPS; s++) {
            if (d->pat[d->edit][dr][s] & 3) {
                mask |= 1 << dr;
                break;
            }
        }
    }
    return mask;
}

static void drum_draw(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t base;
    lv_obj_get_coords(u.drum_bar, &base);
    uint32_t pc = group_color(PL_GRP_DRUMS);
    int active_mask = dseq_active_mask(pick_m);
    lv_draw_fill_dsc_t f;
    lv_draw_fill_dsc_init(&f);
    f.radius = 2;
    f.color = lv_color_hex(C_ACCENT);
    for (int d = 0; d < PL_DRUMS; d++) {
        int x0, x1;
        drum_rect(d, &x0, &x1);
        lv_area_t a = {base.x1 + x0 + 2, base.y1 + 3, base.x1 + x1 - 3, base.y2 - 3};
        char nm[12];
        snprintf(nm, sizeof nm, "%s%s", pl_drum_name(d),
                 pl_drum_count(d) > DRUM_CARDS ? (d == u.drum && u.drum_pg ? "-" : "+") : "");
        draw_pill(layer, &a, nm, d == u.drum, pc, 8);
        if ((active_mask >> d) & 1) {
            lv_area_t dot = {a.x2 - 7, a.y1 + 4, a.x2 - 4, a.y1 + 7};
            lv_draw_fill(layer, &f, &dot);
        }
    }
}

static void dock_draw(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t base;
    lv_obj_get_coords(u.dock, &base);
    lv_draw_fill_dsc_t f;
    lv_draw_fill_dsc_init(&f);
    f.color = lv_color_hex(C_TILE_BRD);
    lv_area_t line = {base.x1, base.y1, base.x2, base.y1};
    lv_draw_fill(layer, &f, &line);

    int bsp_grp = -1, bsp_tab = -1;
    if (pick_m && pick_m->have && pick_m->mode == 1) {
        pl_ia_find(pick_m->bsp_page, -1, &bsp_grp, &bsp_tab, NULL);
    }
    lv_draw_border_dsc_t b;
    lv_draw_border_dsc_init(&b);
    b.radius = 12;
    b.width = 2;
    lv_draw_label_dsc_t l;
    lv_draw_label_dsc_init(&l);
    l.font = &bc_17;
    l.align = LV_TEXT_ALIGN_CENTER;
    l.text_local = 1;

    for (int g = 0; g < PL_GROUPS; g++) {
        int x0, x1;
        pl_ia_dock_rect(g, &x0, &x1);
        int en = pl_ia_group_on(g);
        int on = g == u.group;
        uint32_t pc = group_color(g);
        if (on) {
            lv_area_t ba = {x0 + 4, base.y1 + 5, x1 - 5, base.y2 - 5};
            f.radius = 12;
            f.color = lv_color_hex(C_TILE);
            lv_draw_fill(layer, &f, &ba);
            b.color = lv_color_hex(pc);
            lv_draw_border(layer, &b, &ba);
        } else if (en) {
            int mid = (x0 + x1) / 2;
            f.radius = 2;
            f.color = lv_color_hex(ui_mix(pc, C_BAR, 115));
            lv_area_t bar = {mid - 6, base.y2 - 8, mid + 5, base.y2 - 6};
            lv_draw_fill(layer, &f, &bar);
        }
        l.color = lv_color_hex(on ? pc : en ? C_DIM : C_MUTED);
        l.text = pl_ia_group_name(g);
        lv_area_t ta = {x0, base.y1 + 15, x1 - 1, base.y2};
        lv_draw_label(layer, &l, &ta);
        if (g == bsp_grp) {
            f.radius = 4;
            f.color = lv_color_hex(C_BSP);
            lv_area_t dot = {x1 - 14, base.y1 + 9, x1 - 7, base.y1 + 16};
            lv_draw_fill(layer, &f, &dot);
        }
    }
}

static const char *mode_desc(int live, int mode)
{
    if (mode == PL_DEMO_DRONE) {
        return "YOUR KNOBS, DRONE";
    }
    if (live) {
        return "BSP + SEQUENCER";
    }
    switch (mode) {
    case PL_DEMO_METAL: return "DEMO 150 BPM";
    case PL_DEMO_ACID: return "DEMO 125 BPM";
    default: return "YOUR KNOBS, SEQUENCER";
    }
}

// ASCII-безопасная строка для шрифтов панели: байты вне 0x20..0x7E заменяются на '?', слишком длинная строка
// обрезается по max знакам и получает ".." (шрифты bc_15/bc_17/bc_22 знают только ASCII).
static void sys_ascii_fit(char *dst, size_t dst_sz, const char *src, size_t max)
{
    if (!dst || dst_sz == 0) {
        return;
    }
    size_t n = 0;
    if (src) {
        while (src[n] && n < max && n + 1 < dst_sz) {
            unsigned char c = (unsigned char)src[n];
            dst[n] = (c < 0x20 || c > 0x7E) ? '?' : (char)c;
            n++;
        }
    }
    if (src && src[n] && n + 2 < dst_sz) {
        dst[n++] = '.';
        dst[n++] = '.';
    }
    dst[n] = '\0';
}

// Подтверждение в сетке проектов: карточка поверх плиток, до трёх кнопок.
static void proj_dlg_draw(lv_layer_t *layer)
{
    int n = pl_proj_dlg_count(u.proj_dlg);
    if (n <= 0) {
        return;
    }
    lv_draw_fill_dsc_t f;
    lv_draw_fill_dsc_init(&f);
    f.color = lv_color_hex(0x000000);
    f.opa = LV_OPA_50;
    lv_area_t scrim = {0, TOP_H, W - 1, W - 1};
    lv_draw_fill(layer, &f, &scrim);

    int x, y, w, h;
    pl_proj_dlg_rect(&x, &y, &w, &h);
    lv_area_t card = {x, y, x + w - 1, y + h - 1};
    f.opa = LV_OPA_COVER;
    f.radius = 12;
    f.color = lv_color_hex(C_TILE);
    lv_draw_fill(layer, &f, &card);
    lv_draw_border_dsc_t b;
    lv_draw_border_dsc_init(&b);
    b.radius = 12;
    b.width = 2;
    b.color = lv_color_hex(C_ACCENT);
    lv_draw_border(layer, &b, &card);

    char title[32], sub[48];
    int tgt = u.proj_target + 1;
    if (u.proj_dlg == PL_PROJ_DLG_LOAD) {
        snprintf(title, sizeof title, "LOAD P%02d?", tgt);
        if (u.cur_proj >= 0) {
            snprintf(sub, sizeof sub, "CURRENT P%02d", u.cur_proj + 1);
        } else {
            snprintf(sub, sizeof sub, "NO CURRENT PROJECT");
        }
    } else if (u.proj_dlg == PL_PROJ_DLG_OVERWRITE) {
        snprintf(title, sizeof title, "OVERWRITE P%02d?", tgt);
        snprintf(sub, sizeof sub, "THE SAVED PROJECT WILL BE REPLACED");
    } else {
        snprintf(title, sizeof title, "SAVE P%02d FIRST?", u.cur_proj >= 0 ? u.cur_proj + 1 : 0);
        snprintf(sub, sizeof sub, "THEN LOAD P%02d", tgt);
    }

    lv_draw_label_dsc_t l;
    lv_draw_label_dsc_init(&l);
    l.text_local = 1;
    l.align = LV_TEXT_ALIGN_CENTER;
    l.font = &bc_22;
    l.color = lv_color_hex(C_TEXT);
    l.text = title;
    lv_area_t ta = {x + 8, y + 24, x + w - 9, y + 56};
    lv_draw_label(layer, &l, &ta);
    l.font = &bc_15;
    l.color = lv_color_hex(C_DIM);
    l.text = sub;
    lv_area_t sa = {x + 12, y + 64, x + w - 13, y + 104};
    lv_draw_label(layer, &l, &sa);

    for (int i = 0; i < n; i++) {
        int bx, by, bw, bh;
        pl_proj_dlg_btn_rect(u.proj_dlg, i, &bx, &by, &bw, &bh);
        lv_area_t ba = {bx, by, bx + bw - 1, by + bh - 1};
        int ans = pl_proj_dlg_ans(u.proj_dlg, i);
        uint32_t c = ans == PL_PROJ_ANS_CANCEL ? C_TILE_BRD : ans == PL_PROJ_ANS_DISCARD ? C_WARN : C_ACCENT;
        draw_pill(layer, &ba, pl_proj_dlg_btn(u.proj_dlg, i), ans != PL_PROJ_ANS_CANCEL, c, 10);
    }
}

// Сетка оверлея: значения списка, выбор USER 1-6, выбор режима или выбор страницы цели в редакторе.
static void pick_draw(lv_event_t *e)
{
    if (!pick_m) {
        return;
    }
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t base;
    lv_obj_get_coords(u.pick, &base);
    lv_draw_fill_dsc_t f;
    lv_draw_fill_dsc_init(&f);
    f.radius = 12;
    f.color = lv_color_hex(C_TILE);
    lv_draw_border_dsc_t b;
    lv_draw_border_dsc_init(&b);
    b.radius = 12;
    lv_draw_label_dsc_t l;
    lv_draw_label_dsc_init(&l);
    l.align = LV_TEXT_ALIGN_CENTER;
    l.text_local = 1;

    if (editing() && u.ed.state == PL_EDIT_PICK_PAGE) {
        for (int p = 0; p < PL_PAGES; p++) {
            int x, y, w, h;
            pl_pick_rect(PL_PAGES, p, &x, &y, &w, &h);
            lv_area_t a = {x, y, x + w - 1, y + h - 1};
            lv_draw_fill(layer, &f, &a);
            b.width = 1;
            b.color = lv_color_hex(C_TILE_BRD);
            lv_draw_border(layer, &b, &a);
            l.font = &bc_17;
            int can = !u.ed.mod || pl_mod_page_has_target(pick_m, p);
            l.color = lv_color_hex(can ? pl_page_color(p) : C_MUTED);
            l.text = pl_page_name(p);
            lv_area_t ta = {a.x1 + 2, a.y1 + (h - 16) / 2, a.x2 - 2, a.y2};
            lv_draw_label(layer, &l, &ta);
        }
        return;
    }

    if (u.overlay == OVL_USER) {
        for (int k = 0; k < PL_USER_PAGES; k++) {
            int x, y, w, h;
            pl_pick_rect(PL_USER_PAGES, k, &x, &y, &w, &h);
            lv_area_t a = {x, y, x + w - 1, y + h - 1};
            char title[24];
            snprintf(title, sizeof title, "%d  USER %d", pl_page_bsp(PL_USER_FIRST + k), k + 1);
            draw_pill(layer, &a, title, k == u.user, C_ACCENT, 12);
        }
        return;
    }

    if (u.overlay == OVL_MOD) {
        for (int k = 0; k < PL_MOD_PAGES; k++) {
            int x, y, w, h, on = k == u.mod, n = 0;
            pl_pick_rect(PL_MOD_PAGES, k, &x, &y, &w, &h);
            lv_area_t a = {x, y, x + w - 1, y + h - 1};
            lv_draw_fill(layer, &f, &a);
            b.width = on ? 2 : 1;
            b.color = lv_color_hex(on ? C_MOD : C_TILE_BRD);
            lv_draw_border(layer, &b, &a);
            for (int i = 0; i < PL_MOD_TARGETS; i++) {
                n += pick_m->mod_t[k][i].page != PL_NONE;
            }
            char title[20], sub[28], sh[12];
            snprintf(title, sizeof title, "%d  M%d", PL_BSP_MOD_FIRST + k, k + 1);
            if (pick_m->mod_have >> k & 1) {
                const uint8_t *mr = pick_m->mod_knob[k];
                snprintf(sub, sizeof sub, "%s - %d TGT", pl_value_text(PL_PAGE_MOD1 + k, 1, mr[1], mr, sh), n);
            } else {
                sub[0] = 0;
            }
            l.font = &bc_22;
            l.color = lv_color_hex(on ? C_MOD : C_TEXT);
            l.text = title;
            lv_area_t ta = {a.x1 + 2, a.y1 + h / 2 - 22, a.x2 - 2, a.y2};
            lv_draw_label(layer, &l, &ta);
            l.font = &bc_15;
            l.color = lv_color_hex(C_DIM);
            l.text = sub;
            lv_area_t sa = {a.x1 + 2, a.y1 + h / 2 + 8, a.x2 - 2, a.y2};
            lv_draw_label(layer, &l, &sa);
        }
        return;
    }

    if (u.overlay == OVL_ROUTE) {
        route_opt_t opt[1 + 4 * PL_VOICES];
        int n = route_options(pick_m, u.route_idx, opt);
        uint32_t rc = group_color(PL_GRP_V1 + (u.route_idx & 3));
        int cur_mode = pick_m->route[u.route_idx].mode, cur_target = pick_m->route[u.route_idx].target;
        for (int r = 0; r < n; r++) {
            int x, y, w, h;
            pl_pick_rect(n, r, &x, &y, &w, &h);
            int on = opt[r].mode == PL_ROUTES
                ? opt[r].target == 1 + __builtin_popcount(pl_model_poly_plan(pick_m, u.route_idx, 0))
                : opt[r].mode == cur_mode && (cur_mode == PL_ROUTE_OWN || opt[r].target == cur_target);
            lv_area_t a = {x, y, x + w - 1, y + h - 1};
            lv_draw_fill(layer, &f, &a);
            b.width = on ? 2 : 1;
            b.color = lv_color_hex(on ? rc : C_TILE_BRD);
            lv_draw_border(layer, &b, &a);
            char name[16], desc[24];
            if (opt[r].mode == PL_ROUTES) {
                int count = opt[r].target;
                if (count == 1) {
                    snprintf(name, sizeof name, "OWN TRACK");
                    snprintf(desc, sizeof desc, "ONE SLOT");
                } else {
                    snprintf(name, sizeof name, "POLY %d", count);
                    snprintf(desc, sizeof desc, "%d SLOTS / V%d", count, (u.route_idx & 3) + 1);
                }
            } else if (opt[r].mode == PL_ROUTE_OWN) {
                snprintf(name, sizeof name, "OWN TRACK");
                snprintf(desc, sizeof desc, "INDEPENDENT SEQ");
            } else {
                static const char *const MN[PL_ROUTES] = {"", "LAYER", "DUO", "POLY"};
                static const char *const MD[PL_ROUTES] = {"", "FOLLOWS V%d NOTES", "ALTERNATES WITH V%d",
                                                          "POLY GROUP WITH V%d"};
                snprintf(name, sizeof name, "%s V%d", MN[opt[r].mode], opt[r].target + 1);
                snprintf(desc, sizeof desc, MD[opt[r].mode], opt[r].target + 1);
            }
            l.font = &bc_22;
            l.color = lv_color_hex(on ? rc : C_TEXT);
            l.text = name;
            lv_area_t ta = {a.x1 + 2, a.y1 + h / 2 - 22, a.x2 - 2, a.y2};
            lv_draw_label(layer, &l, &ta);
            l.font = &bc_15;
            l.color = lv_color_hex(C_DIM);
            l.text = desc;
            lv_area_t sa = {a.x1 + 2, a.y1 + h / 2 + 8, a.x2 - 2, a.y2};
            lv_draw_label(layer, &l, &sa);
        }
        return;
    }

    if (u.overlay == OVL_QMOD) {
        int k = u.qm_mod;
        const uint8_t *mr = pick_m->mod_knob[k];
        int shape = mr[1] < 8 ? mr[1] : 0, sync = mr[3], is_env = shape == PL_MOD_SHAPE_ENV;
        int slot = pl_qmod_find(pick_m, k, u.qm_tp, u.qm_te, NULL);
        char buf[16], txt[32];
        // M1..M4
        for (int i = 0; i < PL_MOD_PAGES; i++) {
            int x, y, w, h, on = i == k, bound = pl_qmod_find(pick_m, i, u.qm_tp, u.qm_te, NULL) >= 0;
            pl_qmod_rect(PL_QM_MOD, i, shape, sync, &x, &y, &w, &h);
            lv_area_t a = {x, y, x + w - 1, y + h - 1};
            snprintf(txt, sizeof txt, bound ? "M%d*" : "M%d", i + 1);
            draw_pill(layer, &a, txt, on, C_MOD, 10);
        }
        // DEPTH
        int x, y, w, h;
        pl_qmod_rect(PL_QM_DEPTH, 0, shape, sync, &x, &y, &w, &h);
        lv_area_t da = {x, y, x + w - 1, y + h - 1};
        f.radius = 10;
        f.color = lv_color_hex(C_TILE);
        lv_draw_fill(layer, &f, &da);
        int dv = slot >= 0 ? mr[9 + slot] : 64;
        int cx = x + w / 2, px = x + dv * (w - 1) / 127;
        int bx0 = px < cx ? px : cx, bx1 = px > cx ? px : cx;
        if (slot >= 0 && bx1 > bx0) {
            f.radius = 6;
            f.color = lv_color_hex(ui_mix(C_MOD, C_BAR, 150));
            lv_area_t fill = {bx0, y + 4, bx1, y + h - 5};
            lv_draw_fill(layer, &f, &fill);
        }
        f.radius = 1;
        f.color = lv_color_hex(C_DIM);
        lv_area_t mid = {cx, y + 6, cx + 1, y + h - 7};
        lv_draw_fill(layer, &f, &mid);
        b.radius = 10;
        b.width = slot >= 0 ? 2 : 1;
        b.color = lv_color_hex(slot >= 0 ? C_MOD : C_TILE_BRD);
        lv_draw_border(layer, &b, &da);
        if (slot >= 0) {
            snprintf(txt, sizeof txt, "DEPTH %+d", dv - 64);
        } else {
            snprintf(txt, sizeof txt, "DRAG DEPTH TO BIND");
        }
        l.font = &bc_17;
        l.color = lv_color_hex(slot >= 0 ? C_TEXT : C_DIM);
        l.text = txt;
        lv_area_t dta = {x + 4, y + (h - 16) / 2, x + w - 5, y + h - 1};
        lv_draw_label(layer, &l, &dta);

        // UNLINK
        pl_qmod_rect(PL_QM_UNLINK, 0, shape, sync, &x, &y, &w, &h);
        lv_area_t ua = {x, y, x + w - 1, y + h - 1};
        draw_pill(layer, &ua, "UNLINK", slot >= 0, C_BAD, 10);

        // SHAPE (SIN..ENV)
        for (int i = 0; i < 8; i++) {
            pl_qmod_rect(PL_QM_SHAPE, i, shape, sync, &x, &y, &w, &h);
            lv_area_t sa = {x, y, x + w - 1, y + h - 1};
            draw_pill(layer, &sa, pl_value_text(PL_PAGE_MOD1 + k, 1, i, mr, buf), i == shape, C_MOD, 10);
        }
        // QUICK TRIG / SYNC
        for (int i = 0; i < PL_QMOD_QUICK_N; i++) {
            pl_qmod_rect(PL_QM_QUICK, i, shape, sync, &x, &y, &w, &h);
            lv_area_t qa = {x, y, x + w - 1, y + h - 1};
            int qv = is_env ? pl_qmod_trig_val(u.qm_tp, i) : pl_qmod_sync_val(i);
            int cur = is_env ? mr[4] : sync;
            draw_pill(layer, &qa, pl_value_text(PL_PAGE_MOD1 + k, is_env ? 4 : 3, qv, mr, buf), cur == qv, C_MOD, 10);
        }
        // PAR1 (ATTACK / RATE) + PAR2 (DECAY / AMOUNT)
        for (int p = 0; p < 2; p++) {
            int id = p == 0 ? PL_QM_PAR1 : PL_QM_PAR2;
            if (!pl_qmod_rect(id, 0, shape, sync, &x, &y, &w, &h)) {
                continue;
            }
            int enc = is_env ? (6 + p) : (p == 0 ? 2 : 8);
            int pv = mr[enc];
            uint32_t pc = is_env || p == 1 ? C_MOD : 0x8fc4d8;
            lv_area_t pa = {x, y, x + w - 1, y + h - 1};
            f.radius = 10;
            f.color = lv_color_hex(C_TILE);
            lv_draw_fill(layer, &f, &pa);
            int fw = pv * (w - 8) / 127;
            if (fw > 0) {
                f.radius = 6;
                f.color = lv_color_hex(ui_mix(pc, C_BAR, 155));
                lv_area_t fill = {x + 4, y + 4, x + 4 + fw, y + h - 5};
                lv_draw_fill(layer, &f, &fill);
            }
            b.radius = 10;
            b.width = 1;
            b.color = lv_color_hex(C_TILE_BRD);
            lv_draw_border(layer, &b, &pa);
            const char *lab = pl_knob_label(PL_PAGE_MOD1 + k, enc, mr);
            snprintf(txt, sizeof txt, "%s  %s", lab ? lab : "", pl_value_text(PL_PAGE_MOD1 + k, enc, pv, mr, buf));
            l.font = &bc_17;
            l.color = lv_color_hex(C_TEXT);
            l.text = txt;
            lv_area_t pta = {x + 4, y + (h - 16) / 2, x + w - 5, y + h - 1};
            lv_draw_label(layer, &l, &pta);
        }
        return;
    }

    if (u.overlay == OVL_MODE) {
        int modes[4], n = pl_nav_modes(pick_m->mode, modes);
        int cur = pick_m->mode ? (pick_m->demo == PL_DEMO_DRONE ? PL_DEMO_DRONE : PL_MODE_LIVE) : pick_m->demo;
        for (int i = 0; i < n; i++) {
            int x, y, w, h, on = modes[i] == cur;
            pl_nav_mode_rect(n, i, &x, &y, &w, &h);
            lv_area_t a = {x, y, x + w - 1, y + h - 1};
            lv_draw_fill(layer, &f, &a);
            b.width = on ? 2 : 1;
            b.color = lv_color_hex(on ? C_ACCENT : C_TILE_BRD);
            lv_draw_border(layer, &b, &a);
            l.font = &bc_32;
            l.color = lv_color_hex(on ? C_ACCENT : C_TEXT);
            l.text = pl_nav_mode_name(pick_m->mode, modes[i]);
            lv_area_t ta = {a.x1 + 2, a.y1 + 20, a.x2 - 2, a.y2};
            lv_draw_label(layer, &l, &ta);
            l.font = &bc_15;
            l.color = lv_color_hex(C_DIM);
            l.text = mode_desc(pick_m->mode, modes[i]);
            lv_area_t sa = {a.x1 + 2, a.y1 + 62, a.x2 - 2, a.y2};
            lv_draw_label(layer, &l, &sa);
        }
        return;
    }

    if (u.overlay == OVL_MORPH) {
        int n = 9, cur = upf_morph();
        for (int s = 0; s < n; s++) {
            int x, y, w, h, on = s == cur;
            pl_pick_rect(n, s, &x, &y, &w, &h);
            lv_area_t a = {x, y, x + w - 1, y + h - 1};
            lv_draw_fill(layer, &f, &a);
            b.width = on ? 2 : 1;
            b.color = lv_color_hex(on ? C_ACCENT : C_TILE_BRD);
            lv_draw_border(layer, &b, &a);
            char num[8];
            snprintf(num, sizeof num, "%d", s);
            l.font = &bc_32;
            l.color = lv_color_hex(on ? C_ACCENT : C_TEXT);
            l.text = num;
            lv_area_t ta = {a.x1 + 2, a.y1 + h / 2 - 26, a.x2 - 2, a.y2};
            lv_draw_label(layer, &l, &ta);
            l.font = &bc_15;
            l.color = lv_color_hex(C_DIM);
            l.text = s == 0 ? "AT NEXT BAR" : s == 1 ? "OVER 1 BAR" : "OVER BARS";
            lv_area_t sa = {a.x1 + 2, a.y1 + h / 2 + 12, a.x2 - 2, a.y2};
            lv_draw_label(layer, &l, &sa);
        }
        return;
    }

    if (u.overlay == OVL_PROJ) {
        int syncing = pl_proj_sync_active(&u.psync);
        for (int i = 0; i < PL_PROJ_SLOTS; i++) {
            int x, y, w, h, used = pstore_proj_used(i), on = i == u.cur_proj;
            int ask = u.proj_dlg != PL_PROJ_DLG_NONE && i == u.proj_target;
            pl_pick_rect(PL_PROJ_SLOTS, i, &x, &y, &w, &h);
            lv_area_t a = {x, y, x + w - 1, y + h - 1};
            lv_draw_fill(layer, &f, &a);
            b.width = on || ask ? 2 : 1;
            b.color = lv_color_hex(on ? C_ACCENT : ask ? C_WARN : C_TILE_BRD);
            lv_draw_border(layer, &b, &a);
            char title[12], sub[16];
            snprintf(title, sizeof title, "P%02u", (unsigned)(i & 15) + 1);
            if (syncing && on) {
                snprintf(sub, sizeof sub, "SYNC...");
            } else if (used) {
                snprintf(sub, sizeof sub, "%d BPM", pstore_proj_bpm(i));
            } else {
                snprintf(sub, sizeof sub, "EMPTY");
            }
            l.font = &bc_22;
            l.color = lv_color_hex(on ? C_ACCENT : used ? C_TEXT : C_MUTED);
            l.text = title;
            lv_area_t ta = {a.x1 + 2, a.y1 + h / 2 - 22, a.x2 - 2, a.y2};
            lv_draw_label(layer, &l, &ta);
            l.font = &bc_15;
            l.color = lv_color_hex(syncing && on ? C_ACCENT : used ? C_DIM : C_MUTED);
            l.text = sub;
            lv_area_t sa = {a.x1 + 2, a.y1 + h / 2 + 8, a.x2 - 2, a.y2};
            lv_draw_label(layer, &l, &sa);
        }
        proj_dlg_draw(layer);
        return;
    }

    if (u.overlay == OVL_PATCH) {
        uint32_t vc = group_color(PL_GRP_V1 + (u.patch_voice & 3));
        uint8_t fake_raw[PL_KNOBS] = {0};
        for (int i = 0; i < PL_PATCH_SLOTS; i++) {
            int x, y, w, h, used = pstore_patch_used(i);
            int ptype = used ? pstore_patch_type(i) : 0;
            int compat = used;
            pl_pick_rect(PL_PATCH_SLOTS, i, &x, &y, &w, &h);
            lv_area_t a = {x, y, x + w - 1, y + h - 1};
            lv_draw_fill(layer, &f, &a);
            b.width = 1;
            b.color = lv_color_hex(compat ? vc : C_TILE_BRD);
            lv_draw_border(layer, &b, &a);
            char title[12], sub[16], vbuf[12];
            snprintf(title, sizeof title, "U%02u", (unsigned)(i & 15) + 1);
            if (!used) {
                snprintf(sub, sizeof sub, "EMPTY");
            } else {
                fake_raw[1] = (uint8_t)ptype;
                snprintf(sub, sizeof sub, "%.11s", pl_value_text(PL_PAGE_SYNTH1, 1, ptype, fake_raw, vbuf));
            }
            l.font = &bc_22;
            l.color = lv_color_hex(compat ? C_TEXT : C_MUTED);
            l.text = title;
            lv_area_t ta = {a.x1 + 2, a.y1 + h / 2 - 22, a.x2 - 2, a.y2};
            lv_draw_label(layer, &l, &ta);
            l.font = &bc_15;
            l.color = lv_color_hex(compat ? C_DIM : C_MUTED);
            l.text = sub;
            lv_area_t sa = {a.x1 + 2, a.y1 + h / 2 + 8, a.x2 - 2, a.y2};
            lv_draw_label(layer, &l, &sa);
        }
        return;
    }

    if (u.overlay == OVL_KIT) {
        uint32_t kc = group_color(PL_GRP_DRUMS);
        uint8_t km[3];
        for (int i = 0; i < PL_KIT_SLOTS; i++) {
            int x, y, w, h, used = pstore_kit_used(i);
            pl_pick_rect(PL_KIT_SLOTS, i, &x, &y, &w, &h);
            lv_area_t a = {x, y, x + w - 1, y + h - 1};
            lv_draw_fill(layer, &f, &a);
            b.width = 1;
            b.color = lv_color_hex(used ? kc : C_TILE_BRD);
            lv_draw_border(layer, &b, &a);
            char title[12], sub[16];
            snprintf(title, sizeof title, "K%02u", (unsigned)(i & 15) + 1);
            if (used) {
                pstore_kit_models(i, km);
                pl_kit_summary(km[0], km[1], km[2], sub);
            } else {
                snprintf(sub, sizeof sub, "EMPTY");
            }
            l.font = &bc_22;
            l.color = lv_color_hex(used ? kc : C_MUTED);
            l.text = title;
            lv_area_t ta = {a.x1 + 2, a.y1 + h / 2 - 22, a.x2 - 2, a.y2};
            lv_draw_label(layer, &l, &ta);
            l.font = &bc_15;
            l.color = lv_color_hex(used ? C_DIM : C_MUTED);
            l.text = sub;
            lv_area_t sa = {a.x1 + 2, a.y1 + h / 2 + 8, a.x2 - 2, a.y2};
            lv_draw_label(layer, &l, &sa);
        }
        return;
    }

    if (u.overlay == OVL_SYS) {
        int x, y, w, h;
        char buf[64];

        // Карточка сведений: версии, слоты OTA и загрузка синта.
        pl_sys_ui_rect(PL_SYS_INFO_CARD, &x, &y, &w, &h);
        lv_area_t ia = {x, y, x + w - 1, y + h - 1};
        lv_draw_fill(layer, &f, &ia);
        b.width = 1;
        b.color = lv_color_hex(C_TILE_BRD);
        lv_draw_border(layer, &b, &ia);

        int lab_x = x + 14;
        int val_x = x + 88;
        int slot_x = x + w - 108;
        int right = x + w - 14;
        char ver[32];
        char slot[16];

        int ps = sys_ota_slot();
        const char *pslot = ps == 0 ? "OTA_0" : ps == 1 ? "OTA_1" : "FACT";
        sys_ascii_fit(ver, sizeof ver, sys_ota_version(), 22);
        snprintf(slot, sizeof slot, "%s%s", pslot, sys_ota_pending() ? " TEST" : "");
        l.font = &bc_17;
        l.align = LV_TEXT_ALIGN_LEFT;
        l.color = lv_color_hex(C_TEXT);
        l.text = "PANEL";
        lv_area_t r1l = {lab_x, y + 12, val_x - 6, y + 34};
        lv_draw_label(layer, &l, &r1l);
        l.text = ver;
        lv_area_t r1v = {val_x, y + 12, slot_x - 6, y + 34};
        lv_draw_label(layer, &l, &r1v);
        l.text = slot;
        lv_area_t r1s = {slot_x, y + 12, right, y + 34};
        lv_draw_label(layer, &l, &r1s);

        int synth_linked = pick_m && pick_m->have_sys_info && pl_model_linked(pick_m, u.now);
        l.text = "SYNTH";
        lv_area_t r2l = {lab_x, y + 40, val_x - 6, y + 62};
        lv_draw_label(layer, &l, &r2l);
        if (synth_linked) {
            int ss = pick_m->sys_info.slot;
            const char *sslot = ss == 0 ? "OTA_0" : ss == 1 ? "OTA_1" : "FACT";
            sys_ascii_fit(ver, sizeof ver, pick_m->sys_info.ver, 22);
            snprintf(slot, sizeof slot, "%s%s", sslot, pick_m->sys_info.pending ? " TEST" : "");
            l.color = lv_color_hex(C_TEXT);
            l.text = ver;
            lv_area_t r2v = {val_x, y + 40, slot_x - 6, y + 62};
            lv_draw_label(layer, &l, &r2v);
            l.text = slot;
            lv_area_t r2s = {slot_x, y + 40, right, y + 62};
            lv_draw_label(layer, &l, &r2s);
        } else {
            l.color = lv_color_hex(C_DIM);
            l.text = "OFFLINE";
            lv_area_t r2v = {val_x, y + 40, right, y + 62};
            lv_draw_label(layer, &l, &r2v);
        }

        l.font = &bc_15;
        l.align = LV_TEXT_ALIGN_LEFT;
        l.color = lv_color_hex(C_DIM);
        l.text = "CPU";
        lv_area_t r3l = {lab_x, y + 68, val_x - 6, y + 88};
        lv_draw_label(layer, &l, &r3l);
        if (pick_m && pick_m->have_load && (int32_t)(u.now - pick_m->load_ms) <= LOAD_STALE_MS) {
            const pl_load_t *ld = &pick_m->load;
            snprintf(buf, sizeof buf, "AVG/PK  C1 %u/%u%%  C0 %u/%u%%  G%u  UR %lu",
                     ld->c1_mean, ld->c1_worst, ld->c0_mean, ld->c0_worst, ld->guard, (unsigned long)pick_m->load_drops);
            int status = pl_load_status(ld);
            l.color = lv_color_hex(status >= PL_CPU_GUARD ? C_BAD : status ? C_WARN : C_DIM);
        } else {
            snprintf(buf, sizeof buf, "NO LINK");
            l.color = lv_color_hex(C_MUTED);
        }
        l.text = buf;
        lv_area_t r3v = {val_x, y + 68, right, y + 88};
        lv_draw_label(layer, &l, &r3v);

        // Ползунок яркости подсветки.
        pl_sys_ui_rect(PL_SYS_BL, &x, &y, &w, &h);
        lv_area_t ba = {x, y, x + w - 1, y + h - 1};
        lv_draw_fill(layer, &f, &ba);
        int duty = u.sys_bl_drag ? u.sys_bl_val : sys_cfg_backlight();
        int fw = (duty - 40) * (w - 12) / (255 - 40);
        if (fw < 0) {
            fw = 0;
        } else if (fw > w - 12) {
            fw = w - 12;
        }
        if (fw > 0) {
            lv_draw_fill_dsc_t ff;
            lv_draw_fill_dsc_init(&ff);
            ff.radius = 8;
            ff.color = lv_color_hex(ui_mix(C_ACCENT, C_BAR, 155));
            lv_area_t fill = {x + 6, y + 6, x + 6 + fw, y + h - 7};
            lv_draw_fill(layer, &ff, &fill);
        }
        b.width = u.sys_bl_drag ? 2 : 1;
        b.color = lv_color_hex(u.sys_bl_drag ? C_ACCENT : C_TILE_BRD);
        lv_draw_border(layer, &b, &ba);
        snprintf(buf, sizeof buf, "BRIGHTNESS  %d%%", pl_sys_bl_pct(duty));
        l.font = &bc_17;
        l.align = LV_TEXT_ALIGN_CENTER;
        l.color = lv_color_hex(C_TEXT);
        l.text = buf;
        lv_area_t bla = {x + 8, y + (h - 18) / 2, x + w - 9, y + h - 4};
        lv_draw_label(layer, &l, &bla);

        // Переключатели режима WiFi (AUTO / AP ONLY).
        int wmode = sys_cfg_wifi_mode();
        const int wids[2] = {PL_SYS_WIFI_AUTO, PL_SYS_WIFI_AP};
        const char *wtitles[2] = {"WIFI: AUTO", "WIFI: AP ONLY"};
        const char *wsubs[2] = {"HOME -> AP FALLBACK", "ALWAYS esposc-ota"};
        for (int i = 0; i < 2; i++) {
            int on = (i == 0 && wmode == SYS_WIFI_AUTO) || (i == 1 && wmode == SYS_WIFI_AP);
            pl_sys_ui_rect(wids[i], &x, &y, &w, &h);
            lv_area_t wa = {x, y, x + w - 1, y + h - 1};
            lv_draw_fill(layer, &f, &wa);
            b.width = on ? 2 : 1;
            b.color = lv_color_hex(on ? C_ACCENT : C_TILE_BRD);
            lv_draw_border(layer, &b, &wa);
            l.font = &bc_22;
            l.color = lv_color_hex(on ? C_ACCENT : C_TEXT);
            l.text = wtitles[i];
            lv_area_t wta = {x + 4, y + 7, x + w - 5, y + 31};
            lv_draw_label(layer, &l, &wta);
            l.font = &bc_15;
            l.color = lv_color_hex(C_DIM);
            l.text = wsubs[i];
            lv_area_t wsa = {x + 4, y + 32, x + w - 5, y + h - 4};
            lv_draw_label(layer, &l, &wsa);
        }

        // Сохранённая сеть и кнопка сброса FORGET.
        const char *ssid = sys_cfg_wifi_ssid();
        int has_ssid = ssid && ssid[0] != '\0';
        char ssid_disp[26];
        sys_ascii_fit(ssid_disp, sizeof ssid_disp, ssid, 22);
        pl_sys_ui_rect(PL_SYS_WIFI_NET, &x, &y, &w, &h);
        lv_area_t na = {x, y, x + w - 1, y + h - 1};
        lv_draw_fill(layer, &f, &na);
        b.width = 1;
        b.color = lv_color_hex(C_TILE_BRD);
        lv_draw_border(layer, &b, &na);
        l.font = &bc_15;
        l.align = LV_TEXT_ALIGN_LEFT;
        l.color = lv_color_hex(C_DIM);
        l.text = "SAVED WIFI";
        lv_area_t nta = {x + 12, y + 7, x + w - 12, y + 24};
        lv_draw_label(layer, &l, &nta);
        l.font = &bc_22;
        l.color = lv_color_hex(has_ssid ? C_TEXT : C_MUTED);
        l.text = has_ssid ? ssid_disp : "(NOT SET)";
        lv_area_t nva = {x + 12, y + 25, x + w - 12, y + h - 4};
        lv_draw_label(layer, &l, &nva);

        pl_sys_ui_rect(PL_SYS_WIFI_FORGET, &x, &y, &w, &h);
        lv_area_t fa = {x, y, x + w - 1, y + h - 1};
        lv_draw_fill(layer, &f, &fa);
        b.width = 1;
        b.color = lv_color_hex(C_TILE_BRD);
        lv_draw_border(layer, &b, &fa);
        l.font = &bc_17;
        l.align = LV_TEXT_ALIGN_CENTER;
        l.color = lv_color_hex(has_ssid ? C_TEXT : C_MUTED);
        l.text = "FORGET";
        lv_area_t fta = {x + 4, y + (h - 18) / 2, x + w - 5, y + h - 4};
        lv_draw_label(layer, &l, &fta);

        for (int k = 0; k < 2; k++) {
            pl_sys_ui_rect(k ? PL_SYS_CONSOLE : PL_SYS_SEQ_E3, &x, &y, &w, &h);
            lv_area_t box = {x, y, x + w - 1, y + h - 1};
            lv_draw_fill(layer, &f, &box);
            b.color = lv_color_hex(C_ACCENT);
            lv_draw_border(layer, &b, &box);
            l.color = lv_color_hex(C_TEXT);
            l.text = k ? "CONSOLE" : ul_hits() ? "SEQ E3   HITS" : "SEQ E3   STEP";
            box.y1 += 15;
            lv_draw_label(layer, &l, &box);
        }

        // Две кнопки с удержанием 1 с: обновление по WiFi и мост для агента.
        const int ids[2] = {PL_SYS_OTA_ENTER, PL_SYS_AGENT};
        const char *titles[2] = {"WIFI UPDATE", "AGENT MODE"};
        const char *subs[2] = {"HOLD 1s: OTA", "HOLD 1s: WIFI + LOGS"};
        const int holds[2] = {u.sys_ota_hold, u.sys_agent_hold};
        const uint32_t t0[2] = {u.sys_ota_t0, u.sys_agent_t0};
        for (int k = 0; k < 2; k++) {
            pl_sys_ui_rect(ids[k], &x, &y, &w, &h);
            lv_area_t ba = {x, y, x + w - 1, y + h - 1};
            lv_draw_fill(layer, &f, &ba);
            if (holds[k]) {
                uint32_t held = u.now >= t0[k] ? u.now - t0[k] : 0;
                if (held > 1000) {
                    held = 1000;
                }
                int hw = (int)(held * (uint32_t)(w - 12) / 1000u);
                if (hw > 0) {
                    lv_draw_fill_dsc_t ff;
                    lv_draw_fill_dsc_init(&ff);
                    ff.radius = 8;
                    ff.color = lv_color_hex(ui_mix(C_ACCENT, C_BAR, 140));
                    lv_area_t fill = {x + 6, y + 6, x + 6 + hw, y + h - 7};
                    lv_draw_fill(layer, &ff, &fill);
                }
            }
            b.width = holds[k] ? 2 : 1;
            b.color = lv_color_hex(C_ACCENT);
            lv_draw_border(layer, &b, &ba);
            l.font = &bc_17;
            l.align = LV_TEXT_ALIGN_CENTER;
            l.color = lv_color_hex(C_ACCENT);
            l.text = titles[k];
            lv_area_t ta = {x + 6, y + 4, x + w - 7, y + 24};
            lv_draw_label(layer, &l, &ta);
            l.font = &bc_15;
            l.color = lv_color_hex(C_DIM);
            l.text = holds[k] ? "HOLDING..." : subs[k];
            lv_area_t sa = {x + 6, y + 25, x + w - 7, y + h - 2};
            lv_draw_label(layer, &l, &sa);
        }
        return;
    }

    if (u.overlay != OVL_VAL) {
        return;
    }
    int page = u.pick_tp, enc = u.pick_te;
    const uint8_t *raw = pl_model_raw(pick_m, page);
    int cur = raw[enc], n = pl_pick_count(page, enc, raw);
    uint32_t pc = pl_view_page_color(u.pick_page);
    f.radius = 10;
    b.radius = 10;
    l.font = &bc_17;
    char buf[12];
    for (int s = 0; s < n; s++) {
        int t = pl_pick_value(page, enc, raw, s), x, y, w, h;
        pl_pick_rect(n, s, &x, &y, &w, &h);
        lv_area_t a = {x, y, x + w - 1, y + h - 1};
        lv_draw_fill(layer, &f, &a);
        b.width = t == cur ? 2 : 1;
        b.color = lv_color_hex(t == cur ? pc : C_TILE_BRD);
        lv_draw_border(layer, &b, &a);
        l.text = pl_value_text(page, enc, t, raw, buf);
        l.color = lv_color_hex(t == cur ? pc : C_TEXT);
        lv_area_t ta = {a.x1 + 2, a.y1 + (h - 16) / 2, a.x2 - 2, a.y2};
        lv_draw_label(layer, &l, &ta);
    }
}

// Поверх карточки: кнопка или признак списка, у цели модулятора - точка действующего значения на дуге базы.
static void card_draw(lv_event_t *e)
{
    const knob_t *k = lv_event_get_user_data(e);
    if (!k->lab[0]) {
        return;
    }
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t c;
    lv_obj_get_coords(k->card, &c);
    lv_draw_fill_dsc_t f;
    lv_draw_fill_dsc_init(&f);
    if (k->kind == PL_PICK_GRID) {
        f.radius = 2;
        f.color = lv_color_hex(C_MUTED);
        lv_area_t a = {c.x1 + 118, c.y1 + 54, c.x1 + 137, c.y1 + 56};
        lv_draw_fill(layer, &f, &a);
    } else if (k->kind != PL_PICK_NONE) {
        int lit = k->lit > 0;
        f.radius = 10;
        f.color = lv_color_hex(lit ? k->color : C_TRACK);
        lv_area_t a = {c.x1 + 8, c.y1 + 16, c.x1 + 59, c.y1 + 49};
        lv_draw_fill(layer, &f, &a);
        lv_draw_label_dsc_t l;
        lv_draw_label_dsc_init(&l);
        l.font = &bc_17;
        l.align = LV_TEXT_ALIGN_CENTER;
        l.color = lv_color_hex(lit ? C_BG : C_TEXT);
        l.text = k->pill;
        l.text_local = 1;
        lv_area_t ta = {a.x1, a.y1 + 8, a.x2, a.y2};
        lv_draw_label(layer, &l, &ta);
    }
    if (k->eff >= 0) {
        f.radius = 5;
        f.color = lv_color_hex(C_MOD);
        lv_area_t a = {c.x1 + k->eff_x - 5, c.y1 + k->eff_y - 5, c.x1 + k->eff_x + 4, c.y1 + k->eff_y + 4};
        lv_draw_fill(layer, &f, &a);
    }
}

static void build(void)
{
    lv_obj_t *scr = lv_screen_active();
    lv_obj_set_style_bg_color(scr, lv_color_hex(C_BG), 0);
    lv_obj_set_scrollable(scr, false);

    u.bar = ui_box(scr, 0, 0, W, TOP_H, C_BAR);
    lv_obj_add_event_cb(u.bar, bar_draw, LV_EVENT_DRAW_MAIN, NULL);

    u.tabs = ui_box(scr, 0, TOP_H, W, PL_IA_TABS_H, C_BG);
    lv_obj_add_event_cb(u.tabs, tabs_draw, LV_EVENT_DRAW_MAIN, NULL);

    u.dock = ui_box(scr, 0, DOCK_Y, W, PL_IA_DOCK_H, C_BAR);
    lv_obj_add_event_cb(u.dock, dock_draw, LV_EVENT_DRAW_MAIN, NULL);

    // Сетка 3x5 из 15 карточек 150x66 между полосой вкладок и доком.
    u.grid = ui_box(scr, 0, WORK_Y, W, WORK_H, C_BG);
    for (int i = 0; i < KNOBS; i++) {
        knob_t *k = &u.knob[i];
        int x, y;
        pl_grid_rect(i, &x, &y);
        k->card = ui_box(u.grid, x, y - WORK_Y, PL_CARD_W, PL_CARD_H, C_TILE);
        lv_obj_set_style_radius(k->card, UI_R, 0);
        lv_obj_set_style_border_width(k->card, 1, 0);
        lv_obj_set_style_border_color(k->card, lv_color_hex(C_TILE_BRD), 0);

        k->arc = arc(k->card, KNOB_D, 6);
        lv_obj_set_pos(k->arc, 8, 9);
        k->val = ui_label(k->arc, &bc_17, C_TEXT);
        lv_obj_align(k->val, LV_ALIGN_CENTER, 0, 0);

        k->pdot = ui_box(k->card, 132, 9, 9, 9, C_MUTED);
        lv_obj_set_style_radius(k->pdot, 5, 0);
        lv_obj_set_style_border_width(k->pdot, 2, 0);

        k->name = ui_label(k->card, &bc_15, C_TEXT);
        lv_obj_set_width(k->name, 66);
        lv_obj_set_pos(k->name, 64, 9);

        k->sub = ui_label(k->card, &bc_15, C_MUTED);
        lv_obj_set_size(k->sub, 78, 16);
        lv_label_set_long_mode(k->sub, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(k->sub, 64, 42);

        k->empty_dot = ui_box(k->card, 72, 30, 6, 6, C_TRACK);
        lv_obj_set_style_radius(k->empty_dot, 3, 0);

        lv_obj_add_event_cb(k->card, card_draw, LV_EVENT_DRAW_POST, k);
        k->pill[0] = k->srcs[0] = 0;
        k->v = k->held = k->grabbed = k->kind = k->lit = -1;
        k->eff = -1;
        k->color = k->src_color = 0;
        k->lo = k->hi = -1;
        strcpy(k->lab, "?");
    }
    um_build(u.grid);

    // Захват: круглый медальон с большой дугой в центре рабочей области поверх сетки.
    u.big_box = ui_box(u.grid, PL_CENTER - BIG_BOX / 2, (WORK_H - BIG_BOX) / 2, BIG_BOX, BIG_BOX, C_FIELD);
    lv_obj_set_style_radius(u.big_box, BIG_BOX / 2, 0);
    lv_obj_set_style_border_width(u.big_box, 2, 0);
    lv_obj_set_style_border_color(u.big_box, lv_color_hex(C_RING), 0);

    u.big = arc(u.big_box, BIG_D, 16);
    lv_obj_set_style_arc_color(u.big, lv_color_hex(C_TRACK), LV_PART_MAIN);
    lv_obj_center(u.big);
    u.big_name = ui_label(u.big, &bc_17, C_DIM);
    lv_obj_align(u.big_name, LV_ALIGN_CENTER, 0, -40);
    u.big_val = ui_label(u.big, &bc_58, C_ACCENT);
    lv_obj_align(u.big_val, LV_ALIGN_CENTER, 0, 4);
    u.big_sub = ui_label(u.big, &bc_15, C_BSP);
    lv_obj_align(u.big_sub, LV_ALIGN_CENTER, 0, 44);

    u.bsp_mark = ui_box(u.big_box, 0, 0, 16, 16, C_BG);
    lv_obj_set_style_bg_opa(u.bsp_mark, LV_OPA_TRANSP, 0);
    lv_obj_set_style_radius(u.bsp_mark, 8, 0);
    lv_obj_set_style_border_color(u.bsp_mark, lv_color_hex(C_BSP), 0);
    lv_obj_set_style_border_width(u.bsp_mark, 3, 0);

    u.qmod_btn = ui_box(u.grid, 388, 6, 84, 40, C_TILE);
    lv_obj_set_style_radius(u.qmod_btn, 10, 0);
    lv_obj_set_style_border_width(u.qmod_btn, 2, 0);
    lv_obj_set_style_border_color(u.qmod_btn, lv_color_hex(C_MOD), 0);
    lv_obj_t *qml = ui_label(u.qmod_btn, &bc_17, C_MOD);
    lv_label_set_text(qml, "+MOD");
    lv_obj_center(qml);
    ui_show(u.qmod_btn, 0);

    u.learn_btn = ui_box(u.grid, 8, 6, 84, 40, C_TILE);
    lv_obj_set_style_radius(u.learn_btn, 10, 0);
    lv_obj_set_style_border_width(u.learn_btn, 2, 0);
    lv_obj_set_style_border_color(u.learn_btn, lv_color_hex(C_BSP), 0);
    lv_obj_t *learn = ui_label(u.learn_btn, &bc_17, C_BSP);
    lv_label_set_text(learn, "LEARN");
    lv_obj_center(learn);
    ui_show(u.learn_btn, 0);
    uc_build(scr);
    ug_build(scr);
    us_build(scr);
    ud_build(scr);
    up_build(scr);
    udw_build(scr);
    upf_build(scr);

    // Полоса из восьми барабанов под вкладками: поверх сетки карточек и экрана Grids,
    // ниже оверлеев выбора и всплывашки. Рисует себя сама.
    u.drum_bar = ui_box(scr, 0, WORK_Y, W, DRUM_H, C_BG);
    lv_obj_add_event_cb(u.drum_bar, drum_draw, LV_EVENT_DRAW_MAIN, NULL);
    ui_show(u.drum_bar, 0);

    u.pick = ui_box(scr, 0, TOP_H, W, W - TOP_H, C_BG);
    lv_obj_add_event_cb(u.pick, pick_draw, LV_EVENT_DRAW_MAIN, NULL);
    ui_show(u.pick, 0);

    // Подробности целей макроса нужны только при его перетаскивании на экране.
    u.toast = ui_box(scr, 20, W - 110, W - 40, 96, C_TOAST);
    lv_obj_set_style_radius(u.toast, 16, 0);
    lv_obj_set_style_border_width(u.toast, 2, 0);
    lv_obj_set_style_border_color(u.toast, lv_color_hex(C_ACCENT), 0);
    u.toast_name = ui_label(u.toast, &bc_22, C_TEXT);
    lv_obj_align(u.toast_name, LV_ALIGN_TOP_LEFT, 16, 8);
    u.toast_val = ui_label(u.toast, &bc_32, C_ACCENT);
    lv_obj_align(u.toast_val, LV_ALIGN_TOP_RIGHT, -16, 2);
    for (int i = 0; i < PL_TARGETS; i++) {
        int cw = (W - 40 - 32) / PL_TARGETS;
        u.chip_page[i] = ui_label(u.toast, &bc_15, C_DIM);
        lv_obj_set_pos(u.chip_page[i], 16 + i * cw, 46);
        u.chip_val[i] = ui_label(u.toast, &bc_17, C_TEXT);
        lv_obj_set_size(u.chip_val[i], cw - 6, 18);
        lv_label_set_long_mode(u.chip_val[i], LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(u.chip_val[i], 16 + i * cw, 64);
    }
    ui_show(u.toast, 0);
    ul_build(scr);

    u.group = PL_GRP_PERF;
    u.cur_proj = -1;
    u.proj_dlg = PL_PROJ_DLG_NONE;
    u.proj_target = -1;
    snprintf(u.prj_btn, sizeof u.prj_btn, "PRJ");
    u.page = 1;
    u.drum = PL_DRUM_KICK;
    u.drawn_drum = -1;
    u.drum_layout = -1;
    u.grab = u.pick_page = u.drawn_grab = u.flash_cell = -1;
    u.drawn_tabs = u.drawn_dock = u.drawn_pick = -1;
    u.drawn_qmod_btn = 0;
    u.big_sym = -1;
}

// На SOUND сетка ужимается под полосу барабанов: 4 ряда по 3 карточки, лишние ручки прячутся.
static void layout_cards(void)
{
    int sound = in_drums_sound_view();
    int key = sound ? 1 + u.drum + 8 * u.drum_pg : 0;
    if (u.drum_layout == key) {
        return;
    }
    u.drum_layout = key;
    int visible = sound ? pl_drum_page_count(u.drum, u.drum_pg) : KNOBS;
    for (int i = 0; i < KNOBS; i++) {
        knob_t *k = &u.knob[i];
        int x, y;
        pl_grid_rect(i, &x, &y);
        lv_obj_set_pos(k->card, x, y - WORK_Y + (sound ? DRUM_H : 0));
        ui_show(k->card, i < visible);
    }
    lv_obj_set_pos(u.big_box, PL_CENTER - BIG_BOX / 2, (WORK_H - BIG_BOX) / 2 + (sound ? DRUM_H / 2 : 0));
    lv_obj_set_pos(u.qmod_btn, 388, 6 + (sound ? DRUM_H : 0));
    lv_obj_set_pos(u.learn_btn, 8, 6 + (sound ? DRUM_H : 0));
}

static void style_knob_grab(knob_t *k, int grabbed)
{
    if (k->grabbed == grabbed) {
        return;
    }
    k->grabbed = grabbed;
    if (!k->lab[0]) {
        return;
    }
    lv_obj_set_style_border_width(k->card, grabbed ? 2 : 1, 0);
    lv_obj_set_style_border_color(k->card, lv_color_hex(grabbed ? k->color : C_TILE_BRD), 0);
    lv_obj_set_style_text_color(k->name, lv_color_hex(grabbed ? k->color : C_TEXT), 0);
}

static void card_setup(knob_t *k, int idx, const pl_cell_t *c, int kind)
{
    int on = c->label != NULL, button = kind == PL_PICK_TOGGLE || kind == PL_PICK_TRIGGER;
    snprintf(k->lab, sizeof k->lab, "%s", on ? c->label : "");
    lv_obj_set_style_bg_color(k->card, lv_color_hex(on ? C_TILE : C_TILE_EMPTY), 0);
    ui_show(k->arc, on && !button);
    k->kind = on ? kind : PL_PICK_NONE;
    k->lit = -1;
    lv_obj_invalidate(k->card);
    ui_show(k->name, on);
    ui_show(k->sub, on);
    ui_show(k->pdot, on);
    ui_show(k->empty_dot, !on);
    if (on) {
        lv_arc_set_range(k->arc, c->lo, c->hi);
        lv_arc_set_mode(k->arc, c->bipolar ? LV_ARC_MODE_SYMMETRICAL : LV_ARC_MODE_NORMAL);
        if (k->color != c->color) {
            lv_obj_set_style_arc_color(k->arc, lv_color_hex(c->color), LV_PART_INDICATOR);
        }
        ui_text(k->name, k->lab);
    }
    snprintf(k->srcs, sizeof k->srcs, "%s", on && c->src ? c->src : "");
    if (on) {
        char sub[16];
        if (k->srcs[0]) {
            snprintf(sub, sizeof sub, "%s", k->srcs);
        } else {
            snprintf(sub, sizeof sub, "E%d", idx + 2);
        }
        ui_text(k->sub, sub);
    }
    k->src_color = c->src_color;
    k->color = c->color;
    k->lo = c->lo, k->hi = c->hi, k->bipolar = c->bipolar;
    k->v = k->held = -1;
    k->eff = -1;
    k->grabbed = -1;
    style_knob_grab(k, 0);
    u.drawn_grab = -1;
}

static void place_mark(int pos, int lo, int hi)
{
    float f = hi > lo ? (float)(pos - lo) / (float)(hi - lo) : 0.0f;
    f = f < 0.0f ? 0.0f : f > 1.0f ? 1.0f : f;
    float a = (135.0f + 270.0f * f) * (float)M_PI / 180.0f;
    float r = (BIG_D - 14) / 2.0f;
    int c = BIG_BOX / 2;
    lv_obj_set_pos(u.bsp_mark, c + (int)lroundf(r * cosf(a)) - 8, c + (int)lroundf(r * sinf(a)) - 8);
}

static void draw_page(const pl_model_t *m)
{
    pl_cell_t cell;
    for (int i = 0; i < KNOBS; i++) {
        knob_t *k = &u.knob[i];
        int page, enc;
        if (!view_slot(i, &page, &enc)) {
            continue; // у барабана ручек меньше, чем ячеек
        }
        pl_view_cell(m, page, enc, &cell);
        int target_p = page, target_e = enc;
        if (pl_mix_is(page) || pl_is_shape(page)) pl_view_mix(m,page,enc,&target_p,&target_e);
        char marked[48];
        for (int j = 0; cell.label && j < 3; j++) {
            pl_lid_target_t ktarget = ul_state()->turn[j];
            if (ktarget.page == target_p && ktarget.enc == target_e) {
                snprintf(marked,sizeof marked,"E%d %.16s",j+1,cell.label);
                cell.label = marked;
                break;
            }
        }
        int tp, te, kind = pl_pick_view(m, page, enc, &tp, &te);
        if (k->kind != kind || strcmp(k->lab, cell.label ? cell.label : "") != 0 || k->color != cell.color ||
            k->lo != cell.lo || k->hi != cell.hi || k->bipolar != cell.bipolar ||
            strcmp(k->srcs, cell.src ? cell.src : "") != 0 || k->src_color != cell.src_color) {
            card_setup(k, enc - 1, &cell, kind);
        }
        if (!k->lab[0]) {
            continue;
        }
        if (cell.v != k->v) {
            lv_arc_set_value(k->arc, cell.v);
            ui_text(k->val, cell.text);
            if (kind == PL_PICK_TOGGLE || kind == PL_PICK_TRIGGER) {
                snprintf(k->pill, sizeof k->pill, "%s", kind == PL_PICK_TRIGGER ? "GO" : cell.text);
                lv_obj_invalidate(k->card);
            }
            k->v = cell.v;
        }
        if (cell.eff != k->eff) {
            k->eff = cell.eff;
            if (k->eff >= 0) {
                float f = cell.hi > cell.lo ? (float)(cell.eff - cell.lo) / (float)(cell.hi - cell.lo) : 0.0f;
                f = f < 0.0f ? 0.0f : f > 1.0f ? 1.0f : f;
                float a = (135.0f + 270.0f * f) * (float)M_PI / 180.0f;
                k->eff_x = 32 + (int)lroundf(21.0f * cosf(a));
                k->eff_y = 33 + (int)lroundf(21.0f * sinf(a));
            }
            lv_obj_invalidate(k->card);
        }
        int lit = kind == PL_PICK_TRIGGER  ? (u.flash_cell == i && (int32_t)(u.flash_until - u.now) > 0)
                  : kind == PL_PICK_TOGGLE ? pl_pick_next(tp, te, pl_model_raw(m, tp), cell.v) < cell.v
                                           : 0;
        if (lit != k->lit) {
            k->lit = lit;
            lv_obj_invalidate(k->card);
        }
        int bpos = m->bsp_pos[enc];
        int held = cell.held && bpos != 0xFF;
        if (held != k->held) {
            uint32_t lc = held ? C_BSP : k->color;
            lv_obj_set_style_bg_color(k->pdot, lv_color_hex(lc), 0);
            lv_obj_set_style_border_color(k->pdot, lv_color_hex(ui_mix(lc, C_TILE, 141)), 0);
            uint32_t sc = held ? C_BSP : k->srcs[0] ? ui_mix(k->src_color, C_TILE, 77) : C_MUTED;
            lv_obj_set_style_text_color(k->sub, lv_color_hex(sc), 0);
            k->held = held;
        }
    }

    int g = u.grab;
    if (g != u.drawn_grab) {
        if (u.drawn_grab >= 0 && u.drawn_grab < KNOBS) {
            style_knob_grab(&u.knob[u.drawn_grab], 0);
        }
        if (g >= 0 && g < KNOBS) {
            style_knob_grab(&u.knob[g], 1);
        }
        u.drawn_grab = g;
    }

    ui_show(u.big_box, g >= 0);
    if (g < 0) {
        return;
    }
    int page, enc;
    if (!view_slot(g, &page, &enc)) {
        return;
    }
    pl_view_cell(m, page, enc, &cell);
    if (u.big_sym != cell.bipolar) {
        lv_arc_set_mode(u.big, cell.bipolar ? LV_ARC_MODE_SYMMETRICAL : LV_ARC_MODE_NORMAL);
        u.big_sym = cell.bipolar;
    }
    if (lv_arc_get_min_value(u.big) != cell.lo || lv_arc_get_max_value(u.big) != cell.hi) {
        lv_arc_set_range(u.big, cell.lo, cell.hi);
    }
    if (lv_arc_get_value(u.big) != cell.v) {
        lv_arc_set_value(u.big, cell.v);
    }
    uint32_t c = u.knob[g].color;
    if (u.big_color != c) {
        lv_obj_set_style_arc_color(u.big, lv_color_hex(c), LV_PART_INDICATOR);
        lv_obj_set_style_text_color(u.big_val, lv_color_hex(c), 0);
        lv_obj_set_style_border_color(u.big_box, lv_color_hex(c), 0);
        u.big_color = c;
    }
    ui_text(u.big_val, cell.text);
    char head[40];
    if (cell.src && (pl_mix_is(page) || (is_user(page) && pl_view_is_alias(m, page - PL_USER_FIRST, enc)))) {
        snprintf(head, sizeof head, "E%d  %s / %s", enc + 1, cell.src, u.knob[g].lab);
    } else {
        snprintf(head, sizeof head, "E%d  %s", enc + 1, u.knob[g].lab);
    }
    ui_text(u.big_name, head);
    int bpos = m->bsp_pos[enc];
    int held = cell.held && bpos != 0xFF;
    ui_show(u.bsp_mark, held);
    if (held) {
        place_mark(bpos, cell.lo, cell.hi);
        char bsp_txt[20];
        snprintf(bsp_txt, sizeof bsp_txt, "BSP %d", bpos);
        ui_text(u.big_sub, bsp_txt);
    } else {
        ui_text(u.big_sub, "");
    }
}

static void draw_chips(const pl_model_t *m, int page, int enc)
{
    for (int i = 0; i < PL_TARGETS; i++) {
        int te, tp = pl_view_target(m, page, enc, i, &te);
        pl_cell_t t;
        if (tp < 0) {
            ui_text(u.chip_page[i], "");
            ui_text(u.chip_val[i], "");
            continue;
        }
        pl_view_cell(m, tp, te, &t);
        char line[28];
        snprintf(line, sizeof line, "%s %s", t.label ? t.label : "?", t.text);
        ui_text(u.chip_page[i], pl_view_page_name(tp));
        ui_text(u.chip_val[i], line);
        lv_obj_set_style_text_color(u.chip_val[i], lv_color_hex(pl_page_color(tp)), 0);
    }
}

static void draw_macro_details(const pl_model_t *m)
{
    int page = view_page(), enc = u.grab + 1;
    int on = !overlay_on() && u.grab >= 0 && is_user(page) && !pl_view_is_alias(m, page - PL_USER_FIRST, enc);
    pl_cell_t cell;
    if (on) {
        pl_view_cell(m, page, enc, &cell);
        on = cell.label != NULL;
    }
    ui_show(u.toast, on);
    if (!on) return;
    uint32_t pc = pl_view_page_color(page);
    if (u.toast_color != pc) {
        lv_obj_set_style_border_color(u.toast, lv_color_hex(pc), 0);
        lv_obj_set_style_text_color(u.toast_val, lv_color_hex(pc), 0);
        u.toast_color = pc;
    }
    char line[48];
    snprintf(line, sizeof line, "%s / %s", pl_view_page_name(page), cell.label);
    ui_text(u.toast_name, line);
    ui_text(u.toast_val, cell.text);
    draw_chips(m, page, enc);
}

static void release_all(pl_model_t *m)
{
    uc_xy_release(m);
    ug_release(m);
    us_release();
    ud_release();
    upf_release(m);
    u.grab = -1;
}

void ui_open_morph(void)
{
    u.overlay = OVL_MORPH;
}

static void open_qmod(const pl_model_t *m, int vp, int venc, int tp, int te)
{
    u.qm_vp = vp;
    u.qm_venc = venc;
    u.qm_tp = tp;
    u.qm_te = te;
    u.qm_mod = pl_qmod_default_mod(m, tp, te);
    u.qm_drag = PL_QM_NONE;
    u.qm_sent = -1;
    u.mod_arm = 0;
    u.grab = -1;
    u.overlay = OVL_QMOD;
}

// Открыть группу и вкладку: на вкладке с ручками сообщить страницу синту, чтобы энкодеры BSP крутили её.
static void select_tab(pl_model_t *m, int group, int tab, uint32_t ms, int from_bsp)
{
    release_all(m);
    us_close_pick();
    ud_close_pick();
    ud_set_drum(u.drum);
    u.overlay = OVL_NONE;
    u.ed.state = PL_EDIT_OFF;
    u.dish = 0;
    u.draw_view = 0;
    u.mod_arm = 0;
    u.flash_cell = -1;
    u.focus = u.focused = 0;
    if (group == PL_GRP_PERF) upf_home();
    u.group = group;
    if (tab >= 0 && tab < pl_ia_tabs(group)) {
        u.tab[group] = tab;
    }
    const pl_tab_t *x = cur_tab();
    if (!x) {
        return;
    }
    if (x->kind == PL_TAB_SEQ) {
        us_set_synth(x->page);
        return;
    }
    u.page = x->kind == PL_TAB_USER ? PL_USER_FIRST + u.user
           : x->kind == PL_TAB_MOD  ? PL_PAGE_MOD1 + u.mod
                                    : x->page;
    if (drums_sound_tab() || (drum_tab() == DRTAB_SEQ && !u.drums_grids_view)) {
        u.page = pl_drum_page(u.drum); // SOUND и STEPS - страница выбранного барабана
    }
    if (!from_bsp) {
        link_page(u.page);
        pl_model_page_sent(m, ms);
    }
}

void ui_open_page(pl_model_t *m, int page, uint32_t ms)
{
    int g, t;
    if (pl_ia_find(page, -1, &g, &t, NULL)) select_tab(m, g, t, ms, 0);
}

// Тап по полосе барабанов: выбор не меняет вкладку, на SOUND переводит страницу синта.
static void drum_select(pl_model_t *m, int drum, uint32_t ms)
{
    u.focus = u.focused = 0;
    if (drum < 0 || drum >= PL_DRUMS) {
        return;
    }
    if (drum == u.drum && pl_drum_count(drum) > DRUM_CARDS) {
        u.drum_pg ^= 1; // повторный тап по барабану с лишними ручками листает карточки
    } else {
        u.drum_pg = 0;
    }
    u.drum = drum;
    ud_set_drum(drum);
    u.grab = -1;
    if (drums_sound_tab() || (drum_tab() == DRTAB_SEQ && !u.drums_grids_view)) {
        u.grab = -1;
        u.page = pl_drum_page(drum);
        link_page(u.page);
        pl_model_page_sent(m, ms);
    }
}

// Страница для повтора PL_PAGE синту (-1 - экран без своей страницы ручек).
static int active_bsp_page(void)
{
    if (overlay_on() || u.group == PL_GRP_PERF) {
        return -1;
    }
    if (u.dish) {
        return PL_PAGE_PETRI;
    }
    const pl_tab_t *t = cur_tab();
    return t && t->kind != PL_TAB_SEQ ? u.page : -1;
}

// Правка ручки: на вкладке MIX шлём прямо в цель на штатной странице.
static void set_knob(pl_model_t *m, int page, int enc, int v)
{
    int tp, te;
    if (pl_mix_is(page) || pl_is_shape(page)) {
        if (!pl_view_mix(m, page, enc, &tp, &te)) {
            return;
        }
        page = tp, enc = te;
    }
    if (pl_model_local_set(m, page, enc, v)) {
        link_set(page, enc, v);
    }
}

void ui_open_pick(int page, int enc)
{
    u.pick_page = u.pick_tp = page;
    u.pick_enc = u.pick_te = enc;
    u.overlay = OVL_VAL;
    u.val_back = OVL_NONE;
}

static void card_tap(pl_model_t *m, int cell, uint32_t ms)
{
    int page, enc, tp, te;
    if (!view_slot(cell, &page, &enc)) {
        return;
    }
    int kind = pl_pick_view(m, page, enc, &tp, &te);
    if (kind == PL_PICK_NONE) { u.focus = cell; u.focused = 1; }
    int sub = pl_pick_sub(tp, te, pl_model_raw(m, tp));
    if (sub >= 0) {
        u.grab = -1;
        u.sub = sub;
        u.overlay = OVL_SUB;
        return;
    }
    switch (kind) {
    case PL_PICK_GRID:
        u.pick_page = page, u.pick_enc = enc, u.pick_tp = tp, u.pick_te = te;
        u.overlay = OVL_VAL;
        u.val_back = OVL_NONE;
        break;
    case PL_PICK_TOGGLE:
        set_knob(m, page, enc, pl_pick_next(tp, te, pl_model_raw(m, tp), pl_model_raw(m, tp)[te]));
        break;
    case PL_PICK_TRIGGER: {
        int lo, hi;
        pl_knob_range(tp, te, pl_model_raw(m, tp), &lo, &hi);
        set_knob(m, page, enc, hi);
        set_knob(m, page, enc, lo);
        u.flash_cell = cell;
        u.flash_until = ms + FLASH_MS;
        break;
    }
    default:
        break;
    }
}

static void knob_input(pl_model_t *m, int ev, int down, int x, int y, int x0, int y0)
{
    int moved = abs(x - x0) > PL_SLOP_PX || abs(y - y0) > PL_SLOP_PX;
    int drag = u.press.state == 2 || (u.press.state == 3 && moved);
    if (down && u.grab < 0 && (ev == PL_PRESS_HOLD || drag)) {
        int i = cell_at(x0, y0), tp, te, page, enc;
        pl_cell_t cell;
        int have = i >= 0 && i < KNOBS && view_slot(i, &page, &enc);
        if (have) {
            pl_view_cell(m, page, enc, &cell);
        }
        int kind = have ? pl_pick_view(m, page, enc, &tp, &te) : PL_PICK_NONE;
        int can = have && (kind == PL_PICK_NONE && pl_pick_sub(tp, te, pl_model_raw(m, tp)) < 0 ? 1
                                                                                               : pl_pick_grab(tp, te, pl_model_raw(m, tp), !drag));
        if (have && cell.label && m->have && can) {
            pl_turn_begin(&u.turn, x, y - RING_DY, cell.v, cell.lo, cell.hi);
            pl_turn_skip(&u.turn, cell.skip);
            u.grab = i;
            u.sent = cell.v;
        }
    }
    if (u.grab >= 0 && ev == PL_PRESS_RELEASE && !moved) { u.focus = u.grab; u.focused = 1; }
    if (!down || ev == PL_PRESS_RELEASE || ev == PL_PRESS_END || ev == PL_PRESS_TAP) {
        u.grab = -1;
    }
    if (u.grab >= 0 && down) {
        int page, enc;
        int v = pl_turn_move(&u.turn, x, y - RING_DY);
        if (v != u.sent && view_slot(u.grab, &page, &enc)) {
            set_knob(m, page, enc, v);
            u.sent = v;
        }
    }
}

static void edit_input(pl_model_t *m, int ev, int down, int x, int y, int x0, int y0, int x1, int y1, int tap,
                       int nav, uint32_t held_ms)
{
    pl_custom_edit_t out;
    pl_mod_edit_t mout;
    if (y0 < TOP_H) {
        if (nav == PL_NAV_CLOSE) {
            u.ed.state = PL_EDIT_OFF;
        } else if (nav == PL_NAV_ACTION) {
            pl_edit_back(&u.ed);
        }
        return;
    }
    int cell = pl_grid_cell(x0, y0);
    switch (u.ed.state) {
    case PL_EDIT_SLOTS:
        if (tap && cell >= 0 && cell == pl_grid_cell(x1, y1)) {
            pl_edit_slot(&u.ed, cell + 1);
        }
        break;
    case PL_EDIT_PICK_PAGE: {
        int p = pl_pick_at(PL_PAGES, x0, y0);
        if (tap && p >= 0 && p == pl_pick_at(PL_PAGES, x1, y1)) {
            if (u.ed.mod) {
                pl_edit_mod_page(&u.ed, m, p);
            } else {
                pl_edit_page(&u.ed, p);
            }
        }
        break;
    }
    case PL_EDIT_PICK_KNOB:
        if (tap && cell >= 0 && cell == pl_grid_cell(x1, y1)) {
            if (u.ed.mod && pl_edit_mod_knob(&u.ed, m, cell + 1, &mout)) {
                link_mod_edit(&mout);
            } else if (!u.ed.mod && pl_edit_knob(&u.ed, m, cell + 1, &out)) {
                link_custom_edit(&out);
            }
        }
        break;
    default:
        uc_edit_input(m, &u.ed, ev, down, x, y, x0, y0, held_ms);
        break;
    }
}

static void ovl_msg_set(const char *txt, int ok, uint32_t ms)
{
    snprintf(u.ovl_msg, sizeof u.ovl_msg, "%s", txt);
    u.ovl_msg_ok = ok;
    u.ovl_msg_until = ms + 1800;
}

static void proj_set_current(int slot)
{
    u.cur_proj = slot;
    u.proj_ui_rev++;
    if (sys_cfg_proj() != slot) {
        sys_cfg_proj_set(slot);
    }
}

static void proj_save(int slot, const pl_model_t *m, uint32_t ms)
{
    u.proj_dlg = PL_PROJ_DLG_NONE;
    char b[24];
    if (!m || !pl_model_linked(m, ms)) {
        ovl_msg_set("NO SYNTH LINK", 0, ms);
    } else if (!pstore_proj_save(slot, m)) {
        ovl_msg_set("SAVE FAILED", 0, ms);
    } else {
        proj_set_current(slot);
        snprintf(b, sizeof b, "SAVED P%02u", (unsigned)(slot & 15) + 1);
        ovl_msg_set(b, 1, ms);
    }
    u.proj_ui_rev++;
}

static void proj_load(int slot, pl_model_t *m, uint32_t ms)
{
    u.proj_dlg = PL_PROJ_DLG_NONE;
    if (!m || !pl_model_linked(m, ms)) {
        ovl_msg_set("NO SYNTH LINK", 0, ms);
        u.proj_ui_rev++;
        return;
    }
    // Слот читается в свой буфер pstore: идущая отправка в синт его не задевает.
    const pl_proj_blob_t *b = pstore_proj_stage(slot);
    if (!b || !pl_proj_apply_model(m, b)) {
        ovl_msg_set("LOAD FAILED", 0, ms);
        u.proj_ui_rev++;
        return;
    }
    proj_set_current(slot);
    u.proj_init_arm = 0;
    pl_proj_sync_start(&u.psync, b);
    u.overlay = OVL_NONE;
}

static void proj_dlg_answer(int ans, pl_model_t *m, uint32_t ms)
{
    int slot = u.proj_target, dlg = u.proj_dlg;
    if (dlg == PL_PROJ_DLG_LOAD) {
        if (ans == PL_PROJ_ANS_LOAD) {
            proj_load(slot, m, ms);
        } else {
            u.proj_dlg = PL_PROJ_DLG_NONE;
            u.proj_ui_rev++;
        }
    } else if (dlg == PL_PROJ_DLG_OVERWRITE) {
        if (ans == PL_PROJ_ANS_OVERWRITE) {
            proj_save(slot, m, ms);
        } else {
            u.proj_dlg = PL_PROJ_DLG_NONE;
            u.proj_ui_rev++;
        }
    } else if (dlg == PL_PROJ_DLG_SAVE_FIRST) {
        if (ans == PL_PROJ_ANS_SAVE) {
            if (u.cur_proj < 0 || !m || !pl_model_linked(m, ms) || !pstore_proj_save(u.cur_proj, m)) {
                u.proj_dlg = PL_PROJ_DLG_NONE;
                ovl_msg_set(!m || !pl_model_linked(m, ms) ? "NO SYNTH LINK" : "SAVE FAILED", 0, ms);
                u.proj_ui_rev++;
            } else {
                proj_load(slot, m, ms);
            }
        } else if (ans == PL_PROJ_ANS_DISCARD) {
            proj_load(slot, m, ms);
        } else {
            u.proj_dlg = PL_PROJ_DLG_NONE;
            u.proj_ui_rev++;
        }
    }
}

static void proj_tile(int slot, int hold, const pl_model_t *m, uint32_t ms)
{
    int used = pstore_proj_used(slot), is_cur = slot == u.cur_proj;
    int dirty = 0;
    if (!hold && used && !is_cur && u.cur_proj >= 0) {
        dirty = pstore_proj_dirty(u.cur_proj, m);
    }
    int act = pl_proj_tile_action(hold, used, is_cur, dirty);
    u.proj_target = slot;
    u.proj_init_arm = 0;
    if (act == PL_PROJ_ACT_SAVE) {
        proj_save(slot, m, ms);
        return;
    }
    if (act == PL_PROJ_ACT_ASK_OVERWRITE) {
        u.proj_dlg = PL_PROJ_DLG_OVERWRITE;
    } else if (act == PL_PROJ_ACT_ASK_LOAD) {
        u.proj_dlg = PL_PROJ_DLG_LOAD;
    } else if (act == PL_PROJ_ACT_ASK_SAVE_FIRST) {
        u.proj_dlg = PL_PROJ_DLG_SAVE_FIRST;
    } else if (is_cur) {
        char b[24];
        snprintf(b, sizeof b, "CURRENT P%02u", (unsigned)(slot & 15) + 1);
        ovl_msg_set(b, 1, ms);
    } else if (!used) {
        ovl_msg_set("EMPTY SLOT", 0, ms);
    }
    u.proj_ui_rev++;
}

static void overlay_input(pl_model_t *m, int ev, int down, int x, int y, int tap, int x0, int y0, int x1, int y1,
                          int nav, uint32_t ms)
{
    if (u.overlay == OVL_SUB) {
        if (y0 < TOP_H) {
            if (tap && nav == PL_NAV_CLOSE) {
                u.grab = -1;
                u.overlay = OVL_NONE;
            }
            return;
        }
        int cell = pl_grid_cell(x0, y0);
        if (tap && cell >= 0 && cell == pl_grid_cell(x1, y1)) {
            // Список подэкрана (шаг слайда, строй): тап - сетка значений, выбор возвращает в подэкран.
            int enc = cell + 1, tp, te;
            int kind = pl_pick_view(m, u.sub, enc, &tp, &te);
            if (kind == PL_PICK_GRID) {
                u.pick_page = u.sub, u.pick_enc = enc, u.pick_tp = tp, u.pick_te = te;
                u.overlay = OVL_VAL;
                u.val_back = OVL_SUB;
                u.grab = -1;
                return;
            }
            if (kind == PL_PICK_TOGGLE) {
                set_knob(m, u.sub, enc, pl_pick_next(tp, te, pl_model_raw(m, tp), pl_model_raw(m, tp)[te]));
                return;
            }
        }
        knob_input(m, ev, down, x, y, x0, y0);
        return;
    }
    if (u.overlay == OVL_QMOD) {
        if (y0 < TOP_H) {
            if (tap && nav == PL_NAV_CLOSE) {
                u.overlay = OVL_NONE;
            } else if (tap && nav == PL_NAV_ACTION) {
                int g = -1, t = -1;
                if (pl_ia_find(PL_PAGE_MOD1, -1, &g, &t, NULL)) {
                    u.mod = u.qm_mod;
                    select_tab(m, g, t, ms, 0);
                }
            }
            return;
        }
        int k = u.qm_mod;
        const uint8_t *mr = m->mod_knob[k];
        int shape = mr[1] < 8 ? mr[1] : 0, sync = mr[3], is_env = shape == PL_MOD_SHAPE_ENV;
        if (!down || ev == PL_PRESS_END || ev == PL_PRESS_RELEASE) {
            u.qm_drag = PL_QM_NONE;
            u.qm_sent = -1;
        }
        if (pl_press_began(&u.press)) {
            int idx = -1, id = pl_qmod_at(x0, y0, shape, sync, &idx);
            if (id == PL_QM_DEPTH || id == PL_QM_PAR1 || id == PL_QM_PAR2) {
                u.qm_drag = id;
                u.qm_sent = -1;
            }
        }
        if (down && u.qm_drag != PL_QM_NONE) {
            int v = pl_qmod_bar_val(u.qm_drag, shape, sync, x);
            if (v != u.qm_sent) {
                if (u.qm_drag == PL_QM_DEPTH) {
                    pl_mod_edit_t ed;
                    int has_ed = 0, denc = -1;
                    if (pl_qmod_set_depth(m, k, u.qm_tp, u.qm_te, v, &ed, &has_ed, &denc)) {
                        if (has_ed) {
                            link_mod_edit(&ed);
                        }
                        link_set(PL_PAGE_MOD1 + k, denc, v);
                    }
                } else {
                    int enc = u.qm_drag == PL_QM_PAR1 ? (is_env ? 6 : 2) : (is_env ? 7 : 8);
                    set_knob(m, PL_PAGE_MOD1 + k, enc, v);
                }
                u.qm_sent = v;
            }
            return;
        }
        if (tap) {
            int i1 = -1, i2 = -1, id = pl_qmod_at(x0, y0, shape, sync, &i1);
            if (id != PL_QM_NONE && id == pl_qmod_at(x1, y1, shape, sync, &i2) && i1 == i2) {
                if (id == PL_QM_MOD) {
                    u.qm_mod = i1;
                } else if (id == PL_QM_UNLINK) {
                    pl_mod_edit_t ed;
                    if (pl_qmod_unlink(m, k, u.qm_tp, u.qm_te, &ed)) {
                        link_mod_edit(&ed);
                        link_set(PL_PAGE_MOD1 + k, 9 + ed.idx, 64);
                    }
                } else if (id == PL_QM_SHAPE) {
                    set_knob(m, PL_PAGE_MOD1 + k, 1, i1);
                } else if (id == PL_QM_QUICK) {
                    int enc = is_env ? 4 : 3;
                    int v = is_env ? pl_qmod_trig_val(u.qm_tp, i1) : pl_qmod_sync_val(i1);
                    set_knob(m, PL_PAGE_MOD1 + k, enc, v);
                } else if (id == PL_QM_DEPTH) {
                    int v = pl_qmod_bar_val(PL_QM_DEPTH, shape, sync, x1);
                    pl_mod_edit_t ed;
                    int has_ed = 0, denc = -1;
                    if (pl_qmod_set_depth(m, k, u.qm_tp, u.qm_te, v, &ed, &has_ed, &denc)) {
                        if (has_ed) {
                            link_mod_edit(&ed);
                        }
                        link_set(PL_PAGE_MOD1 + k, denc, v);
                    }
                }
            }
        }
        return;
    }
    if (u.overlay == OVL_PROJ) {
        if (u.proj_dlg != PL_PROJ_DLG_NONE) {
            // Диалог забирает касания сетки целиком; тап мимо карточки отменяет.
            if (tap) {
                int b0 = pl_proj_dlg_at(u.proj_dlg, x0, y0);
                int b1 = pl_proj_dlg_at(u.proj_dlg, x1, y1);
                if (b0 >= 0 && b0 == b1) {
                    proj_dlg_answer(pl_proj_dlg_ans(u.proj_dlg, b0), m, ms);
                } else if (b0 == -1) {
                    u.proj_dlg = PL_PROJ_DLG_NONE;
                    u.proj_ui_rev++;
                }
            }
            return;
        }
        if (tap && y0 < TOP_H) {
            if (nav == PL_NAV_CLOSE) {
                u.proj_init_arm = 0;
                u.overlay = OVL_NONE;
            } else if (nav == PL_NAV_ACTION) {
                if (u.proj_init_arm && (int32_t)(u.proj_init_until - ms) > 0) {
                    u.proj_init_arm = 0;
                    proj_set_current(-1);
                    pl_proj_sync_start(&u.psync, NULL);
                    pl_proj_init_model(m);
                    if (m && pl_model_linked(m, ms)) {
                        link_proj_ctl(PL_PROJ_INIT);
                    }
                    u.overlay = OVL_NONE;
                } else {
                    u.proj_init_arm = 1;
                    u.proj_init_until = ms + 2500;
                }
            }
            return;
        }
        // Запись - только на отпускании после 0.6 с, тап - загрузка через подтверждение.
        if (tap) {
            int slot = pl_pick_at(PL_PROJ_SLOTS, x0, y0);
            if (slot >= 0 && slot == pl_pick_at(PL_PROJ_SLOTS, x1, y1)) {
                proj_tile(slot, pl_preset_hold(ev, ms - u.press.t0), m, ms);
            }
        }
        return;
    }
    if (u.overlay == OVL_PATCH) {
        if (tap && y0 < TOP_H) {
            if (nav == PL_NAV_CLOSE) {
                u.overlay = OVL_NONE;
            }
            return;
        }
        // Запись - на отпускании после 0.6 с, тап - загрузка.
        if (tap) {
            int slot = pl_pick_at(PL_PATCH_SLOTS, x0, y0);
            if (slot >= 0 && slot == pl_pick_at(PL_PATCH_SLOTS, x1, y1)) {
                if (pl_preset_hold(ev, ms - u.press.t0)) {
                    char b[24];
                    if (!m || !pl_model_linked(m, ms)) {
                        ovl_msg_set("NO SYNTH LINK", 0, ms);
                    } else if (!pstore_patch_save(slot, m, u.patch_voice)) {
                        ovl_msg_set("SAVE FAILED", 0, ms);
                    } else {
                        snprintf(b, sizeof b, "SAVED U%02u", (unsigned)(slot & 15) + 1);
                        ovl_msg_set(b, 1, ms);
                    }
                } else if (!pstore_patch_used(slot)) {
                    ovl_msg_set("EMPTY SLOT", 0, ms);
                } else if (!m || !pl_model_linked(m, ms)) {
                    ovl_msg_set("NO SYNTH LINK", 0, ms);
                } else {
                    pl_patch_t pt;
                    if (pstore_patch_load(slot, &pt) && pl_patch_apply_model(m, &pt, u.patch_voice)) {
                        int sp = u.patch_voice < 2 ? PL_PAGE_SYNTH1 + u.patch_voice : PL_PAGE_LAYER1 + (u.patch_voice - 2);
                        link_set(sp, 1, pt.type);
                        for (int e = 2; e <= 15; e++) {
                            if (pl_knob_label(sp, e, m->raw[sp]) && pl_pick_kind(sp, e, m->raw[sp]) != PL_PICK_TRIGGER) {
                                link_set(sp, e, pt.sound[e]);
                            }
                        }
                        for (int e = 1; e < PL_KNOBS; e++) {
                            if (!pl_shape_alias(pt.type, e)) link_set(PL_SHAPE1 + u.patch_voice, e, pt.shape[e]);
                        }
                        if (u.patch_voice < 2) {
                            link_set(PL_PAGE_PITCH, 1 + u.patch_voice, pt.glide);
                        }
                        u.overlay = OVL_NONE;
                    }
                }
            }
        }
        return;
    }
    if (u.overlay == OVL_KIT) {
        if (tap && y0 < TOP_H) {
            if (nav == PL_NAV_CLOSE) {
                u.overlay = OVL_NONE;
            }
            return;
        }
        // Запись - на отпускании после 0.6 с, тап - загрузка.
        if (tap) {
            int slot = pl_pick_at(PL_KIT_SLOTS, x0, y0);
            if (slot >= 0 && slot == pl_pick_at(PL_KIT_SLOTS, x1, y1)) {
                if (pl_preset_hold(ev, ms - u.press.t0)) {
                    char b[24];
                    if (!m || !pl_model_linked(m, ms)) {
                        ovl_msg_set("NO SYNTH LINK", 0, ms);
                    } else if (!pstore_kit_save(slot, m)) {
                        ovl_msg_set("SAVE FAILED", 0, ms);
                    } else {
                        snprintf(b, sizeof b, "SAVED K%02u", (unsigned)(slot & 15) + 1);
                        ovl_msg_set(b, 1, ms);
                    }
                } else if (!pstore_kit_used(slot)) {
                    ovl_msg_set("EMPTY SLOT", 0, ms);
                } else if (!m || !pl_model_linked(m, ms)) {
                    ovl_msg_set("NO SYNTH LINK", 0, ms);
                } else {
                    pl_kit_t kt;
                    if (pstore_kit_load(slot, &kt) && pl_kit_apply_model(m, &kt)) {
                        pl_kit_sync_start(&u.ksync, &kt);
                        u.overlay = OVL_NONE;
                    }
                }
            }
        }
        return;
    }
    if (u.overlay == OVL_SYS) {
        if (tap && nav == PL_NAV_ACTION) {
            u.overlay = OVL_NONE;
            ul_open(1);
            return;
        }
        if (tap && y0 < TOP_H) {
            if (nav == PL_NAV_CLOSE) {
                u.sys_bl_drag = 0;
                u.sys_ota_hold = 0;
                u.sys_agent_hold = 0;
                u.overlay = OVL_NONE;
            }
            return;
        }
        if (pl_press_began(&u.press)) {
            int h0 = pl_sys_ui_at(x0, y0);
            if (h0 == PL_SYS_BL) {
                u.sys_bl_drag = 1;
                u.sys_bl_val = pl_sys_bl_from_x(x);
                display_set_backlight(u.sys_bl_val);
            } else if (h0 == PL_SYS_OTA_ENTER) {
                u.sys_ota_hold = 1;
                u.sys_ota_t0 = u.press.t0;
            } else if (h0 == PL_SYS_AGENT) {
                u.sys_agent_hold = 1;
                u.sys_agent_t0 = u.press.t0;
            }
        }
        if (down) {
            if (u.sys_bl_drag) {
                int d = pl_sys_bl_from_x(x);
                if (d != u.sys_bl_val) {
                    u.sys_bl_val = d;
                    display_set_backlight(d);
                }
                return;
            }
            if (u.sys_ota_hold) {
                if (pl_sys_ui_at(x, y) != PL_SYS_OTA_ENTER) {
                    u.sys_ota_hold = 0;
                } else if (ms - u.sys_ota_t0 >= 1000u) {
                    sys_ota_request_and_reboot();
                }
                return;
            }
            if (u.sys_agent_hold) {
                if (pl_sys_ui_at(x, y) != PL_SYS_AGENT) {
                    u.sys_agent_hold = 0;
                } else if (ms - u.sys_agent_t0 >= 1000u) {
                    sys_agent_request_and_reboot();
                }
                return;
            }
        }
        if (!down || ev == PL_PRESS_END || ev == PL_PRESS_RELEASE) {
            if (u.sys_bl_drag) {
                sys_cfg_set_backlight(u.sys_bl_val);
                u.sys_bl_drag = 0;
            }
            u.sys_ota_hold = 0;
            u.sys_agent_hold = 0;
        }
        if (tap) {
            int h0 = pl_sys_ui_at(x0, y0);
            if (h0 != PL_SYS_NONE && h0 == pl_sys_ui_at(x1, y1)) {
                if (h0 == PL_SYS_CONSOLE) {
                    if (!pl_proj_sync_active(&u.psync) && !pl_kit_sync_active(&u.ksync)) ui_console_open(ms);
                } else if (h0 == PL_SYS_SEQ_E3) {
                    ul_toggle_hits();
                } else if (h0 == PL_SYS_WIFI_AUTO) {
                    sys_cfg_set_wifi_mode(SYS_WIFI_AUTO);
                } else if (h0 == PL_SYS_WIFI_AP) {
                    sys_cfg_set_wifi_mode(SYS_WIFI_AP);
                } else if (h0 == PL_SYS_WIFI_FORGET) {
                    sys_cfg_forget_wifi();
                }
            }
        }
        return;
    }
    if (!tap) {
        return;
    }
    if (y0 < TOP_H) {
        if (nav == PL_NAV_CLOSE) {
            u.overlay = u.overlay == OVL_VAL ? u.val_back : OVL_NONE;
        }
        return;
    }
    if (u.overlay == OVL_VAL) {
        const uint8_t *raw = pl_model_raw(m, u.pick_tp);
        int n = pl_pick_count(u.pick_tp, u.pick_te, raw);
        int s = pl_pick_at(n, x0, y0);
        int t = s == pl_pick_at(n, x1, y1) ? pl_pick_value(u.pick_tp, u.pick_te, raw, s) : -1;
        if (t >= 0) {
            set_knob(m, u.pick_page, u.pick_enc, t);
        }
        u.overlay = u.val_back;
    } else if (u.overlay == OVL_MOD || u.overlay == OVL_USER) {
        int user = u.overlay == OVL_USER;
        int count = user ? PL_USER_PAGES : PL_MOD_PAGES;
        int k = pl_pick_at(count, x0, y0);
        if (k >= 0 && k == pl_pick_at(count, x1, y1)) {
            if (user) u.user = k;
            else u.mod = k;
            select_tab(m, PL_GRP_FX, u.tab[PL_GRP_FX], ms, 0);
        } else {
            u.overlay = OVL_NONE;
        }
    } else if (u.overlay == OVL_ROUTE) {
        route_opt_t opt[1 + 4 * PL_VOICES];
        int n = route_options(m, u.route_idx, opt);
        int r = pl_pick_at(n, x0, y0);
        if (r >= 0 && r == pl_pick_at(n, x1, y1)) {
            if (opt[r].mode == PL_ROUTES) link_poly_size(u.route_idx, opt[r].target);
            else if (pl_model_voice_route(m, u.route_idx, opt[r].mode, opt[r].target))
                link_voice_route(u.route_idx, opt[r].mode, opt[r].target);
        }
        u.overlay = OVL_NONE;
    } else if (u.overlay == OVL_MODE) {
        int modes[4], n = pl_nav_modes(m->mode, modes);
        int i = pl_nav_mode_at(n, x0, y0);
        if (i >= 0 && i == pl_nav_mode_at(n, x1, y1) && pl_model_linked(m, ms) && pl_mode_ok(m->mode, modes[i])) {
            link_mode(modes[i]);
            m->demo = pl_nav_mode_demo(m->mode, m->demo, modes[i]);
        }
        u.overlay = OVL_NONE;
    } else if (u.overlay == OVL_MORPH) {
        int n = 9;
        int s = pl_pick_at(n, x0, y0);
        if (s >= 0 && s == pl_pick_at(n, x1, y1)) {
            upf_set_morph(s);
        }
        u.overlay = OVL_NONE;
    }
}

static void toggle_seq_play(pl_model_t *m)
{
    int run = seq_running(m);
    for (int s = 0; s < PL_SEQ_SYNTHS; s++) {
        if ((m->seq_have >> s & 1) && pl_model_seq_ctrl(m, s, !run, m->seq[s].edit)) {
            link_seq_ctrl(s, m->seq[s].run, m->seq[s].edit);
        }
    }
    if (m && m->dseq_have && pl_model_dseq_ctrl(m, !run, m->dseq.edit)) {
        link_dseq_ctrl(m->dseq.run, m->dseq.edit, 0, 0, 0, 0);
    }
}

static void input(pl_model_t *m, int down, int x, int y, uint32_t ms)
{
    int ev = pl_press_step(&u.press, down, x, y, ms);
    int x0, y0, x1, y1;
    pl_press_where(&u.press, &x0, &y0);
    pl_press_last(&u.press, &x1, &y1);
    int tap = pl_press_tap(ev) && u.grab < 0;
    int began = pl_press_began(&u.press) && u.grab < 0;
    if (u.nav_touch) {
        // Это касание уже переключило экран: его остаток и отпускание новому экрану не достаются.
        u.nav_touch = down;
        return;
    }
    if (ul_preview(ms) && began) {
        u.nav_touch = down;
        return;
    }
    if (ul_active()) {
        if (tap) ul_tap(x0, y0, x1, y1);
        return;
    }
    int bar = bar_kind();
    int nav = tap ? pl_nav_tap(bar, x0, y0, x1, y1) : PL_NAV_NONE;

    if (editing()) {
        edit_input(m, ev, down, x, y, x0, y0, x1, y1, tap, nav, ms - u.press.t0);
    } else if (u.overlay != OVL_NONE) {
        overlay_input(m, ev, down, x, y, tap, x0, y0, x1, y1, nav, ms);
    } else if (us_picking()) {
        if (y0 < TOP_H) {
            if (nav == PL_NAV_CLOSE) {
                us_close_pick();
            }
        } else {
            us_input(m, down, x, y, x0, y0, ms);
        }
    } else if (ud_picking()) {
        if (y0 < TOP_H) {
            if (nav == PL_NAV_CLOSE) {
                ud_close_pick();
            }
        } else {
            ud_input(m, down, x, y, x0, y0, ms);
        }
    } else {
        int has_tabs = pl_ia_tabs(u.group) > 0;
        int zone = pl_nav_zone(y0, has_tabs);
        if (zone == PL_ZONE_TOP) {
            if (down) {
                if (m->demo != PL_DEMO_DRONE && !u.play_touch && pl_nav_at(PL_BAR_MAIN, x0) == PL_NAV_PLAY) {
                    u.play_touch = 1;
                    u.bpm_drag = 0;
                    u.bpm0 = (m->seq_have & 1) ? m->seq[0].bpm : (m->seq_have & 2) ? m->seq[1].bpm : 120;
                }
                if (u.play_touch && pl_nav_drag(PL_BAR_MAIN, x0, y0, x)) {
                    int ext = 0;
                    current_tempo(m, &ext);
                    if (!ext && m->seq_have) {
                        u.bpm_drag = 1;
                        int bpm = pl_seq_bpm_drag(u.bpm0, x0, x);
                        if (bpm != m->seq[0].bpm && pl_model_seq_bpm(m, bpm)) {
                            link_seq_bpm(bpm);
                        }
                    }
                }
            } else {
                int dragged = u.bpm_drag;
                u.play_touch = u.bpm_drag = 0;
                if (nav == PL_NAV_LID) {
                    release_all(m);
                    ul_open(0);
                } else if (nav == PL_NAV_PLAY && !dragged) {
                    if (m->demo == PL_DEMO_DRONE) ui_open_page(m, PL_PAGE_BUS, ms);
                    else toggle_seq_play(m);
                } else if (nav == PL_NAV_MODE) {
                    release_all(m);
                    u.overlay = OVL_MODE;
                } else if (nav == PL_NAV_PROJ) {
                    release_all(m);
                    u.proj_init_arm = 0;
                    u.proj_dlg = PL_PROJ_DLG_NONE;
                    u.proj_ui_rev++;
                    u.ovl_msg[0] = '\0';
                    u.overlay = OVL_PROJ;
                } else if (nav == PL_NAV_SYS) {
                    release_all(m);
                    u.sys_bl_drag = 0;
                    u.sys_ota_hold = 0;
                    u.sys_agent_hold = 0;
                    u.sys_bl_val = sys_cfg_backlight();
                    u.overlay = OVL_SYS;
                }
            }
        } else if (zone == PL_ZONE_DOCK) {
            // Док и вкладки переключают экран в момент касания, не по отпусканию: палец лежит на кнопке ~100 мс,
            // и это была заметная доля задержки. Жестов с протяжкой в этих полосах нет.
            int g = began ? pl_nav_dock_tap(x0, y0, x1, y1) : -1;
            if (g >= 0) {
                select_tab(m, g, u.tab[g], ms, 0);
                u.nav_touch = 1;
            }
        } else if (zone == PL_ZONE_TABS) {
            int t = began ? pl_nav_tab_tap(u.group, x0, y0, x1, y1) : -1;
            if (t >= 0) {
                u.nav_touch = 1;
                const pl_tab_t *tab = pl_ia_tab(u.group, t);
                if (t == u.tab[u.group] && tab && (tab->kind == PL_TAB_MOD || tab->kind == PL_TAB_USER)) {
                    release_all(m);
                    u.overlay = tab->kind == PL_TAB_USER ? OVL_USER : OVL_MOD;
                } else {
                    select_tab(m, u.group, t, ms, 0);
                }
            } else if (tap && pl_nav_tab_tap(u.group, x0, y0, x1, y1) < 0) {
                const char *acts[4];
                int act_on[4];
                int n_acts = tab_actions(m, acts, act_on);
                int a = pl_nav_act_tap(u.group, n_acts, x0, y0, x1, y1);
                if (a >= 0) {
                    if (!strcmp(acts[a], "XY")) {
                        uc_xy_release(m);
                        u.grab = -1;
                        u.xy_view ^= (uint8_t)(1 << u.user);
                    } else if (!strcmp(acts[a], "EDIT")) {
                        release_all(m);
                        pl_edit_start(&u.ed, u.user);
                    } else if (!strcmp(acts[a], "M-") || !strcmp(acts[a], "M+")) {
                        u.mod = (u.mod + (acts[a][1] == '-' ? 3 : 1)) & 3;
                        select_tab(m, PL_GRP_FX, u.tab[PL_GRP_FX], ms, 0);
                    } else if (!strcmp(acts[a], "SHAPE")) {
                        release_all(m);
                        u.sub = PL_SHAPE1 + u.group - PL_GRP_V1;
                        u.overlay = OVL_SUB;
                    } else if (!strcmp(acts[a], "ROUTE")) {
                        release_all(m);
                        u.route_idx = u.group - PL_GRP_V1;
                        u.overlay = OVL_ROUTE;
                    } else if (!strcmp(acts[a], "PATCH")) {
                        release_all(m);
                        u.patch_voice = u.group - PL_GRP_V1;
                        u.ovl_msg[0] = '\0';
                        u.overlay = OVL_PATCH;
                    } else if (!strcmp(acts[a], "KIT")) {
                        release_all(m);
                        u.ovl_msg[0] = '\0';
                        u.overlay = OVL_KIT;
                    } else if (!strcmp(acts[a], "+MOD")) {
                        u.mod_arm = !u.mod_arm;
                    } else if (!strcmp(acts[a], "GRIDS") || !strcmp(acts[a], "STEPS")) {
                        release_all(m);
                        u.drums_grids_view = !u.drums_grids_view;
                        u.page = u.drums_grids_view ? PL_PAGE_GRIDS : pl_drum_page(u.drum);
                        link_page(u.page);
                        pl_model_page_sent(m, ms);
                    } else if (!strcmp(acts[a], "GRIDS GEN")) {
                        release_all(m);
                        if (ud_stamp_grids(m, seq_running(m)) >= 0) {
                            u.drums_grids_view = 0;
                            u.page = pl_drum_page(u.drum);
                            link_page(u.page);
                            pl_model_page_sent(m, ms);
                        }
                    } else if (!strcmp(acts[a], "DISH")) {
                        release_all(m);
                        u.dish = 1;
                        link_page(PL_PAGE_PETRI);
                        pl_model_page_sent(m, ms);
                    } else if (!strcmp(acts[a], "DRAW")) {
                        release_all(m);
                        u.draw_view = 1;
                    } else if (!strcmp(acts[a], "KNOBS")) {
                        u.dish = 0;
                        u.draw_view = 0;
                        link_page(u.page);
                        pl_model_page_sent(m, ms);
                    }
                }
            }
        } else if (u.group == PL_GRP_PERF) {
            upf_input(m, ev, down, x, y, x0, y0, x1, y1, ms - u.press.t0, ms);
        } else {
            // Полоса барабанов под вкладками: выбор в момент касания, вкладку не трогает.
            if (drums_strip_on() && began && y0 >= WORK_Y && y0 < WORK_Y + DRUM_H) {
                int d = drum_at(x0);
                if (d >= 0) {
                    u.nav_touch = 1;
                    drum_select(m, d, ms);
                    return;
                }
            }
            const pl_tab_t *t = cur_tab();
            if (u.dish) {
                up_input(down, x, y, x0, y0);
            } else if (u.draw_view) {
                udw_input(m, u.page, down, x, y, x0, y0, tap, ms);
            } else if (t && t->kind == PL_TAB_GRIDS) {
                if (u.drums_grids_view) {
                    ug_input(m, down, x, y, x0, y0, ms);
                } else {
                    ud_input(m, down, x, y, x0, y0, ms);
                }
            } else if (t && t->kind == PL_TAB_SEQ) {
                us_input(m, down, x, y, x0, y0, ms);
            } else if (xy_on()) {
                uc_xy_input(m, u.page, ev, down, x, y, x0, y0, ms);
            } else if (is_mod(u.page) && um_input(m, u.page, down, x, y, x0, y0, tap, ms)) {
                // редактор формы MOD забрал касание
            } else if (is_mod(u.page) && tap && um_targets_at(x0, y0) && um_targets_at(x1, y1)) {
                if (m->mod_have >> (u.page - PL_PAGE_MOD1) & 1) {
                    pl_edit_mod_start(&u.ed, u.page - PL_PAGE_MOD1);
                }
            } else {
                int cell = cell_at(x0, y0);
                if (u.mod_arm && m->have) {
                    if (tap) {
                        int cp, ce, tp, te;
                        if (cell >= 0 && cell == cell_at(x1, y1) && view_slot(cell, &cp, &ce) &&
                            pl_qmod_resolve(m, cp, ce, &tp, &te)) {
                            open_qmod(m, cp, ce, tp, te);
                        } else {
                            u.mod_arm = 0;
                        }
                    }
                } else {
                    if (tap && m->have && cell >= 0 && cell == cell_at(x1, y1)) {
                        card_tap(m, cell, ms);
                    }
                    knob_input(m, ev, down, x, y, x0, y0);
                }
            }
        }
    }

    if (m->goto_page >= 0 && !down && u.grab < 0 && !editing()) {
        int g, t, drum;
        if (pl_ia_find(m->goto_page, -1, &g, &t, &drum)) {
            if (is_user(m->goto_page)) u.user = pl_ia_subpage(m->goto_page);
            if (is_mod(m->goto_page)) u.mod = pl_ia_subpage(m->goto_page);
            if (drum >= 0) {
                if (drum != u.drum) {
                    u.drum_pg = 0;
                }
                u.drum = drum;
            }
            select_tab(m, g, t, ms, 1);
        }
        m->goto_page = -1;
    }
}

static void check_bar_redraw(const pl_model_t *m, uint32_t ms)
{
    char key[96];
    if (bar_kind() == PL_BAR_OVERLAY) {
        char nav[40];
        uint32_t nc;
        const char *act;
        overlay_title(m, nav, &nc, &act);
        snprintf(key, sizeof key, "O:%s:%s:%u", nav, act, (unsigned)nc);
    } else {
        const char *title;
        char sub[24];
        main_title(m, &title, sub);
        int ext = 0, bpm = current_tempo(m, &ext);
        int linked = pl_model_linked(m, ms);
        const char *st = pl_view_status(m, linked);
        int ld_ok = m->have_load && (int32_t)(ms - m->load_ms) <= LOAD_STALE_MS;
        snprintf(key, sizeof key, "M:%d:%s:%s:%s:%d:%d:%d:%d:%s:%d:%d:%d:%d:%d:%d:%d", u.group, ul_page(), title, sub, seq_running(m),
                 bpm, ext, u.bpm_drag, st, linked, ld_ok, ld_ok ? pl_load_status(&m->load) : 0, ld_ok ? m->load.c1_worst : 0,
                 ld_ok ? m->load.c0_worst : 0, u.cur_proj, pl_proj_sync_active(&u.psync));
    }
    char name[sizeof u.readout_name] = "", value[sizeof u.readout_value] = "";
    if (!ul_active() && !ul_preview(ms) && pl_model_linked(m, ms)) {
        if (m->toast_until_ms && (int32_t)(m->toast_until_ms - ms) > 0) {
            pl_cell_t cell;
            pl_view_cell(m, m->toast_page, m->toast_enc, &cell);
            if (cell.label) {
                snprintf(name, sizeof name, "BSP  %s", cell.label);
                snprintf(value, sizeof value, "%s", cell.text);
            }
        } else {
            ul_readout(m, ms, name, sizeof name, value, sizeof value);
        }
    }
    if (strcmp(key, u.drawn_bar) || strcmp(name, u.readout_name) || strcmp(value, u.readout_value)) {
        strcpy(u.readout_name, name);
        strcpy(u.readout_value, value);
        snprintf(u.drawn_bar, sizeof u.drawn_bar, "%s", key);
        lv_obj_invalidate(u.bar);
    }
}

static void check_bars_redraw(const pl_model_t *m, uint32_t ms)
{
    check_bar_redraw(m, ms);
    const char *acts[4];
    int act_on[4];
    int n_acts = tab_actions(m, acts, act_on);
    int am = 0;
    for (int i = 0; i < n_acts; i++) {
        if (act_on[i]) {
            am |= 1 << i;
        }
    }
    int tkey = u.group | u.tab[u.group] << 4 | u.mod << 8 | u.dish << 12 | u.draw_view << 13 | n_acts << 14 | am << 17 |
               u.drum << 21 | (u.drums_grids_view << 24) | ((m && pl_view_draw(m, u.page)) << 25) | (u.user << 26);
    if (tkey != u.drawn_tabs) {
        u.drawn_tabs = tkey;
        lv_obj_invalidate(u.tabs);
    }
    int bsp_grp = -1, bsp_tab = -1;
    if (m->have && m->mode == 1) {
        pl_ia_find(m->bsp_page, -1, &bsp_grp, &bsp_tab, NULL);
    }
    const pl_tab_t *ct = cur_tab();
    int dkey = u.group | (bsp_grp + 1) << 4 | ((u.group == PL_GRP_FX && ct && ct->kind == PL_TAB_MOD) << 8);
    if (dkey != u.drawn_dock) {
        u.drawn_dock = dkey;
        lv_obj_invalidate(u.dock);
    }
}

static int pick_state_key(const pl_model_t *m)
{
    if (editing() && u.ed.state == PL_EDIT_PICK_PAGE) {
        return 0x100000;
    }
    if (u.overlay == OVL_USER) {
        return 0xC00000 | u.user;
    }
    if (u.overlay == OVL_MOD) {
        int k = 0x200000 | u.mod | m->mod_have << 4;
        for (int mk = 0; mk < PL_MOD_PAGES; mk++) {
            k ^= m->mod_knob[mk][1] << (8 + 3 * mk);
            for (int i = 0; i < PL_MOD_TARGETS; i++) {
                k ^= (m->mod_t[mk][i].page != PL_NONE) << (16 + 4 * mk + i);
            }
        }
        return k;
    }
    if (u.overlay == OVL_ROUTE) {
        return 0x600000 | (u.route_idx << 8) | (m->route[u.route_idx].mode << 4) | m->route[u.route_idx].target;
    }
    if (u.overlay == OVL_QMOD) {
        int k = u.qm_mod;
        int slot = pl_qmod_find(m, k, u.qm_tp, u.qm_te, NULL);
        const uint8_t *mr = m->mod_knob[k];
        uint32_t h = (uint32_t)(k + 1) * 2654435761u ^ (uint32_t)(slot + 2) * 2246822519u;
        for (int i = 0; i < PL_MOD_PAGES; i++) {
            h ^= (uint32_t)(pl_qmod_find(m, i, u.qm_tp, u.qm_te, NULL) + 2) << (4 * i);
        }
        static const uint8_t IDX[] = {1, 2, 3, 4, 6, 7, 8};
        for (unsigned j = 0; j < sizeof IDX; j++) {
            h = h * 131u + mr[IDX[j]];
        }
        h = h * 131u + (slot >= 0 ? mr[9 + slot] : 64);
        return (int)(0x700000 | (h & 0x0FFFFF));
    }
    if (u.overlay == OVL_PROJ) {
        // Свой старший бит: вместе с диалогом и его слотом в прежние 24 бита не влезает.
        return 0x40000000 | (int)((pstore_rev() & 0xFF) << 21) | ((u.proj_ui_rev & 0xFF) << 13) |
               ((u.proj_dlg & 3) << 11) | ((u.proj_target & 15) << 7) | (((u.cur_proj + 1) & 0x1F) << 2) |
               (pl_proj_sync_active(&u.psync) << 1) | (u.proj_init_arm && (int32_t)(u.proj_init_until - u.now) > 0);
    }
    if (u.overlay == OVL_PATCH) {
        return 0x900000 | (int)((pstore_rev() & 0xFF) << 12) | (u.patch_voice & 3);
    }
    if (u.overlay == OVL_KIT) {
        return 0xA00000 | (int)((pstore_rev() & 0xFFFF) << 2);
    }
    if (u.overlay == OVL_MODE) {
        return 0x300000 | m->mode << 4 | m->demo;
    }
    if (u.overlay == OVL_MORPH) {
        return 0x500000 | upf_morph();
    }
    if (u.overlay == OVL_VAL) {
        return 0x400000 | ((u.pick_tp * 16 + u.pick_te) * 128 + pl_model_raw(m, u.pick_tp)[u.pick_te]);
    }
    if (u.overlay == OVL_SYS) {
        uint32_t h = 2166136261u;
        h = (h ^ (uint32_t)ul_hits()) * 16777619u;
        h = (h ^ (uint32_t)sys_cfg_rev()) * 16777619u;
        h = (h ^ (uint32_t)u.sys_bl_val) * 16777619u;
        h = (h ^ ((uint32_t)u.sys_bl_drag << 1)) * 16777619u;
        h = (h ^ (uint32_t)pl_sys_bl_pct(u.sys_bl_drag ? u.sys_bl_val : sys_cfg_backlight())) * 16777619u;
        if (u.sys_ota_hold) {
            uint32_t held = u.now >= u.sys_ota_t0 ? u.now - u.sys_ota_t0 : 0;
            h = (h ^ (1u + held / 60u)) * 16777619u;
        }
        if (u.sys_agent_hold) {
            uint32_t held = u.now >= u.sys_agent_t0 ? u.now - u.sys_agent_t0 : 0;
            h = (h ^ (2u + held / 60u)) * 16777619u;
        }
        h = (h ^ (uint32_t)sys_ota_pending()) * 16777619u;
        h = (h ^ (uint32_t)sys_cfg_wifi_mode()) * 16777619u;
        const char *ssid = sys_cfg_wifi_ssid();
        for (const char *s = ssid; s && *s; s++) {
            h = (h ^ (unsigned char)*s) * 16777619u;
        }
        if (m) {
            int linked = pl_model_linked(m, u.now);
            int ld_ok = m->have_load && (int32_t)(u.now - m->load_ms) <= LOAD_STALE_MS;
            h = (h ^ (uint32_t)linked) * 16777619u;
            h = (h ^ (uint32_t)ld_ok) * 16777619u;
            h = (h ^ ((uint32_t)m->load.guard << 8)) * 16777619u;
            h = (h ^ m->load_drops) * 16777619u;
            h = (h ^ (uint32_t)m->load.underruns) * 16777619u;
            if (ld_ok) {
                h = (h ^ (m->load.c1_mean | (m->load.c0_mean << 8))) * 16777619u;
                h = (h ^ ((uint32_t)m->load.c1_worst << 4)) * 16777619u;
                h = (h ^ (uint32_t)m->load.c0_worst) * 16777619u;
            }
            h = (h ^ (uint32_t)m->have_sys_info) * 16777619u;
            if (m->have_sys_info) {
                h = (h ^ (uint32_t)m->sys_info.slot) * 16777619u;
                h = (h ^ (uint32_t)m->sys_info.pending) * 16777619u;
                for (int i = 0; i < PL_VER_LEN; i++) {
                    unsigned char c = (unsigned char)m->sys_info.ver[i];
                    h = (h ^ c) * 16777619u;
                    if (!c) {
                        break;
                    }
                }
            }
        }
        return (int)(0xB00000 | (h & 0x0FFFFF));
    }
    return -1;
}

void ui_start(void)
{
    lvgl_port_lock(0);
    build();
    // Активный проект помним между включениями. NVS-слот без записи во флеше считается пустым.
    int pj = sys_cfg_proj();
    if (pj >= 0 && pj < PL_PROJ_SLOTS && pstore_proj_used(pj)) {
        u.cur_proj = pj;
    } else if (pj >= 0) {
        sys_cfg_proj_set(-1);
    }
    lv_mem_monitor_t mon;
    lv_mem_monitor(&mon);
    ESP_LOGI("panel", "lvgl heap: used %d%%, free %u of %u, biggest %u; internal RAM free %u, largest %u", mon.used_pct,
             (unsigned)mon.free_size, (unsigned)mon.total_size, (unsigned)mon.free_biggest_size,
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
    lvgl_port_unlock();
}

static void emit_proj_frame(uint8_t type, const void *payload, size_t len, void *ctx)
{
    (void)ctx;
    link_raw(type, payload, len);
}

void ui_step2(pl_model_t *m, int n_touch, int x1, int y1, int x2, int y2, uint32_t ms)
{
    if (ui_console_step(n_touch,x1,y1,ms)) return;
    static int was2;
    int down2 = n_touch >= 2;
    int tap2 = down2 && !was2;
    was2 = down2;
    int qy = WORK_Y + (in_drums_sound_view() ? DRUM_H : 0);
    if (tap2 && !ul_active() && !editing() && u.grab >= 0 && x2 >= 8 && x2 < 92 && y2 >= qy + 6 && y2 < qy + 46) {
        int p, e, tp, te;
        if (view_slot(u.grab, &p, &e)) {
            if (pl_view_mix(m, p, e, &tp, &te)) { p=tp; e=te; }
            if (pl_lid_target_ok((pl_lid_target_t){p, e})) {
                ul_learn(p, e);
                u.grab = -1;
                u.nav_touch = 1;
            }
        }
    }
    if (tap2 && !overlay_on() && u.grab >= 0 && x2 >= 388 && x2 < 472 && y2 >= qy + 6 && y2 < qy + 46) {
        int gp, ge, tp, te;
        if (view_slot(u.grab, &gp, &ge) && pl_qmod_resolve(m, gp, ge, &tp, &te)) {
            open_qmod(m, gp, ge, tp, te);
            u.nav_touch = 1;
        }
    }
    u.now = ms;
    upf_mode(m);
    input(m, n_touch > 0, x1, y1, ms);
    if (ui_console_active()) return;
    int dest = ul_nav();
    if (dest >= 0 && dest < PL_GROUPS && !overlay_on() && !ul_active() && !n_touch)
        select_tab(m, dest, u.tab[dest], ms, 0);
    pl_lid_cmd_t ctx = {0};
    const pl_tab_t *tab = cur_tab();
    pl_live_context(&ctx,u.group,u.tab[u.group],u.drums_grids_view);
    if (u.group == PL_GRP_PERF && m->demo == PL_DEMO_DRONE) {
        pl_drone_context(&ctx, upf_voice());
    } else if (tab && tab->kind == PL_TAB_GRIDS && u.drums_grids_view) {
        for (int i=0;i<3;i++) ctx.screen[i]=(pl_lid_target_t){PL_PAGE_GRIDS,i==2?7:i+2};
    } else if (tab && (tab->kind == PL_TAB_SEQ || tab->kind == PL_TAB_GRIDS)) {
        ctx.step = tab->kind == PL_TAB_SEQ ? us_step_index() : ud_step_index();
        ctx.drum = u.drum;
        for (int i=0;i<3;i++) ctx.screen[i]=(pl_lid_target_t){LC_STEP,i+1};
        if (tab->kind == PL_TAB_SEQ && !ul_hits()) ctx.screen[2].enc = LC_CURSOR;
    } else if (tab && !u.focused && tab->kind == PL_TAB_PAGE && tab->page == 8 && !overlay_on()) {
        ctx.screen[0]=(pl_lid_target_t){0,11};
        ctx.screen[1]=(pl_lid_target_t){8,7};
        ctx.screen[2]=(pl_lid_target_t){8,15};
    } else if (tab) {
        for (int j=0, i=0; j<KNOBS && i<3; j++) {
            int p,e,tp,te;
            if (!view_slot((u.focus+j)%KNOBS,&p,&e)) continue;
            if (pl_view_mix(m,p,e,&tp,&te)) {p=tp;e=te;}
            pl_lid_target_t target={p,e};
            if (!pl_lid_target_ok(target)) continue;
            pl_cell_t cell;
            pl_view_cell(m,p,e,&cell);
            if (cell.label) ctx.screen[i++]=target;
        }
    }
    if ((!overlay_on() || u.overlay == OVL_SUB) && !ul_active()) ul_step(m,ms,ctx);
    else ul_step(m,ms,(pl_lid_cmd_t){.op=LC_NONE});
    if (pl_proj_sync_active(&u.psync)) {
        pl_proj_sync_step(&u.psync, emit_proj_frame, NULL);
    }
    if (pl_kit_sync_active(&u.ksync)) {
        pl_kit_sync_step(&u.ksync, emit_proj_frame, NULL);
    }
    int bp = active_bsp_page();
    if (bp >= 0 && pl_model_page_resend(m, bp, ms)) {
        link_page(bp);
        pl_model_page_sent(m, ms);
    }
    if (!lvgl_port_lock(1)) {
        return;
    }
    u.now = ms;
    pick_m = m;
    int ovl = overlay_on();
    int reverb_grid = u.overlay == OVL_SUB && !editing(); // подэкран - сетка карточек своей страницы
    int pick_vis = (editing() && u.ed.state == PL_EDIT_PICK_PAGE) || (u.overlay != OVL_NONE && !reverb_grid);
    int edit_grid = editing() && (u.ed.state == PL_EDIT_SLOTS || u.ed.state == PL_EDIT_PICK_KNOB);
    const pl_tab_t *t = cur_tab();
    int show_tabs = !ovl && pl_ia_tabs(u.group) > 0;
    int show_perf = !ovl && u.group == PL_GRP_PERF;
    if (u.dish && !pl_view_dish(m, u.page)) u.dish = 0;
    if (u.draw_view && !pl_view_draw(m, u.page)) {
        u.draw_view = 0;
    }
    int show_dish = !ovl && u.group != PL_GRP_PERF && u.dish;
    int show_draw = !ovl && u.group != PL_GRP_PERF && !u.dish && u.draw_view;
    int show_grids = !ovl && !u.dish && !u.draw_view && t && t->kind == PL_TAB_GRIDS && u.drums_grids_view;
    int show_dseq = !ovl && !u.dish && !u.draw_view && t && t->kind == PL_TAB_GRIDS && !u.drums_grids_view;
    int show_seq = !ovl && !u.dish && !u.draw_view && t && t->kind == PL_TAB_SEQ;
    int show_xy = !ovl && !u.dish && !u.draw_view && xy_on();
    int show_grid = edit_grid || reverb_grid ||
                    (!ovl && !u.dish && !u.draw_view && t &&
                     (t->kind == PL_TAB_PAGE || t->kind == PL_TAB_MOD || (t->kind == PL_TAB_USER && !show_xy)));
    int show_mod = show_grid && !ovl && is_mod(u.page);
    int gp = -1, ge = -1;
    int qmod_vis = show_grid && !ovl && u.grab >= 0 && view_slot(u.grab, &gp, &ge) &&
                   pl_qmod_resolve(m, gp, ge, &(int){0}, &(int){0});
    int learn_page, learn_enc;
    int learn_visible = show_grid && !editing() && u.grab >= 0 && view_slot(u.grab, &learn_page, &learn_enc);
    if (learn_visible) {
        int tp, te;
        if (pl_view_mix(m, learn_page, learn_enc, &tp, &te)) {
            learn_page = tp;
            learn_enc = te;
        }
        learn_visible = pl_lid_target_ok((pl_lid_target_t){learn_page, learn_enc});
    }
    ui_show(u.learn_btn, learn_visible);
    if (qmod_vis != u.drawn_qmod_btn) {
        u.drawn_qmod_btn = qmod_vis;
        ui_show(u.qmod_btn, qmod_vis);
    }
    int show_drums = !ovl && !u.dish && drums_strip_on();
    if (show_grid) {
        layout_cards();
    }
    int drum_active = dseq_active_mask(m);
    int dkey = u.drum | (u.drum_pg << 3) | (drum_active << 4);
    if (u.drawn_drum != dkey) {
        u.drawn_drum = dkey;
        lv_obj_invalidate(u.drum_bar);
    }

    ui_show(u.drum_bar, show_drums);
    ui_show(u.tabs, show_tabs);
    ui_show(u.dock, !ovl);
    ui_show(u.grid, show_grid);
    ui_show(u.pick, pick_vis);
    upf_show(show_perf);
    uc_xy_show(show_xy);
    ug_show(show_grids);
    ud_show(show_dseq || ud_picking());
    us_show(show_seq || us_picking());
    up_show(show_dish);
    udw_show(show_draw);
    um_show(show_mod);
    uc_edit_draw(m, &u.ed);

    if (pick_vis) {
        int pk = pick_state_key(m);
        if (pk != u.drawn_pick) {
            u.drawn_pick = pk;
            lv_obj_invalidate(u.pick);
        }
    } else if (show_perf) {
        upf_draw(m, ms);
    } else if (show_xy) {
        uc_xy_draw(m, u.page);
    } else if (show_grid) {
        draw_page(m);
        if (show_mod) {
            um_draw(m, u.page);
        }
    } else if (show_grids) {
        ug_draw(m);
    } else if (show_dseq || ud_picking()) {
        ud_draw(m);
    } else if (show_seq || us_picking()) {
        us_draw(m);
    } else if (show_dish) {
        up_draw(m, ms);
    } else if (show_draw) {
        udw_draw(m, u.page);
    }

    check_bars_redraw(m, ms);
    draw_macro_details(m);
    ul_draw(m, ms);
    lvgl_port_unlock();
}

void ui_step(pl_model_t *m, int down, int x, int y, uint32_t ms)
{
    ui_step2(m, down ? 1 : 0, x, y, 0, 0, ms);
}
