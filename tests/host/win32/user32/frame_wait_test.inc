/* A frame clip remains published across the presenter's wait. MIT */
static ucontext_t frame_main_ctx, frame_victim_ctx;
static const struct u32_gdi *frame_saved_gdi;
static struct u32_gdi frame_wait_gdi;
static HWND frame_wait_window;
static RECT frame_wait_rect;
static BOOL frame_parked;
static UINT frame_wait_regions(HRGN region, RECT *rects, UINT cap) {
  CHECK(region == (HRGN)(uintptr_t)2 && cap);
  rects[0] = frame_wait_rect;
  return 1;
}
static UINT frame_wait_release(HDC dc, RECT *rects, UINT cap) {
  UINT n = frame_saved_gdi->release(dc, rects, cap);
  if (!frame_parked) {
    frame_parked = 1;
    /* Same ownership boundary as display.c:gdi_submit: drop USER while
     * waiting, with the frame clip still selected in the shared window. */
    (void)u32_suspend();
    CHECK(!swapcontext(&frame_victim_ctx, &frame_main_ctx));
    CHECK(0);
  }
  return n;
}
static void frame_wait_victim(void) {
  u32_lock();
  u32_paint_frame_region(frame_wait_window, (HRGN)(uintptr_t)2);
  CHECK(0);
}
static void test_frame_wait_terminated(void) {
  ui_kernel_switch(0);
  HWND parent = CreateWindowExA(0, "USER fixture", "frame wait", WS_VISIBLE | WS_POPUP,
                                30, 30, 100, 100, 0, 0, 0, 0);
  CHECK(parent);
  frame_wait_window = CreateWindowExA(0, "USER fixture", "frame child",
      WS_CHILD | WS_VISIBLE | WS_BORDER, 4, 4, 50, 50, parent, 0, 0, 0);
  CHECK(frame_wait_window && GetWindowRect(frame_wait_window, &frame_wait_rect));
  frame_saved_gdi = u32_gdi;
  CHECK(frame_saved_gdi && frame_saved_gdi->release);
  frame_wait_gdi = *frame_saved_gdi;
  frame_wait_gdi.release = frame_wait_release;
  frame_wait_gdi.region_rects = frame_wait_regions;
  u32_gdi = &frame_wait_gdi;
  void *stack = mmap(0, PARK_STACK, PROT_READ | PROT_WRITE,
                    MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT, -1, 0);
  CHECK(stack != MAP_FAILED && !getcontext(&frame_victim_ctx));
  frame_victim_ctx.uc_stack.ss_sp = stack;
  frame_victim_ctx.uc_stack.ss_size = PARK_STACK;
  frame_victim_ctx.uc_link = 0;
  makecontext(&frame_victim_ctx, frame_wait_victim, 0);
  ui_kernel_switch(1); DWORD victim = u32_tid(); frame_parked = 0;
  CHECK(!swapcontext(&frame_main_ctx, &frame_victim_ctx));
  ui_kernel_switch(0);
  CHECK(frame_parked && u32_window(frame_wait_window)->frame_clip);
  /* A second scope temporarily replaces, then restores, the older scope. */
  const struct u32_region *older = u32_window(frame_wait_window)->frame_clip;
  u32_lock();
  u32_paint_frame_region(frame_wait_window, (HRGN)(uintptr_t)1);
  CHECK(u32_window(frame_wait_window)->frame_clip == older);
  u32_unlock(0);
  CHECK(!mprotect(stack, PARK_STACK, PROT_NONE));
  w32_user_thread_cleanup(victim);
  w32_user_thread_cleanup(victim);
  CHECK(IsWindow(frame_wait_window) && !u32_window(frame_wait_window)->frame_clip);
  u32_gdi = frame_saved_gdi;
  /* Paint the surviving window after the abandoned scope was removed. */
  u32_lock(); u32_paint_frame(frame_wait_window); u32_unlock(0);
  CHECK(DestroyWindow(frame_wait_window) && DestroyWindow(parent));
  CHECK(!munmap(stack, PARK_STACK));
  puts("PASS fx-cxstackrec frame clip: terminated painter, revoked stack, nested scope and surviving-window repaint");
}
