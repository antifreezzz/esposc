// Карманная аркада. Логика шагает по 1/30 с независимо от скорости вывода.
#include "pl_console.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int limit(int x,int a,int b) { return x<a ? a : x>b ? b : x; }

int pl_game_slot(int key,int r)
{
    int x=key%3,y=key/3;
    switch (r) {
    case 1: return (2-x)*4+y;
    case 2: return 11-key;
    case 3: return x*4+3-y;
    default: return key;
    }
}

static const uint8_t pad[2][12]={
    // Вверх по корпусу - дополнительные кнопки. Основные всегда стоят рядом попарно.
    {JOY_L,JOY_R,JOY_DOWN, JOY_LEFT,JOY_RIGHT,0, 0,0,JOY_PAUSE, JOY_UP,JOY_A,0},
    {JOY_L,JOY_R,JOY_DOWN,JOY_PAUSE, JOY_LEFT,JOY_RIGHT,JOY_UP,JOY_A, JOY_LEFT,JOY_RIGHT,JOY_UP,JOY_A}
};

int pl_game_joy(unsigned keys,int r)
{
    int joy=0;
    for(int k=0;k<12;k++)
        if(keys&(1u<<k)) joy|=pad[r&1][pl_game_slot(k,r)];
    return joy;
}

void pl_game_touch(int *x,int *y,int r)
{
    int a=*x/3,b=*y/3;
    for(int i=0;i<r;i++){
        int next=159-a;
        a=b;
        b=next;
    }
    *x=a;
    *y=b;
}

// Штатная ориентация LVGL 90°. Буфер RGB развёрнут по строкам, запись в PSRAM подряд.
void pl_game_zoom(const uint16_t *src,uint16_t *fb,int r)
{
    const int start[]={159,0,159*160,25599};
    const int dx[]={160,1,-160,-1}, dy[]={-1,160,1,-160};
    uint16_t line[480];
    for(int y=0;y<160;y++){
        int pos=start[r]+y*dy[r];
        uint16_t *out=fb+y*1440;
        for(int x=0;x<160;x++,pos+=dx[r]){
            uint16_t v=src[pos];
            line[3*x]=v;
            line[3*x+1]=v;
            line[3*x+2]=v;
        }
        memcpy(out,line,sizeof line);
        memcpy(out+480,line,sizeof line);
        memcpy(out+960,line,sizeof line);
    }
}

static const char maze[16][17]={
    "################",
    "#......#.......#",
    "#......#.......#",
    "#..##......##..#",
    "#..##......##..#",
    "#......##......#",
    "#......##......#",
    "###..#....#..###",
    "#....#....#....#",
    "#......##......#",
    "#......##......#",
    "#..##......##..#",
    "#..##......##..#",
    "#......#.......#",
    "#..............#",
    "################"
};

static int clear(float x,float y)
{
    return x>=1 && x<15 && y>=1 && y<15 && maze[(int)y][(int)x]=='.';
}

static int visible(float x,float y,float dx,float dy)
{
    int n=(int)(fmaxf(fabsf(dx),fabsf(dy))*8)+1;
    dx/=n;
    dy/=n;
    for(int i=1;i<n;i++){
        x+=dx;
        y+=dy;
        if(!clear(x,y)) return 0;
    }
    return 1;
}

static void spawn_wave(pl_game_t *g)
{
    static const uint8_t spawn[3][GAME_BOTS][2]={
        {{5,1},{1,6},{9,3},{13,9},{6,12},{2,13}},
        {{6,1},{1,5},{8,4},{14,8},{7,12},{3,14}},
        {{5,1},{1,4},{9,1},{11,7},{9,14},{1,11}}
    };
    g->x=1.6f;
    g->y=1.5f;
    g->angle=0;
    g->turn=g->fire=g->impact=0;
    for(int k=0;k<GAME_BOTS;k++){
        const uint8_t *xy=spawn[g->wave-1][k];
        g->bot[k].x=xy[0]+0.5f;
        g->bot[k].y=xy[1]+0.5f;
        g->bot[k].alive=1;
        g->bot[k].charge=0;
    }
}

void pl_game_start(pl_game_t *g,int mode)
{
    int rotation=g->rotation, fps=g->fps, online=g->online;
    uint8_t serial=g->sound.serial, muted=g->muted, fx[3];
    memcpy(fx,g->fx,sizeof fx);
    *g=(pl_game_t){.mode=mode,.rotation=rotation,.fps=fps,.online=online,.time=30*48,
        .boost=100,.hp=100,.wave=1};
    if(mode==GAME_ARENA) spawn_wave(g);
    g->muted=muted;
    g->sound.serial=serial;
    memcpy(g->fx,fx,sizeof fx);
}

static void effect(pl_game_t *g,int event)
{
    g->sound.serial++;
    g->sound.event=event;
}

static int traffic(int index)
{
    return ((index*17+index/3)%3-1)*49;
}

static int bend(int distance)
{
    int t=(distance/5000)%9;
    static const int turns[]={0,1,1,0,-1,0,-1,-1,1};
    return turns[t];
}

static void race(pl_game_t *g,int joy)
{
    int nitro=(joy&JOY_A) && g->boost>0 && g->speed>50;
    int steer=!!(joy&JOY_RIGHT)-!!(joy&JOY_LEFT);
    int vmax=nitro ? 213 : 150;
    if(nitro) {
        if(g->boost==100) effect(g,GAME_BOOST);
        g->boost=limit(g->boost-2,0,100);
    } else if(!(joy&JOY_A)) g->boost=limit(g->boost+1,0,100);
    int acc=(joy&JOY_DOWN) ? -7 : nitro ? 6 : (joy&JOY_UP) ? 3 : -2;
    if(g->speed>vmax && acc>0) acc=-2;
    g->speed=limit(g->speed+acc,0,215);
    g->lane=limit(g->lane+steer*5-bend(g->distance)*(g->speed/70),-115,115);
    if((g->lane<-88 || g->lane>88) && g->speed>45) g->speed-=5;
    int before=g->distance;
    g->distance+=g->speed;
    int car=g->distance/3100;
    if(g->bonus) g->bonus--;
    if(car && car!=before/3100 && g->distance<GAME_FINISH){
        int gap=abs(traffic(car)-g->lane);
        if(gap<23){
            g->speed/=4;
            g->flash=9;
            g->chain=g->bonus=0;
            g->crash++;
            effect(g,GAME_CRASH);
        } else {
            g->chain=limit(g->chain+1,1,9);
            g->score+=(gap<40 ? 300 : 100)*g->chain;
            if(gap<40) {
                g->boost=limit(g->boost+40,0,100);
                g->bonus=15;
                effect(g,GAME_BOOST);
            }
        }
    }
    g->time--;
    if(g->distance>=GAME_FINISH) g->result=GAME_WIN;
    else if(!g->time) g->result=GAME_LOSS;
    g->sound.motor=14+g->speed/2;
}

static void arena(pl_game_t *g,int joy)
{
    if(g->break_time){
        if(!--g->break_time){
            g->wave++;
            g->hp=limit(g->hp+25,0,100);
            spawn_wave(g);
        }
        return;
    }
    if(g->impact) g->impact--;
    // Короткое касание для прицеливания, при удержании быстрый разворот.
    int dir=!!(joy&JOY_RIGHT)-!!(joy&JOY_LEFT);
    g->turn=dir ? (g->turn*dir>0 ? limit(g->turn+dir,-7,7) : dir) : 0;
    g->angle+=0.033f*dir+0.009f*g->turn;
    if(g->angle>6.283185f) g->angle-=6.283185f;
    if(g->angle<0) g->angle+=6.283185f;
    float c=cosf(g->angle),s=sinf(g->angle);
    float step=0.105f*(!!(joy&JOY_UP)-!!(joy&JOY_DOWN));
    float side=0.083f*(!!(joy&JOY_R)-!!(joy&JOY_L));
    float dx=c*step-s*side,dy=s*step+c*side;
    if(clear(g->x+dx*2,g->y)) g->x+=dx;
    if(clear(g->x,g->y+dy*2)) g->y+=dy;
    if(g->fire) g->fire--;
    int shoot=!g->fire && (joy&JOY_A), hit=-1;
    float best=100;
    for(int k=0;k<GAME_BOTS;k++){
        if(!g->bot[k].alive) continue;
        float x=g->bot[k].x-g->x,y=g->bot[k].y-g->y;
        float dist=x*x+y*y;
        if(!visible(g->x,g->y,x,y)){
            g->bot[k].charge=0;
            continue;
        }
        if(shoot && x*c+y*s>0 && fabsf(y*c-x*s)<0.38f && dist<best){
            hit=k;
            best=dist;
        }
        // Стрелок запоминает позицию перед выстрелом. За время вспышки можно уйти вбок.
        if(k%2==0 && dist<49 && dist>1){
            int *charge=&g->bot[k].charge;
            if(++*charge==1){
                g->bot[k].tx=g->x;
                g->bot[k].ty=g->y;
            }
            if(*charge>=33-4*g->wave){
                float ex=g->bot[k].tx-g->x,ey=g->bot[k].ty-g->y;
                if(!g->flash && !shoot && ex*ex+ey*ey<0.24f){
                    g->hp-=10;
                    g->flash=12;
                    effect(g,GAME_CRASH);
                }
                *charge=-36;
            }
        } else if(dist>0.38f){
            g->bot[k].charge=0;
            float d=(0.021f+0.007f*g->wave)/sqrtf(dist);
            if(clear(g->bot[k].x-x*d,g->bot[k].y-y*d)){
                g->bot[k].x-=x*d;
                g->bot[k].y-=y*d;
            }
        } else if(!g->flash && !shoot){
            g->hp-=10;
            g->flash=16;
            effect(g,GAME_CRASH);
        }
    }
    if(shoot){
        g->fire=7;
        if(hit>=0){
            g->bot[hit].alive=0;
            g->kills++;
            g->impact=6;
        }
        effect(g,hit>=0 ? GAME_HIT : GAME_SHOT);
    }
    if(g->hp<=0) g->result=GAME_LOSS;
    else if(g->kills==GAME_BOTS*g->wave){
        if(g->wave==3) g->result=GAME_WIN;
        else {
            effect(g,GAME_CLEAR);
            g->break_time=45;
        }
    }
}

void pl_game_tick(pl_game_t *g,int joy)
{
    if(g->paused || g->result || g->mode==GAME_MENU) return;
    if(g->flash) g->flash--;
    g->ticks++;
    if(g->mode==GAME_RACE) race(g,joy);
    else arena(g,joy);
    if(g->result){
        g->sound.motor=0;
        effect(g,g->result==GAME_WIN ? GAME_CLEAR : GAME_CRASH);
    }
}

// RGB565, шрифт 3x5. Фон, спрайты и интерфейс рисуем в одном буфере 160x160.
enum { INK=0x0844, SLATE=0x198b, WHITE=0xf7df, ICE=0x3fdb, PINK=0xfb38, SUN=0xff4a, LIME=0xaff0, RED=0xf9a8 };
static void box(uint16_t *p,int x,int y,int w,int h,uint16_t color)
{
    int end=limit(x+w,0,160),bottom=limit(y+h,0,160);
    for(int j=limit(y,0,160);j<bottom;j++)
        for(int i=limit(x,0,160);i<end;i++) p[160*j+i]=color;
}

static void label(uint16_t *p,int x,int y,const char *s,int scale,int color)
{
    static const unsigned short letters[]={
        025552,022262,074217,071717,011755,071747,075747,022117,075757,071757,
        055752,065656,034443,065556,074647,044647,035443,055755,072227,025111,
        055645,074444,055775,055575,025552,044656,035552,055656,061243,022227,
        075555,025555,057755,055255,022255,074217
    };
    for(;*s;s++,x+=4*scale){
        int bits=*s>='0' && *s<='9' ? letters[*s-'0'] :
                 *s>='A' && *s<='Z' ? letters[*s-'A'+10] :
                 *s=='/' ? 044211 : *s=='-' ? 000700 : *s=='+' ? 002720 : 0;
        for(int j=0;j<5;j++,bits>>=3)
            for(int i=0;i<3;i++)
                if(bits&(4>>i)) box(p,x+i*scale,y+j*scale,scale,scale,color);
    }
}

static void center(uint16_t *p,int x,int y,const char *s,int scale,int color)
{
    label(p,x-((int)strlen(s)*4-1)*scale/2,y,s,scale,color);
}

static void skyline(uint16_t *p,int y)
{
    for(int j=0;j<60;j++) {
        int c=0x18af+(j/5)*0x0800+(j/8)*0x20;
        box(p,0,y+j,160,1,c);
        int h=j-33;
        if(abs(h)<20 && (h<1 || j%4)){
            int r=(int)sqrtf(400-h*h);
            box(p,80-r,y+j,2*r,1,h<0 ? SUN : 0xfc06);
        }
    }
    for(int i=0;i<160;i+=5){
        int h=((i*31)^(i*15))%17+2;
        box(p,i,y+60-h,5,h,0x20c9);
        for(int j=3;j<h;j+=4) box(p,i+1,y+60-j,2,1,i%3 ? 0x5a59 : PINK);
    }
}

static void car(uint16_t *p,int x,int y,int s,int paint)
{
    box(p,x-9*s,y-4*s,18*s,5*s,INK);
    box(p,x-8*s,y-5*s,16*s,4*s,paint);
    box(p,x-6*s,y-8*s,12*s,4*s,paint);
    box(p,x-5*s,y-7*s,10*s,2*s,SLATE);
    box(p,x-5*s,y-7*s,4*s,1*s,ICE);
    box(p,x-8*s,y-4*s,16*s,s,WHITE);
    box(p,x-3*s,y-4*s,6*s,2*s,INK);
    box(p,x-2*s,y-2*s,4*s,s,SUN);
    for(int k=-1;k<=1;k+=2) box(p,x+(k*6-2)*s,y-3*s,4*s,s,RED);
}

static int road_x(const pl_game_t *g,int depth)
{
    int z=60-depth;
    return 80-g->lane*depth/90+bend(g->distance)*z*z/110;
}

static void draw_race(const pl_game_t *g,uint16_t *p)
{
    int tunnel=g->distance>GAME_FINISH/3 && g->distance<GAME_FINISH*2/3;
    if(tunnel){
        int shift=(g->distance/90)%20;
        for(int k=4;k>=0;k--){
            int w=12+20*k+shift;
            int x=road_x(g,0);
            box(p,x-w,76-w,2*w,2*w,0x184b);
            box(p,x-w,76-w,2*w,3,ICE);
            box(p,x-w,76-w,3,w,PINK);
            box(p,x+w-3,76-w,3,w,PINK);
        }
    } else {
        skyline(p,16);
        if(g->distance>=GAME_FINISH*2/3){
            for(int i=0;i<52;i++) box(p,(i*71)%160,18+(i*29)%40,1,1,WHITE);
        }
    }
    for(int z=0;z<64;z++){
        int x=road_x(g,z), w=7+z*3/2;
        int line=(g->distance+35000/(z+3))/220;
        box(p,0,76+z,160,1,(line&1) ? 0x490f : 0x388d);
        box(p,x-w-4,76+z,2*w+8,1,(line&1) ? PINK : WHITE);
        box(p,x-w,76+z,w*2,1,(line&1) ? 0x2149 : 0x216a);
        for(int k=-1;k<=1;k+=2){
            if(line&1) box(p,x+k*w/3,76+z,1+z/20,1,ICE);
            if(!(line%5)){
                box(p,x+k*(w+9),72+z-z/4,2,4+z/4,INK);
                box(p,x+k*(w+9)-1,72+z-z/4,4,2,ICE);
            }
        }
    }
    int next=g->distance/3100+1;
    for(int k=next+1;k>=next;k--){
        if(k*3100>=GAME_FINISH) continue;
        int d=k*3100-g->distance;
        int z=33000/(540+d);
        int x=road_x(g,z)+traffic(k)*(z+4)/70;
        if(z<17) {
            int w=2+z/4;
            box(p,x-w,76+z-w,2*w,w,INK);
            box(p,x-w,76+z-w+1,2*w,2,k&1 ? SUN : LIME);
        } else car(p,x,76+z,1+z/34,k&1 ? SUN : LIME);
    }
    if(g->speed>155){
        for(int i=0;i<11;i++){
            int y=(g->distance/36+i*17)%60;
            box(p,i%2 ? 11+y/5 : 148-y/5,76+y,1,3+y/12,i%3 ? ICE : WHITE);
        }
        for(int x=66;x<=88;x+=22){
            box(p,x,133,6,6,ICE);
            box(p,x+2,133,2,4+(g->ticks%4),WHITE);
        }
    }
    if(g->bonus) center(p,80,58,"CLOSE +40",1,LIME);
    box(p,54,132,52,3,INK);
    car(p,80,132,2,g->flash ? WHITE : PINK);
    box(p,61,119,38,2,INK);
    box(p,60,118,40,1,PINK);
    box(p,64,126,9,2,RED);
    box(p,87,126,9,2,RED);
    box(p,77,129,6,2,WHITE);
    char str[40];
    snprintf(str,sizeof str,"%03d KMH",g->speed);
    label(p,4,22,str,2,WHITE);
    snprintf(str,sizeof str,"%02d S",(g->time+29)/30);
    label(p,125,22,str,2,g->time<300 ? RED : SUN);
    box(p,4,17,152,2,SLATE);
    box(p,4,17,152*g->distance/GAME_FINISH,2,ICE);
    snprintf(str,sizeof str,"%05d X%d",g->score,g->chain);
    box(p,109,33,48,9,INK);
    center(p,133,35,str,1,SUN);
    box(p,4,35,34,3,SLATE);
    box(p,4,35,34*g->boost/100,3,LIME);
}

static void draw_arena(const pl_game_t *g,uint16_t *p)
{
    float c=cosf(g->angle),s=sinf(g->angle),depth[160];
    for(int j=0;j<62;j++){
        box(p,0,77-j,160,1,0x1085+0x20*(j/13));
        box(p,0,78+j,160,1,j>5 && (600/j)%8==0 ? 0x324d : 0x18c8);
    }
    // DDA: одна колонка на луч. Перпендикулярная глубина нужна и для перекрытия дронов.
    for(int i=0;i<160;i++){
        float f=(i-80)*0.01f, dx=c-s*f, dy=s+c*f;
        int x=(int)g->x,y=(int)g->y,sx=dx<0 ? -1 : 1,sy=dy<0 ? -1 : 1;
        float ax=1/fmaxf(0.00001f,fabsf(dx)),ay=1/fmaxf(0.00001f,fabsf(dy));
        float a=(dx<0 ? g->x-x : x+1-g->x)*ax,b=(dy<0 ? g->y-y : y+1-g->y)*ay;
        int side;
        float d;
        do {
            side=a>b;
            if(side){ y+=sy; d=b; b+=ay; }
            else { x+=sx; d=a; a+=ax; }
        } while(maze[y][x]=='.');
        depth[i]=d;
        float u=side ? g->x+d*dx : g->y+d*dy;
        int tex=(int)(u*32)&31;
        int edge=tex<=1 || tex==31;
        int h=limit((int)(51/fmaxf(0.1f,d)),1,240);
        int col=d>6 ? 0x1949 : side ? 0x224d : 0x436f;
        int strip=g->wave==1 ? ICE : g->wave==2 ? PINK : SUN;
        int top=limit(78-h,16,139),end=limit(78+h,16,139);
        // Вертикальная координата текстуры в фиксированной точке. Панели и вентиляция.
        int inc=4096/h,v=4096+(top-78)*inc;
        for(int j=top;j<=end;j++,v+=inc){
            int row=v>>8, paint=col;
            if(edge || row<2 || row>=30 || row==10 || row==26) paint=INK;
            else if(row==3 || row==11 || tex==2) paint=col+0x1082;
            else if(row==5 || row==6) paint=tex<7 || tex>24 ? INK : strip;
            else if(row>=14 && row<=23 && tex>=6 && tex<26){
                if((x+y)%3) paint=(row&1) ? 0x1107 : 0x214b;
                else paint=(tex==6 || tex==25 || row==14 || row==23) ? INK :
                           row==17 && tex<13 ? SUN : row==20 && tex<17 ? strip : 0x1908;
            } else if(row>=27 && tex>2 && tex<30) paint=((tex+row)&4) ? 0x8be4 : INK;
            p[j*160+i]=paint;
        }
    }
    static const char *sprite[]={
        "020000020","022222220","224444422","423333324","422111224",
        "022222220","001414100","010000010","030000030"};
    static const uint16_t color[]={0,INK,RED,SUN,WHITE};
    for(int k=0;k<GAME_BOTS;k++){
        if(!g->bot[k].alive) continue;
        float dx=g->bot[k].x-g->x,dy=g->bot[k].y-g->y,z=c*dx+s*dy;
        if(z<0.24f) continue;
        int middle=80+(int)((c*dy-s*dx)*100/z);
        int w=limit((int)(71/z),4,132),top=78-w/2+((g->ticks/5+k)%3);
        for(int x=0;x<w;x++){
            int i=middle-w/2+x;
            if(i<0 || i>=160 || depth[i]<=z) continue;
            for(int y=0;y<w;y++){
                int b=sprite[9*y/w][9*x/w]-'0';
                if(b && y+top>=16 && y+top<140) {
                    int glow=g->bot[k].charge>0 && (g->ticks/3)%2;
                    int paint=b==2 && !(k&1) ? (glow ? WHITE : PINK) : color[b];
                    p[(y+top)*160+i]=paint;
                }
            }
            depth[i]=z;
        }
    }
    for(int dir=-1;dir<=1;dir+=2){
        box(p,78+dir*6,77,5,3,INK);
        box(p,79,76+dir*6,3,5,INK);
        box(p,79+dir*6,78,3,1,WHITE);
        box(p,80,77+dir*6,1,3,WHITE);
        if(g->impact){
            int d=16-2*g->impact;
            for(int a=-1;a<=1;a+=2){
                box(p,80+dir*d,78+a*d,3,2,SUN);
                box(p,80+dir*d*2,78+a*d/2,2,1,PINK);
            }
        }
    }
    box(p,80,78,1,1,WHITE);
    for(int i=0;i<GAME_BOTS;i++)
        if(g->bot[i].alive && g->bot[i].charge>0){
            int len=g->bot[i].charge*54/(33-4*g->wave);
            box(p,52,20,56,12,INK);
            center(p,80,22,"LOCK ON",1,RED);
            box(p,53,29,len,2,RED);
            break;
        }
    int h=g->fire>4 ? 6 : 0;
    if(h){
        box(p,76,93,9,24,SUN);
        box(p,69,105,23,6,WHITE);
    }
    box(p,70,111+h,21,30,INK);
    box(p,73,113+h,15,28,0x6bb2);
    box(p,78,114+h,5,12,ICE);
    box(p,66,126+h,29,16,SLATE);
    box(p,72,129+h,17,3,h ? SUN : PINK);
    for(int sign=-1;sign<=1;sign+=2){
        for(int j=0;j<20;j++){
            int x=80+sign*(12+j/2);
            box(p,x-5,120+j+h,11,1,INK);
            box(p,x-3,120+j+h,7,1,j%5 ? 0x4acf : SLATE);
            box(p,x-1,120+j+h,2,1,h ? SUN : ICE);
        }
    }
    for(int j=0;j<16;j++) for(int i=0;i<16;i++)
        box(p,4+i*2,20+j*2,2,2,maze[j][i]=='#' ? 0x52cf : INK);
    for(int k=0;k<GAME_BOTS;k++)
        if(g->bot[k].alive) box(p,4+2*g->bot[k].x,20+2*g->bot[k].y,2,2,RED);
    box(p,4+2*g->x,20+2*g->y,2,2,LIME);
    box(p,4+2*g->x+c*3,20+2*g->y+s*3,1,1,WHITE);
    char str[24];
    snprintf(str,sizeof str,"%d/6",g->kills-GAME_BOTS*(g->wave-1));
    box(p,123,18,35,24,INK);
    label(p,130,21,str,2,SUN);
    snprintf(str,sizeof str,"WAVE %d",g->wave);
    label(p,129,34,str,1,ICE);
    label(p,4,128,"HP",1,WHITE);
    box(p,14,128,40,5,INK);
    box(p,14,128,g->hp*2/5,5,g->hp<40 ? RED : LIME);
}

static void menu(const pl_game_t *g,uint16_t *p)
{
    skyline(p,16);
    box(p,42,21,76,21,INK);
    center(p,80,24,"ARCADE",3,WHITE);
    box(p,4,47,74,38,INK);
    box(p,82,47,74,38,INK);
    box(p,4,47,74,2,PINK);
    box(p,82,47,74,2,ICE);
    center(p,41,55,"ION RUN",2,PINK);
    center(p,119,55,"VAULT 6",2,ICE);
    center(p,41,72,"RACE / K01",1,WHITE);
    center(p,119,72,"FPS / K02",1,WHITE);
    int wide=g->rotation&1;
    for(int i=0;i<12;i++){
        int x=6+i%(3+wide)*17,y=91+i/(3+wide)*12;
        int key=pad[wide][i];
        const char *name=key==JOY_A ? "F" : key==JOY_LEFT ? "L" : key==JOY_RIGHT ? "R" :
                         key==JOY_UP ? "GO" : key==JOY_DOWN ? "BK" : key==JOY_PAUSE ? "P" :
                         key==JOY_L ? "SL" : key==JOY_R ? "SR" : "";
        int bg=key==JOY_A ? PINK : key==JOY_UP ? SUN : key==JOY_LEFT || key==JOY_RIGHT ? ICE :
               key ? SLATE : 0x10a7;
        box(p,x,y,15,10,bg);
        center(p,x+7,y+2,name,1,bg==SLATE ? WHITE : INK);
    }
    label(p,78,92,"L R   TURN",1,ICE);
    label(p,78,101,"GO    GAS / WALK",1,SUN);
    label(p,78,110,"F     BOOST / FIRE",1,PINK);
    label(p,78,119,"BK    BRAKE / BACK",1,WHITE);
    label(p,78,128,"SL SR STRAFE",1,WHITE);
}

void pl_game_draw(const pl_game_t *g,uint16_t *p)
{
    box(p,0,0,160,160,INK);
    if(g->mode==GAME_MENU) menu(g,p);
    else if(g->mode==GAME_RACE) draw_race(g,p);
    else draw_arena(g,p);
    if(g->flash>6){
        box(p,0,16,3,124,RED);
        box(p,157,16,3,124,RED);
    }
    if(g->break_time && !g->paused){
        box(p,18,53,124,43,INK);
        center(p,80,61,"WAVE CLEAR",2,ICE);
        center(p,80,81,"REPAIR +25",1,LIME);
    }
    if(g->paused || g->result){
        box(p,20,56,120,g->paused ? 64 : 43,INK);
        if(g->paused){
            box(p,38,96,84,21,SLATE);
            center(p,80,104,g->muted ? "MUSIC OFF" : "MUSIC ON",1,g->muted ? WHITE : LIME);
        }
        center(p,80,64,g->paused ? "PAUSED" : g->result==GAME_WIN ? "CLEAR" : "GAME OVER",2,SUN);
        center(p,80,83,g->paused ? "TAP TO RESUME" : "TAP TO RETRY",1,WHITE);
    }
    box(p,0,0,160,16,INK);
    box(p,0,0,36,16,SLATE);
    center(p,18,5,g->mode ? "MENU" : "EXIT",1,WHITE);
    if(!g->mode) box(p,38,0,42,16,SLATE);
    center(p,59,5,g->mode ? (g->paused ? "PLAY" : "PAUSE") : g->muted ? "MUSIC OFF" : "MUSIC ON",
           1,g->mode ? ICE : g->muted ? WHITE : LIME);
    char buf[32];
    snprintf(buf,sizeof buf,"%02d FPS",g->fps);
    center(p,98,5,g->online ? buf : "NO PAD",1,g->online ? LIME : RED);
    box(p,120,0,40,16,SLATE);
    center(p,140,5,"ROTATE",1,SUN);
    box(p,0,140,160,20,INK);
    const char *names[]={"VERB","ECHO","TONE"};
    for(int i=0;i<3;i++){
        int x=4+i*53;
        snprintf(buf,sizeof buf,"%d %s %d",i+1,names[i],g->fx[i]);
        label(p,x,144,buf,1,WHITE);
        box(p,x,153,46,3,SLATE);
        box(p,x,153,g->fx[i]*46/100,3,i==0 ? PINK : i==1 ? ICE : SUN);
    }
}
