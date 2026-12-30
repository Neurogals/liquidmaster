#ifndef LM_WAVE_H
#define LM_WAVE_H
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <string.h>
#include <math.h>

typedef struct {
    const uint8_t *pcm;
    unsigned rate, channels, frames, stride;
    bool floating;
} lm_wave;

static inline unsigned le16(const uint8_t *p) {return p[0] | (unsigned)p[1]<<8;}
static inline unsigned le32(const uint8_t *p) {return le16(p) | le16(p+2)<<16;}

static inline bool lm_parse(lm_wave *out,const uint8_t *p,size_t n)
{
    if(n<12 || memcmp(p,"RIFF",4) || memcmp(p+8,"WAVE",4)) return false;
    unsigned size=le32(p+4);
    if(size<4 || size>n-8) return false;
    n=(size_t)size+8;
    unsigned fmt=0,ch=0,rate=0,bits=0,align=0,len=0;
    const uint8_t *samples=NULL;
    for(size_t i=12;i+8<=n;){
        unsigned bytes=le32(p+i+4);
        const uint8_t *v=p+i+8;
        if(bytes>n-i-8) return false;
        if(!memcmp(p+i,"fmt ",4)){
            if(bytes<16) return false;
            fmt=le16(v); ch=le16(v+2); rate=le32(v+4);
            align=le16(v+12); bits=le16(v+14);
            if(fmt==65534 && bytes>=40 && le16(v+16)>=22)
                fmt=le32(v+24);
        } else if(!memcmp(p+i,"data",4)){
            samples=v; len=bytes;
        }
        i+=8u+(size_t)bytes+(bytes&1);
    }
    if(!samples || !len || ch<1 || ch>2 || rate<8000 || rate>96000 ||
       !((fmt==1 && (bits==16 || bits==24 || bits==32)) || (fmt==3 && bits==32)) ||
       align!=ch*(bits/8) || len%align || len/align>rate*10) return false;
    *out=(lm_wave){samples,rate,ch,len/align,bits/8,fmt==3};
    return true;
}

static inline float lm_sample(lm_wave w,unsigned i)
{
    const uint8_t *v=w.pcm+(size_t)i*w.stride;
    if(w.floating){
        float x;
        memcpy(&x,v,4);
        return isfinite(x)?fmaxf(-1,fminf(1,x)):0;
    }
    unsigned x=le16(v);
    if(w.stride>2) x|=(unsigned)v[2]<<16;
    if(w.stride>3) x|=(unsigned)v[3]<<24;
    unsigned sign=1u<<(w.stride*8-1);
    return (float)((int64_t)(x^sign)-sign)/sign;
}
#endif
