/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Copyright (C) 2001,2002 Eric Pouech (reference tables/predictors).
 * Copyright 2026 CiukiOS contributors (bounded implementation).
 * See third_party/wine/COPYING.LIB and SOURCE-OFFER.txt.
 * Bounded WAVE ADPCM decoding; IMA revision 3 and Microsoft RIFF update.
 * Tables and predictor arithmetic agree with pinned Wine 10.0 (Eric Pouech).
 */
#include "codec.h"
#include "ima_step.h"
#include "g711.inc"
static const int adapt[16] = {230, 230, 230, 230, 307, 409, 512, 614,
                              768, 614, 512, 409, 307, 230, 230, 230};
uint32_t cc_wave_validate(const struct cc_wave *f, uint32_t *samples) {
  uint32_t ch, header, n;
  if (f && samples && f->tag == 1 && (f->channels == 1 || f->channels == 2) &&
      f->rate && f->rate <= 192000 && (f->bits == 8 || f->bits == 16) &&
      f->align == f->channels * (f->bits / 8)) {
    *samples = 1;
    return 0;
  }
  if (f && samples && g711_format(f)) { /* fx-bc-ax9: one frame per block */
    *samples = 1;
    return 0;
  }
  if(f && f->tag!=1 && f->extra>1028)return CC_NOTPOSSIBLE;
  if (f && samples && f->tag==49 && f->channels==1 && f->rate>=8000 &&
      f->rate<=48000 && !f->bits && f->align==65 && f->extra>=2 &&
      cc_le16((const uint8_t *)f+18)==320) { *samples=320; return 0; }
  if (!f || !samples || !(f->channels == 1 || f->channels == 2) || !f->rate ||
      f->rate > 192000 || f->bits != 4 || (f->tag != 2 && f->tag != 17))
    return CC_NOTPOSSIBLE;
  ch = f->channels;
  header = (f->tag == 17 ? 4u : 7u) * ch;
  if (f->align < header || f->extra < (f->tag == 17 ? 2 : 32))
    return CC_NOTPOSSIBLE;
  n = (f->align - header) * 2 / ch + (f->tag == 17 ? 1 : 2);
  if (cc_le16((const uint8_t *)f + 18) != n)
    return CC_NOTPOSSIBLE;
  if (f->tag == 17 && (f->align - header) % (4 * ch))
    return CC_NOTPOSSIBLE;
  if (f->tag == 2) {
    uint32_t count = cc_le16((const uint8_t *)f + 20);
    if (count < 7 || count > 256 || f->extra < 4 + 4 * count)
      return CC_NOTPOSSIBLE;
    /* Microsoft RIFF update, pp. 22–23: the seven preset pairs must
     * appear in order, even when only one predictor is used. */
    static const int16_t standard[7][2] = {
        {256, 0}, {512, -256}, {0, 0}, {192, 64},
        {240, 0}, {460, -208}, {392, -232}};
    const uint8_t *pairs = (const uint8_t *)f + 22;
    for (unsigned i = 0; i < 7; i++)
      if ((int16_t)cc_le16(pairs + 4*i) != standard[i][0] ||
          (int16_t)cc_le16(pairs + 4*i + 2) != standard[i][1])
        return CC_NOTPOSSIBLE;
  }
  *samples = n;
  return CC_OK;
}
uint32_t cc_suggest_format(const struct cc_wave *s, struct cc_wave *d,
                           uint32_t bytes, uint32_t flags) {
  uint32_t samples;
  if (!d || bytes < 16 || flags & ~0xf0000u)
    return CC_INVALID;
  if (cc_wave_validate(s, &samples))
    return CC_NOTPOSSIBLE;
  if (((flags & 0x20000) && d->channels != s->channels) ||
      ((flags & 0x40000) && d->rate != s->rate) ||
      ((flags & 0x80000) && d->bits != (s->tag == 1 ? s->bits : 16)) ||
      ((flags & 0x10000) && d->tag != 1))
    return CC_NOTPOSSIBLE;
  d->tag = 1;
  d->channels = s->channels;
  d->rate = s->rate;
  d->bits = s->tag == 1 ? s->bits : 16;
  d->align = (uint16_t)(s->channels * (d->bits / 8));
  d->average = d->rate * d->align;
  if (bytes >= 18)
    d->extra = 0;
  return 0;
}
uint32_t cc_stream_size(const struct cc_wave *s, uint32_t bytes, uint32_t flags,
                        uint32_t *out) {
  uint32_t samples, unit, blocks;
  if (!out || flags > 1)
    return CC_INVALID;
  if (cc_wave_validate(s, &samples))
    return CC_NOTPOSSIBLE;
  if (s->tag == 1) {
    *out = bytes - bytes % s->align;
    return 0;
  }
  if (g711_law(s->tag)) { /* decoding to PCM16: two bytes per G.711 byte */
    struct cc_wave pcm = {1, s->channels, s->rate, s->rate * s->channels * 2u,
                          (uint16_t)(s->channels * 2), 16, 0};
    return cc_g711_size(s, &pcm, bytes, flags, out);
  }
  unit = samples * s->channels * 2;
  if (flags == 0) {
    blocks = bytes / s->align;
    if (!blocks)
      return CC_NOTPOSSIBLE;
    if (bytes % s->align)
      blocks++;
  } else {
    blocks = bytes / unit;
    if (!blocks)
      return CC_NOTPOSSIBLE;
  }
  unit = flags ? s->align : unit;
  if (blocks > 0xffffffffu / unit)
    return CC_NOTPOSSIBLE;
  *out = blocks * unit;
  return 0;
}
int cc_ima_supported(const struct cc_wave *s, const struct cc_wave *d) {
  uint32_t frames;
  return s && d && s->tag == 1 && !cc_wave_validate(s, &frames) &&
         (d->tag == 17 || d->tag == 2) && !cc_wave_validate(d, &frames) &&
         s->rate == d->rate && s->channels == d->channels;
}
uint32_t cc_ima_size(const struct cc_wave *s, const struct cc_wave *d,
                    uint32_t bytes, uint32_t flags, uint32_t *out) {
  uint32_t frames;
  if (!out || flags > 1) return CC_INVALID;
  if (!cc_ima_supported(s, d) || cc_wave_validate(d, &frames)) return CC_NOTPOSSIBLE;
  uint32_t unit = frames * s->align, blocks;
  if (flags == 0) {
    blocks = bytes / unit + (bytes % unit != 0);
    unit = d->align;
  } else {
    blocks = bytes / d->align;
  }
  if (blocks > 0xffffffffu / unit) return CC_NOTPOSSIBLE;
  *out = blocks * unit;
  return 0;
}
static int pcm_sample(const struct cc_wave *f, const uint8_t *src,
                      unsigned frame, unsigned ch) {
  src += frame * f->align;
  return f->bits == 8 ? ((int)src[ch] - 128) * 256 : (int16_t)cc_le16(src + 2 * ch);
}
static uint32_t ms_encode(const struct cc_wave *,const struct cc_wave *,
    const uint8_t *,uint32_t,uint8_t *,uint32_t,uint32_t *,uint32_t *,uint32_t);
uint32_t cc_ima_encode(const struct cc_wave *s, const struct cc_wave *d,
                      const uint8_t *src, uint32_t len, uint8_t *dst, uint32_t cap,
                      uint32_t *used, uint32_t *written, uint32_t flags) {
  uint32_t frames;
  if (!used || !written) return CC_INVALID;
  *used = *written = 0;
  if ((len && !src) || (cap && !dst) || flags & ~0x34u) return CC_INVALID;
  if (!cc_ima_supported(s, d) || cc_wave_validate(d, &frames)) return CC_NOTPOSSIBLE;
  if ((flags & 0x20u) && len % s->align) return CC_NOTPOSSIBLE;
  if (d->tag==2) return ms_encode(s,d,src,len,dst,cap,used,written,flags);
  while (len / s->align && cap >= d->align) {
    unsigned n = len / s->align;
    if (n < frames && (!(flags & 0x20u) || (flags & 4u))) break;
    if (n > frames) n = frames;
    cc_zero(dst, d->align);
    for (unsigned ch = 0; ch < s->channels; ch++) {
      int predictor = pcm_sample(s, src, 0, ch), index = 0;
      int diff = n > 1 ? pcm_sample(s, src, 1, ch) - predictor : 0;
      if (diff < 0) diff = -diff;
      while (index < 88 && steps[index] < diff) index++;
      dst[ch * 4] = (uint8_t)predictor;
      dst[ch * 4 + 1] = (uint8_t)((uint32_t)predictor >> 8);
      dst[ch * 4 + 2] = (uint8_t)index;
      for (unsigned j = 1; j < frames; j++) {
        int target = pcm_sample(s, src, j < n ? j : n - 1, ch);
        int delta = target - predictor, step = steps[index], code = 0;
        if (delta < 0) { code = 8; delta = -delta; }
        if (delta >= step) { code |= 4; delta -= step; }
        if (delta >= step / 2) { code |= 2; delta -= step / 2; }
        if (delta >= step / 4) code |= 1;
        ima(code, &predictor, &index);
        unsigned k = j - 1;
        unsigned byte = 4 * s->channels + k / 8 * (4 * s->channels) + 4 * ch + k % 8 / 2;
        dst[byte] |= (uint8_t)(code << ((k & 1) * 4));
      }
    }
    unsigned input = n * s->align;
    src += input; len -= input; dst += d->align; cap -= d->align;
    *used += input; *written += d->align;
  }
  return 0;
}
static int ms(int code, int *s1, int *s2, int *delta, int c1, int c2) {
  /* int64 avoids adversarial coefficient/delta multiplication overflow. */
  int64_t prediction = ((int64_t)*s1 * c1 + (int64_t)*s2 * c2) / 256;
  int64_t value = prediction + (code >= 8 ? code - 16 : code) * (int64_t)*delta;
  int result = value < -32768 ? -32768 : (value > 32767 ? 32767 : (int)value);
  int64_t next = (int64_t)adapt[code] * *delta / 256;
  *delta = next < 16 ? 16 : (next > 0x7fffffff ? 0x7fffffff : (int)next);
  *s2 = *s1;
  *s1 = result;
  return result;
}
static void put(uint8_t *d, uint32_t i, int s) {
  d[2 * i] = (uint8_t)s;
  d[2 * i + 1] = (uint8_t)((uint32_t)s >> 8);
}
uint32_t cc_audio(const struct cc_wave *f, const uint8_t *src, uint32_t len,
                  uint8_t *dst, uint32_t cap, uint32_t *used, uint32_t *written,
                  uint32_t flags) {
  uint32_t samples, ch, header, at = 0, out = 0;
  if (!used || !written)
    return CC_INVALID;
  *used = *written = 0;
  if ((len && !src) || (cap && !dst) || flags & ~0x34u)
    return CC_INVALID;
  if (cc_wave_validate(f, &samples))
    return CC_NOTPOSSIBLE;
  if (g711_law(f->tag)) {
    struct cc_wave pcm = {1, f->channels, f->rate, f->rate * f->channels * 2u,
                          (uint16_t)(f->channels * 2), 16, 0};
    return cc_g711_convert(f, &pcm, src, len, dst, cap, used, written, flags);
  }
  if (f->tag == 1) {
    uint32_t bytes = len < cap ? len : cap;
    bytes -= bytes % f->align;
    cc_copy(dst, src, bytes);
    *used = *written = bytes;
    return 0;
  }
  if(f->tag==49) {
    uint32_t state[256];cc_gsm_reset(state);
    return cc_gsm_convert(state,f,src,len,dst,cap,used,written,flags);
  }
  ch = f->channels;
  header = (f->tag == 17 ? 4 : 7) * ch;
  while (at < len) {
    uint32_t n = len - at, frames, c, j;
    int s1[2] = {0, 0}, s2[2] = {0, 0}, delta[2] = {0, 0}, coef1[2] = {0, 0},
        coef2[2] = {0, 0};
    const uint8_t *p = src + at;
    if (n > f->align)
      n = f->align;
    /* Without END preserve incomplete source for the next call. */
    if (n < f->align && (!(flags & 0x20u) || (flags & 4u)))
      break;
    if (n < header)
      return CC_NOTPOSSIBLE;
    frames = f->tag == 17 ? 1 + (n - header) / (4 * ch) * 8
                          : 2 + (n - header) * 2 / ch;
    if (f->tag == 17 && ch == 1)
      frames = 1 + (n - header) * 2;
    else if (f->tag == 17 && (n - header) % 8 > 4)
      frames += ((n - header) % 8 - 4) * 2;
    if (frames > samples)
      frames = samples;
    if (frames > (cap - out) / (2 * ch))
      break;
    for (c = 0; c < ch; c++) {
      if (f->tag == 17) {
        s1[c] = (int16_t)cc_le16(p + 4 * c);
        delta[c] = p[4 * c + 2];
        if (delta[c] > 88 || p[4 * c + 3])
          return CC_NOTPOSSIBLE;
        put(dst + out, c, s1[c]);
      } else {
        uint32_t count = cc_le16((const uint8_t *)f + 20), pred = p[c];
        const uint8_t *co = (const uint8_t *)f + 22 + 4 * pred;
        if (pred >= count)
          return CC_NOTPOSSIBLE;
        coef1[c] = (int16_t)cc_le16(co);
        coef2[c] = (int16_t)cc_le16(co + 2);
        delta[c] = (int16_t)cc_le16(p + ch + 2 * c);
        if (delta[c] < 16)
          return CC_NOTPOSSIBLE;
        s1[c] = (int16_t)cc_le16(p + 3 * ch + 2 * c);
        s2[c] = (int16_t)cc_le16(p + 5 * ch + 2 * c);
        put(dst + out, c, s2[c]);
        put(dst + out, ch + c, s1[c]);
      }
    }
    for (j = f->tag == 17 ? 1 : 2; j < frames; j++)
      for (c = 0; c < ch; c++) {
        uint32_t k = j - (f->tag == 17 ? 1 : 2), byte;
        int code, s;
        if (f->tag == 17) {
          byte = header + (k / 8) * (4 * ch) + 4 * c + (k % 8) / 2;
          code = (p[byte] >> ((k & 1) * 4)) & 15;
          s = ima(code, &s1[c], &delta[c]);
        } else {
          uint32_t nib = k * ch + c;
          byte = header + nib / 2;
          code = (p[byte] >> ((nib & 1) ? 0 : 4)) & 15;
          s = ms(code, &s1[c], &s2[c], &delta[c], coef1[c], coef2[c]);
        }
        put(dst + out, j * ch + c, s);
      }
    out += frames * ch * 2;
    at += n;
    *used = at;
    *written = out;
  }
  return 0;
}

/* Microsoft block encoder: independently select the minimum-error predictor
 * for each channel. Trial candidates use the exact decoder recurrence. */
static unsigned ms_code(int target,int *s1,int *s2,int *delta,int c1,int c2) {
  int32_t pred=(*s1*c1+*s2*c2)/256;
  int32_t diff=target-pred;
  int32_t q=(diff+(*delta/2)*(diff<0 ? -1 : 1)) / *delta;
  int code=q < -8 ? -8 : q > 7 ? 7 : (int)q;
  ms(code&15,s1,s2,delta,c1,c2); return (unsigned)code&15;
}
static uint32_t ms_encode(const struct cc_wave *s,const struct cc_wave *d,
    const uint8_t *src,uint32_t len,uint8_t *dst,uint32_t cap,
    uint32_t *used,uint32_t *written,uint32_t flags) {
  unsigned frames=cc_le16((const uint8_t *)d+18),ch=s->channels;
  const uint8_t *pairs=(const uint8_t *)d+22;
  while (len/s->align && cap>=d->align) {
    unsigned n=len/s->align; if(n>frames)n=frames;
    if(n<frames && (!(flags&0x20) || (flags&4))) break;
    cc_zero(dst,d->align);
    for(unsigned c=0;c<ch;c++) {
      int first=pcm_sample(s,src,0,c),second=pcm_sample(s,src,n>1 ? 1 : 0,c);
      int initial=second-first; if(initial<0)initial=-initial;
      if(initial<16)initial=16; if(initial>32767)initial=32767;
      unsigned best=0; uint64_t minimum=UINT64_MAX;
      for(unsigned p=0;p<7;p++) {
        int a=second,b=first,delta=initial;
        int c1=(int16_t)cc_le16(pairs+4*p),c2=(int16_t)cc_le16(pairs+4*p+2);
        uint64_t error=0;
        for(unsigned j=2;j<frames;j++) {
          int target=pcm_sample(s,src,j<n ? j : n-1,c);
          ms_code(target,&a,&b,&delta,c1,c2);
          int64_t e=target-a; error+=(uint64_t)(e*e);
        }
        if(error<minimum){minimum=error;best=p;}
      }
      dst[c]=(uint8_t)best;
      dst[ch+2*c]=(uint8_t)initial;dst[ch+2*c+1]=(uint8_t)((unsigned)initial>>8);
      dst[3*ch+2*c]=(uint8_t)second;dst[3*ch+2*c+1]=(uint8_t)((unsigned)second>>8);
      dst[5*ch+2*c]=(uint8_t)first;dst[5*ch+2*c+1]=(uint8_t)((unsigned)first>>8);
      int a=second,b=first,delta=initial;
      int c1=(int16_t)cc_le16(pairs+4*best),c2=(int16_t)cc_le16(pairs+4*best+2);
      for(unsigned j=2;j<frames;j++) {
        unsigned code=ms_code(pcm_sample(s,src,j<n ? j : n-1,c),&a,&b,&delta,c1,c2);
        unsigned nibble=(j-2)*ch+c;
        dst[7*ch+nibble/2]|=(uint8_t)(code << ((nibble&1) ? 0 : 4));
      }
    }
    unsigned input=n*s->align;
    src+=input;len-=input;dst+=d->align;cap-=d->align;*used+=input;*written+=d->align;
  }
  return 0;
}

#include "gsm_codec.inc"

_Static_assert(sizeof(struct gsm_state)<=1024,"bounded GSM state");
void cc_gsm_reset(uint32_t state[256]) {
  cc_zero(state,1024);
  struct gsm_state *s=(void *)state;
  s->nrp=40; s->wav_fmt=1;
}
uint32_t cc_gsm_convert(uint32_t state[256], const struct cc_wave *s,
                        const uint8_t *src, uint32_t len, uint8_t *dst,
                        uint32_t cap, uint32_t *used, uint32_t *written,
                        uint32_t flags) {
  if (!used || !written) return CC_INVALID;
  *used=*written=0;
  if (!state || !s || (len && !src) || (cap && !dst) || flags & ~0x34u)
    return CC_INVALID;
  if (flags & 0x10) cc_gsm_reset(state);
  int encode=s->tag==1;
  unsigned in=encode ? 640 : 65, out=encode ? 65 : 640;
  if ((flags & 0x20) && (len%(encode ? 2 : 65))) return CC_NOTPOSSIBLE;
  struct gsm_state *g=(void *)state;
  while (len && cap>=out) {
    unsigned take=len<in ? len : in;
    if (take<in && (!encode || !(flags&0x20) || (flags&4))) break;
    short pcm[320];
    if (encode) {
      cc_zero(pcm,sizeof(pcm));
      for (unsigned i=0;i<take/2;i++) pcm[i]=(int16_t)cc_le16(src+2*i);
      g->frame_index=0;
      cc_lib_gsm_encode(g,pcm,dst);
      cc_lib_gsm_encode(g,pcm+160,dst+32);
    } else {
      g->frame_index=0;
      if (cc_lib_gsm_decode(g,(unsigned char *)src,pcm)<0 ||
          cc_lib_gsm_decode(g,(unsigned char *)src+33,pcm+160)<0) return CC_NOTPOSSIBLE;
      for (unsigned i=0;i<320;i++) {
        dst[2*i]=(uint8_t)pcm[i]; dst[2*i+1]=(uint8_t)((uint16_t)pcm[i]>>8);
      }
    }
    src+=take; len-=take; dst+=out; cap-=out; *used+=take; *written+=out;
  }
  return 0;
}
