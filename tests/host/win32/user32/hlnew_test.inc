/* fx-hlnew item 1: ChangeDisplaySettings from a program whose thread has
 * pointer (and key) input queued while it is inside the call.
 *
 * Trial upd12o (owner's Half-Life run): after New Game the launcher thread
 * loaded hw.dll for 5 s without pumping while the owner moved the mouse; its
 * ChangeDisplaySettings(640x480x16, CDS_FULLSCREEN) created the CDS carrier,
 * SetForegroundWindow(carrier) succeeded at the desktop (focus window=8) and
 * the desktop granted the lease (present_lease=grant result=0), yet USER32
 * recorded "display phase=lease ... result=0 ... foreground=31745" and
 * "phase=cds-lease result=-1": the held pointer motion (win16fix: no hit test
 * inside a pending USER call) sat at the head of the thread's event queue and
 * the ACTIVATE and LEASE_EVENT packets queued FIFO behind it, so the RESULT
 * (which bypasses the queue) ended both waits before their state arrived.
 *
 * Windows retrieves sent and posted messages before input (Microsoft Learn,
 * "About Messages and Message Queues"); SetForegroundWindow activates and
 * ChangeDisplaySettings changes the mode inside the call whatever input is
 * pending. The fake desktop here does what the trial's did: the focus change
 * (ACTIVATE lose/gain) and a held motion and key during SetForegroundWindow's
 * wait, and another held motion before the lease grant. */
static HWND hlnew_launcher;
static UINT hlnew_stage, hlnew_moves, hlnew_keys, hlnew_order_bad, hlnew_leases;
static LRESULT W32API hlnew_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  if (m == WM_MOUSEMOVE) hlnew_moves++;
  if (m == WM_KEYDOWN) { if (!hlnew_moves) hlnew_order_bad++; hlnew_keys++; }
  return DefWindowProcA(h, m, wp, lp);
}
static void hlnew_raw(DWORD wire, DWORD generation, UINT op, const UINT *values, UINT count) {
  CHECK(in_tail - in_head < 256);
  struct ciuki_message *m = &incoming[in_tail++ % 256];
  desk_v3_message(m, op, count * 4, 0, wire, generation);
  for (UINT i = 0; i < count; i++) desk_put32(m->data + 16 + i * 4, values[i]);
}
static void hlnew_motion(struct u32_window *l) {
  POINT co = u32_origin(l), so = u32_surface_origin(l);
  UINT data[10] = {0, 0, 0, CIUKI_INPUT_MOTION, 0, 0, 0, (UINT)(co.x - so.x + 30), (UINT)(co.y - so.y + 30), 0};
  event(l, DESK_MOTION, data, 10);
}
static void hlnew_hook(const struct ciuki_message *sent, BOOL after_result) {
  struct u32_window *l = u32_window(hlnew_launcher);
  if (after_result || !l) return;
  UINT op = sent->data[1];
  DWORD wire = desk_get32(sent->data + 8), generation = desk_get32(sent->data + 12);
  if (op == DESK_V3_ACTIVATE && wire != l->wire && desk_get32(sent->data + 16) == 1 && !(hlnew_stage & 1)) {
    /* SetForegroundWindow(carrier): input first, then the desktop's focus change. */
    hlnew_motion(l);
    input_event(l, CIUKI_INPUT_KEY, 0x39, 1);
    UINT lose[2] = {0, 1}, gain[2] = {1, 1};
    hlnew_raw(l->wire, l->generation, DESK_V3_ACTIVATE, lose, 2);
    hlnew_raw(wire, generation, DESK_V3_ACTIVATE, gain, 2);
    hlnew_stage |= 1;
  }
  if (op == DESK_V3_LEASE && desk_get32(sent->data + 16)) {
    hlnew_motion(l);   /* queued before the fixture's LEASE_EVENT and RESULT */
    hlnew_stage |= 2;
    hlnew_leases++;
  }
}
static void test_hlnew_cds_held_input(void) {
  BOOL saved_modules = host_modules;
  host_modules = 1;
  WNDCLASSA c = {0};
  c.lpfnWndProc = hlnew_proc;
  c.lpszClassName = "fx-hlnew launcher";
  CHECK(RegisterClassA(&c));
  hlnew_launcher = CreateWindowExA(0, "fx-hlnew launcher", "Half-Life", WS_VISIBLE | WS_CAPTION, 40, 40, 320, 240, 0, 0, 0, 0);
  CHECK(hlnew_launcher);
  UINT gain[2] = {1, 1};
  event(u32_window(hlnew_launcher), DESK_V3_ACTIVATE, gain, 2);
  u32_pump(); discard();
  CHECK(GetForegroundWindow() == hlnew_launcher);
  struct u32_thread *t = u32_existing_thread(u32_tid());
  CHECK(t && !t->events && !t->request_wait);
  hlnew_stage = hlnew_moves = hlnew_keys = hlnew_order_bad = 0;
  desk_reply_hook = hlnew_hook;
  uint8_t dm[156];
  DWORD mode[3];
  q3_devmode(dm, 148, 0x40000 | 0x80000 | 0x100000, 640, 480, 16);
  LONG result = ChangeDisplaySettingsA(dm, 4 /* CDS_FULLSCREEN */);
  desk_reply_hook = 0;
  CHECK(hlnew_stage == 3);
  CHECK(result == 0 /* DISP_CHANGE_SUCCESSFUL; was -1 (cds-lease) */);
  CHECK(w32_user_display_mode(mode) && mode[0] == 640 && mode[1] == 480 && mode[2] == 16);
  HWND carrier = GetForegroundWindow();
  CHECK(carrier && carrier != hlnew_launcher && u32_window(carrier) && u32_window(carrier)->lease.active);
  /* The input stayed queued, in order, for the next retrieval. */
  CHECK(t->events && t->events->packet.opcode == DESK_MOTION && !hlnew_moves && !hlnew_keys);
  UINT queued_input = 0, queued_other = 0;
  for (struct u32_pending_event *e = t->events; e; e = e->next)
    e->packet.opcode == DESK_MOTION || e->packet.opcode == DESK_KEY ? queued_input++ : queued_other++;
  CHECK(queued_input >= 2 && !queued_other);
  MSG msg;
  for (UINT n = 0; n < 64 && PeekMessageA(&msg, 0, 0, 0, 1); n++) DispatchMessageA(&msg);
  CHECK(!t->events && hlnew_moves >= 1 && !hlnew_order_bad);
  CHECK(ChangeDisplaySettingsA(0, 0) == 0 && !w32_user_display_mode(mode));
  /* The same grant through the other callers: DirectDraw's exclusive mode and
   * the OpenGL drawable ask w32_user_display_lease for their own window. */
  HWND drawable = CreateWindowExA(0, "fx-hlnew launcher", "drawable", WS_VISIBLE | WS_POPUP, 0, 0, 640, 480, 0, 0, 0, 0);
  CHECK(drawable);
  event(u32_window(drawable), DESK_V3_ACTIVATE, gain, 2);
  u32_pump(); discard();
  hlnew_moves = 0; hlnew_leases = 0;
  desk_reply_hook = hlnew_hook;
  struct dd_lease lease;
  CHECK(w32_user_display_lease((uintptr_t)drawable, 640, 480, 16, &lease) == 0);
  desk_reply_hook = 0;
  CHECK(hlnew_leases == 1 && lease.active && lease.width == 640 && lease.height == 480 && lease.bpp == 16);
  CHECK(t->events && t->events->packet.opcode == DESK_MOTION && !hlnew_moves);
  for (UINT n = 0; n < 64 && PeekMessageA(&msg, 0, 0, 0, 1); n++) DispatchMessageA(&msg);
  CHECK(!t->events && hlnew_moves >= 1);
  w32_user_display_release((uintptr_t)drawable);
  CHECK(DestroyWindow(drawable));
  CHECK(DestroyWindow(hlnew_launcher));
  discard();
  hlnew_launcher = 0;
  CHECK(UnregisterClassA("fx-hlnew launcher", 0));
  host_modules = saved_modules;
  printf("PASS fx-hlnew CDS with held input: lease granted, carrier foreground, %u queued input events kept in order; direct window lease granted\n",
         queued_input);
}
