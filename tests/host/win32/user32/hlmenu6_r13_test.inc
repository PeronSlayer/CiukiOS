/* Review regressions: style-sensitive exposure and publication ownership.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
static HWND hm13_roots[2];
static UINT hm13_published[2];
static DWORD hm13_begin_tid;
static int32_t (*hm13_saved_call)(void *,DWORD);
static int32_t hm13_call(void *record,DWORD bytes) {
  const struct ciuki_w32_diagnostic *a=record;
  if (bytes==sizeof(*a) && a->header.operation==W32_DIAGNOSTIC && a->kind==CIUKI_W32_DIAG_PAINT) {
    struct ciuki_w32_paint q;memcpy(&q,a->payload,sizeof(q));
    if (q.action==CIUKI_W32_PAINT_BEGIN) hm13_begin_tid=q.owner_tid;
    for (UINT i=0;i<2;i++) if (q.hwnd==U32_PTR(hm13_roots[i]) && q.action==CIUKI_W32_PAINT_PUBLISH)
      hm13_published[i]++;
    return 0;
  }
  return hm13_saved_call(record,bytes);
}
static void hm13_siblings(void) {
  UINT cases=0;
  for (UINT clipped=0;clipped<2;clipped++) for (UINT transparent=0;transparent<2;transparent++)
    for (UINT action=0;action<3;action++) {
      HWND root=gm_window(WS_POPUP|WS_VISIBLE,0,0,160,120,0,0x203040);
      HWND lower=gm_window(WS_CHILD|WS_VISIBLE|(clipped ? WS_CLIPSIBLINGS : 0),20,20,40,40,root,0xff0000);
      HWND cover=gm_window(WS_CHILD|WS_VISIBLE,10,10,80,80,root,0x00ff00);
      if (transparent) SetWindowLongA(cover,GWL_EXSTYLE,0x20);
      CHECK(SetWindowPos(cover,HWND_TOP,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE));gm_settle();
      HDC dc=GetDC(lower);CHECK(dc);gm_fill(dc,(RECT){0,0,40,40},0xff0000);CHECK(ReleaseDC(lower,dc));u32_flush_now();
      BOOL suppressed=clipped && !transparent;
      if (!suppressed) CHECK(hm6_r11_pixel(root,25,25)==0xff0000);
      if (action==0) ShowWindow(lower,0);
      else if (action==1) CHECK(SetWindowPos(lower,0,110,20,40,40,SWP_NOZORDER|SWP_NOACTIVATE));
      else CHECK(DestroyWindow(lower));
      /* Even if USER dispatches erase immediately, the sibling's paint
       * must restore the overlap an unclipped child could overwrite. */
      if (!suppressed) CHECK(GetUpdateRect(cover,0,0));
      gm_settle();CHECK(hm6_r11_pixel(root,25,25)==0x00ff00);
      CHECK(DestroyWindow(root));discard();cases++;
    }
  printf("PASS fx-hlmenu6 r13 sibling styles/transparent/hide/move/destroy cases=%u\n",cases);
}
static void hm13_fail_next(void) {frame_inject_error=16;frame_inject_count=1;}
static void hm13_rectangles(BOOL native,BOOL split) {
  hm13_roots[0]=gm_window(WS_POPUP|WS_VISIBLE,0,0,80,64,0,0x203040);
  hm13_roots[1]=gm_window(WS_POPUP|WS_VISIBLE,400,300,80,64,0,0x004000);
  gm_settle();hm6_r6_activate(1);gm_settle();
  struct dd_lease l;CHECK(!w32_user_display_lease(U32_PTR(hm13_roots[0]),640,480,16,&l));
  w32_user_display_presented(l.token,l.generation);gm_settle();
  for (UINT i=0;i<2;i++) u32_paint_page_end(u32_window(hm13_roots[i]),0);
  memset(hm13_published,0,sizeof(hm13_published));
  u32_flush_hold++;
  for (UINT i=0;i<(split ? 1u : 2u);i++) {
    if (split) {
      struct u32_window *w=u32_window(hm13_roots[0]);u32_paint_page_begin(w);
      HDC dc=GetDC(w->handle);CHECK(dc);
      gm_fill(dc,(RECT){0,0,4,4},0xff0000);gm_fill(dc,(RECT){70,54,74,58},0xff0000);
      CHECK(ReleaseDC(w->handle,dc));
    } else {
      CHECK(InvalidateRect(hm13_roots[i],0,0));SendMessageA(hm13_roots[i],WM_PAINT,0,0);
    }
  }
  u32_flush_hold--;
  if (native) {resident_model_fail_operation=CIUKI_PRESENT2D_SHOW;resident_model_fail_nth=2;}
  else frame_during=hm13_fail_next;
  u32_flush_now();
  printf("TRACE fx-hlmenu6 r13 partial-submit native=%u split=%u summaries=%u,%u measuring=%u,%u\n",
      native,split,hm13_published[0],hm13_published[1],u32_window(hm13_roots[0])->paint_measuring,
      u32_window(hm13_roots[1])->paint_measuring);fflush(stdout);
  CHECK(hm13_published[0]+hm13_published[1]==(split ? 0u : 1u));
  CHECK(u32_window(hm13_roots[0])->paint_measuring || u32_window(hm13_roots[1])->paint_measuring);
  frame_during=0;frame_inject_count=0;resident_model_fail_nth=0;
  ui_kernel_pause(40);u32_flush_now();gm_settle();
  CHECK(hm13_published[0]==1 && hm13_published[1]==(split ? 0u : 1u));
  CHECK(!ChangeDisplaySettingsA(0,0));
  CHECK(DestroyWindow(hm13_roots[1]) && DestroyWindow(hm13_roots[0]));discard();
  puts("PASS fx-hlmenu6 r13 summaries wait for their own final accepted rectangle and retry");
}
static void hm13_composition(void) {
  hm13_roots[0]=gm_window(WS_POPUP|WS_VISIBLE,0,0,160,120,0,0x203040);gm_settle();
  hm6_r6_activate(1);gm_settle();resident_model_compose(1);
  /* The first failed submit triggers the composition probe. */
  CHECK(InvalidateRect(hm13_roots[0],0,0));gm_settle();
  memset(hm13_published,0,sizeof(hm13_published));
  for (UINT i=0;i<2;i++) {
    CHECK(InvalidateRect(hm13_roots[0],0,0));gm_settle();
    CHECK(hm13_published[0]==i+1 && !u32_window(hm13_roots[0])->paint_measuring);
  }
  resident_model_compose(0);CHECK(!ChangeDisplaySettingsA(0,0));CHECK(DestroyWindow(hm13_roots[0]));discard();
  puts("PASS fx-hlmenu6 r13 leased desktop composition completes each acknowledged page once");
}
static void hm13_owner(void) {
  HWND root=gm_window(WS_POPUP|WS_VISIBLE,0,0,160,120,0,0x203040);gm_settle();
  hm6_r6_activate(1);gm_settle();
  u32_paint_page_end(u32_window(root),0);
  DWORD gui=u32_window(root)->tid;hm13_begin_tid=0;
  ui_kernel_switch(1);CHECK(u32_thread() && u32_tid()!=gui);
  CHECK(InvalidateRect(root,0,0));ui_kernel_switch(0);
  CHECK(hm13_begin_tid==gui);gm_settle();CHECK(!ChangeDisplaySettingsA(0,0));
  CHECK(DestroyWindow(root));discard();
  puts("PASS fx-hlmenu6 r13 worker invalidation identifies the GUI paint owner");
}
static void hm6_round13(const char *which) {
  BOOL native=strstr(which,"native") || !strcmp(which,"composition");
  resident_model_enabled=native;resident_model_reset();resident_model_bpp=16;
  gm_scanout_pitch=1280;gm_scanout_bpp=16;gm_scanout_w=640;gm_scanout_h=480;
  extern int modeseam_inventory;modeseam_inventory=1;
  void (*saved_hook)(const struct ciuki_message *,BOOL)=desk_reply_hook;desk_reply_hook=seam_display_hook;
  hm13_saved_call=u32_backend.call;u32_backend.call=hm13_call;
  if (!strcmp(which,"siblings")) hm13_siblings();
  else if (!strcmp(which,"owner")) hm13_owner();
  else if (!strcmp(which,"composition")) hm13_composition();
  else hm13_rectangles(native,strstr(which,"split")!=0);
  u32_backend.call=hm13_saved_call;desk_reply_hook=saved_hook;resident_model_enabled=0;resident_model_reset();
}
