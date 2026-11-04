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

int rec_wav_read(FILE *file, int16_t **pcm, unsigned *frames,
                 struct rec_wav_format *format, unsigned *file_frames)
{
    uint8_t h[16];
    if (fread(h,1,12,file)!=12 || memcmp(h,"RIFF",4) || memcmp(h+8,"WAVE",4)) return -EINVAL;
    uint64_t end=(uint64_t)u32(h+4)+8, pos=12, data=0;
    uint32_t bytes=0; int have_fmt=0,have_data=0;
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
            if (have_fmt || size<16 || fread(h,1,16,file)!=16) return -EINVAL;
            fmt=(struct rec_wav_format){u32(h+4),u16(h+2),u16(h+14)};
            if (u16(h)!=1 || !valid(&fmt)) return -EINVAL;
            unsigned align=fmt.channels*fmt.bits/8;
            if (u16(h+12)!=align || u32(h+8)!=fmt.rate*align) return -EINVAL;
            have_fmt=1;
        } else if (!memcmp(h,"data",4)) {
            if (have_data) return -EINVAL;
            data=pos; bytes=size; have_data=1;
        }
        pos+=padded;
    }
    if (!have_fmt || !have_data) return -EINVAL;
    struct cc_wave src=wave(&fmt);
    if (bytes%src.align) return -EINVAL;
    unsigned count=bytes/src.align;
    /* Admission uses the source duration, before allocating/converting. */
    if ((uint64_t)count>60ull*fmt.rate) return -EFBIG;
    unsigned total=(unsigned)(((uint64_t)count*REC_RATE+fmt.rate-1)/fmt.rate);
    int16_t *result=total ? malloc(REC_FRAMES*4) : NULL;
    if (total && !result) return -ENOMEM;
    int error=0;
    if (fseek(file,(long)data,SEEK_SET)) error=-EIO;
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
    if (!valid(format) || frames>REC_FRAMES || (frames && !pcm)) return -EINVAL;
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
