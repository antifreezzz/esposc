#include "acid_console.h"
#include "acid_math.h"
#include <math.h>

// Два оригинальных трека Sound перенесены в ноты и удары. В прошивке нет аудиозаписей.
// По восемь тактов 120 BPM. Бас и верхняя партия по восьмым, ударные по шестнадцатым.
typedef struct {
    uint8_t bass[8], lead[8][8];
    uint16_t kick[2], snare[2], hat[2];
} score_t;

static const score_t score[2]={
    {
        {38,38,38,38,46,36,36,36},
        {{62,0,74,0,0,62,0,74},{64,0,76,65,0,77,69,0},
         {72,0,0,69,0,0,69,0},{62,0,77,62,0,0,74,62},
         {70,0,0,70,0,62,77,65},{69,0,0,65,77,0,69,0},
         {79,0,0,72,79,0,67,72},{77,72,76,0,0,76,72,76}},
        {0x0105,0x4141},{0x1010,0x1010},{0x4444,0x4444}
    },{
        {36,31,35,33,36,31,35,33},
        {{64,0,68,0,73,0,64,65},{0,62,68,0,79,0,65,0},
         {0,63,68,0,73,0,68,71},{0,64,68,0,62,0,69,0},
         {64,0,68,0,73,0,64,62},{0,65,68,0,72,0,68,0},
         {0,66,68,0,63,0,65,69},{0,64,68,0,62,0,64,0}},
        {0x1009,0x8401},{0x1010,0x1010},{0x1090,0x92c0}
    }
};

void acid_console_init(acid_console_t *a,acid_console_mem_t *mem)
{
    *a=(acid_console_t){.mem=mem};
    if(!mem) return;
    acid_poly_va_init(&mem->va,16000);
    acid_poly_va_set_param(&mem->va,ACID_PVA_ATK,9);
    acid_poly_va_set_param(&mem->va,ACID_PVA_DEC,45);
    acid_poly_va_set_param(&mem->va,ACID_PVA_SUS,36);
    acid_poly_va_set_param(&mem->va,ACID_PVA_REL,9);
    acid_poly_va_set_param(&mem->va,ACID_PVA_FDEC,31);
    acid_poly_ep_init(&mem->ep,16000);
    acid_poly_ep_set_param(&mem->ep,ACID_PEP_REL,4);
    acid_poly_ep_set_param(&mem->ep,ACID_PEP_DECAY,15);
    acid_kick_init(&mem->kick,16000);
    acid_hat_init(&mem->hat,16000);
    acid_hat_set(&mem->hat,5100,0.015f,0.063f);
    acid_snare_init(&mem->snare,16000);
}

static void note(acid_poly_va_t *va,int key,float velocity,int accent)
{
    float hz=440.0f*acid_exp2_acc((key-69)*(1.0f/12));
    acid_poly_va_note_on(va,key,hz,velocity,accent);
}

// Отдельное состояние инструментов в PSRAM. Транспорт, патч и V1..V4 пользователя не трогаем.
static void band_tick(acid_console_t *a,int level)
{
    acid_console_mem_t *m=a->mem;
    const score_t *t=&score[a->track-1];
    int bar=a->step/16, i=a->step%16, mask=1<<i;
    int race=a->track==GAME_RACE;
    if(t->kick[bar&1]&mask) acid_kick_trigger(&m->kick);
    if(t->snare[bar&1]&mask) acid_snare_trigger(&m->snare);
    if((t->hat[bar&1]&mask) || (level && !(i&1)) || level>=2)
        acid_hat_trigger(&m->hat,level && i==14);
    if(!(i&1)){
        acid_poly_va_t *va=&m->va;
        acid_poly_va_notes_off(va);
        acid_poly_va_set_param(va,ACID_PVA_CUTOFF,(race ? 42 : 31)+level*11);
        int root=t->bass[bar];
        note(va,root+((i&2) && (race || level) ? 12 : 0),0.72f,i%4==0);
        int lead=t->lead[bar][i/2];
        acid_poly_ep_notes_off(&m->ep);
        if(lead) {
            float hz=440.0f*acid_exp2_acc((lead-69)*(1.0f/12));
            acid_poly_ep_note_on(&m->ep,lead,hz,race ? 0.68f : 0.47f,0);
        }
    }
    a->step=(a->step+1)%128;
}

static float music_sample(acid_console_t *a,const pl_game_sound_t *s)
{
    int track=s->track<=GAME_ARENA ? s->track : 0;
    if(a->track!=track && a->fade) a->fade--;
    else if(!track) return 0;
    else {
        if(a->track!=track){
            a->track=track;
            a->step=a->sample=a->cursor=0;
            acid_poly_va_reset(&a->mem->va);
            acid_poly_ep_reset(&a->mem->ep);
            acid_poly_ep_set_param(&a->mem->ep,ACID_PEP_CHAR,track==GAME_RACE ? 58 : 104);
            acid_poly_va_set_param(&a->mem->va,ACID_PVA_WAVE,track==GAME_RACE ? 0 : 64);
            a->mem->snare.body_env=a->mem->snare.noise_env=a->mem->hat.env=0;
        }
        if(a->fade<256) a->fade++;
    }
    if(!a->cursor){
        if(a->sample%2000==0) band_tick(a,s->intensity>2 ? 2 : s->intensity);
        float lead[16];
        acid_poly_va_render(&a->mem->va,a->music,16);
        if(acid_poly_ep_render(&a->mem->ep,lead,16))
            for(int i=0;i<16;i++) a->music[i]+=lead[i]*0.72f;
    }
    float out=a->music[a->cursor]*0.26f + acid_kick_next(&a->mem->kick)*0.13f
              +acid_snare_next(&a->mem->snare)*0.072f + acid_hat_next(&a->mem->hat)*0.052f;
    a->cursor=(a->cursor+1)%16;
    if(++a->sample==256000) a->sample=0;
    return out*(a->fade*(1.0f/256));
}

// Звук игры не проходит через пресет инструмента. При входе и выходе кроссфейд 16 мс.
// Память выделена при загрузке. Старый хвост отсекается счётчиком, без очистки из аудиозадачи.
void acid_console_mix(acid_console_t *a,const pl_game_pad_t *p,const pl_game_sound_t *s,
                      float *l,float *r,int n)
{
    if (!p->active && a->mix <= 0) return;
    if (p->active && s->serial != a->serial) {
        a->serial = s->serial;
        a->event = s->event;
        a->env = s->event ? 1 : 0;
        a->sweep = 0;
    }
    const float room = p->fx[0]*0.01f, echo = p->fx[1]*0.01f, tone = p->fx[2]*0.01f;
    const float motor = s->motor * (1.0f/127);
    for (int i=0;i<n;i++) {
        if (p->active) {
            if (a->mix<1) a->mix+=1.0f/768;
            if (a->mix>1) a->mix=1;
        } else if ((a->mix-=1.0f/768)<=0) {
            *a=(acid_console_t){.mem=a->mem};
            return;
        }
        if (++a->sub==3) {
            a->sub=0;
            a->rng=a->rng*1664525u+1013904223u;
            float noise=(int32_t)a->rng*(1.0f/2147483648.0f);
            a->motor+=0.008f*(motor-a->motor);
            a->phase+=(42+185*a->motor)*(1.0f/16000);
            if (a->phase>=1) a->phase-=1;
            float dry=(0.10f*(4*fabsf(a->phase-0.5f)-1)+noise*0.018f)*a->motor;
            if (a->env>0.0001f) {
                int boom=a->event==GAME_CRASH;
                float hz=boom ? 58 : a->event==GAME_CLEAR ? 800-530*a->env :
                         a->event==GAME_BOOST ? 160+490*(1-a->env) : 75+680*a->env*a->env;
                a->sweep+=hz*(1.0f/16000);
                if (a->sweep>=1) a->sweep-=1;
                float pulse=a->sweep<0.5f ? 1 : -1;
                dry+=a->env*(pulse*0.085f + noise*(boom ? 0.21f : a->event==GAME_HIT ? 0.14f : 0.045f));
                a->env*=boom || a->event==GAME_CLEAR ? 0.9994f : 0.9983f;
            }
            if(a->mem && (s->track || a->fade)) dry+=music_sample(a,s);
            a->low+=(0.022f+tone*tone*0.93f)*(dry-a->low);
            float wet[2]={0};
            float v=a->low;
            if (a->mem) {
                float *tap=&a->mem->echo[a->pos];
                float z=a->warm>=3840 ? *tap : 0;
                *tap=v+z*0.43f;
                if (++a->pos==3840) a->pos=0;
                v+=echo*0.62f*z;
                static const int length[]={479,593,709,787};
                for(int k=0;k<4;k++){
                    tap=&a->mem->comb[k][a->index[k]];
                    z=a->warm>=length[k] ? *tap : 0;
                    *tap=v+z*0.73f;
                    wet[k&1]+=z;
                    if (++a->index[k]==length[k]) a->index[k]=0;
                }
                if (a->warm<3840) a->warm++;
            }
            a->left=v+room*0.24f*wet[0];
            a->right=v+room*0.24f*wet[1];
        }
        l[i]+=a->mix*(a->left-l[i]);
        r[i]+=a->mix*(a->right-r[i]);
    }
}
