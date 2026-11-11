/* SPDX-License-Identifier: LGPL-2.1-or-later */
#include "codec.h"
#include "acm_external.h"
struct stream {
  uint32_t token;
  uint8_t format[1046];
  /* f5-12B PCM converter: destination format and frame phase. */
  struct cc_wave dst;
  uint8_t encoded_dst[1046];
  uint32_t gsm_state[256];
  uint64_t phase;
  uint32_t convert;
  uintptr_t external;
  uint32_t external_owned, opening, closed, busy;
  struct cc_drvstream instance;
};
int cc_pcm_supported(const struct cc_wave *, const struct cc_wave *);
uint32_t cc_pcm_convert(const struct cc_wave *, const struct cc_wave *,
                        uint64_t *, const uint8_t *, uint32_t, uint8_t *,
                        uint32_t, uint32_t *, uint32_t *);
uint32_t cc_pcm_size(const struct cc_wave *, const struct cc_wave *, uint32_t,
                     uint32_t, uint32_t *);
static int pcm_conversion(const struct cc_wave *src, const struct cc_wave *dst) {
  return src->tag == 1 && dst->tag == 1 && cc_pcm_supported(src, dst) &&
         (src->channels != dst->channels || src->bits != dst->bits ||
          src->rate != dst->rate);
}
static struct stream streams[32];
struct external_header {
  struct cc_acm_header *public_header;
  uintptr_t stream;
  struct __attribute__((packed)) {
    uint8_t prefix[offsetof(struct cc_acm_header,reserved)];
    uint32_t flags;
    uintptr_t next;
    uint32_t driver_flags;
    uintptr_t driver;
    uint32_t prepared;
    uintptr_t prepared_cookie;
    uint8_t *prepared_src;
    uint32_t prepared_src_bytes;
    uint8_t *prepared_dst;
    uint32_t prepared_dst_bytes;
  } record;
};
static struct external_header external_headers[128];
static struct external_header *external_header(uintptr_t h,struct cc_acm_header *b) {
  for(unsigned i=0;i<128;i++)if(external_headers[i].stream==h &&
      external_headers[i].public_header==b)return &external_headers[i];
  return 0;
}
static uint32_t serial;
static struct stream *lookup(uintptr_t h) {
  uint32_t i;
  for (i = 0; i < 32; i++)
    if (streams[i].token && streams[i].token == h && !streams[i].opening)
      return &streams[i];
  return 0;
}
static intptr_t stream_message(struct stream *s,uint32_t message,uintptr_t a,uintptr_t b) {
  s->busy++;
  intptr_t r=cc_acm_external_message(s->external,message,a,b);
  s->busy--;return r;
}
uint32_t W32API acmGetVersion(void) {
  CC_GUARD; return 0x04000000; }
static uint32_t builtin_format_suggest(uintptr_t driver, const struct cc_wave *src,
                                 struct cc_wave *dst, uint32_t bytes,
                                 uint32_t flags) {
  if(cc_acm_external(driver)) {
    if(!src || !dst || bytes<16 || flags&~0xf0000u)return CC_INVALID;
    struct cc_suggest s={sizeof(s),flags,(void *)src,src->tag==1 ? 16 : 18u+src->extra,dst,bytes};
    return (uint32_t)cc_acm_external_message(driver,0x601b,(uintptr_t)&s,0);
  }
  if (driver && !cc_builtin_driver(driver))
    return 5;
  /* fx-bc-ax9, Wine msg711.c G711_FormatSuggest: 16-bit PCM or either law
   * to the requested law, at the source rate and channel count. */
  if (src && dst && (flags & 0x10000) && (dst->tag == 6 || dst->tag == 7) &&
      (src->tag == 1 || src->tag == 6 || src->tag == 7)) {
    if (flags & ~0xf0000u || bytes < 18) return CC_INVALID;
    if ((driver && driver != 6) || cc_wave_validate(src, &(uint32_t){0}) ||
        (src->tag == 1 && src->bits != 16) || src->tag == dst->tag ||
        ((flags & 0x20000) && dst->channels != src->channels) ||
        ((flags & 0x40000) && dst->rate != src->rate) ||
        ((flags & 0x80000) && dst->bits != 8)) return CC_NOTPOSSIBLE;
    struct cc_wave w = {dst->tag, src->channels, src->rate, src->rate * src->channels,
                        src->channels, 8, 0};
    cc_copy(dst, &w, 18);
    return 0;
  }
  if (src && src->tag==1 && dst && (flags&0x10000) && dst->tag==49) {
    if (flags & ~0xf0000u || bytes<20) return CC_INVALID;
    if ((driver && driver!=49) || cc_wave_validate(src,&(uint32_t){0}) ||
        src->bits!=16 || src->channels!=1 || src->rate<8000 || src->rate>48000 ||
        ((flags&0x20000) && dst->channels!=1) ||
        ((flags&0x40000) && dst->rate!=src->rate) || ((flags&0x80000) && dst->bits)) return CC_NOTPOSSIBLE;
    struct cc_wave w={.tag=49,.channels=1,.rate=src->rate,
        .average=src->rate*65/320,.align=65,.extra=2};
    cc_copy(dst,&w,18); ((uint8_t *)dst)[18]=64; ((uint8_t *)dst)[19]=1; return 0;
  }
  if (src && src->tag == 1 && dst && (flags & 0x10000) && (dst->tag == 17 || dst->tag == 2)) {
    if (flags & ~0xf0000u || bytes < (dst->tag==2 ? 50u : 20u)) return CC_INVALID;
    uint32_t samples;
    if ((driver && driver != dst->tag) || cc_wave_validate(src, &samples) ||
        ((flags & 0x20000) && dst->channels != src->channels) ||
        ((flags & 0x40000) && dst->rate != src->rate) ||
        ((flags & 0x80000) && dst->bits != 4)) return CC_NOTPOSSIBLE;
    uint32_t step = src->rate / 11025;
    if (!step) step = 1;
    if (step > 16) step = 16;
    struct cc_wave w = {.tag=dst->tag,.channels=src->channels,.rate=src->rate,
        .align=(uint16_t)(256*src->channels*step),.bits=4,.extra=dst->tag==2 ? 32 : 2};
    samples = (w.align - (w.tag==2 ? 7 : 4)*w.channels)*2/w.channels + (w.tag==2 ? 2 : 1);
    w.average = w.rate / samples * w.align + (w.rate % samples)*w.align/samples;
    cc_copy(dst, &w, 18);
    ((uint8_t *)dst)[18]=(uint8_t)samples; ((uint8_t *)dst)[19]=(uint8_t)(samples>>8);
    if(w.tag==2) {
      static const int16_t coef[7][2]={{256,0},{512,-256},{0,0},{192,64},{240,0},{460,-208},{392,-232}};
      ((uint8_t *)dst)[20]=7; ((uint8_t *)dst)[21]=0;
      for(unsigned i=0;i<7;i++) for(unsigned j=0;j<2;j++) {
        uint16_t v=(uint16_t)coef[i][j]; unsigned at=22+4*i+2*j;
        ((uint8_t *)dst)[at]=(uint8_t)v; ((uint8_t *)dst)[at+1]=(uint8_t)(v>>8);
      }
    }
    return 0;
  }
  if (src && src->tag == 1 && dst && bytes >= 16 && !(flags & ~0xf0000u) &&
      !cc_wave_validate(src, &(uint32_t){0})) {
    if(driver && driver!=1)return CC_NOTPOSSIBLE;
    /* PCM source: the PCM converter honours each requested field. */
    struct cc_wave w = {0};
    /* PCMWAVEFORMAT is only 16 bytes; cbSize need not exist. */
    cc_copy(&w, src, 16);
    if ((flags & 0x10000) && dst->tag != 1)
      return CC_NOTPOSSIBLE;
    if (flags & 0x20000)
      w.channels = dst->channels;
    if (flags & 0x40000)
      w.rate = dst->rate;
    if (flags & 0x80000)
      w.bits = dst->bits;
    w.align = (uint16_t)(w.channels * (w.bits / 8));
    w.average = w.rate * w.align;
    w.extra = 0;
    if (!cc_pcm_supported(src, &w))
      return CC_NOTPOSSIBLE;
    cc_copy(dst, &w, bytes >= 18 ? 18 : 16);
    return 0;
  }
  if(driver && src && driver!=cc_tag_driver(src->tag))return CC_NOTPOSSIBLE;
  return cc_suggest_format(src, dst, bytes, flags);
}
uint32_t W32API acmFormatSuggest(uintptr_t driver,const struct cc_wave *src,
                                struct cc_wave *dst,uint32_t bytes,uint32_t flags) {
  CC_GUARD;
  if(!driver && src && dst && bytes>=16 && bytes<=1046) {
    uint8_t work[1046];
    for(unsigned i=0;i<CC_ACM_IDS;i++) {
      uintptr_t id=external_search_next(i);if(!id)break;
      cc_copy(work,dst,bytes);
      uint32_t e=builtin_format_suggest(id,src,(void *)work,bytes,flags);
      if(!e){cc_copy(dst,work,bytes);return 0;}
    }
  }
  if(!driver && src && dst && bytes>=16 && bytes<=1046)return CC_NOTPOSSIBLE;
  return builtin_format_suggest(driver,src,dst,bytes,flags);
}
uint32_t W32API acmStreamOpen(uintptr_t *out, uintptr_t driver,
                              const struct cc_wave *src,
                              const struct cc_wave *dst, void *filter,
                              uintptr_t callback, uintptr_t instance,
                              uint32_t flags) {
  CC_GUARD;
  uint32_t samples, i;
  (void)instance;
  if (out)
    *out = 0;
  if (!src || !dst || (!out && !(flags & 1)) || filter || callback ||
      flags & ~5u)
    return CC_INVALID;
  if(!driver)for(unsigned d=0;d<CC_ACM_IDS;d++) {
    uintptr_t id=external_search_next(d);if(!id)break;
    uint32_t e=acmStreamOpen(out,id,src,dst,filter,callback,instance,flags);
    if(!e)return 0;
    if(e==7)return e;
  }
  if(!driver)return CC_NOTPOSSIBLE;
  if(cc_acm_external(driver)) {
    for(i=0;i<32;i++)if(!streams[i].token) {
      struct stream *s=&streams[i];cc_zero(s,sizeof(*s));
      serial=(serial+1)&0xffffffu;if(!serial)serial=1;
      s->token=(serial<<5)|i;s->opening=1;
      uintptr_t handle=driver;
      int owned=external_handle(handle)<0;
      if(owned) {uint32_t e=external_open(&handle,external_id(driver));
        if(e){cc_zero(s,sizeof(*s));return e;}}
      unsigned h=(unsigned)external_handle(handle);
      foreign_handles[h].streams++; /* Pin across STREAM_OPEN and its callbacks. */
      s->external=handle;s->external_owned=owned;
      uint32_t src_bytes=src->tag==1 ? 16 : 18u+src->extra;
      uint32_t dst_bytes=dst->tag==1 ? 16 : 18u+dst->extra;
      if(src_bytes>sizeof(s->format) || dst_bytes>sizeof(s->encoded_dst)) {
        foreign_handles[h].streams--;if(owned)external_discard(h);
        cc_zero(s,sizeof(*s));return CC_NOTPOSSIBLE;
      }
      cc_copy(s->format,src,src_bytes);cc_copy(s->encoded_dst,dst,dst_bytes);
      s->instance=(struct cc_drvstream){.size=sizeof(s->instance),.src=(void *)s->format,
          .dst=(void *)s->encoded_dst,.open=flags,.instance=instance};
      uint32_t e=(uint32_t)stream_message(s,0x604c,(uintptr_t)&s->instance,0);
      if(e || (flags&1)) {
        foreign_handles[h].streams--;if(owned)external_discard(h);
        cc_zero(s,sizeof(*s));return e;
      }
      s->opening=0;s->instance.stream=s->token;
      *out=s->token;return 0;
    }
    return 7;
  }
  int gsm=(src->tag==49 || dst->tag==49);
  if (gsm) {
    const struct cc_wave *g=src->tag==49 ? src : dst, *p=src->tag==1 ? src : dst;
    if (cc_wave_validate(g,&samples) || cc_wave_validate(p,&samples) || p->tag!=1 ||
        p->bits!=16 || p->channels!=1 || p->rate!=g->rate) return CC_NOTPOSSIBLE;
  }
  int encode = cc_ima_supported(src, dst), g711 = cc_g711_supported(src, dst);
  if (driver && driver != (g711 ? 6 : gsm ? 49 : encode ? dst->tag : src->tag))
    return 5;
  int convert = pcm_conversion(src, dst);
  if (!convert && !encode && !gsm && !g711 && (cc_wave_validate(src, &samples) || dst->tag != 1 ||
      dst->bits != (src->tag == 1 ? src->bits : 16) ||
      dst->channels != src->channels || dst->rate != src->rate ||
      dst->align != dst->channels * (dst->bits / 8)))
    return CC_NOTPOSSIBLE;
  if (flags & 1)
    return 0;
  for (i = 0; i < 32; i++)
    if (!streams[i].token) {
      struct stream *s = &streams[i];
      cc_zero(s,sizeof(*s));
      /* A PCM source may be a 16-byte PCMWAVEFORMAT: never read cbSize. */
      uint32_t bytes = src->tag == 1 ? 16 : 18u + src->extra;
      if (bytes > sizeof(s->format))
        return CC_NOTPOSSIBLE;
      cc_zero(s->format, sizeof(s->format));
      cc_copy(s->format, src, bytes);
      cc_copy(&s->dst, dst, 16);
      if (encode || (gsm && dst->tag==49)) cc_copy(s->encoded_dst, dst, 18u+dst->extra);
      cc_gsm_reset(s->gsm_state);
      s->dst.extra = 0;
      s->phase = 0;
      s->convert = g711 ? 4 : gsm ? 3 : encode ? 2 : (uint32_t)convert;
      serial = (serial + 1) & 0xffffffu;
      if (!serial)
        serial = 1;
      s->token = (serial << 5) | i;
      *out = s->token;
      return 0;
    }
  return 7;
}
uint32_t W32API acmStreamClose(uintptr_t h, uint32_t flags) {
  CC_GUARD;
  struct stream *s = lookup(h);
  if (!s)
    return 5;
  if (flags)
    return CC_INVALID;
  if(s->busy)return 33;
  if(s->external) {
    for(unsigned i=0;i<128;i++)if(external_headers[i].stream==h)return 33;
    int handle=external_handle(s->external);if(handle<0)return 33;
    if(!s->closed) {
      uint32_t e=(uint32_t)stream_message(s,0x604d,(uintptr_t)&s->instance,0);
      if(e)return e;
      foreign_handles[handle].streams--;s->closed=1;
    }
    if(s->external_owned) {
      if(!cc_driver_close(&foreign_handles[handle].instance))return 3;
      cc_zero(&foreign_handles[handle],sizeof(foreign_handles[handle]));
    }
  }
  cc_zero(s,sizeof(*s));
  return 0;
}
uint32_t W32API acmStreamSize(uintptr_t h, uint32_t bytes, uint32_t *out,
                              uint32_t flags) {
  CC_GUARD;
  struct stream *s = lookup(h);
  if (!s)
    return 5;
  if(s->closed)return 5;
  if(s->busy)return 33;
  if(s->external) {
    if(!out || flags>1)return CC_INVALID;
    struct cc_drvsize z={sizeof(z),flags,flags ? 0 : bytes,flags ? bytes : 0};
    uint32_t e=(uint32_t)stream_message(s,0x604e,(uintptr_t)&s->instance,(uintptr_t)&z);
    if(!e)*out=flags ? z.src : z.dst;
    return e;
  }
  if (s->convert == 4)
    return cc_g711_size((const struct cc_wave *)s->format, &s->dst, bytes,
                        flags, out);
  if (s->convert==3) {
    if (!out || flags>1) return CC_INVALID;
    unsigned unit=((const struct cc_wave *)s->format)->tag==1 ? 640 : 65;
    unsigned other=unit==640 ? 65 : 640, blocks;
    if (flags) { blocks=bytes/other; other=unit; }
    else blocks=bytes/unit+(bytes%unit!=0);
    if (blocks>UINT32_MAX/other) return CC_NOTPOSSIBLE;
    *out=blocks*other; return 0;
  }
  if (s->convert == 2)
    return cc_ima_size((const struct cc_wave *)s->format,
                       (const struct cc_wave *)s->encoded_dst, bytes, flags, out);
  if (s->convert)
    return cc_pcm_size((const struct cc_wave *)s->format, &s->dst, bytes,
                       flags, out);
  return cc_stream_size((const struct cc_wave *)s->format, bytes, flags, out);
}
uint32_t W32API acmStreamReset(uintptr_t h, uint32_t flags) {
  CC_GUARD;
  struct stream *s = lookup(h);
  if (!s)
    return 5;
  if(s->closed)return 5;
  if(s->busy)return 33;
  if (flags)
    return CC_INVALID;
  if(s->external)return (uint32_t)stream_message(s,0x6050,(uintptr_t)&s->instance,0);
  s->phase = 0;
  cc_gsm_reset(s->gsm_state);
  return 0;
}
uint32_t W32API acmStreamPrepareHeader(uintptr_t h, struct cc_acm_header *b,
                                       uint32_t flags) {
  CC_GUARD;
  struct stream *s=lookup(h);
  if (!s)
    return 5;
  if(s->closed)return 5;
  if(s->busy)return 33;
  if (!b || b->size < sizeof(*b) || flags || (!b->src && b->src_len) ||
      (!b->dst && b->dst_len))
    return CC_INVALID;
  if (b->status & 0x100000)
    return 33;
  if(s->external) {
    if(external_header(h,b))return 0;
    struct external_header *header=0;
    for(unsigned i=0;i<128;i++)if(!external_headers[i].stream){header=&external_headers[i];break;}
    if(!header)return 7;
    cc_zero(header,sizeof(*header));cc_copy(header->record.prefix,b,sizeof(header->record.prefix));
    *(uint32_t *)header->record.prefix=sizeof(header->record);
    header->public_header=b;header->stream=h;
    uint32_t e=(uint32_t)stream_message(s,0x6051,(uintptr_t)&s->instance,(uintptr_t)&header->record);
    if(e && e!=CC_NOTSUPPORTED){cc_zero(header,sizeof(*header));return e;}
    header->record.prepared_src=b->src;header->record.prepared_src_bytes=b->src_len;
    header->record.prepared_dst=b->dst;header->record.prepared_dst_bytes=b->dst_len;
  }
  b->status |= 0x20000;
  b->src_used = b->dst_used = 0;
  b->reserved[0] = (uint32_t)h;
  b->reserved[1] = b->src_len;
  b->reserved[2] = b->dst_len;
  return 0;
}
uint32_t W32API acmStreamUnprepareHeader(uintptr_t h, struct cc_acm_header *b,
                                         uint32_t flags) {
  CC_GUARD;
  struct stream *s=lookup(h);
  if (!s)
    return 5;
  if(s->closed)return 5;
  if(s->busy)return 33;
  if (!b || b->size < sizeof(*b) || flags)
    return CC_INVALID;
  if (b->status & 0x100000)
    return 33;
  if (b->reserved[0] != (uint32_t)h)
    return CC_INVALID;
  if(s->external) {
    struct external_header *header=external_header(h,b);
    if(!header)return CC_INVALID;
    uint32_t e=(uint32_t)stream_message(s,0x6052,(uintptr_t)&s->instance,(uintptr_t)&header->record);
    if(e && e!=CC_NOTSUPPORTED)return e;
    cc_zero(header,sizeof(*header));
  }
  b->status &= ~0x20000u;
  b->reserved[0] = 0;
  return 0;
}
uint32_t W32API acmStreamConvert(uintptr_t h, struct cc_acm_header *b,
                                 uint32_t flags) {
  CC_GUARD;
  struct stream *s = lookup(h);
  uint32_t result;
  if (!s)
    return 5;
  if(s->closed)return 5;
  if(s->busy)return 33;
  if (!b || b->size < sizeof(*b))
    return CC_INVALID;
  if (!(b->status & 0x20000))
    return 514;
  if (b->reserved[0] != (uint32_t)h || b->src_len > b->reserved[1] ||
      b->dst_len > b->reserved[2])
    return CC_INVALID;
  b->status &= ~0x10000u;
  if(s->external) {
    struct external_header *header=external_header(h,b);
    if(!header || flags&~0x34u || header->record.prepared_src!=b->src ||
       header->record.prepared_dst!=b->dst)return CC_INVALID;
    cc_copy(header->record.prefix,b,sizeof(header->record.prefix));
    *(uint32_t *)header->record.prefix=sizeof(header->record);
    header->record.flags=flags;
    result=(uint32_t)stream_message(s,0x604f,(uintptr_t)&s->instance,(uintptr_t)&header->record);
    struct cc_acm_header completed;cc_zero(&completed,sizeof(completed));
    cc_copy(&completed,header->record.prefix,sizeof(header->record.prefix));
    if(completed.src_used>b->src_len || completed.dst_used>b->dst_len)return CC_ERROR;
    b->src_used=completed.src_used;b->dst_used=completed.dst_used;
  } else if (s->convert == 4) {
    result = cc_g711_convert((const struct cc_wave *)s->format, &s->dst, b->src,
                             b->src_len, b->dst, b->dst_len, &b->src_used,
                             &b->dst_used, flags);
  } else if (s->convert==3) {
    result=cc_gsm_convert(s->gsm_state,(const struct cc_wave *)s->format,
        b->src,b->src_len,b->dst,b->dst_len,&b->src_used,&b->dst_used,flags);
  } else if (s->convert == 2) {
    result = cc_ima_encode((const struct cc_wave *)s->format,
                          (const struct cc_wave *)s->encoded_dst,
                          b->src, b->src_len, b->dst, b->dst_len,
                          &b->src_used, &b->dst_used, flags);
  } else if (s->convert) {
    if (flags & ~0x34u)
      return CC_INVALID;
    if (flags & 0x10u) /* ACM_STREAMCONVERTF_START */
      s->phase = 0;
    result = cc_pcm_convert((const struct cc_wave *)s->format, &s->dst,
                            &s->phase, b->src, b->src_len, b->dst, b->dst_len,
                            &b->src_used, &b->dst_used);
  } else
    result = cc_audio((const struct cc_wave *)s->format, b->src, b->src_len,
                      b->dst, b->dst_len, &b->src_used, &b->dst_used, flags);
  if (!result)
    b->status |= 0x10000;
  return result;
}
uint32_t W32API acmDriverOpen(uintptr_t *out, uintptr_t id, uint32_t flags) {
  CC_GUARD;
  if (!out || flags)
    return CC_INVALID;
  *out = 0;
  if(external_id(id))return external_open(out,external_id(id));
  if (!cc_builtin_driver(id))
    return 5;
  if(external_disabled(id))return 3;
  *out = id;
  return 0;
}
uint32_t W32API acmDriverClose(uintptr_t h, uint32_t flags) {
  CC_GUARD;
  int external=external_handle(h);
  if(external>=0) {
    if(flags)return CC_INVALID;
    if(foreign_handles[external].streams)return 33;
    if(!cc_driver_close(&foreign_handles[external].instance))return 3;
    cc_zero(&foreign_handles[external],sizeof(foreign_handles[external]));return 0;
  }
  if (!cc_builtin_driver(h))
    return 5;
  return flags ? CC_INVALID : 0;
}
uint32_t W32API acmDriverID(uintptr_t h, uintptr_t *out, uint32_t flags) {
  CC_GUARD;
  if (!out || flags)
    return CC_INVALID;
  int external=external_handle(h);
  if(external>=0){*out=foreign_handles[external].instance.driver->token;return 0;}
  struct stream *s=lookup(h);
  if(s && s->external){int h=external_handle(s->external);if(h<0)return 33;
    *out=foreign_handles[h].instance.driver->token;return 0;}
  if (!cc_builtin_driver(h))
    return 5;
  *out = h;
  return 0;
}
uint32_t W32API acmDriverEnum(int(W32API *callback)(uintptr_t, uintptr_t,
                                                    uint32_t),
                              uintptr_t user, uint32_t flags) {
  CC_GUARD;
  if(!callback)return CC_INVALID;
  if(flags&~0xc0000000u)return 10;
  external_scan();
  uintptr_t ids[CC_ACM_IDS];uint32_t supports[CC_ACM_IDS];
  unsigned count=external_snapshot(ids,supports,flags);
  for(unsigned n=0;n<count;n++) {
    unsigned depth=cc_suspend();int more=callback(ids[n],user,supports[n]);cc_resume(depth);
    if(!more)break;
  }
  return 0;
}
intptr_t cc_acm_driver(uint32_t tag, uint32_t message, uintptr_t p1,
                       uintptr_t p2) {
  CC_GUARD;
  struct cc_drvstream *s = (void *)p1;
  uint32_t samples;
  if (message == 1 || message == 2 || message == 4 || message == 5 ||
      message == 6 || message == 7 || message == 8)
    return 1;
  if (message == 3)
    return tag;
  /* fx-bc-ax9: the stateless CCITT G.711 driver (Wine msg711.c
   * G711_DriverProc): open, size and convert; nothing to close or reset. */
  if (tag == 6 && message >= 0x604c && message <= 0x6052) {
    if (!s || s->size < sizeof(*s) || !s->src || !s->dst) return CC_INVALID;
    if (message == 0x604c)
      return s->filter || s->open & ~1u ? CC_INVALID
             : cc_g711_supported(s->src, s->dst) ? 0 : CC_NOTPOSSIBLE;
    if (message == 0x604e) {
      struct cc_drvsize *z = (void *)p2;
      if (!z || z->size < sizeof(*z)) return CC_INVALID;
      return cc_g711_size(s->src, s->dst, z->flags ? z->dst : z->src, z->flags,
                          z->flags ? &z->src : &z->dst);
    }
    if (message == 0x604f) {
      struct cc_acm_header *b = (void *)p2;
      uint32_t flags;
      if (!b || b->size < offsetof(struct cc_acm_header, reserved) + 4)
        return CC_INVALID;
      cc_copy(&flags, (const uint8_t *)b + offsetof(struct cc_acm_header, reserved), 4);
      return cc_g711_convert(s->src, s->dst, b->src, b->src_len, b->dst,
                             b->dst_len, &b->src_used, &b->dst_used, flags);
    }
    return 0;
  }
  if (tag==49 && message>=0x604c && message<=0x6052) {
    if(!s || s->size<sizeof(*s)) return CC_INVALID;
    if(message==0x604c) return acmStreamOpen(&s->driver,49,s->src,s->dst,s->filter,s->callback,s->instance,s->open);
    if(message==0x604d) return acmStreamClose(s->driver,0);
    if(message==0x6050) return acmStreamReset(s->driver,0);
    if(message==0x6051 || message==0x6052) return 0;
    if(message==0x604e) {
      struct cc_drvsize *z=(void *)p2;
      if(!z || z->size<sizeof(*z)) return CC_INVALID;
      return acmStreamSize(s->driver,z->flags ? z->dst : z->src,z->flags ? &z->src : &z->dst,z->flags);
    }
    struct cc_acm_header *b=(void *)p2;struct stream *ctx=lookup(s->driver);
    if(!ctx || !b || b->size<offsetof(struct cc_acm_header,reserved)+4) return CC_INVALID;
    return cc_gsm_convert(ctx->gsm_state,s->src,b->src,b->src_len,b->dst,b->dst_len,
        &b->src_used,&b->dst_used,b->reserved[0]);
  }
  if (message == 0x604c) {
    if (!s || s->size < sizeof(*s) || !s->src ||
        !s->dst || s->filter || s->open & ~1u)
      return CC_INVALID;
    if ((tag == 17 || tag == 2) && cc_ima_supported(s->src, s->dst)) return 0;
    if (s->src->tag != tag) return CC_INVALID;
    return cc_wave_validate(s->src, &samples) || s->dst->tag != 1 ||
                   s->dst->bits != (tag == 1 ? s->src->bits : 16) ||
                   s->dst->channels != s->src->channels ||
                   s->dst->rate != s->src->rate ||
                   s->dst->align != s->src->channels * (s->dst->bits / 8)
               ? CC_NOTPOSSIBLE
               : 0;
  }
  if (message == 0x604d || message == 0x6050 || message == 0x6051 ||
      message == 0x6052)
    return 0;
  if (message == 0x601b) {
    struct cc_suggest *f = (void *)p1;
    if (!f || f->size < sizeof(*f) || !f->src ||
        f->src_size < (f->src->tag == 1 ? 16u : 18u + f->src->extra))
      return CC_INVALID;
    if (tag == 6 && f->dst) {
      uint32_t flags = f->flags;
      if (!(flags & 0x10000) && f->src->tag == 1 && f->dst_size >= 18) {
        f->dst->tag = 6; /* msg711.c: PCM suggests A-law */
        flags |= 0x10000;
      }
      return acmFormatSuggest(6, f->src, f->dst, f->dst_size, flags);
    }
    if ((tag == 17 || tag == 2 || tag==49) && f->src->tag == 1 && f->dst && f->dst_size >= (tag==2 ? 50u : 20u)) {
      if (!(f->flags & 0x10000)) f->dst->tag = (uint16_t)tag;
      return acmFormatSuggest(tag, f->src, f->dst, f->dst_size, f->flags | 0x10000);
    }
    if (f->src->tag != tag) return CC_INVALID;
    return cc_suggest_format(f->src, f->dst, f->dst_size, f->flags);
  }
  if (message == 0x604e) {
    struct cc_drvsize *size = (void *)p2;
    if (!s || !s->src || !size ||
        size->size < sizeof(*size))
      return CC_INVALID;
    if ((tag == 17 || tag == 2) && cc_ima_supported(s->src, s->dst))
      return cc_ima_size(s->src, s->dst, size->flags ? size->dst : size->src,
                         size->flags, size->flags ? &size->src : &size->dst);
    if (s->src->tag != tag) return CC_INVALID;
    return cc_stream_size(s->src, size->flags ? size->dst : size->src,
                          size->flags, size->flags ? &size->src : &size->dst);
  }
  if (message == 0x604f) {
    struct cc_acm_header *b = (void *)p2;
    uint32_t flags;
    if (!s || !s->src || !b ||
        b->size < offsetof(struct cc_acm_header, reserved) + 4)
      return CC_INVALID;
    /* ACMDRVSTREAMHEADER has fdwConvert immediately after dwDstUser. */
    cc_copy(&flags,
            (const uint8_t *)b + offsetof(struct cc_acm_header, reserved), 4);
    if ((tag == 17 || tag == 2) && cc_ima_supported(s->src, s->dst))
      return cc_ima_encode(s->src, s->dst, b->src, b->src_len, b->dst, b->dst_len,
                            &b->src_used, &b->dst_used, flags);
    if (s->src->tag != tag) return CC_INVALID;
    return cc_audio(s->src, b->src, b->src_len, b->dst, b->dst_len,
                    &b->src_used, &b->dst_used, flags);
  }
  return CC_NOTSUPPORTED;
}
intptr_t W32API acmDriverMessage(uintptr_t h, uint32_t message, uintptr_t p1,
                                 uintptr_t p2) {
  CC_GUARD;
  if(cc_acm_external(h))return cc_acm_external_message(h,message,p1,p2);
  if (!cc_builtin_driver(h))
    return 5;
  return cc_acm_driver((uint32_t)h, message, p1, p2);
}
#if !defined(CC_AUDIO_DRIVER) && !defined(CC_VIDEO_DRIVER)
#define CC_AUDIO_DRIVER 1
#endif
#ifdef CC_AUDIO_DRIVER
intptr_t W32API DriverProc(uintptr_t id, uintptr_t driver, uint32_t message,
                           uintptr_t p1, uintptr_t p2) {
  CC_GUARD;
  (void)id;
  (void)driver;
  return cc_acm_driver(CC_AUDIO_DRIVER, message, p1, p2);
}
#endif
uint32_t W32API acmMetrics(uintptr_t driver, uint32_t metric, uint32_t *out) {
  CC_GUARD;
  if (!out)
    return CC_INVALID;
  unsigned external_count=0;
  while(external_count<16 && cc_acm_external_next(external_count))external_count++;
  if(cc_acm_external(driver)) {
    if(metric==1 || metric==2){*out=1;return 0;}
    if(metric>=3 && metric<=6){*out=0;return 0;}
    if(metric==100){*out=1;return 0;}
    if(metric==101){struct cc_external_driver *d=external_id(driver);
      if(!d)d=foreign_handles[external_handle(driver)].instance.driver;
      *out=d->local ? 0 : d->priority;return 0;}
    if(metric==50){*out=1046;return 0;}
    return CC_NOTSUPPORTED;
  }
  if (driver && !cc_builtin_driver(driver))
    return 5;
  switch (metric) {
  case 1:
    *out = driver ? 1 : BUILTIN_COUNT+external_count;
    return 0;
  case 2:
    *out = driver ? (driver == 1 ? 0 : 1) : BUILTIN_COUNT-1+external_count;
    return 0;
  case 3:
    *out = driver ? (driver == 1 ? 1 : 0) : 1;
    return 0;
  case 4:
  case 5:
  case 6:
  case 20:
  case 21:
  case 22:
  case 23:
  case 24:
    *out = 0;
    return 0;
  case 50:
    *out = driver == 1 || driver == 6 ? 18 : 50;
    return 0;
  case 51:
    *out = 0;
    return 0;
  case 100:
    if (!driver)
      return CC_INVALID;
    *out = driver == 1 ? 2 : 1;
    return 0;
  case 101:
    if (!driver)
      return CC_INVALID;
    *out = external_priority(driver);
    return 0;
  default:
    return CC_NOTSUPPORTED;
  }
}
