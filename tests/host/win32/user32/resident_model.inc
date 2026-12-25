/* Independent native VRAM transport for production USER/GDI window tests. */
#include <errno.h>
static void (*resident_model_observe)(void); /* Every visible write, not only SHOW. */
static unsigned resident_model_slow_read_ns;
static uint64_t resident_model_read_bytes;
static BOOL resident_model_raster,resident_model_raster_audit;
static unsigned resident_model_raster_ops;
static BOOL resident_model_enabled,resident_model_refuse_offscreen,resident_model_refuse_primary;
/* fx-hlreturn: a 3D client owns the card (display_present.c resident_gpu_opens,
 * or a family without resident storage): every request is EOPNOTSUPP. */
static BOOL resident_model_gpu;
static DWORD resident_model_bpp, resident_model_shown, resident_model_serial;
static unsigned resident_model_reads, resident_model_writes, resident_model_copies, resident_model_fills;
static uint64_t resident_model_fill_px; /* fx-hlquit: pixels filled */
/* fx-hlblack: USER's one-pixel handle probe (display.c resident_handle_lost)
 * is not a window or screen readback; it is counted on its own. */
static unsigned resident_model_probes;
static BOOL resident_model_composing;
static unsigned resident_model_refused;
static unsigned resident_model_offscreen_refused; /* fx-hlmenu3 round 2: offscreen CREATEs refused (never reset) */
static DWORD resident_model_error;
static DWORD resident_model_error_id;
static DWORD resident_model_fail_operation, resident_model_fail_nth;
static DWORD resident_model_race_target,resident_model_race_source,resident_model_race_token,resident_model_race_generation;
static unsigned resident_model_stale_proofs,resident_model_stale_shows;
static struct resident_model_surface {
  DWORD id,width,height,pitch;
  uint8_t *pixels;
} resident_model_surfaces[32];
static struct resident_model_surface *resident_model_find(DWORD id) {
  for (unsigned i=0;i<32;i++) if (id && resident_model_surfaces[i].id==id) return &resident_model_surfaces[i];
  return 0;
}
static void resident_model_reset(void) {
  for (unsigned i=0;i<32;i++) free(resident_model_surfaces[i].pixels);
  memset(resident_model_surfaces,0,sizeof(resident_model_surfaces));
  resident_model_shown=resident_model_reads=resident_model_writes=resident_model_copies=resident_model_fills=resident_model_probes=0;resident_model_fill_px=0;
  resident_model_refuse_offscreen=resident_model_refuse_primary=0;resident_model_composing=0;resident_model_refused=0;resident_model_race_target=resident_model_race_source=0;resident_model_stale_proofs=resident_model_stale_shows=0;resident_model_gpu=0;
  resident_model_fail_operation=resident_model_fail_nth=0;
}
/* display_present.c resident_forget (composition by the desktop, a cache
 * epoch change, a 3D takeover): every handle and VRAM image is gone; ids are
 * never reused. */
static void resident_model_forget(void) {
  for (unsigned i=0;i<32;i++) free(resident_model_surfaces[i].pixels);
  memset(resident_model_surfaces,0,sizeof(resident_model_surfaces));
  resident_model_shown=0;
}
/* fx-hlblack2: display_present.c compose(first): resident_forget, then every
 * request of the holder is refused by admission (EAGAIN) until the desktop
 * returns the screen. The harness gate answers FRAME the same way. */
static void resident_model_compose(BOOL first) {
  if (first) resident_model_forget();
  resident_model_composing=first;
}
static DWORD resident_model_call(struct ciuki_present2d *q) {
  unsigned bytes=resident_model_bpp/8;
  if (resident_model_raster && (q->operation==CIUKI_PRESENT2D_WRITE || q->operation==CIUKI_PRESENT2D_READ ||
      q->operation==CIUKI_PRESENT2D_FILL || q->operation==CIUKI_PRESENT2D_COPY)) resident_model_raster_ops++;
  if (q->operation==CIUKI_PRESENT2D_READ && q->width*q->height>1) {
    uint64_t n=(uint64_t)q->width*q->height*bytes;
    resident_model_read_bytes+=n;
    if (resident_model_slow_read_ns) {
      uint64_t ns=n*resident_model_slow_read_ns;
      struct timespec delay={(time_t)(ns/1000000000ull),(long)(ns%1000000000ull)};
      while (nanosleep(&delay,&delay) && errno==EINTR) {}
    }
  }
  if (resident_model_fail_nth && q->operation==resident_model_fail_operation &&
      !--resident_model_fail_nth) return 11;
  if (resident_model_gpu) return 95;
  if (resident_model_composing) { resident_model_refused++;return 11; }
  if (q->primary && q->primary!=resident_model_surfaces[0].id) {
    resident_model_stale_proofs++;resident_model_stale_shows+=q->operation==CIUKI_PRESENT2D_SHOW;return 11;
  }
  if (resident_model_error && (!resident_model_error_id || q->id==resident_model_error_id)) {
    DWORD e=resident_model_error;resident_model_error=resident_model_error_id=0;return e;
  }
  if (q->operation==CIUKI_PRESENT2D_CREATE) {
    if (q->source && resident_model_refuse_offscreen) { resident_model_offscreen_refused++;return 12; } /* fx-hlmenu3 round 2: counted */
    /* fbdev_resident_info while the accelerator is still initialising. */
    if (!q->source && resident_model_refuse_primary) return 16;
    unsigned i=q->source ? 1 : 0;
    if (!q->source && resident_model_surfaces[0].id) { q->id=resident_model_surfaces[0].id;return 0; }
    while (i<32 && resident_model_surfaces[i].id) i++;
    if (i==32) return 12;
    struct resident_model_surface *s=&resident_model_surfaces[i];
    *s=(struct resident_model_surface){++resident_model_serial,q->width,q->height,q->width*bytes,0};
    s->pixels=calloc(s->pitch,s->height);CHECK(s->pixels);
    q->id=s->id;q->pitch=s->pitch;return 0;
  }
  struct resident_model_surface *s=resident_model_find(q->id);
  if (!s) return 13;
  if (q->operation==CIUKI_PRESENT2D_DESTROY) {
    if (s!=resident_model_surfaces) { free(s->pixels);*s=(struct resident_model_surface){0}; }
    return 0;
  }
  if (q->x<0 || q->y<0 || q->width>s->width-(DWORD)q->x || q->height>s->height-(DWORD)q->y) return 22;
  if (q->operation==CIUKI_PRESENT2D_SHOW) {
    resident_model_shown=q->id;
    if (s!=resident_model_surfaces) {
      struct resident_model_surface previous=resident_model_surfaces[0];
      resident_model_surfaces[0]=*s;*s=previous;
    }
    if (resident_model_observe) resident_model_observe();
    return 0;
  }
  struct resident_model_surface *from=q->operation==CIUKI_PRESENT2D_COPY ? resident_model_find(q->source) : 0;
  if (q->operation==CIUKI_PRESENT2D_COPY && (!from || q->source_x<0 || q->source_y<0 ||
      (DWORD)q->source_x+q->width>from->width || (DWORD)q->source_y+q->height>from->height)) return 22;
  BOOL probe=q->operation==CIUKI_PRESENT2D_READ && q->width==1 && q->height==1 && !q->primary;
  resident_model_probes+=probe;
  resident_model_reads+=q->operation==CIUKI_PRESENT2D_READ && !probe;
  resident_model_writes+=q->operation==CIUKI_PRESENT2D_WRITE;
  resident_model_copies+=q->operation==CIUKI_PRESENT2D_COPY;
  resident_model_fills+=q->operation==CIUKI_PRESENT2D_FILL;
  if (q->operation==CIUKI_PRESENT2D_FILL) resident_model_fill_px+=(uint64_t)q->width*q->height;
  for (DWORD row=0;row<q->height;row++) {
    DWORD y=from==s && q->y>q->source_y ? q->height-1-row : row;
    uint8_t *dst=s->pixels+((DWORD)q->y+y)*s->pitch+(DWORD)q->x*bytes;
    uint8_t *cpu=q->address ? (uint8_t *)(uintptr_t)q->address+y*q->pitch : 0;
    if (from) memmove(dst,from->pixels+((DWORD)q->source_y+y)*from->pitch+(DWORD)q->source_x*bytes,q->width*bytes);
    else if (q->operation==CIUKI_PRESENT2D_READ) memcpy(cpu,dst,q->width*bytes);
    else if (q->operation==CIUKI_PRESENT2D_WRITE) memcpy(dst,cpu,q->width*bytes);
    else if (q->operation==CIUKI_PRESENT2D_FILL)
      for (DWORD x=0;x<q->width;x++) for (unsigned b=0;b<bytes;b++) dst[x*bytes+b]=(uint8_t)(q->colour>>(b*8));
  }
  if (resident_model_observe) resident_model_observe();
  if (q->operation==CIUKI_PRESENT2D_COPY && q->primary && resident_model_race_target &&
      (!resident_model_race_source || q->source==resident_model_race_source)) {
    DWORD target=resident_model_race_target;resident_model_race_target=0;
    struct resident_model_surface *front=resident_model_find(target);CHECK(front);
    struct ciuki_present2d flip={.operation=CIUKI_PRESENT2D_SHOW,.id=target,.width=front->width,.height=front->height};
    CHECK(!resident_model_call(&flip)); /* independent DD thread, after COPY and before USER SHOW */
    w32_user_display_presented(resident_model_race_token,resident_model_race_generation);
  }
  return 0;
}
static DWORD resident_model_pixel(unsigned x,unsigned y) {
  struct resident_model_surface *s=resident_model_find(resident_model_shown);CHECK(s);
  DWORD value=0;memcpy(&value,s->pixels+y*s->pitch+x*(resident_model_bpp/8),resident_model_bpp/8);return value;
}
