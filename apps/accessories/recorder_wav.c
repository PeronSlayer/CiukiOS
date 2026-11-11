/* RIFF bounds and streaming adapter for the existing ACM PCM converter.
 * SPDX-License-Identifier: MIT */
#include "recorder_wav.h"
#include "../../sdk/win32/codecs/codec.h"
#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

/* Internal codec API, also used by acm.c. The implementation is linked as
 * its own translation unit, with its original LGPL notice. */
uint32_t cc_pcm_convert(const struct cc_wave *, const struct cc_wave *,
                        uint64_t *, const uint8_t *, uint32_t, uint8_t *,
                        uint32_t, uint32_t *, uint32_t *);
static unsigned u16(const uint8_t *p)
{ return p[0] | (unsigned)p[1]<<8; }
static uint32_t u32(const uint8_t *p)
{ return u16(p) | (uint32_t)u16(p+2)<<16; }
static void put32(uint8_t *p, uint32_t n)
{ for (unsigned i=0;i<4;i++) p[i]=(uint8_t)(n>>(8*i)); }
static int valid(const struct rec_wav_format *f)
{ return f->rate>=8000 && f->rate<=REC_RATE &&
    (f->channels==1 || f->channels==2) && (f->bits==8 || f->bits==16); }
static struct cc_wave wave(const struct rec_wav_format *f)
{
    unsigned align=f->channels*f->bits/8;
    return (struct cc_wave){.tag=1,.channels=f->channels,.rate=f->rate,
        .average=f->rate*align,.align=align,.bits=f->bits};
}
static const struct cc_wave editing={.tag=1,.channels=2,.rate=REC_RATE,
    .average=REC_RATE*4,.align=4,.bits=16};

static int write_compressed(FILE *file,const int16_t *pcm,unsigned frames,
                      const struct rec_wav_format *format,unsigned *file_frames)
{
    int gsm=format->tag==49,ms=format->tag==2;
    if (format->rate<8000 || format->rate>REC_RATE ||
        (format->channels!=1 && format->channels!=2) ||
        (gsm ? format->channels!=1 || format->bits : format->bits!=4)) return -EINVAL;
    unsigned ch=format->channels,per=gsm ? 320 : ms ? 500 : 505;
    unsigned count=(unsigned)((uint64_t)frames*format->rate/REC_RATE);
    unsigned align=gsm ? 65 : 256*ch,bytes=(count/per+(count%per!=0))*align;
    unsigned fmt=gsm || !ms ? 20 : 50,head=40+fmt;
    uint8_t h[90]={0};
    memcpy(h,"RIFF",4); put32(h+4,head-8+bytes+(bytes&1)); memcpy(h+8,"WAVEfmt ",8); put32(h+16,fmt);
    h[20]=(uint8_t)format->tag;h[22]=(uint8_t)ch; put32(h+24,format->rate);put32(h+28,format->rate*align/per);
    h[32]=(uint8_t)align;h[33]=(uint8_t)(align>>8);h[34]=(uint8_t)format->bits;h[36]=(uint8_t)(fmt-18);
    h[38]=(uint8_t)per;h[39]=(uint8_t)(per>>8);
    if(ms) {
      static const int16_t coef[7][2]={{256,0},{512,-256},{0,0},{192,64},{240,0},{460,-208},{392,-232}};
      h[40]=7;
      for(unsigned i=0;i<7;i++)for(unsigned j=0;j<2;j++) {
        uint16_t v=(uint16_t)coef[i][j];h[42+4*i+2*j]=(uint8_t)v;h[43+4*i+2*j]=(uint8_t)(v>>8);
      }
    }
    memcpy(h+20+fmt,"fact",4);put32(h+24+fmt,4);put32(h+28+fmt,count);
    memcpy(h+32+fmt,"data",4);put32(h+36+fmt,bytes);
    if(fwrite(h,1,head,file)!=head)return -EIO;
    struct cc_wave target_pcm={.tag=1,.channels=ch,.rate=format->rate,
        .average=format->rate*ch*2,.align=ch*2,.bits=16};
    uint64_t phase=0;unsigned input=0,done=0;uint32_t state[256];cc_gsm_reset(state);
    uint8_t raw[505*4],encoded[512];
    while(done<count) {
        unsigned take=count-done;if(take>per)take=per;uint32_t used=0,written=0;
        if(cc_pcm_convert(&editing,&target_pcm,&phase,(const uint8_t *)(pcm+input*2),
                (frames-input)*4,raw,take*ch*2,&used,&written) || written!=take*ch*2)return -EIO;
        input+=used/4;
        int error=gsm ? cc_gsm_convert(state,&target_pcm,raw,written,encoded,sizeof(encoded),&used,&written,0x20) :
            cc_ima_encode(&target_pcm,(const struct cc_wave *)(h+20),raw,written,encoded,sizeof(encoded),&used,&written,0x20);
        if(error || used!=take*ch*2 || written!=align)return -EIO;
        if(fwrite(encoded,1,written,file)!=written)return -EIO;
        done+=take;
    }
    if((bytes&1) && fputc(0,file)==EOF)return -EIO;
    *file_frames=count;return 0;
}

/* fx-bc-ax9: CCITT A-law (6) and u-law (7) through the msg711 conversion,
 * written with fmt (cbSize 0), fact and data chunks as Sound Recorder does
 * for every non-PCM format. */
static int write_g711(FILE *file,const int16_t *pcm,unsigned frames,
                      const struct rec_wav_format *format,unsigned *file_frames)
{
    if (format->rate<8000 || format->rate>REC_RATE || (format->channels!=1 && format->channels!=2) ||
        format->bits!=8) return -EINVAL;
    unsigned ch=format->channels,count=(unsigned)((uint64_t)frames*format->rate/REC_RATE),bytes=count*ch;
    uint8_t h[58]={0};
    memcpy(h,"RIFF",4); put32(h+4,50+bytes+(bytes&1)); memcpy(h+8,"WAVEfmt ",8); put32(h+16,18);
    h[20]=(uint8_t)format->tag; h[22]=(uint8_t)ch; put32(h+24,format->rate); put32(h+28,format->rate*ch);
    h[32]=(uint8_t)ch; h[34]=8;
    memcpy(h+38,"fact",4); put32(h+42,4); put32(h+46,count); memcpy(h+50,"data",4); put32(h+54,bytes);
    if (fwrite(h,1,sizeof(h),file)!=sizeof(h)) return -EIO;
    struct cc_wave linear={.tag=1,.channels=ch,.rate=format->rate,.average=format->rate*ch*2,.align=ch*2,.bits=16},
        law={.tag=format->tag,.channels=ch,.rate=format->rate,.average=format->rate*ch,.align=ch,.bits=8};
    uint64_t phase=0; unsigned input=0,done=0;
    uint8_t raw[2048],encoded[1024];
    while (done<count) {
        unsigned take=count-done; if (take>sizeof(raw)/(ch*2)) take=sizeof(raw)/(ch*2);
        uint32_t used=0,written=0;
        if (cc_pcm_convert(&editing,&linear,&phase,(const uint8_t *)(pcm+input*2),(frames-input)*4,
                raw,take*ch*2,&used,&written) || written!=take*ch*2) return -EIO;
        input+=used/4;
        if (cc_g711_convert(&linear,&law,raw,written,encoded,sizeof(encoded),&used,&written,0x20) ||
            used!=take*ch*2 || written!=take*ch || fwrite(encoded,1,written,file)!=written) return -EIO;
        done+=take;
    }
    if ((bytes&1) && fputc(0,file)==EOF) return -EIO;
    *file_frames=count; return 0;
}

static unsigned block_frames(const struct cc_wave *f,unsigned bytes)
{
    if(f->tag==6 || f->tag==7)return 0; /* a partial G.711 frame is invalid, as for PCM */
    if(f->tag==49)return bytes==65 ? 320 : 0;
    unsigned header=(f->tag==17 ? 4 : 7)*f->channels;
    if (bytes<header) return 0;
    unsigned n=bytes-header;
    if (f->tag==2) return 2+n*2/f->channels;
    if (f->channels==1) return 1+n*2;
    return 1+n/8*8+(n%8>4 ? (n%8-4)*2 : 0);
}
static int read_adpcm(FILE *file,const struct cc_wave *src,uint32_t bytes,
                       unsigned count,int16_t *pcm,unsigned total)
{
    unsigned samples=0;
    if (cc_wave_validate(src,&samples)) return -EINVAL;
    /* One-frame G.711 blocks are read 1024 at a time; other blocks singly. */
    unsigned per_read=src->tag==6 || src->tag==7 ? 1024 : 1;
    uint8_t *raw=malloc(src->align*per_read), *decoded=malloc(samples*per_read*src->channels*2);
    if (!raw || !decoded) { free(raw); free(decoded); return -ENOMEM; }
    struct cc_wave source_pcm={.tag=1,.channels=src->channels,.rate=src->rate,
        .average=src->rate*src->channels*2,.align=src->channels*2,.bits=16};
    uint64_t phase=0; unsigned done=0,out=0; int error=0;
    uint32_t state[256];cc_gsm_reset(state);
    while (!error && bytes) {
        unsigned n=bytes<src->align*per_read ? bytes : src->align*per_read;
        uint32_t used=0,written=0;
        if (fread(raw,1,n,file)!=n) { error=-EIO; break; }
        int e=src->tag==49 ? cc_gsm_convert(state,src,raw,n,decoded,samples*src->channels*2,&used,&written,0x20) :
            cc_audio(src,raw,n,decoded,samples*per_read*src->channels*2,&used,&written,0x20);
        if (e || used!=n) {
            error=-EINVAL; break;
        }
        unsigned frames=written/source_pcm.align;
        if (frames>count-done) frames=count-done; /* fact trims final-block padding */
        if (cc_pcm_convert(&source_pcm,&editing,&phase,decoded,frames*source_pcm.align,
                (uint8_t *)pcm+out,total*4-out,&used,&written) || used!=frames*source_pcm.align) {
            error=-EIO; break;
        }
        done+=frames; out+=written; bytes-=n;
    }
    if (!error && (done!=count || out!=total*4)) error=-EINVAL;
    free(raw); free(decoded); return error;
}

int rec_wav_read(FILE *file, int16_t **pcm, unsigned *frames,
                 struct rec_wav_format *format, unsigned *file_frames)
{
    uint8_t h[16];
    if (fread(h,1,12,file)!=12 || memcmp(h,"RIFF",4) || memcmp(h+8,"WAVE",4)) return -EINVAL;
    uint64_t end=(uint64_t)u32(h+4)+8, pos=12, data=0;
    uint32_t bytes=0,fact=0; int have_fmt=0,have_data=0,have_fact=0;
    /* Microsoft ADPCM admits up to 256 coefficient pairs. Keep the whole
     * validated fmt extension: the decoder must never see a truncated one. */
    uint8_t encoded_format[1046]={0};
    struct rec_wav_format fmt={0};
    if (end<12) return -EINVAL;
    if (end>LONG_MAX) return -EFBIG;
    if (fseek(file,0,SEEK_END)) return -EIO;
    long length=ftell(file);
    if (length<0) return -EIO;
    if ((uint64_t)length<end) return -EINVAL;
    while (pos<end) {
        if (end-pos<8) return -EINVAL;
        if (fseek(file,(long)pos,SEEK_SET) || fread(h,1,8,file)!=8) return -EIO;
        uint32_t size=u32(h+4); pos+=8;
        uint64_t padded=(uint64_t)size+(size&1u);
        if (padded>end-pos) return -EINVAL;
        if (!memcmp(h,"fmt ",4)) {
            if (have_fmt || size<16) return -EINVAL;
            unsigned take=size<sizeof(encoded_format) ? size : sizeof(encoded_format);
            if (fread(encoded_format,1,take,file)!=take) return -EIO;
            const uint8_t *p=encoded_format;
            fmt=(struct rec_wav_format){u32(p+4),u16(p+2),u16(p+14),u16(p)};
            if (fmt.rate<8000 || fmt.rate>REC_RATE || (fmt.channels!=1 && fmt.channels!=2)) return -EINVAL;
            if (fmt.tag==1) {
                unsigned align=fmt.channels*fmt.bits/8;
                if (!valid(&fmt) || u16(p+12)!=align || u32(p+8)!=fmt.rate*align) return -EINVAL;
            } else {
                uint32_t samples;
                if (size<18 || size>sizeof(encoded_format) || 18u+u16(p+16)>size ||
                    cc_wave_validate((const struct cc_wave *)p,&samples)) return -EINVAL;
            }
            have_fmt=1;
        } else if (!memcmp(h,"fact",4)) {
            if (have_fact || size<4 || fread(h,1,4,file)!=4) return -EINVAL;
            fact=u32(h); have_fact=1;
        } else if (!memcmp(h,"data",4)) {
            if (have_data) return -EINVAL;
            data=pos; bytes=size; have_data=1;
        }
        pos+=padded;
    }
    if (!have_fmt || !have_data) return -EINVAL;
    const struct cc_wave *encoded=(const struct cc_wave *)encoded_format;
    /* G.711 frames are fixed-size: many writers omit fact (fx-bc-ax9). */
    if ((fmt.tag==6 || fmt.tag==7) && !have_fact && encoded->align) { fact=bytes/encoded->align; have_fact=1; }
    struct cc_wave src=wave(&fmt);
    unsigned count;
    if (fmt.tag==1) {
        if (bytes%src.align) return -EINVAL;
        count=bytes/src.align;
    } else {
        unsigned per=0,tail=bytes%encoded->align;
        if (!have_fact || cc_wave_validate(encoded,&per) || (tail && !block_frames(encoded,tail))) return -EINVAL;
        uint64_t maximum=(uint64_t)(bytes/encoded->align)*per+(tail ? block_frames(encoded,tail) : 0);
        unsigned last=tail ? block_frames(encoded,tail) : bytes ? per : 0;
        if (fact>maximum || (maximum && fact<=maximum-last)) return -EINVAL;
        count=fact;
    }
    /* Admission uses the source duration, before allocating/converting. */
    if ((uint64_t)count>60ull*fmt.rate) return -EFBIG;
    unsigned total=(unsigned)(((uint64_t)count*REC_RATE+fmt.rate-1)/fmt.rate);
    int16_t *result=total ? malloc(REC_FRAMES*4) : NULL;
    if (total && !result) return -ENOMEM;
    int error=0;
    if (fseek(file,(long)data,SEEK_SET)) error=-EIO;
    if (!error && fmt.tag!=1) {
        error=read_adpcm(file,encoded,bytes,count,result,total);
        if (error) { free(result); return error; }
        *pcm=result; *frames=total; *format=fmt; *file_frames=count;
        return 0;
    }
    uint64_t phase=0; unsigned out=0;
    uint8_t raw[2048]; /* the loops handle partial chunks; keeps the frame under 4 KiB */
    while (!error && bytes) {
        unsigned n=bytes<sizeof(raw) ? bytes : sizeof(raw);
        if (fread(raw,1,n,file)!=n) { error=-EIO; break; }
        uint32_t used=0,written=0;
        if (cc_pcm_convert(&src,&editing,&phase,raw,n,(uint8_t *)result+out,
                total*4-out,&used,&written) || used!=n) error=-EIO;
        out+=written; bytes-=n;
    }
    if (!error && out!=total*4) error=-EIO;
    if (error) { free(result); return error; }
    *pcm=result; *frames=total; *format=fmt; *file_frames=count;
    return 0;
}

int rec_wav_write(FILE *file, const int16_t *pcm, unsigned frames,
                  const struct rec_wav_format *format, unsigned *file_frames)
{
    if (frames>REC_FRAMES || (frames && !pcm)) return -EINVAL;
    if (format->tag==17 || format->tag==2 || format->tag==49) return write_compressed(file,pcm,frames,format,file_frames);
    if (format->tag==6 || format->tag==7) return write_g711(file,pcm,frames,format,file_frames);
    if (!valid(format) || format->tag!=1) return -EINVAL;
    struct cc_wave dst=wave(format);
    unsigned count=(unsigned)((uint64_t)frames*format->rate/REC_RATE);
    unsigned bytes=count*dst.align;
    uint8_t h[44]={0}; memcpy(h,"RIFF",4); put32(h+4,36+bytes+(bytes&1u));
    memcpy(h+8,"WAVEfmt ",8); put32(h+16,16); h[20]=1; h[22]=(uint8_t)dst.channels;
    put32(h+24,dst.rate); put32(h+28,dst.average); h[32]=(uint8_t)dst.align; h[34]=(uint8_t)dst.bits;
    memcpy(h+36,"data",4); put32(h+40,bytes);
    if (fwrite(h,1,sizeof(h),file)!=sizeof(h)) return -EIO;
    uint64_t phase=0; unsigned input=0,left=bytes;
    uint8_t raw[2048]; /* the loops handle partial chunks; keeps the frame under 4 KiB */
    while (left) {
        unsigned n=frames-input; if (n>1024) n=1024;
        uint32_t used=0,written=0;
        unsigned cap=left<sizeof(raw) ? left : sizeof(raw);
        if (!n || cc_pcm_convert(&editing,&dst,&phase,(const uint8_t *)(pcm+input*2),n*4,
                raw,cap,&used,&written) || (!used && !written)) return -EIO;
        if (fwrite(raw,1,written,file)!=written) return -EIO;
        input+=used/4; left-=written;
    }
    if ((bytes&1u) && fputc(0,file)==EOF) return -EIO;
    *file_frames=count;
    return 0;
}

/* Real-time GSM filter. PCM remains the editable document; compressed
 * blocks are retained as they arrive, so Save need not encode a recording. */
struct rec_gsm {
    uint32_t state[256];
    uint64_t phase;
    unsigned rate, frames, fill, bytes, capacity, samples;
    uint32_t hash;
    uint8_t raw[640];
    uint8_t data[];
};
static uint32_t rec_hash(uint32_t h,const void *data,unsigned bytes)
{ const uint8_t *p=data;while(bytes--)h=(h^*p++)*16777619u;return h; }
struct rec_gsm *rec_gsm_begin(unsigned rate)
{
    if(rate<8000 || rate>REC_RATE)return NULL;
    unsigned cap=((60*rate+319)/320)*65;
    struct rec_gsm *g=calloc(1,sizeof(*g)+cap);
    if(g){g->rate=rate;g->capacity=cap;g->hash=2166136261u;cc_gsm_reset(g->state);}
    return g;
}
int rec_gsm_push(struct rec_gsm *g,const int16_t *pcm,unsigned frames)
{
    if(!g || frames>REC_FRAMES-g->frames || (frames && !pcm))return -EINVAL;
    g->hash=rec_hash(g->hash,pcm,frames*4);g->frames+=frames;
    struct cc_wave dst={.tag=1,.channels=1,.bits=16,.rate=g->rate,.align=2};
    while(frames) {
        uint32_t used=0,written=0;
        if(cc_pcm_convert(&editing,&dst,&g->phase,(const uint8_t *)pcm,frames*4,
            g->raw+g->fill,640-g->fill,&used,&written) || (!used && !written))return -EIO;
        pcm+=used/2;frames-=used/4;g->fill+=written;g->samples+=written/2;
        if(g->fill==640) {
            if(g->capacity-g->bytes<65 || cc_gsm_convert(g->state,&dst,g->raw,640,
                g->data+g->bytes,65,&used,&written,0) || used!=640 || written!=65)return -EIO;
            g->bytes+=65;g->fill=0;
        }
    }
    return 0;
}
int rec_gsm_matches(const struct rec_gsm *g,const int16_t *pcm,unsigned frames,const struct rec_wav_format *f)
{
    return g && f->tag==49 && f->channels==1 && f->rate==g->rate && frames==g->frames &&
        g->hash==rec_hash(2166136261u,pcm,frames*4);
}
int rec_gsm_save(FILE *file,const struct rec_gsm *g,unsigned *file_frames)
{
    unsigned count=(unsigned)((uint64_t)g->frames*g->rate/REC_RATE);
    unsigned bytes=(count/320+(count%320!=0))*65,full=g->bytes;
    if(full>bytes)full=bytes;
    uint8_t h[60]={0};
    memcpy(h,"RIFF",4);put32(h+4,52+bytes+(bytes&1));memcpy(h+8,"WAVEfmt ",8);put32(h+16,20);
    h[20]=49;h[22]=1;put32(h+24,g->rate);put32(h+28,g->rate*65/320);h[32]=65;h[36]=2;h[38]=64;h[39]=1;
    memcpy(h+40,"fact",4);put32(h+44,4);put32(h+48,count);memcpy(h+52,"data",4);put32(h+56,bytes);
    if(fwrite(h,1,60,file)!=60 || fwrite(g->data,1,full,file)!=full)return -EIO;
    if(bytes>full) {
        uint32_t state[256],used,written;uint8_t tail[65];memcpy(state,g->state,sizeof(state));
        struct cc_wave pcm={.tag=1};
        if(cc_gsm_convert(state,&pcm,g->raw,g->fill,tail,65,&used,&written,0x20) || written!=65 ||
           fwrite(tail,1,65,file)!=65)return -EIO;
    }
    if((bytes&1) && fputc(0,file)==EOF)return -EIO;
    *file_frames=count;return 0;
}
