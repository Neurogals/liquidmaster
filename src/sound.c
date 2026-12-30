#include <obs-module.h>
#include <util/platform.h>
#include <stdatomic.h>
#include <stdlib.h>
#include "wave.h"
#include "gel.h"

enum { LM_BUSES=8, MAX_BYTES=8*1024*1024 };
static atomic_uint events[LM_BUSES];

void lm_sound_trigger(long long bus)
{
    if(bus>=1 && bus<=LM_BUSES) atomic_fetch_add(&events[bus-1],1);
}

typedef struct {
    obs_source_t *self;
    atomic_bool preview,dirty;
    uint8_t *file;
    lm_wave wave;
    unsigned bus,seen,cursor,delay;
    uint64_t start;
    bool playing;
    float block[2048];
} player;

static const char *sound_name(void *unused) { (void)unused; return "Liquidmaster Sound"; }

static void sound_update(void *data,obs_data_t *s)
{
    (void)s;
    atomic_store(&((player*)data)->dirty,true);
}

static void configure(player *a)
{
    obs_data_t *s=obs_source_get_settings(a->self);
    a->playing=false;
    free(a->file);
    a->file=NULL;
    a->wave=(lm_wave){0};
    a->bus=(unsigned)fmax(1,fmin(8,(double)obs_data_get_int(s,"bus")))-1;
    a->seen=atomic_load(&events[a->bus]);
    a->delay=(unsigned)fmax(0,fmin(1500,(double)obs_data_get_int(s,"delay")));
    const char *path=obs_data_get_string(s,"file");
    if(!path || !*path) {
        lm_parse(&a->wave,gel,sizeof gel);
    } else {
        FILE *fp=os_fopen(path,"rb");
        if(fp){
            long n=fseek(fp,0,SEEK_END)==0 ? ftell(fp) : -1;
            if(n>0 && n<=MAX_BYTES && fseek(fp,0,SEEK_SET)==0){
                a->file=malloc((size_t)n);
                if(a->file && fread(a->file,1,(size_t)n,fp)==(size_t)n)
                    lm_parse(&a->wave,a->file,(size_t)n);
            }
            fclose(fp);
        }
        if(!a->wave.pcm)
            blog(LOG_WARNING,"Liquidmaster Sound: cannot read WAV. Use mono/stereo PCM, up to 10 seconds.");
    }
    obs_data_release(s);
}

static void *sound_create(obs_data_t *s,obs_source_t *self)
{
    (void)s;
    player *a=calloc(1,sizeof *a);
    if(!a) return NULL;
    a->self=self;
    atomic_init(&a->dirty,true);
    atomic_init(&a->preview,false);
    return a;
}
static void sound_destroy(void *data)
{
    player *a=data;
    free(a->file);
    free(a);
}
static bool preview(obs_properties_t *p,obs_property_t *prop,void *data)
{
    (void)p; (void)prop;
    if(data) atomic_store(&((player*)data)->preview,true);
    return false;
}
static obs_properties_t *sound_props(void *data)
{
    obs_properties_t *p=obs_properties_create();
    obs_properties_add_int_slider(p,"bus","Sound channel (match filter)",1,8,1);
    obs_properties_add_path(p,"file","WAV file (empty = built-in squeeze)",OBS_PATH_FILE,"WAV (*.wav)",NULL);
    obs_properties_add_int_slider(p,"delay","Delay (ms)",0,1500,10);
    obs_properties_add_button2(p,"preview","Test sound (live output)",preview,data);
    obs_properties_add_text(p,"hint","Volume: OBS Audio Mixer. WAV: PCM or float, mono/stereo, max 10 s.",OBS_TEXT_INFO);
    return p;
}
static void sound_defaults(obs_data_t *s)
{
    obs_data_set_default_int(s,"bus",1);
    obs_data_set_default_int(s,"delay",0);
}

static void sound_tick(void *data,float seconds)
{
    (void)seconds;
    player *a=data;
    if(atomic_exchange(&a->dirty,false)) configure(a);
    unsigned seq=atomic_load(&events[a->bus]);
    bool play=atomic_exchange(&a->preview,false) || seq!=a->seen;
    a->seen=seq;
    if(!obs_source_active(a->self) || !a->wave.pcm){
        a->playing=false;
        return;
    }
    uint64_t now=os_gettime_ns();
    if(play){
        a->cursor=0;
        a->start=now+(uint64_t)a->delay*1000000;
        a->playing=true;
    }
    if(!a->playing || now<a->start) return;
    lm_wave w=a->wave;
    /* Queue about 75 ms ahead, never emit a whole clip at once. */
    uint64_t elapsed=now-a->start;
    if(elapsed>11000000000ULL){ a->playing=false; return; }
    unsigned at=(unsigned)(elapsed*w.rate/1000000000ULL);
    if(at>a->cursor+w.rate/10) a->cursor=at;
    unsigned end=at+w.rate*75/1000;
    if(end>w.frames) end=w.frames;
    while(a->cursor<end){
        unsigned n=end-a->cursor;
        if(n>1024) n=1024;
        for(unsigned i=0;i<n*w.channels;i++)
            a->block[i]=lm_sample(w,a->cursor*w.channels+i);
        struct obs_source_audio out={
            .data={(const uint8_t*)a->block},.frames=n,.samples_per_sec=w.rate,
            .format=AUDIO_FORMAT_FLOAT,.speakers=w.channels==1?SPEAKERS_MONO:SPEAKERS_STEREO,
            .timestamp=a->start+(uint64_t)a->cursor*1000000000ULL/w.rate
        };
        obs_source_output_audio(a->self,&out);
        a->cursor+=n;
    }
    if(a->cursor>=w.frames) a->playing=false;
}
void lm_register_sound(void)
{
    static struct obs_source_info info={
        .id="liquidmaster_sound",.type=OBS_SOURCE_TYPE_INPUT,.output_flags=OBS_SOURCE_AUDIO,
        .get_name=sound_name,.create=sound_create,.destroy=sound_destroy,
        .get_defaults=sound_defaults,.get_properties=sound_props,.update=sound_update,.video_tick=sound_tick
    };
    obs_register_source(&info);
}
