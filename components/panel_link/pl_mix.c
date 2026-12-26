#include "pl_mix.h"

#include <stdint.h>

#include "pl_proto.h"

#define PAGE_MIX 0
#define PAGE_KIT 1
#define PAGE_CYM 2
#define PAGE_TOMS 3
#define PAGE_FX 8
#define DRIVE_ENC 13 // перегруз, тон, вой: энкодеры 14-16 у любого типа

int pl_mix_is(int page)
{
    return (page >= PL_PAGE_MIX_DRUMS && page <= PL_PAGE_MIX_V2) || page == PL_PAGE_MIX_V3 || page == PL_PAGE_MIX_V4;
}

// Энкодер TRANS по типу: 303 - E10, Plaits/DRAW/POLY - E9, у чашки и OFF нет (0).
static int trans_enc(int type)
{
    return type == 0 ? 9 : type >= 1 && type != PL_TYPE_PETRI && type != PL_TYPE_OFF ? 8 : 0;
}

static const uint8_t DRUMS[PL_KNOBS][2] = {
    [1] = {PAGE_MIX, 5},       [2] = {PAGE_MIX, 6},       [3] = {PAGE_MIX, 7},   [4] = {PAGE_MIX, 8}, // бочка, хэты, клэп, малый
    [5] = {PAGE_CYM, 1},       [6] = {PAGE_CYM, 5},       [7] = {PAGE_CYM, 9},                         // крэш, райд, купол
    [8] = {PAGE_TOMS, 11},     [9] = {PAGE_TOMS + 1, 11}, [10] = {PAGE_TOMS + 2, 11},                  // томы, рим, ковбелл
    [11] = {PAGE_KIT, 13},     [12] = {PAGE_KIT, 14},     [13] = {PAGE_KIT, 15},                       // панорамы
    [14] = {PAGE_FX, 5},                                                                               // посыл ударки
};

int pl_mix_target_route(int page, int enc, int type, int route, int *tpage, int *tenc)
{
    (void)route;
    if (!pl_mix_is(page) || enc < 1 || enc >= PL_KNOBS) {
        return 0;
    }
    int p = -1, e = 0;
    if (page == PL_PAGE_MIX_DRUMS) {
        p = DRUMS[enc][0], e = DRUMS[enc][1];
    } else {
        int voice = page == PL_PAGE_MIX_V1   ? 0
                    : page == PL_PAGE_MIX_V2 ? 1
                    : page == PL_PAGE_MIX_V3 ? 2
                                             : 3;
        int sp = voice < 2 ? PL_PAGE_SYNTH1 + voice : PL_PAGE_LAYER1 + voice - 2;
        switch (enc) {
        case 1: p = PL_PAGE_BUS, e = 1 + 3 * voice; break; // Vk GAIN
        case 2: p = PL_PAGE_BUS, e = 2 + 3 * voice; break; // Vk PAN
        case 3: p = PL_PAGE_BUS, e = 3 + 3 * voice; break; // Vk DLY
        case 4:
            if (type == PL_TYPE_PETRI) p = PL_SHAPE1 + voice, e = SH_TRANS;
            else p = sp, e = trans_enc(type);
            break;
        case 5:
        case 6:
        case 7:
            if (type != PL_TYPE_OFF) {
                p = sp, e = DRIVE_ENC + enc - 5;
            }
            break;
        case 8: p = PL_PAGE_REVERB, e = 1 + voice; break; // Vk RVB
        case 9:
        case 10:
        case 11:
            if (type != PL_TYPE_OFF) {
                p = PL_SHAPE1 + voice;
                e = enc == 9 ? SH_OCT : enc == 10 ? SH_FINE : SH_FILTER;
            }
            break;
        default: break;
        }
    }
    if (e == 0) {
        return 0;
    }
    *tpage = p, *tenc = e;
    return 1;
}

int pl_mix_target(int page, int enc, int type, int ltype, int *tpage, int *tenc)
{
    (void)ltype;
    int route = page == PL_PAGE_MIX_V4 ? 1 : 0;
    return pl_mix_target_route(page, enc, type, route, tpage, tenc);
}
