// Голос Plaits для синта: гейт ведёт LPG (уровень), триггер - внутреннюю огибающую.
#include "acid_plaits.h"

#include <new>
#include <string.h>

#include "plaits/dsp/voice.h"
#include "plaits/user_data.h"
#include "stmlib/utils/random.h"

// Plaits считает высоту от частоты кодека своего железа (kCorrectedSampleRate 47872.34 Гц), мы играем на
// честных 48000: без поправки все его модели на 4.6 цента выше 303 и PETRI. 12 * log2(48000 / 47872.34).
static const float kTuneFix = -0.046105f;

struct acid_plaits {
    plaits::Voice voice;
    char ram[16384]; // общий буфер движков, как в прошивке Plaits
    uint32_t rng_state; // состояние Random голоса: шумовые модели не зависят от соседей и ядра
};

// В прошивке Plaits движки лежат статикой: всё, что Init не заполняет, молчит нулями. У нас голос из кучи,
// и неинициализированное поле движка (chiptune не инициализирует пятый голос аккорда) давало мусор в фазах
// осцилляторов и вечное зависание рендера. Зануляем до конструктора: vtable ставят сами конструкторы.
static acid_plaits_t *create_with_fill(int fill)
{
    void *mem = ::operator new(sizeof(acid_plaits_t), std::nothrow);
    if (!mem) {
        return NULL;
    }
    memset(mem, fill, sizeof(acid_plaits_t));
    acid_plaits_t *p = new (mem) acid_plaits_t;
    acid_plaits_init(p);
    return p;
}

extern "C" acid_plaits_t *acid_plaits_create(void)
{
    return create_with_fill(0);
}

extern "C" acid_plaits_t *acid_plaits_test_create_dirty(int fill)
{
    return create_with_fill(fill & 0xff);
}

extern "C" void acid_plaits_init(acid_plaits_t *p)
{
    uint32_t saved = stmlib::Random::state();
    stmlib::Random::Seed(0x21);
    stmlib::BufferAllocator alloc(p->ram, sizeof p->ram);
    p->voice.Init(&alloc);
    p->rng_state = stmlib::Random::state();
    stmlib::Random::Seed(saved);
}

extern "C" void acid_plaits_set_user_data(const uint8_t *page)
{
    plaits::user_data_page() = page;
}

extern "C" void acid_plaits_set_draw_data(const uint8_t *tables)
{
    plaits::draw_data_page() = tables;
}

extern "C" void acid_plaits_reload_user_data(acid_plaits_t *p)
{
    if (p) {
        p->voice.ReloadUserData();
    }
}

extern "C" void acid_plaits_render(acid_plaits_t *p, const acid_plaits_params_t *pp, float *out, int n)
{
    plaits::Patch patch = {};
    patch.engine = pp->model;
    patch.note = pp->note + kTuneFix;
    patch.harmonics = pp->harmonics;
    patch.timbre = pp->timbre;
    patch.morph = pp->morph;
    patch.decay = pp->decay;
    patch.lpg_colour = pp->lpg_colour;
    patch.frequency_modulation_amount = pp->fm_env;
    patch.timbre_modulation_amount = pp->timbre_env;
    patch.morph_modulation_amount = pp->morph_env;

    plaits::Modulations m = {};
    m.trigger = pp->trigger ? 1.0f : 0.0f;
    m.level = pp->level;
    m.trigger_patched = !pp->sustained;
    m.level_patched = true;

    uint32_t saved = stmlib::Random::state();
    stmlib::Random::Seed(p->rng_state);
    p->voice.Render(patch, m, out, (size_t)n); // выход float, без 16-битной сетки модуля
    p->rng_state = stmlib::Random::state();
    stmlib::Random::Seed(saved);
}

extern "C" float acid_plaits_test_rcp(float x) { return stmlib::EspRcp(x); }
extern "C" float acid_plaits_test_rsqrt(float x) { return stmlib::EspRsqrt(x); }
