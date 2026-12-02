/* fx-mdi (WM-15, KB-5, KB-9): the multiple-document interface over the
 * production USER: a frame with DefFrameProc, an MDICLIENT and MDI children
 * with DefMDIChildProc. Creation (WM_MDICREATE, CreateMDIWindow,
 * WS_EX_MDICHILD), activation order and WM_MDIACTIVATE, WM_MDINEXT,
 * maximize/restore with the frame's merged title and menu bar, tile,
 * cascade and icon geometry, the window menu with "More Windows...",
 * Ctrl+F4/Ctrl+F6/Ctrl+Tab through TranslateMDISysAccel and Alt+Hyphen from
 * real key events, mouse activation, caption buttons, move and size, the
 * Unicode entry points and the client's scroll bars. References: Microsoft
 * Learn "About the Multiple Document Interface" and the MDI reference
 * pages; docs/design/win32-mdi.md.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "../../../../sdk/win32/user32/unicode.h"
extern ATOM W32API RegisterClassW(const WNDCLASSW *);
extern BOOL W32API UnregisterClassW(const WCHAR *, HINSTANCE);
extern BOOL W32API GetMenuItemRect(HWND, HMENU, UINT, RECT *);
extern int u32_menu_height(struct u32_window *);
extern BOOL W32API GetWindowPlacement(HWND, void *);
extern int W32API GetWindowTextW(HWND, WCHAR *, int);
#define MDI_DEFAULT ((int)0x80000000)
struct mdi_entry {
  HWND h;
  UINT m;
  WPARAM wp;
  LPARAM lp;
};
static struct mdi_entry mdi_log[2048];
static UINT mdi_logged, mdi_ms, mdi_popups;
static HWND mdi_frame, mdi_client, mdi_pick;
static HMENU mdi_bar, mdi_windows, mdi_popup;
static BOOL mdi_picked;
static LPARAM mdi_param;
static char mdi_title[64];
static WCHAR mdi_wide_title[64];

/* Boundary replay controls. Normal MDI tests still auto-close their menus. */
static BOOL mdi_traversing;
static UINT mdi_next_count, mdi_destroy_at;
static HWND mdi_next_owner[16], mdi_override, mdi_destroy_target;
static HMENU mdi_next_in[16];
static UINT mdi_next_key[16];
static BOOL mdi_partial_override;
static BOOL mdi_track_check, mdi_track_full, mdi_track_adjust;
static RECT mdi_track_start;
static UINT mdi_track_proposals, mdi_track_checks;
#define MDI_TRACK_CHECK 0x8031u
#define MDI_TRACK_CANCEL 0x8032u
static BOOL mdi_cancel_idle;
static UINT mdi_cancel_checks;
#define MDI_REPAINT_SENT 0x8033u
static HWND mdi_repaint_target;
static BOOL mdi_repaint_pending;
static BOOL mdi_repaint_getmessage;
static UINT mdi_repaint_checks;
static void *mdi_repaint_before;
static UINT mdi_repaint_bytes;
static HWND mdi_outline_target;
static BOOL mdi_outline_pending, mdi_outline_getmessage;
static void *mdi_outline_pixels;
static UINT mdi_outline_bytes, mdi_outline_checks;
static int32_t mdi_outline_backend(void *record, DWORD bytes) {
  struct ciuki_w32_header *header = record;
  /* fx-q3msg: observed at GetMessage's entry (W32_S_LAUNCH_IDLE, always
   * made, nothing is drawn before its first sent-message drain), not at that
   * drain's W32_MSG_GET, which the queue status page skips with no send. */
  if (mdi_outline_pending && header->operation == W32_SYSTEM &&
      ((struct ciuki_w32_system_args *)record)->action == W32_S_LAUNCH_IDLE)
    mdi_outline_getmessage = 1;
  if (mdi_outline_pending && mdi_outline_getmessage) {
    mdi_outline_pending = mdi_outline_getmessage = 0;
    CHECK(GetCapture() == mdi_outline_target);
    CHECK(!memcmp(mdi_outline_pixels, u32_window(mdi_frame)->surface.pixels, mdi_outline_bytes));
    mdi_outline_checks++;
  }
  return ui_kernel_call(record, bytes);
}
static void mdi_repaint(HWND h) {
  RECT r;
  CHECK(GetClientRect(h, &r));
  HDC dc = GetDC(h);
  DWORD (W32API *brush_create)(DWORD) = host_gdi_proc("CreateSolidBrush");
  BOOL (W32API *brush_delete)(DWORD) = host_gdi_proc("DeleteObject");
  CHECK(brush_create && brush_delete);
  DWORD brush = brush_create(0x007d4823u);
  CHECK(dc && brush && FillRect(dc, &r, (HBRUSH)(uintptr_t)brush));
  CHECK(ReleaseDC(h, dc) && brush_delete(brush));
}
static void mdi_sent_dispatch(void) {
  unsigned previous = ui_kernel_current();
  ui_kernel_switch(0);
  MSG msg;
  (void)PeekMessageA(&msg, 0, 0, 0, QS_SENDMESSAGE << 16);
  ui_kernel_switch(previous);
}
static int32_t mdi_repaint_backend(void *record, DWORD bytes) {
  struct ciuki_w32_header *header = record;
  if (mdi_repaint_pending && header->operation == W32_SYSTEM &&
      ((struct ciuki_w32_system_args *)record)->action == W32_S_LAUNCH_IDLE)
    mdi_repaint_getmessage = 1;
  if (mdi_repaint_pending && mdi_repaint_getmessage && header->operation == W32_MESSAGE &&
      ((struct ciuki_w32_message_args *)record)->action == W32_MSG_GET) {
    mdi_repaint_pending = 0;
    mdi_repaint_getmessage = 0;
    /* Interleave a real blocking send from the other GUI thread inside
     * GetMessage's sent-message drain, with the XOR outline still visible. */
    CHECK(GetCapture() == mdi_repaint_target && ui_kernel_current() == 0);
    CHECK(memcmp(mdi_repaint_before, u32_window(mdi_frame)->surface.pixels, mdi_repaint_bytes));
    ui_kernel_switch(1);
    ui_kernel_schedule(mdi_sent_dispatch);
    CHECK(SendMessageA(mdi_repaint_target, MDI_REPAINT_SENT, 0, 0) == 57);
    ui_kernel_schedule(0);
    ui_kernel_switch(0);
  }
  return ui_kernel_call(record, bytes);
}
static void mdi_next_note(HWND h, WPARAM wp, LPARAM lp) {
  MDINEXTMENU *next = (MDINEXTMENU *)lp;
  CHECK(next && !next->hmenuNext && !next->hwndNext);
  CHECK(mdi_next_count < 16);
  mdi_next_owner[mdi_next_count] = h;
  mdi_next_in[mdi_next_count] = next->hmenuIn;
  mdi_next_key[mdi_next_count++] = (UINT)wp;
}
static void mdi_note(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  if (mdi_logged < 2048)
    mdi_log[mdi_logged++] = (struct mdi_entry){h, m, wp, lp};
}
static int mdi_at(HWND h, UINT m, int from) {
  for (UINT i = from < 0 ? 0 : (UINT)from; i < mdi_logged; i++)
    if (mdi_log[i].h == h && mdi_log[i].m == m)
      return (int)i;
  return -1;
}
static HWND mdi_active(BOOL *zoomed) {
  return (HWND)SendMessageA(mdi_client, WM_MDIGETACTIVE, 0, (LPARAM)zoomed);
}
/* Every queued message through the MDI message loop of Microsoft's
 * "Using the Multiple Document Interface"; the number of keys
 * TranslateMDISysAccel took. */
static UINT mdi_pump(void) {
  MSG msg;
  UINT hits = 0;
  for (UINT i = 0; i < 4000 && PeekMessageA(&msg, 0, 0, 0, PM_REMOVE); i++) {
    if (TranslateMDISysAccel(mdi_client, &msg)) {
      hits++;
      continue;
    }
    TranslateMessage(&msg);
    DispatchMessageA(&msg);
  }
  return hits;
}
static LRESULT W32API mdi_frame_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  mdi_note(h, m, wp, lp);
  if (m == WM_CREATE) {
    CLIENTCREATESTRUCT ccs = {mdi_windows, 5000};
    mdi_client = CreateWindowExA(0, "MDICLIENT", 0,
                                 WS_CHILD | WS_CLIPCHILDREN | WS_VISIBLE | WS_VSCROLL | WS_HSCROLL,
                                 0, 0, 0, 0, h, (HANDLE)0xcac, 0, &ccs);
    return mdi_client ? 0 : -1;
  }
  if (mdi_traversing && m == WM_NEXTMENU) {
    mdi_next_note(h, wp, lp);
    if (mdi_override) {
      MDINEXTMENU *next = (MDINEXTMENU *)lp;
      next->hmenuNext = GetMenu(mdi_override);
      next->hwndNext = mdi_partial_override ? 0 : mdi_override;
      return 0;
    }
    LRESULT result = DefFrameProcA(h, mdi_client, m, wp, lp);
    if (mdi_destroy_at == 1) {
      mdi_destroy_at = 0;
      DestroyWindow(mdi_destroy_target);
    }
    return result;
  }
  /* "Select Window": choose MDI_PICK and press OK once the dialog idles. */
  if (m == WM_ENTERIDLE && wp == MSGF_DIALOGBOX && mdi_pick && !mdi_picked) {
    HWND list = GetDlgItem((HWND)lp, 100);
    LRESULT n = SendMessageA(list, LB_GETCOUNT, 0, 0);
    for (LRESULT i = 0; i < n; i++)
      if ((HWND)SendMessageA(list, LB_GETITEMDATA, (WPARAM)i, 0) == mdi_pick)
        SendMessageA(list, LB_SETCURSEL, (WPARAM)i, 0);
    mdi_picked = 1;
    PostMessageA((HWND)lp, WM_COMMAND, IDOK, 0);
    return 0;
  }
  /* A maximized child's window menu opened in the frame's bar: leave the
   * popup, then the bar. */
  if (!mdi_traversing && m == WM_INITMENUPOPUP && GetMenuItemCount(mdi_bar) > 2 && (HMENU)wp == GetSubMenu(mdi_bar, 0)) {
    mdi_popups++;
    mdi_popup = (HMENU)wp;
    PostMessageA(h, WM_KEYDOWN, VK_ESCAPE, 0);
    PostMessageA(h, WM_KEYDOWN, VK_ESCAPE, 0);
  }
  return DefFrameProcA(h, mdi_client, m, wp, lp);
}
static LRESULT W32API mdi_child_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  mdi_note(h, m, wp, lp);
  if (h == mdi_repaint_target && m == 0x216u /* WM_MOVING */)
    mdi_repaint_pending = 1;
  if (h == mdi_outline_target && m == 0x216u /* WM_MOVING */)
    mdi_outline_pending = 1;
  if (m == MDI_REPAINT_SENT) {
    CHECK(InSendMessage());
    mdi_repaint(h);
    mdi_repaint_checks++;
    return 57;
  }
  if ((m == WM_ENTERIDLE && wp == MSGF_MENU && mdi_cancel_idle) || m == MDI_TRACK_CANCEL) {
    mdi_cancel_idle = 0;
    CHECK(GetCapture() == h);
    SendMessageA(h, 0x1fu /* WM_CANCELMODE */, 0, 0);
    CHECK(!GetCapture()); /* cancellation is synchronous, through DefMDIChildProc */
    mdi_cancel_checks++;
    return 0;
  }
  if (m == WM_CREATE) {
    const MDICREATESTRUCTA *cs = ((const CREATESTRUCTA *)lp)->lpCreateParams;
    mdi_param = cs->lParam;
    u32_strcpy(mdi_title, sizeof(mdi_title), cs->szTitle);
  }
  if (mdi_traversing && m == WM_NEXTMENU) {
    mdi_next_note(h, wp, lp);
    if (mdi_destroy_at == 2) {
      mdi_destroy_at = 0;
      DestroyWindow(h);
      return 0;
    }
  }
  if (mdi_traversing && m == WM_INITMENUPOPUP && mdi_destroy_at == 3) {
    mdi_destroy_at = 0;
    DestroyWindow(h);
    return 0;
  }
  if (mdi_track_check && (m == 0x216u /* WM_MOVING */ || m == 0x214u /* WM_SIZING */)) {
    mdi_track_proposals++;
    if (mdi_track_adjust) {
      RECT *r = (RECT *)lp;
      if (m == 0x216u)
        OffsetRect(r, 3, 5);
      else
        r->right += 3;
    }
  }
  if (mdi_track_check && m == MDI_TRACK_CHECK) {
    RECT r = local_rect(h);
    CHECK(mdi_track_proposals == 1);
    CHECK(EqualRect(&r, &mdi_track_start) == !mdi_track_full);
    mdi_track_checks++;
    return 0;
  }
  /* The child's window menu opened (Alt+Hyphen): note it and close it. */
  if (!mdi_traversing && m == WM_INITMENUPOPUP && (lp >> 16)) {
    mdi_popups++;
    mdi_popup = (HMENU)wp;
    PostMessageA(h, WM_KEYDOWN, VK_ESCAPE, 0);
  }
  return DefMDIChildProcA(h, m, wp, lp);
}
static LRESULT W32API mdi_wide_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  if (m == WM_CREATE) {
    const MDICREATESTRUCTW *cs = ((const CREATESTRUCTW *)lp)->lpCreateParams;
    UINT i = 0;
    for (; cs->szTitle[i] && i + 1 < 64; i++)
      mdi_wide_title[i] = cs->szTitle[i];
    mdi_wide_title[i] = 0;
    mdi_param = cs->lParam;
  }
  return DefMDIChildProcW(h, m, wp, lp);
}
static void mdi_key(UINT scan, UINT down) {
  input_event(u32_window(mdi_frame), CIUKI_INPUT_KEY, scan, down);
}
/* Pointer events in the frame's surface; each click at its own time, so
 * two clicks are a double click only when asked for. */
static void mdi_move(POINT screen) {
  struct u32_window *f = u32_window(mdi_frame);
  POINT so = u32_surface_origin(f);
  UINT data[10] = {0, 0, 0, CIUKI_INPUT_MOTION, 0, 0, 0, (UINT)(screen.x - so.x),
                   (UINT)(screen.y - so.y), 0};
  event(f, DESK_MOTION, data, 10);
}
static void mdi_button(UINT down, BOOL same_time) {
  if (!same_time)
    mdi_ms = (mdi_ms + 700) % 4200;
  UINT data[10] = {0, 0, 0, CIUKI_INPUT_BUTTON, mdi_ms * 1000000u, 0, 1, down, 0, 0};
  event(u32_window(mdi_frame), DESK_BUTTON, data, 10);
}
static void mdi_click(POINT screen) {
  mdi_move(screen);
  mdi_button(1, 0);
  mdi_button(0, 1);
  mdi_pump();
}
static POINT mdi_at_window(HWND h, int x, int y) {
  RECT r;
  GetWindowRect(h, &r);
  return (POINT){r.left + x, r.top + y};
}
static UINT mdi_hit(HWND h, int x, int y) {
  POINT p = mdi_at_window(h, x, y);
  return (UINT)SendMessageA(h, WM_NCHITTEST, 0, (uint16_t)p.x | ((uint32_t)(uint16_t)p.y << 16));
}
static void mdi_menu_text(HMENU menu, UINT position, const char *expected) {
  char text[96];
  CHECK(GetMenuStringA(menu, position, text, sizeof(text), MF_BYPOSITION) >= 0);
  if (strcmp(text, expected))
    fprintf(stderr, "menu item %u: \"%s\", expected \"%s\"\n", position, text, expected);
  CHECK(!strcmp(text, expected));
}
static void mdi_frame_title(const char *expected) {
  char text[256];
  GetWindowTextA(mdi_frame, text, sizeof(text));
  if (strcmp(text, expected))
    fprintf(stderr, "frame title \"%s\", expected \"%s\"\n", text, expected);
  CHECK(!strcmp(text, expected));
}
static HWND mdi_new(const char *title) {
  HWND h = CreateMDIWindowA("MDI doc", title, 0, MDI_DEFAULT, MDI_DEFAULT, MDI_DEFAULT,
                            MDI_DEFAULT, mdi_client, 0, 0);
  CHECK(h);
  mdi_pump();
  return h;
}

/* Frame, client and the first three children. */
static void mdi_creation(HWND kid[3]) {
  mdi_logged = 0;
  mdi_bar = CreateMenu();
  HMENU file = CreatePopupMenu();
  mdi_windows = CreatePopupMenu();
  CHECK(mdi_bar && file && mdi_windows);
  AppendMenuA(file, MF_STRING, 100, "&New");
  AppendMenuA(mdi_windows, MF_STRING, 200, "&Tile");
  AppendMenuA(mdi_windows, MF_STRING, 201, "&Cascade");
  AppendMenuA(mdi_windows, MF_STRING, 202, "Arrange &Icons");
  AppendMenuA(mdi_bar, MF_POPUP, (uintptr_t)file, "&File");
  AppendMenuA(mdi_bar, MF_POPUP, (uintptr_t)mdi_windows, "&Window");
  mdi_frame = CreateWindowExA(0, "MDI frame", "Editor",
                              WS_VISIBLE | WS_CAPTION | WS_SYSMENU | WS_THICKFRAME | WS_CLIPCHILDREN,
                              0, 0, 640, 480, 0, mdi_bar, 0, 0);
  CHECK(mdi_frame && mdi_client && GetParent(mdi_client) == mdi_frame);
  char name[16];
  CHECK(GetClassNameA(mdi_client, name, sizeof(name)) == 9 && !strcmp(name, "MDICLIENT"));
  /* The client reached the frame as WM_PARENTNOTIFY(WM_CREATE, id); the
   * frame's first show sent WM_SIZE, which DefFrameProc turned into the
   * client's size. */
  int notify = mdi_at(mdi_frame, WM_PARENTNOTIFY, 0);
  CHECK(notify >= 0 && (mdi_log[notify].wp & 0xffff) == WM_CREATE &&
        (mdi_log[notify].wp >> 16) == 0xcac && (HWND)mdi_log[notify].lp == mdi_client);
  CHECK(mdi_at(mdi_frame, WM_SIZE, 0) >= 0 && mdi_at(mdi_frame, WM_MOVE, 0) >= 0);
  RECT frame_client, client_rect = local_rect(mdi_client);
  GetClientRect(mdi_frame, &frame_client);
  CHECK(client_rect.left == 0 && client_rect.top == 0 && client_rect.right == frame_client.right &&
        client_rect.bottom == frame_client.bottom);
  /* the frame becomes the active window (the desktop's activation) */
  UINT gain[2] = {1, 1};
  event(u32_window(mdi_frame), DESK_V3_ACTIVATE, gain, 2);
  mdi_pump();
  CHECK(GetActiveWindow() == mdi_frame);
  RECT area;
  CHECK(GetClientRect(mdi_client, &area) && area.right == frame_client.right &&
        area.bottom == frame_client.bottom); /* no scroll bars without children outside */

  /* WM_MDICREATE: the MDI child styles, WS_EX_MDICHILD, idFirstChild, the
   * MDICREATESTRUCT as lpCreateParams, WM_SIZE/WM_MOVE after WM_CREATE,
   * then activation with the focus while the frame is active. */
  mdi_logged = 0;
  MDICREATESTRUCTA mcs = {"MDI doc", "Doc 1", 0, MDI_DEFAULT, MDI_DEFAULT, MDI_DEFAULT,
                          MDI_DEFAULT, 0, 0x1234};
  kid[0] = (HWND)SendMessageA(mdi_client, WM_MDICREATE, 0, (LPARAM)&mcs);
  mdi_pump();
  CHECK(kid[0] && GetParent(kid[0]) == mdi_client && mdi_param == 0x1234 &&
        !strcmp(mdi_title, "Doc 1"));
  DWORD all = WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS | WS_CLIPCHILDREN | WS_CAPTION | WS_SYSMENU |
              WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX;
  CHECK(((DWORD)GetWindowLongA(kid[0], GWL_STYLE) & all) == all);
  CHECK(GetWindowLongA(kid[0], GWL_EXSTYLE) & WS_EX_MDICHILD);
  CHECK(GetWindowLongA(kid[0], GWL_ID) == 5000);
  int created = mdi_at(kid[0], WM_CREATE, 0);
  CHECK(created >= 0 && mdi_at(kid[0], WM_SIZE, created) > created &&
        mdi_at(kid[0], WM_MOVE, created) > mdi_at(kid[0], WM_SIZE, created));
  int activated = mdi_at(kid[0], WM_MDIACTIVATE, 0);
  CHECK(activated > created && !mdi_log[activated].wp && (HWND)mdi_log[activated].lp == kid[0]);
  CHECK(mdi_at(kid[0], WM_NCACTIVATE, created) > created && u32_window(kid[0])->nc_active);
  BOOL zoomed = 1;
  CHECK(mdi_active(&zoomed) == kid[0] && !zoomed && GetFocus() == kid[0]);

  /* CreateMDIWindow and CreateWindowEx(WS_EX_MDICHILD): default places
   * staggered by a caption height, each new child active and the previous
   * one told by WM_MDIACTIVATE(previous, new). */
  kid[1] = CreateMDIWindowA("MDI doc", "Doc 2", 0, MDI_DEFAULT, MDI_DEFAULT, MDI_DEFAULT,
                            MDI_DEFAULT, mdi_client, 0, 0x22);
  CHECK(kid[1] && mdi_param == 0x22);
  mdi_pump();
  kid[2] = CreateWindowExA(WS_EX_MDICHILD, "MDI doc", "Doc 3", 0, MDI_DEFAULT, MDI_DEFAULT,
                           MDI_DEFAULT, MDI_DEFAULT, mdi_client, 0, 0, 0);
  CHECK(kid[2] && !mdi_param);
  mdi_pump();
  int spacing = GetSystemMetrics(4) + GetSystemMetrics(33) - 1, stagger = area.bottom / (3 * spacing);
  CHECK(stagger >= 2);
  for (UINT i = 0; i < 3; i++) {
    RECT r = local_rect(kid[i]);
    CHECK(r.left == (int)i * spacing && r.top == (int)i * spacing &&
          r.right - r.left == area.right - stagger * spacing &&
          r.bottom - r.top == area.bottom - stagger * spacing);
    CHECK(GetWindowLongA(kid[i], GWL_ID) == (LONG)(5000 + i));
  }
  CHECK(mdi_active(0) == kid[2] && GetFocus() == kid[2]);
  BOOL told = 0;
  for (UINT i = 0; i < mdi_logged; i++)
    if (mdi_log[i].h == kid[1] && mdi_log[i].m == WM_MDIACTIVATE &&
        (HWND)mdi_log[i].wp == kid[1] && (HWND)mdi_log[i].lp == kid[2])
      told = 1;
  CHECK(told && !u32_window(kid[1])->nc_active && u32_window(kid[2])->nc_active);
  /* The Window menu: a separator and "&n Title", the active child checked. */
  CHECK(GetMenuItemCount(mdi_windows) == 7);
  CHECK(GetMenuState(mdi_windows, 3, MF_BYPOSITION) & MF_SEPARATOR);
  mdi_menu_text(mdi_windows, 4, "&1 Doc 1");
  mdi_menu_text(mdi_windows, 5, "&2 Doc 2");
  mdi_menu_text(mdi_windows, 6, "&3 Doc 3");
  for (UINT i = 0; i < 3; i++)
    CHECK(GetMenuItemID(mdi_windows, 4 + (int)i) == 5000 + i);
  CHECK((GetMenuState(mdi_windows, 5002, MF_BYCOMMAND) & MF_CHECKED) &&
        !(GetMenuState(mdi_windows, 5000, MF_BYCOMMAND) & MF_CHECKED));
  puts("TRACE fx-mdi creation: WM_MDICREATE/CreateMDIWindow/WS_EX_MDICHILD styles, ids, "
       "MDICREATESTRUCT, default places, activation, window menu");
}

/* WM_MDIACTIVATE, the stacking and WM_MDINEXT (next: the window under the
 * active one comes up and the active one goes to the bottom; previous: the
 * bottom one comes up). */
static void mdi_activation(HWND kid[3]) {
  mdi_logged = 0;
  SendMessageA(mdi_client, WM_MDIACTIVATE, (WPARAM)kid[0], 0);
  CHECK(mdi_active(0) == kid[0] && GetWindow(mdi_client, 5) == kid[0] && GetFocus() == kid[0]);
  int off = mdi_at(kid[2], WM_NCACTIVATE, 0), told = mdi_at(kid[2], WM_MDIACTIVATE, 0),
      on = mdi_at(kid[0], WM_MDIACTIVATE, 0);
  CHECK(off >= 0 && !mdi_log[off].wp && told > off && (HWND)mdi_log[told].wp == kid[2] &&
        (HWND)mdi_log[told].lp == kid[0]);
  CHECK(on > told && (HWND)mdi_log[on].wp == kid[2] && (HWND)mdi_log[on].lp == kid[0]);
  CHECK(u32_window(kid[0])->nc_active && !u32_window(kid[2])->nc_active);
  CHECK((GetMenuState(mdi_windows, 5000, MF_BYCOMMAND) & MF_CHECKED) &&
        !(GetMenuState(mdi_windows, 5002, MF_BYCOMMAND) & MF_CHECKED));
  CHECK(GetWindow(kid[0], 2) == kid[2] && GetWindow(kid[2], 2) == kid[1]);
  SendMessageA(mdi_client, WM_MDINEXT, 0, 0);
  CHECK(mdi_active(0) == kid[2] && GetWindow(mdi_client, 5) == kid[2] &&
        GetWindow(kid[2], 2) == kid[1] && GetWindow(kid[1], 2) == kid[0]);
  SendMessageA(mdi_client, WM_MDINEXT, 0, 1);
  CHECK(mdi_active(0) == kid[0] && GetWindow(mdi_client, 5) == kid[0] &&
        GetWindow(kid[0], 2) == kid[2] && GetWindow(kid[2], 2) == kid[1]);
  /* a disabled child does not take WM_CHILDACTIVATE */
  EnableWindow(kid[1], 0);
  SendMessageA(kid[1], WM_CHILDACTIVATE, 0, 0);
  CHECK(mdi_active(0) == kid[0]);
  EnableWindow(kid[1], 1);
  SendMessageA(kid[1], WM_CHILDACTIVATE, 0, 0);
  CHECK(mdi_active(0) == kid[1]);
  SendMessageA(mdi_client, WM_MDIACTIVATE, (WPARAM)kid[0], 0);
  /* WindowFromPoint goes down the stacking of each level: a label created
   * before its MDI child was brought to the top is still found. */
  HWND label = CreateWindowExA(0, "STATIC", "label", WS_CHILD | WS_VISIBLE | SS_NOTIFY, 0, 0, 40, 20, kid[0],
                               (HANDLE)7, 0, 0);
  CHECK(label);
  SendMessageA(mdi_client, WM_MDIACTIVATE, (WPARAM)kid[2], 0);
  SendMessageA(mdi_client, WM_MDIACTIVATE, (WPARAM)kid[0], 0);
  POINT p = {5, 5};
  ClientToScreen(label, &p);
  CHECK(WindowFromPoint(p) == label);
  DestroyWindow(label);
  mdi_pump();
  puts("TRACE fx-mdi activation: WM_MDIACTIVATE order, WM_NCACTIVATE, window-menu check, "
       "WM_MDINEXT next/previous stacking, disabled child, WindowFromPoint through the stacking");
}

/* TranslateMDISysAccel with real key events: Ctrl+F6 next, Ctrl+Shift+F6
 * previous, Ctrl+Tab next, F6 alone untouched, Ctrl+F4 closes. */
static void mdi_keyboard(HWND kid[3]) {
  u32_clear_input();
  mdi_pump();
  CHECK(mdi_active(0) == kid[0] && GetFocus() == kid[0]);
  /* stacking kid0, kid2, kid1 */
  mdi_key(0x1d, 1), mdi_key(0x40, 1), mdi_key(0x40, 0), mdi_key(0x1d, 0);
  CHECK(mdi_pump() == 1 && mdi_active(0) == kid[2] && GetFocus() == kid[2]);
  CHECK(GetWindow(kid[2], 2) == kid[1] && GetWindow(kid[1], 2) == kid[0]);
  mdi_key(0x1d, 1), mdi_key(0x2a, 1), mdi_key(0x40, 1), mdi_key(0x40, 0), mdi_key(0x2a, 0),
      mdi_key(0x1d, 0);
  CHECK(mdi_pump() == 1 && mdi_active(0) == kid[0]);
  mdi_key(0x1d, 1), mdi_key(0x0f, 1), mdi_key(0x0f, 0), mdi_key(0x1d, 0);
  CHECK(mdi_pump() == 1 && mdi_active(0) == kid[2]);
  mdi_key(0x40, 1), mdi_key(0x40, 0);
  CHECK(mdi_pump() == 0 && mdi_active(0) == kid[2]);
  /* Ctrl+F4: WM_SYSCOMMAND SC_CLOSE, WM_CLOSE, WM_MDIDESTROY; the next
   * child is active and the identifiers close up. */
  mdi_logged = 0;
  mdi_key(0x1d, 1), mdi_key(0x3e, 1), mdi_key(0x3e, 0), mdi_key(0x1d, 0);
  CHECK(mdi_pump() == 1 && !IsWindow(kid[2]));
  CHECK(mdi_at(kid[2], WM_SYSCOMMAND, 0) >= 0 && mdi_at(kid[2], WM_CLOSE, 0) >= 0);
  CHECK(mdi_active(0) == kid[1] && GetFocus() == kid[1]);
  CHECK(GetMenuItemCount(mdi_windows) == 6);
  mdi_menu_text(mdi_windows, 4, "&1 Doc 1");
  mdi_menu_text(mdi_windows, 5, "&2 Doc 2");
  CHECK(GetWindowLongA(kid[0], GWL_ID) == 5000 && GetWindowLongA(kid[1], GWL_ID) == 5001);
  kid[2] = mdi_new("Doc 3");
  u32_clear_input();
  puts("TRACE fx-mdi keyboard: Ctrl+F6, Ctrl+Shift+F6, Ctrl+Tab, plain F6 and Ctrl+F4 through "
       "TranslateMDISysAccel from key events");
}

/* Maximize: the child's client area is the client's, its caption hidden;
 * the frame's title becomes "Frame - [Child]" and its menu bar takes the
 * child's window menu first and Minimize/Restore/Close last, on the right. */
static void mdi_maximize(HWND kid[3]) {
  RECT area, normal = local_rect(kid[1]);
  GetClientRect(mdi_client, &area);
  mdi_logged = 0;
  SendMessageA(mdi_client, WM_MDIMAXIMIZE, (WPARAM)kid[1], 0);
  mdi_pump();
  BOOL zoomed = 0;
  CHECK(IsZoomed(kid[1]) && mdi_active(&zoomed) == kid[1] && zoomed);
  RECT r = local_rect(kid[1]), client;
  GetClientRect(kid[1], &client);
  CHECK(r.left == -U32_CHILD_FRAME && r.top == -(U32_CHILD_FRAME + U32_CHILD_CAPTION) &&
        client.right == area.right && client.bottom == area.bottom);
  int sized = mdi_at(kid[1], WM_SIZE, 0);
  CHECK(sized >= 0 && mdi_log[sized].wp == SIZE_MAXIMIZED);
  struct {
    UINT length, flags, show;
    POINT minimum, maximum;
    RECT normal;
  } placement = {.length = sizeof(placement)};
  CHECK(GetWindowPlacement(kid[1], &placement) && placement.show == 3 &&
        EqualRect(&placement.normal, &normal));
  mdi_frame_title("Editor - [Doc 2]");
  CHECK(GetMenuItemCount(mdi_bar) == 6 && GetSubMenu(mdi_bar, 0) == GetSystemMenu(kid[1], 0));
  MENUITEMINFOA first = {.cbSize = sizeof(first), .fMask = MIIM_FTYPE | MIIM_BITMAP | MIIM_DATA};
  CHECK(GetMenuItemInfoA(mdi_bar, 0, 1, &first) && (first.fType & MF_BITMAP) &&
        first.hbmpItem == HBMMENU_SYSTEM && (HWND)first.dwItemData == kid[1]);
  CHECK(GetMenuItemID(mdi_bar, 3) == SC_MINIMIZE && GetMenuItemID(mdi_bar, 4) == SC_RESTORE &&
        GetMenuItemID(mdi_bar, 5) == SC_CLOSE);
  CHECK(GetMenuState(mdi_bar, 3, MF_BYPOSITION) & MF_RIGHTJUSTIFY);
  RECT button[6], frame_client;
  for (UINT i = 0; i < 6; i++)
    CHECK(GetMenuItemRect(mdi_frame, mdi_bar, i, &button[i]));
  GetClientRect(mdi_frame, &frame_client);
  POINT origin = u32_surface_origin(u32_window(mdi_frame));
  CHECK(button[0].left == origin.x && button[3].right == button[4].left &&
        button[4].right == button[5].left && button[5].right == origin.x + frame_client.right &&
        button[3].left > button[2].right);
  /* the system menu of the maximized child: no Move, Size or Maximize */
  HMENU system = GetSystemMenu(kid[1], 0);
  CHECK((GetMenuState(system, SC_MOVE, MF_BYCOMMAND) & MF_GRAYED) &&
        (GetMenuState(system, SC_MAXIMIZE, MF_BYCOMMAND) & MF_GRAYED) &&
        !(GetMenuState(system, SC_RESTORE, MF_BYCOMMAND) & MF_GRAYED));
  mdi_menu_text(system, 6, "&Close\tCtrl+F4");
  mdi_menu_text(system, 8, "Nex&t\tCtrl+F6");

  /* Activating another child moves the maximized state to it. */
  SendMessageA(mdi_client, WM_MDIACTIVATE, (WPARAM)kid[0], 0);
  mdi_pump();
  CHECK(IsZoomed(kid[0]) && !IsZoomed(kid[1]) && mdi_active(0) == kid[0]);
  RECT back = local_rect(kid[1]);
  CHECK(EqualRect(&back, &normal));
  mdi_frame_title("Editor - [Doc 1]");
  CHECK(GetMenuItemCount(mdi_bar) == 6 && GetSubMenu(mdi_bar, 0) == GetSystemMenu(kid[0], 0));
  /* The frame's own title and the child's title both show. */
  SetWindowTextA(mdi_frame, "Writer");
  mdi_frame_title("Writer - [Doc 1]");
  SetWindowTextA(kid[0], "Notes");
  mdi_frame_title("Writer - [Notes]");
  mdi_menu_text(mdi_windows, 4, "&1 Notes");
  /* The bar's Restore and Minimize post WM_COMMAND to the frame, which
   * DefFrameProc hands to the maximized child as WM_SYSCOMMAND. */
  SendMessageA(mdi_frame, WM_COMMAND, SC_RESTORE, 0);
  mdi_pump();
  CHECK(!IsZoomed(kid[0]) && GetMenuItemCount(mdi_bar) == 2);
  mdi_frame_title("Writer");
  SendMessageA(kid[0], WM_SYSCOMMAND, SC_MAXIMIZE, 0);
  mdi_pump();
  CHECK(IsZoomed(kid[0]) && GetMenuItemCount(mdi_bar) == 6);
  /* Minimizing the maximized child: the bar and the title come back, the
   * next child is active; a restore maximizes it again. */
  SendMessageA(mdi_frame, WM_COMMAND, SC_MINIMIZE, 0);
  mdi_pump();
  CHECK(IsIconic(kid[0]) && !IsZoomed(kid[0]) && GetMenuItemCount(mdi_bar) == 2);
  CHECK(mdi_active(0) != kid[0] && !IsIconic(mdi_active(0)));
  mdi_frame_title("Writer");
  ShowWindow(kid[0], 9 /* SW_RESTORE */);
  mdi_pump();
  CHECK(IsZoomed(kid[0]) && mdi_active(0) == kid[0] && GetMenuItemCount(mdi_bar) == 6);
  SendMessageA(mdi_client, WM_MDIRESTORE, (WPARAM)kid[0], 0);
  mdi_pump();
  CHECK(!IsZoomed(kid[0]) && GetMenuItemCount(mdi_bar) == 2);
  mdi_frame_title("Writer");
  /* A new visible child restores a maximized one. */
  SendMessageA(mdi_client, WM_MDIMAXIMIZE, (WPARAM)kid[2], 0);
  HWND extra = mdi_new("Extra");
  CHECK(!IsZoomed(kid[2]) && !IsZoomed(extra) && mdi_active(0) == extra &&
        GetMenuItemCount(mdi_bar) == 2);
  SendMessageA(mdi_client, WM_MDIDESTROY, (WPARAM)extra, 0);
  CHECK(!IsWindow(extra));
  SetWindowTextA(mdi_frame, "Editor");
  SetWindowTextA(kid[0], "Doc 1");
  SendMessageA(mdi_client, WM_MDIACTIVATE, (WPARAM)kid[0], 0);
  mdi_pump();
  puts("TRACE fx-mdi maximize: client-sized child, placement, merged title and menu bar, "
       "button order, maximized activation switch, bar commands, minimize/restore-to-maximized");
}

/* WM_MDITILE and WM_MDICASCADE use TileWindows/CascadeWindows inside the
 * client; minimized children keep the bottom row. */
static void mdi_arrangement(HWND kid[3]) {
  RECT area;
  GetClientRect(mdi_client, &area);
  CHECK(SendMessageA(mdi_client, WM_MDITILE, MDITILE_VERTICAL, 0) == 3);
  HWND order[3] = {GetWindow(mdi_client, 5), 0, 0};
  order[1] = GetWindow(order[0], 2);
  order[2] = GetWindow(order[1], 2);
  CHECK(order[0] == kid[0]);
  for (int i = 0; i < 3; i++) {
    RECT r = local_rect(order[i]);
    CHECK(r.left == area.right * i / 3 && r.right == area.right * (i + 1) / 3 && r.top == 0 &&
          r.bottom == area.bottom);
  }
  CHECK(SendMessageA(mdi_client, WM_MDITILE, MDITILE_HORIZONTAL, 0) == 3);
  for (int i = 0; i < 3; i++) {
    RECT r = local_rect(order[i]);
    CHECK(r.top == area.bottom * i / 3 && r.bottom == area.bottom * (i + 1) / 3 && r.left == 0 &&
          r.right == area.right);
  }
  CHECK(SendMessageA(mdi_client, WM_MDICASCADE, 0, 0) == 3);
  int step = GetSystemMetrics(4) + GetSystemMetrics(33);
  for (int i = 0; i < 3; i++) { /* the bottom window first, the active one in front */
    RECT r = local_rect(order[2 - i]);
    CHECK(r.left == i * step && r.top == i * step && r.right - r.left == area.right * 3 / 4 &&
          r.bottom - r.top == area.bottom * 3 / 4);
  }
  CHECK(mdi_active(0) == kid[0] && GetWindow(mdi_client, 5) == kid[0]);
  /* A minimized child: a 160 x 24 caption in the bottom-left slot. */
  RECT before = local_rect(kid[1]);
  ShowWindow(kid[1], 6 /* SW_MINIMIZE */);
  mdi_pump();
  RECT icon = local_rect(kid[1]);
  CHECK(IsIconic(kid[1]) && icon.left == 0 && icon.bottom == area.bottom &&
        icon.right - icon.left == 160 && icon.bottom - icon.top == 2 * U32_CHILD_FRAME + U32_CHILD_CAPTION);
  CHECK(mdi_hit(kid[1], 40, 12) == HTCAPTION);
  CHECK(SendMessageA(mdi_client, WM_MDITILE, MDITILE_VERTICAL, 0) == 2);
  for (int i = 0; i < 3; i++)
    if (order[i] != kid[1])
      CHECK(local_rect(order[i]).bottom == area.bottom - 24);
  SetWindowPos(kid[1], 0, 200, 50, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
  SendMessageA(mdi_client, WM_MDIICONARRANGE, 0, 0);
  icon = local_rect(kid[1]);
  CHECK(icon.left == 0 && icon.top == area.bottom - 24);
  ShowWindow(kid[1], 9 /* SW_RESTORE */);
  mdi_pump();
  RECT restored = local_rect(kid[1]);
  CHECK(!IsIconic(kid[1]) && EqualRect(&before, &restored) && mdi_active(0) == kid[1]);
  CHECK(SendMessageA(mdi_client, WM_MDITILE, MDITILE_VERTICAL, 0) == 3);
  mdi_pump();
  puts("TRACE fx-mdi arrangement: WM_MDITILE vertical/horizontal, WM_MDICASCADE, minimized "
       "caption slot, tile above the icon row, WM_MDIICONARRANGE, restore");
}

/* More than nine children: "&More Windows..." and its "Select Window". */
static void mdi_more_windows(HWND kid[3]) {
  HWND more[8];
  char title[16];
  for (UINT i = 0; i < 8; i++) {
    snprintf(title, sizeof(title), "Doc %u", 4 + i);
    more[i] = mdi_new(title);
  }
  /* eleven children; the newest is active and keeps the ninth place */
  CHECK(GetMenuItemCount(mdi_windows) == 3 + 1 + 9 + 1);
  mdi_menu_text(mdi_windows, 12, "&9 Doc 11");
  mdi_menu_text(mdi_windows, 13, "&More Windows...");
  CHECK(GetMenuItemID(mdi_windows, 13) == 5009 && GetWindowLongA(more[7], GWL_ID) == 5008 &&
        (GetMenuState(mdi_windows, 5008, MF_BYCOMMAND) & MF_CHECKED));
  /* a window-menu command activates its child */
  SendMessageA(mdi_frame, WM_COMMAND, 5001, 0);
  mdi_pump();
  CHECK(mdi_active(0) == kid[1]);
  mdi_menu_text(mdi_windows, 12, "&9 Doc 9");
  CHECK(GetWindowLongA(more[7], GWL_ID) == 5010);
  /* "More Windows..." lists every child; OK activates the chosen one */
  mdi_pick = more[7];
  mdi_picked = 0;
  SendMessageA(mdi_frame, WM_COMMAND, 5009, 0);
  mdi_pump();
  CHECK(mdi_picked && mdi_active(0) == more[7]);
  mdi_pick = 0;
  for (UINT i = 0; i < 8; i++)
    SendMessageA(mdi_client, WM_MDIDESTROY, (WPARAM)more[i], 0);
  mdi_pump();
  CHECK(GetMenuItemCount(mdi_windows) == 7 && mdi_active(0));
  SendMessageA(mdi_client, WM_MDIACTIVATE, (WPARAM)kid[0], 0);
  CHECK(SendMessageA(mdi_client, WM_MDITILE, MDITILE_VERTICAL, 0) == 3);
  mdi_pump();
  puts("TRACE fx-mdi window menu: nine entries, active child kept, More Windows..., "
       "Select Window dialog, contiguous identifiers");
}

/* The mouse: a click in a child activates it (WM_PARENTNOTIFY to the
 * client and the frame), the caption and border hit codes, the caption
 * buttons, moving and sizing, the double click and the frame's menu-bar
 * Restore button of a maximized child. */
static void mdi_mouse(HWND kid[3]) {
  CHECK(mdi_active(0) == kid[0] && GetWindow(mdi_client, 5) == kid[0]);
  HWND target = GetWindow(kid[0], 2); /* the middle column of the tiling */
  CHECK(target && local_rect(target).left > 0 && local_rect(target).right < local_rect(GetWindow(target, 2)).right);
  mdi_logged = 0;
  POINT p = {10, 10};
  ClientToScreen(target, &p);
  mdi_click(p);
  CHECK(mdi_active(0) == target && GetFocus() == target && mdi_at(target, WM_LBUTTONDOWN, 0) >= 0);
  int notify = mdi_at(mdi_frame, WM_PARENTNOTIFY, 0);
  CHECK(notify >= 0 && (mdi_log[notify].wp & 0xffff) == WM_LBUTTONDOWN);
  RECT r;
  GetWindowRect(target, &r);
  int width = r.right - r.left, height = r.bottom - r.top;
  CHECK(mdi_hit(target, 40, 10) == HTCAPTION && mdi_hit(target, 10, 10) == HTSYSMENU &&
        mdi_hit(target, width - 13, 12) == HTCLOSE && mdi_hit(target, width - 31, 12) == HTMAXBUTTON &&
        mdi_hit(target, width - 47, 12) == HTMINBUTTON && mdi_hit(target, 1, height / 2) == HTLEFT &&
        mdi_hit(target, width - 1, height - 1) == HTBOTTOMRIGHT && mdi_hit(target, 1, 1) == HTTOPLEFT &&
        mdi_hit(target, width / 2, 1) == HTTOP && mdi_hit(target, 20, 40) == HTCLIENT);
  /* drag the caption by (30, 20), then the right border by 40 */
  RECT start = local_rect(target);
  mdi_move(mdi_at_window(target, 40, 10));
  mdi_button(1, 0);
  mdi_move(mdi_at_window(target, 70, 30));
  mdi_button(0, 1);
  mdi_pump();
  RECT moved = local_rect(target);
  CHECK(moved.left == start.left + 30 && moved.top == start.top + 20 &&
        moved.right - moved.left == start.right - start.left);
  int enter = mdi_at(target, WM_ENTERSIZEMOVE, 0);
  CHECK(enter >= 0 && mdi_at(target, WM_EXITSIZEMOVE, enter) > enter);
  mdi_move(mdi_at_window(target, width - 1, height / 2));
  mdi_button(1, 0);
  mdi_move(mdi_at_window(target, width + 39, height / 2));
  mdi_button(0, 1);
  mdi_pump();
  RECT sized = local_rect(target);
  CHECK(sized.left == moved.left && sized.right == moved.right + 40 && sized.top == moved.top &&
        sized.bottom == moved.bottom);
  /* moved down, it reaches below the client: the client shows its
   * vertical scroll bar; tiled again, none */
  mdi_pump();
  CHECK(GetWindowLongA(mdi_client, GWL_STYLE) & WS_VSCROLL);
  SendMessageA(mdi_client, WM_MDITILE, MDITILE_VERTICAL, 0);
  mdi_pump();
  CHECK(!(GetWindowLongA(mdi_client, GWL_STYLE) & (WS_HSCROLL | WS_VSCROLL)));
  /* the Maximize button acts on release over it */
  GetWindowRect(target, &r);
  width = r.right - r.left;
  mdi_click(mdi_at_window(target, width - 31, 12));
  CHECK(IsZoomed(target) && GetMenuItemCount(mdi_bar) == 6);
  /* the frame's menu-bar Restore button (menu tracking, WM_COMMAND,
   * DefFrameProc) */
  RECT restore;
  CHECK(GetMenuItemRect(mdi_frame, mdi_bar, 4, &restore));
  mdi_click((POINT){(restore.left + restore.right) / 2, (restore.top + restore.bottom) / 2});
  CHECK(!IsZoomed(target) && GetMenuItemCount(mdi_bar) == 2);
  /* a double click on the caption maximizes */
  POINT caption = mdi_at_window(target, 60, 10);
  mdi_move(caption);
  mdi_button(1, 0);
  mdi_button(0, 1);
  mdi_button(1, 1);
  mdi_button(0, 1);
  mdi_pump();
  CHECK(IsZoomed(target));
  SendMessageA(mdi_client, WM_MDIRESTORE, (WPARAM)target, 0);
  /* the Close button of a temporary child closes it */
  HWND temporary = mdi_new("Temporary");
  GetWindowRect(temporary, &r);
  mdi_click(mdi_at_window(temporary, r.right - r.left - 13, 12));
  CHECK(!IsWindow(temporary));
  SendMessageA(mdi_client, WM_MDIACTIVATE, (WPARAM)kid[0], 0);
  CHECK(SendMessageA(mdi_client, WM_MDITILE, MDITILE_VERTICAL, 0) == 3);
  mdi_pump();
  puts("TRACE fx-mdi mouse: click activation and WM_PARENTNOTIFY, hit codes, caption move, "
       "border size, Maximize button, menu-bar Restore, caption double click, Close button");
}

/* Alt+Hyphen opens the active child's window menu: from the child
 * (WM_SYSCHAR), through the frame's menu bar (WM_MENUCHAR to DefFrameProc),
 * and in the frame's bar while the child is maximized. */
static void mdi_window_menu_keys(HWND kid[3]) {
  u32_clear_input();
  mdi_pump();
  HWND active = mdi_active(0);
  CHECK(active == kid[0] && GetFocus() == active);
  /* Actual AREATEST named Alt+Minus scan, without injecting a character
   * or a menu notification. It must translate through USER on both layouts. */
  uintptr_t previous=GetKeyboardLayout(0);
  for (unsigned layout=0;layout<2;layout++) {
    CHECK(ActivateKeyboardLayout(layout ? 0x04100410u : 0x04090409u,0));
    mdi_popups=0;
    mdi_key(56,1); mdi_key(74,1); mdi_key(74,0); mdi_key(56,0);
    mdi_pump();
    CHECK(mdi_popups==1 && mdi_popup==GetSystemMenu(active,0));
    u32_clear_input();
  }
  CHECK(ActivateKeyboardLayout(previous,0));
  mdi_popups = 0;
  mdi_key(0x38, 1), mdi_key(0x0c, 1);
  input_event(u32_window(mdi_frame), CIUKI_INPUT_TEXT, '-', 0);
  mdi_key(0x0c, 0), mdi_key(0x38, 0);
  mdi_pump();
  CHECK(mdi_popups == 1 && mdi_popup == GetSystemMenu(active, 0));
  SendMessageA(mdi_frame, WM_SYSCOMMAND, SC_KEYMENU, '-');
  mdi_pump();
  CHECK(mdi_popups == 2);
  CHECK(SendMessageA(mdi_frame, WM_MENUCHAR, 'q', (LPARAM)mdi_bar) == 0);
  SendMessageA(mdi_client, WM_MDIMAXIMIZE, (WPARAM)active, 0);
  mdi_pump();
  SendMessageA(active, WM_SYSCOMMAND, SC_KEYMENU, '-');
  mdi_pump();
  CHECK(mdi_popups == 3 && mdi_popup == GetSystemMenu(active, 0));
  SendMessageA(mdi_client, WM_MDIRESTORE, (WPARAM)active, 0);
  mdi_pump();
  u32_clear_input();
  puts("TRACE fx-mdi Alt+Hyphen: child window menu from WM_SYSCHAR, from the frame's "
       "WM_MENUCHAR, and in the frame's bar while maximized");
}

/* Run the real keyboard/menu tracker using hardware F10 and arrow events. */
static void mdi_menu_replay(const UINT *keys, UINT count) {
  u32_clear_input();
  mdi_pump();
  HWND focus = GetFocus(), active = GetActiveWindow();
  mdi_logged = mdi_next_count = 0;
  struct u32_window *frame = u32_window(mdi_frame);
  UINT rows = (UINT)u32_menu_height(frame), bytes = rows * frame->surface.pitch;
  void *bar_pixels = HeapAlloc((HANDLE)1, 0, bytes);
  CHECK(bar_pixels);
  memcpy(bar_pixels, frame->surface.pixels, bytes);
  mdi_key(0x44, 1);
  mdi_key(0x44, 0);
  for (UINT i = 0; i < count; i++) {
    UINT scan = keys[i] == VK_LEFT ? 0x14b : keys[i] == VK_RIGHT ? 0x14d :
                keys[i] == VK_UP ? 0x148 : keys[i] == VK_DOWN ? 0x150 :
                keys[i] == VK_ESCAPE ? 1 : keys[i] == VK_RETURN ? 0x1c : 0x44;
    mdi_key(scan, 1);
    mdi_key(scan, 0);
  }
  mdi_pump();
  CHECK(!GetCapture() && (!IsWindow(focus) || GetFocus() == focus) && GetActiveWindow() == active);
  for (UINT i = 0; i < U32_WINDOWS; i++) {
    struct u32_window *w = &u32_windows[i];
    CHECK(!w->handle || !w->cls || strcmp(w->cls->name, "#32768"));
  }
  CHECK(!memcmp(bar_pixels, frame->surface.pixels, bytes));
  HeapFree((HANDLE)1, 0, bar_pixels);
  u32_clear_input();
}
static void mdi_next_expect(UINT i, HWND owner, HMENU in, UINT key) {
  CHECK(i < mdi_next_count && mdi_next_owner[i] == owner &&
        mdi_next_in[i] == in && mdi_next_key[i] == key);
}
static LRESULT W32API mdi_override_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  mdi_note(h, m, wp, lp);
  if (m == WM_COMMAND && wp == 7100)
    return 0;
  return DefWindowProcA(h, m, wp, lp);
}
static void mdi_menu_boundaries(HWND kid[3]) {
  mdi_traversing = 1;
  HWND child = kid[0];
  SendMessageA(mdi_client, WM_MDIACTIVATE, (WPARAM)child, 0);
  HMENU cs = GetSystemMenu(child, 0), fs = GetSystemMenu(mdi_frame, 0);
  const UINT left[] = {VK_LEFT, VK_LEFT, VK_LEFT, VK_F10};
  const UINT right[] = {VK_RIGHT, VK_RIGHT, VK_RIGHT, VK_RIGHT, VK_F10};
  mdi_menu_replay(left, 4);
  CHECK(mdi_next_count == 3);
  mdi_next_expect(0, mdi_frame, mdi_bar, VK_LEFT);
  mdi_next_expect(1, child, cs, VK_LEFT);
  mdi_next_expect(2, mdi_frame, fs, VK_LEFT);
  CHECK(mdi_at(child, WM_INITMENU, 0) >= 0 && mdi_at(child, WM_INITMENUPOPUP, 0) >= 0 &&
        mdi_at(child, WM_MENUSELECT, 0) >= 0 && mdi_at(child, WM_UNINITMENUPOPUP, 0) >= 0);
  CHECK(mdi_at(mdi_frame, WM_EXITMENULOOP, 0) >= 0);
  mdi_menu_replay(right, 5);
  CHECK(mdi_next_count == 3);
  mdi_next_expect(0, mdi_frame, mdi_bar, VK_RIGHT);
  mdi_next_expect(1, mdi_frame, fs, VK_RIGHT);
  mdi_next_expect(2, child, cs, VK_RIGHT);
  const UINT escape[] = {VK_LEFT, VK_ESCAPE};
  const UINT f10[] = {VK_LEFT, VK_F10};
  mdi_menu_replay(escape, 2);
  CHECK(mdi_next_count == 1);
  int closed = mdi_at(child, WM_MENUSELECT, mdi_at(child, WM_UNINITMENUPOPUP, 0));
  CHECK(closed >= 0 && mdi_log[closed].wp == 0xffff0000u && !mdi_log[closed].lp);
  mdi_menu_replay(f10, 2);
  CHECK(mdi_next_count == 1);
  /* A custom system-menu command must go to the selected child, even
   * though tracking started at the frame's bar. */
  CHECK(AppendMenuA(cs, MF_STRING, 7199, "&Probe"));
  const UINT command[] = {VK_LEFT, VK_UP, VK_RETURN};
  mdi_menu_replay(command, 3);
  int delivered = mdi_at(child, WM_SYSCOMMAND, mdi_at(child, WM_INITMENUPOPUP, 0));
  CHECK(delivered >= 0 && mdi_log[delivered].wp == 7199);
  CHECK(DeleteMenu(cs, 7199, MF_BYCOMMAND));
  mdi_logged = 0;
  PostMessageA(child, WM_KEYDOWN, VK_RIGHT, 0);
  PostMessageA(child, WM_KEYDOWN, VK_RETURN, 0);
  SendMessageA(child, WM_SYSCOMMAND, SC_KEYMENU, '-');
  mdi_pump();
  delivered = mdi_at(mdi_frame, WM_COMMAND, 0);
  CHECK(delivered >= 0 && mdi_log[delivered].wp == 100 && !GetCapture());
  /* Minimized children retain their own menu; Size is disabled there. */
  ShowWindow(child, 6 /* SW_MINIMIZE */);
  SendMessageA(mdi_client, WM_MDIACTIVATE, (WPARAM)child, 0);
  mdi_menu_replay(left, 4);
  CHECK(mdi_next_count == 3);
  mdi_next_expect(1, child, cs, VK_LEFT);
  CHECK(GetMenuState(cs, SC_SIZE, MF_BYCOMMAND) & MF_GRAYED);
  ShowWindow(child, 9 /* SW_RESTORE */);
  /* Merged caption buttons are skipped when entering from the right. */
  SendMessageA(mdi_client, WM_MDIMAXIMIZE, (WPARAM)child, 0);
  mdi_menu_replay(left, 4);
  CHECK(mdi_next_count == 2);
  mdi_next_expect(0, mdi_frame, mdi_bar, VK_LEFT);
  mdi_next_expect(1, mdi_frame, fs, VK_LEFT);
  CHECK(mdi_at(child, WM_INITMENUPOPUP, 0) < 0);
  const UINT merged[] = {VK_DOWN, VK_RIGHT, VK_RIGHT, VK_RIGHT, VK_RIGHT, VK_F10};
  mdi_menu_replay(merged, 6);
  CHECK(mdi_next_count == 2);
  CHECK(mdi_at(mdi_frame, WM_INITMENUPOPUP, 0) >= 0);
  SendMessageA(mdi_client, WM_MDIRESTORE, (WPARAM)child, 0);

  WNDCLASSA cls = {.lpfnWndProc = mdi_override_proc, .lpszClassName = "MDI next override"};
  CHECK(RegisterClassA(&cls));
  HMENU bar = CreateMenu();
  CHECK(AppendMenuA(bar, MF_STRING, 7100, "&Override"));
  mdi_override = CreateWindowExA(0, cls.lpszClassName, "Override", WS_VISIBLE | WS_SYSMENU,
                                  0, 0, 200, 100, 0, bar, 0, 0);
  CHECK(mdi_override);
  SetFocus(child);
  const UINT custom[] = {VK_LEFT, VK_RETURN};
  mdi_menu_replay(custom, 2);
  CHECK(mdi_at(mdi_override, WM_INITMENU, 0) >= 0 &&
        mdi_at(mdi_override, WM_MENUSELECT, 0) >= 0);
  delivered = mdi_at(mdi_override, WM_COMMAND, 0);
  CHECK(delivered >= 0 && mdi_log[delivered].wp == 7100);
  mdi_partial_override = 1;
  mdi_menu_replay(f10, 2);
  CHECK(mdi_at(mdi_override, WM_INITMENU, 0) < 0);
  CHECK(mdi_at(mdi_frame, WM_INITMENUPOPUP, 0) >= 0);
  mdi_partial_override = 0;
  CHECK(DestroyWindow(mdi_override));
  mdi_override = 0;
  CHECK(UnregisterClassA(cls.lpszClassName, 0));
  /* Destroy a returned child before the sender can switch, the current
   * child in WM_NEXTMENU, and the new owner in WM_INITMENUPOPUP. */
  for (UINT when = 1; when <= 3; when++) {
    HWND temp = mdi_new("Boundary destruction");
    mdi_destroy_target = temp;
    mdi_destroy_at = when;
    const UINT destroy[] = {VK_LEFT, VK_LEFT, VK_ESCAPE};
    mdi_menu_replay(destroy, 3);
    CHECK(!IsWindow(temp) && !mdi_destroy_at);
    SendMessageA(mdi_client, WM_MDIACTIVATE, (WPARAM)child, 0);
    mdi_menu_replay(escape, 2); /* a new tracking session still works */
    CHECK(mdi_next_count == 1);
  }
  mdi_traversing = 0;
  mdi_pump();
  puts("TRACE fx-os-mdi boundaries: F10 replay, both directions, child/frame notifications and commands, "
       "Escape/F10 cleanup, minimized/merged children, override, partial override, callback destruction");
}

static void mdi_drag_policy(HWND kid[3]) {
  HWND h = kid[0];
  BOOL saved;
  CHECK(SystemParametersInfoA(38, 0, &saved, 0));
  SendMessageA(mdi_client, WM_MDIACTIVATE, (WPARAM)h, 0);
  for (UINT full = 0; full <= 1; full++) {
    /* Feed the existing appearance consumer; the fixture normally refuses
     * profile writes, as covered by test_g23_appearance. */
    struct appearance policy;
    ap_default(&policy, 5);
    policy.effects = (policy.effects & ~AP_FULL_DRAG) | (full ? AP_FULL_DRAG : 0);
    char encoded[AP_HEX_BYTES + 1];
    ap_encode(&policy, encoded);
    u32_appearance_load(encoded);
    mdi_pump();
    BOOL selected;
    CHECK(SystemParametersInfoA(38, 0, &selected, 0) && selected == (BOOL)full);
    /* Synchronous cancellation from an application callback must release
     * capture immediately, restore geometry, and leave the tracker reusable. */
    CHECK(SetWindowPos(h, 0, 30, 40, 180, 120, SWP_NOZORDER | SWP_NOACTIVATE));
    mdi_pump();
    RECT cancel_start = local_rect(h);
    mdi_cancel_checks = 0;
    PostMessageA(h, WM_KEYDOWN, VK_RIGHT, 0);
    PostMessageA(h, MDI_TRACK_CANCEL, 0, 0);
    PostMessageA(h, WM_KEYDOWN, VK_RETURN, 0);
    SendMessageA(h, WM_SYSCOMMAND, SC_MOVE, 0);
    RECT cancelled = local_rect(h);
    CHECK(mdi_cancel_checks == 1 && EqualRect(&cancelled, &cancel_start) && !GetCapture());
    mdi_pump();
    for (UINT size = 0; size <= 1; size++) {
      for (UINT accept = 0; accept <= 1; accept++) {
        CHECK(SetWindowPos(h, 0, 30, 40, 180, 120, SWP_NOZORDER | SWP_NOACTIVATE));
        mdi_pump();
        mdi_track_start = local_rect(h);
        struct u32_window *frame = u32_window(mdi_frame);
        UINT bytes = frame->surface.pitch * frame->surface.height;
        void *pixels = !full && !accept ? HeapAlloc((HANDLE)1, 0, bytes) : 0;
        if (!full && !accept) {
          CHECK(pixels);
          memcpy(pixels, frame->surface.pixels, bytes);
        }
        mdi_track_check = mdi_track_adjust = 1;
        mdi_track_full = full;
        mdi_track_proposals = mdi_track_checks = 0;
        mdi_logged = 0;
        if(size)PostMessageA(h, WM_KEYDOWN, VK_RIGHT, 0); /* select the sizing edge */
        PostMessageA(h, WM_KEYDOWN, VK_RIGHT, 0);
        PostMessageA(h, MDI_TRACK_CHECK, 0, 0);
        PostMessageA(h, WM_KEYDOWN, accept ? VK_RETURN : VK_ESCAPE, 0);
        SendMessageA(h, WM_SYSCOMMAND, size ? SC_SIZE : SC_MOVE, 0);
        mdi_track_check = mdi_track_adjust = 0;
        RECT expected = mdi_track_start, actual = local_rect(h);
        if (accept) {
          if (size)
            expected.right += 11;
          else
            OffsetRect(&expected, 11, 5);
        }
        CHECK(EqualRect(&actual, &expected) && mdi_track_proposals == 1 && mdi_track_checks == 1);
        if (pixels) {
          CHECK(!memcmp(pixels, frame->surface.pixels, bytes));
          HeapFree((HANDLE)1, 0, pixels);
        }
        CHECK(!GetCapture() && mdi_at(h, WM_ENTERSIZEMOVE, 0) >= 0 &&
              mdi_at(h, WM_EXITSIZEMOVE, 0) >= 0);
      }
    }
    /* Real pointer replay also commits/cancels in either preference. */
    for (UINT accept = 0; accept <= 1; accept++) {
      CHECK(SetWindowPos(h, 0, 30, 40, 180, 120, SWP_NOZORDER | SWP_NOACTIVATE));
      mdi_pump();
      RECT start = local_rect(h);
      mdi_move(mdi_at_window(h, 40, 10));
      mdi_button(1, 0);
      mdi_move(mdi_at_window(h, 64, 26));
      if (!accept) {
        mdi_key(1, 1);
        mdi_key(1, 0);
      }
      mdi_button(0, 1);
      mdi_pump();
      RECT actual = local_rect(h);
      if (accept)
        OffsetRect(&start, 24, 16);
      CHECK(EqualRect(&start, &actual) && !GetCapture());
    }
  }
  u32_appearance_load("");
  BOOL restored;
  CHECK(SystemParametersInfoA(38, 0, &restored, 0) && restored == saved);
  SendMessageA(mdi_client, WM_MDITILE, MDITILE_VERTICAL, 0);
  mdi_pump();
  puts("TRACE fx-os-mdi drag: outline/full-window, keyboard move/size intermediate geometry, "
       "callback adjustment, exact Escape restoration, Enter commit, pointer cancel/commit");
}

static void mdi_outline_repaint(HWND h) {
  struct appearance policy;
  ap_default(&policy, 5);
  policy.effects &= ~AP_FULL_DRAG;
  char encoded[AP_HEX_BYTES + 1];
  ap_encode(&policy, encoded);
  u32_appearance_load(encoded);
  SendMessageA(mdi_client, WM_MDIACTIVATE, (WPARAM)h, 0);
  BOOL full;
  CHECK(SystemParametersInfoA(38, 0, &full, 0) && !full);
  CHECK(SetWindowPos(h, 0, 30, 40, 180, 120, SWP_NOZORDER | SWP_NOACTIVATE));
  mdi_pump();
  RECT start = local_rect(h);
  struct u32_window *frame = u32_window(mdi_frame);
  UINT bytes = frame->surface.pitch * frame->surface.height;
  void *before = HeapAlloc((HANDLE)1, 0, bytes), *expected = HeapAlloc((HANDLE)1, 0, bytes);
  CHECK(before && expected);
  memcpy(before, frame->surface.pixels, bytes);
  mdi_repaint(h);
  memcpy(expected, frame->surface.pixels, bytes);
  memcpy(frame->surface.pixels, before, bytes);
  mdi_repaint_target = h;
  mdi_repaint_before = before;
  mdi_repaint_bytes = bytes;
  mdi_repaint_checks = 0;
  u32_backend.call = mdi_repaint_backend;
  /* fx-q3msg: the probe injects the send inside GetMessage's W32_MSG_GET,
   * which the queue status page skips while no send is queued; this
   * interleaving runs with every call made. */
  const volatile struct ciuki_w32_queue_status *(*page)(void) = u32_backend.queue_status;
  u32_backend.queue_status = 0;
  PostMessageA(h, WM_KEYDOWN, VK_RIGHT, 0);
  PostMessageA(h, WM_KEYDOWN, VK_ESCAPE, 0);
  SendMessageA(h, WM_SYSCOMMAND, SC_MOVE, 0);
  u32_backend.call = ui_kernel_call;
  u32_backend.queue_status = page;
  mdi_repaint_target = 0;
  RECT actual = local_rect(h);
  CHECK(mdi_repaint_checks == 1 && !mdi_repaint_pending && !GetCapture() && EqualRect(&actual, &start));
  CHECK(!memcmp(expected, frame->surface.pixels, bytes));
  HeapFree((HANDLE)1, 0, before);
  HeapFree((HANDLE)1, 0, expected);
  u32_appearance_load("");
  SendMessageA(mdi_client, WM_MDITILE, MDITILE_VERTICAL, 0);
  mdi_pump();
  puts("TRACE fx-os-mdi review repaint: blocking cross-thread send inside GetMessage, repaint over outline, Escape matches expected surface");
}

static void mdi_sync_menu_cancel(HWND child) {
  mdi_traversing = mdi_cancel_idle = 1;
  mdi_cancel_checks = 0;
  const UINT enter[] = {VK_LEFT};
  mdi_menu_replay(enter, 1);
  CHECK(mdi_cancel_checks == 1 && !mdi_cancel_idle && mdi_next_count == 1);
  int opened = mdi_at(child, WM_INITMENUPOPUP, 0);
  CHECK(opened >= 0 && mdi_at(child, WM_SYSCOMMAND, opened) < 0 && mdi_at(child, WM_COMMAND, opened) < 0);
  CHECK(mdi_at(child, WM_UNINITMENUPOPUP, 0) >= 0 && mdi_at(mdi_frame, WM_EXITMENULOOP, 0) >= 0);
  const UINT again[] = {VK_LEFT, VK_ESCAPE};
  mdi_menu_replay(again, 2);
  CHECK(mdi_next_count == 1 && mdi_at(child, WM_INITMENUPOPUP, 0) >= 0);
  mdi_traversing = 0;
  puts("TRACE fx-os-mdi review cancellation: synchronous menu idle cancellation, capture released immediately, no command, subsequent tracking");
}

static void mdi_bordered_outline(HWND h) {
  LONG exstyle = GetWindowLongA(mdi_client, GWL_EXSTYLE);
  SetWindowLongA(mdi_client, GWL_EXSTYLE, exstyle | WS_EX_CLIENTEDGE);
  CHECK(SetWindowPos(mdi_client, 0, 0, 0, 0, 0,
        SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED));
  struct appearance policy;
  ap_default(&policy, 5);
  policy.effects &= ~AP_FULL_DRAG;
  char encoded[AP_HEX_BYTES + 1];
  ap_encode(&policy, encoded);
  u32_appearance_load(encoded);
  for (UINT clipped = 0; clipped <= 1; clipped++) {
    CHECK(SetWindowPos(h, 0, clipped ? -12 : 30, clipped ? -4 : 40, 180, 120,
                      SWP_NOZORDER | SWP_NOACTIVATE));
    mdi_pump();
    RECT start = local_rect(h), pending = start, clip;
    OffsetRect(&pending, 8, 0);
    struct u32_window *frame = u32_window(mdi_frame);
    POINT co = {0, 0}, so = u32_surface_origin(frame);
    CHECK(ClientToScreen(mdi_client, &co) && GetClientRect(mdi_client, &clip));
    OffsetRect(&pending, co.x - so.x, co.y - so.y);
    OffsetRect(&clip, co.x - so.x, co.y - so.y);
    UINT bytes = frame->surface.pitch * frame->surface.height;
    void *before = HeapAlloc((HANDLE)1, 0, bytes), *expected = HeapAlloc((HANDLE)1, 0, bytes);
    CHECK(before && expected);
    memcpy(before, frame->surface.pixels, bytes);
    /* Independent oracle: draw in the root surface's coordinate space,
     * with a clip derived from ClientToScreen, never the parent's band DC. */
    HDC dc = u32_gdi->acquire(&frame->surface, (POINT){0, 0}, &clip, 1, 0, 0);
    CHECK(dc && DrawFocusRect(dc, &pending));
    memcpy(expected, frame->surface.pixels, bytes);
    CHECK(memcmp(before, expected, bytes)); /* the outline must actually render */
    CHECK(DrawFocusRect(dc, &pending));
    RECT touched[U32_RECTS];
    (void)u32_gdi->release(dc, touched, U32_RECTS);
    CHECK(!memcmp(before, frame->surface.pixels, bytes));
    mdi_outline_target = h;
    mdi_outline_pixels = expected;
    mdi_outline_bytes = bytes;
    mdi_outline_checks = 0;
    u32_backend.call = mdi_outline_backend;
    PostMessageA(h, WM_KEYDOWN, VK_RIGHT, 0);
    PostMessageA(h, WM_KEYDOWN, VK_ESCAPE, 0);
    SendMessageA(h, WM_SYSCOMMAND, SC_MOVE, 0);
    u32_backend.call = ui_kernel_call;
    mdi_outline_target = 0;
    RECT actual = local_rect(h);
    CHECK(mdi_outline_checks == 1 && EqualRect(&actual, &start) && !GetCapture());
    CHECK(!memcmp(before, frame->surface.pixels, bytes));
    HeapFree((HANDLE)1, 0, before);
    HeapFree((HANDLE)1, 0, expected);
  }
  SetWindowLongA(mdi_client, GWL_EXSTYLE, exstyle);
  CHECK(SetWindowPos(mdi_client, 0, 0, 0, 0, 0,
        SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED));
  u32_appearance_load("");
  SendMessageA(mdi_client, WM_MDITILE, MDITILE_VERTICAL, 0);
  mdi_pump();
  puts("TRACE fx-os-mdi review bordered client: visible outline matches ClientToScreen placement and client-edge clipping, Escape erases it");
}

/* WM_MDISETMENU moves the window list and the merged items; DestroyWindow
 * of the active child leaves none active (Windows 98); the Unicode entry
 * points; the client's scroll bars. */
static void mdi_misc(HWND kid[3]) {
  HMENU bar = CreateMenu(), window = CreatePopupMenu();
  AppendMenuA(window, MF_STRING, 300, "&Cascade");
  AppendMenuA(bar, MF_POPUP, (uintptr_t)window, "&Window");
  CHECK((HMENU)SendMessageA(mdi_client, WM_MDISETMENU, (WPARAM)bar, (LPARAM)window) == mdi_bar);
  CHECK(GetMenu(mdi_frame) == bar && GetMenuItemCount(window) == 5 && GetMenuItemCount(mdi_windows) == 3);
  SendMessageA(mdi_client, WM_MDIMAXIMIZE, (WPARAM)kid[0], 0);
  CHECK(GetMenuItemCount(bar) == 5);
  CHECK((HMENU)SendMessageA(mdi_client, WM_MDISETMENU, (WPARAM)mdi_bar, (LPARAM)mdi_windows) == bar);
  CHECK(GetMenuItemCount(bar) == 1 && GetMenuItemCount(mdi_bar) == 6 &&
        GetMenuItemCount(mdi_windows) == 7 && GetMenuItemCount(window) == 1);
  CHECK((HMENU)SendMessageA(mdi_client, WM_MDIREFRESHMENU, 0, 0) == mdi_bar);
  SendMessageA(mdi_client, WM_MDIRESTORE, (WPARAM)kid[0], 0);
  DestroyMenu(bar);
  mdi_pump();

  /* DestroyWindow: WM_PARENTNOTIFY hides the active child, none is active */
  HWND gone = mdi_new("Gone");
  CHECK(mdi_active(0) == gone);
  mdi_logged = 0;
  DestroyWindow(gone);
  int hidden = mdi_at(gone, WM_SHOWWINDOW, 0);
  CHECK(hidden >= 0 && !mdi_log[hidden].wp && mdi_at(gone, WM_DESTROY, hidden) > hidden);
  CHECK(!mdi_active(0) && GetMenuItemCount(mdi_windows) == 7);
  SendMessageA(mdi_client, WM_MDIACTIVATE, (WPARAM)kid[0], 0);
  CHECK(mdi_active(0) == kid[0]);

  /* Unicode: WM_MDICREATE with MDICREATESTRUCTW, CreateMDIWindowW,
   * DefMDIChildProcW, DefFrameProcW */
  WNDCLASSW wide = {.lpfnWndProc = mdi_wide_proc, .lpszClassName = (const WCHAR *)u"MDI wide"};
  CHECK(RegisterClassW(&wide));
  MDICREATESTRUCTW mw = {(const WCHAR *)u"MDI wide", (const WCHAR *)u"Wide é", 0,
                         MDI_DEFAULT, MDI_DEFAULT, MDI_DEFAULT, MDI_DEFAULT, 0, 0x77};
  HWND w1 = (HWND)SendMessageW(mdi_client, WM_MDICREATE, 0, (LPARAM)&mw);
  CHECK(w1 && IsWindowUnicode(w1) && mdi_param == 0x77 && mdi_wide_title[5] == 0xe9 &&
        mdi_wide_title[0] == 'W' && !mdi_wide_title[6]);
  char text[32];
  CHECK(GetWindowTextA(w1, text, sizeof(text)) == 6 && !strcmp(text, "Wide \xe9"));
  /* fx-accents: the ANSI/Unicode title boundary is CP1252, including the
   * smart apostrophe; none of the accented bytes is an ASCII placeholder. */
  const WCHAR accents[]={0xe0,0xe8,0xe9,0xec,0xed,0xf2,0xf3,0xf9,0xfa,0xc0,0xc8,0xc9,0xcc,0xd2,0xd9,0x2019,0xab,0xbb,0};
  const char ansi_accents[]="\xe0\xe8\xe9\xec\xed\xf2\xf3\xf9\xfa\xc0\xc8\xc9\xcc\xd2\xd9\x92\xab\xbb";
  WCHAR wide_text[32];
  CHECK(SendMessageW(w1,WM_SETTEXT,0,(LPARAM)accents));
  CHECK(GetWindowTextA(w1,text,sizeof(text))==18 && !strcmp(text,ansi_accents));
  CHECK(GetWindowTextW(w1,wide_text,32)==18 && !memcmp(wide_text,accents,sizeof(accents)));
  CHECK(SendMessageW(w1,WM_SETTEXT,0,(LPARAM)u"Wide é"));
  HWND w2 = CreateMDIWindowW((const WCHAR *)u"MDI wide", (const WCHAR *)u"Second", 0, MDI_DEFAULT,
                             MDI_DEFAULT, MDI_DEFAULT, MDI_DEFAULT, mdi_client, 0, 5);
  mdi_pump();
  CHECK(w2 && mdi_param == 5 && mdi_active(0) == w2 && GetMenuItemCount(mdi_windows) == 9);
  mdi_menu_text(mdi_windows, 7, "&4 Wide \xe9");
  SendMessageW(mdi_client, WM_MDIMAXIMIZE, (WPARAM)w2, 0);
  CHECK(DefFrameProcW(mdi_frame, mdi_client, WM_SETTEXT, 0, (LPARAM)u"Wide frame") == 1);
  mdi_frame_title("Wide frame - [Second]");
  SendMessageW(w2, WM_SYSCOMMAND, SC_CLOSE, 0);
  CHECK(!IsWindow(w2) && mdi_active(0) == w1 && IsZoomed(w1));
  mdi_frame_title("Wide frame - [Wide \xe9]");
  SendMessageA(mdi_client, WM_MDIRESTORE, (WPARAM)w1, 0);
  SendMessageA(mdi_client, WM_MDIDESTROY, (WPARAM)w1, 0);
  CHECK(!IsWindow(w1) && GetMenuItemCount(mdi_bar) == 2);
  SetWindowTextA(mdi_frame, "Editor");
  mdi_frame_title("Editor");
  CHECK(UnregisterClassW((const WCHAR *)u"MDI wide", 0));
  SendMessageA(mdi_client, WM_MDIACTIVATE, (WPARAM)kid[0], 0);
  CHECK(SendMessageA(mdi_client, WM_MDITILE, MDITILE_VERTICAL, 0) == 3);
  mdi_pump();

  /* CalcChildScroll: a child partly outside shows the client's scroll bar
   * (WM_MOVE in DefMDIChildProc), back inside hides it. */
  RECT area, r = local_rect(kid[1]);
  GetClientRect(mdi_client, &area);
  CHECK(!(GetWindowLongA(mdi_client, GWL_STYLE) & WS_HSCROLL));
  SetWindowPos(kid[1], 0, area.right - 30, r.top, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
  mdi_pump();
  int low = 0, high = 0;
  CHECK((GetWindowLongA(mdi_client, GWL_STYLE) & WS_HSCROLL) &&
        GetScrollRange(mdi_client, SB_HORZ, &low, &high) && high > 0);
  SetWindowPos(kid[1], 0, r.left, r.top, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
  /* the tiling inside the narrower client fits again: no scroll bars */
  SendMessageA(mdi_client, WM_MDITILE, MDITILE_VERTICAL, 0);
  mdi_pump();
  CHECK(!(GetWindowLongA(mdi_client, GWL_STYLE) & (WS_HSCROLL | WS_VSCROLL)));
  puts("TRACE fx-mdi misc: WM_MDISETMENU with a maximized child, WM_MDIREFRESHMENU, DestroyWindow "
       "of the active child, Unicode WM_MDICREATE/CreateMDIWindowW/DefFrameProcW, CalcChildScroll");
}

/* Creation cases of Wine's Windows-validated conformance test
 * (dlls/user32/tests/win.c test_MDI_create): every style bit but WS_POPUP
 * gives a disabled, minimized child that is not activated; WS_POPUP is
 * dropped without MDIS_ALLCHILDSTYLES and refused with it, where the child
 * keeps its own styles; WS_MAXIMIZE merges the frame's menu at once. */
static void mdi_conformance(void) {
  UINT before = (UINT)GetMenuItemCount(mdi_windows) - 4;
  HWND all = CreateWindowExA(WS_EX_MDICHILD, "MDI doc", "All", 0x7fffffff, MDI_DEFAULT, MDI_DEFAULT,
                             MDI_DEFAULT, MDI_DEFAULT, mdi_client, 0, 0, 0);
  CHECK(all && GetWindowLongA(all, GWL_ID) == (LONG)(5000 + before) && IsIconic(all) &&
        !IsWindowEnabled(all) && mdi_active(0) != all && GetMenuItemCount(mdi_bar) == 2);
  SendMessageA(mdi_client, WM_MDIDESTROY, (WPARAM)all, 0);
  CHECK(!IsWindow(all));
  HWND popup = CreateWindowExA(WS_EX_MDICHILD, "MDI doc", "Popup", 0xffffffffu, MDI_DEFAULT,
                               MDI_DEFAULT, MDI_DEFAULT, MDI_DEFAULT, mdi_client, 0, 0, 0);
  CHECK(popup && !(GetWindowLongA(popup, GWL_STYLE) & WS_POPUP) && GetParent(popup) == mdi_client);
  SendMessageA(mdi_client, WM_MDIDESTROY, (WPARAM)popup, 0);
  UINT from = mdi_logged;
  HWND zoomed = CreateWindowExA(WS_EX_MDICHILD, "MDI doc", "Zoomed", WS_MAXIMIZE, MDI_DEFAULT,
                                MDI_DEFAULT, MDI_DEFAULT, MDI_DEFAULT, mdi_client, 0, 0, 0);
  mdi_pump();
  CHECK(zoomed && IsZoomed(zoomed) && mdi_active(0) == zoomed && GetMenuItemCount(mdi_bar) == 6);
  /* MDI review, finding 4: the creation's WM_SIZE is SIZE_RESTORED; the
   * maximized state follows with its own WM_SIZE (Wine's
   * WmCreateMaximizedChildSeq), which merges the frame's menu */
  int first_size = mdi_at(zoomed, WM_SIZE, (int)from);
  CHECK(first_size >= 0 && mdi_log[first_size].wp == SIZE_RESTORED);
  int zoom_size = mdi_at(zoomed, WM_SIZE, first_size + 1);
  CHECK(zoom_size > first_size && mdi_log[zoom_size].wp == SIZE_MAXIMIZED);
  mdi_frame_title("Editor - [Zoomed]");
  SendMessageA(mdi_client, WM_MDIDESTROY, (WPARAM)zoomed, 0);
  mdi_pump();
  CHECK(!IsWindow(zoomed) && GetMenuItemCount(mdi_bar) == 6 && IsZoomed(mdi_active(0)));
  SendMessageA(mdi_client, WM_MDIRESTORE, (WPARAM)mdi_active(0), 0);
  CHECK(GetMenuItemCount(mdi_bar) == 2);
  mdi_frame_title("Editor");
  CLIENTCREATESTRUCT ccs = {0, 7000};
  HWND styles = CreateWindowExA(0, "MDICLIENT", 0, WS_CHILD | MDIS_ALLCHILDSTYLES, 0, 0, 100, 100,
                                mdi_frame, 0, 0, &ccs);
  CHECK(styles);
  CHECK(!CreateWindowExA(WS_EX_MDICHILD, "MDI doc", "Popup", WS_POPUP, 0, 0, 50, 50, styles, 0, 0, 0));
  HWND plain = CreateWindowExA(WS_EX_MDICHILD, "MDI doc", "Plain", WS_BORDER, 0, 0, 50, 50, styles,
                               0, 0, 0);
  DWORD style = (DWORD)GetWindowLongA(plain, GWL_STYLE);
  CHECK(plain && (style & (WS_CHILD | WS_CLIPSIBLINGS)) == (WS_CHILD | WS_CLIPSIBLINGS) &&
        !(style & (WS_VISIBLE | WS_DLGFRAME | WS_THICKFRAME | WS_SYSMENU)) &&
        GetWindowLongA(plain, GWL_ID) == 7000);
  CHECK(DestroyWindow(styles) && !IsWindow(plain));
  puts("TRACE fx-mdi conformance: all-styles child, WS_POPUP dropped or refused (MDIS_ALLCHILDSTYLES), "
       "WS_MAXIMIZE at creation, maximized state kept by WM_MDIDESTROY");
}

/* fx-winpos: the MDI review findings 1, 6 and 7. */
static HWND mdi_kill_client, mdi_kill_target;
static BOOL mdi_kill_on_redraw, mdi_kill_on_deactivate;
static LRESULT W32API mdi_kill_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  /* finding 1: the previous maximized child destroys the client in its
   * WM_SETREDRAW(FALSE) */
  if (m == WM_SETREDRAW && !wp && mdi_kill_on_redraw) {
    mdi_kill_on_redraw = 0;
    DestroyWindow(mdi_kill_client);
    return 0;
  }
  /* finding 7: the child being deactivated destroys the one proposed */
  if (m == WM_MDIACTIVATE && (HWND)wp == h && mdi_kill_on_deactivate) {
    mdi_kill_on_deactivate = 0;
    DestroyWindow(mdi_kill_target);
  }
  return DefMDIChildProcA(h, m, wp, lp);
}
/* fx-winpos review, finding 1: the frame destroys the client in the
 * WM_WINDOWPOSCHANGING of DrawMenuBar's frame change */
static BOOL mdi_kill_on_frame;
static LRESULT W32API mdi_kill_frame_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  if (m == WM_WINDOWPOSCHANGING && mdi_kill_on_frame) {
    mdi_kill_on_frame = 0;
    DestroyWindow(mdi_kill_client);
  }
  return DefWindowProcA(h, m, wp, lp);
}
static HWND mdi_kill_setup(HWND frame, HWND kids[2]) {
  CLIENTCREATESTRUCT ccs = {0, 6000};
  mdi_kill_client = CreateWindowExA(0, "MDICLIENT", 0, WS_CHILD | WS_VISIBLE, 0, 0, 300, 200, frame, 0, 0, &ccs);
  CHECK(mdi_kill_client);
  for (UINT i = 0; i < 2; i++) {
    kids[i] = CreateWindowExA(WS_EX_MDICHILD, "MDI kill", "kill", 0, MDI_DEFAULT, MDI_DEFAULT, MDI_DEFAULT,
                              MDI_DEFAULT, mdi_kill_client, 0, 0, 0);
    CHECK(kids[i]);
  }
  mdi_pump();
  return mdi_kill_client;
}
static void mdi_review(HWND kid[3]) {
  /* finding 6: a merged menu bar that wraps onto a second row shrinks the
   * frame's client area; DrawMenuBar's frame change resizes MDICLIENT */
  RECT saved;
  GetWindowRect(mdi_frame, &saved);
  RECT one, two;
  CHECK(GetMenuItemRect(mdi_frame, mdi_bar, 0, &one) && GetMenuItemRect(mdi_frame, mdi_bar, 1, &two));
  int items = two.right - one.left, width = items + 30 + 6;
  if (width < GetSystemMetrics(34))
    width = GetSystemMetrics(34);
  CHECK(MoveWindow(mdi_frame, saved.left, saved.top, width, saved.bottom - saved.top, 1));
  mdi_pump();
  RECT before, frame_client, client;
  GetClientRect(mdi_frame, &before);
  SendMessageA(mdi_client, WM_MDIMAXIMIZE, (WPARAM)kid[0], 0);
  mdi_pump();
  CHECK(IsZoomed(kid[0]) && GetMenuItemCount(mdi_bar) == 6);
  RECT first, last;
  CHECK(GetMenuItemRect(mdi_frame, mdi_bar, 0, &first) && GetMenuItemRect(mdi_frame, mdi_bar, 5, &last) &&
        last.top > first.top); /* two rows */
  GetClientRect(mdi_frame, &frame_client);
  client = local_rect(mdi_client);
  CHECK(frame_client.bottom < before.bottom && client.bottom - client.top == frame_client.bottom &&
        client.right - client.left == frame_client.right);
  SendMessageA(mdi_client, WM_MDIRESTORE, (WPARAM)kid[0], 0);
  mdi_pump();
  GetClientRect(mdi_frame, &frame_client);
  client = local_rect(mdi_client);
  CHECK(GetMenuItemCount(mdi_bar) == 2 && frame_client.bottom == before.bottom &&
        client.bottom - client.top == frame_client.bottom);
  CHECK(MoveWindow(mdi_frame, saved.left, saved.top, saved.right - saved.left, saved.bottom - saved.top, 1));
  SendMessageA(mdi_client, WM_MDITILE, MDITILE_VERTICAL, 0);
  mdi_pump();

  traces = 0;
  WNDCLASSA kill = {.lpfnWndProc = mdi_kill_proc, .lpszClassName = "MDI kill"};
  CHECK(RegisterClassA(&kill));
  HWND frame = CreateWindowExA(0, "USER fixture", "kill frame", WS_CAPTION | WS_THICKFRAME, 0, 0, 400, 300,
                               0, 0, 0, 0);
  CHECK(frame);
  /* finding 1: the record is not used after the client is gone */
  HWND kids[2];
  mdi_kill_setup(frame, kids);
  ShowWindow(kids[0], 3);
  CHECK(IsZoomed(kids[0]));
  /* a disabled child ignores WM_CHILDACTIVATE: its maximize reaches the
   * WM_SIZE switch of DefMDIChildProc with the other child maximized */
  EnableWindow(kids[1], 0);
  mdi_kill_on_redraw = 1;
  ShowWindow(kids[1], 3);
  CHECK(!mdi_kill_on_redraw && !IsWindow(mdi_kill_client) && !IsWindow(kids[0]) && !IsWindow(kids[1]));
  /* finding 7: a child destroyed by the deactivation is not made active */
  mdi_kill_setup(frame, kids);
  CHECK((HWND)SendMessageA(mdi_kill_client, WM_MDIGETACTIVE, 0, 0) == kids[1]);
  mdi_kill_target = kids[0];
  mdi_kill_on_deactivate = 1;
  SendMessageA(mdi_kill_client, WM_MDIACTIVATE, (WPARAM)kids[0], 0);
  HWND active = (HWND)SendMessageA(mdi_kill_client, WM_MDIGETACTIVE, 0, 0);
  CHECK(!mdi_kill_on_deactivate && !IsWindow(kids[0]) && (!active || IsWindow(active)));
  CHECK(DestroyWindow(frame));
  mdi_pump();
  /* fx-winpos review, finding 1: the frame's procedure destroys the client
   * while the merged menu bar changes (augment on maximize, restore on
   * WM_MDIDESTROY of the maximized child); the record is not used after */
  WNDCLASSA killframe = {.lpfnWndProc = mdi_kill_frame_proc, .lpszClassName = "MDI killframe"};
  CHECK(RegisterClassA(&killframe));
  HMENU bar = CreateMenu();
  CHECK(bar && AppendMenuA(bar, MF_STRING, 1, "&File"));
  frame = CreateWindowExA(0, "MDI killframe", "kill bar", WS_CAPTION | WS_THICKFRAME, 0, 0, 400, 300, 0,
                          bar, 0, 0);
  CHECK(frame);
  mdi_kill_setup(frame, kids);
  mdi_kill_on_frame = 1;
  ShowWindow(kids[0], 3);
  CHECK(!mdi_kill_on_frame && !IsWindow(mdi_kill_client) && !IsWindow(kids[0]) && !IsWindow(kids[1]));
  mdi_kill_setup(frame, kids);
  ShowWindow(kids[0], 3);
  CHECK(IsZoomed(kids[0]) && GetMenuItemCount(bar) == 5);
  EnableWindow(kids[1], 0); /* no next child: the maximized one leaves the bar */
  mdi_kill_on_frame = 1;
  SendMessageA(mdi_kill_client, WM_MDIDESTROY, (WPARAM)kids[0], 0);
  CHECK(!mdi_kill_on_frame && !IsWindow(mdi_kill_client) && !IsWindow(kids[0]));
  CHECK(DestroyWindow(frame));
  if (IsMenu(bar))
    DestroyMenu(bar);
  mdi_pump();
  CHECK(UnregisterClassA("MDI killframe", 0));
  CHECK(UnregisterClassA("MDI kill", 0));
  puts("TRACE fx-mdi review: wrapped merged bar resizes MDICLIENT, client destroyed in WM_SETREDRAW, "
       "activation of a destroyed child, creation SIZE_RESTORED, client destroyed by the frame during "
       "the merged bar's frame change");
}
static void test_mdi(void) {
  /* Pixel regressions must use real GDI handles: the transport-only table
   * does not implement the PatBlt operations used by DrawFocusRect. */
  BOOL production_gdi = host_gdi_proc != 0;
  if (production_gdi) {
    host_modules = real_gdi = 1;
    u32_gdi = 0;
    u32_gdi_ensure();
    CHECK(u32_gdi && u32_gdi != &test_gdi);
  }
  UINT saved_layout = u32_layout;
  shared_input[0] = 0;
  u32_layout = 0;
  outgoing_count = 0;
  HWND before = GetActiveWindow();
  WNDCLASSA frame = {.lpfnWndProc = mdi_frame_proc, .lpszClassName = "MDI frame"};
  WNDCLASSA doc = {.style = 8, .lpfnWndProc = mdi_child_proc, .cbWndExtra = 8,
                   .lpszClassName = "MDI doc"};
  CHECK(RegisterClassA(&frame) && RegisterClassA(&doc));
  /* WS_EX_MDICHILD needs an MDI client as parent. */
  CHECK(!CreateWindowExA(WS_EX_MDICHILD, "MDI doc", "orphan", 0, 0, 0, 10, 10, windows[0], 0, 0, 0));
  HWND kid[3];
  mdi_creation(kid);
  mdi_activation(kid);
  mdi_keyboard(kid);
  mdi_maximize(kid);
  mdi_arrangement(kid);
  mdi_more_windows(kid);
  mdi_mouse(kid);
  mdi_window_menu_keys(kid);
  mdi_menu_boundaries(kid);
  mdi_sync_menu_cancel(kid[0]);
  mdi_drag_policy(kid);
  if (production_gdi) {
    mdi_outline_repaint(kid[0]);
    mdi_bordered_outline(kid[0]);
  }
  mdi_misc(kid);
  mdi_conformance();
  mdi_review(kid);
  CHECK(DestroyWindow(mdi_frame) && !IsWindow(kid[0]) && !IsWindow(mdi_client));
  mdi_frame = mdi_client = 0;
  mdi_pump();
  CHECK(UnregisterClassA("MDI frame", 0) && UnregisterClassA("MDI doc", 0));
  if (before && IsWindow(before)) {
    UINT gain[2] = {1, 1};
    event(u32_window(before), DESK_V3_ACTIVATE, gain, 2);
    discard();
  }
  u32_layout = saved_layout;
  shared_input[0] = saved_layout;
  u32_clear_input();
  outgoing_count = 0;
  if (production_gdi) {
    u32_set_gdi(&test_gdi);
    host_modules = real_gdi = 0;
    host_gdi_exit();
  }
  puts("PASS fx-mdi MDICLIENT, DefFrameProc, DefMDIChildProc, CreateMDIWindow, TranslateMDISysAccel");
}
