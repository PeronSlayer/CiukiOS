/* fx-hlblack2: the rest of the resident-presentation class (trial upd13f,
 * Half-Life launcher at 640x480x16).
 *  - "syscall-slow ... name=Display op=513 action=9 ... ms=396": a resident
 *    window read its whole surface back from video memory for a software
 *    primitive after an engine draw.
 *  - "present_lease=compose ... desktop=1": the desktop composed the window
 *    surfaces while the launcher's picture lived in video memory (or in the
 *    primary's back buffer), so it showed the image of an earlier moment.
 * Production USER and gdi32 against the independent VRAM model. */
static DWORD hl2_shared(const struct u32_window *w, unsigned x, unsigned y) {
  return w32_u32((const uint8_t *)w->surface.pixels + y * w->surface.pitch + x * 4) & 0xffffffu;
}
static BOOL hl2_green(DWORD v) { return !(v & 0xff00ffu) && (v & 0xff00u) >= 0xf800u; }
static BOOL hl2_blue(DWORD v) { return !(v & 0xffff00u) && (v & 0xffu) >= 0xf8u; }
static BOOL hl2_red(DWORD v) { return !(v & 0x00ffffu) && (v & 0xff0000u) >= 0xf80000u; }
/* Resident windows: no readback for software drawing, and the desktop's
 * composition gets the current picture. QUIET: nothing of the program is
 * drawn while the desktop composes (a system dialog over an idle program). */
static void test_hlblack2_windows(unsigned bpp, BOOL quiet, DWORD(W32API *brush)(DWORD), BOOL(W32API *remove)(DWORD)) {
  DWORD(W32API *set_pixel)(DWORD,int,int,DWORD)=host_gdi_proc("SetPixel");
  DWORD(W32API *get_pixel)(DWORD,int,int)=host_gdi_proc("GetPixel");
  CHECK(set_pixel && get_pixel);
  DWORD red=bpp==16 ? 0xf800u : 0xff0000u, green=bpp==16 ? 0x7e0u : 0xff00u, blue=bpp==16 ? 0x1fu : 0xffu;
  resident_model_reset();resident_model_bpp=bpp;
  HWND root=CreateWindowExA(0,"USER fixture","HalfLifeLauncher",WS_VISIBLE|WS_POPUP,0,0,640,480,0,0,0,0);
  HWND dialog=CreateWindowExA(0,"USER fixture","Quit",WS_VISIBLE|WS_POPUP,40,50,120,80,root,0,0,0);
  CHECK(root && dialog);u32_pump();
  struct u32_window *w=u32_window(root),*d=u32_window(dialog);
  ValidateRect(root,0);ValidateRect(dialog,0);
  hl_fill(w,(RECT){0,0,640,480},0xff0000);
  HDC held=GetDC(root),popup=GetDC(dialog);CHECK(held && popup);
  struct dd_lease l;CHECK(!w32_user_display_lease(U32_PTR(root),640,480,bpp,&l) && l.active);
  CHECK(MsgWaitForMultipleObjects(0,0,0,1000,QS_ALLINPUT)==W32_WAIT_TIMEOUT);
  CHECK(u32_display_target(w)!=&w->surface && u32_display_target(d)!=&d->surface);
  CHECK(resident_model_shown && resident_model_pixel(5,5)==red);
  /* The launcher's video thread: a fill, then software drawing on the
   * same RAM window shadow. Only admitted composition touches VRAM. */
  DWORD g=brush(0x00ff00),b=brush(0xff0000);RECT patch={200,100,264,148},box={0,0,120,80};CHECK(g && b);
  unsigned reads=resident_model_reads,fills=resident_model_fills,writes=resident_model_writes;
  CHECK(u32_gdi->fill(held,&patch,(HBRUSH)(uintptr_t)g));
  CHECK(resident_model_fills==fills);
  CHECK(set_pixel(U32_PTR(held),300,200,0x00ff00)!=0xffffffffu);
  CHECK(get_pixel(U32_PTR(held),210,110)==0x00ff00u && get_pixel(U32_PTR(held),5,5)==0x0000ffu);
  /* The completed GetDC fill may already be composed between API calls;
   * it still uses WRITE + COPY/SHOW, with no destination readback. */
  CHECK(resident_model_reads==reads && resident_model_writes>=writes);
  u32_damage(w,patch);u32_damage(w,(RECT){300,200,301,201});
  hl_flushes(3,20);
  CHECK(resident_model_pixel(210,110)==green && resident_model_pixel(300,200)==green && resident_model_pixel(5,5)==red);
  CHECK(resident_model_reads==reads && resident_model_writes>writes);
  /* The desktop retains the latest complete picture before takeover too. */
  CHECK(hl2_green(hl2_shared(w,210,110)));
  ValidateRect(root,0);ValidateRect(dialog,0);
  /* The desktop composes (compose desktop=1). */
  UINT updates=sent_count(DESK_DAMAGE);
  resident_model_compose(1);
  if (quiet) hl_flushes(20,20); /* no event: the watch finds it */
  else {
    CHECK(u32_gdi->fill(popup,&box,(HBRUSH)(uintptr_t)b)); /* RAM remains writable during takeover */
    u32_damage(d,box);
    hl_flushes(4,20);
  }
  /* Every picture is back on its window surface, current, without a
   * readback, and the desktop was told. */
  CHECK(u32_display_target(w)==(w->paint_buffered ? &w->paint_surface : &w->surface) && u32_display_target(d)==(d->paint_buffered ? &d->paint_surface : &d->surface));
  CHECK(hl2_green(hl2_shared(w,210,110)) && hl2_green(hl2_shared(w,300,200)) && hl2_red(hl2_shared(w,5,5)));
  CHECK(resident_model_reads==reads);
  RECT update;CHECK(GetUpdateRect(root,&update,0));
  /* Drawing during the composition reaches the window surface and the
   * desktop; the kernel is asked nothing but the probe. */
  ValidateRect(root,0);ValidateRect(dialog,0);
  hl_flushes(2,20);
  CHECK(sent_count(DESK_DAMAGE)>updates); /* the retained redraw is now complete */
  unsigned refused=resident_model_refused;updates=sent_count(DESK_DAMAGE);
  RECT patch2={400,300,420,320};
  CHECK(u32_gdi->fill(held,&patch2,(HBRUSH)(uintptr_t)b));u32_damage(w,patch2);
  u32_flush_now();
  CHECK(hl2_blue(hl2_shared(w,410,310)) && sent_count(DESK_DAMAGE)>updates);
  CHECK(resident_model_refused<=refused+1 && !resident_model_shown);
  CHECK(u32_display_gdi_due()<=100);
  /* The desktop gives the screen back (compose desktop=0): a new primary,
   * the whole picture, resident windows again. */
  resident_model_compose(0);
  hl_flushes(16,20);
  CHECK(resident_model_shown && resident_model_shown==resident_model_surfaces[0].id);
  CHECK(resident_model_pixel(5,5)==red && resident_model_pixel(210,110)==green && resident_model_pixel(410,310)==blue);
  CHECK(resident_model_pixel(639,479)==red && resident_model_reads==reads);
  CHECK(u32_display_target(w)!=&w->surface);
  ValidateRect(root,0);ValidateRect(dialog,0);
  CHECK(ReleaseDC(dialog,popup) && ReleaseDC(root,held) && remove(g) && remove(b));
  w32_user_display_release(U32_PTR(root));
  CHECK(u32_display_target(w)==(w->paint_buffered ? &w->paint_surface : &w->surface) && u32_display_target(d)==(d->paint_buffered ? &d->paint_surface : &d->surface));
  CHECK(DestroyWindow(dialog) && DestroyWindow(root));u32_pump();discard();
}
/* The back-buffered primary (gdi-primary: no resident storage at all, RAM
 * frames): its lease-format buffer is not the window surface either. */
static void test_hlblack2_back_buffer(unsigned bpp, DWORD(W32API *brush)(DWORD), BOOL(W32API *remove)(DWORD)) {
  resident_model_reset();resident_model_bpp=bpp;resident_model_refuse_primary=1;
  HWND root=CreateWindowExA(0,"USER fixture","HalfLifeLauncher",WS_VISIBLE|WS_POPUP,0,0,640,480,0,0,0,0);
  CHECK(root);u32_pump();ValidateRect(root,0);
  struct u32_window *w=u32_window(root);CHECK(w);
  hl_fill(w,(RECT){0,0,640,480},0xff0000);
  HDC held=GetDC(root);CHECK(held);
  struct dd_lease l;CHECK(!w32_user_display_lease(U32_PTR(root),640,480,bpp,&l) && l.active);
  unsigned frames=frame_calls;
  CHECK(MsgWaitForMultipleObjects(0,0,0,1000,QS_ALLINPUT)==W32_WAIT_TIMEOUT);
  CHECK(frame_calls>frames && u32_display_target(w)!=&w->surface && !resident_model_surfaces[0].id);
  DWORD g=brush(0x00ff00);RECT patch={200,100,264,148},patch2={10,10,20,20};CHECK(g);
  CHECK(u32_gdi->fill(held,&patch,(HBRUSH)(uintptr_t)g));u32_damage(w,patch);
  hl_flushes(3,20);
  CHECK(hl2_green(hl2_shared(w,210,110))); /* latest completed desktop snapshot */
  ValidateRect(root,0);
  UINT updates=sent_count(DESK_DAMAGE);
  resident_model_compose(1);
  CHECK(u32_gdi->fill(held,&patch2,(HBRUSH)(uintptr_t)g));u32_damage(w,patch2);
  hl_flushes(6,20);
  CHECK(u32_display_target(w)==(w->paint_buffered ? &w->paint_surface : &w->surface));
  CHECK(hl2_green(hl2_shared(w,210,110)) && hl2_green(hl2_shared(w,12,12)) && hl2_red(hl2_shared(w,5,5)));
  CHECK(sent_count(DESK_DAMAGE)>updates);
  frames=frame_calls;
  resident_model_compose(0);
  hl_flushes(16,20);
  CHECK(frame_calls>frames && u32_display_target(w)!=&w->surface);
  CHECK(ReleaseDC(root,held) && remove(g));
  w32_user_display_release(U32_PTR(root));
  CHECK(u32_display_target(w)==(w->paint_buffered ? &w->paint_surface : &w->surface));
  CHECK(DestroyWindow(root));u32_pump();discard();
}
static void test_hlblack2(void) {
  if (!host_gdi_proc) return;
  BOOL saved_modules=host_modules,saved_real=real_gdi;
  host_modules=real_gdi=resident_model_enabled=1;
  u32_gdi=0;u32_gdi_ensure();
  DWORD(W32API *brush)(DWORD)=host_gdi_proc("CreateSolidBrush");
  BOOL(W32API *remove)(DWORD)=host_gdi_proc("DeleteObject");
  CHECK(brush && remove);
  for (unsigned bpp=16;bpp<=32;bpp+=16) {
    test_hlblack2_windows(bpp,0,brush,remove);
    test_hlblack2_windows(bpp,1,brush,remove);
    test_hlblack2_back_buffer(bpp,brush,remove);
  }
  resident_model_reset();resident_model_enabled=0;
  u32_set_gdi(&test_gdi);host_modules=saved_modules;real_gdi=saved_real;
  puts("PASS fx-hlblack2 USER resident coherence: RAM fill and software drawing read nothing back (16/32 bpp), a composition by the desktop gets every window's current picture (resident windows, idle program, back-buffered primary) and the screen returns complete");
}
