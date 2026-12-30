#include <assert.h>
#include "../src/sound.c"
static uint64_t clock_ns=1000000000;
static unsigned frames;
static bool active=true;
static const char *path="";
static int delay_ms;
static uint64_t first;
uint64_t os_gettime_ns(void){return clock_ns;}
bool obs_source_active(const obs_source_t *s){(void)s;return active;}
obs_data_t *obs_source_get_settings(const obs_source_t *s){(void)s;return NULL;}
void obs_data_release(obs_data_t *d){(void)d;}
long long obs_data_get_int(obs_data_t *d,const char *k){(void)d;return !strcmp(k,"bus")?1:delay_ms;}
const char *obs_data_get_string(obs_data_t *d,const char *k){(void)d;(void)k;return path;}
void blog(int level,const char *fmt,...){(void)level;(void)fmt;}
FILE *os_fopen(const char *p,const char *mode){return fopen(p,mode);}
void obs_source_output_audio(obs_source_t *s,const struct obs_source_audio *out)
{
    (void)s;
    if(!frames) first=out->timestamp;
    assert(out->timestamp==first+(uint64_t)frames*1000000000ULL/48000);
    assert(out->frames<=1024 && out->frames>0 && out->format==AUDIO_FORMAT_FLOAT);
    assert(out->speakers==SPEAKERS_STEREO && out->samples_per_sec==48000);
    const float *pcm=(const float*)out->data[0];
    for(unsigned i=0;i<out->frames*2;i++)
        assert(isfinite(pcm[i]) && fabsf(pcm[i])<=1);
    frames+=out->frames;
}
static void step(player *a,int ms){clock_ns+=ms*1000000ULL;sound_tick(a,ms*.001f);}
int main(void)
{
    player *a=sound_create(NULL,NULL);
    step(a,17);
    assert(a->wave.frames==41280 && !frames);
    lm_sound_trigger(0);lm_sound_trigger(2);lm_sound_trigger(9);
    step(a,17);assert(!frames);
    lm_sound_trigger(1);step(a,17);assert(frames>0);
    for(int i=0;i<60;i++)step(a,17);
    assert(frames==a->wave.frames);
    frames=0;delay_ms=300;path="sounds/squeeze.wav";sound_update(a,NULL);step(a,17);
    preview(NULL,NULL,a);step(a,17);step(a,299);assert(!frames);
    step(a,1);assert(frames>0);
    frames=0;lm_sound_trigger(1);step(a,17);assert(!frames);
    step(a,300);assert(frames>0 && a->cursor==frames);
    active=false;frames=0;step(a,20);lm_sound_trigger(1);step(a,20);
    active=true;step(a,500);assert(!frames);
    path="missing.wav";sound_update(a,NULL);step(a,17);assert(!a->wave.pcm);
    lm_wave w={0};
    for(size_t n=0;n<sizeof gel;n++)assert(!lm_parse(&w,gel,n));
    sound_destroy(a);
    puts("PASS WAV, playback timestamps, channel, delay, retrigger, inactive, bad file");
}
