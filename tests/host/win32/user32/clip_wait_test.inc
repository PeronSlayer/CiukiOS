/* A real suspended USER call on a revoked stack, as in fx-exitq3b.
 * SPDX-License-Identifier: MIT */
static ucontext_t clip_main_ctx, clip_victim_ctx;
static int clip_parked;
static void clip_park(void) {
  if (!clip_wait_serial || clip_parked) return;
  clip_parked = 1;
  CHECK(!swapcontext(&clip_victim_ctx, &clip_main_ctx));
  CHECK(0); /* native victim never runs again */
}
static void clip_victim(void) {
  struct desk_clip_wire q = {.op = DESK_CLIP_QUERY}, r;
  u32_lock();
  u32_clip_rpc(&q, 0, &r, 0);
  CHECK(0);
}
static void test_clip_wait_terminated(void) {
  CHECK(u32_connect()); u32_pump();
  /* Terminate in the reply wait. A later reply must neither visit the dead
   * stack nor consume another thread's newer request. Repeat for ID reuse. */
  for (unsigned pass = 0; pass < 3; pass++) {
    ui_kernel_switch(1); DWORD victim = u32_tid();
    void *stack = mmap(0, PARK_STACK, PROT_READ | PROT_WRITE,
                       MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT, -1, 0);
    CHECK(stack != MAP_FAILED && !getcontext(&clip_victim_ctx));
    clip_victim_ctx.uc_stack.ss_sp = stack;
    clip_victim_ctx.uc_stack.ss_size = PARK_STACK;
    clip_victim_ctx.uc_link = 0;
    makecontext(&clip_victim_ctx, clip_victim, 0);
    clip_wait_serial = 0; clip_wait_hold = 1; clip_parked = 0;
    ui_kernel_schedule(clip_park);
    CHECK(!swapcontext(&clip_main_ctx, &clip_victim_ctx));
    ui_kernel_schedule(0); clip_wait_hold = 0;
    CHECK(clip_parked && clip_wait_serial);
    DWORD serial = clip_wait_serial;
    ui_kernel_switch(0);
    CHECK(!mprotect(stack, PARK_STACK, PROT_NONE));
    unsigned before = allocations;
    w32_user_thread_cleanup(victim);
    CHECK(allocations < before);
    w32_user_thread_cleanup(victim); /* safe when already removed */
    struct desk_clip_wire late = {.kind = DESK_CLIP_REPLY, .op = DESK_CLIP_QUERY, .serial = serial};
    fixture_clip_reply(&late, 0); u32_pump();
    struct desk_clip_wire q = {.op = DESK_CLIP_QUERY}, r;
    u32_lock(); CHECK(u32_clip_rpc(&q, 0, &r, 0)); int unused = 0; u32_unlock(&unused);
    CHECK(r.serial != serial);
    CHECK(!munmap(stack, PARK_STACK));
  }
  puts("PASS fx-cxstackrec clipboard: terminated RPC, revoked stack, late reply and fresh request after cleanup");
}
