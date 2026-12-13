/* Measurement-only late held-DC harvest regression, using real GDI stores.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
static const struct u32_gdi *hm6m_graphics;
static HDC hm6m_dc;
static BOOL hm6m_inject;
static UINT hm6m_touched(HDC dc,RECT *r,UINT cap,DWORD age) {
  struct u32_window *w=u32_window(hm13_roots[0]);
  if (hm6m_inject && dc==hm6m_dc && w->paint_stage_epoch==w->paint_metric_epoch &&
      !w->paint_present_pending.n && !w->damage.n) {
    hm6m_inject=0;
    /* Presenter owns USER as thread 1. Thread 0's GDI unlock cannot
     * acquire USER to flush its retained DC; readiness must harvest it. */
    CHECK(ui_kernel_current()==1);
    ui_kernel_switch(0);hm6_r6_gdi_fill(hm6m_dc,0x0000ff);ui_kernel_switch(1);
  }
  return hm6m_graphics->touched(dc,r,cap,age);
}
static void hm6_measurement(const char *which) {
  BOOL native=strcmp(which,"ram")!=0,primary=!strcmp(which,"primary");
  resident_model_enabled=native;resident_model_reset();resident_model_bpp=16;
  resident_model_refuse_offscreen=primary;
  gm_scanout_pitch=1280;gm_scanout_bpp=16;gm_scanout_w=640;gm_scanout_h=480;
  extern int modeseam_inventory;modeseam_inventory=1;
  void (*saved_hook)(const struct ciuki_message *,BOOL)=desk_reply_hook;desk_reply_hook=seam_display_hook;
  hm13_saved_call=u32_backend.call;u32_backend.call=hm13_call;
  host_gdi_thread_id=ui_kernel_tid;
  hm13_roots[0]=gm_window(WS_POPUP|WS_VISIBLE,0,0,primary ? 640 : 160,primary ? 480 : 120,0,0x203040);
  gm_settle();ui_kernel_switch(1);CHECK(u32_thread());ui_kernel_switch(0);
  hm6_r6_activate(1);gm_settle();
  if (primary) CHECK(u32_display_primary(u32_window(hm13_roots[0])));
  u32_paint_page_end(u32_window(hm13_roots[0]),0);
  memset(hm13_published,0,sizeof(hm13_published));
  u32_flush_hold++;u32_paint_page_begin(u32_window(hm13_roots[0]));
  hm6m_dc=GetDC(hm13_roots[0]);CHECK(hm6m_dc);
  hm6_r6_gdi_fill(hm6m_dc,0xff0000);u32_flush_hold--;
  hm6m_graphics=u32_gdi;struct u32_gdi graphics=*u32_gdi;
  graphics.touched=hm6m_touched;u32_gdi=&graphics;hm6m_inject=1;
  ui_kernel_switch(1);u32_lock();u32_flush_now();
  struct u32_window *w=u32_window(hm13_roots[0]);
  printf("TRACE fx-hlmenu6m %s late harvest injected=%u damage=%u summaries=%u measuring=%u\n",
      which,!hm6m_inject,w->damage.n,hm13_published[0],w->paint_measuring);fflush(stdout);
  CHECK(!hm6m_inject && w->damage.n && !hm13_published[0] && w->paint_measuring);
  CHECK(hm6_pixel(5,5)==hl_pack(16,0xff0000));
  u32_gdi=hm6m_graphics;
  /* The later pixels must keep the original measurement through refusal. */
  if (native) {resident_model_fail_operation=CIUKI_PRESENT2D_SHOW;resident_model_fail_nth=1;}
  else {frame_inject_error=16;frame_inject_count=1;}
  ui_kernel_pause(40);u32_flush_now();
  CHECK(!hm13_published[0] && w->paint_measuring);
  frame_inject_count=0;resident_model_fail_nth=0;
  ui_kernel_pause(40);u32_flush_now();
  CHECK(hm13_published[0]==1 && !w->paint_measuring);
  CHECK(hm6_pixel(5,5)==hl_pack(16,0x0000ff));
  u32_unlock(0);ui_kernel_switch(0);
  CHECK(ReleaseDC(hm13_roots[0],hm6m_dc));gm_settle();CHECK(hm13_published[0]==1);
  CHECK(!ChangeDisplaySettingsA(0,0));CHECK(DestroyWindow(hm13_roots[0]));discard();
  host_gdi_thread_id=0;u32_backend.call=hm13_saved_call;desk_reply_hook=saved_hook;
  resident_model_enabled=0;resident_model_reset();
  puts("PASS fx-hlmenu6m summary waits for late held-DC damage, refusal and final publication exactly once");
}
