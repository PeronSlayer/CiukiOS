/* SPDX-License-Identifier: LGPL-2.1-or-later */
#include "codec.h"
#include "driver.h"
#include "../../../src/probes/win32_play/notify.h"
#ifndef W32_HOST_MODEL
__declspec(dllimport)
#endif
void *W32API GetProcessHeap(void);
#ifndef W32_HOST_MODEL
__declspec(dllimport)
#endif
void *W32API HeapAlloc(void *, uint32_t, uint32_t);
#ifndef W32_HOST_MODEL
__declspec(dllimport)
#endif
int W32API HeapFree(void *, uint32_t, void *);
struct video {
  uint32_t token, kind, begun, encoding, quality, opening, closing;
  struct cc_cinepak *ctx;
  uintptr_t wine; /* area3d: Wine iccvid instance (ICCVID_Info) for 'cvid' */
  struct cc_external_instance external;
  struct cc_external_driver transient;
};
static struct video videos[16];
static uint32_t serial;
static struct cc_external_driver foreign_video[16];
static void video_scan(void);
int W32API ICInstall(uint32_t type,uint32_t handler,uintptr_t value,
                     const char *description,uint32_t flags) {
  CC_GUARD;
  (void)description;
  if (type!=CC_FOUR('v','i','d','c') || !handler ||
      (flags!=1 && flags!=2 && flags!=0x8002)) return 0;
  for(unsigned i=0;i<16;i++)
    if((foreign_video[i].proc || foreign_video[i].loading) && foreign_video[i].type==type &&
       foreign_video[i].handler==handler) return 0;
  for(unsigned i=0;i<16;i++) if(!foreign_video[i].proc && !foreign_video[i].loading) {
    struct cc_external_driver *d=&foreign_video[i];
    d->type=type;d->handler=handler;
    if(!cc_driver_install(d,value,flags==1,flags==0x8002))return 0; return 1;
  }
  return 0;
}
int W32API ICRemove(uint32_t type,uint32_t handler,uint32_t flags) {
  CC_GUARD;
  if(flags)return 0;
  cc_reap_queries();
  for(unsigned i=0;i<16;i++) {
    struct cc_external_driver *d=&foreign_video[i];
    if(d->proc && d->type==type && d->handler==handler) {
      if(d->users || d->loading)return 0;
      cc_driver_remove(d);return 1;
    }
  }
  return 0;
}
static void video_registered(const char *name,const char *path) {
  static const char prefix[]="vidc.";
  for(unsigned i=0;i<5;i++)if(!name[i] || (name[i]|32)!=prefix[i])return;
  if(!name[5] || !name[6] || !name[7] || !name[8] || name[9])return;
  uint32_t handler=CC_FOUR(name[5],name[6],name[7],name[8]);
  /* These modules are compiled from this manager too. Rediscovering their
   * own registry entries inside DriverProc would recursively reopen them. */
  uint32_t lower=handler|0x20202020u;
  if(lower==CC_FOUR('m','r','l','e') || lower==CC_FOUR('m','s','v','c') ||
     lower==CC_FOUR('c','v','i','d'))return;
  for(unsigned i=0;i<16;i++)if((foreign_video[i].proc || foreign_video[i].loading) &&
      cl_four_equal(foreign_video[i].handler,handler))return;
  (void)ICInstall(CC_FOUR('v','i','d','c'),handler,(uintptr_t)path,0,2);
}
static void video_scan(void) {
  static int scanned;
  if(scanned)return;scanned=1;
  cc_driver_visit(video_registered);
}
static const uint32_t kinds[3] = {CC_FOUR('m', 'r', 'l', 'e'),
                                  CC_FOUR('m', 's', 'v', 'c'),
                                  CC_FOUR('c', 'v', 'i', 'd')};
static struct video *find(uintptr_t h) {
  uint32_t i;
  for (i = 0; i < 16; i++)
    if (videos[i].token && videos[i].token == h && !videos[i].opening && !videos[i].closing)
      return &videos[i];
  return 0;
}
static void wide(WCHAR *out, const char *s, uint32_t cap) {
  uint32_t i;
  for (i = 0; i + 1 < cap && s[i]; i++)
    out[i] = (uint8_t)s[i];
  out[i] = 0;
}
static int info(uint32_t kind, struct cc_icinfo *out, uint32_t bytes) {
  if (!out || bytes < sizeof(*out))
    return 0;
  cc_zero(out, sizeof(*out));
  out->size = sizeof(*out);
  out->type = CC_FOUR('v', 'i', 'd', 'c');
  out->handler = kind;
  out->flags = kind==kinds[0] ? 0 : 1; /* VIDCF_QUALITY, independent keyframes. */
  out->version = 0x10000;
  out->icm_version = 0x104;
  wide(out->name,
       kind == kinds[0]   ? "MS RLE"
       : kind == kinds[1] ? "MS Video 1"
                          : "Cinepak",
       16);
  wide(out->description, "CiukiOS bounded video codec", 128);
  wide(out->driver,
       kind == kinds[0]   ? "msrle32.dll"
       : kind == kinds[1] ? "msvidc32.dll"
                          : "iccvid.dll",
       128);
  return sizeof(*out);
}
uint32_t W32API VideoForWindowsVersion(void) {
  CC_GUARD; return 0x01040000; }
int W32API ICInfo(uint32_t type, uint32_t handler, struct cc_icinfo *out) {
  CC_GUARD;
  video_scan();
  uint32_t i, kind = handler | 0x20202020u;
  if (!out)
    return 0;
  cc_zero(out, sizeof(*out));
  out->size = sizeof(*out);
  out->type = type;
  out->handler = handler;
  out->icm_version = 0x104;
  if (type && type != CC_FOUR('v', 'i', 'd', 'c'))
    return 0;
  unsigned external_index=0;
  for(unsigned n=0;n<16;n++) {
    struct cc_external_driver *d=&foreign_video[n];
    if(!d->proc || d->loading)continue;
    if(handler==d->handler || (handler>=3 && handler==3+external_index)) {
      return cc_driver_query(d,2,0x5002,(uintptr_t)out,sizeof(*out),0)>0;
    }
    external_index++;
  }
  if (handler < 3)
    kind = kinds[handler];
  for (i = 0; i < 3; i++)
    if (kind == kinds[i])
      break;
  if (i == 3)
    return 0;
  out->type = CC_FOUR('v', 'i', 'd', 'c');
  out->handler = kind;
  wide(out->driver,
       kind == kinds[0]   ? "msrle32.dll"
       : kind == kinds[1] ? "msvidc32.dll"
                          : "iccvid.dll",
       128);
  return 1;
}
uintptr_t W32API ICOpen(uint32_t type, uint32_t handler, uint32_t mode) {
  CC_GUARD;
  video_scan();
  uint32_t i, kind = handler | 0x20202020u;
  if (type != CC_FOUR('v', 'i', 'd', 'c') || (mode != 1 && mode != 2 && mode != 4 && mode!=5))
    return 0;
  for(unsigned n=0;n<16;n++) {
    struct cc_external_driver *d=&foreign_video[n];
    if(!d->proc || d->loading || d->type!=type || d->handler!=handler)continue;
    for(i=0;i<16;i++)if(!videos[i].token) {
      struct video *v=&videos[i];cc_zero(v,sizeof(*v));
      serial=(serial+1)&0x7ffffffu;if(!serial)serial=1;
      v->token=(serial<<4)|i;v->kind=handler;v->opening=1;
      if(!cc_driver_open(&v->external,d,mode)){cc_zero(v,sizeof(*v));return 0;}
      v->opening=0;return v->token;
    }
    return 0;
  }
  if (kind == CC_FOUR('c', 'r', 'a', 'm') ||
      kind == CC_FOUR('w', 'h', 'a', 'm'))
    kind = kinds[1];
  for (i = 0; i < 3; i++)
    if (kind == kinds[i])
      break;
  if (i == 3)
    return 0;
  for (i = 0; i < 16; i++)
    if (!videos[i].token) {
      struct video *v = &videos[i];
      serial = (serial + 1) & 0x7ffffffu;
      if (!serial)
        serial = 1;
      v->token = (serial << 4) | i;
      v->kind = kind;
      v->begun = 0;
      v->ctx = 0;
      v->quality=7500;
      return v->token;
    }
  return 0;
}
uintptr_t W32API ICOpenFunction(uint32_t type,uint32_t handler,uint32_t mode,
                               cc_driver_proc proc) {
  CC_GUARD;
  if(type!=CC_FOUR('v','i','d','c') || !proc ||
     (mode!=1 && mode!=2 && mode!=4 && mode!=5))return 0;
  for(unsigned i=0;i<16;i++)if(!videos[i].token) {
    struct video *v=&videos[i];cc_zero(v,sizeof(*v));
    serial=(serial+1)&0x7ffffffu;if(!serial)serial=1;
    v->token=(serial<<4)|i;v->kind=handler;v->opening=1;
    v->transient.type=type;v->transient.handler=handler;
    if(!cc_driver_install(&v->transient,(uintptr_t)proc,1,0)) {
      cc_zero(v,sizeof(*v));return 0;
    }
    if(!cc_driver_open(&v->external,&v->transient,mode)) {
      cc_driver_remove(&v->transient);cc_zero(v,sizeof(*v));return 0;
    }
    v->opening=0;return v->token;
  }
  return 0;
}
int32_t W32API ICClose(uintptr_t h) {
  CC_GUARD;
  struct video *v = find(h);
  if (!v)
    return CC_BADHANDLE;
  v->closing=1;
  if(v->external.driver && !cc_driver_close(&v->external)){v->closing=0;return CC_ERROR;}
  if(v->transient.proc)cc_driver_remove(&v->transient);
  if (v->wine)
    cc_wine_cvid_proc(v->wine, h, 4 /* DRV_CLOSE */, 0, 0);
  if (v->ctx)
    HeapFree(GetProcessHeap(), 0, v->ctx);
  cc_zero(v, sizeof(*v));
  return 0;
}
intptr_t W32API ICSendMessage(uintptr_t h, uint32_t message, uintptr_t p1,
                              uintptr_t p2) {
  CC_GUARD;
  struct video *v = find(h);
  int result;
  if (!v)
    return CC_BADHANDLE;
  if(v->external.driver)return cc_driver_send(&v->external,message,p1,p2);
  if (v->kind == kinds[2] &&
      (message == 0x400a || message == 0x400b || message == 0x400c ||
       message == 0x400d || message == 0x400e || message == 0x403e)) {
    /* area3d: Cinepak decompression is Wine 10.0's iccvid DriverProc
     * (wine_iccvid.inc), opened on first use as DRV_OPEN would open it. */
    if (!v->wine) {
      struct cc_icinfo open;
      cc_zero(&open, sizeof(open));
      open.size = sizeof(open);
      open.type = CC_FOUR('v', 'i', 'd', 'c');
      open.handler = kinds[2];
      v->wine = (uintptr_t)cc_wine_cvid_proc(0, h, 3 /* DRV_OPEN */, 0,
                                             (uintptr_t)&open);
      if (!v->wine)
        return -3; /* ICERR_MEMORY */
    }
    intptr_t r = cc_wine_cvid_proc(v->wine, h, message, p1, p2);
    if (message == 0x400c)
      v->begun = r == 0;
    if (message == 0x400e)
      v->begun = 0;
    if (!r && (message == 0x400d || message == 0x403e))
      play_notify("msvfw32.dll", "intro");
    return r;
  }
  if(message==0x5000) {
    if(!p1)return 4;
    if(p2<4)return CC_BADSIZE;
    cc_copy((void *)p1,&v->quality,4);return 4;
  }
  if(message==0x5001) {
    if(!p1){v->quality=7500;return 0;}
    if(p2<4)return CC_BADSIZE;
    uint32_t q;cc_copy(&q,(void *)p1,4);if(q>10000)return CC_BADPARAM;
    v->quality=q;return 4;
  }
  if(message==0x501e || message==0x501f || message==0x5020) {
    if(v->kind==kinds[0])return -1;
    if(!p1)return CC_BADPARAM;
    if(message==0x5020){uint32_t q;cc_copy(&q,(void *)p1,4);if(q>10000)return CC_BADPARAM;v->quality=q;}
    else {uint32_t q=message==0x501e ? 7500 : v->quality;cc_copy((void *)p1,&q,4);}
    return 0;
  }
  if(message==0x4006)return cc_encode_query(v->kind,(void *)p1,(void *)p2);
  if(message==0x4005)return cc_encode_query(v->kind,(void *)p1,(void *)p2) ? 0 : cc_encode_size(v->kind,(void *)p1);
  if(message==0x4004) {
    const struct cc_bitmap *in=(void *)p1;struct cc_bitmap *out=(void *)p2;
    int e=cc_encode_query(v->kind,in,0);if(e)return e;
    unsigned colors=in->bits<=8 ? in->colors && in->colors<=256 ? in->colors : 1u<<in->bits : 0;
    if(!out)return 40+colors*4;
    cc_copy(out,in,40);out->size=40;out->height=in->height<0 ? -in->height : in->height;
    out->compression=v->kind==kinds[0] ? in->bits==4 ? 2 : 1 : v->kind;
    out->bytes=cc_encode_size(v->kind,in);out->colors=colors;
    if(colors)cc_copy((uint8_t *)out+40,(const uint8_t *)in+in->size,colors*4);
    return 0;
  }
  if(message==0x4007) {
    int e=cc_encode_query(v->kind,(void *)p1,(void *)p2);if(!e)v->encoding=1;return e;
  }
  if(message==0x4009){v->encoding=0;return 0;}
  if(message==0x4008) {
    struct cc_compress *c=(void *)p1;
    if(!v->encoding || !c || p2<sizeof(*c) || c->flags&~1u)return CC_BADPARAM;
    uint32_t quality=c->quality==UINT32_MAX ? v->quality : c->quality;
    if(quality>10000)return CC_BADPARAM;
    const uint8_t *source=c->src;uint8_t *quantized=0;
    int e=cc_encode_query(v->kind,c->in,c->out);if(e)return e;
    /* The period codecs' independent block encoders trade colour precision
     * for lower quality. RLE remains lossless. Do not mutate caller pixels. */
    if(quality<10000 && v->kind!=kinds[0] && c->in->bits>=16) {
      uint32_t stride=(((uint32_t)c->in->width*c->in->bits+31)/32)*4;
      uint32_t height=c->in->height<0 ? (uint32_t)-c->in->height : (uint32_t)c->in->height;
      uint32_t bytes=stride*height;
      quantized=HeapAlloc(GetProcessHeap(),0,bytes);if(!quantized)return -3;
      cc_copy(quantized,source,bytes);
      unsigned discard=(10000-quality)*(c->in->bits==16 ? 4u : 7u)/10001;
      if(c->in->bits==16) {
        for(uint32_t y=0;y<height;y++)for(int32_t x=0;x<c->in->width;x++) {
        uint8_t *p=quantized+y*stride+(uint32_t)x*2;
        unsigned pixel=cc_le16(p),mask=(31u<<discard)&31u;
        pixel=(((pixel>>10)&mask)<<10)|(((pixel>>5)&mask)<<5)|(pixel&mask);
        p[0]=(uint8_t)pixel;p[1]=(uint8_t)(pixel>>8);
        }
      }else {
        for(uint32_t y=0;y<height;y++)for(uint32_t x=0;x<(uint32_t)c->in->width*3;x++)
          if(discard) {
            unsigned value=((unsigned)quantized[y*stride+x]+(1u<<(discard-1)))&~((1u<<discard)-1u);
            quantized[y*stride+x]=(uint8_t)(value>255 ? 255 : value);
          }
      }
      source=quantized;
    }
    e=cc_encode(v->kind,c->in,source,c->out,c->dst);
    if(quantized)HeapFree(GetProcessHeap(),0,quantized);
    if(!e){if(c->chunk)*c->chunk=CC_FOUR('0','0','d','c');if(c->index_flags)*c->index_flags=0x10;}
    return e;
  }
  if (message == 0x5002)
    return info(v->kind, (void *)p1, (uint32_t)p2);
  if (message == 0x400b)
    return cc_video_query(v->kind, (void *)p1, (void *)p2);
  if (message == 0x400a) {
    /* ICM_DECOMPRESS_GET_FORMAT: an indexed output format carries the
     * source's colour table after its 40-byte header, and a NULL output asks
     * for that whole size (Wine 10.0 msrle32.c DecompressGetFormat;
     * comctl32's animation control sizes its output BITMAPINFO this way). */
    struct cc_bitmap *in = (void *)p1, *out = (void *)p2;
    if (cc_video_query(v->kind, in, 0))
      return CC_BADFORMAT;
    uint16_t bits = v->kind == kinds[2] ? 24 : (v->kind == kinds[0] ? 8 : in->bits);
    uint32_t colors = bits > 8 ? 0 : in->colors && in->colors <= 256u ? in->colors : 1u << bits;
    if (!out)
      return 40 + colors * 4;
    cc_copy(out, in, 40);
    if (colors)
      cc_copy((uint8_t *)out + 40, (const uint8_t *)in + in->size, colors * 4);
    out->bits = bits;
    out->colors = colors;
    out->compression = 0;
    out->size = 40;
    out->bytes = (((uint32_t)out->width * out->bits + 31) / 32) * 4 *
                 (uint32_t)(out->height < 0 ? -out->height : out->height);
    return 0;
  }
  if (message == 0x400c) {
    result = cc_video_query(v->kind, (void *)p1, (void *)p2);
    if (result)
      return result;
    if (!p2)
      return CC_BADPARAM;
    v->begun = 1;
    return 0;
  }
  if (message == 0x400e) {
    if (v->ctx) {
      HeapFree(GetProcessHeap(), 0, v->ctx);
      v->ctx = 0;
    }
    v->begun = 0;
    return 0;
  }
  if (message == 0x400d) {
    struct cc_decompress *d = (void *)p1;
    if (!v->begun || !d || p2 < sizeof(*d) || d->flags & ~0xf8000000u)
      return CC_BADPARAM;
    if (d->flags & 0x10000000)
      return 0;
    int result=cc_video(v->kind, v->ctx, d->in, d->src, d->out, d->dst);
    if (!result) play_notify("msvfw32.dll","intro");
    return result;
  }
  return -1;
}
int32_t W32API ICGetInfo(uintptr_t h, struct cc_icinfo *out, uint32_t bytes) {
  CC_GUARD;
  return (int32_t)ICSendMessage(h, 0x5002, (uintptr_t)out, bytes);
}
int32_t ICDecompress(uintptr_t h, uint32_t flags, struct cc_bitmap *in,
                     const void *src, struct cc_bitmap *out, void *dst) {
  CC_GUARD;
  struct cc_decompress d = {flags, in, src, out, dst, 0};
  return (int32_t)ICSendMessage(h, 0x400d, (uintptr_t)&d, sizeof(d));
}
int32_t ICCompress(uintptr_t h,uint32_t flags,struct cc_bitmap *out,void *dst,
    struct cc_bitmap *in,const void *src,uint32_t *chunk,uint32_t *index_flags,
    int32_t frame,uint32_t frame_size,uint32_t quality,struct cc_bitmap *previous,void *previous_data)
{
  CC_GUARD;
  struct cc_compress c={flags,out,dst,in,src,chunk,index_flags,frame,frame_size,quality,previous,previous_data};
  return (int32_t)ICSendMessage(h,0x4008,(uintptr_t)&c,sizeof(c));
}
uintptr_t W32API ICLocate(uint32_t type, uint32_t handler, struct cc_bitmap *in,
                          struct cc_bitmap *out, uint32_t mode) {
  CC_GUARD;
  uint32_t i;
  uintptr_t h;
  if (handler) {
    h = ICOpen(type, handler, mode);
    if (h && ICSendMessage(h, (mode==1 || mode==5) ? 0x4006 : 0x400b, (uintptr_t)in, (uintptr_t)out)) {
      ICClose(h);
      h = 0;
    }
    return h;
  }
  for (i = 0; i < 3; i++) {
    h = ICLocate(type, kinds[i], in, out, mode);
    if (h)
      return h;
  }
  for(i=0;i<16;i++)if(foreign_video[i].proc) {
    h=ICLocate(type,foreign_video[i].handler,in,out,mode);
    if(h)return h;
  }
  return 0;
}
#ifdef CC_VIDEO_DRIVER
intptr_t W32API DriverProc(uintptr_t id, uintptr_t driver, uint32_t message,
                           uintptr_t p1, uintptr_t p2) {
  CC_GUARD;
  (void)driver;
  if (message == 1 || message == 2 || message == 5 || message == 6 ||
      message == 7 || message == 8)
    return 1;
  if (message == 3)
    return (intptr_t)ICOpen(CC_FOUR('v', 'i', 'd', 'c'), CC_VIDEO_DRIVER, 2);
  if (message == 4)
    return ICClose(id) == 0;
  return ICSendMessage(id, message, p1, p2);
}
#endif
