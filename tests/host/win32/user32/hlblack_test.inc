/* fx-hlblack: trial upd13f, Half-Life launcher at 640x480x16 (and Quake III's
 * 800x600 GDI phase). The records, in order: "gdi-primary" (the RAM back
 * buffer: the kernel refused resident storage while the accelerator was
 * still initialising), "present2d method=flip ... row=480", "first-frame
 * path=resident", "gdi-frame", periodic resident presents with bytes=0, a
 * black screen; after the desktop composed a dialog twice, "gdi-halted
 * error=22". Both sequences are replayed against the production USER/GDI
 * code and the independent VRAM model. */
static void test_hlblack_late_resident(unsigned bpp, DWORD(W32API *brush)(DWORD), BOOL(W32API *remove)(DWORD)) {
  DWORD red=bpp==16 ? 0xf800u : 0xff0000u, green=bpp==16 ? 0x7e0u : 0xff00u, blue=bpp==16 ? 0x1fu : 0xffu;
  resident_model_reset();resident_model_bpp=bpp;resident_model_refuse_primary=1;
  HWND root=CreateWindowExA(0,"USER fixture","HalfLifeLauncher",WS_VISIBLE|WS_POPUP,0,0,640,480,0,0,0,0);
  CHECK(root);u32_pump();ValidateRect(root,0);
  struct u32_window *w=u32_window(root);CHECK(w);
  hl_fill(w,(RECT){0,0,640,480},0xff0000);
  HDC held=GetDC(root);CHECK(held);
  struct dd_lease l;CHECK(!w32_user_display_lease(U32_PTR(root),640,480,bpp,&l) && l.active);
  u32_flush_now();
  /* gdi-primary: the back buffer, entered while CREATE is refused. */
  const struct u32_surface *back=u32_display_target(w);
  CHECK(back!=&w->surface && !resident_model_surfaces[0].id && !resident_model_shown);
  /* The accelerator becomes ready after the first RAM frame. Its retry
   * deadline must still wake an otherwise idle message wait. */
  resident_model_refuse_primary=0;
  unsigned reads=resident_model_reads,writes=resident_model_writes;
  CHECK(MsgWaitForMultipleObjects(0,0,0,1000,QS_ALLINPUT)==W32_WAIT_TIMEOUT);
  /* The shown allocation holds the launcher, not the cleared rows. */
  CHECK(resident_model_shown && resident_model_shown==resident_model_surfaces[0].id);
  CHECK(u32_display_target(w)==back);
  CHECK(resident_model_pixel(5,5)==red && resident_model_pixel(320,240)==red && resident_model_pixel(639,479)==red);
  CHECK(resident_model_writes>writes && resident_model_reads==reads);
  /* Later damage is uploaded too, and only the damage. */
  DWORD g=brush(0x00ff00),b=brush(0xff0000);RECT patch={10,12,16,18},patch2={100,100,110,110};
  CHECK(g && b && u32_gdi->fill(held,&patch,(HBRUSH)(uintptr_t)g));u32_damage(w,patch);
  hl_flushes(3,20);
  CHECK(resident_model_pixel(11,13)==green && resident_model_pixel(5,5)==red && resident_model_pixel(16,18)==red);
  CHECK(resident_model_reads==reads);
  /* The desktop composes (a dialog of the program) and gives the screen
   * back: the kernel forgot the allocation. The next damage alone must not
   * be all the new front shows. */
  resident_model_forget();
  CHECK(u32_gdi->fill(held,&patch2,(HBRUSH)(uintptr_t)b));u32_damage(w,patch2);
  hl_flushes(6,20);
  CHECK(resident_model_shown && resident_model_shown==resident_model_surfaces[0].id);
  CHECK(resident_model_pixel(5,5)==red && resident_model_pixel(11,13)==green && resident_model_pixel(101,101)==blue);
  CHECK(resident_model_pixel(639,479)==red && resident_model_reads==reads);
  CHECK(ReleaseDC(root,held) && remove(g) && remove(b));
  w32_user_display_release(U32_PTR(root));
  CHECK(u32_display_target(w)==(w->paint_buffered ? &w->paint_surface : &w->surface));
  CHECK(DestroyWindow(root));u32_pump();discard();
}
/* The same lease when the accelerator needs longer than the grace period
 * (trial upd13f, Quake III's 1024x768x16 leases: "first-frame ...
 * path=direct"): the first frame is a RAM FRAME at row 0, the resident
 * primary arrives afterwards in the offscreen rows, cleared. The first SHOW
 * must carry the whole launcher, not only the next damage. */
static void test_hlblack_resident_after_frame(unsigned bpp, DWORD(W32API *brush)(DWORD), BOOL(W32API *remove)(DWORD)) {
  DWORD red=bpp==16 ? 0xf800u : 0xff0000u, green=bpp==16 ? 0x7e0u : 0xff00u;
  for (unsigned windows=0;windows<2;windows++) {
    resident_model_reset();resident_model_bpp=bpp;resident_model_refuse_primary=1;
    HWND root=CreateWindowExA(0,"USER fixture","HalfLifeLauncher",WS_VISIBLE|WS_POPUP,0,0,640,480,0,0,0,0);
    /* windows: a second top-level window keeps the root from qualifying as
     * the primary; both become resident windows once storage exists. */
    HWND dialog=windows ? CreateWindowExA(0,"USER fixture","Quit",WS_VISIBLE|WS_POPUP,40,50,120,80,root,0,0,0) : 0;
    CHECK(root && (!windows || dialog));u32_pump();ValidateRect(root,0);
    if (dialog) ValidateRect(dialog,0);
    struct u32_window *w=u32_window(root);CHECK(w);
    hl_fill(w,(RECT){0,0,640,480},0xff0000);
    HDC held=GetDC(root);CHECK(held);
    unsigned frames=frame_calls; /* GDI may publish in the grant's pump. */
    struct dd_lease l;CHECK(!w32_user_display_lease(U32_PTR(root),640,480,bpp,&l) && l.active);
    CHECK(MsgWaitForMultipleObjects(0,0,0,1000,QS_ALLINPUT)==W32_WAIT_TIMEOUT);
    CHECK(frame_calls>frames && !resident_model_shown && !resident_model_surfaces[0].id);
    resident_model_refuse_primary=0;
    DWORD g=brush(0x00ff00);RECT patch={600,440,620,460};
    CHECK(g && u32_gdi->fill(held,&patch,(HBRUSH)(uintptr_t)g));u32_damage(w,patch);
    hl_flushes(12,20);
    CHECK(resident_model_shown && resident_model_shown==resident_model_surfaces[0].id);
    CHECK(resident_model_pixel(601,441)==green);
    CHECK(resident_model_pixel(5,5)==red && resident_model_pixel(320,240)==red && resident_model_pixel(639,479)==red);
    CHECK(ReleaseDC(root,held) && remove(g));
    w32_user_display_release(U32_PTR(root));
    CHECK(u32_display_target(w)==(w->paint_buffered ? &w->paint_surface : &w->surface));
    if (dialog) CHECK(DestroyWindow(dialog));
    CHECK(DestroyWindow(root));u32_pump();discard();
  }
}
static void test_hlblack_lost_windows(unsigned bpp, DWORD(W32API *brush)(DWORD), BOOL(W32API *remove)(DWORD)) {
  DWORD red=bpp==16 ? 0xf800u : 0xff0000u, green=bpp==16 ? 0x7e0u : 0xff00u;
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
  ValidateRect(root,0);ValidateRect(dialog,0);
  RECT update;CHECK(!GetUpdateRect(root,&update,0));
  /* gdi-resident-window, then the desktop composes and returns the screen. */
  resident_model_forget();
  DWORD blue=brush(0xff0000),g=brush(0x00ff00);RECT box={0,0,120,80};CHECK(blue && g);
  (void)u32_gdi->fill(popup,&box,(HBRUSH)(uintptr_t)blue); /* a dead handle: refused */
  u32_damage(d,box);
  hl_flushes(2*8+4,20); /* more attempts than GDI_FAIL_LIMIT */
  /* Not halted: the windows have storage again, the last picture USER
   * owned is on the screen, and the lost surfaces repaint (WM_PAINT). */
  CHECK(resident_model_shown && resident_model_shown==resident_model_surfaces[0].id);
  CHECK(u32_display_target(w)!=&w->surface && u32_display_target(d)!=&d->surface);
  CHECK(resident_model_pixel(5,5)==red && resident_model_pixel(639,479)==red);
  CHECK(GetUpdateRect(root,&update,0) && GetUpdateRect(dialog,&update,0));
  CHECK(u32_gdi->fill(popup,&box,(HBRUSH)(uintptr_t)g));u32_damage(d,box);
  hl_flushes(3,20);
  CHECK(resident_model_pixel(45,55)==green && resident_model_pixel(5,5)==red);
  /* A second composition (the trial's second dialog) recovers the same way. */
  resident_model_forget();
  u32_damage(d,box);
  hl_flushes(2*8+4,20);
  CHECK(resident_model_shown && resident_model_pixel(5,5)==red);
  CHECK(u32_gdi->fill(popup,&box,(HBRUSH)(uintptr_t)blue));u32_damage(d,box);
  hl_flushes(3,20);
  CHECK(resident_model_pixel(45,55)==(bpp==16 ? 0x1fu : 0xffu));
  ValidateRect(root,0);ValidateRect(dialog,0);
  CHECK(ReleaseDC(dialog,popup) && ReleaseDC(root,held) && remove(blue) && remove(g));
  w32_user_display_release(U32_PTR(root));
  CHECK(u32_display_target(w)==(w->paint_buffered ? &w->paint_surface : &w->surface) && u32_display_target(d)==(d->paint_buffered ? &d->paint_surface : &d->surface));
  CHECK(DestroyWindow(dialog) && DestroyWindow(root));u32_pump();discard();
}
/* The bound resident front (gdi-resident-primary) loses its allocation the
 * same way: its staging image returns to the window and is shown again. */
static void test_hlblack_lost_primary(unsigned bpp, DWORD(W32API *brush)(DWORD), BOOL(W32API *remove)(DWORD)) {
  DWORD red=bpp==16 ? 0xf800u : 0xff0000u, green=bpp==16 ? 0x7e0u : 0xff00u;
  resident_model_reset();resident_model_bpp=bpp;resident_model_refuse_offscreen=1;
  HWND root=CreateWindowExA(0,"USER fixture","HalfLifeLauncher",WS_VISIBLE|WS_POPUP,0,0,640,480,0,0,0,0);
  CHECK(root);u32_pump();ValidateRect(root,0);
  struct u32_window *w=u32_window(root);CHECK(w);
  hl_fill(w,(RECT){0,0,640,480},0xff0000);
  HDC held=GetDC(root);CHECK(held);
  struct dd_lease l;CHECK(!w32_user_display_lease(U32_PTR(root),640,480,bpp,&l) && l.active);
  CHECK(MsgWaitForMultipleObjects(0,0,0,1000,QS_ALLINPUT)==W32_WAIT_TIMEOUT);
  CHECK(u32_display_target(w)!=&w->surface && resident_model_shown && resident_model_pixel(5,5)==red);
  ValidateRect(root,0);
  resident_model_forget();
  DWORD g=brush(0x00ff00);RECT patch={10,12,16,18},update;CHECK(g);
  (void)u32_gdi->fill(held,&patch,(HBRUSH)(uintptr_t)g);u32_damage(w,patch);
  hl_flushes(2*8+4,20);
  CHECK(resident_model_shown && resident_model_shown==resident_model_surfaces[0].id);
  CHECK(u32_display_target(w)!=&w->surface);
  CHECK(resident_model_pixel(5,5)==red && resident_model_pixel(639,479)==red);
  CHECK(GetUpdateRect(root,&update,0));
  CHECK(u32_gdi->fill(held,&patch,(HBRUSH)(uintptr_t)g));u32_damage(w,patch);
  hl_flushes(3,20);
  CHECK(resident_model_pixel(11,13)==green && resident_model_pixel(5,5)==red);
  ValidateRect(root,0);
  CHECK(ReleaseDC(root,held) && remove(g));
  w32_user_display_release(U32_PTR(root));
  CHECK(u32_display_target(w)==(w->paint_buffered ? &w->paint_surface : &w->surface));
  CHECK(DestroyWindow(root));u32_pump();discard();
}
static void test_hlblack(void) {
  if (!host_gdi_proc) return;
  BOOL saved_modules=host_modules,saved_real=real_gdi;
  host_modules=real_gdi=resident_model_enabled=1;
  u32_gdi=0;u32_gdi_ensure();
  DWORD(W32API *brush)(DWORD)=host_gdi_proc("CreateSolidBrush");
  BOOL(W32API *remove)(DWORD)=host_gdi_proc("DeleteObject");
  CHECK(brush && remove);
  for (unsigned bpp=16;bpp<=32;bpp+=16) {
    test_hlblack_late_resident(bpp,brush,remove);
    test_hlblack_resident_after_frame(bpp,brush,remove);
    test_hlblack_lost_windows(bpp,brush,remove);
    test_hlblack_lost_primary(bpp,brush,remove);
  }
  resident_model_reset();resident_model_enabled=0;
  u32_set_gdi(&test_gdi);host_modules=saved_modules;real_gdi=saved_real;
  puts("PASS fx-hlblack USER resident present: a back-buffered primary uploads its damage before SHOW (16/32 bpp), a primary obtained after the first RAM frame gets a complete composition, lost resident allocations recover without a halt and repaint");
}
