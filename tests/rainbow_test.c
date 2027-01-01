#include "film.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

enum { W = 64, H = 64, C = 32 * W + 32 };
static const lm_rgb red = {1,0,0}, blue = {0,0,1}, purple = {.5f,0,.5f};
static uint8_t alpha[W * H];
static lm_mask mask = {.alpha = alpha, .width = W, .height = H, .valid = true, .x = .5f, .y = .5f};
static lm_film film;
static lm_flow flow;
static float rgba[W * H * 4];

static bool near(float a, float b) { return fabsf(a-b)<0.0001f; }
static bool same(lm_rgb a, lm_rgb b) {return near(a.r,b.r)&&near(a.g,b.g)&&near(a.b,b.b);}
static lm_drop drop(lm_rgb color, float radius, bool attached)
{
    return (lm_drop){.x=32.5f/W,.y=32.5f/H,.radius=radius,.attached=attached,.color=color,.link=-1};
}
static void reset(void)
{
    memset(&film,0,sizeof film);
    memset(&flow,0,sizeof flow);
    memset(alpha,255,sizeof alpha);
    mask.dx=mask.dy=0;
}
static void step(float dt) {lm_film_step(&film,&flow,&mask,dt,1,6,1,720);}
static lm_rgb pixel(unsigned i)
{
    const float *p=&rgba[i*4];
    assert(p[3]>0);
    return (lm_rgb){p[0]/p[3],p[1]/p[3],p[2]/p[3]};
}
static void render(void){lm_density(&film,&flow,&mask,15,1,0,0,rgba);}

int main(void)
{
    reset();
    lm_burst(&flow,&mask,720,6,1,3,.5f,false,blue);
    assert(flow.count>0);
    for(unsigned i=0;i<flow.count;i++) assert(same(flow.drops[i].color, blue));
    flow.count=0;
    lm_burst(&flow,&mask,720,6,1,3,.5f,true,blue);
    unsigned distinct=0;
    for(unsigned i=0;i<flow.count;i++){
        bool seen=false;
        for(unsigned j=0;j<i;j++) seen |= same(flow.drops[i].color,flow.drops[j].color);
        distinct+=!seen;
    }
    assert(distinct>=2);

    for(int reverse=0;reverse<2;reverse++){
        reset();
        flow.count=2;
        flow.drops[reverse]=drop(red,.03f,true);
        flow.drops[1-reverse]=drop(blue,.01f,true);
        step(0);
        assert(near(film.wet[C],3.12f) && same(film.color[C],(lm_rgb){.75f,0,.25f}));
        /* The next colored hit, even after changing the picker, preserves the old dye. */
        flow.count=1;flow.drops[0]=drop(blue,.02f,true);
        step(0);
        assert(same(film.color[C],purple));
        render();
        assert(same(pixel(C),purple));
    }
    /* Translation and runoff preserve the actual pigment from both cells. */
    reset();
    film.wet[C]=1;film.color[C]=red;
    film.wet[C+1]=1;film.color[C+1]=blue;
    mask.dx=.5f/W;
    step(0);
    assert(near(film.wet[C+1],1) && same(film.color[C+1],purple));
    mask.dx=0;
    for(int i=0;i<30;i++)step(1.0f/60);
    bool descended=false;
    for(unsigned i=C+W;i<W*H;i++)
        if(film.wet[i]>.005f){
            descended=true;assert(near(film.color[i].r+film.color[i].b,1) && near(film.color[i].g,0));
        }
    assert(descended);

    /* A colored dangling thread receives dye from runoff and keeps it when
     * it breaks, contacts another opaque region and deposits its load. */
    reset();
    memset(alpha,0,sizeof alpha);
    memset(alpha+32*W+25,255,15);
    film.wet[C]=6;film.color[C]=red;
    film.threads[0]=(lm_thread){.x=32.5f/W,.y=32.65f/H,.mass=1,.length=.01f,.extension=2,.color=blue,.id=1};
    step(.01f);
    assert(film.threads[0].mass>1 && film.threads[0].color.r>0 && film.threads[0].color.b>0);
    lm_rgb mixed=film.threads[0].color;
    memset(alpha,0,sizeof alpha); /* lost support -> release */
    step(0);
    assert(flow.count>0 && same(flow.drops[0].color,mixed));
    memset(alpha,255,sizeof alpha);
    flow.drops[0].x=32.5f/W;flow.drops[0].y=32.5f/H;flow.drops[0].attached=true;
    step(0);
    assert(film.wet[C-W]>0 && same(film.color[C-W],mixed));

    /* Full saturation: order and alpha are independent of particle count and color.
     * Two overlapping spray drops form the same color regardless of iteration order.
     * A film+spray crossing uses both even when their density is exactly equal. */
    reset();
    flow.count=2;flow.drops[0]=drop(red,.03f,false);flow.drops[1]=drop(blue,.03f,false);
    render();assert(near(rgba[C*4+3],1) && same(pixel(C),purple));
    lm_drop swap=flow.drops[0];flow.drops[0]=flow.drops[1];flow.drops[1]=swap;
    render();assert(same(pixel(C),purple));
    flow.count=1;film.wet[C]=.68f/.52f;film.color[C]=red;
    render();assert(same(pixel(C),purple));
    /* Transparent texel contributes no dye; interpolating premultiplied samples
     * thus keeps hue and opacity continuous at the boundary. */
    assert(near(rgba[3],0) && near(rgba[0],0) && near(rgba[1],0) && near(rgba[2],0));
    for(unsigned i=0;i<W*H;i++)
        for(unsigned k=0;k<3;k++) assert(rgba[4*i+k]>=0 && rgba[4*i+k]<=rgba[4*i+3]+.0001f);
    flow.count=2;flow.drops[0]=drop(lm_rgb_from_hue(.99f),.03f,false);
    flow.drops[1]=drop(lm_rgb_from_hue(.01f),.03f,false);
    film.wet[C]=0;
    render();
    lm_rgb wrap=pixel(C);
    assert(wrap.r>.99f && wrap.g<.04f && wrap.b<.04f); /* red, not cyan */
    puts("PASS: fixed per-jet RGB, weighted deposits, advection, thread runoff, spray/film overlap, saturation and hue wrap");
}
