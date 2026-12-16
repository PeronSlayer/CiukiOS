/* Sierra-era public GDI helpers. SPDX-License-Identifier: LGPL-2.1-or-later */
#include "internal.h"
#include "paint.h"
#include "../../../apps/libdeskui/dibparse.h"
#include <w32/printing.h>
#include <ciuki/abi.h>
#if defined(_WIN32) && !defined(W32_HOST_MODEL)
__declspec(dllimport) DWORD W32API GetLastError(void);
#else
extern DWORD W32API GetLastError(void);
#endif
extern DWORD w32r_gate(DWORD,DWORD,DWORD,DWORD);
/* USER installs this optional, non-locking sink once at bind time. Never
 * look up a module or take USER while GDI is locked. */
typedef BOOL(W32API *diagnostic_sink)(const char *,const char *);
static diagnostic_sink volatile sink;
static struct gdi_output_batch output;
static BOOL conversion_flush;
BOOL gdi_output_pending;
BOOL W32API w32_gdi_defer_output(void(W32API *emit)(const void *),const void *data,DWORD size) {
  if (!gdi_lock_held()) return 0;
  gdi_output_pending=1;
  /* The zero-payload control hook starts USER's presenter. Diagnostic
   * overflow must never discard that independent publication mechanism. */
  if (!size) {output.after_unlock=emit;return 1;}
  if (size>GDI_OUTPUT_BYTES || output.count==GDI_OUTPUT_MAX) {output.dropped++;return 1;}
  struct gdi_output *r=&output.records[output.count++];
  r->emit=emit;
  w32_copy(r->data.bytes,data,size);
  return 1;
}
void gdi_output_take(struct gdi_output_batch *batch) {
  batch->count=output.count;batch->dropped=output.dropped;
  batch->after_unlock=output.after_unlock;output.after_unlock=0;
  for (unsigned i=0;i<output.count;i++) batch->records[i]=output.records[i];
  output.count=output.dropped=0;gdi_output_pending=conversion_flush=0;
}
struct diagnostic_output { BOOL phase; char text[CIUKI_DEBUG_WRITE_MAX+1]; };
static void W32API emit_diagnostic(const void *data) {
  const struct diagnostic_output *r=data;
  diagnostic_sink hook=__atomic_load_n(&sink,__ATOMIC_ACQUIRE);
  if (hook && hook(r->phase ? 0 : r->text,r->phase ? r->text : 0)) return;
  const struct w32_services *s=w32_get_services();
  if (s && s->diagnostic) s->diagnostic(s->opaque,r->phase ? "gdi-cpu" : "info","gdi32.dll",r->text);
#ifndef W32_HOST_MODEL
  else if (!r->phase) w32r_gate(CIUKI_SYS_DEBUG_WRITE,(DWORD)(uintptr_t)r->text,w32_strlen(r->text),0);
#endif
}
void gdi_output_emit(const struct gdi_output_batch *batch) {
  DWORD saved=GetLastError();
  if (batch->after_unlock) batch->after_unlock(0);
  for (unsigned i=0;i<batch->count;i++) batch->records[i].emit(batch->records[i].data.bytes);
  if (batch->dropped) {
    /* A fixed summary keeps overflow bounded even during serial pressure. */
    const struct diagnostic_output r={.text="[gdi32] diagnostics suppressed"};
    emit_diagnostic(&r);
  }
  SetLastError(saved);
}
void W32API w32_gdi_diagnostic_hook(diagnostic_sink hook) {
  __atomic_store_n(&sink,hook,__ATOMIC_RELEASE);
}
/* A value-only query. No loader, USER lock, wait or logging here. */
BOOL gdi_paint_enabled(void) {
  diagnostic_sink hook=__atomic_load_n(&sink,__ATOMIC_ACQUIRE);
  return hook && hook(0,"paint-active");
}
BOOL gdi_defer_diagnostic(const char *line,const char *phase) {
  if (gdi_lock_held()) {
    struct diagnostic_output r={.phase=!line};
    const char *text=line ? line : phase;
    /* held:* closes the CPU interval at the blit; only the frozen report
     * is drained later. These kernel markers never enter serial output. */
    if (phase && phase[0]=='h' && phase[1]=='e' && phase[2]=='l' && phase[3]=='d' && phase[4]==':') {
      diagnostic_sink hook=__atomic_load_n(&sink,__ATOMIC_ACQUIRE);
      BOOL handled=hook ? hook(0,phase) : 0;
      /* 1: the kernel interval closed, with no report or with USER owning
       * its drain. 2: a report is due on this GDI-only drawing thread. */
      if (handled==1) return 1;
      if (!handled) {
        const struct w32_services *s=w32_get_services();
        if (s && s->diagnostic) s->diagnostic(s->opaque,"gdi-cpu","gdi32.dll",phase);
      }
      if (conversion_flush) return 1;
      conversion_flush=1;
      text="flush";
    }
    unsigned n=0;
    while (text && text[n] && n+1<sizeof(r.text)) {r.text[n]=text[n];n++;}
    r.text[n]=0;
    return w32_gdi_defer_output(emit_diagnostic,&r,sizeof(r));
  }
  diagnostic_sink hook=__atomic_load_n(&sink,__ATOMIC_ACQUIRE);
  return hook && hook(line,phase);
}
/* Private conversion CPU attribution through the existing diagnostic
 * service. The kernel supplies the task's CPU accounting; no clock or
 * counter state is shared between drawing threads here. */
int gdi_conversion_begin(unsigned path) {
  static const char *const names[]={"begin:rows","begin:mono","begin:expand","begin:rop16"};
  const struct w32_services *s=w32_get_services();
  if (path<4 && s && s->diagnostic) s->diagnostic(s->opaque,"gdi-cpu","gdi32.dll",names[path]);
  return (int)path;
}
void gdi_conversion_end(int *path) {
  static const char *const names[]={"end:rows","end:mono","end:expand","end:rop16"};
  static const char *const held[]={"held:rows","held:mono","held:expand","held:rop16"};
  const struct w32_services *s=w32_get_services();
  if ((unsigned)*path<4 && s && s->diagnostic && !gdi_defer_diagnostic(0,held[*path]))
    s->diagnostic(s->opaque,"gdi-cpu","gdi32.dll",names[*path]);
}
HBITMAP W32API CreateDiscardableBitmap(HDC h,int w,int height) {return CreateCompatibleBitmap(h,w,height);}
BOOL W32API FloodFill(HDC h,int x,int y,COLORREF c) {return ExtFloodFill(h,x,y,c,0);}
BOOL W32API GetAspectRatioFilterEx(HDC h,SIZE *p) {
  GDI_GUARD;if(!gdi_dc(h) || !p) return 0;*p=(SIZE){1,1};return 1;
}
BOOL W32API GetBitmapDimensionEx(HBITMAP h,SIZE *p) {
  GDI_GUARD;struct object *o=gdi_object(h,GDI_BITMAP);
  if(!o || !p) return 0;*p=o->u.bitmap.dimension;return 1;
}
BOOL W32API SetBitmapDimensionEx(HBITMAP h,int x,int y,SIZE *old) {
  GDI_GUARD;struct object *o=gdi_object(h,GDI_BITMAP);if(!o) return 0;
  if(old) *old=o->u.bitmap.dimension;o->u.bitmap.dimension=(SIZE){x,y};return 1;
}
LONG W32API SetBitmapBits(HBITMAP h,DWORD count,const void *bits) {
  GDI_GUARD;struct object *o=gdi_object(h,GDI_BITMAP);
  if(!o || !bits) return 0;
  struct w32_dib *b=&o->u.bitmap.dib;
  DWORD row=((b->width*b->bpp+15)/16)*2;
  if(count>row*b->height) count=row*b->height;
  for(DWORD offset=0;offset<count;) {
    DWORD y=offset/row,bytes=count-offset;
    if(bytes>row) bytes=row;
    DWORD to=b->top_down ? y : b->height-1-y;
    w32_copy(b->bits+to*b->pitch,(const uint8_t *)bits+offset,bytes<b->pitch ? bytes : b->pitch);
    offset+=bytes;
  }
  return (LONG)count;
}
HBRUSH W32API CreateDIBPatternBrushPt(const void *packed,unsigned usage) {
  GDI_GUARD;
  if(!packed || usage>1) return 0;
  const BITMAPINFO *info=packed; struct w32_dib src; struct dib_layout layout;
  void *allocation;
  if(!dib_layout_read(packed,UINT32_MAX,usage,&layout) ||
     !gdi_source(0,info,usage,(const uint8_t *)packed+layout.offset,&src,&allocation)) return 0;
  HBRUSH h=CreateSolidBrush(0);struct object *o=gdi_object(h,GDI_BRUSH);if(!o) { gdi_free(allocation,src.size); return 0; }
  struct brush *b=&o->u.brush;b->log.lbStyle=BS_PATTERN;
  b->pattern=(struct w32_dib){.bits=b->pixels,.width=8,.height=8,.pitch=32,.size=256,
      .bpp=32,.top_down=1,.masks={0xff0000,0xff00,0xff}};
  for(int y=0;y<8;y++) for(int x=0;x<8;x++)
    w32_dib_put(&b->pattern,x,y,w32_dib_rgb(&src,x%(int)src.width,y%(int)src.height));
  gdi_free(allocation,src.size);
  return h;
}
BOOL W32API GetColorAdjustment(HDC h,void *out) {
  GDI_GUARD;struct dc *d=gdi_dc(h);if(!d || !out) return 0;
  w32_copy(out,d->s.color_adjustment,24);return 1;
}
BOOL W32API SetColorAdjustment(HDC h,const void *in) {
  GDI_GUARD;struct dc *d=gdi_dc(h);const uint8_t *p=in;
  if(!d || !p || w32_u16(p)!=24 || w32_u16(p+2)>3 || w32_u16(p+4)>8) return 0;
  for(unsigned i=6;i<=10;i+=2) if(w32_u16(p+i)<2500 || w32_u16(p+i)>65000) return 0;
  if(w32_u16(p+12)>4000 || w32_u16(p+14)<6000 || w32_u16(p+14)>10000) return 0;
  for(unsigned i=16;i<24;i+=2) if((int16_t)w32_u16(p+i)<-100 || (int16_t)w32_u16(p+i)>100) return 0;
  w32_copy(d->s.color_adjustment,p,24);return 1;
}
BOOL W32API SetTextJustification(HDC h,int extra,int breaks) {
  GDI_GUARD;struct dc *d=gdi_dc(h);
  if(!d || breaks<0 || extra < -GDI_LIMIT || extra>GDI_LIMIT) return 0;
  d->s.justify_extra=extra;d->s.justify_breaks=breaks;return 1;
}
BOOL W32API UpdateColors(HDC h) {
  GDI_GUARD;struct dc *d=gdi_dc(h);if(!d) return 0;
  RealizePalette(h);struct w32_dib *s=gdi_target_raw(d);
  if(s) gdi_repaint(d,(RECT){0,0,(LONG)s->width,(LONG)s->height});return 1;
}
static uint32_t float_integer(int64_t n) {
  uint32_t sign=n<0 ? 0x80000000u : 0;uint64_t v=n<0 ? (uint64_t)-n : (uint64_t)n;
  if(!v) return 0;
  unsigned k=0;for(uint64_t x=v;x>1;x>>=1) k++;
  uint64_t m=k<=23 ? v<<(23-k) : v>>(k-23);
  return sign|((k+127)<<23)|((uint32_t)m&0x7fffff);
}
BOOL W32API GetCharWidthFloatA(HDC h,unsigned a,unsigned b,float *out) {
  if(!out || b<a || b-a>8191) return 0;
  int *width=gdi_alloc((b-a+1)*sizeof(int));if(!width) return 0;
  BOOL ok=GetCharWidth32A(h,a,b,width);
  if(ok) for(unsigned i=0;i<=b-a;i++) {uint32_t v=float_integer(width[i]);w32_copy(out+i,&v,4);}
  gdi_free(width,(b-a+1)*sizeof(int));return ok;
}
BOOL W32API GetCharABCWidthsFloatA(HDC h,unsigned a,unsigned b,void *out) {
  if(!out || b<a || b-a>8191) return 0;
  ABC *abc=gdi_alloc((b-a+1)*sizeof(ABC));if(!abc) return 0;
  BOOL ok=GetCharABCWidthsA(h,a,b,abc);
  if(ok) for(unsigned i=0;i<=b-a;i++) {
    uint32_t v[3]={float_integer(abc[i].abcA),float_integer(abc[i].abcB),float_integer(abc[i].abcC)};
    w32_copy((uint8_t *)out+i*12,v,12);
  }
  gdi_free(abc,(b-a+1)*sizeof(ABC));return ok;
}
HDC W32API ResetDCA(HDC h,const void *mode) {
  GDI_GUARD;
  struct dc *d=gdi_dc(h);if(!d) return 0;
  if(d->printer)return gdi_printer_reset(h,mode,0);
  return h;
}
HDC W32API ResetDCW(HDC h,const void *mode) {
  GDI_GUARD;struct dc *d=gdi_dc(h);if(!d)return 0;
  return d->printer?gdi_printer_reset(h,mode,1):h;
}
int W32API DrawEscape(HDC h,int escape,int n,const char *in) {
  return ExtEscape(h,escape,n,in,0,0);
}
int W32API Escape(HDC h,int escape,int n,const char *in,void *out) {
  if(escape==1) return EndPage(h);
  if(escape==2) return AbortDoc(h);
  if(escape==11) return EndDoc(h);
  if(escape==9) return SetAbortProc(h,(int(W32API *)(HDC,int))in);
  if(escape==10) {
    if(n<0 || n>32767) return 0;
    char *name=in ? gdi_alloc((unsigned)n+1) : 0;
    if(in && !name) return 0;
    if(name) {w32_copy(name,in,(unsigned)n);name[n]=0;}
    DOCINFOA doc=out ? *(DOCINFOA *)out : (DOCINFOA){.cbSize=sizeof(doc)};
    doc.lpszDocName=name;
    int result=StartDocA(h,&doc);gdi_free(name,(unsigned)n+1);
    return result>0 ? StartPage(h) : result;
  }
  if(escape>=12 && escape<=14) {
    if(!out || !gdi_dc(h)) return 0;
    POINT *p=out;int cap=escape==12 ? 110 : escape==13 ? 112 : 114;
    p->x=GetDeviceCaps(h,cap);p->y=GetDeviceCaps(h,cap+1);return 1;
  }
  if(escape==8 && in && n>=2) {
    unsigned query=n>=4 ? w32_u32(in) : w32_u16(in);
    if(query==1 || query==2 || (query>=8 && query<=14)) return 1;
  }
  return ExtEscape(h,escape,n,in,0,out);
}
int W32API SetAbortProc(HDC h,int(W32API *proc)(HDC,int)) {
  GDI_GUARD;struct dc *d=gdi_dc(h);if(!d) return 0;
  d->abort_proc=proc;return 1;
}
BOOL W32API PlgBlt(HDC h,const POINT *p,HDC source,int sx,int sy,int w,int height,HBITMAP mask,int mx,int my) {
  GDI_GUARD_OP(CIUKI_W32_GDI_MASK);struct dc *d=gdi_dc(h),*s=gdi_dc(source);
  GDI_WRITE(d);
  struct object *m=mask ? gdi_object(mask,GDI_BITMAP) : 0;
  if(!d || !s || !p || w<=0 || height<=0 || w>8192 || height>8192 ||
      sx< -GDI_LIMIT || sx>GDI_LIMIT || sy< -GDI_LIMIT || sy>GDI_LIMIT ||
      mx< -GDI_LIMIT || mx>GDI_LIMIT || my< -GDI_LIMIT || my>GDI_LIMIT ||
      (mask && (!m || m->u.bitmap.dib.bpp!=1))) return 0;
  POINT q[3];w32_copy(q,p,sizeof(q));if(!gdi_transform(d,q,3,0)) return 0;
  int64_t ax=q[1].x-q[0].x,ay=q[1].y-q[0].y,bx=q[2].x-q[0].x,by=q[2].y-q[0].y;
  int64_t det=ax*by-ay*bx;if(!det) return 0;
  RECT r={q[0].x,q[0].y,q[0].x,q[0].y};
  POINT fourth={q[1].x+q[2].x-q[0].x,q[1].y+q[2].y-q[0].y};
  for(unsigned i=0;i<4;i++) {POINT a=i<3 ? q[i] : fourth;
    if(a.x<r.left) r.left=a.x;if(a.x>r.right) r.right=a.x;
    if(a.y<r.top) r.top=a.y;if(a.y>r.bottom) r.bottom=a.y;
  }
  if (gdi_paint.sequence) gdi_paint_raster(d,r,s,0,w,height,SRCCOPY,0);
  struct w32_dib *dst=gdi_target(d),*src=gdi_target(s);
  if(!dst || !src) return 0;
  if(r.left<0) r.left=0;if(r.top<0) r.top=0;
  if(r.right>(LONG)dst->width) r.right=(LONG)dst->width;
  if(r.bottom>(LONG)dst->height) r.bottom=(LONG)dst->height;
  /* Snapshot supports overlapping source/destination surfaces. */
  if((uint64_t)w*height>16u*1024u*1024u) return 0;
  DWORD bytes=(DWORD)w*(DWORD)height*4;
  DWORD *copy=gdi_alloc(bytes);if(!copy) return 0;
  for(int y=0;y<height;y++) for(int x=0;x<w;x++) {
    POINT a={sx+x,sy+y};
    copy[y*w+x]=gdi_transform(s,&a,1,0) && a.x>=0 && a.y>=0 && a.x<(LONG)src->width && a.y<(LONG)src->height ? w32_dib_rgb(src,a.x,a.y) : 0;
  }
  for(int y=r.top;y<r.bottom;y++) for(int x=r.left;x<r.right;x++) {
    int64_t rx=2*(x-q[0].x)+1,ry=2*(y-q[0].y)+1;
    int64_t u=rx*by-ry*bx,v=ax*ry-ay*rx,den=2*det;
    if(den<0) {den=-den;u=-u;v=-v;}
    if(u<0 || v<0 || u>=den || v>=den || !gdi_visible(d,x,y)) continue;
    int xx=(int)(u*w/den),yy=(int)(v*height/den);
    if(m) {
      int maskx=mx+xx,masky=my+yy;
      if(maskx<0 || masky<0 || maskx>=(LONG)m->u.bitmap.dib.width || masky>=(LONG)m->u.bitmap.dib.height || !w32_dib_raw(&m->u.bitmap.dib,maskx,masky)) continue;
    }
    w32_dib_put(dst,x,y,w32_dib_encode(dst,copy[yy*w+xx]));
    gdi_write_pixel(&written,x,y);
  }
  gdi_free(copy,bytes);gdi_damage(d,r);return 1;
}
int W32API EnumObjects(HDC h,int kind,int(W32API *callback)(const void *,intptr_t),intptr_t user) {
  GDI_GUARD;
  if(!gdi_dc(h) || !callback || (kind!=OBJ_PEN && kind!=OBJ_BRUSH)) return 0;
  int result=1;
  if(kind==OBJ_PEN) {
    for(unsigned color=0;color<2;color++) for(unsigned style=0;style<=5;style++) {
      LOGPEN p={style,{1,0},color ? RGB(255,255,255) : 0};
      result=callback(&p,user);if(!result) return 0;
    }
  } else {
    static const COLORREF colors[]={0,0x808080,0xc0c0c0,0xffffff};
    for(unsigned i=0;i<4;i++) {
      LOGBRUSH b={BS_SOLID,colors[i],0};result=callback(&b,user);if(!result) return 0;
    }
    LOGBRUSH b={BS_NULL,0,0};result=callback(&b,user);
  }
  return result;
}
