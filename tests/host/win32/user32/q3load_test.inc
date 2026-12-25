/* fx-q3load: Quake III's system console during a map load (trial upd13f).
 * win_syscon.c keeps a hidden top-level window with a read-only multiline
 * EDIT child (WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_BORDER | ES_LEFT |
 * ES_MULTILINE | ES_AUTOVSCROLL | ES_READONLY) and Conbuf_AppendText sends it
 * EM_LINESCROLL, EM_SCROLLCARET and EM_REPLACESEL for every line Com_Printf
 * logs, over a text of up to 0x7fff characters (EM_SETSEL 0,-1 first once it
 * is longer). On the trial machine the main thread spent 21 s of the load
 * there: each message asked the desktop for the focus (opcode 135,
 * DESK_V3_THREAD_INPUT, about 270 synchronous requests a second, the thread
 * asleep in 1 ms steps while the desktop took a turn for each), repainted the
 * hidden window's frame and scroll bar through GDI, and measured and wrapped
 * the whole text again.
 *
 * Bounds, with the desktop's thread-input service connected as in
 * production (desk_ti_request):
 *   - a thread alone in its input group sends no DESK_V3_THREAD_INPUT for
 *     GetFocus, GetActiveWindow, GetCapture, GetKeyState or GetKeyboardState,
 *     and none while the console appends; the values are still right;
 *   - the hidden console acquires no device context and sends no damage;
 *   - the appended lines are laid out from their own paragraph: the
 *     characters examined grow with the lines appended, not with the buffer;
 *   - the line table of the incremental layout equals a complete layout's;
 *   - attached to another thread, a read asks the desktop again (the
 *     attachment cases of w32gaps_round2_test.inc cover the values). */
extern UINT u32_edit_layout_chars;
static UINT q3l_lines(HWND edit, UINT *starts, UINT cap) {
  UINT n = (UINT)SendMessageA(edit, EM_GETLINECOUNT, 0, 0);
  CHECK(n && n <= cap);
  for (UINT i = 0; i < n; i++) starts[i] = (UINT)SendMessageA(edit, EM_LINEINDEX, i, 0);
  return n;
}
static void test_q3load_console(void) {
  CHECK(!wg_input_server);
  wg_input_server = calloc(1, sizeof(*wg_input_server)); CHECK(wg_input_server);
  for (UINT i = 0; i < U32_THREADS; i++) { struct u32_thread *t = u32_thread_slot(i); if (t) t->input_attempted = t->input_registered = 0; }
  (void)GetFocus(); /* registers this thread's input queue with the desktop */
  struct u32_thread *self = u32_existing_thread(ui_kernel_tid());
  CHECK(self && self->input_registered && self->input_private);
  HWND console = CreateWindowExA(0, "USER fixture", "Quake 3 Console", WS_CAPTION, 0, 0, 540, 450, 0, 0, 0, 0);
  CHECK(console && !IsWindowVisible(console));
  HWND buffer = CreateWindowExA(0, "edit", 0, WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_BORDER | ES_LEFT | ES_MULTILINE |
                                ES_AUTOVSCROLL | ES_READONLY, 6, 40, 526, 354, console, 0, 0, 0);
  CHECK(buffer && !IsWindowVisible(buffer));
  /* Sys_CreateConsole shows the console while the game starts; Sys_ShowConsole( 0 ) hides it. */
  ShowWindow(console, 5); CHECK(IsWindowVisible(buffer)); CHECK(UpdateWindow(console));
  ShowWindow(console, 0); CHECK(!IsWindowVisible(buffer));
  u32_flush_now();
  outgoing_count = 0; traces = 0;
  /* Local reads: no request, the thread's own state. */
  UINT requests = sent_count(DESK_V3_THREAD_INPUT);
  uint8_t keys[256];
  for (unsigned i = 0; i < 64; i++) {
    (void)GetFocus(); (void)GetActiveWindow(); (void)GetCapture(); (void)GetKeyState(VK_SHIFT);
    CHECK(GetKeyboardState(keys));
  }
  CHECK(sent_count(DESK_V3_THREAD_INPUT) == requests);
  /* The same 100 appends as before fx-q3load, measured only (u32_before_q3load). */
  {
    UINT r0 = sent_count(DESK_V3_THREAD_INPUT), a0 = gdi_acquires, l0 = u32_edit_layout_chars;
    u32_before_q3load = 1;
    for (unsigned i = 0; i < 100; i++) {
      char text[64]; snprintf(text, sizeof(text), "%u files in pk3 files\r\n", i);
      traces = 0; /* the fixture window procedure records the EN_ notifications */
      SendMessageA(buffer, EM_LINESCROLL, 0, 0xffff);
      SendMessageA(buffer, EM_SCROLLCARET, 0, 0);
      SendMessageA(buffer, EM_REPLACESEL, 0, (LPARAM)text);
    }
    u32_before_q3load = 0;
    UINT r1 = sent_count(DESK_V3_THREAD_INPUT) - r0, a1 = gdi_acquires - a0, l1 = u32_edit_layout_chars - l0;
    printf("Q3LOAD console before fx-q3load: appends=100 thread_input_requests=%u device_contexts=%u layout_chars=%u\n", r1, a1, l1);
    CHECK(r1 >= 300 && a1 >= 300 && l1 > 100u * 1000u); /* what the bounds below forbid: 3 requests and 3 frames a line */
    outgoing_count = 0;
    CHECK(SetWindowTextA(buffer, ""));
    requests = sent_count(DESK_V3_THREAD_INPUT);
  }
  /* Conbuf_AppendText, 1,500 lines: the text passes 0x7fff characters twice. */
  static char mirror[0x8000 + 128];
  UINT total = 0, mirror_len = 0, damage = sent_count(DESK_DAMAGE), acquires = gdi_acquires;
  UINT early = 0, late = 0, longest = 0;
  for (unsigned i = 0; i < 1500; i++) {
    char text[128];
    int n = snprintf(text, sizeof(text), i % 7 == 3 ? "...loading 'scripts/common%u.shader' with a long tail of words that wraps the line at the "
                     "formatting rectangle\r\n" : "%u files in pk3 files\r\n", i);
    CHECK(n > 0 && n < (int)sizeof(text));
    total += (UINT)n;
    if (total > 0x7fff) { SendMessageA(buffer, EM_SETSEL, 0, -1); total = (UINT)n; mirror_len = 0; }
    traces = 0;
    UINT before = u32_edit_layout_chars;
    SendMessageA(buffer, EM_LINESCROLL, 0, 0xffff);
    SendMessageA(buffer, EM_SCROLLCARET, 0, 0);
    SendMessageA(buffer, EM_REPLACESEL, 0, (LPARAM)text);
    UINT examined = u32_edit_layout_chars - before;
    memcpy(mirror + mirror_len, text, (size_t)n + 1); mirror_len += (UINT)n;
    if (mirror_len > (UINT)n) { /* not the append that replaced the whole text */
      if (examined > longest) longest = examined;
      if (mirror_len < 4096) early += examined; else if (mirror_len > 28000) late += examined;
    }
  }
  u32_flush_now();
  CHECK(sent_count(DESK_V3_THREAD_INPUT) == requests);            /* no desktop round trip per message */
  CHECK(sent_count(DESK_DAMAGE) == damage && gdi_acquires == acquires); /* hidden: nothing drawn or sent */
  /* An append examines its own paragraph (at most the appended text and the
   * unterminated tail before it), whatever the buffer holds. */
  CHECK(longest <= 2 * 128);
  static char back[0x8000 + 128];
  CHECK((UINT)GetWindowTextA(buffer, back, sizeof(back)) == mirror_len && !memcmp(back, mirror, mirror_len + 1));
  /* The incremental line table against a complete layout of the same text. */
  static UINT kept[4096], full[4096];
  UINT kept_n = q3l_lines(buffer, kept, 4096);
  SendMessageA(buffer, EM_SETRECT, 0, 0);
  UINT full_n = q3l_lines(buffer, full, 4096);
  CHECK(kept_n == full_n && kept_n > 300 && !memcmp(kept, full, kept_n * sizeof(*kept)));
  /* Replacements inside the text and a CR LF pair completed by a later append. */
  CHECK(SetWindowTextA(buffer, "alpha beta\r\ngamma delta epsilon\r\nzeta\r"));
  SendMessageA(buffer, EM_SETSEL, 0x7fff, 0x7fff);
  SendMessageA(buffer, EM_REPLACESEL, 0, (LPARAM) "\nomega\r\n");
  SendMessageA(buffer, EM_SETSEL, 14, 19);
  SendMessageA(buffer, EM_REPLACESEL, 0, (LPARAM) "a much longer replacement in the middle paragraph that has to wrap over several lines "
                                                    "of the formatting rectangle\r\nand a new paragraph");
  kept_n = q3l_lines(buffer, kept, 4096);
  SendMessageA(buffer, EM_SETRECT, 0, 0);
  full_n = q3l_lines(buffer, full, 4096);
  CHECK(kept_n == full_n && kept_n >= 6 && !memcmp(kept, full, kept_n * sizeof(*kept)));
  /* Focus set by this thread is what it reads back, still without a GET. */
  ShowWindow(console, 5); CHECK(IsWindowVisible(buffer));
  UINT sets = sent_count(DESK_V3_THREAD_INPUT);
  SetFocus(buffer);
  UINT after_set = sent_count(DESK_V3_THREAD_INPUT);
  CHECK(after_set > sets);                                        /* the change itself is published */
  for (unsigned i = 0; i < 16; i++) CHECK(GetFocus() == buffer);
  CHECK(sent_count(DESK_V3_THREAD_INPUT) == after_set);
  /* Visible, the scroll bar is drawn again. */
  acquires = gdi_acquires;
  SendMessageA(buffer, EM_SETSEL, 0x7fff, 0x7fff);
  SendMessageA(buffer, EM_REPLACESEL, 0, (LPARAM) "visible line\r\n");
  CHECK(gdi_acquires > acquires);
  ShowWindow(console, 0);
  CHECK(DestroyWindow(console));
  for (UINT i = 0; i < U32_THREADS; i++) { struct u32_thread *t = u32_thread_slot(i); if (t) t->input_registered = t->input_private = 0; }
  free(wg_input_server); wg_input_server = 0;
  printf("PASS fx-q3load hidden console appends=1500 thread_input_requests=0 device_contexts=0 damage=0 "
         "layout_chars_first_4k=%u layout_chars_last_4k=%u longest_append=%u\n", early, late, longest);
}
