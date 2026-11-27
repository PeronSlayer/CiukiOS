/* Opt-in process-local GL state census; never grants hardware authority.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "encode.h"
#include "internal.h"
#include "admission.h"
#define CENSUS_BINS 256
struct census_key {
  int stage[2][9]; /* enabled, width, height, min, mag, S/T wrap, env, internal */
  int blend, source, destination, alpha, alpha_func, alpha_ref;
  int depth, depth_func, depth_mask, fog, offset;
  unsigned stencil[8];
  int scissor[5];
  unsigned w_class, uv_class, reason;
  unsigned width, height;
  unsigned depth_bits, stencil_bits, rgb565;
};
struct census_bin {
  struct census_key key;
  uint64_t draws, fragments;
  unsigned w_min, w_max, uv_max;
};
struct gl_census {
  unsigned period, frames, bins, pinned, frame_bad, frame_open, partial;
  uint64_t draws, fragments, refused, hardware_frames, overflow_draws, overflow_fragments, other_calls;
  uint64_t clear_reasons[16];
  uint64_t candidate_batches, candidate_pixel_work, max_batch_work, batch_work;
  uint64_t batch_revision[2];
  unsigned batch_vertices, journal_batches;
  struct sw_state batch_state;
  struct census_bin bin[CENSUS_BINS];
  struct gl_hw_command command;
  struct render3d_request request;
};
enum { C_ADMIT, C_FORMAT, C_SCISSOR, C_MASK, C_FOG, C_OFFSET, C_BLEND, C_TEXTURE, C_SAMPLER,
       C_STAGE, C_W, C_UV, C_MIP, C_STATE, C_PRIMITIVE };
static const char *const reasons[]={"admit","format","scissor","color-mask","fog","offset-range","blend-pair","texture-layout",
  "sampler","stage-env-or-q","w-range","uv-range","mip-gradient","state-or-coverage","non-triangle"};
static unsigned option(void) {
  char value[16]={0};
#if defined(CIUKI_GL_NATIVE)
  /* Native programs opt in through their own environment. */
  const char *text=ciuki_gl_native_option("CIUKI_GL_CENSUS");
  if (!text) return 0;
  unsigned length=0;
  while (length<sizeof(value) && text[length]) length++;
  if (length==sizeof(value)) return 0; /* longer than any valid count */
  for (unsigned i=0;i<length;i++) value[i]=text[i];
#elif defined(W32_HOST_MODEL)
  extern unsigned gl_census_test_option(char *,unsigned) __attribute__((weak));
  if (!gl_census_test_option || !gl_census_test_option(value,sizeof(value))) return 0;
#else
  extern void *W32API GetModuleHandleA(const char *);
  extern void *W32API GetProcAddress(void *,const char *);
  void *module=GetModuleHandleA("kernel32.dll");
  DWORD (W32API *get)(const char *,char *,DWORD)=module ? GetProcAddress(module,"GetEnvironmentVariableA") : 0;
  if (!get || get("CIUKI_GL_CENSUS",value,sizeof(value))>=sizeof(value)) return 0;
#endif
  unsigned n=0;
  for (unsigned i=0;value[i];i++) {
    if (value[i]<'0' || value[i]>'9' || n>1000) return 0;
    n=n*10+(unsigned)(value[i]-'0');
  }
  return n<=10000 ? n : 0;
}
void gl_census_open(struct gl_context *c) {
  unsigned n=option();
  if (!n) return;
  c->census=gl_alloc(sizeof(*c->census));
  if (c->census) c->census->period=n;
}
/* The reference is the fully qualified Savage profile, independent of the
 * installed adapter. The same encoder used by GDI makes the final verdict.
 * fx-q3-savage: that profile is the trusted Savage of the owner decision
 * 2026-11-10 (Mesa's savage driver): wire v4 scissor, textures to the
 * 1024 layout ceiling, GL_CLAMP as clamp-to-edge, any vertex of the wire
 * ranges. The classes below name the first wire rule a refused command
 * breaks; sample-space envelopes are no longer reference rules. */
static unsigned verdict_command(const struct gl_context *context,struct gl_hw_command *g,struct render3d_request *request) {
  const struct sw_state *s=&g->state;
  const struct gl_hw_format format={s->width,s->height,context->depth_bits,
    context->stencil_bits,(unsigned)s->rgb565};
  if (!gl_hw_format_supported(&format)) return C_FORMAT;
  const struct ciuki_r3d_caps caps={.features=R3D_ALL_FEATURES|CIUKI_R3D_SCISSOR,
    .depth_formats=CIUKI_R3D_D16|CIUKI_R3D_D24S8,.color_formats=CIUKI_R3D_ARGB8888|CIUKI_R3D_RGB565,.max_size=1024,.max_width=1024,.max_height=1024,
    .max_vertices=R3D_VERTICES,.texture_units=2,.max_texture_size=1024,.depth_functions=255,
    .alpha_functions=255,.blend_factors=1023,.combine_modes=15,.filters=31,
    .sampling_features=CIUKI_R3D_AFFINE_EXACT|CIUKI_R3D_PROJECTIVE_BILINEAR|CIUKI_R3D_TRUSTED_SAMPLING};
  if (!gl_hw_encode(&caps,g,1,2,0,request)) return C_ADMIT;
  if (g->clear_mask&~(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT|GL_STENCIL_BUFFER_BIT)) return C_STATE;
  struct ciuki_r3d_scissor box;
  if (!gl_hw_scissor_full(s) && !gl_hw_scissor_rect(s,&box)) return C_SCISSOR;
  if (s->color_disabled || s->color2 || s->color_mask!=~0u) return C_MASK;
  if (s->fog) return C_FOG;
  for (unsigned i=0;i<3;i++) if ((int64_t)g->vertices[i].z+s->offset<0 ||
      (int64_t)g->vertices[i].z+s->offset>(s->depth24 ? 16777215 : 65535)) return C_OFFSET;
  int src=gl_r3d_blend(s->sfactor),dst=gl_r3d_blend(s->dfactor);
  if (s->blend && (src<0 || dst<0 || src==R3D_SRC_COLOR || src==R3D_INV_SRC_COLOR ||
      dst==R3D_DST_COLOR || dst==R3D_INV_DST_COLOR)) return C_BLEND;
  for (unsigned u=0;u<2;u++) if (s->unit[u].enabled) {
    const struct sw_texture *t=s->unit[u].texture;
    if (!gl_hw_texture_complete(t) || t->image[0].w>caps.max_texture_size || t->image[0].h>caps.max_texture_size ||
        (!gl_hw_texture_rgb(t->image[0].internal) && !gl_hw_texture_rgba(t->image[0].internal))) return C_TEXTURE;
    if (gl_r3d_combine(s->unit[u].mode)<0 || (u && !s->unit[0].enabled)) return C_STAGE;
    if ((t->wrap_s!=GL_REPEAT && t->wrap_s!=GL_CLAMP_TO_EDGE && t->wrap_s!=GL_CLAMP) ||
        (t->wrap_t!=GL_REPEAT && t->wrap_t!=GL_CLAMP_TO_EDGE && t->wrap_t!=GL_CLAMP) ||
        (t->mag!=GL_LINEAR && t->mag!=GL_NEAREST) ||
        (t->min!=GL_NEAREST && t->min!=GL_LINEAR && t->min!=GL_NEAREST_MIPMAP_NEAREST &&
         t->min!=GL_NEAREST_MIPMAP_LINEAR && t->min!=GL_LINEAR_MIPMAP_NEAREST &&
         t->min!=GL_LINEAR_MIPMAP_LINEAR)) return C_SAMPLER;
    int lo=INT32_MAX,hi=0;
    for (unsigned i=0;i<3;i++) {
      const struct sw_vertex *v=g->vertices+i;
      if (v->qw[u]<1 || v->qw[u]>268435456) return C_W;
      if (u && v->qw[u]!=v->qw[0]) return C_STAGE;
      if (v->qw[u]<lo) lo=v->qw[u];
      if (v->qw[u]>hi) hi=v->qw[u];
      for (unsigned k=0;k<2;k++) {
        int64_t a=(int64_t)v->uv[u][k]*1048576/v->qw[u],b=a-gl_hw_uv_base(g,0,u,k);
        if (b < -16*65536 || b>16*65536) return C_UV;
      }
    }
    if ((int64_t)hi>65536*(int64_t)lo) return C_W;
  }
  return C_STATE;
}
static unsigned verdict(struct gl_context *context) {
  struct gl_census *c=context->census;
  return verdict_command(context,&c->command,&c->request);
}
static unsigned bucket(unsigned n) {
  unsigned b=0;
  while (n>1) { b++; n>>=1; }
  return b;
}
/* Model mandatory production boundaries independently of whether the current
 * adapter has a provider. Candidates are not claimed to have executed. */
static void candidate(struct gl_census *c) {
  const struct gl_hw_command *g=&c->command;
  struct sw_state state=g->state;
  uint64_t revisions[2]={0};
  for (unsigned u=0;u<2;u++) {
    if (g->count && state.unit[u].enabled) revisions[u]=state.unit[u].texture->revision;
    else state.unit[u].texture=0;
  }
  const struct gl_hw_caps caps={.max_vertices=GL_HW_VERTICES,
    .max_pixel_work=4*state.width*state.height};
  uint64_t work=g->count ? gl_hw_triangle_work(g->vertices) : 0;
  if (c->journal_batches==GL_HW_BATCHES) {
    c->batch_vertices=0; c->journal_batches=0;
  }
  if (!g->count || !c->batch_vertices ||
      !gl_hw_batch_room(&caps,c->batch_vertices,c->batch_work,work) ||
      memcmp(&state,&c->batch_state,sizeof(state)) ||
      memcmp(revisions,c->batch_revision,sizeof(revisions))) {
    c->candidate_batches++; c->journal_batches++;
    c->batch_vertices=0; c->batch_work=0; c->batch_state=state;
    memcpy(c->batch_revision,revisions,sizeof(revisions));
  }
  c->batch_vertices+=g->count; c->batch_work+=work;
  c->candidate_pixel_work+=work;
  if (c->batch_work>c->max_batch_work) c->max_batch_work=c->batch_work;
}
void gl_census_clear(struct gl_context *context,unsigned mask) {
  if (!mask) return;
  struct gl_census *c=context->census;
  c->command.state=context->sw; c->command.count=0;
  c->command.clear_mask=mask; c->command.clear_depth=c->command.state.depth24 ? 16777215u : 65535u;
  unsigned reason=verdict(context);
  if (!reason) candidate(c); else c->batch_vertices=0;
  c->clear_reasons[reason]++; c->frame_open=1;
  if (reason) c->frame_bad=1;
}
static uint64_t coverage(const struct sw_state *s,const struct sw_vertex *v) {
  int xmin=v[0].x,xmax=xmin,ymin=v[0].y,ymax=ymin;
  for (unsigned i=1;i<3;i++) {
    if (v[i].x<xmin) xmin=v[i].x;
    if (v[i].x>xmax) xmax=v[i].x;
    if (v[i].y<ymin) ymin=v[i].y;
    if (v[i].y>ymax) ymax=v[i].y;
  }
  int left=xmin<0 ? 0 : xmin/16,right=(xmax+15)/16;
  int bottom=ymin<0 ? 0 : ymin/16,top=(ymax+15)/16;
  if (right>(int)s->width) right=s->width;
  if (top>(int)s->height) top=s->height;
  int64_t area=(int64_t)(v[1].x-v[0].x)*(v[2].y-v[0].y)-(int64_t)(v[1].y-v[0].y)*(v[2].x-v[0].x);
  uint64_t n=0;
  for (int y=bottom;y<top;y++) for (int x=left;x<right;x++) {
    bool inside=area!=0;
    for (unsigned i=0;i<3;i++) {
      const struct sw_vertex *a=v+(i+1)%3,*b=v+(i+2)%3;
      if (area<0) { const struct sw_vertex *t=a; a=b; b=t; }
      int64_t w=(int64_t)(b->x-a->x)*(y*16+8-a->y)-(int64_t)(b->y-a->y)*(x*16+8-a->x);
      /* Bottom-left GL convention, equivalent to the target's top-left rule. */
      if (w<0 || (!w && !(b->y<a->y || (b->y==a->y && b->x<a->x)))) inside=false;
    }
    n+=inside;
  }
  return n;
}
void gl_census_draw(struct gl_context *context,const struct sw_vertex *v) {
  struct gl_census *c=context->census;
  struct census_key key={0};
  const struct sw_state *s=&context->sw;
  c->command.state=*s; c->command.count=3; c->command.clear_mask=0;
  memcpy(c->command.vertices,v,3*sizeof(*v));
  key.reason=verdict(context);
  if (!key.reason) candidate(c); else c->batch_vertices=0;
  key.blend=s->blend; key.source=s->sfactor; key.destination=s->dfactor;
  key.width=s->width; key.height=s->height;
  key.depth_bits=context->depth_bits; key.stencil_bits=context->stencil_bits; key.rgb565=s->rgb565;
  key.alpha=s->alpha_test; key.alpha_func=s->alpha_func; key.alpha_ref=s->alpha_ref;
  key.depth=s->depth_test; key.depth_func=s->depth_func; key.depth_mask=s->depth_write;
  key.stencil[0]=s->stencil_test; key.stencil[1]=s->stencil_func;
  key.stencil[2]=(unsigned)s->stencil_ref&255; key.stencil[3]=s->stencil_mask&255;
  key.stencil[4]=s->stencil_write_mask&255; key.stencil[5]=s->stencil_fail;
  key.stencil[6]=s->stencil_zfail; key.stencil[7]=s->stencil_zpass;
  key.fog=s->fog; key.offset=s->offset;
  key.scissor[0]=s->scissor;
  for (unsigned i=0;i<4;i++) key.scissor[i+1]=s->box[i];
  unsigned wmin=UINT32_MAX,wmax=0,uvmax=0;
  for (unsigned u=0;u<2;u++) if (s->unit[u].enabled) {
    const struct sw_texture *t=s->unit[u].texture;
    int *k=key.stage[u]; k[0]=1; k[7]=s->unit[u].mode;
    if (t) { k[1]=t->image[0].w; k[2]=t->image[0].h; k[3]=t->min; k[4]=t->mag; k[5]=t->wrap_s; k[6]=t->wrap_t; k[8]=t->image[0].internal; }
    for (unsigned i=0;i<3;i++) {
      unsigned w=v[i].qw[u]>0 ? (unsigned)v[i].qw[u] : 0;
      if (w<wmin) wmin=w;
      if (w>wmax) wmax=w;
      for (unsigned a=0;a<2;a++) if (w) {
        int64_t q=(int64_t)v[i].uv[u][a]*1048576/(int64_t)w;
        uint64_t mag=q<0 ? (uint64_t)-q : (uint64_t)q;
        unsigned m=mag>UINT32_MAX ? UINT32_MAX : (unsigned)mag;
        if (m>uvmax) uvmax=m;
      }
    }
  }
  if (wmin==UINT32_MAX) wmin=0;
  key.w_class=bucket(wmin)*32+bucket(wmax); key.uv_class=bucket(uvmax);
  uint64_t fragments=coverage(s,v);
  c->draws++; c->fragments+=fragments; c->frame_open=1;
  if (key.reason) { c->refused++; c->frame_bad=1; }
  unsigned index=0;
  while (index<c->bins && memcmp(&key,&c->bin[index].key,sizeof(key))) index++;
  if (index==CENSUS_BINS) { c->overflow_draws++; c->overflow_fragments+=fragments; return; }
  struct census_bin *b=&c->bin[index];
  if (index==c->bins) { c->bins++; b->key=key; b->w_min=wmin; }
  b->draws++; b->fragments+=fragments;
  if (wmin<b->w_min) b->w_min=wmin;
  if (wmax>b->w_max) b->w_max=wmax;
  if (uvmax>b->uv_max) b->uv_max=uvmax;
}
/* Bounded decimal log builder, also usable by the freestanding PE recipe. */
struct census_line { char data[768]; unsigned used; };
static void word(struct census_line *l,const char *s) {
  while (*s && l->used+1<sizeof(l->data)) l->data[l->used++]=*s++;
  l->data[l->used]=0;
}
static void number(struct census_line *l,uint64_t n) {
  char text[24]; unsigned used=0;
  do { text[used++]=(char)('0'+n%10); n/=10; } while (n);
  while (used) { char s[2]={text[--used],0}; word(l,s); }
}
static void field(struct census_line *l,const char *s,uint64_t n) { word(l,s); number(l,n); }
static void integer(struct census_line *l,int n) {
  if (n<0) word(l,"-");
  number(l,n<0 ? (uint64_t)-(int64_t)n : (unsigned)n);
}
void gl_debug_write(const char *line,unsigned bytes) {
#if defined(CIUKI_GL_NATIVE)
  ciuki_gl_native_log(line,bytes);
#elif defined(W32_HOST_MODEL)
  const struct w32_services *s=w32_get_services();
  if (s->diagnostic) s->diagnostic(s->opaque,"info","opengl32.dll",line);
  (void)bytes;
#else
  /* Same bounded user debug sink as WinMM; W32_DIAGNOSTIC intentionally
   * filters informational text. Never change that protected boundary. */
  int result;
  __asm__ volatile("int $0x80" : "=a"(result) : "a"(CIUKI_SYS_DEBUG_WRITE),
    "b"((uintptr_t)line),"c"(bytes) : "memory","cc");
  (void)result;
#endif
}
/* fx-t34: where the render3d context was lost (backend.c line), the
 * provider's code and whether software takes over for good. */
void gl_hw_loss_record(const struct gl_context *c, unsigned line, int code, int permanent) {
  struct census_line l={0};
  word(&l,"[gl] hardware lost");
  field(&l," c=",(uintptr_t)c->handle);
  field(&l," site=",line);
  word(&l," code="); if (code<0) { word(&l,"-"); field(&l,"",(uintptr_t)(unsigned)-code); } else field(&l,"",(uintptr_t)code);
  field(&l," permanent=",(uintptr_t)permanent);
  field(&l," width=",c->sw.width); field(&l," height=",c->sw.height);
  word(&l,"\n"); gl_debug_write(l.data,l.used);
}
void gl_wgl_record(const char *phase, const char *reason, HDC dc, HGLRC rc, unsigned result) {
  struct census_line l={0};
  word(&l,"[gl] wgl phase="); word(&l,phase);
  word(&l," reason="); word(&l,reason);
  field(&l," dc=",dc); field(&l," c=",rc); field(&l," result=",result);
  word(&l,"\n"); gl_debug_write(l.data,l.used);
}
void gl_sw_record(const struct gl_context *c, int closing) {
  struct census_line l={0};
  const char *worker=c->sw.cpu==SW_CPU_PACKED ? "mmx-sse1" : "scalar";
  if (!closing) {
    /* Selection only; close/presenter counters prove actual execution.
     * Emit once at creation and again only when the selection changes. */
    word(&l,"[gl] path="); word(&l,c->path_hardware ? "render3d" : worker);
    word(&l," phase=select reason="); word(&l,c->path_reason ? c->path_reason : "unprepared");
    field(&l," c=",(uintptr_t)c->handle);
    field(&l," caps=",c->sw.cpu);
    field(&l," width=",c->sw.width); field(&l," height=",c->sw.height);
    field(&l," depth=",c->depth_bits); field(&l," stencil=",c->stencil_bits);
    word(&l,"\n"); gl_debug_write(l.data,l.used);
    return;
  }
  word(&l,"GL_SW phase=close");
  field(&l," c=",(uintptr_t)c->handle);
  field(&l," caps=",c->sw.cpu);
  word(&l," worker="); word(&l,worker);
  field(&l," packed_draws=",c->sw_statistics.packed_draws);
  field(&l," scalar_draws=",c->sw_statistics.scalar_draws);
  word(&l,"\n"); gl_debug_write(l.data,l.used);
}
/* fx-t31 (owner directive: no silent software fallback). The first draw or
 * clear that a hardware context's provider refuses is recorded once, with
 * the census class of the command under the fully qualified profile: a
 * class name when the command is outside the hardware subset for any
 * adapter, "device-caps" when the profile admits it and only this adapter's
 * qualification (the kernel's [3d] precision/attachment/fullsize records)
 * refused it, "texture-upload" when the texture could not be made resident.
 * Later refusals of the same context are counted (refusals=) and summarized
 * by the f7-14 completion record, never logged one by one. */
void gl_hw_refusal_record(struct gl_context *c,unsigned mask,const struct sw_vertex *v,const char *what) {
  struct gl_hw_command *g=gl_alloc(sizeof(*g));
  struct render3d_request *r=gl_alloc(sizeof(*r));
  const char *reason=what;
  if (!reason && g && r) {
    g->state=c->sw; g->clear_mask=mask; g->count=v ? 3 : 0;
    g->clear_depth=c->sw.depth24 ? 16777215u : 65535u;
    if (v) memcpy(g->vertices,v,3*sizeof(*v));
    unsigned n=verdict_command(c,g,r);
    reason=n ? reasons[n] : "device-caps";
  }
  struct census_line l={0};
  word(&l,"[gl] path=render3d phase=refusal reason="); word(&l,reason ? reason : "unknown");
  field(&l," c=",(uintptr_t)c->handle);
  field(&l," hardware_draws=",c->hardware_draws); field(&l," refusals=",c->refusals);
  field(&l," width=",c->sw.width); field(&l," height=",c->sw.height);
  field(&l," depth=",c->depth_bits); field(&l," stencil=",c->stencil_bits); field(&l," rgb565=",c->sw.rgb565);
  field(&l," textured=",c->sw.unit[0].enabled+(c->sw.unit[1].enabled ? 2u : 0u));
  word(&l,"\n"); gl_debug_write(l.data,l.used);
  if (g) gl_dealloc(g);
  if (r) gl_dealloc(r);
}
static void hex(struct census_line *l,const char *s,uint32_t n) {
  word(l,s);
  char text[9]; unsigned used=0;
  do { text[used++]="0123456789abcdef"[n&15]; n>>=4; } while (n);
  while (used) { char d[2]={text[--used],0}; word(l,d); }
}
/* fx-gl-fallback: milliseconds for the once-per-second records; zero when
 * the platform has no clock (the caller then counts frames instead). */
uint64_t gl_now_ms(void) {
#if defined(CIUKI_GL_NATIVE)
  extern uint64_t ciuki_gl_native_now_ms(void);
  return ciuki_gl_native_now_ms();
#elif defined(W32_HOST_MODEL)
  extern uint64_t gl_test_now_ms(void) __attribute__((weak));
  return gl_test_now_ms ? gl_test_now_ms() : 0;
#else
  extern void *W32API GetModuleHandleA(const char *);
  extern void *W32API GetProcAddress(void *,const char *);
  static DWORD (W32API *tick)(void);
  static unsigned bound;
  if (!bound) {
    bound=1;
    void *module=GetModuleHandleA("kernel32.dll");
    if (module) tick=GetProcAddress(module,"GetTickCount");
  }
  /* GetTickCount wraps after 49.7 days; differences of the low 32 bits stay
   * exact, and zero is reserved for "no clock". */
  static uint64_t high; static DWORD last;
  if (!tick) return 0;
  DWORD t=tick();
  if (t<last) high+=(uint64_t)1<<32;
  last=t;
  return (high|t)+1;
#endif
}
/* fx-glqual: the pause between two admission queries of a selection point
 * (backend.c query_admitted). The host model's clock advances in its hook. */
void gl_pause_ms(unsigned ms) {
#if defined(CIUKI_GL_NATIVE)
  extern void ciuki_gl_native_pause_ms(unsigned);
  ciuki_gl_native_pause_ms(ms);
#elif defined(W32_HOST_MODEL)
  extern void gl_test_pause_ms(unsigned) __attribute__((weak));
  if (gl_test_pause_ms) gl_test_pause_ms(ms);
#else
  extern void *W32API GetModuleHandleA(const char *);
  extern void *W32API GetProcAddress(void *,const char *);
  static void (W32API *sleep)(DWORD);
  static unsigned bound;
  if (!bound) {
    bound=1;
    void *module=GetModuleHandleA("kernel32.dll");
    if (module) sleep=(void (W32API *)(DWORD))GetProcAddress(module,"Sleep");
  }
  if (sleep) sleep(ms);
#endif
}
/* fx-glqual: a selection point that had to ask again because the mode's 3D
 * admission was still in progress says how it ended (qualified, unqualified,
 * busy or timeout: the bound expired), after how many queries and how long.
 * One bounded line per selection point that waited; never on the frame path. */
void gl_hw_admission_record(const struct gl_context *c,const char *result,unsigned attempts,uint64_t waited_ms) {
  struct census_line l={0};
  word(&l,"[gl] admission phase=wait result="); word(&l,result);
  field(&l," attempts=",attempts);
  field(&l," waited_ms=",(uintptr_t)(waited_ms>0xffffffffu ? 0xffffffffu : (uint32_t)waited_ms));
  field(&l," c=",(uintptr_t)c->handle);
  field(&l," width=",c->sw.width); field(&l," height=",c->sw.height);
  field(&l," depth=",c->depth_bits); field(&l," stencil=",c->stencil_bits);
  word(&l,"\n"); gl_debug_write(l.data,l.used);
}
/* fx-gl-fallback (owner directive: no silent software fallback). One line
 * per distinct refused state per context: enables (flags), blend factors,
 * alpha and depth functions, colour mask, and per texture unit its size,
 * internal format, MIN/MAG filters, S/T wraps and environment. The census
 * class names the first encoder rule under the fully qualified reference
 * profile; "device-caps" means only this adapter's capabilities refused it.
 * Signatures are kept per HGLRC; past 32 they are counted, not logged. */
void gl_hw_refused_state_record(struct gl_context *c,unsigned mask,const struct sw_vertex *v,const char *what) {
  const struct sw_state *s=&c->sw;
  unsigned flags=(s->depth_test ? 1u : 0)|(s->depth_write ? 2u : 0)|(s->alpha_test ? 4u : 0)|
    (s->blend ? 8u : 0)|(s->fog ? 16u : 0)|(s->stencil_test ? 32u : 0)|(s->scissor ? 64u : 0)|
    (s->unit[0].enabled ? 128u : 0)|(s->unit[1].enabled ? 256u : 0)|(s->color_mask!=~0u ? 512u : 0)|
    (s->offset ? 1024u : 0)|(s->rgb565 ? 2048u : 0)|(s->depth24 ? 4096u : 0)|(s->color2 ? 8192u : 0)|
    (s->color_disabled ? 16384u : 0)|(v ? 0 : 32768u);
  uint32_t sig=2166136261u;
#define MIX(x) (sig=(sig^(uint32_t)(x))*16777619u)
  /* Only the state that applies: a disabled test keeps its old function. */
  MIX(flags); MIX(v ? 0 : mask); MIX(s->color_mask);
  if (s->blend) { MIX(s->sfactor); MIX(s->dfactor); }
  if (s->alpha_test) { MIX(s->alpha_func); MIX(s->alpha_ref); }
  if (s->depth_test) MIX(s->depth_func);
  for (unsigned u=0;u<2;u++) if (v && s->unit[u].enabled && s->unit[u].texture) {
    const struct sw_texture *t=s->unit[u].texture;
    MIX(t->image[0].w); MIX(t->image[0].h); MIX(t->image[0].internal); MIX(t->min); MIX(t->mag);
    MIX(t->wrap_s); MIX(t->wrap_t); MIX(s->unit[u].mode);
  }
  const char *reason=what;
  if (!reason && v && s->offset) {
    int64_t zmax=s->depth24 ? 16777215 : 65535;
    for (unsigned i=0;i<3;i++) if ((int64_t)v[i].z+s->offset<0 || (int64_t)v[i].z+s->offset>zmax) reason=reasons[C_OFFSET];
  }
  struct gl_hw_command *g=0; struct render3d_request *r=0;
  if (!reason) {
    g=gl_alloc(sizeof(*g)); r=gl_alloc(sizeof(*r));
    if (g && r) {
      g->state=*s; g->clear_mask=mask; g->count=v ? 3 : 0;
      g->clear_depth=s->depth24 ? 16777215u : 65535u;
      if (v) memcpy(g->vertices,v,3*sizeof(*v));
      unsigned n=verdict_command(c,g,r);
      reason=n ? reasons[n] : "device-caps";
    }
    gl_dealloc(g); gl_dealloc(r);
  }
  if (!reason) reason="unknown";
  for (const char *p=reason;*p;p++) MIX(*p);
#undef MIX
  for (unsigned i=0;i<c->refused_states && i<32;i++) if (c->refused_state[i]==sig) return;
  if (c->refused_states>=32) { c->refused_states_unlogged++; return; }
  c->refused_state[c->refused_states++]=sig;
  struct census_line l={0};
  word(&l,"[gl] refused state");
  field(&l," c=",(uintptr_t)c->handle); field(&l," n=",c->refused_states);
  word(&l," reason="); word(&l,reason); word(&l,v ? " draw" : " clear");
  hex(&l," flags=",flags);
  if (!v) hex(&l," mask=",mask);
  if (s->blend) { hex(&l," blend=",(uint32_t)s->sfactor); hex(&l,"/",(uint32_t)s->dfactor); }
  if (s->alpha_test) { hex(&l," alpha=",(uint32_t)s->alpha_func); field(&l,"/",(uint64_t)(unsigned)s->alpha_ref); }
  if (s->depth_test) hex(&l," depth=",(uint32_t)s->depth_func);
  if (s->color_mask!=~0u) hex(&l," cmask=",s->color_mask);
  for (unsigned u=0;v && u<2;u++) if (s->unit[u].enabled && s->unit[u].texture) {
    const struct sw_texture *t=s->unit[u].texture;
    word(&l,u ? " t1=" : " t0="); number(&l,t->image[0].w); word(&l,"x"); number(&l,t->image[0].h);
    hex(&l," i=",(uint32_t)t->image[0].internal);
    hex(&l," f=",(uint32_t)t->min); hex(&l,"/",(uint32_t)t->mag);
    hex(&l," w=",(uint32_t)t->wrap_s); hex(&l,"/",(uint32_t)t->wrap_t);
    hex(&l," e=",(uint32_t)s->unit[u].mode);
  }
  field(&l," w=",s->width); field(&l," h=",s->height);
  word(&l,"\n"); gl_debug_write(l.data,l.used);
}
/* fx-gl-fallback: once per second while a context runs, how many draws the
 * provider executed (hw) and how many ran on the CPU (cpu), of which refused
 * states (refused) with their hardware-to-CPU switches (switches), and the
 * frames that ran whole on the CPU by hysteresis (cpu_frames). */
void gl_hw_draw_record(struct gl_context *c,uint64_t ms,const uint64_t d[5]) {
  struct census_line l={0};
  word(&l,"[gl] draws");
  field(&l," c=",(uintptr_t)c->handle); field(&l," ms=",ms); field(&l," frames=",c->window_frames);
  field(&l," hw=",d[0]); field(&l," cpu=",d[1]); field(&l," refused=",d[2]);
  field(&l," switches=",d[3]); field(&l," cpu_frames=",d[4]);
  field(&l," states=",c->refused_states+c->refused_states_unlogged);
  field(&l," hardware=",(uint64_t)gl_hw_active(c)); field(&l," failed=",c->hardware_failed);
  /* fx-q3-savage: reopened back-pressure losses and the provider's
   * bounded retries (process total). */
  field(&l," losses=",c->losses); field(&l," waits=",gl_hw_waits());
  word(&l,"\n"); gl_debug_write(l.data,l.used);
}
/* The hysteresis switch to whole CPU frames, at most once per second. */
void gl_hw_frame_record(struct gl_context *c,uint64_t hardware,uint64_t refused,uint64_t switches) {
  uint64_t now=gl_now_ms();
  if (now && c->frame_log_ms && now-c->frame_log_ms<1000) return;
  c->frame_log_ms=now ? now : 1;
  struct census_line l={0};
  word(&l,"[gl] cpu frames");
  field(&l," c=",(uintptr_t)c->handle); field(&l," frames=",c->cpu_frames);
  field(&l," hw=",hardware); field(&l," refused=",refused); field(&l," switches=",switches);
  word(&l,"\n"); gl_debug_write(l.data,l.used);
}
static void emit(const struct gl_context *context,struct census_line *l) {
  static unsigned serial;
  unsigned record=++serial,offset=0,index=0;
  do {
    struct census_line part={0}; word(&part,"GL_CENSUS_PART");
    field(&part," c=",context->handle); field(&part," r=",record); field(&part," p=",index++);
    word(&part," end="); unsigned end_at=part.used; word(&part,"0 data=");
    unsigned n=l->used-offset,cap=CIUKI_DEBUG_WRITE_MAX-part.used;
    if (n>cap) n=cap;
    part.data[end_at]=offset+n==l->used ? '1' : '0';
    memcpy(part.data+part.used,l->data+offset,n); part.used+=n; part.data[part.used]=0;
    gl_debug_write(part.data,part.used); offset+=n;
  } while (offset<l->used);
}
static void flush(struct gl_context *context) {
  struct gl_census *c=context->census;
  struct census_line l={0}; word(&l,"GL_CENSUS version=1 reference=qualified-3d");
  field(&l," frame=",context->frames+c->partial); field(&l," frames=",c->frames); field(&l," draws=",c->draws);
  field(&l," coverage_fragments=",c->fragments); field(&l," refused=",c->refused);
  field(&l," hardware_frames=",c->hardware_frames); field(&l," context_hw=",!c->pinned);
  field(&l," other_calls=",c->other_calls);
  field(&l," width=",context->sw.width); field(&l," height=",context->sw.height);
  field(&l," framebuffer=",context->depth_bits); field(&l,",",context->stencil_bits); field(&l,",",context->sw.rgb565);
  field(&l," partial=",c->partial);
  field(&l," candidate_batches=",c->candidate_batches);
  field(&l," candidate_pixel_work=",c->candidate_pixel_work);
  field(&l," max_batch_work=",c->max_batch_work);
  field(&l," overflow_draws=",c->overflow_draws); field(&l," overflow_fragments=",c->overflow_fragments); emit(context,&l);
  for (unsigned i=0;i<sizeof(reasons)/sizeof(reasons[0]);i++) if (c->clear_reasons[i]) {
    l=(struct census_line){0}; word(&l,"GL_CENSUS_CLEAR verdict="); word(&l,reasons[i]);
    field(&l," calls=",c->clear_reasons[i]); emit(context,&l);
  }
  for (unsigned i=0;i<c->bins;i++) {
    const struct census_bin *b=c->bin+i; const struct census_key *k=&b->key;
    l=(struct census_line){0}; word(&l,"GL_CENSUS_CLASS verdict="); word(&l,reasons[k->reason]);
    field(&l," draws=",b->draws); field(&l," coverage_fragments=",b->fragments);
    field(&l," size=",k->width); field(&l,",",k->height);
    field(&l," framebuffer=",k->depth_bits); field(&l,",",k->stencil_bits); field(&l,",",k->rgb565);
    for (unsigned u=0;u<2;u++) {
      word(&l,u ? " stage1=" : " stage0=");
      for (unsigned j=0;j<9;j++) { if (j) word(&l,","); number(&l,(unsigned)k->stage[u][j]); }
    }
    field(&l," blend=",k->blend); field(&l,",",(unsigned)k->source); field(&l,",",(unsigned)k->destination);
    field(&l," alpha=",k->alpha); field(&l,",",(unsigned)k->alpha_func); field(&l,",",(unsigned)k->alpha_ref);
    field(&l," depth=",k->depth); field(&l,",",(unsigned)k->depth_func); field(&l,",",(unsigned)k->depth_mask);
    word(&l," scissor=");
    for (unsigned j=0;j<5;j++) { if (j) word(&l,","); integer(&l,k->scissor[j]); }
    field(&l," fog=",k->fog); word(&l," offset="); integer(&l,k->offset);
    field(&l," w_q20=",b->w_min); field(&l,",",b->w_max); field(&l," uv_abs_q16=",b->uv_max);
    word(&l," stencil=");
    for (unsigned j=0;j<8;j++) { if (j) word(&l,","); number(&l,k->stencil[j]); }
    emit(context,&l);
  }
  c->frames=c->bins=0; c->draws=c->fragments=c->refused=c->hardware_frames=0;
  c->overflow_draws=c->overflow_fragments=0; memset(c->bin,0,sizeof(c->bin));
  c->other_calls=0;
  c->candidate_batches=c->candidate_pixel_work=c->max_batch_work=0;
  c->partial=0;
  memset(c->clear_reasons,0,sizeof(c->clear_reasons));
}
void gl_census_frame(struct gl_context *context) {
  struct gl_census *c=context->census;
  c->pinned|=c->frame_bad; c->hardware_frames+=!c->pinned;
  c->frame_bad=c->frame_open=0;
  c->batch_vertices=c->journal_batches=0;
  if (++c->frames==c->period) flush(context);
}
void gl_census_other(struct gl_context *context) {
  /* Non-triangle operations cannot be qualified by a triangle state census. */
  context->census->frame_bad=1; context->census->frame_open=1;
  context->census->other_calls++;
  context->census->batch_vertices=0;
}
/* fx-exitq3b: the process-termination detach writes the census of a
 * context still open, and frees nothing. */
void gl_census_exit(struct gl_context *context) {
  struct gl_census *c=context->census;
  if (!c) return;
  if (c->frame_open) { c->partial=1; gl_census_frame(context); }
  if (c->frames) flush(context);
}
void gl_census_close(struct gl_context *context) {
  gl_sw_record(context, 1);
  if (!context->census) return;
  gl_census_exit(context);
  gl_dealloc(context->census); context->census=0;
}
