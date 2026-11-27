#pragma once
#include <stdint.h>

#include "pl_model.h"

// Быстрая привязка модулятора (+MOD / мультитач): разрешение цели, слоты и геометрия OVL_QMOD.

enum {
    PL_QM_NONE,
    PL_QM_MOD,    // 4 кнопки выбора M1..M4
    PL_QM_DEPTH,  // ползунок DEPTH (-64..+63)
    PL_QM_UNLINK, // кнопка отвязки от выбранного модулятора
    PL_QM_SHAPE,  // 8 форм волны (SIN..ENV)
    PL_QM_QUICK,  // 6 быстрых значений TRIG (при ENV) или SYNC (при LFO)
    PL_QM_PAR1,   // ATTACK (ENV) или RATE (FREE LFO), иначе нет
    PL_QM_PAR2,   // DECAY (ENV) или AMOUNT (LFO)
    PL_QM_IDS
};

// Преобразовать ручку экрана view_page (включая MIX и псевдонимы MACRO) в модулируемую цель. 0 - нельзя.
int pl_qmod_resolve(const pl_model_t *m, int view_page, int enc, int *tpage, int *tenc);

// Индекс цели (0..3) у модулятора mod для (tpage, tenc), иначе -1; в *free_idx - первый свободный слот (-1 если полон).
int pl_qmod_find(const pl_model_t *m, int mod, int tpage, int tenc, int *free_idx);

// Модулятор по умолчанию для (tpage, tenc): уже привязанный, иначе первый со свободным слотом, иначе 0.
int pl_qmod_default_mod(const pl_model_t *m, int tpage, int tenc);

// Назначить глубину (и привязать к свободному слоту, если ещё не привязан). *has_ed=1 - нужно отправить *ed_out.
int pl_qmod_set_depth(pl_model_t *m, int mod, int tpage, int tenc, int depth, pl_mod_edit_t *ed_out, int *has_ed,
                      int *depth_enc);

// Отвязать (tpage, tenc) от модулятора mod и вернуть его глубину в центр (64).
int pl_qmod_unlink(pl_model_t *m, int mod, int tpage, int tenc, pl_mod_edit_t *ed_out);

// Быстрые значения TRIG (при ENV) и SYNC (при LFO), 6 слотов в строке PL_QM_QUICK.
#define PL_QMOD_QUICK_N 6
int pl_qmod_trig_val(int tpage, int i);
int pl_qmod_sync_val(int i);

// Раскладка оверлея OVL_QMOD в координатах экрана (y 46..474, x 8..472).
int pl_qmod_rect(int id, int i, int shape, int sync, int *x, int *y, int *w, int *h);
int pl_qmod_at(int x, int y, int shape, int sync, int *idx);
int pl_qmod_bar_val(int id, int shape, int sync, int x);
