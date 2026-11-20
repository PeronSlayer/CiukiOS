/* fx-gap61 w32r4 (lead decision on the riched20 richole stall): a
 * deactivation sent by DestroyWindow (SetActiveWindow(0) of the active
 * window) uses USER's ordinary bounded two-second wait, as Windows never
 * blocks DestroyWindow on the activation of another window; an activation
 * (which can revoke another owner's full-screen lease, fx-hlmode) still
 * waits for the definitive answer. The fake desktop leaves the deactivation
 * unanswered and answers it only after ten seconds: the old unbounded wait
 * returns from DestroyWindow after the late answer (>= 10 s) and fails. */
static void test_deactivate_bounded(void) {
  HWND h = CreateWindowExA(0, "USER fixture", "richole", WS_VISIBLE | WS_CAPTION, 30, 30, 120, 80, 0, 0, 0, 0);
  CHECK(h);
  UINT gain[2] = {1, 1};
  event(u32_window(h), DESK_V3_ACTIVATE, gain, 2); /* the desktop activates it */
  u32_pump(); discard();
  CHECK(GetActiveWindow() == h);
  deactivate_silent = 1; deactivate_held = 0; deactivate_token = 0;
  DWORD start = GetTickCount();
  CHECK(DestroyWindow(h));
  DWORD elapsed = GetTickCount() - start;
  deactivate_silent = 0;
  CHECK(deactivate_held == 1);
  CHECK(!IsWindow(h) && GetActiveWindow() != h);
  CHECK(elapsed >= 2000 && elapsed < deactivate_late_ms);
  /* The unanswered token is dropped; a late RESULT for it is ignored. */
  deactivate_since -= deactivate_late_ms; u32_pump(); u32_pump(); discard();
  CHECK(!deactivate_token);
  /* An activation is still answered and succeeds at once. */
  HWND g = CreateWindowExA(0, "USER fixture", "next", WS_VISIBLE | WS_CAPTION, 30, 30, 120, 80, 0, 0, 0, 0);
  CHECK(g);
  start = GetTickCount();
  CHECK(SetForegroundWindow(g) && GetTickCount() - start < 2000);
  CHECK(DestroyWindow(g));
  discard();
  printf("PASS w32r4 deactivation bounded: DestroyWindow returned after %u ms of an unanswered deactivation\n",
         (unsigned)elapsed);
}
