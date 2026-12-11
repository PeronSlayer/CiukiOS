/* A native family may have a primary but no additional window heap. USER
 * then binds its full-screen DC directly to that already displayed primary. */
static void test_resident_primary_attach(void) {
  DWORD(W32API *pixel)(DWORD,int,int)=host_gdi_proc("GetPixel");
  DWORD(W32API *brush)(DWORD)=host_gdi_proc("CreateSolidBrush");
  BOOL(W32API *remove)(DWORD)=host_gdi_proc("DeleteObject");
  CHECK(pixel && brush && remove);
  for (unsigned bpp=16;bpp<=32;bpp+=16) {
    resident_model_reset();resident_model_bpp=bpp;resident_model_refuse_offscreen=1;
    HWND root=CreateWindowExA(0,"USER fixture","Shared primary attach",WS_VISIBLE|WS_POPUP,
        0,0,640,480,0,0,0,0);
    CHECK(root);u32_pump();ValidateRect(root,0);
    struct u32_window *w=u32_window(root);CHECK(w);
    hl_fill(w,(RECT){0,0,640,480},0xff0000);
    HDC held=GetDC(root);CHECK(held);
    struct dd_lease l;CHECK(!w32_user_display_lease(U32_PTR(root),640,480,bpp,&l) && l.active);
    struct ciuki_present2d front={.operation=CIUKI_PRESENT2D_CREATE,.width=640,.height=480};
    CHECK(!resident_model_call(&front));front.operation=CIUKI_PRESENT2D_FILL;front.colour=0x1fu;
    if (bpp==32) front.colour=0xffu;
    CHECK(!resident_model_call(&front));front.operation=CIUKI_PRESENT2D_SHOW;CHECK(!resident_model_call(&front));
    w32_user_display_presented(l.token,l.generation); /* DD beat USER's first attach */
    unsigned writes=resident_model_writes,reads=resident_model_reads;
    u32_flush_now();
    CHECK(u32_display_target(w)!=&w->surface && resident_model_shown==front.id);
    CHECK(resident_model_writes==writes && resident_model_pixel(5,5)==front.colour);
    CHECK(pixel(U32_PTR(held),5,5)==0xff0000u); /* COLORREF blue, from current VRAM */
    CHECK(resident_model_reads==reads+1 && resident_model_writes==writes);
    DWORD green=brush(0x00ff00);RECT patch={10,12,16,18};CHECK(green);
    CHECK(u32_gdi->fill(held,&patch,(HBRUSH)(uintptr_t)green));u32_damage(w,patch);u32_flush_now();
    CHECK(resident_model_pixel(5,5)==front.colour);
    CHECK(resident_model_pixel(11,13)==(bpp==16 ? 0x7e0u : 0xff00u));
    CHECK(ReleaseDC(root,held) && remove(green));w32_user_display_release(U32_PTR(root));
    CHECK(u32_display_target(w)==(w->paint_buffered ? &w->paint_surface : &w->surface) && w32_u32(w->surface.pixels)==0xffu);
    CHECK(DestroyWindow(root));u32_pump();discard();
  }
}
/* fx-hlquit: trial upd13m (boot 137), Half-Life's launcher after the game:
 * a resident primary on the visible rows and no offscreen rows for windows
 * ("present2d method=visible ... row=0"), so every complete composition
 * went through gdi_compose with black: the whole screen was filled black,
 * then each window was written over it, in view. Only the pixels no window
 * has drawn are filled now; a launcher that covers the screen is never
 * blanked, and the composed picture is the same. */
static void test_resident_compose_no_blank(void) {
  for (unsigned bpp=16;bpp<=32;bpp+=16) for (unsigned covered=0;covered<2;covered++) {
    resident_model_reset();resident_model_bpp=bpp;resident_model_refuse_offscreen=1;
    HWND root=CreateWindowExA(0,"USER fixture","HL launcher",WS_VISIBLE|WS_POPUP,0,0,640,480,0,0,0,0);
    HWND dialog=CreateWindowExA(0,"USER fixture","Quit",WS_VISIBLE|WS_POPUP,161,141,318,198,root,0,0,0);
    CHECK(root && dialog);u32_pump();ValidateRect(root,0);ValidateRect(dialog,0);
    struct u32_window *w=u32_window(root),*d=u32_window(dialog);CHECK(w && d);
    u32_flush_hold++; /* Batch the fixture paints; the GDI grant no longer waits 250 ms. */
    struct dd_lease l;CHECK(!w32_user_display_lease(U32_PTR(root),640,480,bpp,&l) && l.active);
    hl_fill(w,covered ? (RECT){0,0,640,480} : (RECT){0,0,320,240},0xff0000);
    hl_fill(d,(RECT){0,0,318,198},0x00ff00);
    resident_model_fill_px=0;unsigned fills=resident_model_fills;
    u32_flush_hold--;u32_flush_now();
    CHECK(MsgWaitForMultipleObjects(0,0,0,1000,QS_ALLINPUT)==W32_WAIT_TIMEOUT);   /* the completed composition is already shown */
    u32_flush_now();
    CHECK(resident_model_shown);
    /* Uncovered: the screen less the launcher's drawn 320x240 and the
     * dialog (161,141 318x198), whose 159x99 overlap counts once. */
    uint64_t want=covered ? 0 : (uint64_t)640*480-(uint64_t)320*240-((uint64_t)318*198-(uint64_t)159*99);
    if (resident_model_fill_px!=want)
      printf("fx-hlquit compose fill bpp=%u covered=%u: %llu px filled in %u FILL(s), expected %llu\n",bpp,covered,
             (unsigned long long)resident_model_fill_px,resident_model_fills-fills,(unsigned long long)want);
    CHECK(resident_model_fill_px==want);
    DWORD red=bpp==16 ? 0xf800u : 0xff0000u, green=bpp==16 ? 0x7e0u : 0xff00u;
    CHECK(resident_model_pixel(5,5)==red && resident_model_pixel(200,200)==green);
    CHECK(resident_model_pixel(630,470)==(covered ? red : 0u) && resident_model_pixel(400,100)==(covered ? red : 0u));
    w32_user_display_release(U32_PTR(root));
    CHECK(DestroyWindow(dialog) && DestroyWindow(root));u32_pump();discard();
  }
  resident_model_reset();
  puts("PASS fx-hlquit USER composition on a shown resident primary: a launcher that covers the screen is never blanked (no FILL), otherwise only the pixels no window drew are filled black; 16/32 bpp");
}
static void test_resident_overlapping_windows(void) {
  if (!host_gdi_proc) return;
  BOOL saved_modules=host_modules,saved_real=real_gdi;
  host_modules=real_gdi=resident_model_enabled=1;
  u32_gdi=0;u32_gdi_ensure();
  DWORD(W32API *brush)(DWORD)=host_gdi_proc("CreateSolidBrush");
  BOOL(W32API *remove)(DWORD)=host_gdi_proc("DeleteObject");
  test_resident_primary_attach();
  test_resident_compose_no_blank();
  for (unsigned bpp=16;bpp<=32;bpp+=16) {
    resident_model_reset();resident_model_bpp=bpp;
    HWND root=CreateWindowExA(0,"USER fixture","Resident root",WS_VISIBLE|WS_POPUP,0,0,640,480,0,0,0,0);
    HWND dialog=CreateWindowExA(0,"USER fixture","Resident dialog",WS_VISIBLE|WS_POPUP,40,50,120,80,root,0,0,0);
    CHECK(root && dialog);u32_pump();
    struct u32_window *w=u32_window(root),*d=u32_window(dialog);
    ValidateRect(root,0);ValidateRect(dialog,0);
    /* Seed pixels which the popup already covers: a window DC correctly
     * excludes them, so its later fill cannot initialize the hidden area. */
    hl_fill(w,(RECT){0,0,640,480},0xff0000);
    HDC held=GetDC(root),popup=GetDC(dialog);CHECK(held && popup);
    struct dd_lease l;
    CHECK(!w32_user_display_lease(U32_PTR(root),640,480,bpp,&l) && l.active);
    unsigned frames=frame_calls;
    CHECK(MsgWaitForMultipleObjects(0,0,0,1000,QS_ALLINPUT)==W32_WAIT_TIMEOUT);
    CHECK(u32_display_target(w)!=&w->surface && u32_display_target(d)!=&d->surface);
    DWORD root_id=0;
    for (unsigned i=1;i<32;i++) if (resident_model_surfaces[i].width==640)
      root_id=resident_model_surfaces[i].id;
    CHECK(root_id);
    unsigned reads=resident_model_reads,writes=resident_model_writes,copies=resident_model_copies;
    DWORD red=brush(0x0000ff),green=brush(0x00ff00);
    RECT all={0,0,640,480},box={0,0,120,80};
    CHECK(red && green && u32_gdi->fill(held,&all,(HBRUSH)(uintptr_t)red));
    CHECK(u32_gdi->fill(popup,&box,(HBRUSH)(uintptr_t)green));
    u32_damage(w,all);u32_damage(d,box);u32_flush_now();
    CHECK(resident_model_pixel(5,5)==(bpp==16 ? 0xf800u : 0xff0000u));
    CHECK(resident_model_pixel(45,55)==(bpp==16 ? 0x7e0u : 0xff00u));
    CHECK(resident_model_reads==reads && resident_model_writes==writes && resident_model_copies>copies);
    CHECK(frame_calls==frames);
    /* Restacking/moving reuses retained images; exposed pixels are copied
     * from the lower VRAM window, without window/screen readback. */
    CHECK(SetWindowPos(dialog,0,80,90,120,80,SWP_NOZORDER|SWP_NOACTIVATE|SWP_NOREDRAW));u32_flush_now();
    CHECK(resident_model_pixel(45,55)==(bpp==16 ? 0xf800u : 0xff0000u));
    CHECK(resident_model_pixel(85,95)==(bpp==16 ? 0x7e0u : 0xff00u));
    CHECK(resident_model_reads==reads && resident_model_writes==writes);
    /* A DirectDraw Flip changes the displayed storage. Subsequent USER
     * damage must target that shared front, preserving the app's pixels. */
    struct ciuki_present2d other_front={.operation=CIUKI_PRESENT2D_CREATE,.source=CIUKI_PRESENT2D_OFFSCREEN,
        .width=640,.height=480};
    CHECK(!resident_model_call(&other_front));
    other_front.operation=CIUKI_PRESENT2D_FILL;other_front.colour=bpp==16 ? 0x1fu : 0xffu;
    CHECK(!resident_model_call(&other_front));
    other_front.operation=CIUKI_PRESENT2D_SHOW;CHECK(!resident_model_call(&other_front));
    w32_user_display_presented(l.token,l.generation);
    u32_damage(d,box);u32_flush_now();
    CHECK(resident_model_shown==other_front.id);
    CHECK(resident_model_pixel(5,5)==(bpp==16 ? 0x1fu : 0xffu));
    CHECK(resident_model_pixel(85,95)==(bpp==16 ? 0x7e0u : 0xff00u));
    CHECK(resident_model_reads==reads && resident_model_writes==writes);
    /* DD completes a Flip after USER copied the dialog but before its
     * SHOW. The old proof must not restore that former game frame. */
    struct ciuki_present2d raced={.operation=CIUKI_PRESENT2D_CREATE,.source=CIUKI_PRESENT2D_OFFSCREEN,
        .width=640,.height=480};CHECK(!resident_model_call(&raced));
    raced.operation=CIUKI_PRESENT2D_FILL;raced.colour=bpp==16 ? 0xf81fu : 0xff00ffu;
    CHECK(!resident_model_call(&raced));
    unsigned stale_proofs=resident_model_stale_proofs,stale_shows=resident_model_stale_shows;
    for (unsigned i=0;i<32;i++) if (resident_model_surfaces[i].width==120 && resident_model_surfaces[i].height==80)
      resident_model_race_source=resident_model_surfaces[i].id;
    CHECK(resident_model_race_source);
    resident_model_race_target=raced.id;resident_model_race_token=l.token;resident_model_race_generation=l.generation;
    u32_damage(d,box);u32_flush_now();
    CHECK(!resident_model_race_target && resident_model_stale_proofs==stale_proofs+1 && resident_model_stale_shows==stale_shows+1);
    CHECK(resident_model_shown==raced.id && resident_model_pixel(5,5)==raced.colour && resident_model_pixel(85,95)==raced.colour);
    CHECK(resident_model_reads==reads && resident_model_writes==writes);
    ui_kernel_pause(20);u32_flush_now();
    CHECK(resident_model_shown==raced.id && resident_model_pixel(5,5)==raced.colour);
    CHECK(resident_model_pixel(85,95)==(bpp==16 ? 0x7e0u : 0xff00u));
    CHECK(resident_model_reads==reads && resident_model_writes==writes);
    if (bpp==16) {
      const struct u32_surface *retained=u32_display_target(w);
      /* fx-hlblack2: the staging image follows every engine draw, so a
       * takeover has something to read back only after an upload the
       * kernel refused (a busy frame): that software draw is not in VRAM. */
      BOOL(W32API *move_to)(DWORD,int,int,POINT *)=host_gdi_proc("MoveToEx");
      BOOL(W32API *line_to)(DWORD,int,int)=host_gdi_proc("LineTo");CHECK(move_to && line_to);
      u32_flush_hold++; /* keep the refused CPU write stale until the handoff probe */
      resident_model_error_id=root_id;resident_model_error=16;
      CHECK(move_to(U32_PTR(held),7,7,0));(void)line_to(U32_PTR(held),9,7);
      CHECK(!resident_model_error);
      u32_flush_hold--;
      resident_model_error_id=root_id;
      resident_model_error=5; /* first readback fails before GL takeover */
      CHECK(!u32_display_gpu_handoff());
      CHECK(u32_display_target(w)==retained);
      CHECK(u32_display_gpu_handoff());
      CHECK(u32_display_target(w)==(w->paint_buffered ? &w->paint_surface : &w->surface));
      CHECK(w32_u32(w->surface.pixels)==0xff0000u);
    }
    CHECK(ReleaseDC(dialog,popup) && ReleaseDC(root,held));
    CHECK(remove(red) && remove(green));
    w32_user_display_release(U32_PTR(root));
    CHECK(u32_display_target(w)==(w->paint_buffered ? &w->paint_surface : &w->surface) && u32_display_target(d)==(d->paint_buffered ? &d->paint_surface : &d->surface));
    CHECK(w32_u32(w->surface.pixels)==0xff0000u && w32_u32(d->surface.pixels)==0xff00u);
    CHECK(DestroyWindow(dialog) && DestroyWindow(root));u32_pump();discard();
  }
  resident_model_reset();resident_model_enabled=0;
  u32_set_gdi(&test_gdi);host_modules=saved_modules;real_gdi=saved_real;
  puts("PASS fx-hlaccel USER retained VRAM windows: held GDI DCs, native 16/32-bpp fills, overlapping composition and exposure without CPU transfers, materialized handback");
}
