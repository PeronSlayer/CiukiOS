/* Boot 181, line 2308. The log gives totals by kind and eight samples,
 * not a call trace. Use authored pixels and the observed window sizes.
 * Included by animate_bench to share the complete transparent frame.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <pthread.h>
#include <sys/syscall.h>
#undef CLOCKS_PER_SEC
#include <ciuki/abi.h>
#undef _SC_PAGESIZE
#undef _SC_OPEN_MAX
#undef _SC_ARG_MAX
#undef _SC_THREAD_KEYS_MAX
#undef _SC_THREAD_STACK_MIN
#include <unistd.h>

static struct {
  BITMAPINFOHEADER h;
  RGBQUAD colors[16];
} indexed = {{40,640,480,1,4,0,0,0,0,16,0},{{0}}};
static uint8_t background4[640*480/2], readback[196*26*3];
static HDC page, source;
static HBITMAP image;
static HGDIOBJ saved, previous_font;
static HFONT font;
static uint8_t ink[6*13];
static int metrics(void *face,unsigned em,struct w32_gdi_font_metrics *m) {
  (void)face;(void)em;
  *m=(struct w32_gdi_font_metrics){11*64,2*64,0,7*64};
  return 1;
}
static int glyph(void *face,unsigned em,DWORD cp,int index,struct w32_gdi_glyph *g) {
  (void)face;(void)em;(void)cp;(void)index;
  *g=(struct w32_gdi_glyph){6,13,6,0,11,7*64,ink};
  return 1;
}
static void release(void *face,struct w32_gdi_glyph *g) {
  (void)face;(void)g;
}
static void setup_page(HDC display) {
  for (unsigned i=0;i<16;i++)
    indexed.colors[i]=(RGBQUAD){i*17,255-i*17,i*13,0};
  for (unsigned i=0;i<sizeof(background4);i++) background4[i]=(uint8_t)(i*37);
  source=CreateCompatibleDC(display);
  image=CreateCompatibleBitmap(display,196,26);
  saved=SelectObject(source,image);
  assert(saved);
  page=display;
  for (unsigned i=0;i<sizeof(ink);i++) ink[i]=(uint8_t)(i*19);
  const struct w32_gdi_font_provider provider={.metrics=metrics,.raster=glyph,.free_glyph=release};
  font=w32_gdi_create_font(&provider,0,13*64);
  previous_font=SelectObject(page,font);
  assert(font && previous_font);
}
static void finish_page(void) {
  assert(SelectObject(page,previous_font) && DeleteObject(font));
  assert(SelectObject(source,saved) && DeleteObject(image) && DeleteDC(source));
}
#if defined(HLPAINT3_USER) || defined(HLPAINT3_OWNERS)
static pthread_barrier_t overlap;
static void rendezvous(void) {
  int rc=pthread_barrier_wait(&overlap);
  assert(!rc || rc==PTHREAD_BARRIER_SERIAL_THREAD);
}
#endif
#ifdef HLPAINT3_USER
static void publish_frame(HDC window) {
  assert(BitBlt(page,0,70,FW,FH,window,0,70,SRCCOPY));
}
#else
static void copy_background(void) {
  assert(SetDIBitsToDevice(page,0,0,640,480,0,0,0,480,background4,(BITMAPINFO *)&indexed,0)==480);
}
#endif
static void draw_page(void) {
  BITMAPINFOHEADER row={40,196,26,1,24,0,0,0,0,0,0};
  /* 100 bitmap lifetimes. Eleven ordinary state/clip/DC calls per
   * lifetime, plus the create, delete, DIB transfer and optional blit. */
  for (unsigned i=0;i<100;i++) {
#ifdef HLPAINT3_USER
    if (i==1 || i==99) rendezvous();
#endif
    int w=i<3?640:196,h=i<3?480:26;
    HDC tmp=CreateCompatibleDC(page);
    HBITMAP b=CreateCompatibleBitmap(page,w,h);
    HGDIOBJ old=SelectObject(tmp,b);
    BITMAP bm;
    RECT box;
    assert(old && GetObjectA(b,sizeof(bm),&bm)==sizeof(bm));
    assert(SaveDC(tmp));
    assert(IntersectClipRect(tmp,0,0,w,h));
    assert(GetClipBox(tmp,&box));
    SetBkColor(tmp,i*137);
    SetTextColor(tmp,i*197);
    if (i<53) assert(PatBlt(tmp,0,0,w,h,PATCOPY));
    assert(SetDIBitsToDevice(tmp,0,0,w,h,0,0,0,h,background4,
                             i<3?(BITMAPINFO *)&indexed:(BITMAPINFO *)&row,0)==h);
    if (i<79) assert(BitBlt(page,i<3?0:50,i<3?0:180+i%9*32,w,h,tmp,0,0,SRCCOPY));
    assert(RestoreDC(tmp,-1));
    assert(SelectObject(tmp,old) && DeleteDC(tmp) && DeleteObject(b));
  }
  for (unsigned i=0;i<172;i++) {
    HBRUSH b=CreateSolidBrush(i*111);
    assert(b && DeleteObject(b));
  }
  for (unsigned i=0;i<71;i++) SetBkColor(page,i*137);
  assert(SetDIBits(page,image,0,26,background4,(BITMAPINFO *)&row,0)==26);
  assert(SetDIBitsToDevice(page,50,180,196,26,0,0,0,26,background4,(BITMAPINFO *)&row,0)==26);
  for (int i=0;i<48;i++)
    assert(GetDIBits(page,image,0,26,readback,(BITMAPINFO *)&row,0)==26);
  for (int i=0;i<40;i++) {
    SIZE size;
    assert(SaveDC(page));
    SetBkMode(page,TRANSPARENT);
    assert(GetTextExtentPoint32A(page,"Open document",13,&size));
    assert(TextOutA(page,55,180+i%9*32,"Open document",13));
    assert(RestoreDC(page,-1));
  }
}
#ifdef HLPAINT3_OLD
/* Historical GDI emits two kernel markers. Use a real host trap for each
 * marker, without charging the CiukiOS dispatcher or attribution logic. */
#ifndef HLPAINT3_DISABLED
static unsigned traps, capture;
void gdi_paint_model(const struct ciuki_w32_paint_call *q) {
  if (!capture) return;
  assert(q->sequence && syscall(SYS_gettid)>0);
  traps++;
}
#endif
#else
extern const struct ciuki_w32_paint_batch *W32API w32_gdi_paint_page(const struct ciuki_w32_paint *,DWORD);
#ifdef HLPAINT3_R3
static volatile DWORD gdi_paint_model_tick; /* pre-gate comparison */
#else
extern volatile DWORD gdi_paint_model_tick;
#endif
static struct ciuki_w32_paint record;
static void start_page(void) {
  record=(struct ciuki_w32_paint){.action=CIUKI_W32_PAINT_BEGIN,.hwnd=0x789,
      .owner_tid=(DWORD)syscall(SYS_gettid)};
#ifdef HLPAINT3_USER
  extern uint32_t ui_kernel_tid(void);
  record.owner_tid=ui_kernel_tid();
#endif
  assert(!w32_gdi_paint_page(&record,CIUKI_W32_PAINT_SLOTS));
}
static const struct ciuki_w32_paint_batch *stop_page(DWORD ms) {
  record.action=CIUKI_W32_PAINT_PUBLISH;
  record.wall_ms=ms;
  return w32_gdi_paint_page(&record,0);
}
static void check_counts(const struct ciuki_w32_paint_batch *b,unsigned calls) {
  static const unsigned kinds[]={1503,100,272,53,79,0,101,1,48,0,0,0,40,0,0};
  assert(b && b->count==8 && b->dropped==calls-8);
  for (unsigned i=0;i<sizeof(kinds)/sizeof(*kinds);i++)
    assert(b->totals[i].count==(calls==2197?kinds[i]:(i?0:2000)));
  uint64_t previous=UINT64_MAX;
  for (unsigned i=0;i<b->count;i++) {
    const struct ciuki_w32_paint_sample *v=&b->top[i];
    uint64_t cycles=((uint64_t)v->cycles_hi<<32)|v->cycles_lo;
    assert(v->call.sequence && v->call.end && cycles && cycles<=previous);
    previous=cycles;
  }
}
#endif

#ifdef HLPAINT3_USER
/* Both painters share the real GDI lock and page backing. The first
 * and last DDB lifetimes bracket all fifteen worker frames. */
static void *animate(void *arg) {
  rendezvous();
  run(15,arg);
  rendezvous();
  return 0;
}
void hlpaint3_replay(DWORD dc) {
  HDC memory=CreateCompatibleDC(dc);
  HBITMAP buffer=CreateCompatibleBitmap(dc,640,480);
  HGDIOBJ original=SelectObject(memory,buffer);
  assert(original);
  setup_page(memory);
  uint64_t checksum;
  pthread_t thread;
  assert(!pthread_barrier_init(&overlap,0,2));
  start_page();
  /* Place the measured batch in the slow part of the containing page. */
  gdi_paint_model_tick+=CIUKI_W32_PAINT_SLOW_MS;
  assert(!pthread_create(&thread,0,animate,&checksum));
  draw_page();
  assert(!pthread_join(thread,0) && checksum);
  check_counts(stop_page(840),2197);
  assert(!pthread_barrier_destroy(&overlap));
  finish_page();
  assert(BitBlt(dc,0,0,640,480,memory,0,0,SRCCOPY));
  assert(SelectObject(memory,original) && DeleteObject(buffer) && DeleteDC(memory));
  puts("PASS 2197 owner operations and 15 transparent worker frames");
}
#else
static uint64_t cpu_ns(void) {
  struct timespec t;
  assert(!clock_gettime(CLOCK_THREAD_CPUTIME_ID,&t));
  return (uint64_t)t.tv_sec*1000000000+t.tv_nsec;
}
static int compare_time(const void *a,const void *b) {
  uint64_t x=*(const uint64_t *)a,y=*(const uint64_t *)b;
  return (x>y)-(x<y);
}
#ifdef HLPAINT3_OWNERS
/* The harness counts entries to the active-slot walk in both revisions.
 * The barriers also serialize USER page boundaries and model tick writes. */
unsigned owner_scans;
enum { OWNER_RUNS=41 };
static void *slow_owner(void *unused) {
  (void)unused;
  struct ciuki_w32_paint slow={.action=CIUKI_W32_PAINT_BEGIN,.hwnd=0x456,
      .owner_tid=(DWORD)syscall(SYS_gettid)};
  assert(!w32_gdi_paint_page(&slow,1));
  gdi_paint_model_tick+=CIUKI_W32_PAINT_SLOW_MS;
  for (unsigned i=0;i<OWNER_RUNS;i++) {
    SetBkColor(page,1);
    rendezvous();
    rendezvous();
    SetBkColor(page,2); /* switch back to A halfway through B's page */
    rendezvous();
    rendezvous();
  }
  slow.action=CIUKI_W32_PAINT_PUBLISH;
  slow.wall_ms=(OWNER_RUNS+1)*CIUKI_W32_PAINT_SLOW_MS;
  const struct ciuki_w32_paint_batch *b=w32_gdi_paint_page(&slow,0);
  assert(b && b->totals[0].count==2*OWNER_RUNS && b->count+b->dropped==2*OWNER_RUNS);
  return 0;
}
static void measure_owners(void) {
  uint64_t times[OWNER_RUNS];
  unsigned scans=0;
  pthread_t thread;
  assert(!pthread_barrier_init(&overlap,0,2));
  assert(!pthread_create(&thread,0,slow_owner,0));
  for (unsigned i=0;i<OWNER_RUNS;i++) {
    rendezvous();
    start_page();
    gdi_paint_model_tick+=CIUKI_W32_PAINT_SLOW_MS-1;
    times[i]=0;
    for (unsigned half=0;half<2;half++) {
      if (half) {rendezvous();rendezvous();}
      unsigned before=owner_scans;
      uint64_t start=cpu_ns();
      for (unsigned j=0;j<1000;j++) SetBkColor(page,j);
      times[i]+=cpu_ns()-start;
      scans+=owner_scans-before;
    }
    gdi_paint_model_tick++;
    SetBkColor(page,3);
    const struct ciuki_w32_paint_batch *b=stop_page(CIUKI_W32_PAINT_SLOW_MS);
    assert(b && b->count==1 && !b->dropped && b->totals[0].count==1);
    rendezvous();
  }
  assert(!pthread_join(thread,0));
  assert(!pthread_barrier_destroy(&overlap));
  qsort(times,OWNER_RUNS,sizeof(*times),compare_time);
  printf("OWNERS calls=2000 ms=49 ns=%llu scans=%u runs=%u\n",
      (unsigned long long)times[OWNER_RUNS/2],scans,OWNER_RUNS);
}
#endif
static uint64_t measure(unsigned calls,int enabled,DWORD ms) {
#ifdef HLPAINT3_OLD
  (void)enabled;(void)ms;
#ifndef HLPAINT3_DISABLED
  traps=0;capture=1;
#endif
#else
  const struct ciuki_w32_paint_batch *batch=0;
#endif
  uint64_t begin=cpu_ns();
#ifndef HLPAINT3_OLD
  if (enabled) {
    start_page();
    gdi_paint_model_tick+=ms<CIUKI_W32_PAINT_SLOW_MS ? ms : CIUKI_W32_PAINT_SLOW_MS;
  }
#endif
  if (calls==2197) draw_page();
  else for (unsigned i=0;i<calls;i++) SetBkColor(page,i);
#ifndef HLPAINT3_OLD
  if (enabled) batch=stop_page(ms);
#endif
  uint64_t ns=cpu_ns()-begin;
#ifdef HLPAINT3_OLD
#ifndef HLPAINT3_DISABLED
  capture=0;assert(traps==calls*2);
#endif
#else
  if (enabled && ms>=CIUKI_W32_PAINT_SLOW_MS) check_counts(batch,calls);
  else assert(!batch);
#endif
  return ns;
}
int main(void) {
  uint64_t sum;
  run(240,&sum);
  static uint16_t screen[640*480];
  struct w32_dib target=test_dib(screen,640,480,16,0,1);
  assert(w32_gdi_set_desktop(&target));
  HDC dc=w32_gdi_surface_dc(&target,(POINT){0},no_damage,0);
  assert(dc);
  setup_page(dc);
  copy_background();
  uint64_t start=cpu_ns();
  for (int i=0;i<100;i++) copy_background();
  printf("BACKGROUND ns=%llu\n",(unsigned long long)((cpu_ns()-start)/100));
  for (int i=0;i<640*480;i++) sum=(sum^screen[i])*1099511628211ull;
  printf("BACKGROUND fnv=%016llx\n",(unsigned long long)sum);
#ifndef HLPAINT3_OLD
  start_page(); SetBkColor(page,0); assert(!stop_page(CIUKI_W32_PAINT_SLOW_MS-1));
  start_page(); record.action=CIUKI_W32_PAINT_CANCEL; assert(!w32_gdi_paint_page(&record,0));
#ifndef HLPAINT3_R3
  /* Reuse the slot, cross tick wrap and overlap a younger page. Publishing
   * a slow page exposes any samples mistakenly collected while still fast. */
  gdi_paint_model_tick=UINT32_MAX-24u;
  start_page();
  for (unsigned i=0;i<2000;i++) {
    gdi_paint_model_tick=UINT32_MAX-24u+i/40;
    SetBkColor(page,i);
  }
  struct ciuki_w32_paint peer=record;
  peer.hwnd++;
  assert(!w32_gdi_paint_page(&peer,1));
  gdi_paint_model_tick++;
  SetBkColor(page,1);
  const struct ciuki_w32_paint_batch *b=stop_page(50);
  assert(b && b->count==1 && !b->dropped && b->totals[0].count==1);
  gdi_paint_model_tick+=48;
  SetBkColor(page,2);
  gdi_paint_model_tick++;
  SetBkColor(page,3);
  peer.action=CIUKI_W32_PAINT_PUBLISH;peer.wall_ms=50;
  b=w32_gdi_paint_page(&peer,0);
  assert(b && b->count==1 && !b->dropped && b->totals[0].count==1);
  puts("PASS 2000 untimed calls, 49/50 ms, overlap, slot reuse and tick wrap");
#endif
  {
    enum { N=41 };
    uint64_t times[N];
    for (unsigned i=0;i<N;i++) times[i]=measure(2000,1,CIUKI_W32_PAINT_SLOW_MS-1);
    qsort(times,N,sizeof(uint64_t),compare_time);
    printf("FAST calls=2000 ms=49 ns=%llu\n",(unsigned long long)times[N/2]);
  }
#ifdef HLPAINT3_OWNERS
  measure_owners();
#endif
#endif
#ifdef HLPAINT3_DISABLED
  const int selected=0;
#elif defined(HLPAINT3_OLD)
  const int selected=1;
#else
  const int selected=-1;
#endif
  for (unsigned calls=2000;calls<=2197;calls+=197) {
    enum { N=41 };
    uint64_t times[2][N];
    measure(calls,1,840);
    for (int i=0;i<N;i++)
      for (int k=0;k<2;k++) {
        int on=k^(i&1);
        if (selected>=0 && selected!=on) continue;
        times[on][i]=measure(calls,on,840);
      }
    for (int on=0;on<=1;on++) {
      if (selected>=0 && selected!=on) continue;
      qsort(times[on],N,sizeof(uint64_t),compare_time);
      printf("PAGE calls=%u on=%d ns=%llu\n",calls,on,(unsigned long long)times[on][N/2]);
    }
  }
  for (int i=0;i<640*480;i++) sum=(sum^screen[i])*1099511628211ull;
  printf("PAINT fnv=%016llx\n",(unsigned long long)sum);
  finish_page();
  assert(DeleteDC(dc));
  test_reset();
  return 0;
}
#endif
