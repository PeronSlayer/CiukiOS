/* Completed GL frames exempt only their actual drawable's queued client paint.
 * Exercise the real GDI write/publication boundary; the existing GL fixture
 * separately drives this same completion callback through SwapBuffers.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
extern BOOL W32API w32_user_gl_damage(DWORD);
static DWORD hm6_r11_pixel(HWND root,UINT x,UINT y) {
  const struct u32_surface *s=&u32_window(root)->surface;
  return w32_u32((uint8_t *)s->pixels+y*s->pitch+x*4)&0xffffff;
}
static void hm6_r11_schedule(BOOL primary,BOOL handoff,UINT scenario) {
  BOOL child=scenario!=2,blocked=scenario==0 || scenario==3;
  HWND root=gm_window(WS_POPUP|WS_VISIBLE,0,0,primary ? 640 : 96,primary ? 480 : 80,0,0x203040);
  CHECK(root);
  HWND drawable=child ? gm_window(WS_CHILD|WS_VISIBLE,20,20,16,16,root,0x203040) : root;
  CHECK(drawable);gm_settle();hm6_r6_activate(1);
  InvalidateRect(root,0,0);gm_settle();
  if(handoff)CHECK(!ChangeDisplaySettingsA(0,0));
  CHECK(u32_display_target(u32_window(root))->pixels!=u32_window(root)->surface.pixels);
  DWORD complete=hm6_r5_shared(root),child_complete=hm6_r11_pixel(root,25,25);CHECK(complete && child_complete);
  HDC parent_dc=GetDC(root),dc=child ? GetDC(drawable) : parent_dc;CHECK(parent_dc && dc);
  /* The pixel-format slots are shared with GDI; isolate the USER completion
   * contract without depending on a particular software renderer's colours. */
  u32_window(drawable)->pixel_format=1;
  if(blocked)u32_window(root)->pixel_format=1;
  PAINTSTRUCT ps={0};
  if(blocked) {
    CHECK(InvalidateRect(root,0,0));
    if(scenario==0)CHECK(ValidateRect(drawable,0));
    if(scenario==3)CHECK(BeginPaint(root,&ps));
    hm6_r6_gdi_fill(parent_dc,0x0000ff);
    u32_flush_now();CHECK(hm6_r5_shared(root)==complete);
  }
  /* Match the review reproduction: only the parent has queued WM_PAINT.
   * Other schedules deliberately leave the drawable's own paint queued. */
  if(scenario!=0)CHECK(InvalidateRect(drawable,0,0));
  for(UINT frame=0;frame<3;frame++) {
    DWORD colour=frame==1 ? 0x00ff00 : 0xff0000;
    u32_flush_hold++;hm6_r6_gdi_fill(dc,colour);u32_flush_hold--;
    UINT presents=sent_count(DESK_V3_PRESENT);
    CHECK(w32_user_gl_damage(U32_PTR(dc)));
    CHECK(GetUpdateRect(drawable,0,0)==(scenario!=0)); /* Swapping never validates WM_PAINT. */
    DWORD pixel=hm6_r11_pixel(root,child ? 25 : 5,child ? 25 : 5);
    printf("TRACE fx-hlmenu6 r11 scenario=%u handoff=%u frame=%u parent=%x drawable=%x presents=%u\n",
        scenario,handoff,frame,hm6_r5_shared(root),pixel,sent_count(DESK_V3_PRESENT)-presents);fflush(stdout);
    CHECK(pixel==(blocked ? child_complete : colour));
    CHECK(sent_count(DESK_V3_PRESENT)==presents+(blocked ? 0u : 1u));
    if(blocked) {
      CHECK(hm6_r5_shared(root)==complete);
      if(scenario==0)CHECK(GetUpdateRect(root,0,0));
    }
  }
  if(blocked) {
    if(scenario==3)CHECK(EndPaint(root,&ps));
    else CHECK(ValidateRect(root,0));
    /* Parent validation can include children. Queue the drawable's client
     * paint independently again before testing completion after the hold. */
    CHECK(InvalidateRect(drawable,0,0));
    CHECK(w32_user_gl_damage(U32_PTR(dc)));
    CHECK(hm6_r5_shared(root)==0x0000ff && hm6_r11_pixel(root,25,25)==0xff0000);
    CHECK(GetUpdateRect(drawable,0,0));
  }
  CHECK(ReleaseDC(root,parent_dc));if(child)CHECK(ReleaseDC(drawable,dc));
  if(!handoff)CHECK(!ChangeDisplaySettingsA(0,0));
  CHECK(DestroyWindow(root));discard();outgoing_count=0;
}
static void hm6_round11(const char *only) {
  BOOL primary=strstr(only,"primary")!=0;
  gm_scanout_pitch=640*2;gm_scanout_bpp=16;gm_scanout_w=640;gm_scanout_h=480;
  resident_model_enabled=primary || strstr(only,"native");resident_model_reset();resident_model_bpp=16;
  resident_model_refuse_offscreen=primary;
  extern int modeseam_inventory;modeseam_inventory=1;
  void (*saved_hook)(const struct ciuki_message *,BOOL)=desk_reply_hook;desk_reply_hook=seam_display_hook;
  DWORD (*saved_ticks)(void)=u32_backend.ticks;hm6_sequence_clock=u32_ticks();u32_backend.ticks=hm6_sequence_ticks;
  UINT scenario=!strncmp(only,"parent-paint",12) ? 0 : !strncmp(only,"child-frame",11) ? 1 :
      !strncmp(only,"top-frame",9) ? 2 : 3;
  hm6_r11_schedule(primary,strstr(only,"handoff")!=0,scenario);
  printf("PASS fx-hlmenu6 r11 %s schedules=1 frames=3\n",only);
  u32_backend.ticks=saved_ticks;desk_reply_hook=saved_hook;resident_model_enabled=0;resident_model_reset();
}
