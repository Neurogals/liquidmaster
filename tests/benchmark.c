#include "film.h"
#include <stdio.h>
#include <time.h>
#include <string.h>
int main(void) {
    unsigned char alpha[128*72]={0};
    float rgba[128*72*4];
    for(int y=4;y<70;y++) memset(alpha+y*128+42,255,44);
    lm_mask mask={.alpha=alpha,.width=128,.height=72,.valid=true,.x=.5f,.y=.48f};
    lm_flow flow={0};
    lm_film film={0};
    clock_t start=clock();
    for(int i=0;i<1800;i++){
        if(i%30==0)lm_burst(&flow,&mask,720,12,0,6,1.2f,true,(lm_rgb){.r=1});
        lm_step(&flow,&mask,1.f/60,1,15,30,15);
        lm_film_step(&film,&flow,&mask,1.f/60,3,30,15,720);
        lm_density(&film,&flow,&mask,15,1,0,0,rgba);
    }
    printf("%.3f ms/frame\n",(clock()-start)*1000.0/CLOCKS_PER_SEC/1800);
}
