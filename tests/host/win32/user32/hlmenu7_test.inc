/* Boot 174 geometry/order, authored resources, no pixel-oracle gate. */
#ifdef HLMENU7_WORK
#include "hlmenu7_work.h"
static UINT hm7_owners,hm7_erases;
static uint64_t hm7_budget_ns;
static DWORD hm7_clock_base;
static HANDLE hm7_background,hm7_button;
static BOOL hm7_buffer_erase;
static DWORD hm7_ticks(void) {return hm7_clock_base+(DWORD)(hm7_budget_ns/1000000ull);}
static void hm7_spend(uint64_t ns) {hm7_budget_ns+=ns;}
static void hm7_bitmap_draw(HDC dc,RECT r,BOOL full) {
  HANDLE *bitmap=full ? &hm7_background : &hm7_button;
  if(!*bitmap)*bitmap=LoadBitmapA((HINSTANCE)1,(const char *)(uintptr_t)(full ? 1 : 2));
  CHECK(*bitmap);
  DWORD(W32API *compatible)(DWORD)=host_gdi_proc("CreateCompatibleDC");
  DWORD(W32API *select)(DWORD,DWORD)=host_gdi_proc("SelectObject");
  DWORD(W32API *compatible_bitmap)(DWORD,int,int)=host_gdi_proc("CreateCompatibleBitmap");
  BOOL(W32API *blt)(DWORD,int,int,int,int,DWORD,int,int,DWORD)=host_gdi_proc("BitBlt");
  BOOL(W32API *delete_dc)(DWORD)=host_gdi_proc("DeleteDC");
  DWORD memory=compatible(U32_PTR(dc));CHECK(memory);DWORD old=select(memory,U32_PTR(*bitmap));CHECK(old);
  if(full && hm7_buffer_erase) {
    /* A standard double-buffered erase. The intermediate DDB follows the
     * window DC, whereas the source is screen compatible. Preparing it is
     * real un-clipped memory-DC work, separate from the clipped final blit. */
    DWORD canvas=compatible_bitmap(U32_PTR(dc),640,480),target=compatible(U32_PTR(dc));CHECK(canvas && target);
    DWORD previous=select(target,canvas);CHECK(previous);
    hm7_path=HM7_PREPARE;CHECK(blt(target,0,0,640,480,memory,0,0,0xcc0020));hm7_path=HM7_RASTER;
    CHECK(blt(U32_PTR(dc),r.left,r.top,r.right-r.left,r.bottom-r.top,target,0,0,0xcc0020));
    CHECK(select(target,previous) && gm_delete(canvas) && delete_dc(target));
  } else CHECK(blt(U32_PTR(dc),r.left,r.top,r.right-r.left,r.bottom-r.top,memory,0,0,0xcc0020));
  CHECK(select(memory,old) && delete_dc(memory));
}
static LRESULT W32API hm7_proc(HWND h,UINT m,WPARAM wp,LPARAM lp) {
  if(m==WM_ERASEBKGND) {
    hm7_erases++;
    PAINTSTRUCT ps;HDC dc=BeginPaint(h,&ps);CHECK(dc);
    RECT all;GetClientRect(h,&all);hm7_bitmap_draw(dc,all,1);
    CHECK(EndPaint(h,&ps));return 1;
  }
  if(m==WM_DRAWITEM) {
    const DRAWITEMSTRUCT *item=(void *)lp;
    hm7_bitmap_draw(item->hDC,item->rcItem,0);hm7_owners++;return 1;
  }
  return DefWindowProcA(h,m,wp,lp);
}
static void hm7_trace(const char *which) {
  for(UINT i=0;i<HM7_PATHS;i++)printf("TRACE fx-hlmenu7 %s path=%s calls=%u copied=%llu converted=%llu 565_to32=%llu scalar=%llu cpu_us=%llu\n",
      which,i==HM7_RASTER ? "raster" : i==HM7_SNAPSHOT ? "snapshot" : i==HM7_MOVE ? "move" :
      i==HM7_PREPARE ? "prepare" : "compose",hm7_work[i].calls,
      (unsigned long long)hm7_work[i].copied,(unsigned long long)hm7_work[i].converted,
      (unsigned long long)hm7_work[i].from565_to32,(unsigned long long)hm7_work[i].scalar,
      (unsigned long long)(hm7_work[i].ns/1000));
  fflush(stdout);
}
static void hm7_formats(HWND root,BOOL check) {
  DWORD(W32API *compatible)(DWORD)=host_gdi_proc("CreateCompatibleDC");
  DWORD(W32API *bitmap)(DWORD,int,int)=host_gdi_proc("CreateCompatibleBitmap");
  DWORD(W32API *select)(DWORD,DWORD)=host_gdi_proc("SelectObject");
  int(W32API *object)(DWORD,int,void *)=host_gdi_proc("GetObjectA");
  BOOL(W32API *delete_dc)(DWORD)=host_gdi_proc("DeleteDC");
  HDC screen=GetDC(0),window=GetDC(root);CHECK(screen && window);
  printf("TRACE fx-hlmenu7 dc backing screen=%u window=%u shared=32\n",hm7_dc_bpp(U32_PTR(screen)),hm7_dc_bpp(U32_PTR(window)));
  if(check)CHECK(hm7_dc_bpp(U32_PTR(screen))==16 && hm7_dc_bpp(U32_PTR(window))==16);
  DWORD memory=compatible(U32_PTR(screen));CHECK(memory);
  struct {LONG type,width,height,pitch;uint16_t planes,bpp;void *bits;} b;
  for(UINT i=0;i<3;i++) {
    DWORD h=bitmap(i==0 ? U32_PTR(screen) : i==1 ? U32_PTR(window) : memory,16,4);CHECK(h);
    CHECK(object(h,sizeof(b),&b)==sizeof(b));
    printf("TRACE fx-hlmenu7 compatible dc=%s bpp=%u\n",i==0 ? "screen" : i==1 ? "window" : "stock-memory",b.bpp);
    if(check)CHECK(b.bpp==(i==2 ? 1 : 16));
    if(i==0) {DWORD old=select(memory,h);CHECK(old);DWORD copy=bitmap(memory,16,4);CHECK(copy);
      CHECK(object(copy,sizeof(b),&b)==sizeof(b) && b.bpp==16);CHECK(gm_delete(copy));CHECK(select(memory,old));}
    CHECK(gm_delete(h));
  }
  CHECK(delete_dc(memory));CHECK(ReleaseDC(0,screen));CHECK(ReleaseDC(root,window));
}
static void hm7_dib(HWND root) {
  uint8_t info[40]={0};w32_put32(info,40);w32_put32(info+4,640);w32_put32(info+8,(DWORD)-480);
  w32_put16(info+12,1);w32_put16(info+14,32);
  DWORD(W32API *create)(DWORD,const void *,UINT,void **,HANDLE,DWORD)=host_gdi_proc("CreateDIBSection");
  DWORD(W32API *compatible)(DWORD)=host_gdi_proc("CreateCompatibleDC");
  DWORD(W32API *select)(DWORD,DWORD)=host_gdi_proc("SelectObject");
  BOOL(W32API *blt)(DWORD,int,int,int,int,DWORD,int,int,DWORD)=host_gdi_proc("BitBlt");
  BOOL(W32API *delete_dc)(DWORD)=host_gdi_proc("DeleteDC");
  DWORD memory=compatible(0);void *bits=0;DWORD bitmap=create(memory,info,0,&bits,0,0);CHECK(memory && bitmap);
  memset(bits,0x80,640*480*4);DWORD old=select(memory,bitmap);CHECK(old);
  RECT a={300,320,312,326},b={400,420,408,424};
  CHECK(InvalidateRect(root,&a,0) && InvalidateRect(root,&b,0));
  PAINTSTRUCT ps;HDC dc=BeginPaint(root,&ps);CHECK(dc);
  hm7_reset();unsigned slow=hm7_slow_total();
  CHECK(blt(U32_PTR(dc),0,0,640,480,memory,0,0,0xcc0020));
  hm7_trace("dib");
  CHECK(hm7_work[HM7_RASTER].converted==104 && hm7_slow_total()==slow);
  CHECK(EndPaint(root,&ps));CHECK(select(memory,old) && gm_delete(bitmap) && delete_dc(memory));
}
#include "hlmenu7_r2_test.inc"
static void test_hlmenu7(const char *which) {
  host_modules=real_gdi=1;u32_gdi=0;u32_gdi_ensure();
  gm_brush=host_gdi_proc("CreateSolidBrush");gm_delete=host_gdi_proc("DeleteObject");
  if(!strncmp(which,"r2-",3)) {hm7_round2(which+3);return;}
  if(!strcmp(which,"adjacent")) {
    uint8_t rows[64]={0};
    struct u32_surface source={rows+8,4,2,16,U32_SURFACE_RGB565,-1};
    struct u32_surface dest={rows+32,4,2,16,U32_SURFACE_RGB565,-1};
    RECT all={0,0,4,2};hm7_reset();
    CHECK(u32_gdi->copy(&source,&dest,&all));
    CHECK(hm7_work[HM7_COMPOSE].copied==8 && !hm7_work[HM7_COMPOSE].scalar);
    puts("PASS fx-hlmenu7 adjacent clipped views use their exact byte extent");return;
  }
  hm12_resources();
  BOOL first=!strncmp(which,"first-show",10),clip=!strcmp(which,"clip"),native=strstr(which,"native")!=0;
  BOOL refused=!strcmp(which,"resident95-native"),dib=!strcmp(which,"dib"),hidden=!strcmp(which,"formats-hidden");
  if(dib)native=1;
  resident_model_enabled=!first;resident_model_reset();resident_model_bpp=16;
  resident_model_refuse_offscreen=!native;
  if(hidden) {display_override[0]=640;display_override[1]=480;display_override[2]=16;}
  WNDCLASSA wc={.lpfnWndProc=hm7_proc,.lpszClassName="hlmenu7 page"};CHECK(RegisterClassA(&wc));
  uint64_t began=hm12_wall();
  HWND root=CreateWindowExA(0,wc.lpszClassName,"",WS_POPUP,0,0,640,480,0,0,0,0);CHECK(root);
  if(hidden) {
    CHECK(!IsWindowVisible(root) && !u32_display_leased());hm7_formats(root,1);
    CHECK(u32_display_target(u32_window(root))->format==U32_SURFACE_RGB565);
    CHECK(DestroyWindow(root));
    puts("PASS fx-hlmenu7 hidden window DC follows the device format before first show");return;
  }
  HWND children[12];
  for(UINT i=0;i<12;i++) {
    children[i]=CreateWindowExA(0,"BUTTON","",WS_CHILD|WS_VISIBLE|BS_OWNERDRAW,
        i<9 ? 50 : 400,i<9 ? 180+32*i : 10+32*(i-9),196,26,root,(HMENU)(uintptr_t)(1016+i),0,0);
    CHECK(children[i]);
  }
  for(UINT i=0;i<28;i++)CHECK(CreateWindowExA(0,"STATIC","",WS_CHILD|(i<14 ? WS_VISIBLE : 0),
      260,180+10*i,60,8,root,0,0,0));
  if(first) {
    if(strstr(which,"lazy"))u32_gdi=0;
    UINT sent=sent_count(DESK_DAMAGE);
    ShowWindow(root,5);
    /* Root erase validates itself. All twelve owner draws are still queued.
     * The desktop must receive no partial first-frame damage. */
    CHECK(hm7_erases==1 && !hm7_owners);u32_flush_now();
    printf("TRACE fx-hlmenu7 first-show premature_damage=%u pending=%u\n",sent_count(DESK_DAMAGE)-sent,u32_needs_paint(u32_window(children[0])));fflush(stdout);
    CHECK(sent_count(DESK_DAMAGE)==sent);
    for(UINT i=0;i<12;i++){UpdateWindow(children[i]);u32_flush_now();if(i!=11)CHECK(sent_count(DESK_DAMAGE)==sent);}
    gm_settle();CHECK(sent_count(DESK_DAMAGE)>sent && hm7_owners==12);
    CHECK(!u32_window(root)->paint_first_show && !u32_window(root)->paint_buffered);
    CHECK(u32_display_target(u32_window(root))==&u32_window(root)->surface);
    struct dd_lease l;CHECK(!w32_user_display_lease(U32_PTR(root),640,480,16,&l));gm_settle();
    w32_user_display_release(U32_PTR(root));CHECK(DestroyWindow(root));
    puts("PASS fx-hlmenu7 first desktop page completes before damage and then enters exclusive band");return;
  }
  UINT refusals=hlmenu3_refused_records;
  if(refused)resident_model_error=95;
  struct dd_lease l;CHECK(!w32_user_display_lease(U32_PTR(root),640,480,16,&l));
  /* The fixture transport grants a lease without hardware. Publish the
   * resulting physical mode just as the real kernel's display query does. */
  display_override[0]=640;display_override[1]=480;display_override[2]=16;
  ShowWindow(root,5);gm_settle();hm7_formats(root,0);
  hm7_shared=u32_window(root)->surface.pixels;
  if(refused || dib) {
    if(refused)CHECK(hlmenu3_refused_records>refusals && u32_display_primary(u32_window(root)));
    if(dib)hm7_dib(root);
    w32_user_display_release(U32_PTR(root));CHECK(DestroyWindow(root));
    puts("PASS fx-hlmenu7 genuine DIB conversion/retry stays on the common bounded path");return;
  }
  hm7_reset();hm7_budget_ns=0;hm7_owners=hm7_erases=0;
  hm7_buffer_erase=!clip;
  DWORD (*saved_ticks)(void)=u32_backend.ticks;hm7_clock_base=u32_ticks()+1;u32_backend.ticks=hm7_ticks;
  hm7_charge=hm7_spend;
  UINT expired=u32_paint_hold_expired;
  if(clip) {
    RECT a={300,320,312,326},b={400,420,408,424};
    CHECK(InvalidateRect(root,&a,1) && InvalidateRect(root,&b,1));
    u32_erase_window(root);u32_flush_now();
    hm7_trace(which);
    CHECK(hm7_work[HM7_RASTER].copied==104 && !hm7_work[HM7_RASTER].converted);
    CHECK(hm7_work[HM7_SNAPSHOT].copied+hm7_work[HM7_SNAPSHOT].converted<=104);
  } else {
    /* One page update and 48 owner draws. Each later child hide/move/show
     * exposes a small parent rectangle and synchronously erases it. */
    CHECK(InvalidateRect(root,0,1));u32_erase_window(root);
    for(UINT pass=0;pass<4;pass++)for(UINT i=0;i<12;i++) {
      HWND c=children[i];ShowWindow(c,0);
      RECT r=u32_window(c)->rect;
      CHECK(SetWindowPos(c,0,r.left+(pass&1 ? -1 : 1),r.top,r.right-r.left,r.bottom-r.top,
          SWP_NOZORDER|SWP_NOACTIVATE));
      ShowWindow(c,5);UpdateWindow(c);u32_flush_now();
    }
    gm_settle();hm7_trace(which);
    uint64_t elapsed=hm12_wall()-began;
    printf("TRACE fx-hlmenu7 page owners=%u erases=%u host_us=%llu budget_us=%llu hold_expired=%u\n",
        hm7_owners,hm7_erases,(unsigned long long)(elapsed/1000),
        (unsigned long long)(hm7_budget_ns/1000),u32_paint_hold_expired-expired);fflush(stdout);
    CHECK(hm7_owners==48 && hm7_erases==49);
    CHECK(hm7_work[HM7_SNAPSHOT].copied+hm7_work[HM7_SNAPSHOT].converted<=640u*480u);
    CHECK(!hm7_work[HM7_RASTER].scalar && !hm7_work[HM7_RASTER].converted);
    CHECK(!hm7_work[HM7_PREPARE].scalar && !hm7_work[HM7_PREPARE].converted);
    CHECK(hm7_budget_ns<150000000ull && u32_paint_hold_expired==expired);
    CHECK(elapsed<200000000ull); /* includes creation and the initial show/paint too */
  }
  hm7_formats(root,1);
  CHECK(u32_display_target(u32_window(root))->format==U32_SURFACE_RGB565);
  hm7_charge=0;u32_backend.ticks=saved_ticks;
  if(clip) {
    /* Native private backing also survives CPU scrolling, resize and
     * display-format changes; these must not silently restore XRGB DCs. */
    CHECK(ScrollWindowEx(root,1,1,0,0,0,0,0));
    CHECK(SetWindowPos(root,0,0,0,620,460,SWP_NOZORDER|SWP_NOACTIVATE));
    hm7_formats(root,1);
    display_override[2]=32;
    CHECK(u32_display_target(u32_window(root))->format==U32_SURFACE_XRGB8888);
    display_override[2]=16;
    CHECK(u32_display_target(u32_window(root))->format==U32_SURFACE_RGB565);
  }
  w32_user_display_release(U32_PTR(root));CHECK(DestroyWindow(root));
  resident_model_reset();resident_model_enabled=0;mbi_find=0;mbi_bytes=0;
  puts("PASS fx-hlmenu7 native row copies and bounded clipped page publication");
}
#endif
