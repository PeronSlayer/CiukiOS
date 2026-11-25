/* Real SF3/SF2 metadata, PCM tolerance, admission, ownership and selection. */
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <errno.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#undef _SC_PAGESIZE
#undef _SC_OPEN_MAX
#undef _SC_ARG_MAX
#undef _SC_THREAD_KEYS_MAX
#undef _SC_THREAD_STACK_MIN
#include "../../../apps/desktop/midi_synth.c"
static unsigned word(const uint8_t *p){return p[0]+256u*p[1];}
static unsigned dword(const uint8_t *p){return word(p)+65536u*word(p+2);}
static const uint8_t *table(const uint8_t *p,unsigned size,const char *id,unsigned *bytes)
{
    for(unsigned a=12;a+12<=size;) {
        unsigned end=a+8+dword(p+a+4);assert(end<=size);
        for(unsigned b=a+12;b+8<=end;) {
            unsigned n=dword(p+b+4);assert(n<=end-b-8);
            if(!memcmp(p+b,id,4)){*bytes=n;return p+b+8;}
            b+=8+n+(n&1);
        }
        a=end;
    }
    assert(0);return NULL;
}
static uint8_t *read_bank(const char *path,unsigned *size)
{
    FILE *f=fopen(path,"rb");assert(f && !fseek(f,0,SEEK_END));long n=ftell(f);assert(n>0 && !fseek(f,0,SEEK_SET));
    uint8_t *p=malloc((size_t)n);assert(p && fread(p,1,(size_t)n,f)==(size_t)n && !fclose(f));*size=(unsigned)n;return p;
}
static int audit_decode(const uint8_t *data,unsigned bytes,unsigned rate,int16_t *pcm,unsigned frames)
{
    static unsigned index;
    int e=sf3_decode(data,bytes,rate,pcm,frames);
    if(e) {
        fprintf(stderr,"sample %u: decode=%d, bytes=%u rate=%u frames=%u\n",index,e,bytes,rate,frames);
    }
    index++;return e;
}
int main(int argc,char **argv)
{
    assert(argc==5);unsigned old_size,size,reduced_size;
    uint8_t *old=read_bank(argv[1],&old_size),*data=read_bank(argv[2],&size);
    uint8_t *reduced_data=read_bank(argv[3],&reduced_size);
    struct sf_info info,probe;
    assert(!sf_validate(data,size,UINT64_MAX,&info) && !sf_probe(argv[2],UINT64_MAX,&probe));
    assert(!memcmp(&info,&probe,sizeof(info)) && info.need>size+SF_HEADROOM);
    assert(sf_validate(data,size,info.need-1,&probe)==-ENOMEM);
    assert(!sf_validate(data,size,info.need,&probe));
    unsigned bytes;void *expanded=NULL;
    assert(!sf_expand(data,size,&expanded,&bytes,audit_decode) && expanded);
    assert(!sf_validate(expanded,bytes,UINT64_MAX,&probe));
    unsigned headers,old_headers,pcm_bytes,old_pcm_bytes;
    const uint8_t *sh=table(expanded,bytes,"shdr",&headers),*original=table(old,old_size,"shdr",&old_headers);
    const int16_t *pcm=(const int16_t *)(const void *)table(expanded,bytes,"smpl",&pcm_bytes);
    const int16_t *orig=(const int16_t *)(const void *)table(old,old_size,"smpl",&old_pcm_bytes);
    assert(headers==old_headers);double error=0,signal=0,worst=0;unsigned long long frames=0;
    for(unsigned i=0;i+46<headers;i+=46) {
        unsigned start=dword(sh+i+20),end=dword(sh+i+24),os=dword(original+i+20),oe=dword(original+i+24);
        assert(end-start==oe-os && end<=pcm_bytes/2 && oe<=old_pcm_bytes/2);
        assert(dword(sh+i+28)-start==dword(original+i+28)-os);
        assert(dword(sh+i+32)-start==dword(original+i+32)-os);
        assert(!memcmp(sh+i,original+i,20) && !memcmp(sh+i+36,original+i+36,10)); /* rate, pitch, correction, links/type */
        double se=0,ss=0;
        for(unsigned k=0;k<end-start;k++) {
            double a=orig[os+k],delta=pcm[start+k]-a;se+=delta*delta;ss+=a*a;
        }
        double rms=sqrt(se/(end-start));if(rms>worst)worst=rms;
        /* Vorbis is lossy: conservative per-sample bounds, plus whole-bank SNR.
         * Quiet/noisy samples need an absolute floor rather than relative-only. */
        assert(rms<2048 && se<ss*0.25+(end-start)*64.0*64.0);
        error+=se;signal+=ss;frames+=end-start;
    }
    double snr=10*log10(signal/error);assert(snr>20);
    for(unsigned i=0;i<8;i++) {
        static const char *ids[]={"phdr","pbag","pmod","pgen","inst","ibag","imod","igen"};
        unsigned a,b;const uint8_t *x=table(expanded,bytes,ids[i],&a),*y=table(old,old_size,ids[i],&b);
        assert(a==b && !memcmp(x,y,a));
    }
    struct ms_engine *engine=ms_create();assert(engine && !ms_load(engine,data,size,UINT64_MAX));
    struct ciuki_synth_event events[]={{0,0x90},{0,60},{0,100}};
    for(unsigned i=0;i<3;i++)ms_event(engine,&events[i]);
    int16_t rendered[MS_BLOCK*2];assert(ms_render(engine,rendered,MS_BLOCK)==MS_BLOCK);
    /* A failed replacement must preserve the active bank; successful SF2/SF3
     * switches release only owned expanded data, never the borrowed SF2. */
    assert(ms_load(engine,data,size,info.need-1)==-ENOMEM && engine->font);
    assert(!ms_load(engine,old,old_size,UINT64_MAX) && !engine->expanded_bank);
    assert(!ms_load(engine,reduced_data,reduced_size,UINT64_MAX) && !engine->expanded_bank);
    assert(!ms_load(engine,data,size,UINT64_MAX) && engine->expanded_bank);
    ms_destroy(engine);
    /* Real compressed bank participates in catalogue, default persistence and
     * built-in protection alongside the reduced bank, without changing auto. */
    char full[600],reduced[600],settings[600],chosen[300];
    snprintf(full,sizeof(full),"%s/FluidR3_GM.sf3",argv[4]);
    snprintf(reduced,sizeof(reduced),"%s/FluidR3_Ciuki.sf2",argv[4]);
    snprintf(settings,sizeof(settings),"%s/midi.cfg",argv[4]);
    assert(!link(argv[2],full) && !link(argv[3],reduced));
    struct sf_store store={.system_dir=argv[4],.settings=settings,.admin=1};struct sf_entry entries[4];
    assert(sf_catalog(&store,entries,4)==2 && sf_builtin(&store,full));
    int named=0;
    for(unsigned i=0;i<2;i++)if(!strcmp(entries[i].path,full))named=!strcmp(entries[i].info.name,"FluidR3_GM.sf3");
    assert(named);
    assert(!strcmp(sf_default_bank(&store,512ull<<20,UINT64_MAX,chosen,sizeof(chosen)),reduced));
    struct sf_options options;sf_options_default(&options);snprintf(options.path,sizeof(options.path),"%s",full);
    assert(!sf_options_save(&store,&options));sf_options_default(&options);
    assert(!sf_options_load(&store,&options) && !strcmp(options.path,full));
    assert(sf_remove(&store,full)==-EPERM);
    unlink(full);unlink(reduced);unlink(settings);
    printf("PASS SF3: %u samples, %llu frames; SNR %.3f dB, worst sample RMS %.3f; loops/pitch/hydra, admission, render, SF2/SF3 reload, catalogue/selection\n",headers/46-1,frames,snr,worst);
    free(expanded);free(data);free(old);free(reduced_data);return 0;
}
