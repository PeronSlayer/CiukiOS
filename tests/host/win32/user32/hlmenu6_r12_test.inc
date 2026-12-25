/* Boot 171 order, authored resources, independently observed transport.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
static UINT hm12_erases,hm12_summaries,hm12_begins;
static BOOL hm12_reexpose;
static struct ciuki_w32_paint hm12_last;
static int32_t (*hm12_saved_call)(void *,DWORD);
static int32_t hm12_call(void *record,DWORD bytes) {
  const struct ciuki_w32_diagnostic *a=record;
  if (bytes==sizeof(*a) && a->header.operation==W32_DIAGNOSTIC && a->kind==CIUKI_W32_DIAG_PAINT) {
    struct ciuki_w32_paint q;memcpy(&q,a->payload,sizeof(q));
    hm12_begins+=q.action==CIUKI_W32_PAINT_BEGIN;
    if (q.action==CIUKI_W32_PAINT_PUBLISH) {hm12_last=q;hm12_summaries++;}
    return 0;
  }
  return hm12_saved_call(record,bytes);
}
static LRESULT W32API hm12_proc(HWND h,UINT m,WPARAM wp,LPARAM lp) {
  if (m==WM_PAINT && hm12_reexpose) {
    hm12_reexpose=0;ShowWindow(h,0);ShowWindow(h,5);return 0;
  }
  if (m==WM_ERASEBKGND) {
    hm12_erases++;
    PAINTSTRUCT ps;HDC dc=BeginPaint(h,&ps);CHECK(dc);
    RECT all;GetClientRect(h,&all);
    resident_model_raster=1;hm6_bitmap_draw(dc,all,1);resident_model_raster=0;
    CHECK(EndPaint(h,&ps));return 1;
  }
  if (m==WM_DRAWITEM) {
    DRAWITEMSTRUCT *item=(void *)lp;
    resident_model_raster=1;hm6_bitmap_draw(item->hDC,item->rcItem,0);resident_model_raster=0;
    return 1;
  }
  return DefWindowProcA(h,m,wp,lp);
}
static uint64_t hm12_wall(void) {
  struct timespec t;CHECK(!clock_gettime(CLOCK_MONOTONIC,&t));
  return (uint64_t)t.tv_sec*1000000000ull+t.tv_nsec;
}
static void hm12_resources(void) {
  w32_put32(hm6_bitmap,40);w32_put32(hm6_bitmap+4,640);w32_put32(hm6_bitmap+8,480);
  w32_put16(hm6_bitmap+12,1);w32_put16(hm6_bitmap+14,24);
  memset(hm6_bitmap+40,128,sizeof(hm6_bitmap)-40);
  w32_put32(hm6_button_bitmap,40);w32_put32(hm6_button_bitmap+4,196);w32_put32(hm6_button_bitmap+8,26);
  w32_put16(hm6_button_bitmap+12,1);w32_put16(hm6_button_bitmap+14,24);
  memset(hm6_button_bitmap+40,224,sizeof(hm6_button_bitmap)-40);
  w32_put16(hm6_strings,1);w32_put16(hm6_strings+2,'x');
  mbi_find=hm6_find;mbi_bytes=hm6_bytes;
}
static void hm12_page(const char *which) {
  hm12_resources();
  WNDCLASSA wc={.lpfnWndProc=hm12_proc,.lpszClassName="hlmenu6 r12 page"};CHECK(RegisterClassA(&wc));
  HWND root=CreateWindowExA(0,wc.lpszClassName,"",WS_POPUP,0,0,640,480,0,0,0,0);CHECK(root);
  HWND children[9];
  for (UINT i=0;i<9;i++) {
    children[i]=CreateWindowExA(0,"BUTTON","",WS_CHILD|WS_VISIBLE|BS_OWNERDRAW,
        50,180+32*i,196,26,root,(HMENU)(uintptr_t)(1016+i),0,0);CHECK(children[i]);
  }
  struct dd_lease l;CHECK(!w32_user_display_lease(U32_PTR(root),640,480,16,&l));
  hm12_saved_call=u32_backend.call;u32_backend.call=hm12_call;
  ShowWindow(root,5);
  /* The erase handler used BeginPaint; queued child paints still hold the
   * complete page. Repeated shows/text/state changes paint each child. */
  CHECK(hm12_erases==1);
  for (UINT i=0;i<9;i++) {ShowWindow(children[i],5);UpdateWindow(children[i]);}
  gm_settle();
  /* Second real invalidation: the resident allocation now exists. This
   * catches the expensive per-primitive display work of the old seam. */
  UINT erases=hm12_erases,summaries=hm12_summaries;
  resident_model_raster_ops=0;resident_model_read_bytes=0;
  uint64_t start=hm12_wall();
  CHECK(InvalidateRect(root,0,1));u32_erase_now(root,0);
  for (UINT i=0;i<9;i++) {
    HWND c=children[i];ShowWindow(c,5);SetWindowTextA(c,"x");SendMessageA(c,0xf3 /* BM_SETSTATE */,1,0);
    UpdateWindow(c);CHECK(!GetUpdateRect(root,0,0));
  }
  gm_settle();
  uint64_t elapsed=hm12_wall()-start;
  printf("TRACE fx-hlmenu6 r12 boot171 wall_us=%llu root_erases=%u raster_ops=%u read_bytes=%llu summaries=%u\n",
      (unsigned long long)(elapsed/1000),hm12_erases,resident_model_raster_ops,
      (unsigned long long)resident_model_read_bytes,hm12_summaries);fflush(stdout);
  CHECK(hm12_erases==erases+1);
  if (!strcmp(which,"raster")) CHECK(!resident_model_raster_ops && !resident_model_read_bytes);
  if (!strcmp(which,"summary")) {
    CHECK(hm12_begins && hm12_summaries==summaries+1 && hm12_last.erase_count==1 &&
        hm12_last.paint_count>=9 && hm12_last.draw_count>=9 && !hm12_last.vram_read_lo);
    /* An old callback returning after hide/show cannot count toward the
     * newly exposed page or finish its summary. */
    CHECK(InvalidateRect(root,0,1));hm12_reexpose=1;SendMessageA(root,WM_PAINT,0,0);
    for (UINT i=0;i<9;i++) UpdateWindow(children[i]);gm_settle();
    CHECK(hm12_last.erase_count==1 && hm12_last.paint_count==9 && hm12_last.draw_count==9);
  }
  if (!strcmp(which,"exposure")) {
    HWND lower=CreateWindowExA(0,"STATIC","",WS_CHILD|WS_VISIBLE|WS_CLIPSIBLINGS,300,200,40,40,root,0,0,0);CHECK(lower);
    HWND cover=CreateWindowExA(0,"STATIC","",WS_CHILD|WS_VISIBLE,290,190,80,80,root,0,0,0);CHECK(cover);
    CHECK(SetWindowPos(cover,HWND_TOP,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE));
    gm_settle();ValidateRect(root,0);erases=hm12_erases;
    CHECK(SetWindowPos(lower,0,310,210,40,40,SWP_NOZORDER|SWP_NOACTIVATE));
    CHECK(!GetUpdateRect(root,0,0) && hm12_erases==erases);
    ShowWindow(lower,0);CHECK(!GetUpdateRect(root,0,0) && hm12_erases==erases);
    /* A real uncovered area still invalidates and erases once. */
    erases=hm12_erases;ShowWindow(cover,0);UpdateWindow(root);CHECK(hm12_erases==erases+1);
  }
  w32_user_display_release(U32_PTR(root));CHECK(DestroyWindow(root));u32_backend.call=hm12_saved_call;
  mbi_find=0;mbi_bytes=0;
  puts("PASS fx-hlmenu6 r12 page");
}
static void hm12_overwrite(void) {
  DWORD(W32API *compatible)(DWORD)=host_gdi_proc("CreateCompatibleDC");
  DWORD(W32API *select)(DWORD,DWORD)=host_gdi_proc("SelectObject");
  DWORD(W32API *create)(DWORD,const void *,UINT,void **,HANDLE,DWORD)=host_gdi_proc("CreateDIBSection");
  BOOL(W32API *stretch)(DWORD,int,int,int,int,DWORD,int,int,int,int,DWORD)=host_gdi_proc("StretchBlt");
  BOOL(W32API *delete_dc)(DWORD)=host_gdi_proc("DeleteDC");
  HWND root=gm_window(WS_POPUP|WS_VISIBLE,0,0,640,480,0,0x203040);CHECK(root);gm_settle();
  resident_model_refuse_offscreen=1;
  HDC held=GetDC(root);CHECK(held);struct dd_lease l;
  CHECK(!w32_user_display_lease(U32_PTR(root),640,480,16,&l));gm_settle();
  struct {DWORD size;LONG width,height;uint16_t planes,bpp;DWORD compression,bytes;
      LONG xppm,yppm;DWORD used,important;} info={40,640,-480,1,24,0,0,0,0,0,0};
  void *bits=0;DWORD memory=compatible(0),bitmap=create(memory,&info,0,&bits,0,0);CHECK(memory && bitmap);
  memset(bits,0x80,640*480*3);DWORD old=select(memory,bitmap);CHECK(old);
  resident_model_slow_read_ns=4000;resident_model_read_bytes=0;
  uint64_t start=hm12_wall();
  /* An independent DirectDraw writer advanced the shared front. A full
   * opaque replacement needs none of those destination pixels. The
   * deliberately slow model is 0.25 MB/s, not a measured T23 bandwidth. */
  w32_user_display_presented(l.token,l.generation);
  CHECK(stretch(U32_PTR(held),0,0,640,480,memory,0,0,640,480,0xcc0020));
  uint64_t elapsed=hm12_wall()-start;resident_model_slow_read_ns=0;
  printf("TRACE fx-hlmenu6 r12 slow-read ns_per_byte=4000 pages=1 wall_us=%llu page_us=%llu read_bytes=%llu\n",
      (unsigned long long)(elapsed/1000),(unsigned long long)(elapsed/1000),
      (unsigned long long)resident_model_read_bytes);fflush(stdout);
  CHECK(!resident_model_read_bytes && elapsed<100000000ull);
  CHECK(select(memory,old) && gm_delete(bitmap) && delete_dc(memory));
  CHECK(ReleaseDC(root,held));w32_user_display_release(U32_PTR(root));CHECK(DestroyWindow(root));
  puts("PASS fx-hlmenu6 r12 complete overwrite avoids stale destination readback");
}
static void hm6_round12(const char *which) {
#ifdef U32_TEST_EXTERNAL_MODULES
  /* Same resource mechanism as hm6_benchmark; the dialogs adapter supplies
   * resource_find/resource_bytes and supports this replay too. */
#endif
  resident_model_enabled=1;resident_model_reset();resident_model_bpp=16;
  gm_scanout_pitch=1280;gm_scanout_bpp=16;gm_scanout_w=640;gm_scanout_h=480;
  extern int modeseam_inventory;modeseam_inventory=1;
  void (*saved_hook)(const struct ciuki_message *,BOOL)=desk_reply_hook;desk_reply_hook=seam_display_hook;
  if (!strcmp(which,"generated")) {
    resident_model_raster_audit=1;
    for (UINT t=0;t<3;t++) {
      resident_model_raster_ops=0;
      hm6_round8(t==0 ? "generated-ram" : t==1 ? "generated-native" : "generated-primary");
    }
    resident_model_raster_audit=0;
    puts("PASS fx-hlmenu6 r12 generated DC origins/transports use RAM raster with zero VRAM reads/submissions");
  } else if (!strcmp(which,"overwrite")) hm12_overwrite();else hm12_page(which);
  desk_reply_hook=saved_hook;resident_model_enabled=0;resident_model_reset();
}
