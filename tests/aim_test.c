#include "film.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static float descent(lm_mask *m, float v) {
    lm_film f={0};
    lm_flow flow={0};
    f.wet[24*128+64]=5;
    for(int i=0;i<60;i++)
        lm_film_step(&f,&flow,m,1.f/60,v,30,15,720);
    float sum=0, mass=0;
    for(int i=0;i<128*128;i++){
        sum+=f.wet[i]*(i/128-24);
        mass+=f.wet[i];
    }
    return sum/mass;
}
static void nozzle_tests(const lm_mask *m)
{
    lm_nozzles n=lm_parse_nozzles(" # front\r\n 12.5, 25 # left\r\n90, 8\n50, 90\n\n99,\nfoo,20\n121,30\n20,30,40\n",false,0,0);
    assert(n.count==3 && n.invalid==4 && !n.overflow);
    assert(n.points[0].x==.125f && n.points[0].y==.25f);
    assert(n.points[1].x==.9f && n.points[1].y==.08f);
    lm_nozzles px=lm_parse_nozzles("240,270\n1728,86.4\n960,972",true,1920,1080);
    assert(px.count==3 && !px.invalid);
    for(unsigned i=0;i<3;i++){
        assert(fabsf(px.points[i].x-n.points[i].x)<1e-6f);
        assert(fabsf(px.points[i].y-n.points[i].y)<1e-6f);
    }
    assert(!lm_parse_nozzles("0,0",true,0,1080).count);
    assert(lm_parse_nozzles("-20,120\n-20.01,100",false,0,0).invalid==1);
    lm_launch launch={.fixed=true,.all=true,.nozzles=n};
    lm_flow f={0};
    lm_burst_at(&f,m,720,1,1,.2f,0,true,(lm_rgb){0},&launch);
    assert(f.count==15);
    for(unsigned i=0;i<15;i++){
        assert(f.drops[i].x==n.points[i/5].x);
        assert(f.drops[i].y==n.points[i/5].y);
    }
    launch.all=false;
    f.count=0;
    lm_burst_at(&f,m,720,2,1,.2f,.4f,true,(lm_rgb){0},&launch);
    assert(f.count==10 && f.nozzle_cursor==2);
    assert(f.drops[0].x==n.points[0].x && f.drops[5].x==n.points[1].x);
    f.count=0;
    lm_burst_at(&f,m,720,2,1,.2f,.4f,true,(lm_rgb){0},&launch);
    assert(f.count==10 && f.nozzle_cursor==1);
    assert(f.drops[0].x==n.points[2].x && f.drops[5].x==n.points[0].x);
    f=(lm_flow){0};
    char many[1024]={0};
    for(unsigned i=0;i<66;i++){
        char line[16];
        snprintf(line,sizeof line,"%u,25\n",i);
        strcat(many,line);
    }
    launch.nozzles=lm_parse_nozzles(many,false,0,0);
    assert(launch.nozzles.count==64 && launch.nozzles.overflow==2);
    launch.all=true;
    lm_burst_at(&f,m,144,12,0,6,1.2f,true,(lm_rgb){0},&launch);
    assert(f.count==144);
    unsigned used=0;
    for(unsigned i=0;i<f.count;i++)
        if(!i || f.drops[i].x!=f.drops[i-1].x) used++;
    assert(used==64);
    f.count=140;
    lm_burst_at(&f,m,144,12,0,6,1.2f,true,(lm_rgb){0},&launch);
    assert(f.count==144 && f.nozzle_cursor==4);
    f=(lm_flow){0};
    launch.nozzles=(lm_nozzles){0};
    lm_burst_at(&f,m,720,12,1,6,1.2f,true,(lm_rgb){0},&launch);
    assert(!f.count);
    launch.fixed=false;
    launch.edge_spread=0;
    lm_burst_at(&f,m,720,3,1,.2f,0,false,(lm_rgb){.r=1},&launch);
    assert(f.count==15);
    for(unsigned i=0;i<f.count;i++)
        assert(f.drops[i].x==-.02f && f.drops[i].y==.5f);
    f=(lm_flow){0};
    launch.edge_spread=1;
    lm_burst_at(&f,m,720,12,1,.2f,0,false,(lm_rgb){.r=1},&launch);
    float min=1,max=0;
    for(unsigned i=0;i<f.count;i++){
        min=fminf(min,f.drops[i].y); max=fmaxf(max,f.drops[i].y);
    }
    assert(max-min>.5f);
    f=(lm_flow){0};
    launch=(lm_launch){.fixed=true,.all=true,.nozzles=n,.aim_distribution=0};
    lm_burst_at(&f,m,720,1,0,6,0,false,(lm_rgb){.r=1},&launch);
    unsigned hit=0,upper=0;
    for(unsigned i=0;i<64;i++){
        lm_step(&f,m,1.f/60,1,15,30,15);
        for(unsigned j=0;j<f.count;j++)
            if(f.drops[j].attached && f.drops[j].attached_age==0 && f.drops[j].contact_after>0){
                hit++; upper+=f.drops[j].y*128<48;
            }
    }
    printf("Nozzle test: %u core hits (%u upper), 64 points, capacity and parsing OK\n",hit,upper);
    assert(hit>250 && upper>250);
}
int main(void){
    uint8_t alpha[128*128]={0};
    for(int y=16;y<116;y++){
        int r=y<48?15:28;
        memset(alpha+y*128+64-r,255,2*r);
    }
    lm_mask m={.alpha=alpha,.width=128,.height=128,.valid=true,.x=.5f,.y=.56f};
    nozzle_tests(&m);
    for(int mode=0;mode<3;mode++){
        lm_flow f={.aim=mode==0?0:mode==1?9:71};
        lm_burst(&f,&m,720,12,0,6,1.2f,false,(lm_rgb){.r=1});
        assert(f.count==720);
        int hit=0,upper=0,hat=0;
        for(int i=0;i<64;i++){
            lm_step(&f,&m,1.f/60,1,15,30,15);
            for(unsigned j=0;j<f.count;j++){
                lm_drop *d=&f.drops[j];
                if(d->attached && d->attached_age==0 && d->contact_after>0){
                    hit++;
                    upper+=d->y*128<48;
                    hat+=d->y*128<32;
                }
            }
        }
        printf("mode %d: core %d, upper %d, hat %d\n",mode,hit,upper,hat);
        assert(hit>450);
        if(!mode)assert(upper>180 && hat>45);
        if(mode==1)assert(hat>350);
        if(mode==2)assert(upper==0);
    }
    float a=descent(&m,1),b=descent(&m,3);
    printf("1s descent in cells %.2f vs %.2f\n",a,b);
    assert(a>b && b>0);
}
