/* Every window DC origin must report progress at its clipped surface write.
 * Observe the desktop snapshot independently of the publication predicate.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "../../../../sdk/win32/user32/classic.h"
extern BOOL W32API ScrollDC(HDC,int,int,const RECT *,const RECT *,HRGN,RECT *);
static UINT hm6_r8_cases,hm6_r8_checks,hm6_r8_half,hm6_r8_black;
static POINT hm6_r8_sample,hm6_r8_screen;
static HWND hm6_r8_root;
static DWORD hm6_r8_complete,hm6_r8_front;
static const char *hm6_r8_path;
static const char *const hm6_r8_paths[]={
  "scrollbar","ncpaint","beginpaint","getdc","getdcex","getdcex-frame","windowdc","owndc","classdc","parentdc",
  "band","menu","border","caption","defpaint","erase","framecontrol","edge",
  "focusrect","caret","scrolldc","scrollwindow","bitblt","text","ddraw","clipped"
};
static void hm6_r8_scan(void) {
  DWORD seen=hm6_pixel(hm6_r8_screen.x,hm6_r8_screen.y);
  hm6_r8_checks++;hm6_r8_half+=seen!=hm6_r8_front;hm6_r8_black+=!seen;
  if(seen!=hm6_r8_front) {
    printf("TRACE fx-hlmenu6 r8 unsafe scanout path=%s case=%u complete=%x seen=%x\n",
        hm6_r8_path,hm6_r8_cases,hm6_r8_front,seen);fflush(stdout);
  }
  CHECK(!hm6_r8_half && !hm6_r8_black);
}
static void hm6_r8_unobserve(void) {resident_model_observe=0;gm_frame_hook=0;}
static void hm6_r8_observe(void) {
  const struct u32_surface *s=&u32_window(hm6_r8_root)->surface;
  DWORD seen=w32_u32((uint8_t *)s->pixels+hm6_r8_sample.y*s->pitch+hm6_r8_sample.x*4)&0xffffff;
  hm6_r8_checks++;hm6_r8_half+=seen!=hm6_r8_complete;hm6_r8_black+=!seen;
  if(seen!=hm6_r8_complete) {
    printf("TRACE fx-hlmenu6 r8 unsafe path=%s case=%u complete=%x shared=%x half=%u black=%u\n",
        hm6_r8_path,hm6_r8_cases,hm6_r8_complete,seen,hm6_r8_half,hm6_r8_black);fflush(stdout);
  }
  CHECK(!hm6_r8_half && !hm6_r8_black);
}
extern void *host_ddraw_object(void) __attribute__((weak));
extern DWORD host_ddraw_coop(void *,uintptr_t,DWORD) __attribute__((weak));
extern void *host_ddraw_primary(void *) __attribute__((weak));
extern void host_ddraw_surface_free(void *) __attribute__((weak));
extern void host_ddraw_free(void *) __attribute__((weak));
extern void host_ddraw_window_dc(void *,BOOL,uintptr_t) __attribute__((weak));
static void hm6_r8_draw(HWND w,HDC paint,const char *path,void *ddsurface) {
  HDC dc=0;RECT r={0,0,12,12};
  if(!strcmp(path,"scrollbar")) {SetScrollPos(w,SB_VERT,30,1);return;}
  if(!strcmp(path,"ncpaint") || !strcmp(path,"border") || !strcmp(path,"caption")) {
    SendMessageA(w,0x85 /* WM_NCPAINT */,1,0);return;
  }
  if(!strcmp(path,"menu")) {CHECK(DrawMenuBar(w));return;}
  if(!strcmp(path,"caret")) {CHECK(ShowCaret(w));return;}
  if(!strcmp(path,"scrollwindow")) {CHECK(ScrollWindowEx(w,1,0,&r,&r,0,0,0));return;}
  if(!strcmp(path,"ddraw")) {host_ddraw_window_dc(ddsurface,1,(uintptr_t)w);return;}
  if(!strcmp(path,"band")) {
    struct u32_window *root=0;dc=u32_band_dc(u32_window(w),r,&root);CHECK(dc);
    gm_fill(dc,r,0x0000ff);u32_band_release(root,dc);return;
  }
  if(!strcmp(path,"beginpaint")) dc=paint;
  else if(!strcmp(path,"getdcex")) dc=GetDCEx(w,0,0x10000);
  else if(!strcmp(path,"getdcex-frame")) dc=GetDCEx(w,0,1 /* DCX_WINDOW */);
  else if(!strcmp(path,"windowdc")) dc=GetWindowDC(w);
  else dc=GetDC(w);
  CHECK(dc);
  if(!strcmp(path,"defpaint")) {
    /* Default WM_PAINT validates an update without drawing by itself.
     * Default WM_ERASEBKGND and WM_NCPAINT have separate drawing cases. */
    CHECK(ReleaseDC(w,dc));InvalidateRect(w,0,0);DefWindowProcA(w,WM_PAINT,0,0);return;
  } else if(!strcmp(path,"erase")) CHECK(DefWindowProcA(w,WM_ERASEBKGND,(WPARAM)dc,0));
  else if(!strcmp(path,"framecontrol")) CHECK(DrawFrameControl(dc,&r,DFC_BUTTON,DFCS_BUTTONPUSH));
  else if(!strcmp(path,"edge")) CHECK(DrawEdge(dc,&r,EDGE_SUNKEN,BF_RECT));
  else if(!strcmp(path,"focusrect")) CHECK(DrawFocusRect(dc,&r));
  else if(!strcmp(path,"scrolldc")) {
    CHECK(ScrollDC(dc,1,0,&r,&r,0,0));
  } else if(!strcmp(path,"bitblt")) hm6_r5_blit(dc,0);
  else if(!strcmp(path,"text")) {
    /* The fixture deliberately has no font files. ETO_OPAQUE still uses
     * the production text raster path, without inventing a glyph provider. */
    BOOL(W32API *text)(DWORD,int,int,UINT,const RECT *,const char *,UINT,const int *)=host_gdi_proc("ExtTextOutA");
    CHECK(text && text(U32_PTR(dc),0,0,2 /* ETO_OPAQUE */,&r,0,0,0));
  } else if(!strcmp(path,"clipped")) {
    CHECK(u32_gdi->visible(dc,0,0));hm6_r6_gdi_fill(dc,0x0000ff);
  } else hm6_r6_gdi_fill(dc,0x0000ff);
  if(dc!=paint)CHECK(ReleaseDC(w,dc));
}
static void hm6_r8_schedule(const char *path,BOOL primary,BOOL handoff,BOOL child,DWORD age) {
  hm6_r8_path=path;
  BOOL no_write=!strcmp(path,"clipped") || !strcmp(path,"defpaint");
  WNDCLASSA wc={0};wc.lpfnWndProc=gm_proc;wc.lpszClassName="hlmenu6 r8 window";
  wc.hbrBackground=GetSysColorBrush(COLOR_WINDOW);
  wc.style=!strcmp(path,"owndc") ? 0x20 : !strcmp(path,"classdc") ? 0x40 : !strcmp(path,"parentdc") ? 0x80 : 0;
  CHECK(RegisterClassA(&wc));
  DWORD style=WS_POPUP|WS_VISIBLE;
  if(!strcmp(path,"scrollbar") || !strcmp(path,"ncpaint"))style|=WS_VSCROLL;
  hm6_r8_root=CreateWindowExA(0,wc.lpszClassName,"Page",style,0,0,
      primary ? 640 : 96,primary ? 480 : 80,0,0,0,0);CHECK(hm6_r8_root);
  SetWindowLongA(hm6_r8_root,GWL_USERDATA,0x203040);
  if(!strcmp(path,"border") || !strcmp(path,"caption"))child=1;
  HWND w=child ? CreateWindowExA(0,wc.lpszClassName,"Child",WS_CHILD|WS_VISIBLE|
      (!strcmp(path,"caption") ? WS_CAPTION : WS_BORDER)|
      (!strcmp(path,"scrollbar") || !strcmp(path,"ncpaint") ? WS_VSCROLL : 0),
      0,0,72,64,hm6_r8_root,0,0,0) : hm6_r8_root;CHECK(w);
  if(child)SetWindowLongA(w,GWL_USERDATA,0x203040);
  if(!strcmp(path,"menu")) {
    CHECK(!child);HMENU menu=CreateMenu();CHECK(menu && AppendMenuA(menu,0,1,"Page"));CHECK(SetMenu(w,menu));
  }
  if(!strcmp(path,"scrollbar") || !strcmp(path,"ncpaint"))CHECK(SetScrollRange(w,SB_VERT,0,100,0));
  gm_settle();ui_kernel_switch(1);CHECK(u32_thread());ui_kernel_switch(0);hm6_r6_activate(1);
  InvalidateRect(hm6_r8_root,0,0);gm_settle();
  if(resident_model_enabled && !child) {
    CHECK(u32_display_primary(u32_window(hm6_r8_root)));
    CHECK(u32_display_target(u32_window(hm6_r8_root))->format==U32_SURFACE_RGB565);
  }
  void *dd=0,*ddsurface=0;
  if(!strcmp(path,"ddraw")) {
    CHECK(host_ddraw_object && host_ddraw_coop && host_ddraw_primary && host_ddraw_window_dc);
    dd=host_ddraw_object();CHECK(dd && !host_ddraw_coop(dd,(uintptr_t)w,8));
    ddsurface=host_ddraw_primary(dd);CHECK(ddsurface);host_ddraw_window_dc(ddsurface,0,(uintptr_t)w);
    InvalidateRect(hm6_r8_root,0,0);gm_settle();
  }
  if(!strcmp(path,"caret")) {SetForegroundWindow(hm6_r8_root);SetFocus(w);}
  POINT origin=u32_origin(u32_window(w)),surface=u32_surface_origin(u32_window(hm6_r8_root));
  hm6_r8_sample=(POINT){origin.x-surface.x+5,origin.y-surface.y+5};
  hm6_r8_screen=(POINT){origin.x+5,origin.y+5};
  hm6_r8_front=hm6_pixel(hm6_r8_screen.x,hm6_r8_screen.y);CHECK(hm6_r8_front);
  const struct u32_surface *s=&u32_window(hm6_r8_root)->surface;
  hm6_r8_complete=w32_u32((uint8_t *)s->pixels+hm6_r8_sample.y*s->pitch+hm6_r8_sample.x*4)&0xffffff;
  CHECK(hm6_r8_complete);
  resident_model_observe=hm6_r8_scan;gm_frame_hook=hm6_r8_scan;
  InvalidateRect(w,0,0);PAINTSTRUCT ps={0};HDC paint=BeginPaint(w,&ps);CHECK(paint);
  gm_fill(paint,(RECT){0,0,12,12},0xff0000);u32_flush_now();hm6_r8_observe();
  /* Create after BeginPaint: there was no existing caret for it to hide. */
  if(!strcmp(path,"caret")) {CHECK(CreateCaret(w,0,2,12));CHECK(SetCaretPos(2,2));}
  if(handoff) {CHECK(!ChangeDisplaySettingsA(0,0));hm6_r8_observe();}
  hm6_sequence_clock+=age;ui_kernel_pause(age);
  CHECK(u32_paint_tree_ready(u32_window(hm6_r8_root),u32_ticks())==(age>=200));
  if(no_write && age>=200)hm6_r8_unobserve();
  /* Like Round 7's retirement race: a native-to-CPU handoff may admit
   * the frozen red candidate whose old paint has already stopped. That
   * precedes the scroll's new pixels and is a legal bounded publication. */
  if(!strcmp(path,"scrollwindow") && age>=200 &&
      u32_display_target(u32_window(hm6_r8_root))->format==U32_SURFACE_RGB565)
    hm6_r8_complete=0xff0000;
  /* Delay publication while the API completes its GDI writes. This is
   * pacing only; neither readiness nor progress is replaced by the test. */
  u32_flush_hold++;
  uint64_t reads_before=resident_model_read_bytes;
  if(resident_model_raster_audit) resident_model_raster=1;
  hm6_r8_draw(w,paint,path,ddsurface);
  resident_model_raster=0;
  if(resident_model_raster_audit) CHECK(!resident_model_raster_ops && resident_model_read_bytes==reads_before);
  BOOL ready=u32_paint_tree_ready(u32_window(hm6_r8_root),u32_ticks());
  if(no_write)CHECK(ready==(age>=200));
  else if(ready) {
    printf("TRACE fx-hlmenu6 r8 missing progress path=%s handoff=%u child=%u age=%u\n",path,handoff,child,age);fflush(stdout);
  }
  u32_flush_hold--;u32_flush_now();
  if(!no_write || age<200)hm6_r8_observe();
  if(!no_write)CHECK(!ready);
  if(!handoff) {
    CHECK(!ChangeDisplaySettingsA(0,0));
    if(!no_write || age<200)hm6_r8_observe();
  }
  /* Harvest/release must not make old drawing fresh again. */
  if(!no_write) {
    hm6_sequence_clock+=199;ui_kernel_pause(199);u32_flush_now();hm6_r8_observe();
    hm6_sequence_clock++;ui_kernel_pause(1);
    CHECK(u32_paint_tree_ready(u32_window(hm6_r8_root),u32_ticks()));
  }
  hm6_r8_unobserve();
  CHECK(EndPaint(w,&ps));
  if(!strcmp(path,"caret"))CHECK(DestroyCaret());
  if(ddsurface) {host_ddraw_surface_free(ddsurface);host_ddraw_free(dd);}
  CHECK(DestroyWindow(hm6_r8_root));discard();outgoing_count=0;CHECK(UnregisterClassA(wc.lpszClassName,0));
  hm6_r8_cases++;
}
static void hm6_round8(const char *only) {
  BOOL primary=strstr(only,"primary")!=0;
  gm_scanout_pitch=640*2;gm_scanout_bpp=16;gm_scanout_w=640;gm_scanout_h=480;
  resident_model_enabled=primary || strstr(only,"native");resident_model_reset();resident_model_bpp=16;
  resident_model_refuse_offscreen=primary;
  extern int modeseam_inventory;modeseam_inventory=1;
  void (*saved_hook)(const struct ciuki_message *,BOOL)=desk_reply_hook;desk_reply_hook=seam_display_hook;
  DWORD (*saved_ticks)(void)=u32_backend.ticks;hm6_sequence_clock=u32_ticks();u32_backend.ticks=hm6_sequence_ticks;
  if(strstr(only,"generated")) {
    for(UINT p=0;p<sizeof(hm6_r8_paths)/sizeof(*hm6_r8_paths);p++) {
      if(!strcmp(hm6_r8_paths[p],"ddraw") && (!host_ddraw_object || !host_ddraw_coop ||
          !host_ddraw_primary || !host_ddraw_window_dc || !host_ddraw_surface_free || !host_ddraw_free)) {
        printf("SKIP fx-hlmenu6 r8 ddraw %s: harness does not link the DirectDraw window-DC adapter\n",only);continue;
      }
      UINT start=hm6_r8_cases;
      for(UINT handoff=0;handoff<2;handoff++)for(UINT child=0;child<2;child++)
        for(UINT age=199;age<=201;age++) {
          if(!strcmp(hm6_r8_paths[p],"menu") && child)continue;
          hm6_r8_schedule(hm6_r8_paths[p],primary,handoff,child,age);
        }
      printf("PASS fx-hlmenu6 r8 path=%s transport=%s cases=%u\n",hm6_r8_paths[p],only,hm6_r8_cases-start);fflush(stdout);
    }
  } else hm6_r8_schedule(strstr(only,"scrollbar") ? "scrollbar" : "ncpaint",primary,strstr(only,"handoff")!=0,0,201);
  printf("PASS fx-hlmenu6 r8 %s cases=%u desktop_checks=%u half=%u black=%u stopped_bound_ms=200\n",
      only,hm6_r8_cases,hm6_r8_checks,hm6_r8_half,hm6_r8_black);
  u32_backend.ticks=saved_ticks;desk_reply_hook=saved_hook;
  resident_model_enabled=resident_model_refuse_offscreen=0;
}
