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
int main(void){
    uint8_t alpha[128*128]={0};
    for(int y=16;y<116;y++){
        int r=y<48?15:28;
        memset(alpha+y*128+64-r,255,2*r);
    }
    lm_mask m={.alpha=alpha,.width=128,.height=128,.valid=true,.x=.5f,.y=.56f};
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
