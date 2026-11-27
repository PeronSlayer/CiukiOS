/* fx-midisf: SoundFont 2 trust boundary (file probe and in-memory validation
 * agree on a corpus of good and malicious banks), the per-user/system
 * catalogue, default persistence, the shared renderer (independent sources,
 * volume events, resets, reload) and its CPU budget. argv: corpus folder, scratch folder. */
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#undef _SC_PAGESIZE
#undef _SC_OPEN_MAX
#undef _SC_ARG_MAX
#undef _SC_THREAD_KEYS_MAX
#undef _SC_THREAD_STACK_MIN
#include "../../../apps/desktop/midi_synth.h"
static void bytes(struct ms_engine *s,unsigned source,const unsigned *wire,unsigned n)
{for(unsigned i=0;i<n;i++){struct ciuki_synth_event e={source,wire[i]};ms_event(s,&e);}}
static void message(struct ms_engine *s,unsigned source,unsigned status,unsigned a,unsigned b)
{unsigned wire[]={status,a,b};bytes(s,source,wire,(status&0xe0)==0xc0 ? 2 : 3);}
static void event(struct ms_engine *s,unsigned source,unsigned byte){struct ciuki_synth_event e={source,byte};ms_event(s,&e);}
static uint64_t energy(struct ms_engine *s,unsigned blocks)
{
    int16_t pcm[MS_BLOCK*2];uint64_t sum=0;
    for(unsigned b=0;b<blocks;b++) {
        unsigned n=ms_render(s,pcm,MS_BLOCK);
        for(unsigned i=0;i<n*2;i++)sum+=(uint64_t)(pcm[i]<0 ? -pcm[i] : pcm[i]);
    }
    return sum;
}
static uint64_t side(struct ms_engine *s,unsigned c)
{
    int16_t pcm[MS_BLOCK*2];uint64_t sum=0;unsigned n=ms_render(s,pcm,MS_BLOCK);
    for(unsigned i=0;i<n;i++)sum+=(uint64_t)(pcm[2*i+c]<0 ? -pcm[2*i+c] : pcm[2*i+c]);
    return sum;
}
static int expected(const char *corpus,const char *stem)
{
    char path[600];snprintf(path,sizeof(path),"%s/%s.expect",corpus,stem);
    FILE *f=fopen(path,"r");assert(f);char text[16]={0};assert(fgets(text,sizeof(text),f));fclose(f);
    return !strcmp(text,"0") ? 0 : !strcmp(text,"EFBIG") ? -EFBIG : -EINVAL;
}
static void corpus_checks(const char *corpus,unsigned *accepted,unsigned *rejected)
{
    DIR *d=opendir(corpus);assert(d);struct dirent *e;
    while((e=readdir(d))) {
        size_t n=strlen(e->d_name);if(n<5 || strcmp(e->d_name+n-4,".sf2"))continue;
        char stem[256],path[600];snprintf(stem,sizeof(stem),"%.*s",(int)(n-4),e->d_name);
        snprintf(path,sizeof(path),"%s/%s",corpus,e->d_name);
        int want=expected(corpus,stem);struct sf_info probe={0},memory={0};void *data=NULL;
        int p=sf_probe(path,UINT64_MAX,&probe),r=sf_read(path,UINT64_MAX,&data,&memory);
        if(p!=want || r!=want){fprintf(stderr,"FAIL %s: probe=%d read=%d want=%d\n",stem,p,r,want);exit(1);}
        if(!want) {
            unsigned regions=!strcmp(stem,"ok-repeated-samples") ? 387 : 129;
            assert(!memcmp(&probe,&memory,sizeof(probe)) && probe.presets==129 && probe.regions==regions);
            assert(probe.need==probe.bytes+(uint64_t)regions*SF_REGION_BYTES+129ull*SF_PRESET_BYTES+SF_HEADROOM);
            /* Every accepted bank also loads into the renderer. */
            struct ms_engine *s=ms_create();assert(s && !ms_load(s,data,memory.bytes,UINT64_MAX));
            message(s,0,0x90,60,100);assert(energy(s,2));ms_destroy(s);
            (*accepted)++;
        }else (*rejected)++;
        free(data);
    }
    closedir(d);
}
static void make_dir(const char *path) {assert(!mkdir(path,0700) || errno==EEXIST);}
int main(int argc,char **argv)
{
    assert(argc==3);const char *corpus=argv[1],*scratch=argv[2];
    unsigned accepted=0,rejected=0;corpus_checks(corpus,&accepted,&rejected);
    assert(accepted>=5 && rejected>=20);
    char good[600];snprintf(good,sizeof(good),"%s/ok-base.sf2",corpus);
    void *bank=NULL;struct sf_info info;
    assert(!sf_read(good,UINT64_MAX,&bank,&info) && info.presets==129 && !strcmp(info.name,"Host MIDI font"));
    /* Truncation at every length, oversize and memory admission. */
    for(unsigned n=0;n<info.bytes;n++)assert(sf_validate(bank,n,UINT64_MAX,&info)<0);
    assert(sf_validate(bank,SF_MAX_BYTES+1ull,UINT64_MAX,&info)==-EFBIG);
    assert(sf_validate(bank,info.bytes,0,&info)==-ENOMEM && sf_probe(good,info.need-1,&info)==-ENOMEM);
    assert(!sf_probe(good,info.need,&info));
    /* Random corruption never crashes the validator; accepted mutations still load. */
    uint8_t *copy=malloc(info.bytes);assert(copy);unsigned seed=12345,loads=0;
    for(unsigned round=0;round<3000;round++) {
        memcpy(copy,bank,info.bytes);
        for(unsigned k=0;k<1+round%4;k++){seed=seed*1103515245u+12345u;copy[(seed>>8)%info.bytes]^=(uint8_t)(1u<<((seed>>4)&7));}
        struct sf_info m;if(sf_validate(copy,info.bytes,UINT64_MAX,&m))continue;
        struct ms_engine *s=ms_create();assert(s);
        if(!ms_load(s,copy,info.bytes,UINT64_MAX)){loads++;message(s,0,0x90,(round*7)%128,100);(void)energy(s,1);}
        ms_destroy(s);
    }
    free(copy);assert(loads>100);
    /* Store: per-user install, administrator-only system install/remove,
     * the compatibility folder as a read-only location, default persistence. */
    char system[600],user[600],legacy[600],settings[700],installed[700];
    snprintf(system,sizeof(system),"%s/system",scratch);snprintf(user,sizeof(user),"%s/user",scratch);
    snprintf(legacy,sizeof(legacy),"%s/legacy",scratch);snprintf(settings,sizeof(settings),"%s/profile/midi.cfg",scratch);
    make_dir(user);make_dir(legacy);
    struct sf_store store={system,user,legacy,settings,0};
    struct sf_options o;assert(!sf_options_load(&store,&o) && o.gain==SF_DEFAULT_GAIN && o.reverb==1 && !o.chorus && !o.path[0]);
    char bad[600];snprintf(bad,sizeof(bad),"%s/bad-zero-rate.sf2",corpus);
    assert(sf_install(&store,bad,0,UINT64_MAX)==-EINVAL);
    assert(sf_install(&store,good,1,UINT64_MAX)==-EACCES);
    assert(sf_install(&store,good,0,info.need-1)==-ENOMEM);
    assert(!sf_install(&store,good,0,UINT64_MAX));
    assert(sf_install(&store,good,0,UINT64_MAX)==-EEXIST);
    snprintf(installed,sizeof(installed),"%s/ok-base.sf2.part",user);assert(access(installed,F_OK));
    struct sf_entry entries[8];assert(sf_catalog(&store,entries,8)==1 && entries[0].location==SF_USER);
    assert(!strcmp(entries[0].info.name,"Host MIDI font") && entries[0].info.presets==129 && entries[0].info.bytes==info.bytes);
    snprintf(installed,sizeof(installed),"%s",entries[0].path);
    struct sf_options chosen={.gain=35,.reverb=0,.chorus=1},readback;
    snprintf(chosen.path,sizeof(chosen.path),"%s",installed);
    assert(!sf_options_save(&store,&chosen) && !sf_options_load(&store,&readback) && !memcmp(&chosen,&readback,sizeof(chosen)));
    assert(sf_remove(&store,good)==-EACCES);
    assert(!sf_remove(&store,installed) && access(installed,F_OK));
    assert(!sf_options_load(&store,&readback) && !readback.path[0] && readback.gain==35 && readback.chorus==1);
    store.admin=1;assert(!sf_install(&store,good,1,UINT64_MAX));
    assert(sf_catalog(&store,entries,8)==1 && entries[0].location==SF_SYSTEM);
    /* A same-named copy in the compatibility folder is not listed twice;
     * another one is listed (INAM-less: by file name) and cannot be removed. */
    char legacy_copy[700],noname[700],noname_src[600];
    snprintf(legacy_copy,sizeof(legacy_copy),"%s/OK-BASE.SF2",legacy);
    snprintf(noname_src,sizeof(noname_src),"%s/ok-noname.sf2",corpus);snprintf(noname,sizeof(noname),"%s/Old Bank.sf2",legacy);
    assert(!link(good,legacy_copy) && !link(noname_src,noname));
    int listed=sf_catalog(&store,entries,8);assert(listed==2 && entries[1].location==SF_LEGACY && !strcmp(entries[1].info.name,"Old Bank"));
    assert(sf_remove(&store,entries[1].path)==-EACCES);
    store.admin=0;assert(sf_remove(&store,entries[0].path)==-EACCES);store.admin=1;assert(!sf_remove(&store,entries[0].path));
    /* Optional full bank never overrides the reduced default, at any RAM. */
    char path[300],gm[700],reduced[700];
    snprintf(gm,sizeof(gm),"%s/FluidR3_GM.sf2",system);snprintf(reduced,sizeof(reduced),"%s/FluidR3_Ciuki.sf2",legacy);
    assert(!sf_default_bank(&store,1ull<<30,1ull<<30,path,sizeof(path)) && !path[0]);
    assert(!link(good,gm) && !link(good,reduced));
    assert(!strcmp(sf_default_bank(&store,512ull<<20,300ull<<20,path,sizeof(path)),reduced));
    assert(!strcmp(sf_default_bank(&store,256ull<<20,200ull<<20,path,sizeof(path)),reduced));
    assert(!strcmp(sf_default_bank(&store,512ull<<20,100ull<<20,path,sizeof(path)),reduced));
    /* The bundled bank is a protected system file: listed, never removed. */
    listed=sf_catalog(&store,entries,8);int builtin=0;
    for(int i=0;i<listed;i++)if(!strcmp(entries[i].path,gm)){builtin=1;assert(entries[i].builtin && entries[i].location==SF_SYSTEM);}
    assert(builtin && sf_builtin(&store,gm) && !sf_builtin(&store,reduced) && sf_remove(&store,gm)==-EPERM && !access(gm,F_OK));
    unlink(reduced);
    assert(!sf_default_bank(&store,1ull<<30,1ull<<30,path,sizeof(path)) && !path[0]);
    unlink(gm);unlink(legacy_copy);unlink(noname);
    /* A corrupt settings file is rejected, never half-applied. */
    char backup[620];snprintf(backup,sizeof(backup),"%s.bak",settings);assert(!unlink(backup));
    FILE *f=fopen(settings,"w");assert(f);fputs("CiukiSoundFont1\n/x.sf2\n101 0 0\n",f);fclose(f);
    assert(sf_options_load(&store,&readback)==-EINVAL);
    chosen.gain=101;assert(sf_options_save(&store,&chosen)==-EINVAL);
    chosen.gain=50;strcpy(chosen.path,"/a\nb.sf2");assert(sf_options_save(&store,&chosen)==-EINVAL);
    /* Renderer: two sources keep their own running status and channels. */
    struct ms_engine *s=ms_create();assert(s && !ms_load(s,bank,info.bytes,UINT64_MAX));
    struct sf_options effects={.gain=100};ms_options(s,&effects);
    int16_t pcm[MS_BLOCK*2];assert(!ms_render(s,pcm,MS_BLOCK)); /* silent: no stream needed */
    assert(ms_render(s,pcm,MS_BLOCK+1)==0);
    /* A higher source grows intervening TSF channels, without initializing
     * their cached source gain or GM drum preset. Exercise descending order. */
    event(s,0,CIUKI_SYNTH_GAIN);message(s,63,0x90,60,100);
    assert(energy(s,1));event(s,63,CIUKI_SYNTH_CLOSE);
    message(s,0,0x90,60,100);assert(!energy(s,1));event(s,0,CIUKI_SYNTH_CLOSE);
    /* Explicit drum selection is the reference for the implicit first note
     * on an intervening source's channel 10. Compare an entire PCM block. */
    assert(!ms_load(s,bank,info.bytes,UINT64_MAX));ms_options(s,&effects);
    message(s,63,0x90,60,100);event(s,63,CIUKI_SYNTH_CLOSE);
    struct ms_engine *reference=ms_create();assert(reference && !ms_load(reference,bank,info.bytes,UINT64_MAX));
    ms_options(reference,&effects);
    message(reference,0,0xc9,0,0);message(reference,0,0x99,60,100);
    message(s,0,0x99,60,100);
    int16_t expected_pcm[MS_BLOCK*2];
    assert(ms_render(reference,expected_pcm,MS_BLOCK)==MS_BLOCK && ms_render(s,pcm,MS_BLOCK)==MS_BLOCK);
    assert(!memcmp(pcm,expected_pcm,sizeof(pcm)));ms_destroy(reference);
    assert(!ms_load(s,bank,info.bytes,UINT64_MAX));ms_options(s,&effects);
    message(s,0,0x90,60,100);unsigned running[]={64,100}; /* source 1's data bytes never inherit source 0's status */
    bytes(s,1,running,2);struct ms_cost cost;assert(energy(s,1));ms_cost(s,&cost);assert(cost.voices==1);
    message(s,1,0x90,67,100);assert(energy(s,1));ms_cost(s,&cost);assert(cost.voices==2);
    bytes(s,0,running,2); /* source 0's running status: a third note */
    assert(energy(s,1));ms_cost(s,&cost);assert(cost.voices==3);
    event(s,0,CIUKI_SYNTH_CLOSE);assert(energy(s,1));ms_cost(s,&cost);assert(cost.voices==1);
    event(s,1,CIUKI_SYNTH_RESET);assert(!energy(s,1)); /* no voice and no effect tail: no stream */
    /* Stream/VM volume: GAIN 0 silences only that source; balance pans. */
    event(s,2,CIUKI_SYNTH_GAIN|0);message(s,2,0x90,60,127);
    for(unsigned i=0;i<4;i++)(void)ms_render(s,pcm,MS_BLOCK);
    assert(!energy(s,1));
    event(s,2,CIUKI_SYNTH_GAIN|(100u<<8)|0);assert(side(s,0) && !side(s,1));
    event(s,2,CIUKI_SYNTH_GAIN|(0u<<8)|100);assert(!side(s,0) && side(s,1));
    event(s,2,CIUKI_SYNTH_GAIN|(100u<<8)|100);
    event(s,2,CIUKI_SYNTH_GAIN|(101u<<8)|100); /* out of range: ignored */
    assert(side(s,0) && side(s,1));
    /* GM Master Volume 0 then GM System On: silence, then a reset source. */
    unsigned master[]={0xf0,0x7f,0x7f,0x04,0x01,0,0,0xf7};bytes(s,2,master,8);assert(!energy(s,1));
    unsigned gm_on[]={0xf0,0x7e,0x7f,0x09,0x01,0xf7};bytes(s,2,gm_on,6);ms_cost(s,&cost);
    message(s,2,0x90,62,100);assert(energy(s,1));
    unsigned gs[]={0xf0,0x41,0x10,0x42,0x12,0x40,0x00,0x7f,0x00,0x41,0xf7};bytes(s,2,gs,11);
    assert(!energy(s,1)); /* GS reset killed source 2's note */
    unsigned rt_in_sysex[]={0xf0,0x7e,0x7f,0xf8,0x09,0x01,0xf7};bytes(s,2,rt_in_sysex,7); /* real time inside SysEx */
    /* Reload: an invalid bank keeps the old one; a new load resets every source. */
    assert(ms_load(s,bank,11,UINT64_MAX)==-EINVAL);message(s,3,0x90,60,100);assert(energy(s,1));
    assert(!ms_load(s,bank,info.bytes,UINT64_MAX) && !ms_render(s,pcm,MS_BLOCK));
    /* Polyphony: never above the cap, the oldest voice is stolen. */
    for(unsigned i=0;i<128;i++)message(s,i%4,0x90,i,100);
    assert(energy(s,1));ms_cost(s,&cost);
    assert(cost.voices<=MS_VOICES && cost.steals>=96 && cost.cap==MS_VOICES && cost.voice_frames<=cost.frames*MS_VOICES);
    /* CPU guard: an overrun sheds half the voices and lowers the cap; cheap
     * blocks restore it one voice at a time. */
    ms_account(s,100000000,MS_BLOCK);ms_cost(s,&cost);
    assert(cost.overruns==1 && cost.render_ns>=100000000 && cost.cap==MS_VOICES*3/4);
    assert(energy(s,1));ms_cost(s,&cost);assert(cost.voices<=MS_VOICES/2);
    for(unsigned i=0;i<10;i++)ms_account(s,100000000,MS_BLOCK);
    ms_cost(s,&cost);assert(cost.cap==MS_MIN_VOICES);
    for(unsigned i=0;i<64;i++)message(s,0,0x90,i,100);
    assert(energy(s,1));ms_cost(s,&cost);assert(cost.voices<=MS_MIN_VOICES+1);
    for(unsigned i=0;i<200;i++)ms_account(s,1000,MS_BLOCK);
    ms_cost(s,&cost);assert(cost.cap==MS_MIN_VOICES+1);
    /* Options: gain 0 is silent; reverb keeps a tail after the last voice. */
    for(unsigned i=0;i<128;i++)message(s,0,0x80,i,0);
    for(unsigned i=0;i<400 && ms_render(s,pcm,MS_BLOCK);i++){}
    struct sf_options wet={.gain=100,.reverb=1,.chorus=1};ms_options(s,&wet);
    message(s,0,0xc0,0,0);message(s,0,0x90,72,127);for(unsigned i=0;i<4;i++)(void)ms_render(s,pcm,MS_BLOCK);
    message(s,0,0x80,72,0);
    unsigned tail=0;while(ms_render(s,pcm,MS_BLOCK) && tail<1000)tail++;
    assert(tail*MS_BLOCK>=MS_RATE && tail<1000); /* ~2 s of decay, then silence */
    struct sf_options muted={.gain=0};ms_options(s,&muted);message(s,0,0x90,72,127);
    assert(ms_render(s,pcm,MS_BLOCK)==MS_BLOCK && !energy(s,0));
    for(unsigned i=0;i<MS_BLOCK*2;i++)assert(!pcm[i]);
    ms_destroy(s);free(bank);
    printf("PASS fx-midisf SF2: %u accepted/%u rejected corpus banks (probe == memory), truncation, 3000 mutations; "
           "user/admin/compatibility catalogue, install/remove/default persistence, reduced default on every RAM profile; "
           "renderer sources/volume/GM-GS resets/master volume/reload; %u-voice cap, stealing, CPU guard, effects tail\n",
           accepted,rejected,MS_VOICES);
    return 0;
}
