/* SPDX-License-Identifier: LGPL-2.1-or-later */
#include "internal.h"
#include <w32/controls.h>
/* fx-bc-w32q round 6: stacking serials. Higher is nearer the top. A
 * window raised (or a top-level window created) takes the next ZSERIAL; a
 * new child window takes the next ZBOTTOM, below every sibling: Windows
 * links a new child window at the bottom of its siblings and a new
 * top-level window at the top (Wine 10.0 win32u/window.c create_window,
 * "insert_after = WS_CHILD ? HWND_BOTTOM : HWND_TOP", "yes, even if the CBT
 * hook was called with HWND_TOP"). Both start mid-range, so neither wraps
 * before 2^30 creations. */
static UINT zserial = 0x40000000u, zbottom = 0x40000000u;
/* One fixed wire record, no allocation, callbacks or format interpretation.
 * USER is serialized; the kernel separately enforces these process caps. */
void u32_ui_log(struct u32_window *w, UINT event, UINT buttons, UINT result, const char *text) {
  static UINT dialogs, windows;
  BOOL window = (event & ~CIUKI_W32_UI_RESULT) >= CIUKI_W32_UI_SHOW;
  UINT *count = window ? &windows : &dialogs;
  UINT limit = window ? 512u : 128u;
  if (*count > limit) return;
  (*count)++;
  struct ciuki_w32_ui_diagnostic ui = {.event=event, .hwnd=U32_PTR(w->handle), .buttons=buttons, .result=result};
  for (UINT i=0; i<sizeof(ui.title) && w->title[i]; i++) ui.title[i]=w->title[i];
  if (text) for (UINT i=0; i<sizeof(ui.text) && text[i]; i++) ui.text[i]=text[i];
  u32_ui_record(&ui);
}
static UINT min_maximize(HWND h, int cmd, RECT *rect);
void u32_restack(struct u32_window *w, HWND after) {
  struct u32_window *a = U32_ORDER_SENTINEL(after) ? 0 : u32_window(after),
                    *order[U32_WINDOWS];
  UINT n = 0;
  if (after == HWND_TOPMOST) w->exstyle |= WS_EX_TOPMOST;
  else if (after == HWND_BOTTOM || after == HWND_NOTOPMOST ||
           (a && !(a->exstyle & WS_EX_TOPMOST))) {
    /* SetWindowPos: a window made non-topmost takes its owners and its owned
     * windows with it; a topmost owner cannot own a non-topmost window. */
    w->exstyle &= ~WS_EX_TOPMOST;
    for (struct u32_window *o = u32_window(w->owner); o; o = u32_window(o->owner))
      o->exstyle &= ~WS_EX_TOPMOST;
    for (UINT i = 0; i < U32_WINDOWS; i++) {
      struct u32_window *q = &u32_windows[i];
      UINT depth = 0;
      for (struct u32_window *o = q->handle ? u32_window(q->owner) : 0;
           o && depth < U32_WINDOWS; o = u32_window(o->owner), depth++)
        if (o == w) { q->exstyle &= ~WS_EX_TOPMOST; break; }
    }
  } else if (a) w->exstyle |= a->exstyle & WS_EX_TOPMOST;
  for (UINT i = 0; i < U32_WINDOWS; i++) {
    struct u32_window *q = &u32_windows[i];
    if (!q->handle || q == w || q->parent != w->parent) continue;
    UINT at = n++;
    while (at && order[at-1]->z > q->z) { order[at] = order[at-1]; at--; }
    order[at] = q;
  }
  UINT at = after == HWND_BOTTOM ? 0 : n;
  if (a) for (at = 0; at < n && order[at] != a; at++);
  for (UINT i = n; i > at; i--) order[i] = order[i-1];
  order[at] = w; n++;
  /* fx-hlmenu3 round 2 (review F4): each pass below stops once a pass
   * changed nothing (the next one would be identical), so a sibling list
   * that is already ordered costs one pass instead of n. */
  BOOL changed = 1;
  for (UINT pass = 0; pass < n && changed; pass++) {
    changed = 0;
    for (UINT i = 0; i < n; i++) {
      struct u32_window *o = u32_window(order[i]->owner);
      if (o && (o->exstyle & WS_EX_TOPMOST) && !(order[i]->exstyle & WS_EX_TOPMOST)) {
        order[i]->exstyle |= WS_EX_TOPMOST;
        changed = 1;
      }
    }
  }
  changed = 1;
  for (UINT pass = 0; pass < n && changed; pass++) {
    changed = 0;
    for (UINT i = 0; i + 1 < n; i++)
      if ((order[i]->exstyle & WS_EX_TOPMOST) && !(order[i+1]->exstyle & WS_EX_TOPMOST)) {
        struct u32_window *q = order[i]; order[i] = order[i+1]; order[i+1] = q;
        changed = 1;
      }
  }
  changed = 1;
  for (UINT pass = 0; pass < n && changed; pass++) {
    changed = 0;
    for (UINT i = 0; i < n; i++)
      for (UINT j = i+1; j < n; j++) if (order[i]->owner == order[j]->handle) {
        struct u32_window *q = order[i];
        for (UINT k = i; k < j; k++) order[k] = order[k+1];
        order[j] = q; changed = 1; break;
      }
  }
  for (UINT i = 0; i < n; i++) order[i]->z = ++zserial;
  u32_display_cache();
}
/* fx-hlmenu3: where CreateWindowEx puts a new top-level window. Windows
 * links it at HWND_TOP of its band: "When an application creates a window,
 * the system puts it at the top of the z-order for windows of the same
 * type", "All topmost windows appear in the z-order before any non-topmost
 * windows" and "An owned window is always above its owner in the z-order"
 * (Microsoft Learn, Window Features). Wine 10.0 server/window.c link_window
 * (WINPTR_TOP, from create_window's first apply_window_pos) walks the
 * topmost windows from the top and, meeting the new window's owner among
 * them, makes the window WS_EX_TOPMOST above it ("keep it above owner").
 * USER gave every new window the highest z and left its extended style as
 * created: a dialog owned by a WS_EX_TOPMOST frame stayed non-topmost above
 * it, a state Windows never has. The leased-screen presenter ranks windows
 * by band first (display.c uncovered): it took the frame for the window
 * above and dropped all of the dialog's paints (trial upd13q, boot 147,
 * Half-Life's Load Game page: one frame at the show, then none for 24 s;
 * upd13o boot 143, its New Game page). Without a topmost window in the
 * process the highest z already is HWND_TOP of the only band.
 *
 * Round 2 (review F4): one linear pass over the windows instead of
 * u32_restack, whose sort and owner passes grow with the cube of the
 * top-level windows (a process with a hidden topmost helper, a ComboLBox or
 * a menu popup, paid it at every creation). The sibling order already keeps
 * the invariant u32_restack establishes (topmost above non-topmost, owned
 * above owner), so the window only needs a z at the top of its band: above
 * every window when it is topmost, else just below the lowest topmost
 * window, the topmost band shifted up by one common amount when no serial
 * is free between the two bands. A window that already owns top-level
 * windows (SetParent of a former owner) keeps the full restack, which also
 * raises what it owns. Returns whether the window's band changed. */
static BOOL link_top(struct u32_window *w) {
  BOOL banded = 0, owns = 0;
  UINT low_top = ~0u, high_rest = 0, high_all = 0;
  for (UINT i = 0; i < U32_WINDOWS; i++) {
    const struct u32_window *q = &u32_windows[i];
    if (q == w || !q->handle || q->parent)
      continue;
    owns |= q->owner == w->handle;
    if (q->exstyle & WS_EX_TOPMOST) {
      banded = 1;
      if (q->z < low_top) low_top = q->z;
    } else if (q->z > high_rest)
      high_rest = q->z;
    if (q->z > high_all) high_all = q->z;
  }
  if (!banded)
    return 0;
  DWORD was = w->exstyle;
  if (owns) {
    u32_restack(w, HWND_TOP);
  } else {
    const struct u32_window *o = u32_window(w->owner);
    if (o && (o->exstyle & WS_EX_TOPMOST))
      w->exstyle |= WS_EX_TOPMOST;
    if (w->exstyle & WS_EX_TOPMOST) {
      if (w->z <= high_all) w->z = ++zserial;
    } else if (w->z <= high_rest || w->z >= low_top) {
      if (high_rest + 1u < low_top) {
        w->z = low_top - 1u;
      } else {
        UINT shift = high_rest + 2u - low_top;
        for (UINT i = 0; i < U32_WINDOWS; i++) {
          struct u32_window *q = &u32_windows[i];
          if (q == w || !q->handle || q->parent || !(q->exstyle & WS_EX_TOPMOST))
            continue;
          q->z += shift;
          if (q->z > zserial) zserial = q->z;
        }
        w->z = high_rest + 1u;
      }
    }
    u32_display_cache();
  }
  /* Trial evidence, at most 16 per process: a window that became topmost
   * because its owner is (it shows on the next boot that the case occurs). */
  static UINT records;
  if (!(was & WS_EX_TOPMOST) && (w->exstyle & WS_EX_TOPMOST) && records < 16) {
    extern int wsprintfA(char *, const char *, ...);
    char line[120];
    wsprintfA(line, "[user32] topmost-owned hwnd=%u owner=%u", U32_PTR(w->handle), U32_PTR(w->owner));
    u32_debug_line(line);
    records++;
  }
  return ((was ^ w->exstyle) & WS_EX_TOPMOST) != 0;
}
static BOOL atom_name(const char *name) { return (uintptr_t)name <= 65535; }
static void property_release(struct u32_prop *p);
static void minmax_offer(struct u32_window *w, MINMAXINFO *out);
static int equal(const char *a, const char *b) {
  while (*a && *b) {
    unsigned x = (uint8_t)*a++, y = (uint8_t)*b++;
    if (x >= 'A' && x <= 'Z')
      x += 32;
    if (y >= 'A' && y <= 'Z')
      y += 32;
    if (x != y)
      return 0;
  }
  return *a == *b;
}
struct u32_class *u32_class(const char *n, HINSTANCE instance) {
  for (UINT i = 0; i < U32_CLASSES; i++) {
    struct u32_class *c = &u32_classes[i];
    if (c->atom && (!instance || !c->c.hInstance || c->c.hInstance == instance) &&
        (atom_name(n) ? c->atom == (uintptr_t)n : equal(c->name, n)))
      return c;
  }
  return 0;
}
ATOM W32API RegisterClassExA(const WNDCLASSEXA *c) {
  U32_GUARD;
  if (!c || c->cbSize != sizeof(*c) || !c->lpfnWndProc || !c->lpszClassName ||
      atom_name(c->lpszClassName) || w32_strlen(c->lpszClassName) > 255 ||
      c->cbClsExtra < 0 || c->cbWndExtra < 0 || c->cbClsExtra > 4096 ||
      c->cbWndExtra > 4096)
    return u32_fail(87);
  if (u32_class(c->lpszClassName, c->hInstance))
    return u32_fail(1410);
  struct u32_class *slot = 0;
  for (UINT i = 0; i < U32_CLASSES; i++)
    if (!u32_classes[i].atom) {
      slot = &u32_classes[i];
      break;
    }
  if (!slot)
    return u32_fail(8);
  uint8_t *extra = c->cbClsExtra ? u32_alloc(c->cbClsExtra) : 0;
  if (c->cbClsExtra && !extra)
    return 0;
  struct w32r_reply r;
  if (!u32_directory(W32R_ATOM_ADD, 0, 1, 0, 0, c->lpszClassName, 0, 0, &r, 0,
                     0)) {
    u32_free(extra);
    return 0;
  }
  slot->atom = (ATOM)r.key;
  slot->c = *c;
  w32_copy(slot->name, c->lpszClassName, w32_strlen(c->lpszClassName) + 1);
  slot->c.lpszClassName = slot->name;
  slot->extra = extra;
  return slot->atom;
}
ATOM W32API RegisterClassA(const WNDCLASSA *c) {
  U32_GUARD;
  if (!c)
    return u32_fail(87);
  WNDCLASSEXA x = {sizeof(x),       c->style,         c->lpfnWndProc,
                   c->cbClsExtra,   c->cbWndExtra,    c->hInstance,
                   c->hIcon,        c->hCursor,       c->hbrBackground,
                   c->lpszMenuName, c->lpszClassName, 0};
  return RegisterClassExA(&x);
}
/* f5-20B: the predefined control classes register lazily on lookup too,
 * so superclassing (GetClassInfo("EDIT")) works before any CreateWindow. */
/* fx-bc-w32q: a common-control class used before COMCTL32 is loaded loads
 * it once and is looked up again (Wine 10.0 dlls/user32/class.c
 * is_comctl32_class and get_class_info; COMCTL32 registers its classes in
 * DllMain). Programs that create a list view or tree view without calling
 * InitCommonControls work as on Windows XP and Wine. */
extern HANDLE W32API GetModuleHandleA(const char *);
extern HANDLE W32API LoadLibraryA(const char *);
static BOOL comctl32_class(const char *n) {
  static const char *const names[] = {
      "ComboBoxEx32", "msctls_hotkey32", "msctls_progress32", "msctls_statusbar32",
      "msctls_trackbar32", "msctls_updown32", "NativeFontCtl", "ReBarWindow32",
      "SysAnimate32", "SysDateTimePick32", "SysHeader32", "SysIPAddress32", "SysLink",
      "SysListView32", "SysMonthCal32", "SysPager", "SysTabControl32", "SysTreeView32",
      "ToolbarWindow32", "tooltips_class32"};
  if (!n || atom_name(n))
    return 0;
  for (UINT i = 0; i < sizeof(names) / sizeof(names[0]); i++)
    if (equal(names[i], n))
      return 1;
  return 0;
}
static struct u32_class *known_class(const char *n, HINSTANCE i) {
  struct u32_class *c = u32_class(n, i);
  if (!c) {
    u32_controls_register();
    c = u32_class(n, i);
  }
  if (!c && comctl32_class(n) && !GetModuleHandleA("comctl32.dll") && LoadLibraryA("comctl32.dll"))
    c = u32_class(n, i);
  return c;
}
BOOL W32API GetClassInfoExA(HINSTANCE i, const char *n, WNDCLASSEXA *out) {
  U32_GUARD;
  struct u32_class *c = known_class(n, i);
  if (!c || !out || out->cbSize != sizeof(*out))
    return u32_fail(c ? 87 : 1411);
  *out = c->c;
  out->lpfnWndProc = (WNDPROC)u32_proc_handle(c->c.lpfnWndProc, c->unicode, 0);
  return 1;
}
BOOL W32API GetClassInfoA(HINSTANCE i, const char *n, WNDCLASSA *out) {
  U32_GUARD;
  struct u32_class *c = known_class(n, i);
  if (!c || !out)
    return u32_fail(c ? 87 : 1411);
  *out = (WNDCLASSA){c->c.style,
                     (WNDPROC)u32_proc_handle(c->c.lpfnWndProc, c->unicode, 0),
                     c->c.cbClsExtra,
                     c->c.cbWndExtra, c->c.hInstance,     c->c.hIcon,
                     c->c.hCursor,    c->c.hbrBackground, c->c.lpszMenuName,
                     c->name};
  return 1;
}
BOOL W32API UnregisterClassA(const char *n, HINSTANCE i) {
  U32_GUARD;
  struct u32_class *c = u32_class(n, i);
  if (!c)
    return u32_fail(1411);
  if (c->refs)
    return u32_fail(1412);
  struct w32r_reply r;
  if (!u32_directory(W32R_ATOM_DELETE, (HWND)(uintptr_t)c->atom, 1, 0, 0, "", 0,
                     0, &r, 0, 0))
    return 0;
  u32_free(c->extra);
  u32_free(c->wmenu);
  u32_free(c->amenu);
  w32_fill(c, 0, sizeof(*c));
  return 1;
}
static HWND create_window(DWORD ex, const char *klass, const char *title,
                          DWORD style, int x, int y, int width, int height,
                          HWND parent, HANDLE menu, HINSTANCE instance,
                          void *param);
/* fx-w32first: the directory changes of a creation (the WM_NCCREATE text,
 * the show) reach w32srv once, when the outermost creation returns
 * (u32_sync_window). */
HWND W32API CreateWindowExA(DWORD ex, const char *klass, const char *title,
                            DWORD style, int x, int y, int width, int height,
                            HWND parent, HANDLE menu, HINSTANCE instance,
                            void *param) {
  U32_GUARD;
  BOOL held = u32_sync_begin();
  HWND h = create_window(ex, klass, title, style, x, y, width, height, parent, menu, instance, param);
  u32_sync_end(held);
  return h;
}
static HWND create_window(DWORD ex, const char *klass, const char *title,
                          DWORD style, int x, int y, int width, int height,
                          HWND parent, HANDLE menu, HINSTANCE instance,
                          void *param) {
  /* f5-10C: predefined control atoms and the dialog class register lazily. */
  static const char *const predefined[] = {"BUTTON",  "EDIT",      "STATIC",
                                           "LISTBOX", "SCROLLBAR", "COMBOBOX"};
  if ((uintptr_t)klass >= 0x80 && (uintptr_t)klass <= 0x85)
    klass = predefined[(uintptr_t)klass - 0x80];
  if ((uintptr_t)klass == 32770)
    klass = "#32770";
  /* f5-20B: the desktop as parent or owner makes a top-level window. */
  if (parent == U32_DESKTOP) {
    parent = 0;
    style &= ~WS_CHILD;
  }
  /* fx-mdi: an MDI child (WS_EX_MDICHILD) takes its styles, identifier,
   * default rectangle and MDICREATESTRUCT from its MDI client (mdi.c). */
  struct u32_mdi_create mdi;
  if ((ex & WS_EX_MDICHILD) &&
      !u32_mdi_prepare(&mdi, parent, &style, &x, &y, &width, &height, &menu,
                       &param, klass, title, instance))
    return 0;
  struct u32_class *c = known_class(klass, instance);
  if (!c) {
    u32_fail(1407);
    return 0;
  }
  if ((style & WS_CHILD) && parent != HWND_MESSAGE && !u32_window(parent)) {
    u32_fail(1400);
    return 0;
  }
  if (title && w32_strlen(title) > 255) {
    u32_fail(87);
    return 0;
  }
  if (x == (int)0x80000000)
    x = 32;
  if (y == (int)0x80000000)
    y = 32;
  if (width == (int)0x80000000)
    width = 640;
  if (height == (int)0x80000000)
    height = 480;
  /* Windows clamps instead of failing: a negative width or height becomes 0
   * (Wine 10.0 win32u/window.c create_window and calc_winpos; Wine COMCTL32
   * builds the four fields of a zero-size IP address control with negative
   * widths). USER's bounded surfaces keep their 2048-pixel size and
   * +-8192 position limits as clamps rather than as failures. */
  width = width < 0 ? 0 : width > 2048 ? 2048 : width;
  height = height < 0 ? 0 : height > 2048 ? 2048 : height;
  x = x < -8192 ? -8192 : x > 8192 ? 8192 : x;
  y = y < -8192 ? -8192 : y > 8192 ? 8192 : y;
  /* fx-xprocwin round 4: a top-level window is framed as the desktop draws it
   * at the scheme's DPI: the desktop's record is read before the first frame
   * is computed (a program's first window, before any GetSystemMetrics), and
   * a frame that changed during the creation re-frames the window below. */
  int frame_border = 0, frame_band = 0, frame_dpi = 96;
  if (!(style & WS_CHILD)) {
    u32_settings();
    u32_caption_frame(&frame_border, &frame_band);
    frame_dpi = u32_caption_dpi(); /* fx-xprocwin round 5 */
  }
  struct u32_window *w = 0;
  for (UINT i = 0; i < U32_WINDOWS; i++)
    if (!u32_windows[i].handle) {
      w = &u32_windows[i];
      if (i + 1 > u32_window_end)
        u32_window_end = i + 1; /* fx-scperf round 2 */
      break;
    }
  if (!w) {
    u32_fail(8);
    return 0;
  }
  /* fx-w32first: the directory record is created complete, in one RPC
   * (Wine 10.0 dlls/win32u/window.c create_window_handle: the
   * create_window request carries parent, owner, style and class). The
   * parent and owner are those assigned below; the title is the empty text
   * USER holds until WM_NCCREATE stores it (store_window_text). */
  HWND record_parent = 0, record_owner = 0;
  if ((style & WS_CHILD) || parent == HWND_MESSAGE ||
      (u32_window(parent) && !u32_root(u32_window(parent))))
    record_parent = parent;
  else {
    struct u32_window *top = u32_window(parent) ? u32_root(u32_window(parent)) : 0;
    record_owner = top ? top->handle : parent;
  }
  /* fx-xprocwin: with the extended style, identifier, instance and the
   * requested rectangle (the client area and stacking follow with the
   * window's first directory update). */
  struct w32r_window record = {.pid = u32_pid(),
                               .tid = u32_tid(),
                               .parent = U32_PTR(record_parent),
                               .class_atom = c->atom,
                               .flags = style & ~WS_VISIBLE,
                               .owner = U32_PTR(record_owner),
                               .exstyle = ex & ~U32_EX_MODAL_PROMPT,
                               .id = style & WS_CHILD ? U32_PTR(menu) : 0,
                               .instance = U32_PTR(instance),
                               .state = c->unicode ? W32R_WINDOW_UNICODE : 0,
                               .window_left = x,
                               .window_top = y,
                               .window_right = x + width,
                               .window_bottom = y + height,
                               .client_left = x,
                               .client_top = y,
                               .client_right = x + width,
                               .client_bottom = y + height};
  struct w32r_reply r;
  if (!u32_directory(W32R_WINDOW_ALLOC, parent==U32_MESSAGE?U32_MESSAGE:0, record.tid, c->atom,
                     record.flags, "", &record, sizeof(record), &r, 0, 0))
    return 0;
  w32_fill(w, 0, sizeof(*w));
  record.hwnd = r.key;
  w->synced = 1;
  w->synced_record = record;
  w->surface.fd = -1;
  w->handle = (HWND)(uintptr_t)r.key;
  HWND hwnd = w->handle;
  w->tid = u32_tid();
  w->pid = u32_pid();
  /* fx-t31-ddraw review: a WS_VISIBLE window is created hidden and shown
   * after WM_CREATE (Wine 10.0 win32u/window.c create_window: the window
   * gets cs.style & ~WS_VISIBLE, then NtUserShowWindow): during
   * WM_NCCREATE/WM_CREATE GetWindowLong(GWL_STYLE) has no WS_VISIBLE and
   * the window is not painted (a WM_CREATE that moves it with repaint, or
   * centres it, gets no WM_PAINT before its members exist). The CREATE
   * packet tells the desktop a hidden window. CREATESTRUCT keeps the
   * requested style. */
  w->style = style & ~WS_VISIBLE;
  w->modal_prompt = !!(ex & U32_EX_MODAL_PROMPT);   /* review 4, finding 6: per-window, before the CREATE packet */
  ex &= ~U32_EX_MODAL_PROMPT;
  w->exstyle = ex;
  w->proc = c->c.lpfnWndProc;
  w->unicode = c->unicode;
  w->cls = c;
  /* fx-bc-w32q round 3: a window scroll bar's range starts at 0..100
   * (Microsoft Learn, GetScrollRange: "the default range for a standard
   * scroll bar is 0 through 100"; Wine 10.0 win32u/scroll.c
   * get_scroll_info_ptr defaults, and DefWindowProc WM_NCCREATE sets them
   * for WS_HSCROLL/WS_VSCROLL windows). */
  w->scroll[SB_HORZ].maximum = w->scroll[SB_VERT].maximum = 100;
  w->instance = instance;
  w->id = style & WS_CHILD ? U32_PTR(menu) : 0;
  if (!(style & WS_CHILD)) {
    w->menu = menu;
    if (!menu && c->c.lpszMenuName)
      w->menu = LoadMenuA(c->c.hInstance ? c->c.hInstance : instance,
                          c->c.lpszMenuName);
    if (w->menu && !IsMenu(w->menu))
      w->menu = 0;
  }
  w->redraw = 1;
  w->creating = 1;
  w->z = (style & WS_CHILD) ? --zbottom : ++zserial;
  w->rect = (RECT){x, y, x + width, y + height};
  if ((style & WS_CHILD) || parent == HWND_MESSAGE ||
      (u32_window(parent) && !u32_root(u32_window(parent))))
    w->parent = parent;
  else {
    /* fx-bc-w32q round 5: a child window cannot own a window; a pop-up or
     * overlapped window created with a child window as its parent is owned
     * by that child's top-level ancestor (Microsoft Learn, "Window
     * Features", owned windows: "Only an overlapped or pop-up window can be
     * an owner window; a child window cannot be an owner window"; Wine 10.0
     * win32u/window.c create_window: owner = NtUserGetAncestor(parent,
     * GA_ROOT)). comctl32 creates its tooltips with the control as the
     * parent: GetParent/GW_OWNER of the tooltip is the dialog or frame, the
     * control's destruction leaves the tooltip alive (DestroyWindow ends
     * only the windows a top-level window owns), and NM_TOOLTIPSCREATED
     * goes to the top-level window's parent (none). */
    struct u32_window *top = u32_window(parent) ? u32_root(u32_window(parent)) : 0;
    w->owner = top ? top->handle : parent;
  }
#ifndef W32_HOST_MODEL
  /* Creation diagnostics identify invisible COM/helper classes as well.
   * Short printable tokens cannot inject another serial record. */
  {
    extern int wsprintfA(char *,const char *,...);
    char token[65],line[240];UINT n=0;
    for(;n<64 && c->name[n];n++)token[n]=(unsigned char)c->name[n]>32 && (unsigned char)c->name[n]<127?c->name[n]:'_';
    token[n]=0;
    wsprintfA(line,"[user32] create pid=%u tid=%u hwnd=%u parent=%u class=%s shown=%u",w->pid,w->tid,U32_PTR(w->handle),U32_PTR(w->parent),token,!!(style&WS_VISIBLE));
    u32_debug_line(line);
  }
#endif
  c->refs++;
  if (c->c.cbWndExtra) {
    w->extra = u32_alloc(c->c.cbWndExtra);
    if (!w->extra)
      goto fail;
  }
  if (!u32_sync_window(w))
    goto fail;
  CREATESTRUCTA cs = {param, instance, menu,        parent, height, width,
                      y,     x,        (LONG)style, title,  klass,  ex};
  /* fx-hlrun: WH_CBT HCBT_CREATEWND, once the window exists and before any
   * message reaches it (WM_GETMINMAXINFO, WM_NCCREATE): MFC subclasses the
   * window here. A nonzero result frees the window without messages and
   * CreateWindowEx fails. The hook may move or resize the window through the
   * CREATESTRUCT, which the window then takes. */
  struct {
    CREATESTRUCTA *cs;
    HWND after;
  } cbt = {&cs, 0 /* HWND_TOP */};
  BOOL hooked = u32_hook_set(5);
  if (u32_hooks(5, 3 /* HCBT_CREATEWND */, (WPARAM)hwnd, (LPARAM)&cbt) || u32_window(hwnd) != w) {
    if (u32_window(hwnd) == w)
      goto fail;
    return 0;
  }
  if (cs.x != x || cs.y != y || cs.cx != width || cs.cy != height) {
    /* A hook's negative size becomes 0 as Windows does; a size above the
     * 2048-pixel surface bound still ends the creation after the hook saw
     * the window (WM_NCDESTROY only, the MFC case of fx-hlrun). */
    cs.cx = cs.cx < 0 ? 0 : cs.cx;
    cs.cy = cs.cy < 0 ? 0 : cs.cy;
    if (cs.cx > 2048 || cs.cy > 2048)
      goto fail_hooked;
    w->rect = (RECT){cs.x, cs.y, cs.x + cs.cx, cs.y + cs.cy};
    if (!u32_sync_window(w))
      goto fail_hooked;
  }
  /* fx-bc-w32q round 5: the styles Windows adds to the window (not to the
   * CREATESTRUCT): a top-level window always clips its siblings, an
   * overlapped one always has a caption, and an overlapped window with a
   * dialog or sizing frame has WS_EX_WINDOWEDGE (Wine 10.0
   * win32u/window.c create_window, "Correct the window styles"; Microsoft
   * Learn, Window Styles: WS_OVERLAPPED "has a title bar and a border").
   * Wine's comctl32 propsheet test reads WS_CLIPSIBLINGS back from the
   * sheet. */
  if ((w->style & (WS_CHILD | WS_POPUP)) != WS_CHILD) {
    w->style |= WS_CLIPSIBLINGS;
    if (!(w->style & WS_POPUP))
      w->style |= WS_CAPTION;
  }
  if ((w->style & (WS_DLGFRAME | WS_THICKFRAME)) && !(w->style & (WS_CHILD | WS_POPUP)))
    w->exstyle |= 0x00000100u; /* WS_EX_WINDOWEDGE */
  /* Wine create_window: clamp the requested size only after the application's
   * answer, including normal sizable children. CBT sees the original styles. */
  BOOL tracked = (style & WS_THICKFRAME) || !(style & (WS_CHILD | WS_POPUP));
  /* fx-hlmenu3: the band before this sync and the desktop's CREATE, so the
   * window server's record (another process's GetWindowLong, EnumWindows)
   * and the desktop both have the final WS_EX_TOPMOST of a window created
   * hidden (round 2, review F2). */
  if (!w->parent)
    link_top(w);
  if (!u32_sync_window(w))
    goto fail_hooked;
  w->client = u32_client_in_parent(w); /* fx-winpos: the client area as created */
  if (!w->parent && !u32_create_wire(w))
    goto fail_hooked;
  /* The desktop must accept CREATE before messages reach the procedure.
   * A size outside the surface limit then uses pre-construction cleanup. */
  if (tracked) {
    MINMAXINFO limits;
    u32_minmax(w, &limits, 0);
    if (u32_window(hwnd) != w)
      return 0;
    LONG cx = w->rect.right - w->rect.left, cy = w->rect.bottom - w->rect.top;
    LONG fx = cx > limits.ptMaxTrackSize.x ? limits.ptMaxTrackSize.x : cx;
    LONG fy = cy > limits.ptMaxTrackSize.y ? limits.ptMaxTrackSize.y : cy;
    fx = fx < limits.ptMinTrackSize.x ? limits.ptMinTrackSize.x : fx;
    fy = fy < limits.ptMinTrackSize.y ? limits.ptMinTrackSize.y : fy;
    if (fx != cx || fy != cy) {
      if (fx < 0 || fy < 0 || fx > 2048 || fy > 2048)
        goto fail_hooked;
      w->rect.right = w->rect.left + fx;
      w->rect.bottom = w->rect.top + fy;
      w->client = u32_client_in_parent(w);
      /* The desktop places the held size and its answer resizes the
       * surface (u32_configure), as for a SetWindowPos during WM_CREATE;
       * no message reaches the window. */
      BOOL creating = w->creating;
      w->creating = 0;
      BOOL ok = u32_sync_window(w);
      if (ok && !w->parent) {
        w->placing++;
        ok = u32_place(w);
        if ((w = u32_window(hwnd)))
          w->placing--;
      }
      if ((w = u32_window(hwnd)))
        w->creating = creating;
      if (!w)
        return 0;
      if (!ok)
        goto fail_hooked;
    }
  }
  /* fx-bc-w32q: the creation messages in Windows order (Wine 10.0
   * win32u/window.c create_window; dlls/user32/tests/msg.c and the comctl32
   * header/updown sequences): WM_GETMINMAXINFO for a sizable or overlapped
   * window, then WM_NCCREATE,
   * WM_NCCALCSIZE (wParam FALSE, the window rectangle in its parent's
   * client coordinates) and WM_CREATE. */
  /* Default NC creation stores the current CREATESTRUCT text. A procedure
   * handling it itself may explicitly set text; USER must not erase it. */
  if (!u32_invoke(hwnd, WM_NCCREATE, 0, (LPARAM)&cs) || !IsWindow(hwnd))
    goto fail_live;
  {
    RECT window = u32_window(hwnd)->rect, calc = window;
    u32_invoke(hwnd, WM_NCCALCSIZE, 0, (LPARAM)&calc);
    if (!IsWindow(hwnd))
      goto fail_live;
    u32_nc_result(u32_window(hwnd), &window, &calc);
    u32_window(hwnd)->client = u32_client_in_parent(u32_window(hwnd));
  }
  if (u32_invoke(hwnd, WM_CREATE, 0, (LPARAM)&cs) == -1 || !IsWindow(hwnd))
    goto fail_live;
  /* EVENT_OBJECT_CREATE right after WM_CREATE (Wine msg.c WmCreate*Seq). */
  u32_winevent(0x8000 /* EVENT_OBJECT_CREATE */, hwnd, 0);
  if (!IsWindow(hwnd))
    goto fail_live;
  w = u32_window(hwnd);
  w->creating = 0;
  if (!w->parent) {
    int now_border, now_band;
    u32_caption_frame(&now_border, &now_band);
    if (now_border != frame_border || now_band != frame_band) {
      u32_reframe(hwnd, (WPARAM)(frame_border | frame_band << 16), u32_caption_dpi() != frame_dpi);
      if (!(w = u32_window(hwnd)))
        return 0;
    }
  }
  /* fx-mdi: child and popup windows get WM_SIZE and WM_MOVE right after
   * WM_CREATE; an overlapped window gets them when it is first shown (Wine
   * 10.0 win32u/window.c create_window and WIN_NEED_SIZE; the Windows
   * sequences of Wine's MDI conformance tests, dlls/user32/tests/msg.c).
   * A child created minimized or maximized then takes that state, and its
   * parent is told with WM_PARENTNOTIFY. */
  w->need_size = 1;
  if (style & (WS_CHILD | WS_POPUP)) {
    u32_size_messages(w, 1);
    if (!(w = u32_window(hwnd)))
      return 0;
  }
  /* fx-winpos (Wine 10.0 win32u/window.c create_window): a child created
   * minimized or maximized takes that state through SetWindowPos after its
   * SIZE_RESTORED WM_SIZE: WH_CBT HCBT_MINMAX, WM_GETMINMAXINFO,
   * WM_WINDOWPOSCHANGING, WM_NCCALCSIZE, WM_WINDOWPOSCHANGED and the WM_SIZE
   * of the state, without activation. */
  if ((style & WS_CHILD) && (w->style & (WS_MINIMIZE | WS_MAXIMIZE))) {
    DWORD state = w->style & (WS_MINIMIZE | WS_MAXIMIZE);
    w->style &= ~(WS_MINIMIZE | WS_MAXIMIZE);
    RECT place;
    UINT swp = min_maximize(hwnd, state & WS_MINIMIZE ? 6 /* SW_MINIMIZE */ : 3, &place);
    if (!u32_window(hwnd))
      return 0;
    WINDOWPOS pos = {hwnd, HWND_TOP, place.left, place.top, place.right - place.left,
                     place.bottom - place.top, swp | SWP_FRAMECHANGED | SWP_NOACTIVATE};
    u32_set_window_pos(&pos, 0);
    if (!(w = u32_window(hwnd)))
      return 0;
  }
  if (style & WS_CHILD) {
    u32_parent_notify(w, WM_CREATE, (LPARAM)hwnd);
    if (!(w = u32_window(hwnd)))
      return 0;
  }
  if ((style & WS_VISIBLE) && (w = u32_window(hwnd)) && !(w->style & WS_VISIBLE)) {
    /* fx-winpos: the show at creation (Wine create_window, ShowWindow):
     * WM_SHOWWINDOW, WM_WINDOWPOSCHANGING and WM_WINDOWPOSCHANGED with
     * SWP_SHOWWINDOW (Wine's WmCreateVisibleChildSeq); the erase stays
     * deferred to the first WM_PAINT. fx-t31-ddraw review: the window was
     * hidden through its creation messages, so a top-level one is now
     * placed on the desktop and activated here, as ShowWindow(SW_SHOW)
     * does on Windows (a WM_CREATE that showed it itself skips this). */
    u32_invoke(hwnd, WM_SHOWWINDOW, 1, 0);
    if ((w = u32_window(hwnd)) && !(w->style & WS_VISIBLE)) {
      WINDOWPOS pos = {hwnd, HWND_TOP, 0, 0, 0, 0,
                       SWP_SHOWWINDOW | SWP_NOSIZE | SWP_NOMOVE | SWP_NOZORDER | SWP_DEFERERASE |
                           (w->parent ? SWP_NOACTIVATE : 0)};
      u32_set_window_pos(&pos, 0);
    }
    InvalidateRect(hwnd, 0, 1);
    if ((w = u32_window(hwnd)) && !w->parent && w->need_size)
      u32_size_messages(w, 0);
    if ((ex & WS_EX_MDICHILD) && IsWindow(hwnd))
      u32_mdi_created(hwnd, parent);
  }
  return IsWindow(hwnd) ? hwnd : 0;
fail_live:
  if (IsWindow(hwnd))
    DestroyWindow(hwnd);
  return 0;
fail_hooked:
  if (u32_window(hwnd) != w)
    return 0;
  /* fx-hlrun: a WH_CBT hook has seen the window (MFC subclassed it and
   * attached its CWnd): a failure from here on ends it with WM_NCDESTROY,
   * as Wine 10.0 win32u/window.c create_window does (failed:
   * destroy_window sends WM_NCDESTROY), before the handle is freed. Without
   * a hook no code knows the handle and the window goes without messages. */
  if (hooked) {
    u32_invoke(hwnd, WM_NCDESTROY, 0, 0);
    if (u32_window(hwnd) != w)
      return 0;
  }
fail:
  /* A live handle may already own properties, timers or children from CBT
   * or WM_GETMINMAXINFO. Use the teardown path to release all of them;
   * ordinary WM_DESTROY/WM_NCDESTROY construction callbacks do not run. */
  if (u32_window(hwnd) == w)
    u32_destroy(w, U32_TEARDOWN);
  return 0;
}
BOOL W32API IsWindow(HWND h) {
  U32_GUARD;
  if (u32_window(h) || h == U32_DESKTOP)
    return 1;
  struct w32r_window v;
  return h && u32_directory_window(h, &v, 0);
}
BOOL W32API IsChild(HWND p, HWND h) {
  U32_GUARD;
  for (UINT i = 0; h && i < 4096; i++) {
    struct u32_window *w = u32_window(h);
    if (w) {
      if (!w->parent)
        return 0;
      h = w->parent;
    } else {
      struct w32r_window value;
      if (!u32_directory_window(h, &value, 0) || !value.parent)
        return 0;
      h = (HWND)(uintptr_t)value.parent;
    }
    if (h == p)
      return 1;
  }
  return 0;
}
/* fx-wormsauto: another process's window answers from its window
 * directory record, whose flags are the style its USER last published
 * (u32_sync_window): Windows answers these for any window handle (Wine
 * 10.0 win32u/window.c is_window_visible/is_window_enabled read the
 * server's style). Before, every foreign window was invisible, disabled,
 * neither iconic nor zoomed. */
static BOOL foreign_style(HWND h, DWORD *style, HWND *parent) {
  struct w32r_window v;
  if (u32_window(h) || !h || !u32_directory_window(h, &v, 0))
    return 0;
  *style = v.flags;
  if (parent)
    *parent = (HWND)(uintptr_t)v.parent;
  return 1;
}
BOOL W32API IsWindowVisible(HWND h) {
  U32_GUARD;
  if (h == U32_DESKTOP)
    return 1;
  struct u32_window *w = u32_window(h);
  for (UINT i = 0; i < U32_WINDOWS; i++) {
    if (!w) {
      DWORD style;
      HWND parent;
      if (!foreign_style(h, &style, &parent) || !(style & WS_VISIBLE))
        return 0;
      if (!parent || parent == U32_DESKTOP)
        return 1;
      h = parent;
      w = u32_window(h);
      continue;
    }
    if (!(w->style & WS_VISIBLE))
      return 0;
    if (!w->parent)
      return 1;
    h = w->parent;
    w = u32_window(h);
  }
  return 0;
}
BOOL W32API IsWindowEnabled(HWND h) {
  U32_GUARD;
  struct u32_window *w = u32_window(h);
  DWORD style;
  if (!w)
    return foreign_style(h, &style, 0) && !(style & WS_DISABLED);
  return !(w->style & WS_DISABLED);
}
BOOL W32API IsIconic(HWND h) {
  U32_GUARD;
  struct u32_window *w = u32_window(h);
  DWORD style;
  if (!w)
    return foreign_style(h, &style, 0) && (style & WS_MINIMIZE);
  return !!(w->style & WS_MINIMIZE);
}
BOOL W32API IsZoomed(HWND h) {
  U32_GUARD;
  struct u32_window *w = u32_window(h);
  DWORD style;
  if (!w)
    return foreign_style(h, &style, 0) && (style & WS_MAXIMIZE);
  return !!(w->style & WS_MAXIMIZE);
}
BOOL W32API EnableWindow(HWND h, BOOL enabled) {
  U32_GUARD;
  struct u32_window *w = u32_window(h);
  if (!w) {
    /* fx-xprocwin: another process's window (Wine 10.0 NtUserEnableWindow
     * sends WM_WINE_ENABLEWINDOW to its thread). */
    struct w32r_window v;
    uintptr_t was = 0;
    if (u32_is_broadcast(h))
      return u32_fail(87);
    if (!u32_foreign(h, &v) ||
        !SendMessageTimeoutA(h, U32_ENABLE, !!enabled, 0, 0, W32_INFINITE, &was))
      return 0;
    return was != 0;
  }
  BOOL disabled = !!(w->style & WS_DISABLED);
  /* fx-inst-engines round 3: as Wine 10.0 win32u/window.c enable_window: a window being disabled gets
   * WM_CANCELMODE first (Microsoft Learn, EnableWindow: "If the window is being disabled, the system sends a
   * WM_CANCELMODE message") and loses the keyboard focus ("A disabled window can't have the focus":
   * NtUserSetFocus(0)). Gentee's uninstaller disables its focused "Delete All" button once nothing is left
   * to delete; the focus stayed on it and Enter never reached the default "Close" button. */
  if (!enabled && !disabled) {
    u32_invoke(h, 0x001F /* WM_CANCELMODE */, 0, 0);
    if (!(w = u32_window(h)))
      return 0;
    disabled = !!(w->style & WS_DISABLED);
  }
  if (disabled == !!enabled) {
    if (enabled)
      w->style &= ~WS_DISABLED;
    else {
      w->style |= WS_DISABLED;
      if (h == GetFocus())
        SetFocus(0);
      if (!(w = u32_window(h)))
        return 0;
    }
    u32_geometry_touch(); /* fx-xprocwin: another process reads WS_DISABLED from the window server */
    u32_invoke(h, WM_ENABLE, !!enabled, 0);
  }
  return disabled;
}
BOOL W32API DestroyWindow(HWND h) {
  U32_GUARD;
  struct u32_window *w = u32_window(h);
  /* fx-xprocwin: another process's window is not destroyed (Microsoft
   * Learn, DestroyWindow: "A thread cannot use DestroyWindow to destroy a
   * window created by a different thread"; Wine 10.0 NtUserDestroyWindow:
   * ERROR_ACCESS_DENIED). */
  if (!w)
    return u32_fail(h && IsWindow(h) ? 5 : 1400);
  if (w->tid != u32_tid())
    return u32_fail(5);
  /* fx-hlrun: WH_CBT HCBT_DESTROYWND; a nonzero result keeps the window. */
  if (!w->destroying && u32_hooks(5, 4 /* HCBT_DESTROYWND */, (WPARAM)h, 0))
    return 0;
  if (!u32_window(h))
    return 1;
  /* fx-mdi: the child window DestroyWindow names tells its parent
   * (WM_PARENTNOTIFY) and is hidden before its WM_DESTROY; its own children
   * go with it silently (Wine 10.0 win32u/window.c NtUserDestroyWindow; the
   * Windows sequence WmDestroyMDIchildVisibleSeq of Wine's conformance
   * tests, dlls/user32/tests/msg.c). The MDI client learns of a destroyed
   * child this way. */
  if (!w->destroying && (w->style & WS_CHILD)) {
    w->destroying = 1;
    u32_parent_notify(w, WM_DESTROY, (LPARAM)h);
    if ((w = u32_window(h)) && (w->style & WS_VISIBLE))
      ShowWindow(h, 0);
    if (!(w = u32_window(h)))
      return 1;
    w->destroying = 0;
  }
  return u32_destroy(w, U32_NORMAL);
}
/* Owned windows (PHASE 0, before WM_DESTROY), child windows (PHASE 1,
 * after it) or owned windows again (PHASE 2, after every callback) of W.
 * Only phase 0 can still fail and keep W; phases 1 and 2 repeat until none
 * is left, since a callback may create another one (q3exec4 review: a
 * popup a child creates in its WM_DESTROY, owned by W, must not outlive
 * W, whose desktop window takes it along). */
static BOOL u32_destroy_dependents(struct u32_window *w, UINT mode, UINT phase) {
  HWND h = w->handle;
  for (UINT round = 0; round < U32_WINDOWS && w->handle == h; round++) {
    BOOL found = 0;
    for (UINT i = 0; i < U32_WINDOWS; i++) {
      struct u32_window *q = &u32_windows[i];
      if (!q->handle || q->destroying ||
          (phase == 1 ? q->parent != h : q->parent || q->owner != h))
        continue;
      HWND dependent = q->handle;
      BOOL remote = 0;
      found = 1;
      if (mode == U32_TEARDOWN || (mode == U32_VICTIM && q->tid == w->tid))
        u32_destroy(q, mode);
      else if (q->tid == u32_tid())
        u32_destroy(q, U32_NORMAL);
      else {
        remote = 1;
        q->destroy_request = 1;
        BOOL sent = SendMessageA(q->handle, U32_DESTROY, 0, 0) != 0;
        if (q->handle == dependent && !sent && mode == U32_NORMAL && phase == 0) {
          q->destroy_request = 0;
          w->destroying = 0;
          return 0;
        }
      }
      /* An unreachable owner thread, or (once W's own WM_DESTROY has run) a
       * failed destruction: release, never leak. */
      if (q->handle == dependent && !q->destroying && (remote || phase))
        u32_destroy(q, U32_TEARDOWN);
    }
    if (!found || phase == 0)
      break;
  }
  return 1;
}
/* MODE: U32_TEARDOWN releases without any callback or send (process exit);
 * U32_NORMAL is DestroyWindow on the owning thread; U32_VICTIM releases a
 * terminated thread's window without running its procedures, while live
 * dependents still receive WM_DESTROY on their own threads. */
BOOL u32_destroy(struct u32_window *w, UINT mode) {
  HWND h = w->handle;
  BOOL callbacks = mode == U32_NORMAL;
  if (w->destroying)
    return 1;
  w->destroying = 1;
  u32_ui_log(w, CIUKI_W32_UI_DESTROY, 0, 0, w->cls->name);
  u32_dialog_log(w, 0, 0);
  /* q3exec4: Windows order (WM_DESTROY on Microsoft Learn: "sent first to
   * the window being destroyed and then to the child windows (if any) as
   * they are destroyed. During the processing of the message, it can be
   * assumed that all child windows still exist"). Owned windows go first,
   * then the window's WM_DESTROY while its children exist (Installer VISE
   * reads the destination folder from its edit control there), then the
   * children, each with its own WM_DESTROY and WM_NCDESTROY, and last the
   * window's WM_NCDESTROY. A dependent owned by another thread of this
   * process is destroyed on that thread through a private sent request
   * (DestroyWindow is thread-bound). */
  if (!u32_destroy_dependents(w, mode, 0))
    return 0;
  if (callbacks && u32_capture == h)
    ReleaseCapture();
  else if (u32_capture == h) u32_capture = 0;
  if (callbacks && GetFocus() == h)
    SetFocus(0);
  if (callbacks && GetActiveWindow() == h)
    SetActiveWindow(0);
  u32_input_window_destroyed(h);
  if (u32_foreground == h) {
    u32_foreground = 0;
    u32_app_inactive(h);   /* fx-deskfocus round 3 */
    u32_display_foreground(); /* fx-ddrawtop round 2 */
  }
  u32_input_focus();
  u32_clip_render_all(h,callbacks);
  u32_winevent(0x8001 /* EVENT_OBJECT_DESTROY */, h, 0);
  if (callbacks) u32_invoke(h, WM_DESTROY, 0, 0);
  /* Children last: after WM_DESTROY nothing can cancel the destruction, so
   * an unreachable child thread's window is released (never leaked). */
  u32_destroy_dependents(w, mode, 1);
  for (UINT i = 0; i < U32_TIMERS; i++)
    if (u32_timers[i].tid && u32_timers[i].hwnd == h)
      w32_fill(&u32_timers[i], 0, sizeof(u32_timers[i]));
  if (callbacks) u32_invoke(h, WM_NCDESTROY, 0, 0);
  u32_destroy_dependents(w, mode, 2);
  u32_rich_cleanup(h, !callbacks);
  u32_property_sheet_cleanup(h, !callbacks);
  u32_hotkeys_cleanup(h, 0); /* fx-gap61 w32r4: a window's hot keys go with it (Wine server destroy_window) */
  u32_classic_destroy(h); /* USER-owned control/dialog/menu/caret records, also at thread exit */
  u32_window_region_free(w);
  /* No presenter may retire drawing storage between individual DC closes.
   * Delete every DC before releasing the window's private/native backing. */
  u32_flush_hold++;
  u32_destroy_paint(w);
  u32_flush_hold--;
  w32_user_display_release((uintptr_t)h);
  while (w->props) {
    struct u32_prop *p = w->props;
    w->props = p->next;
    property_release(p);
  }
  /* At process detach the desktop connection is closed next, which drops
   * every window of the connection in one step. Pending frame updates of a
   * closing window are discarded (u32_flush skips destroying windows). */
  w->damage.n = 0;
  w->scroll_pending = 0;
  w->ping = 0;
  if (w->wire && !u32_exiting) {
    w->closing = 1;
    u32_wire(w, DESK_CLOSE, 0, 0, -1);
  }
  u32_backend.drop_surface(&w->surface);
  struct w32r_reply r;
  u32_sync_forget(w); /* fx-w32first: a freed record needs no deferred update */
  BOOL ok = u32_directory(W32R_WINDOW_FREE, h, 0, 0, 0, "", 0, 0, &r, 0, 0);
  u32_handle_retired(h); /* fx-wormsplay */
  w->cls->refs--;
  u32_free(w->extra);
  w32_fill(w, 0, sizeof(*w));
  u32_display_cache();
  u32_mark();
  return ok;
}
void u32_frame(DWORD style, DWORD ex, int *bx, int *by) {
  if (!(style & WS_CHILD)) {
    /* fx-bc-w32q round 5: the desktop's frame follows u32_style: a tool
     * window pop-up without a caption is frameless. */
    int popup = u32_popup_border(style, ex); /* round 6: its captionless frame */
    if (popup >= 0) {
      *bx = *by = popup;
      return;
    }
    /* fx-xprocwin round 4 (lead decision 1): the desktop's frame at the
     * scheme's DPI (system.c u32_caption_frame), 3 and 24 at 96 DPI with the
     * skin; Win32 window rectangles are the desktop's pixels at every DPI. */
    u32_caption_frame(bx, by);
    return;
  }
  int border = style & (WS_BORDER | WS_DLGFRAME | WS_THICKFRAME) ? 1 : 0;
  /* fx-mdi: a sizing border is the frame width of top-level windows (an MDI
   * child is sized from it, as on Windows). */
  if (style & WS_THICKFRAME)
    border = U32_CHILD_FRAME;
  if (ex & WS_EX_CLIENTEDGE)
    border += 2;
  else if (ex & WS_EX_STATICEDGE)
    border++;
  *bx = border;
  *by = border + ((style & WS_CAPTION) == WS_CAPTION ? U32_CHILD_CAPTION : 0);
}
/* fx-xprocwin round 4: U32_REFRAME, the caption frame changed (a new scheme,
 * DPI or High Contrast). The desktop keeps the window's frame and fits its
 * content into it again; the window keeps its rectangle and the frame change
 * recomputes its client area (WM_NCCALCSIZE, WM_WINDOWPOSCHANGED and WM_SIZE
 * when it changed), resizing the surface, as a SetWindowPos with
 * SWP_FRAMECHANGED does (ReactOS sysparams.c SpiNotifyNCMetricsChanged).
 * fx-xprocwin round 5 (lead decision 2): keep_client, the text size (dpi)
 * changed: the desktop keeps the window's content and grows or shrinks the
 * frame around it, its top left corner fixed (client.c desk_frames_follow),
 * so the window keeps its client area: the new rectangle is the old client
 * size (the old rectangle less old_frame, border | band << 16) inside the new
 * frame, placed as the desktop already placed it (U32_POS_DESKTOP: no PLACE
 * unless the program changes the size in WM_WINDOWPOSCHANGING). A maximized
 * window keeps filling the work area (its rectangle). */
LRESULT u32_reframe(HWND h, WPARAM old_frame, LPARAM keep_client) {
  struct u32_window *w = u32_window(h);
  if (!w || w->parent || w->creating || w->destroying || (w->style & WS_MINIMIZE) ||
      u32_popup_border(w->style, w->exstyle) >= 0)
    return 0;
  if (keep_client && !(w->style & WS_MAXIMIZE)) {
    int old_border = (int)(old_frame & 0xffffu), old_band = (int)(old_frame >> 16 & 0xffffu), border, band;
    u32_caption_frame(&border, &band);
    int cx = w->rect.right - w->rect.left - 2 * old_border, cy = w->rect.bottom - w->rect.top - old_band - old_border;
    if (cx >= 0 && cy >= 0) {
      WINDOWPOS pos = {h, 0, w->rect.left, w->rect.top, cx + 2 * border, cy + band + border,
                       SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE};
      return u32_set_window_pos(&pos, U32_POS_DESKTOP);
    }
  }
  return SetWindowPos(h, 0, 0, 0, 0, 0,
                      SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
}
/* The client area's insets from the window rectangle: the style's frame,
 * menu and scroll bars, or what a child's WM_NCCALCSIZE answered. */
void u32_client_insets(struct u32_window *w, RECT *inset) {
  if (w->nc_custom && w->parent) {
    *inset = w->nc_inset;
    return;
  }
  int bx, by, top, right, bottom;
  u32_frame(w->style, w->exstyle, &bx, &by);
  u32_nonclient(w, &top, &right, &bottom);
  *inset = (RECT){bx, by + top, bx + right, bx + bottom};
}
/* fx-bc-w32q round 3: a child window's WM_NCCALCSIZE answer decides its
 * client area, as on Windows (Microsoft "WM_NCCALCSIZE"; Wine 10.0
 * win32u/window.c calc_ncsize/set_window_pos keep the returned client
 * rectangle). WINDOW and CLIENT are in the parent's client coordinates. The
 * answer is kept until the next WM_NCCALCSIZE (a SetWindowPos that sizes
 * the window or has SWP_FRAMECHANGED): a style change alone does not move
 * the client area (Microsoft Learn, SetWindowLong: frame changes need
 * SetWindowPos with SWP_FRAMECHANGED; Wine comctl32 updown drops WS_BORDER
 * in WM_CREATE and keeps the bordered client rectangle). Top-level frames
 * belong to the desktop and keep the style's geometry. */
void u32_nc_result(struct u32_window *w, const RECT *window, const RECT *client) {
  if (!w || !w->parent)
    return;
  LONG width = window->right - window->left, height = window->bottom - window->top;
  RECT got = {client->left - window->left, client->top - window->top,
              window->right - client->right, window->bottom - client->bottom};
  /* insets wider than the window leave an empty client */
  if (got.left < 0) got.left = 0;
  if (got.top < 0) got.top = 0;
  if (got.right < 0) got.right = 0;
  if (got.bottom < 0) got.bottom = 0;
  if (got.left + got.right > width) got.right = width > got.left ? width - got.left : 0;
  if (got.top + got.bottom > height) got.bottom = height > got.top ? height - got.top : 0;
  w->nc_custom = 1;
  w->nc_inset = got;
}
BOOL W32API GetClientRect(HWND h, RECT *r) {
  U32_GUARD;
  if (h == U32_DESKTOP && r)
    return SetRect(r, 0, 0, GetSystemMetrics(0), GetSystemMetrics(1));
  struct u32_window *w = u32_window(h);
  struct w32r_window v;
  if (!r)
    return u32_fail(1400);
  /* fx-xprocwin: another process's window, from the window server (Wine
   * 10.0 get_client_rect: get_window_rects of WND_OTHER_PROCESS). */
  if (!w)
    return u32_foreign(h, &v) && SetRect(r, 0, 0, v.client_right - v.client_left, v.client_bottom - v.client_top);
  RECT inset;
  u32_client_insets(w, &inset);
  int width = w->rect.right - w->rect.left - inset.left - inset.right,
      height = w->rect.bottom - w->rect.top - inset.top - inset.bottom;
  return SetRect(r, 0, 0, width > 0 ? width : 0, height > 0 ? height : 0);
}
POINT u32_origin(struct u32_window *w) {
  POINT p = {0, 0};
  for (UINT i = 0; w && i < U32_WINDOWS; i++) {
    RECT inset;
    u32_client_insets(w, &inset);
    p.x += w->rect.left + inset.left;
    p.y += w->rect.top + inset.top;
    w = u32_window(w->parent);
  }
  return p;
}
BOOL W32API GetWindowRect(HWND h, RECT *r) {
  U32_GUARD;
  if (h == U32_DESKTOP && r)
    return SetRect(r, 0, 0, GetSystemMetrics(0), GetSystemMetrics(1));
  struct u32_window *w = u32_window(h);
  if (!r)
    return u32_fail(1400);
  if (!w) /* fx-xprocwin: another process's window, screen coordinates */
    return u32_foreign_rects(h, r, 0, 0);
  *r = w->rect;
  if (w->parent) {
    POINT p = u32_origin(u32_window(w->parent));
    OffsetRect(r, p.x, p.y);
  }
  return 1;
}
/* fx-is5boot (InstallShield 5 engine import). rcNormalPosition is the
 * current rectangle, or while the window is minimized or maximized the
 * rectangle it had before (fx-winpos: kept for top-level windows too):
 * parent client coordinates for a child, work-area coordinates for a
 * top-level window. Minimized/maximized positions were never set: (-1, -1).
 * showCmd follows WS_MINIMIZE/WS_MAXIMIZE. */
struct u32_placement {
  UINT length, flags, show;
  POINT minimum, maximum;
  RECT normal;
};
BOOL W32API GetWindowPlacement(HWND h, struct u32_placement *p) {
  U32_GUARD;
  struct u32_window *w = u32_window(h);
  if (!w) {
    /* fx-xprocwin: another process's window: its state and rectangle from
     * the window server (the restored rectangle of a minimized or
     * maximized window is its own process's: the current one is given). */
    struct w32r_window v;
    if (!u32_foreign(h, &v))
      return 0;
    if (!p)
      return u32_fail(998);
    *p = (struct u32_placement){sizeof(*p), 0, v.flags & WS_MINIMIZE ? 2u : v.flags & WS_MAXIMIZE ? 3u : 1u,
                                {-1, -1}, {-1, -1},
                                {v.window_left, v.window_top, v.window_right, v.window_bottom}};
    RECT area;
    if (!v.parent && SystemParametersInfoA(48, 0, &area, 0))
      OffsetRect(&p->normal, -area.left, -area.top);
    return 1;
  }
  if (!p)
    return u32_fail(998);
  p->length = sizeof(*p);
  p->flags = 0;
  p->show = w->style & WS_MINIMIZE ? 2 : w->style & WS_MAXIMIZE ? 3 : 1;
  p->minimum.x = p->minimum.y = p->maximum.x = p->maximum.y = -1;
  p->normal = w->rect;
  /* fx-mdi: a minimized or maximized child keeps its restored rectangle;
   * WPF_RESTORETOMAXIMIZED (2) when it restores to maximized. */
  if ((w->style & (WS_MINIMIZE | WS_MAXIMIZE)) && !IsRectEmpty(&w->normal))
    p->normal = w->normal; /* fx-winpos: top-level windows keep it too */
  if (w->parent && (w->style & (WS_MINIMIZE | WS_MAXIMIZE))) {
    if (w->style & WS_MINIMIZE) {
      p->minimum.x = w->rect.left;
      p->minimum.y = w->rect.top;
      if (w->restore_max)
        p->flags = 2;
    }
  }
  RECT area;
  if (!w->parent && SystemParametersInfoA(48, 0, &area, 0))
    OffsetRect(&p->normal, -area.left, -area.top);
  return 1;
}
/* fx-hlrun (Sierra's MFC utilities import it): the inverse of
 * GetWindowPlacement. rcNormalPosition (work-area coordinates for a
 * top-level window, parent client coordinates for a child) becomes the
 * window's rectangle, then showCmd is applied as by ShowWindow. USER keeps
 * no separate minimized/maximized positions (the desktop places icons and
 * zoomed windows), so ptMinPosition/ptMaxPosition are accepted and unused;
 * Windows 98 does not check the length field (Wine 10.0 dlls/win32u
 * window.c NtUserSetWindowPlacement validates only the pointer). */
BOOL W32API SetWindowPlacement(HWND h, const struct u32_placement *p) {
  U32_GUARD;
  struct u32_window *w = u32_window(h);
  if (!w)
    return u32_fail(1400);
  if (!p)
    return u32_fail(998);
  RECT r = p->normal;
  RECT area;
  if (!w->parent && SystemParametersInfoA(48, 0, &area, 0))
    OffsetRect(&r, area.left, area.top);
  if (r.right < r.left || r.bottom < r.top)
    return u32_fail(87);
  BOOL zoomed = !!(w->style & (WS_MINIMIZE | WS_MAXIMIZE));
  if (zoomed)
    ShowWindow(h, 9 /* SW_RESTORE */);
  if (!u32_window(h) || !MoveWindow(h, r.left, r.top, r.right - r.left, r.bottom - r.top, 1))
    return 0;
  ShowWindow(h, (int)p->show);
  return 1;
}
/* fx-hlrun: OpenIcon restores a minimized window ("Restores a minimized
 * (iconic) window to its previous size and position; it then activates the
 * window"); FALSE when the window is not minimized, as in Wine 10.0
 * dlls/user32/win.c OpenIcon. */
BOOL W32API OpenIcon(HWND h) {
  U32_GUARD;
  if (!u32_window(h))
    return u32_fail(1400);
  if (!IsIconic(h))
    return 0;
  ShowWindow(h, 1 /* SW_SHOWNORMAL */);
  return 1;
}
BOOL W32API ClientToScreen(HWND h, POINT *p) {
  U32_GUARD;
  if (h == U32_DESKTOP && p)
    return 1;
  struct u32_window *w = u32_window(h);
  POINT o;
  struct w32r_window v;
  if (!p)
    return u32_fail(1400);
  if (!w) { /* fx-xprocwin: another process's window */
    if (!u32_foreign(h, &v) || !u32_foreign_origin(h, &o))
      return 0;
    p->x += o.x;
    p->y += o.y;
    return 1;
  }
  o = u32_origin(w);
  p->x += o.x;
  p->y += o.y;
  return 1;
}
BOOL W32API ScreenToClient(HWND h, POINT *p) {
  U32_GUARD;
  if (h == U32_DESKTOP && p)
    return 1;
  struct u32_window *w = u32_window(h);
  POINT o;
  struct w32r_window v;
  if (!p)
    return u32_fail(1400);
  if (!w) { /* fx-xprocwin: another process's window */
    if (!u32_foreign(h, &v) || !u32_foreign_origin(h, &o))
      return 0;
    p->x -= o.x;
    p->y -= o.y;
    return 1;
  }
  o = u32_origin(w);
  p->x -= o.x;
  p->y -= o.y;
  return 1;
}
int W32API MapWindowPoints(HWND from, HWND to, POINT *p, UINT n) {
  U32_GUARD;
  POINT a = {0}, b = {0};
  if ((from && !ClientToScreen(from, &a)) || (to && !ClientToScreen(to, &b)) ||
      (!p && n))
    return 0;
  int x = a.x - b.x, y = a.y - b.y;
  for (UINT i = 0; i < n; i++)
    p[i].x += x, p[i].y += y;
  return (uint16_t)x | ((uint32_t)(uint16_t)y << 16);
}
BOOL W32API AdjustWindowRectEx(RECT *r, DWORD style, BOOL menu, DWORD ex) {
  U32_GUARD;
  if (!r)
    return u32_fail(87);
  if (!(style & WS_CHILD))
    u32_settings(); /* fx-xprocwin round 4: the desktop's frame at the scheme's DPI */
  int bx, by;
  u32_frame(style, ex, &bx, &by);
  r->left -= bx;
  r->right += bx;
  /* fx-syscolor round 3: a single-line menu bar is SM_CYMENU (Wine 10.0
   * win32u/defwnd.c adjust_window_rect: ncm.iMenuHeight + 1); a wrapped bar
   * gets no extra space (Microsoft Learn AdjustWindowRectEx). */
  r->top -= by + (menu ? GetSystemMetrics(15) : 0);
  r->bottom += bx;
  return 1;
}
BOOL W32API AdjustWindowRect(RECT *r, DWORD style, BOOL menu) {
  U32_GUARD;
  return AdjustWindowRectEx(r, style, menu, 0);
}
/* fx-mdi: how many siblings are stacked above W. */
static UINT sibling_rank(struct u32_window *w) {
  UINT n = 0;
  for (UINT i = 0; i < U32_WINDOWS; i++) {
    struct u32_window *q = &u32_windows[i];
    if (q->handle && q != w && q->parent == w->parent &&
        (!!(q->exstyle & WS_EX_TOPMOST) > !!(w->exstyle & WS_EX_TOPMOST) ||
         (!(q->exstyle & WS_EX_TOPMOST) == !(w->exstyle & WS_EX_TOPMOST) && q->z > w->z)))
      n++;
  }
  return n;
}
/* fx-winpos: the client rectangle of W in its parent's client coordinates
 * (screen coordinates for a top-level window): what WM_MOVE and WM_SIZE
 * report and what SWP_NOCLIENTSIZE/SWP_NOCLIENTMOVE compare. */
RECT u32_client_in_parent(struct u32_window *w) {
  RECT c = {0, 0, 0, 0};
  GetClientRect(w->handle, &c);
  POINT o = u32_origin(w);
  struct u32_window *parent = u32_window(w->parent);
  if (parent) {
    POINT po = u32_origin(parent);
    o.x -= po.x;
    o.y -= po.y;
  }
  OffsetRect(&c, o.x, o.y);
  return c;
}
/* fx-winpos: WM_GETMINMAXINFO (Microsoft Learn, WM_GETMINMAXINFO and
 * MINMAXINFO; Wine 10.0 dlls/win32u/window.c get_min_max_info). The
 * window procedure gets the defaults and may change them: a child is
 * maximized over its parent's client area with its frame outside, a
 * top-level window over the work area, where the desktop zooms it (its
 * frame stays on the screen); the smallest tracking size is SM_CXMINTRACK x
 * SM_CYMINTRACK with a border or caption, twice the frame otherwise; the
 * largest SM_CXMAXTRACK x SM_CYMAXTRACK. The largest tracking size is never
 * below the smallest. DEFAULTS (optional) receives the values the window
 * was offered. The answer is kept for the placement of the SetWindowPos in
 * progress (u32_limits). */
void u32_minmax(struct u32_window *w, MINMAXINFO *out, MINMAXINFO *defaults) {
  HWND h = w->handle;
  MINMAXINFO mmi;
  minmax_offer(w, &mmi);
  if (defaults)
    *defaults = mmi;
  MINMAXINFO offered = mmi;
  u32_invoke(h, WM_GETMINMAXINFO, 0, (LPARAM)&mmi);
  if (mmi.ptMaxTrackSize.x < mmi.ptMinTrackSize.x)
    mmi.ptMaxTrackSize.x = mmi.ptMinTrackSize.x;
  if (mmi.ptMaxTrackSize.y < mmi.ptMinTrackSize.y)
    mmi.ptMaxTrackSize.y = mmi.ptMinTrackSize.y;
  *out = mmi;
  if ((w = u32_window(h))) {
    w->mmi_known = 1;
    w->mmi_last = mmi;
    w->mmi_last_default = offered;
  }
  if (w && w->rounds) {
    w->mmi = mmi;
    w->mmi_default = offered;
    w->mmi_round = 1;
  }
}
/* The values WM_GETMINMAXINFO offers the window. */
static void minmax_offer(struct u32_window *w, MINMAXINFO *out) {
  HWND h = w->handle;
  MINMAXINFO mmi;
  w32_fill(&mmi, 0, sizeof(mmi));
  RECT r;
  GetWindowRect(h, &r);
  mmi.ptReserved = (POINT){r.left, r.top};
  int bx, by;
  u32_frame(w->style, w->exstyle, &bx, &by);
  RECT area = {0, 0, GetSystemMetrics(0), GetSystemMetrics(1)};
  if (w->parent) {
    GetClientRect(w->parent, &area);
    AdjustWindowRectEx(&area, w->style, 0, w->exstyle);
  } else
    SystemParametersInfoA(48 /* SPI_GETWORKAREA */, 0, &area, 0);
  mmi.ptMaxSize = (POINT){area.right - area.left, area.bottom - area.top};
  mmi.ptMaxPosition = (POINT){area.left, area.top};
  if (w->style & (WS_DLGFRAME | WS_BORDER))
    mmi.ptMinTrackSize = (POINT){GetSystemMetrics(34), GetSystemMetrics(35)};
  else
    mmi.ptMinTrackSize = (POINT){2 * bx, 2 * by};
  mmi.ptMaxTrackSize = (POINT){GetSystemMetrics(59), GetSystemMetrics(60)};
  *out = mmi;
}
/* fx-winpos: the window-position core of SetWindowPos, ShowWindow, the
 * desktop's moves and zooms and every USER-internal placement (Microsoft
 * Learn, SetWindowPos, WINDOWPOS, WM_WINDOWPOSCHANGING, WM_WINDOWPOSCHANGED,
 * WM_NCCALCSIZE; Wine 10.0 dlls/win32u/window.c set_window_pos, calc_winpos,
 * fixup_swp_flags, calc_ncsize). In order: WM_WINDOWPOSCHANGING, where the
 * window may change the position, size, order and flags (DefWindowProc
 * holds a sizable window to its WM_GETMINMAXINFO track sizes); the flags
 * that change nothing are added; WM_NCCALCSIZE when the size or the frame
 * changes (USER keeps its own frame geometry: the answer is not used); the
 * new rectangle, visibility and stacking, told to the desktop for a
 * top-level window (its DESK_CONFIGURE answer, handled inline, is part of
 * this call); the repaint, unless SWP_NOREDRAW; WM_CHILDACTIVATE or the
 * activation; the erase; and WM_WINDOWPOSCHANGED with the final rectangle
 * and SWP_NOCLIENTSIZE/SWP_NOCLIENTMOVE when the client area kept its size
 * or place, which DefWindowProc turns into WM_MOVE and WM_SIZE. */
/* fx-hlplay-gl round 2: a top-level SetWindowPos/ShowWindow the desktop
 * refused (placement or stacking) leaves the window as it was and returns
 * FALSE; programs rarely check (Half-Life's engine window is shown with
 * ShowWindow and then drawn through OpenGL), so the refusal is recorded:
 * at most 32 lines per process, never on a successful call. */
static void pos_refused(const struct u32_window *w, UINT flags, const char *stage) {
#ifndef W32_HOST_MODEL
  static UINT records;
  if (records >= 32)
    return;
  records++;
  extern int wsprintfA(char *, const char *, ...);
  DWORD saved = GetLastError();
  char line[200];
  wsprintfA(line, "[user32] position refused stage=%s pid=%u tid=%u hwnd=%u flags=%04x visible=%u error=%u", stage,
            w->pid, w->tid, U32_PTR(w->handle), flags, !!(w->style & WS_VISIBLE), saved);
  u32_debug_line(line);
  SetLastError(saved);
#else
  (void)w;
  (void)flags;
  (void)stage;
#endif
}
#define POS_NOCHANGE (SWP_NOSIZE | SWP_NOMOVE | SWP_NOCLIENTSIZE | SWP_NOCLIENTMOVE | SWP_NOZORDER)
#define POS_STATUS (POS_NOCHANGE | SWP_FRAMECHANGED | SWP_HIDEWINDOW | SWP_SHOWWINDOW)
static BOOL set_pos(WINDOWPOS *pos, UINT mode) {
  HWND first_show __attribute__((cleanup(u32_paint_show_done))) = 0;
  HWND h = pos->hwnd;
  struct u32_window *w = u32_window(h);
  UINT orig = pos->flags;
  WINDOWPOS proposal = *pos;
  if (!(pos->flags & SWP_NOSENDCHANGING)) {
    u32_invoke(h, WM_WINDOWPOSCHANGING, 0, (LPARAM)pos);
    if (!(w = u32_window(h)))
      return u32_fail(1400);
  }
  pos->hwnd = h;
  UINT flags = pos->flags | SWP_NOCLIENTSIZE | SWP_NOCLIENTMOVE;
  if (!(flags & SWP_NOMOVE)) {
    pos->x = pos->x < -32768 ? -32768 : pos->x > 32767 ? 32767 : pos->x;
    pos->y = pos->y < -32768 ? -32768 : pos->y > 32767 ? 32767 : pos->y;
  }
  if (!(flags & SWP_NOSIZE)) {
    pos->cx = pos->cx < 0 ? 0 : pos->cx > 2048 ? 2048 : pos->cx;
    pos->cy = pos->cy < 0 ? 0 : pos->cy > 2048 ? 2048 : pos->cy;
  }
  RECT old = w->rect, rect = w->rect, old_client = w->client;
  if (!(flags & SWP_NOSIZE)) {
    rect.right = rect.left + pos->cx;
    rect.bottom = rect.top + pos->cy;
  }
  if (!(flags & SWP_NOMOVE))
    OffsetRect(&rect, pos->x - rect.left, pos->y - rect.top);
  /* What changes nothing is flagged so (Wine fixup_swp_flags). */
  struct u32_window *parent = u32_window(w->parent);
  if (parent && !IsWindowVisible(parent->handle))
    flags |= SWP_NOREDRAW;
  if (w->style & WS_VISIBLE)
    flags &= ~SWP_SHOWWINDOW;
  else {
    flags &= ~SWP_HIDEWINDOW;
    if (!(flags & SWP_SHOWWINDOW))
      flags |= SWP_NOREDRAW;
  }
  if (rect.right - rect.left == old.right - old.left && rect.bottom - rect.top == old.bottom - old.top)
    flags |= SWP_NOSIZE;
  if (rect.left == old.left && rect.top == old.top)
    flags |= SWP_NOMOVE;
  HWND after = pos->hwndInsertAfter;
  if (!(flags & SWP_NOZORDER) && !U32_ORDER_SENTINEL(after)) {
    struct u32_window *sibling = u32_window(after);
    if (!sibling || sibling->parent != w->parent || sibling == w)
      flags |= SWP_NOZORDER;
  }
  if ((flags & (SWP_FRAMECHANGED | SWP_NOSIZE)) != SWP_NOSIZE) {
    WINDOWPOS copy = *pos;
    copy.flags = flags;
    if (flags & SWP_NOMOVE) {
      copy.x = old.left;
      copy.y = old.top;
    }
    if (flags & SWP_NOSIZE) {
      copy.cx = old.right - old.left;
      copy.cy = old.bottom - old.top;
    }
    NCCALCSIZE_PARAMS nc = {{rect, old, old_client}, &copy};
    u32_invoke(h, WM_NCCALCSIZE, 1, (LPARAM)&nc);
    if (!(w = u32_window(h)))
      return u32_fail(1400);
    u32_nc_result(w, &rect, &nc.rgrc[0]);
  }
  DWORD old_style = w->style, old_exstyle = w->exstyle;
  UINT old_z = w->z, above = sibling_rank(w);
  /* Capture before restacking renumbers every sibling's z. */
  struct u32_region old_visible={0};
  if (w->parent && (old_style&WS_VISIBLE)) old_visible=u32_child_old_visible(w,old);
  w->rect = rect;
  if (!(flags & SWP_NOZORDER)) {
    if (after == HWND_TOPMOST)
      w->exstyle |= WS_EX_TOPMOST;
    else if (after == HWND_NOTOPMOST)
      w->exstyle &= ~WS_EX_TOPMOST;
  }
  if (flags & (SWP_SHOWWINDOW | SWP_HIDEWINDOW))
    w->redraw_hid = 0; /* fx-bc-w32q round 5: shown or hidden for real now */
  if (flags & SWP_SHOWWINDOW)
    w->style |= WS_VISIBLE;
  /* The first desktop frame follows the same bounded tree-completion
   * rule as a leased page. At this point no future DirectDraw cooperative
   * level can be inferred: any top-level GDI window may later go exclusive.
   * Keep its erase and queued child paints private before u32_place can
   * pump or acquire another DC (Microsoft BeginPaint; Wine 10.0 dce.c). */
  if ((flags & SWP_SHOWWINDOW) && !(old_style & WS_VISIBLE) && !w->parent && !w->pixel_format &&
      !w->paint_show_pending && IsRectEmpty(&w->drawn) && (!u32_gdi || u32_gdi->version>=7)) {
    /* A nested hide/show must not finish the outer placement's scope. */
    w->paint_first_show=1;
    w->paint_show_pending=1;
    w->paint_show_ready=0;
    w->paint_show_at=u32_ticks();
    w->paint_first_show_at=0;
    first_show=h;
  }
  if (flags & SWP_HIDEWINDOW) {
    w->style &= ~WS_VISIBLE;
    u32_paint_hidden(w);
    /* q3exec4 review: the area it occupied before this call is exposed. */
    u32_child_hidden(w, old, !(flags & SWP_NOREDRAW));
  }
  if (!w->parent && !(mode & U32_POS_NOWIRE)) {
    BOOL known = (mode & U32_POS_DESKTOP) && rect.left == proposal.x && rect.top == proposal.y &&
                 rect.right - rect.left == proposal.cx && rect.bottom - rect.top == proposal.cy;
    /* A frame change alone (menu bar, scroll bars) needs no placement. */
    BOOL frame_only = (flags & SWP_FRAMECHANGED) && (flags & SWP_NOSIZE) && (flags & SWP_NOMOVE) &&
                      !(flags & (SWP_SHOWWINDOW | SWP_HIDEWINDOW | SWP_STATECHANGED)) &&
                      !((old_exstyle ^ w->exstyle) & WS_EX_TOPMOST);
    /* fx-w32resize: a plain size change keeps the surface's bits; the
     * repaint below invalidates only what it exposed. */
    w->resize_keep = !(flags & (SWP_FRAMECHANGED | SWP_STATECHANGED | SWP_SHOWWINDOW | SWP_HIDEWINDOW)) &&
                     !(flags & SWP_NOREDRAW);
    if (known || frame_only)
      u32_resize(w);
    else {
      w->placing++;
      BOOL placed = u32_place(w);
      if (!(w = u32_window(h)))
        return 1;
      w->placing--;
      if (!placed) {
        w->resize_keep = 0;
        w->rect = old;
        w->style = old_style;
        w->exstyle = old_exstyle;
        w->z = old_z;
        pos_refused(w, flags, "place");
        return 0;
      }
      rect = w->rect; /* the desktop's answer */
    }
    w->resize_keep = 0;
  }
  if (!(flags & SWP_NOZORDER)) {
    if (!w->parent && !(mode & U32_POS_NOWIRE) && !u32_order_wire(w, after, 0, DESK_V3_ORDER_Z)) {
      w->rect = old;
      w->style = old_style;
      w->exstyle = old_exstyle;
      u32_place(w);
      pos_refused(w, flags, "order");
      return 0;
    }
    u32_restack(w, after);
  }
  if (flags & SWP_SHOWWINDOW) {
    w->hidden_since = 0; /* fx-wormsplay: shown at the desktop */
    u32_ui_log(w, CIUKI_W32_UI_SHOW, 0, 0, w->cls->name);
    u32_dialog_log(w, 1, 0);
  }
  u32_sync_window(w);
  if (!(flags & SWP_NOZORDER) && above == sibling_rank(w) && !((old_exstyle ^ w->exstyle) & WS_EX_TOPMOST))
    flags |= SWP_NOZORDER;
  /* the desktop's answer may differ from the request */
  flags &= ~(SWP_NOSIZE | SWP_NOMOVE);
  if (rect.right - rect.left == old.right - old.left && rect.bottom - rect.top == old.bottom - old.top)
    flags |= SWP_NOSIZE;
  if (rect.left == old.left && rect.top == old.top)
    flags |= SWP_NOMOVE;
  RECT client = u32_client_in_parent(w);
  if (client.right - client.left != old_client.right - old_client.left ||
      client.bottom - client.top != old_client.bottom - old_client.top)
    flags &= ~SWP_NOCLIENTSIZE;
  if (client.left != old_client.left || client.top != old_client.top)
    flags &= ~SWP_NOCLIENTMOVE;
  w->client = client;
  /* The repaint (MDI review, finding 2: nothing at all under SWP_NOREDRAW,
   * Microsoft Learn, SetWindowPos). A window that becomes visible paints
   * whole (q3exec4 review: also without a move or a size change); a
   * visible child that moved, was resized or went above or below a sibling
   * repaints where it was and where it is (fx-mdi); a window whose frame
   * or client area changed repaints. */
  BOOL geometry = !EqualRect(&old, &rect);
  if (!(flags & SWP_NOREDRAW)) {
    if (flags & SWP_SHOWWINDOW) {
      /* fx-t31-ddraw review: a window becoming visible is invalidated with
       * all its children, whatever WS_CLIPCHILDREN says (Wine 10.0
       * server/window.c set_window_pos: redraw_window(..., RDW_INVALIDATE |
       * RDW_ERASE | RDW_FRAME | RDW_ALLCHILDREN)): a control shown while its
       * dialog was hidden paints when the dialog is shown. */
      u32_child_shown(w);
    } else if (w->parent && (old_style & WS_VISIBLE) && (w->style & WS_VISIBLE)) {
      if (geometry || above != sibling_rank(w)) {
        w->paint_old_visible=&old_visible;
        u32_child_moved(w,old);
        w->paint_old_visible=0;
      }
      else if (flags & SWP_FRAMECHANGED)
        u32_child_shown(w);
    } else if (!w->parent && (w->style & WS_VISIBLE) && (flags & (SWP_STATECHANGED | SWP_FRAMECHANGED)))
      u32_invalidate_frame(h); /* fx-bc-w32q round 6: menu bar and scroll bars too */
    else if (!w->parent && (w->style & WS_VISIBLE) && !(flags & SWP_NOCLIENTSIZE))
      u32_invalidate_resized(w, old, old_client); /* fx-w32resize: what the size exposed */
  }
  /* The first invocation to install updates can be a nested re-show.
   * Bound activation and erase now. The outer diagnostic scope must
   * neither delay publication nor restart the nested show's clock. */
  if (flags & SWP_SHOWWINDOW) u32_paint_show_ready(w);
  /* fx-mdi: a child window SetWindowPos activates gets WM_CHILDACTIVATE;
   * a top-level one is activated (not while minimized: the desktop would
   * restore it); both before WM_WINDOWPOSCHANGED, as on Windows. */
  if (!(flags & (SWP_NOACTIVATE | SWP_HIDEWINDOW))) {
    if (w->parent)
      SendMessageA(h, WM_CHILDACTIVATE, 0, 0);
    else if ((w->style & WS_VISIBLE) && !(w->style & WS_MINIMIZE))
      u32_set_active(h, 1); /* fx-xprocwin round 4: a foreground request, refused it flashes */
    if (!(w = u32_window(h)))
      return 1;
  }
  /* fx-hlrun: without SWP_DEFERERASE the parent is erased now when a
   * window is hidden, moved or resized, and a window that becomes visible
   * is erased now (Wine 10.0 dlls/win32u/window.c set_window_pos; Windows
   * 9x USER erases synchronously in SetWindowPos). */
  if (!(orig & SWP_DEFERERASE)) {
    HWND erase = w->parent ? w->parent : h;
    if ((flags & SWP_HIDEWINDOW) || (!(orig & SWP_SHOWWINDOW) && geometry))
      u32_erase_now(erase, 0);
    if ((flags & SWP_SHOWWINDOW) && u32_window(h))
      u32_erase_now(h, 0);
    if (!(w = u32_window(h)))
      return 1;
  }
  /* Wine/Windows finish the synchronous show erasure before the final
   * position notification. That handler or a WinEvent hook can paint and
   * enter a modal loop: it must be able to publish the completed owner. */
  u32_paint_show_done(&first_show);
  if ((flags & POS_STATUS) != POS_NOCHANGE) {
    *pos = (WINDOWPOS){h, after, w->rect.left, w->rect.top, w->rect.right - w->rect.left,
                       w->rect.bottom - w->rect.top, flags};
    u32_invoke(h, WM_WINDOWPOSCHANGED, 0, (LPARAM)pos);
  }
  /* WinEvents after the change, as Windows raises them (Wine win32u
   * set_window_pos/show_window: SHOW/HIDE, then LOCATIONCHANGE). */
  if (flags & SWP_SHOWWINDOW)
    u32_winevent(0x8002 /* EVENT_OBJECT_SHOW */, h, 0);
  if (flags & SWP_HIDEWINDOW)
    u32_winevent(0x8003 /* EVENT_OBJECT_HIDE */, h, 0);
  if ((flags & (SWP_NOMOVE | SWP_NOSIZE)) != (SWP_NOMOVE | SWP_NOSIZE) && IsWindow(h))
    u32_winevent(0x800B /* EVENT_OBJECT_LOCATIONCHANGE */, h, 0);
  return 1;
}
/* fx-winpos review, finding 3: the WM_GETMINMAXINFO answer kept for the
 * placement belongs to one call. A SetWindowPos nested in the window's
 * WM_WINDOWPOSCHANGING (or anywhere inside the call) starts without it and
 * gives the outer call its own answer back when it returns. */
BOOL u32_set_window_pos(WINDOWPOS *pos, UINT mode) {
  HWND h = pos->hwnd;
  struct u32_window *w = u32_window(h);
  if (!w)
    return u32_fail(1400);
  BOOL outer_round = w->mmi_round;
  MINMAXINFO outer = w->mmi, outer_default = w->mmi_default;
  w->rounds++;
  w->mmi_round = 0;
  BOOL ok = set_pos(pos, mode);
  if ((w = u32_window(h))) {
    if (w->rounds)
      w->rounds--;
    w->mmi_round = outer_round;
    w->mmi = outer;
    w->mmi_default = outer_default;
  }
  return ok;
}
BOOL W32API SetWindowPos(HWND h, HWND after, int x, int y, int cx, int cy,
                         UINT flags) {
  U32_GUARD;
  struct u32_window *w = u32_window(h);
  if (!w) {
    /* fx-xprocwin: another process's window: the request goes to its
     * thread (Wine 10.0 NtUserSetWindowPos: WM_WINE_SETWINDOWPOS, a
     * notify for SWP_ASYNCWINDOWPOS), which places it as its own. */
    struct w32r_window v;
    if (u32_is_broadcast(h))
      return u32_fail(87);
    if (!u32_foreign(h, &v))
      return 0;
    return u32_foreign_set_window_pos(h, after, x, y, cx, cy, flags);
  }
  /* Clamped as Windows does (Wine 10.0 win32u/window.c calc_winpos):
   * minimized Windows 98 programs park windows at -32000. */
  if (!(flags & SWP_NOMOVE)) {
    x = x < -8192 ? -8192 : x > 8192 ? 8192 : x;
    y = y < -8192 ? -8192 : y > 8192 ? 8192 : y;
  }
  struct u32_window *sibling = U32_ORDER_SENTINEL(after) ? 0 : u32_window(after);
  if (!(flags & SWP_NOZORDER) && !U32_ORDER_SENTINEL(after) &&
      (!sibling || sibling->parent != w->parent || sibling == w))
    return u32_fail(1400);
  if (!(flags & SWP_NOSIZE)) {
    cx = cx < 0 ? 0 : cx > 2048 ? 2048 : cx;
    cy = cy < 0 ? 0 : cy > 2048 ? 2048 : cy;
  }
  if (w->parent == U32_MESSAGE)   /* fx-hiddencreate: a message-only window is never shown */
    flags &= ~SWP_SHOWWINDOW;
  WINDOWPOS pos = {h, after, x, y, cx, cy, flags & ~(SWP_NOCLIENTSIZE | SWP_NOCLIENTMOVE)};
  return u32_set_window_pos(&pos, 0);
}
/* fx-t31-ddraw: bRepaint FALSE is SWP_NOREDRAW, "no repainting of any
 * kind occurs" (Microsoft MoveWindow; Wine 10.0 dlls/win32u/window.c
 * NtUserMoveWindow); TRUE moves with redraw and then calls UpdateWindow
 * (Microsoft MoveWindow remarks), which paints only a visible window. */
BOOL W32API MoveWindow(HWND h, int x, int y, int cx, int cy, BOOL paint) {
  U32_GUARD;
  BOOL r = SetWindowPos(h, 0, x, y, cx, cy,
                        SWP_NOZORDER | SWP_NOACTIVATE | (paint ? 0 : SWP_NOREDRAW));
  if (r && paint)
    UpdateWindow(h);
  return r;
}
/* fx-mdi: WM_SIZE and WM_MOVE with the current client size and client
 * origin (parent client coordinates for a child, screen coordinates for a
 * top-level window), as Windows sends them after creation or at the first
 * show (Wine 10.0 win32u/window.c create_window, show_window). At creation
 * the size is SIZE_RESTORED: a window created minimized or maximized gets
 * its state afterwards, with its own WM_SIZE (MDI review, finding 4). */
void u32_size_messages(struct u32_window *w, BOOL creation) {
  HWND h = w->handle;
  w->need_size = 0;
  RECT client = u32_client_in_parent(w);
  w->client = client;
  UINT kind = creation               ? SIZE_RESTORED
              : w->style & WS_MINIMIZE ? SIZE_MINIMIZED
              : w->style & WS_MAXIMIZE ? SIZE_MAXIMIZED
                                       : SIZE_RESTORED;
  u32_invoke(h, WM_SIZE, kind,
             kind == SIZE_MINIMIZED
                 ? 0
                 : (uint16_t)(client.right - client.left) |
                       ((uint32_t)(uint16_t)(client.bottom - client.top) << 16));
  if (!u32_window(h))
    return;
  u32_invoke(h, WM_MOVE, 0, (uint16_t)client.left | ((uint32_t)(uint16_t)client.top << 16));
}
/* fx-mdi: WM_PARENTNOTIFY for the creation and destruction of a child
 * window goes to its parent only, with MAKEWPARAM(event, id) and the child
 * as lParam, unless the child has WS_EX_NOPARENTNOTIFY (Microsoft Learn,
 * WM_PARENTNOTIFY; Wine 10.0 win32u/window.c send_parent_notify). */
void u32_parent_notify(struct u32_window *w, UINT event, LPARAM lp) {
  if ((w->style & (WS_CHILD | WS_POPUP)) != WS_CHILD ||
      (w->exstyle & WS_EX_NOPARENTNOTIFY) || !w->parent)
    return;
  SendMessageA(w->parent, WM_PARENTNOTIFY,
               (event & 0xffffu) | ((DWORD)(uint16_t)w->id << 16), lp);
}
/* fx-winpos: the minimized/maximized state change of ShowWindow (Wine 10.0
 * win32u/window.c window_min_maximize; Microsoft Learn, ShowWindow and
 * WM_QUERYOPEN). WH_CBT HCBT_MINMAX may refuse it; restoring a minimized
 * window asks WM_QUERYOPEN. A minimized child is a caption bar in the next
 * free slot along the bottom of its parent, a maximized window takes
 * WM_GETMINMAXINFO's maximized place and size (a child fills its parent's
 * client area with its frame outside, a top-level window the work area,
 * where the desktop zooms it), a restore returns to the normal rectangle,
 * and a maximized window that is minimized restores to maximized. The
 * desktop iconizes a top-level window: its rectangle stays. The style
 * bits change here; the result is the SetWindowPos flags and *RECT the
 * new rectangle. */
static UINT min_maximize(HWND h, int cmd, RECT *rect) {
  struct u32_window *w = u32_window(h);
  *rect = w->rect;
  if (u32_hooks(5, 1 /* HCBT_MINMAX */, (WPARAM)h, (LPARAM)cmd) || !(w = u32_window(h)))
    return SWP_NOSIZE | SWP_NOMOVE;
  BOOL minimize = cmd == 2 || cmd == 6 || cmd == 7 || cmd == 11;
  DWORD old = w->style;
  UINT swp = 0;
  if (old & WS_MINIMIZE) {
    if (minimize)
      return SWP_NOSIZE | SWP_NOMOVE;
    if (!u32_invoke(h, WM_QUERYOPEN, 0, 0) || !(w = u32_window(h)))
      return SWP_NOSIZE | SWP_NOMOVE;
    swp |= SWP_NOCOPYBITS;
  }
  if (minimize) {
    w->restore_max = !!(old & WS_MAXIMIZE);
    if (!(old & WS_MAXIMIZE))
      w->normal = w->rect;
    HWND focus = GetFocus();
    if (w->parent && focus && (focus == h || IsChild(h, focus))) {
      SetFocus(w->parent);
      if (!(w = u32_window(h)))
        return SWP_NOSIZE | SWP_NOMOVE;
    }
    w->style = (w->style | WS_MINIMIZE) & ~WS_MAXIMIZE;
    u32_paint_hidden(w);
    if (!(old & WS_MINIMIZE))
      swp |= SWP_STATECHANGED;
    *rect = w->parent ? u32_child_icon_slot(w) : w->rect;
    return swp | SWP_NOCOPYBITS;
  }
  BOOL maximize = cmd == 3;
  if (maximize && (old & WS_MAXIMIZE) && (old & WS_VISIBLE))
    return SWP_NOSIZE | SWP_NOMOVE;
  if (!maximize) {
    if (cmd == 4)
      w->restore_max = 0;
    if (!(old & (WS_MINIMIZE | WS_MAXIMIZE)))
      return swp;
    maximize = (old & WS_MINIMIZE) && w->restore_max;
  }
  if (maximize) {
    if (!(old & (WS_MINIMIZE | WS_MAXIMIZE)))
      w->normal = w->rect;
    MINMAXINFO mmi;
    u32_minmax(w, &mmi, 0);
    if (!(w = u32_window(h)))
      return SWP_NOSIZE | SWP_NOMOVE;
    w->style = (w->style | WS_MAXIMIZE) & ~WS_MINIMIZE;
    w->restore_max = 0;
    if (!(old & WS_MAXIMIZE) || (old & WS_MINIMIZE))
      swp |= SWP_STATECHANGED;
    *rect = (RECT){mmi.ptMaxPosition.x, mmi.ptMaxPosition.y, mmi.ptMaxPosition.x + mmi.ptMaxSize.x,
                   mmi.ptMaxPosition.y + mmi.ptMaxSize.y};
    return swp;
  }
  w->style &= ~(WS_MINIMIZE | WS_MAXIMIZE);
  if (!IsRectEmpty(&w->normal))
    *rect = w->normal;
  return swp | SWP_STATECHANGED;
}
/* CreateWindowEx here shows a WS_VISIBLE top-level window without the
 * ShowWindow(SW_SHOW) that activates it on Windows, so an activating
 * command can still activate it here. SW_SHOWNORMAL on a normal visible
 * window is already complete (Wine 10.0 show_window). Even an activation
 * callback could synchronously change the update region or placement. */
static BOOL unchanged(struct u32_window *w, int cmd, BOOL old) {
  struct u32_thread *t = u32_thread();
  if (old && !w->parent && (cmd == 3 || cmd == 5 || cmd == 9 || cmd == 10) && t &&
      t->input->active != w->handle)
    u32_set_active(w->handle, 1); /* fx-xprocwin round 4: ShowWindow's activation flashes when refused */
  return old;
}
/* fx-winpos: ShowWindow as SetWindowPos (Wine 10.0 win32u/window.c
 * show_window; Microsoft Learn, ShowWindow and WM_SHOWWINDOW). A command
 * that changes nothing does nothing (fx-hlrun: no placement, activation or
 * repaint) and returns the previous visibility: hiding a hidden window,
 * SW_SHOW of a visible one, SW_SHOWNORMAL, SW_SHOWNOACTIVATE, SW_RESTORE or
 * SW_SHOWDEFAULT of a visible window that is neither minimized nor
 * maximized, minimizing a minimized or maximizing a maximized visible
 * window (after WH_CBT HCBT_MINMAX), and an unknown command. Half-Life's
 * launcher calls ShowWindow(dialog, SW_SHOWNORMAL) on its visible menu
 * several times a second. WM_SHOWWINDOW comes first, except for
 * SW_SHOWMAXIMIZED and a state change; minimizing does not activate;
 * child windows are activated (WM_CHILDACTIVATE) and raised only by a state
 * change; a child of a hidden parent only changes its WS_VISIBLE bit.
 * Hiding a child moves the keyboard focus from it to its parent. An
 * overlapped window gets its first WM_SIZE and WM_MOVE when it is first
 * shown (WIN_NEED_SIZE). */
static BOOL show_window(HWND h,int cmd,BOOL startup,uintptr_t caller);
BOOL W32API ShowWindow(HWND h, int cmd) {
  U32_GUARD;
  return show_window(h, cmd, 1, (uintptr_t)__builtin_return_address(0));
}
BOOL W32API ShowWindowAsync(HWND h, int cmd) {
  U32_GUARD;
  if (!IsWindow(h) || cmd < 0 || cmd > 11) return u32_fail(87);
  if (GetWindowThreadProcessId(h, 0) != u32_tid())
    return PostMessageA(h, U32_SHOWWINDOW, (WPARAM)cmd, 0);
  u32_show_window(h, cmd, 1);
  return 1;
}
BOOL u32_show_window(HWND h, int cmd, BOOL startup) {
  return show_window(h,cmd,startup,0);
}
static BOOL show_window(HWND h, int cmd, BOOL startup, uintptr_t caller) {
  int requested_cmd=cmd;
  struct u32_window *w = u32_window(h);
  if (!w) {
    /* fx-xprocwin: another process's window (Wine 10.0 NtUserShowWindow):
     * hiding a hidden window is FALSE and showing a visible one TRUE at
     * once; anything else is sent to its thread (WM_WINE_SHOWWINDOW),
     * which shows it as its own (without its own STARTUPINFO rule). */
    struct w32r_window v;
    uintptr_t shown = 0;
    if (u32_is_broadcast(h))
      return u32_fail(87);
    if (!u32_foreign(h, &v))
      return 0;
    if (cmd == 0 /* SW_HIDE */ && !(v.flags & WS_VISIBLE))
      return 0;
    if (cmd == 5 /* SW_SHOW */ && (v.flags & WS_VISIBLE))
      return 1;
    if (!SendMessageTimeoutA(h, U32_SHOWWINDOW, (WPARAM)cmd, 0, 0, W32_INFINITE, &shown))
      return 0;
    return shown != 0;
  }
  if (w->parent == U32_MESSAGE) return 0;   /* fx-hiddencreate: message-only, never shown */
  if (!w->parent && startup)
    cmd = u32_startup_show(w, cmd);
  BOOL old = !!(w->style & WS_VISIBLE), child = !!w->parent, show = 1;
  if (!child) {
    /* Include the application's command, including SW_SHOWDEFAULT, so a
     * hidden CREATE followed by an explicit show cannot be misattributed
     * to the window manager. No per-frame or child-control traffic. */
    /* fx-hlblack3: one record per change, never one per call. The record
     * (fx-fslife, 2026-12-03) was written for every ShowWindow of a
     * top-level window; the Half-Life launcher's idle loop calls
     * ShowWindow(main, SW_SHOWNORMAL) and ShowWindow(game, SW_HIDE) on
     * every turn, about 4800 turns a second, both without effect. Trial
     * upd13g: 7900-10360 CIUKI_SYS_DEBUG_WRITE calls a second costing
     * 155-204 ms a second under the USER lock ("[3d] ops ...
     * 65535.2:8427/198"), 36510 such records received and about 59500
     * records of every kind lost by the network log in 15 s. A call that
     * repeats the last recorded (window, command, visibility) of one of
     * the last four windows says nothing new. */
    static struct { HWND h; int requested, effective; BOOL old; } shown[4];
    static UINT shown_next;
    BOOL repeated=0;
    for (UINT i=0;i<4;i++)
      if (shown[i].h==h) {
        repeated=shown[i].requested==requested_cmd && shown[i].effective==cmd && shown[i].old==old;
        shown[i].requested=requested_cmd;shown[i].effective=cmd;shown[i].old=old;
        break;
      } else if (i==3) {
        shown[shown_next%4].h=h;shown[shown_next%4].requested=requested_cmd;
        shown[shown_next%4].effective=cmd;shown[shown_next%4].old=old;shown_next++;
      }
    if (!repeated) {
      extern int wsprintfA(char *,const char *,...);
      char line[160];
      wsprintfA(line,"[user32] show hwnd=%u requested=%d effective=%d old=%u caller=%08x",
                U32_PTR(h),requested_cmd,cmd,old,(UINT)caller);
      u32_debug_line(line);
    }
  }
  DWORD style = w->style;
  if (cmd && w->hidden_since) { /* fx-wormsplay: dialog.c u32_dialog_hidden_check */
    w->show_calls++;
    if (old)
      w->show_skipped = 1;
  }
  UINT swp = 0;
  RECT place = w->rect;
  switch (cmd) {
  case 0: /* SW_HIDE */
    if (!old)
      return old;
    show = 0;
    swp = SWP_HIDEWINDOW | SWP_NOSIZE | SWP_NOMOVE | (child ? SWP_NOACTIVATE | SWP_NOZORDER : 0);
    break;
  case 6:  /* SW_MINIMIZE */
  case 7:  /* SW_SHOWMINNOACTIVE */
  case 11: /* SW_FORCEMINIMIZE */
    swp = SWP_NOACTIVATE | SWP_NOZORDER;
    /* fall through */
  case 2: /* SW_SHOWMINIMIZED */
    swp |= SWP_SHOWWINDOW | SWP_FRAMECHANGED | min_maximize(h, cmd, &place);
    if (!(w = u32_window(h)))
      return old;
    if ((style & WS_MINIMIZE) && old)
      return old;
    break;
  case 3: /* SW_SHOWMAXIMIZED */
    swp = (old ? 0 : SWP_SHOWWINDOW) | SWP_FRAMECHANGED | min_maximize(h, 3, &place);
    if (!(w = u32_window(h)))
      return old;
    if ((style & WS_MAXIMIZE) && old)
      return unchanged(w, cmd, old);
    break;
  case 8: /* SW_SHOWNA */
    swp = SWP_NOACTIVATE | SWP_SHOWWINDOW | SWP_NOSIZE | SWP_NOMOVE | (child ? SWP_NOZORDER : 0);
    break;
  case 5: /* SW_SHOW */
    if (old)
      return unchanged(w, cmd, old);
    swp = SWP_SHOWWINDOW | SWP_NOSIZE | SWP_NOMOVE | (child ? SWP_NOACTIVATE | SWP_NOZORDER : 0);
    break;
  case 4: /* SW_SHOWNOACTIVATE */
    swp = SWP_NOACTIVATE | SWP_NOZORDER;
    /* fall through */
  case 1:  /* SW_SHOWNORMAL */
  case 9:  /* SW_RESTORE */
  case 10: /* SW_SHOWDEFAULT */
    if (!old)
      swp |= SWP_SHOWWINDOW;
    if (style & (WS_MINIMIZE | WS_MAXIMIZE)) {
      swp |= SWP_FRAMECHANGED | min_maximize(h, cmd, &place);
      if (!(w = u32_window(h)))
        return old;
    } else {
      if (old)
        return unchanged(w, cmd, old);
      swp |= SWP_NOSIZE | SWP_NOMOVE;
    }
    if (child && !(swp & SWP_STATECHANGED))
      swp |= SWP_NOACTIVATE | SWP_NOZORDER;
    break;
  default:
    return old;
  }
  /* The desktop raises the top-level windows it shows or activates. */
  if (!child)
    swp |= SWP_NOZORDER;
  if ((show != old || cmd == 8) && cmd != 3 && !(swp & SWP_STATECHANGED)) {
    u32_invoke(h, WM_SHOWWINDOW, show, 0);
    if (!(w = u32_window(h)))
      return old;
  }
  struct u32_window *parent = u32_window(w->parent);
  if (parent && !IsWindowVisible(parent->handle) && !(swp & SWP_STATECHANGED)) {
    if (show)
      w->style |= WS_VISIBLE;
    else {
      w->style &= ~WS_VISIBLE;
      u32_paint_hidden(w);
    }
    u32_sync_window(w);
  } else {
    WINDOWPOS pos = {h, HWND_TOP, place.left, place.top, place.right - place.left,
                     place.bottom - place.top, swp};
    u32_set_window_pos(&pos, 0);
  }
  if (!(w = u32_window(h)))
    return old;
  if (!show) {
    HWND focus = GetFocus();
    if (child && focus && (focus == h || IsChild(h, focus)))
      SetFocus(w->parent);
    return old;
  }
  if (w->need_size)
    u32_size_messages(w, 0);
  return old;
}
/* fx-winpos: DESK_CONFIGURE, the desktop's placement of a top-level window
 * (the content origin and size, the state 0 normal, 1 minimized, 2 hidden,
 * 3 maximized, a fresh resize serial). The answer to USER's own placement
 * belongs to the SetWindowPos that made it (PLACING) and is only recorded.
 * Otherwise the user moved, sized, minimized, maximized or restored the
 * window at the desktop, which Windows reports as a SetWindowPos of the
 * system: WM_GETMINMAXINFO before a maximize, WM_SHOWWINDOW for a
 * visibility change without a state change, then WM_WINDOWPOSCHANGING
 * (the window may change the rectangle: the desktop is then told the
 * result), WM_NCCALCSIZE, WM_WINDOWPOSCHANGED and so WM_MOVE/WM_SIZE. A
 * configuration that changes nothing (a display change's fresh serial)
 * sends no message. fx-hlrun: the window repaints when it was resized,
 * restored or became visible; a placement that only moves it keeps its
 * pixels. */
void u32_configure(struct u32_window *w, const struct desk_packet *p) {
  HWND h = w->handle;
  /* fx-b4inst: older than the placement about to be sent (desktop.c u32_place). The desktop's answer to that
   * placement follows it and carries the state and rectangle that result; this one leaves only its serial. */
  if (w->place_unsent) {
    w->serial = p->serial;
    return;
  }
  int bx, by;
  u32_frame(w->style, w->exstyle, &bx, &by);
  RECT r = {p->x - bx, p->y - by, p->x + (LONG)p->width + bx, p->y + (LONG)p->height + bx};
  /* fx-inst-engines round 3: a top-level window whose client area is empty (a window smaller than its frame,
   * Setup Factory 6's CreateWindowEx(WS_POPUP | WS_CAPTION, 0 x 0) main frame) travels as the desktop's 1-pixel
   * minimum surface (u32_surface_size). That pixel is not a client area: the window keeps its own outer size, so
   * GetClientRect stays empty and no WM_PAINT is generated for it, as on Windows (the update region is clipped
   * to the client area; Wine 10.0 server/window.c crop_region_to_win_rect / get_update_region). Rebuilt from the
   * surface, the frame became 7 x 28 pixels with a 1 x 1 client whose WM_PAINT the program's empty OnPaint never
   * validated: its PeekMessage loop never ended and the wizard never appeared. */
  {
    int ex, ey;
    u32_surface_extent(w, &ex, &ey);
    if (p->width == 1 && ex <= 0)
      r.right = r.left + (w->rect.right - w->rect.left);
    if (p->height == 1 && ey <= 0)
      r.bottom = r.top + (w->rect.bottom - w->rect.top);
  }
  DWORD old = w->style, style = old;
  /* 3: maximised by the desktop (title button, double click). Minimising or
   * hiding keeps the maximised state, only the normal state clears it. */
  if (p->flags == 1)
    style |= WS_MINIMIZE;
  else
    style &= ~WS_MINIMIZE;
  if (p->flags == 3)
    style |= WS_MAXIMIZE;
  else if (p->flags == 0)
    style &= ~WS_MAXIMIZE;
  if (p->flags == 2)
    style &= ~WS_VISIBLE;
  else
    style |= WS_VISIBLE;
  w->serial = p->serial;
  RECT before = w->rect;
  BOOL state = !!((old ^ style) & (WS_MINIMIZE | WS_MAXIMIZE)), shown = !!(old & WS_VISIBLE),
       visible = !!(style & WS_VISIBLE);
  if (w->placing || (!state && shown == visible && EqualRect(&before, &r))) {
    w->rect = r;
    w->style = style;
    u32_resize(w);
    u32_sync_window(w);
    if (u32_input_exclusive == h)
      u32_input_focus();
    if (w->desk_sizemove && !w->placing)
      u32_sizemove_step(w, p->serial); /* fx-w32resize: nothing to apply, the step is done */
    return;
  }
  /* fx-w32resize: inside the desktop's move/size loop the proposal is first
   * the drag rectangle of WM_SIZING (a size; wParam the WMSZ_ edge) or
   * WM_MOVING (a move), in screen coordinates; the program may change it, and
   * the rectangle it leaves is the one placed, the desktop told of it
   * (Microsoft Learn WM_SIZING: "To change the size or position of the drag
   * rectangle, an application must change the members of this structure";
   * Wine 10.0 defwnd.c sys_command_size_move sends it before SetWindowPos). */
  BOOL adjusted = 0;
  if (w->desk_sizemove && !state && shown == visible && visible) {
    RECT drag = r;
    if (w->sizemove_edge)
      SendMessageA(h, 0x0214 /* WM_SIZING */, w->sizemove_edge, (LPARAM)&drag);
    else
      SendMessageA(h, 0x0216 /* WM_MOVING */, 0, (LPARAM)&drag);
    if (!(w = u32_window(h)))
      return;
    if (!EqualRect(&drag, &r) && drag.right > drag.left && drag.bottom > drag.top) {
      r = drag;
      adjusted = 1;
      w->sm_adjusted++;
    }
  }
  UINT flags = SWP_NOZORDER | SWP_NOACTIVATE;
  if (state) {
    if ((style & WS_MAXIMIZE) && !(old & WS_MAXIMIZE)) {
      MINMAXINFO mmi;
      u32_minmax(w, &mmi, 0);
      if (!(w = u32_window(h)))
        return;
    }
    if (!(old & (WS_MINIMIZE | WS_MAXIMIZE)))
      w->normal = before;
    if ((style & WS_MINIMIZE) && !(old & WS_MINIMIZE))
      w->restore_max = !!(old & WS_MAXIMIZE);
    w->style = (w->style & ~(WS_MINIMIZE | WS_MAXIMIZE)) | (style & (WS_MINIMIZE | WS_MAXIMIZE));
    flags |= SWP_FRAMECHANGED | SWP_STATECHANGED;
  }
  if (shown != visible) {
    flags |= visible ? SWP_SHOWWINDOW : SWP_HIDEWINDOW;
    if (!state) {
      u32_invoke(h, WM_SHOWWINDOW, visible, 0);
      if (!(w = u32_window(h)))
        return;
    }
  }
  WINDOWPOS pos = {h, 0, r.left, r.top, r.right - r.left, r.bottom - r.top, flags};
  /* An adjusted drag rectangle is the program's own placement: the desktop
   * is told (U32_POS_DESKTOP would take it as the desktop's answer). */
  /* WM_WINDOWPOSCHANGED can lay out and synchronously erase children in
   * WM_SIZE. The step's refresh includes that work and its final redraw. */
  HWND batch=w->desk_sizemove ? u32_batch_begin(w) : 0;
  u32_set_window_pos(&pos, adjusted ? 0 : U32_POS_DESKTOP);
  if (batch) u32_batch_end(batch);
  if (!(w = u32_window(h)))
    return;
  if (u32_input_exclusive == h)
    u32_input_focus();
  /* fx-w32resize: a plain size change was invalidated by set_pos itself, as
   * much as it exposed (u32_invalidate_resized); a restore or a show repaints
   * whole (fx-hlrun, fx-bc-w32q round 6). */
  if (!IsIconic(h) && ((old & WS_MINIMIZE) || (!shown && IsWindowVisible(h))))
    u32_invalidate_frame(h); /* fx-bc-w32q round 6: menu bar and scroll bars too */
  if (w->desk_sizemove)
    u32_sizemove_step(w, p->serial);
  else if (batch) u32_flush_now(); /* the placement ended the drag */
}
/* fx-w32resize: one step of the desktop's move/size loop is applied: the
 * window and its children paint what the step invalidated now (Wine 10.0
 * defwnd.c sys_command_size_move repaints the window before the loop with
 * RDW_UPDATENOW | RDW_ALLCHILDREN; full window drag shows the contents at
 * each position), published as one update, then the desktop may send the
 * next proposal (DESK_SIZEMOVE_ACK). The desktop's proposals wait for this:
 * the program sets the pace, as Windows' loop runs in its thread. */
void u32_sizemove_step(struct u32_window *w, uint32_t serial) {
  HWND h = w->handle;
  DWORD start = u32_ticks();
  if (IsWindowVisible(h) && !IsIconic(h)) {
    HWND batch=u32_batch_begin(w);
    RedrawWindow(h, 0, 0, 0x100 /* RDW_UPDATENOW */ | 0x80 /* RDW_ALLCHILDREN */);
    u32_batch_end(batch);
    u32_flush_now();
  }
  if (!(w = u32_window(h)) || !w->wire || w->closing)
    return;
  DWORD ms = u32_ticks() - start;
  w->sm_steps++;
  if (ms > w->sm_step_max_ms)
    w->sm_step_max_ms = ms;
  /* The newest CONFIGURE this window has taken: the step's own, or the
   * desktop's answer to the placement an adjusted WM_SIZING made inside it. */
  if (w->serial && (int32_t)(w->serial - serial) > 0)
    serial = w->serial;
  uint8_t b[8];
  desk_put32(b, DESK_SIZEMOVE_ACK);
  desk_put32(b + 4, serial);
  u32_wire(w, DESK_V3_SIZEMOVE, b, sizeof(b), -1);
}
/* fx-w32resize: the desktop tracks the frame of a top-level window (it
 * draws it) and tells the window's thread when the user starts and ends a
 * move or size there, so the program sees Windows' modal loop: BEGIN is the
 * press on the title bar or sizing border (Microsoft Learn WM_ENTERSIZEMOVE:
 * "The window enters the moving or sizing modal loop when the user clicks the
 * window's title bar or sizing border"): WM_GETMINMAXINFO (the track sizes
 * the desktop holds the frame to; Wine get_min_max_info), the window painted
 * (RDW_UPDATENOW), WM_ENTERSIZEMOVE; the loop's CONFIGUREs are its steps
 * (u32_configure); END: WH_CBT HCBT_MOVESIZE, WM_EXITSIZEMOVE ("Sent one
 * time to a window, after it has exited the moving or sizing modal loop"),
 * then, with the outline or after Esc, the final placement the desktop sends
 * next (Wine's order). GetGUIThreadInfo reports GUI_INMOVESIZE meanwhile. */
void u32_sizemove_event(struct u32_window *w, const struct desk_packet *p) {
  HWND h = w->handle;
  if (p->flags == DESK_SIZEMOVE_BEGIN) {
    if (w->desk_sizemove)
      return;
    MINMAXINFO mmi;
    u32_minmax(w, &mmi, 0);
    if (!(w = u32_window(h)))
      return;
    u32_limits_update(w);
    if (!(w = u32_window(h)))
      return;
    w->desk_sizemove = 1;
    w->sizemove_edge = p->index;
    w->sizemove_flags = p->style;
    w->sizemove_outer = u32_move_size_window;
    w->sm_steps = w->sm_adjusted = w->sm_step_max_ms = 0;
    w->sm_begin = u32_ticks();
    u32_move_size_window = h;
    if (IsWindowVisible(h) && !IsIconic(h)) {
      HWND batch=u32_batch_begin(w);
      RedrawWindow(h, 0, 0, 0x100 /* RDW_UPDATENOW */ | 0x80 /* RDW_ALLCHILDREN */);
      u32_batch_end(batch);
      u32_flush_now();
    }
    if (u32_window(h))
      SendMessageA(h, 0x0231 /* WM_ENTERSIZEMOVE */, 0, 0);
    return;
  }
  if (p->flags != DESK_SIZEMOVE_END || !w->desk_sizemove)
    return;
  w->desk_sizemove = 0;
  if (u32_move_size_window == h)
    u32_move_size_window = w->sizemove_outer;
  w->sizemove_outer = 0;
  RECT rect = w->rect;
  u32_hooks(5 /* WH_CBT */, 0 /* HCBT_MOVESIZE */, (WPARAM)h, (LPARAM)&rect);
  if (!(w = u32_window(h)))
    return;
  /* a click with full drag that moved nothing leaves no record */
  if (w->sm_steps || !(w->sizemove_flags & DESK_SIZEMOVE_FULL) || (p->style & DESK_SIZEMOVE_CANCELLED)) {
    extern int wsprintfA(char *, const char *, ...);
    char line[200];
    wsprintfA(line, "[user32] sizemove hwnd=%u kind=%s edge=%u full=%u outcome=%s ms=%u steps=%u adjusted=%u step_max_ms=%u",
              U32_PTR(h), w->sizemove_edge ? "size" : "move", w->sizemove_edge,
              !!(w->sizemove_flags & DESK_SIZEMOVE_FULL),
              (p->style & DESK_SIZEMOVE_CANCELLED) ? "cancelled" : "accepted", (UINT)(u32_ticks() - w->sm_begin),
              w->sm_steps, w->sm_adjusted, w->sm_step_max_ms);
    u32_debug_line(line);
  }
  SendMessageA(h, 0x0232 /* WM_EXITSIZEMOVE */, 0, 0);
}
/* f7 (Quake III imports it): CloseWindow minimizes, never destroys.
 * Windows: "Minimizes (but does not destroy) the specified window"; a child
 * window is not minimized (FALSE), as in Wine's CloseWindow. */
BOOL W32API CloseWindow(HWND h) {
  U32_GUARD;
  struct u32_window *w = u32_window(h);
  if (!w)
    return u32_fail(1400);
  if (w->style & WS_CHILD)
    return 0;
  ShowWindow(h, 6 /* SW_MINIMIZE */);
  return 1;
}
HWND W32API GetParent(HWND h) {
  U32_GUARD;
  struct u32_window *w = u32_window(h);
  /* Microsoft "GetParent"; Wine 10.0 win32u NtUserGetParent: a child's
   * parent, a WS_POPUP window's owner, and NULL for an overlapped window
   * even when it has an owner (fx-bc-w32q). */
  if (w)
    return w->parent ? w->parent : (w->style & WS_POPUP) ? w->owner : 0;
  struct w32r_window v; /* fx-xprocwin: the same rule for another process's window */
  if (!u32_directory_window(h, &v, 0))
    return 0;
  return u32_hwnd_of(v.parent ? v.parent : (v.flags & WS_POPUP) ? v.owner : 0);
}
HWND W32API SetParent(HWND h, HWND parent) {
  U32_GUARD;
  if (parent == U32_DESKTOP)
    parent = 0;
  struct u32_window *w = u32_window(h);
  if (!w || (parent && parent != HWND_MESSAGE && !u32_window(parent)) || h == parent ||
      IsChild(h, parent)) {
    u32_fail(87);
    return 0;
  }
  HWND old = w->parent;
  BOOL was_top = !w->parent;
  if (was_top && parent) {
    /* The old activation cannot survive removal from the desktop. */
    struct u32_thread *t = u32_thread();
    if (t && t->input->focus && u32_root(u32_window(t->input->focus)) == w) SetFocus(0);
    if (t && t->input->active == h) SetActiveWindow(0);
    if (u32_window(h) != w) return old; /* a focus callback may destroy it */
    u32_destroy_paint(w);
    /* q3exec3: as in u32_destroy, nothing names the old wire id after its
     * DESK_CLOSE (no queued frame update, no PING answer). */
    w->damage.n = 0;
    w->scroll_pending = 0;
    w->ping = 0;
    w->closing = 1;
    /* Its DCs are gone; retire private paint/native storage with this wire. */
    u32_display_primary_release(w);
    u32_wire(w, DESK_CLOSE, 0, 0, -1);
    u32_backend.drop_surface(&w->surface);
    w->wire = 0;
    w->closing = 0;
  }
  w->parent = parent;
  /* fx-bc-w32q round 6: on top of its new siblings (Wine 10.0 win32u
   * NtUserSetParent: set_window_pos with HWND_TOP). */
  w->z = ++zserial;
  if (parent == HWND_MESSAGE) w->owner = 0;
  if (!parent && !was_top && !u32_create_wire(w)) {
    w->parent = old;
    return 0;
  }
  /* fx-hlmenu3: HWND_TOP of its band, as CreateWindowEx; only once the
   * window is a top-level window for good (round 2, review F3: a failed
   * CREATE left a stray WS_EX_TOPMOST and renumbered siblings). The
   * desktop's CREATE above had the window's own band; a band taken from a
   * topmost owner reaches it with the placement. */
  if (!w->parent && link_top(w) && w->wire) {
    u32_place(w);
    if (u32_window(h) != w)
      return old;
  }
  w->client = u32_client_in_parent(w); /* fx-winpos: the new parent's coordinates */
  u32_sync_window(w);
  u32_invalidate_frame(h); /* fx-bc-w32q round 6: with its frame */
  return old;
}
LONG W32API GetWindowLongA(HWND h, int index) {
  U32_GUARD;
  struct u32_window *w = u32_window(h);
  if (!w) {
    /* fx-xprocwin: another process's window, from the window server (Wine
     * 10.0 get_window_long_size, WND_OTHER_PROCESS); its window procedure
     * is refused, its instance data comes from its thread (foreign.c
     * u32_foreign_long_index). */
    struct w32r_window v;
    if (!u32_foreign(h, &v)) {
      if (GetLastError() != 1400)
        u32_fail(1400);
      return 0;
    }
    int how = u32_foreign_long_index(&v, index);
    if (how > 0) {
      u32_fail((DWORD)how);
      return 0;
    }
    if (!how)
      return u32_foreign_long(&v, index);
    uintptr_t value = 0; /* a bounded wait (foreign.c u32_foreign_owner_long) */
    if (!u32_foreign_owner_long(h, index, U32_GETLONG_WINDOW, &value))
      return 0;
    return (LONG)value;
  }
  switch (index) {
  case GWL_WNDPROC:
    return (LONG)u32_proc_handle(w->proc, w->unicode, 0);
  case GWL_HINSTANCE:
    return (LONG)(intptr_t)w->instance;
  case GWL_HWNDPARENT: /* the parent, or a top-level window's owner (Wine win32u get_window_long) */
    return (LONG)(intptr_t)(w->parent ? w->parent : w->owner);
  case GWL_ID:
    return w->id;
  case GWL_STYLE:
    return w->style;
  case GWL_EXSTYLE:
    return w->exstyle;
  case GWL_USERDATA:
    return w->userdata;
  default: {
    LONG value = 0;
    if (u32_dialog_long(h, index, &value, 0))
      return value;
    if (index >= 0 && index <= w->cls->c.cbWndExtra - 4)
      return w32_u32(w->extra + index);
    u32_fail(1413);
    return 0;
  }
  }
}
LONG W32API SetWindowLongA(HWND h, int index, LONG value) {
  U32_GUARD;
  struct u32_window *w = u32_window(h);
  if (!w) {
    /* fx-xprocwin: another process's window: its thread sets the value
     * (Wine 10.0 set_window_long: WM_WINE_SETWINDOWLONG); the window
     * procedure is refused, an extra-byte offset is checked against the
     * record's count (round 2: instance data included). */
    struct w32r_window v;
    uintptr_t old = 0;
    if (u32_is_broadcast(h)) {
      u32_fail(87);
      return 0;
    }
    if (!u32_foreign(h, &v))
      return 0;
    int refused = u32_foreign_long_index(&v, index);
    if (refused > 0) {
      u32_fail((DWORD)refused);
      return 0;
    }
    if (!SendMessageTimeoutA(h, U32_SETLONG, (WPARAM)(intptr_t)index, (LPARAM)value, 0, W32_INFINITE, &old))
      return 0;
    return (LONG)old;
  }
  LONG old = GetWindowLongA(h, index);
  switch (index) {
  case GWL_WNDPROC: {
    /* fx-bc-w32q round 6: a NULL window procedure is refused silently: the
     * window keeps its procedure and the old one is returned without an
     * error (Wine 10.0 win32u/window.c set_window_long, "if (proc)
     * win->winproc = proc"; user32 win.c test_SetWindowLong on Windows).
     * comctl32's animate test clears it this way and still drives the
     * control. */
    if (!value) {
      w->unicode = 0;
      break;
    }
    BOOL wide;
    w->proc = u32_proc_decode((uintptr_t)(DWORD)value, 0, &wide);
    w->unicode = wide;
    break;
  }
  case GWL_HINSTANCE:
    w->instance = (HINSTANCE)(intptr_t)value;
    break;
  case GWL_HWNDPARENT:
    if (w->parent)
      SetParent(h, (HWND)(intptr_t)value);
    else {
      HWND owner = (HWND)(uintptr_t)(DWORD)value;
      struct u32_window *o = u32_window(owner);
      if (owner && (!o || o->parent || o->pid != w->pid)) return u32_fail(87);
      for (struct u32_window *q = o; q; q = u32_window(q->owner))
        if (q == w) return u32_fail(87);
      if (!u32_order_wire(w, 0, owner, DESK_V3_ORDER_OWNER)) return 0;
      w->owner = owner;
      u32_restack(w, HWND_TOP);
    }
    break;
  case GWL_ID:
    w->id = value;
    break;
  case GWL_STYLE:
  case GWL_EXSTYLE: {
    /* fx-bc-w32q: WM_STYLECHANGING (the window may adjust styleNew) and
     * WM_STYLECHANGED with STYLESTRUCT, as Windows 95/98 and Wine 10.0
     * win32u/window.c set_window_long send them; Wine COMCTL32 controls
     * re-layout from WM_STYLECHANGED (toolbar TBSTYLE_WRAPABLE). */
    struct { DWORD old_style, new_style; } change = {(DWORD)old, (DWORD)value};
    SendMessageA(h, 0x007C /* WM_STYLECHANGING */, (WPARAM)index, (LPARAM)&change);
    if (!(w = u32_window(h)))
      return 0;
    value = (LONG)change.new_style;
    /* WS_CLIPSIBLINGS cannot be removed from a top-level window (Wine 10.0
     * win32u/window.c set_window_long). */
    if (index == GWL_STYLE && !w->parent)
      value |= WS_CLIPSIBLINGS;
    if (index == GWL_STYLE) {
      w->style = value;
      u32_sync_window(w);
    } else {
      /* fx-hlmenu3: WS_EX_TOPMOST changes only through SetWindowPos
       * (Microsoft Learn, Extended Window Styles: "To add or remove this
       * style, use the SetWindowPos function"; Wine 10.0 win32u/window.c
       * set_window_long GWL_EXSTYLE keeps the bit). Set here, a window
       * became topmost without its owned windows (u32_restack). */
      if (((DWORD)value ^ w->exstyle) & WS_EX_TOPMOST) {
        /* Round 2 (review F1): trial evidence, at most 8 per process, of a
         * program that asked for the band this way (the Half-Life launcher
         * may be topmost through SetWindowPos, which "topmost-owned" shows
         * at its pages' creation, or ask for it here and stay non-topmost,
         * as on Windows). */
        static UINT kept;
        if (kept < 8) {
          extern int wsprintfA(char *, const char *, ...);
          char line[120];
          wsprintfA(line, "[user32] exstyle-topmost-kept hwnd=%u old=%x requested=%x", U32_PTR(h),
                    (unsigned)w->exstyle, (unsigned)(DWORD)value);
          u32_debug_line(line);
          kept++;
        }
      }
      value = (LONG)(((DWORD)value & ~(DWORD)WS_EX_TOPMOST) | (w->exstyle & WS_EX_TOPMOST));
      if (!w->parent && ((w->exstyle^(DWORD)value)&0x10u)) {
        uint8_t b[4]; desk_put32(b,!!((DWORD)value&0x10u));
        if (!u32_wire(w,DESK_ACCEPT_FILES,b,4,-1)) return 0;
      }
      w->exstyle = value;
    }
    if (!w->parent)
      u32_place(w);
    /* fx-bc-w32q round 6: a new style makes the frame part of a pending
     * update (Wine 10.0 server/window.c set_window_info SET_WIN_STYLE:
     * PAINT_NONCLIENT, effective with an update region). */
    if ((w = u32_window(h)) && w->update.n && (DWORD)old != (DWORD)value)
      u32_nc_invalidate(w, 0);
    change.old_style = (DWORD)old;
    change.new_style = (DWORD)value;
    SendMessageA(h, 0x007D /* WM_STYLECHANGED */, (WPARAM)index, (LPARAM)&change);
    if (!IsWindow(h))
      return 0;
    break;
  }
  case GWL_USERDATA:
    w->userdata = value;
    break;
  default: {
    LONG v = value;
    if (u32_dialog_long(h, index, &v, 1))
      break;
    if (index < 0 || index > w->cls->c.cbWndExtra - 4) {
      u32_fail(1413);
      return 0;
    }
    w32_put32(w->extra + index, value);
  }
  }
  /* fx-xprocwin: the identifier, instance, extended style or procedure kind
   * another process reads from the window server follows. */
  u32_geometry_touch();
  return old;
}
uintptr_t W32API GetClassLongA(HWND h, int index) {
  U32_GUARD;
  struct u32_window *w = u32_window(h);
  if (!w) {
    /* fx-xprocwin round 2: another process's window (foreign.c). */
    struct w32r_window v;
    if (!u32_foreign(h, &v)) {
      if (GetLastError() != 1400)
        u32_fail(1400);
      return 0;
    }
    return u32_foreign_class_long(h, &v, index);
  }
  struct u32_class *c = w->cls;
  switch (index) {
  case -32:
    return c->atom;
  case -26:
    return c->c.style;
  case -24:
    return u32_proc_handle(c->c.lpfnWndProc, c->unicode, 0);
  case -20:
    return c->c.cbClsExtra;
  case -18:
    return c->c.cbWndExtra;
  case -16:
    return (uintptr_t)c->c.hInstance;
  case -14:
    return (uintptr_t)c->c.hIcon;
  case -12:
    return (uintptr_t)c->c.hCursor;
  case -10:
    return (uintptr_t)c->c.hbrBackground;
  case -34:
    return (uintptr_t)c->c.hIconSm;
  default:
    if (index >= 0 && index <= c->c.cbClsExtra - 4)
      return w32_u32(c->extra + index);
    u32_fail(1413);
    return 0;
  }
}
uintptr_t W32API SetClassLongA(HWND h, int index, intptr_t value) {
  U32_GUARD;
  struct u32_window *w = u32_window(h);
  if (!w)
    return u32_fail(1400);
  uintptr_t old = GetClassLongA(h, index);
  struct u32_class *c = w->cls;
  switch (index) {
  case -26:
    c->c.style = value;
    break;
  case -24: {
    BOOL wide;
    c->c.lpfnWndProc = u32_proc_decode((uintptr_t)value, 0, &wide);
    c->unicode = wide;
    break;
  }
  case -14:
    c->c.hIcon = (HICON)value;
    break;
  case -12:
    c->c.hCursor = (HCURSOR)value;
    break;
  case -10:
    c->c.hbrBackground = (HBRUSH)value;
    break;
  case -34:
    c->c.hIconSm = (HICON)value;
    break;
  default:
    if (index < 0 || index > c->c.cbClsExtra - 4)
      return u32_fail(1413);
    w32_put32(c->extra + index, value);
  }
  if (index == -14 || index == -34) /* fx-exeicons: the class's windows show the new icon */
    for (UINT k = 0; k < U32_WINDOWS; k++)
      if (u32_windows[k].handle && u32_windows[k].cls == c && !u32_windows[k].parent)
        (void)u32_window_icon(&u32_windows[k]);
  return old;
}
uint16_t W32API GetWindowWord(HWND h, int n) {
  U32_GUARD;
  struct u32_window *w = u32_window(h);
  if (!w || n < 0 || n > w->cls->c.cbWndExtra - 2)
    return (uint16_t)GetWindowLongA(h, n);
  return w32_u16(w->extra + n);
}
uint16_t W32API SetWindowWord(HWND h, int n, uint16_t v) {
  U32_GUARD;
  struct u32_window *w = u32_window(h);
  if (!w || n < 0 || n > w->cls->c.cbWndExtra - 2)
    return (uint16_t)SetWindowLongA(h, n, v);
  uint16_t old = w32_u16(w->extra + n);
  w32_put16(w->extra + n, v);
  return old;
}
/* The stored title; GetWindowText sends WM_GETTEXT to the process's own
 * windows (controls keep their text), DefWindowProc reads this. */
static int title_length(HWND h) {
  struct u32_window *w = u32_window(h);
  if (w)
    return w32_strlen(w->title);
  char t[256];
  struct w32r_window v;
  return u32_directory_window(h, &v, t) ? w32_strlen(t) : 0;
}
static int title_copy(HWND h, char *out, int n);
int W32API GetWindowTextLengthA(HWND h) {
  U32_GUARD;
  if (u32_window(h) && u32_window(h)->pid == u32_pid()) /* fx-wormsauto: see GetWindowTextA */
    return (int)SendMessageA(h, WM_GETTEXTLENGTH, 0, 0);
  return title_length(h);
}
int W32API GetWindowTextA(HWND h, char *out, int n) {
  U32_GUARD;
  if (!out || n <= 0)
    return 0;
  /* fx-wormsauto: "If the target window is owned by the current process,
   * GetWindowText causes a WM_GETTEXT message to be sent ... If the target
   * window is owned by another process ... GetWindowText retrieves the
   * window text" without a message (Microsoft Learn, GetWindowTextA; Wine
   * 10.0 user32/win.c GetWindowTextA uses the server's text for other
   * processes), so a hung or busy program never blocks the caller. */
  struct u32_window *w = u32_window(h);
  if (w && w->pid == u32_pid()) {
    out[0] = 0;
    return (int)SendMessageA(h, WM_GETTEXT, (WPARAM)n, (LPARAM)out);
  }
  return title_copy(h, out, n);
}
static int title_copy(HWND h, char *out, int n) {
  if (!out || n <= 0)
    return 0;
  struct u32_window *w = u32_window(h);
  char title[256];
  struct w32r_window v;
  const char *s = w ? w->title : title;
  if (!w && !u32_directory_window(h, &v, title))
    return 0;
  UINT count = w32_strlen(s);
  if (count >= (UINT)n)
    count = n - 1;
  w32_copy(out, s, count);
  out[count] = 0;
  return count;
}
BOOL W32API SetWindowTextA(HWND h, const char *text) {
  U32_GUARD;
  return !!SendMessageA(h, WM_SETTEXT, 0, (LPARAM)(text ? text : ""));
}
int W32API GetClassNameA(HWND h, char *out, int n) {
  U32_GUARD;
  if (!out || n <= 0)
    return 0;
  if (h == U32_DESKTOP) {
    static const char desktop[] = "#32769";
    int k = 0;
    for (; desktop[k] && k + 1 < n; k++)
      out[k] = desktop[k];
    out[k] = 0;
    return k;
  }
  struct u32_window *w = u32_window(h);
  if (w) {
    UINT len = w32_strlen(w->cls->name);
    if (len >= (UINT)n)
      len = n - 1;
    w32_copy(out, w->cls->name, len);
    out[len] = 0;
    return len;
  }
  struct w32r_reply reply;
  char name[1021];
  if (!u32_directory(W32R_WINDOW_CLASS, h, 0, 0, 0, "", 0, 0, &reply, name,
                     sizeof(name)))
    return 0;
  UINT at = 0;
  const uint8_t *p = (void *)name;
  while (*p && at + 1 < (UINT)n) {
    unsigned c = *p++;
    if (c >= 0xe0) {
      c &= 15;
      c = (c << 6) | (*p++ & 63);
      c = (c << 6) | (*p++ & 63);
    } else if (c >= 0xc0) {
      c &= 31;
      c = (c << 6) | (*p++ & 63);
    }
    out[at++] = u32_ansi(c);
  }
  out[at] = 0;
  return at;
}
/* RealGetWindowClass (Windows 98 USER, Microsoft "RealGetWindowClassA";
 * Wine 10.0 dlls/user32/class.c): the class name; USER's controls are their
 * own base classes, so it equals GetClassName. */
UINT W32API RealGetWindowClassA(HWND h, char *out, UINT n) {
  U32_GUARD;
  return (UINT)GetClassNameA(h, out, (int)n);
}
DWORD W32API GetWindowThreadProcessId(HWND h, DWORD *pid) {
  U32_GUARD;
  struct u32_window *w = u32_window(h);
  struct w32r_window v;
  if (w) {
    if (pid)
      *pid = w->pid;
    return w->tid;
  }
  if (!u32_directory_window(h, &v, 0))
    return 0;
  if (pid)
    *pid = v.pid;
  return v.tid;
}
static UINT list(HWND p, HWND out[U32_WINDOWS], BOOL descendants) {
  UINT n = 0;
  for (UINT i = 0; i < U32_WINDOWS; i++) {
    struct u32_window *w = &u32_windows[i];
    if (w->handle && u32_root(w) && (descendants ? IsChild(p, w->handle) : w->parent == p))
      out[n++] = w->handle;
  }
  for (UINT i = 0; i < n; i++)
    for (UINT j = i + 1; j < n; j++) {
      struct u32_window *a = u32_window(out[i]), *b = u32_window(out[j]);
      BOOL atop = !!(a->exstyle & WS_EX_TOPMOST),
           btop = !!(b->exstyle & WS_EX_TOPMOST);
      if (btop > atop || (btop == atop && b->z > a->z)) {
        HWND h = out[i];
        out[i] = out[j];
        out[j] = h;
      }
    }
  return n;
}
UINT u32_children_local(HWND parent, HWND *out) { return list(parent, out, 0); }
/* fx-xprocwin: the windows of PARENT's tree (U32_TREE_DESCENDANTS: every
 * descendant) from the window server in one W32R_WINDOW_CHILDREN request
 * (Wine 10.0 list_window_children), this process's in its USER's stacking
 * order when PARENT is the desktop or one of its windows: handles, and the
 * thread of every other process's window (0 for this process's) so the
 * enumeration asks the server nothing more. UINT32_MAX when the server
 * cannot be read. */
static UINT tree_list(HWND parent, UINT flags, HWND *hs, DWORD *tids, UINT cap) {
  struct u32_tree t;
  if (!u32_tree_read(parent, flags, &t))
    return UINT32_MAX;
  if (!(flags & U32_TREE_DESCENDANTS) && (!parent || u32_window(parent))) {
    HWND *local = u32_alloc(U32_WINDOWS * sizeof(*local));
    if (local) {
      u32_tree_local_order(&t, local, list(parent, local, 0));
      u32_free(local);
    }
  }
  UINT n = 0;
  for (UINT i = 0; i < t.count && n < cap; i++) {
    HWND h = u32_hwnd_of(t.items[i].v.hwnd);
    if (!h)
      continue;
    hs[n] = h;
    if (tids)
      tids[n] = u32_window(h) ? 0 : t.items[i].v.tid;
    n++;
  }
  u32_tree_free(&t);
  return n;
}
/* fx-winpos: the top-level windows in the order EnumWindows reports them
 * (Microsoft Learn, EnumWindows: top to bottom of the Z order; Wine 10.0
 * server/window.c get_window_list). The window directory lists every
 * process's windows; the places this process's own windows take in that
 * list are filled with them in this USER's stacking order, topmost first.
 * UINT32_MAX when the directory cannot be read. fx-wormsauto: a window is
 * listed once (u32_tree_local_order drops a record of this process that
 * USER no longer keeps at top level). */
static UINT top_level_threads(HWND *hs, DWORD *tids) { return tree_list(0, 0, hs, tids, 4096); }
static UINT top_level(HWND *hs) { return top_level_threads(hs, 0); }
/* fx-sshchk round 6: the windows HWND_BROADCAST reaches (Microsoft Learn,
 * SendMessage: "all top-level windows in the system, including disabled or
 * invisible unowned windows, overlapped windows, and pop-up windows; but the
 * message is not sent to child windows"; Wine 10.0 win32u/message.c
 * broadcast_message lists the desktop's children): every process's
 * top-level windows from the window directory in EnumWindows order, plus
 * any top-level window of this process the directory does not list yet. A
 * U32 heap array (free with u32_free) of *count windows; NULL when it
 * cannot be allocated. Without a directory, this process's windows only. */
HWND *u32_broadcast_targets(UINT *count) {
  *count = 0;
  HWND *hs = u32_alloc(4096 * sizeof(*hs));
  if (!hs)
    return 0;
  UINT n = top_level(hs);
  if (n == UINT32_MAX)
    n = 0;
  for (UINT i = 0; i < U32_WINDOWS && n < 4096; i++) {
    struct u32_window *w = &u32_windows[i];
    if (!w->handle || w->parent || !u32_root(w))
      continue;
    BOOL seen = 0;
    for (UINT j = 0; j < n && !seen; j++)
      seen = hs[j] == w->handle;
    if (!seen)
      hs[n++] = w->handle;
  }
  *count = n;
  return hs;
}
/* Each listed window that still exists goes to PROC until it returns
 * FALSE; RESULT is what an empty list returns (Wine 10.0 user32/win.c
 * enum_windows: TRUE for EnumWindows and EnumThreadWindows, FALSE for
 * EnumChildWindows). TID, when nonzero, keeps that thread's windows.
 * fx-xprocwin: TIDS (optional) gives the thread of another process's
 * window, listed a moment ago by the window server: it is reported without
 * one more request each (a window of this process is checked here). */
static BOOL enumerate_list(const HWND *hs, const DWORD *tids, UINT n, DWORD tid, WNDENUMPROC proc,
                           LPARAM l, BOOL result) {
  for (UINT i = 0; i < n; i++) {
    struct u32_window *w = u32_window(hs[i]);
    BOOL foreign = !w && tids && tids[i];
    if (!w && !foreign && !IsWindow(hs[i]))
      continue;
    if (tid && (w ? w->tid : foreign ? tids[i] : GetWindowThreadProcessId(hs[i], 0)) != tid)
      continue;
    UINT saved = u32_suspend();
    result = proc(hs[i], l) != 0;
    u32_resume(saved);
    if (!result)
      break;
  }
  return result;
}
BOOL W32API EnumWindows(WNDENUMPROC proc, LPARAM l) {
  U32_GUARD;
  if (!proc)
    return u32_fail(87);
  HWND *hs = u32_alloc(4096 * (sizeof(*hs) + sizeof(DWORD)));
  if (!hs)
    return 0;
  DWORD *tids = (DWORD *)(hs + 4096);
  UINT n = top_level_threads(hs, tids);
  BOOL ok = n != UINT32_MAX && enumerate_list(hs, tids, n, 0, proc, l, 1);
  u32_free(hs);
  return ok;
}
/* fx-wormsw16: AnyPopup, TRUE when a visible top-level window has an owner
 * (Wine 10.0 user32/win.c AnyPopup over WIN_ListChildren(GetDesktopWindow())).
 * Win16 USER.52 binds here as Wine's user.exe16 AnyPopup16 does. */
BOOL W32API AnyPopup(void) {
  U32_GUARD;
  HWND *hs = u32_alloc(4096 * sizeof(*hs));
  if (!hs)
    return 0;
  UINT n = top_level(hs);
  BOOL found = 0;
  for (UINT i = 0; n != UINT32_MAX && i < n && !found; i++)
    found = IsWindowVisible(hs[i]) && GetWindow(hs[i], 4 /* GW_OWNER */);
  u32_free(hs);
  return found;
}
/* fx-winpos: EnumThreadWindows, the top-level windows of one thread in
 * the order of EnumWindows (Microsoft Learn, EnumThreadWindows; Wine 10.0
 * user32/win.c; Wine's user32 conformance test win.c test_enum_thread_windows:
 * TRUE when every callback returned TRUE, also with no window). */
BOOL W32API EnumThreadWindows(DWORD tid, WNDENUMPROC proc, LPARAM l) {
  U32_GUARD;
  if (!proc)
    return u32_fail(87);
  HWND *hs = u32_alloc(4096 * (sizeof(*hs) + sizeof(DWORD)));
  if (!hs)
    return 0;
  DWORD *tids = (DWORD *)(hs + 4096);
  UINT n = top_level_threads(hs, tids);
  BOOL ok = n != UINT32_MAX && enumerate_list(hs, tids, n, tid, proc, l, 1);
  u32_free(hs);
  return ok;
}
/* The descendants of PARENT depth first, each level in its stacking order
 * (a child, then its own children, then the next sibling: Wine 10.0
 * server/window.c get_window_list with children). */
static UINT descendants(HWND parent, HWND *out, UINT n, UINT depth) {
  HWND level[U32_WINDOWS];
  UINT count = list(parent, level, 0);
  for (UINT i = 0; i < count && n < 4096; i++) {
    out[n++] = level[i];
    if (depth < U32_WINDOWS)
      n = descendants(level[i], out, n, depth + 1);
  }
  return n;
}
BOOL W32API EnumChildWindows(HWND parent, WNDENUMPROC proc, LPARAM l) {
  U32_GUARD;
  if (!proc)
    return u32_fail(87);
  if (parent == U32_DESKTOP || !parent)
    return EnumWindows(proc, l);
  HWND *hs = u32_alloc(4096 * (sizeof(*hs) + sizeof(DWORD)));
  if (!hs)
    return 0;
  DWORD *tids = (DWORD *)(hs + 4096);
  BOOL ok;
  if (u32_window(parent))
    ok = enumerate_list(hs, 0, descendants(parent, hs, 0, 0), 0, proc, l, 0);
  else {
    /* fx-xprocwin: another process's window: its descendants depth first,
     * each level in its stacking order, from the window server. */
    UINT n = tree_list(parent, U32_TREE_DESCENDANTS, hs, tids, 4096);
    ok = n != UINT32_MAX && enumerate_list(hs, tids, n, 0, proc, l, 0);
  }
  u32_free(hs);
  return ok;
}
/* fx-xprocwin: FindWindowEx over the window server's tree (one request:
 * the children of PARENT with their class names and texts, Wine 10.0
 * NtUserFindWindowEx over list_window_children). PARENT NULL or the
 * desktop: the top-level windows; HWND_MESSAGE: the message-only windows.
 * This process's windows answer with USER's own text and class. */
HWND W32API FindWindowExA(HWND parent, HWND after, const char *klass,
                          const char *title) {
  U32_GUARD;
  if (parent == U32_DESKTOP)
    parent = 0;
  struct u32_tree t;
  if (!u32_tree_read(parent, 0, &t))
    return 0;
  if (!parent || u32_window(parent)) {
    HWND *local = u32_alloc(U32_WINDOWS * sizeof(*local));
    if (local) {
      u32_tree_local_order(&t, local, list(parent, local, 0));
      u32_free(local);
    }
  }
  BOOL skip = !!after;
  HWND result = 0;
  char *text = u32_alloc(512);
  for (UINT i = 0; text && i < t.count && !result; i++) {
    const struct u32_tree_item *item = &t.items[i];
    HWND h = u32_hwnd_of(item->v.hwnd);
    if (skip) {
      if (h == after)
        skip = 0;
      continue;
    }
    if (title && !equal(u32_tree_title(item, text, 256), title))
      continue;
    if (klass) {
      if (atom_name(klass)) {
        if (item->v.class_atom != (uintptr_t)klass)
          continue;
      } else if (!equal(u32_tree_class(item, text + 256, 256), klass))
        continue;
    }
    result = h;
  }
  u32_free(text);
  u32_tree_free(&t);
  return result;
}
HWND W32API FindWindowA(const char *c, const char *t) {
  U32_GUARD;
  return FindWindowExA(0, 0, c, t);
}
/* fx-wormsauto: the top-level windows are the desktop's children for every
 * process, in the EnumWindows order (top_level). GW_HWNDFIRST, LAST, NEXT
 * and PREV of a top-level window and GW_CHILD of the desktop walk that one
 * list, whichever process owns the window (Microsoft Learn, GetWindow:
 * "the window at the top of the Z order" among windows "of the same type";
 * Wine 10.0 win32u/window.c get_window_relative asks the server's tree,
 * which holds every process's windows). Before, the walk saw only this
 * process's windows, so the Visual Basic runtime's AppActivate
 * (MSVBVM50 rtcAppActivate: GetWindow(GetDesktopWindow(), GW_CHILD), then
 * GW_HWNDNEXT and GetWindowText) never found another program's window: the
 * second instance of the Worms Armageddon CD autorun said "Switching to
 * existing Setup" and switched to nothing. fx-xprocwin: the children of
 * another process's window walk its tree the same way. */
static HWND sibling_step(HWND parent, HWND h, UINT cmd) {
  HWND *hs = u32_alloc(4096 * sizeof(*hs));
  if (!hs)
    return 0;
  UINT n = tree_list(parent, 0, hs, 0, 4096);
  HWND result = 0;
  if (n != UINT32_MAX && n) {
    if (cmd == 0)
      result = hs[0];
    else if (cmd == 1)
      result = hs[n - 1];
    else
      for (UINT i = 0; i < n; i++)
        if (hs[i] == h) {
          if (cmd == 2 && i + 1 < n)
            result = hs[i + 1];
          if (cmd == 3 && i)
            result = hs[i - 1];
          break;
        }
  }
  u32_free(hs);
  return result;
}
static HWND top_level_step(HWND h, UINT cmd) { return sibling_step(0, h, cmd); }
HWND W32API GetTopWindow(HWND p) {
  U32_GUARD;
  if (p == U32_DESKTOP)
    p = 0;
  if (!p)
    return top_level_step(0, 0);
  if (!u32_window(p)) /* fx-xprocwin: another process's window */
    return IsWindow(p) ? sibling_step(p, 0, 0) : (u32_fail(1400), (HWND)0);
  HWND hs[U32_WINDOWS];
  return list(p, hs, 0) ? hs[0] : 0;
}
HWND W32API GetWindow(HWND h, UINT cmd) {
  U32_GUARD;
  if (h == U32_DESKTOP)
    return cmd == 5 ? GetTopWindow(0) : 0; /* GW_CHILD: the top window */
  struct u32_window *w = u32_window(h);
  if (!w) {
    /* fx-wormsauto: another process's window, from the window directory. */
    struct w32r_window v;
    if (!u32_directory_window(h, &v, 0))
      return u32_fail(1400), (HWND)0;
    if (cmd == 4) /* GW_OWNER: the owner its USER published */
      return u32_hwnd_of(v.owner);
    if (cmd == 5) /* GW_CHILD: its first child in its stacking order */
      return sibling_step(h, 0, 0);
    if (cmd <= 3) /* fx-xprocwin: its siblings, in their stacking order */
      return v.parent == U32_PTR(U32_MESSAGE) ? 0 : sibling_step(u32_hwnd_of(v.parent), h, cmd);
    return 0;
  }
  if (cmd == 4)
    return w->owner;
  if (cmd == 5)
    return GetTopWindow(h);
  if (!w->parent && cmd <= 3)
    return top_level_step(h, cmd);
  HWND hs[U32_WINDOWS];
  UINT n = list(w->parent, hs, 0);
  if (!n)
    return 0;
  if (cmd == 0)
    return hs[0];
  if (cmd == 1)
    return hs[n - 1];
  for (UINT i = 0; i < n; i++)
    if (hs[i] == h) {
      if (cmd == 2 && i + 1 < n)
        return hs[i + 1];
      if (cmd == 3 && i)
        return hs[i - 1];
    }
  return 0;
}
HWND W32API GetLastActivePopup(HWND h) {
  U32_GUARD;
  /* fx-xprocwin round 2: the window it owns that was activated last (Wine
   * 10.0 server/window.c last_active, set for the activated window and each
   * of its owners); another process's window from the window server. */
  struct u32_window *w = u32_window(h);
  if (!w) {
    struct w32r_window v;
    return u32_foreign(h, &v) ? u32_foreign_last_active(h, &v) : h;
  }
  if (w->last_active && w->last_active != h && u32_window(w->last_active))
    return w->last_active;
  for (UINT i = 0; i < U32_WINDOWS; i++)
    if (u32_windows[i].owner == h && u32_windows[i].handle == u32_foreground)
      return u32_foreground;
  return h;
}
BOOL W32API BringWindowToTop(HWND h) {
  U32_GUARD;
  return SetWindowPos(h, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
}
BOOL W32API ShowOwnedPopups(HWND h, BOOL show) {
  U32_GUARD;
  for (UINT i = 0; i < U32_WINDOWS; i++)
    if (u32_windows[i].handle && u32_windows[i].owner == h)
      ShowWindow(u32_windows[i].handle, show ? 8 : 0);
  return 1;
}
/* fx-bc-w32q round 5: a window property is named by a global atom (Microsoft
 * Learn, SetProp: "a null-terminated string or an atom that identifies a
 * string ... a global atom created by a previous call to GlobalAddAtom";
 * Wine 10.0 server/window.c set_property adds the global atom of a string
 * name, get_property finds it, remove_property and destroy_properties
 * release it). A property set with the atom answers to the atom's string
 * and the reverse: comctl32's SetWindowSubclass stores its data under
 * GlobalAddAtomW("CC32SubclassInfo") and programs read it with
 * GetProp(hwnd, "CC32SubclassInfo"). A string-named property keeps its name
 * too, so a lookup by the same string costs no atom request. */
static ATOM property_atom(const char *n, UINT op) {
  struct w32r_reply r;
  return u32_directory(op, 0, 0, 0, 0, n, 0, 0, &r, 0, 0) ? (ATOM)r.key : 0;
}
static void property_release(struct u32_prop *p) {
  if (p->name && p->atom >= 0xc000) {
    struct w32r_reply r;
    u32_directory(W32R_ATOM_DELETE, (HWND)(uintptr_t)p->atom, 0, 0, 0, "", 0, 0, &r, 0, 0);
  }
  u32_free(p->name);
  u32_free(p);
}
static struct u32_prop **property(struct u32_window *w, const char *n) {
  struct u32_prop **p = &w->props;
  if (atom_name(n)) {
    while (*p && (*p)->atom != (ATOM)(uintptr_t)n)
      p = &(*p)->next;
    return p;
  }
  BOOL nameless = 0;
  while (*p && (!(*p)->name || !equal((*p)->name, n))) {
    nameless |= !(*p)->name;
    p = &(*p)->next;
  }
  ATOM a;
  if (*p || !nameless || !(a = property_atom(n, W32R_ATOM_FIND)))
    return p;
  for (p = &w->props; *p && (*p)->atom != a;)
    p = &(*p)->next;
  return p;
}
BOOL W32API SetPropA(HWND h, const char *name, HANDLE value) {
  U32_GUARD;
  struct u32_window *w = u32_window(h);
  if (!w || !name)
    return u32_fail(1400);
  struct u32_prop **at = property(w, name);
  if (!*at) {
    struct u32_prop *p = u32_alloc(sizeof(*p));
    if (!p)
      return 0;
    if (atom_name(name))
      p->atom = (ATOM)(uintptr_t)name;
    else {
      DWORD n = w32_strlen(name);
      if (n > 255) {
        u32_free(p);
        return u32_fail(87);
      }
      p->name = u32_alloc(n + 1);
      if (!p->name) {
        u32_free(p);
        return 0;
      }
      w32_copy(p->name, name, n + 1);
      p->atom = property_atom(name, W32R_ATOM_ADD);
    }
    *at = p;
  }
  (*at)->value = value;
  return 1;
}
HANDLE W32API GetPropA(HWND h, const char *name) {
  U32_GUARD;
  struct u32_window *w = u32_window(h);
  if (!w || !name)
    return 0;
  struct u32_prop *p = *property(w, name);
  return p ? p->value : 0;
}
HANDLE W32API RemovePropA(HWND h, const char *name) {
  U32_GUARD;
  struct u32_window *w = u32_window(h);
  if (!w || !name)
    return 0;
  struct u32_prop **at = property(w, name), *p = *at;
  if (!p)
    return 0;
  HANDLE value = p->value;
  *at = p->next;
  property_release(p);
  return value;
}
static BOOL store_window_text(HWND h, const char *text, BOOL notify) {
  struct u32_window *w = u32_window(h);
  if (!w || w32_strlen(text ? text : "") > 255)
    return u32_fail(87);
  char old[256];
  w32_copy(old, w->title, 256);
  w32_copy(w->title, text ? text : "", w32_strlen(text ? text : "") + 1);
  if (!u32_sync_window(w)) {
    w32_copy(w->title, old, 256);
    return 0;
  }
  if (notify && w->parent && (w->style & WS_CAPTION) == WS_CAPTION && IsWindowVisible(h))
    u32_paint_frame(h); /* fx-mdi: a child's caption shows its title */
  if (notify) u32_winevent(0x800C /* EVENT_OBJECT_NAMECHANGE */, h, 0);
  if (!(w = u32_window(h)))
    return 1;
  if (w->wire) {
    uint8_t b[68];
    UINT n = u32_utf8((char *)b + 4, 64, w->title);
    desk_put32(b, n);
    return u32_wire(w, DESK_SET_TITLE, b, n + 4, -1);
  }
  return 1;
}
LRESULT W32API DefWindowProcA(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
  U32_GUARD;
  struct u32_window *w = u32_window(h);
  /* fx-wormsplay: a disabled window carries out no system command (Wine
   * 10.0 dlls/win32u/defwnd.c handle_sys_command: "if (!is_window_enabled(
   * hwnd)) return 0;" before the WH_CBT hook). A modal loop disables its
   * owner (EnableWindow(FALSE), MFC CDialog::DoModal); the desktop's close
   * request reaching that owner is SC_CLOSE posted to it, and the owner
   * survives as on Windows 98. Trial upd12q: Worms Armageddon's WAGame frame,
   * disabled under its front-end dialog, was destroyed by the desktop's
   * SC_CLOSE, MFC deleted its CWnd, and wa.exe 483479h called through the
   * freed object (crash at 6FD1019Ah). */
  if (msg == WM_SYSCOMMAND && w && !IsWindowEnabled(h))
    return 0;
  /* fx-hlrun: WH_CBT HCBT_SYSCOMMAND; a nonzero result skips the command. */
  if (msg == WM_SYSCOMMAND && u32_hooks(5, 8 /* HCBT_SYSCOMMAND */, wp, lp))
    return 0;
  BOOL classic = 0;
  LRESULT result = u32_classic_default(h, msg, wp, lp, &classic);
  if (classic)
    return result;
  switch (msg) {
  case 0x1fu: /* WM_CANCELMODE: default processing also handles synchronous sends. */
    u32_menu_cancel(h);
    if (GetCapture() == h)
      ReleaseCapture();
    return 0;
  case WM_DESTROYCLIPBOARD:
    u32_clipboard_owned_clear();
    return 0;
  case 0x11:  /* WM_QUERYENDSESSION */
  case 0x218: /* G11 WM_POWERBROADCAST: TRUE, a query is granted */
  case WM_QUERYOPEN: /* fx-winpos: a minimized window may be restored */
    return 1;
  case WM_NCCREATE:
    if (!lp) return 0;
    store_window_text(h, ((CREATESTRUCTA *)lp)->lpszName, 0);
    return 1;
  /* fx-winpos (Microsoft Learn, WM_WINDOWPOSCHANGING, WM_WINDOWPOSCHANGED,
   * WM_NCCALCSIZE; Wine 10.0 win32u/defwnd.c handle_window_pos_changing,
   * handle_window_pos_changed): a sizable or overlapped window is held to
   * its WM_GETMINMAXINFO tracking sizes (the smallest one not while
   * minimized); WM_WINDOWPOSCHANGED becomes WM_MOVE with the client origin
   * unless the client area kept its place, and WM_SIZE with the client size
   * and the state unless it kept its size and the state did not change; the
   * client area is the window rectangle without the frame and USER's bands
   * (menu bar, scroll bars). */
  case WM_WINDOWPOSCHANGING: {
    WINDOWPOS *pos = (WINDOWPOS *)lp;
    if (!w || !pos || (pos->flags & SWP_NOSIZE) ||
        (!(w->style & WS_THICKFRAME) && (w->style & (WS_POPUP | WS_CHILD))))
      return 0;
    MINMAXINFO mmi;
    u32_minmax(w, &mmi, 0);
    if (pos->cx > mmi.ptMaxTrackSize.x)
      pos->cx = mmi.ptMaxTrackSize.x;
    if (pos->cy > mmi.ptMaxTrackSize.y)
      pos->cy = mmi.ptMaxTrackSize.y;
    if ((w = u32_window(h)) && !(w->style & WS_MINIMIZE)) {
      if (pos->cx < mmi.ptMinTrackSize.x)
        pos->cx = mmi.ptMinTrackSize.x;
      if (pos->cy < mmi.ptMinTrackSize.y)
        pos->cy = mmi.ptMinTrackSize.y;
    }
    return 0;
  }
  case WM_WINDOWPOSCHANGED: {
    const WINDOWPOS *pos = (const WINDOWPOS *)lp;
    if (!w || !pos)
      return 0;
    UINT flags = pos->flags;
    RECT c = u32_client_in_parent(w);
    if (!(flags & SWP_NOCLIENTMOVE))
      u32_invoke(h, WM_MOVE, 0, (uint16_t)c.left | ((uint32_t)(uint16_t)c.top << 16));
    if ((w = u32_window(h)) && (!(flags & SWP_NOCLIENTSIZE) || (flags & SWP_STATECHANGED))) {
      w->need_size = 0; /* fx-mdi: the size messages of the first show are delivered */
      if (w->style & WS_MINIMIZE)
        u32_invoke(h, WM_SIZE, SIZE_MINIMIZED, 0);
      else
        u32_invoke(h, WM_SIZE, w->style & WS_MAXIMIZE ? SIZE_MAXIMIZED : SIZE_RESTORED,
                   (uint16_t)(c.right - c.left) | ((uint32_t)(uint16_t)(c.bottom - c.top) << 16));
    }
    return 0;
  }
  case WM_NCCALCSIZE: {
    RECT *r = !lp ? 0 : wp ? &((NCCALCSIZE_PARAMS *)lp)->rgrc[0] : (RECT *)lp;
    if (!w || !r)
      return 0;
    int bx, by, top, right, bottom;
    u32_frame(w->style, w->exstyle, &bx, &by);
    u32_nonclient_size(w, r->right - r->left, r->bottom - r->top, &top, &right, &bottom);
    r->left += bx;
    r->top += by + top;
    r->right -= bx + right;
    r->bottom -= bx + bottom;
    if (r->right < r->left)
      r->right = r->left;
    if (r->bottom < r->top)
      r->bottom = r->top;
    return 0;
  }
  case WM_CLOSE:
    return DestroyWindow(h), 0;
  case WM_PAINT: {
    PAINTSTRUCT ps;
    if (BeginPaint(h, &ps))
      EndPaint(h, &ps);
    return 0;
  }
  case 0x0085: /* WM_NCPAINT */
    /* fx-bc-w32q round 6: the frame USER draws (child borders, edges and
     * captions; menu bars and scroll bars), only on WM_NCPAINT, so a
     * window procedure that answers it itself owns its frame, as on
     * Windows (Wine 10.0 win32u/defwnd.c WM_NCPAINT: nc_paint). */
    if (w && IsWindowVisible(h) && !IsIconic(h))
      u32_paint_frame_region(h, (HRGN)wp);
    return 0;
  case 0x0088: /* WM_SYNCPAINT: erase what is pending now (Wine 10.0 defwnd.c) */
    RedrawWindow(h, 0, 0, 0x200 /* RDW_ERASENOW */ | 4 /* RDW_ERASE */ | 0x80 /* RDW_ALLCHILDREN */);
    return 0;
  case WM_ERASEBKGND:
    if (w && w->cls->c.hbrBackground && u32_gdi && u32_gdi->fill) {
      RECT r;
      GetClientRect(h, &r);
      return u32_gdi->fill((HDC)wp, &r, w->cls->c.hbrBackground);
    }
    return 0;
  /* fx-bc-w32q round 5: an activated window that is not minimized takes
   * the keyboard focus here (Microsoft Learn, WM_ACTIVATE: "If the window
   * is being activated and is not minimized, the DefWindowProc function
   * sets the keyboard focus to the window"; Wine 10.0 win32u/defwnd.c
   * WM_ACTIVATE). The Windows-recorded sequences show that WM_SETFOCUS
   * from DefWindowProc (comctl32 monthcal create_parent_window_seq). */
  case WM_ACTIVATE:
    if ((wp & 0xffff) != 0 /* WA_INACTIVE */ && !IsIconic(h))
      SetFocus(h);
    return 0;
  case WM_NCACTIVATE:
    /* fx-mdi: the caption state; USER draws the captions of child windows
     * (an MDI child is active independently of its frame). TRUE lets the
     * change proceed. */
    if (w) {
      w->nc_active = !!wp;
      if (w->parent && (w->style & WS_CAPTION) == WS_CAPTION && IsWindowVisible(h))
        u32_paint_frame(h);
    }
    return 1;
  case WM_SETREDRAW:
    /* fx-bc-w32q round 5: redraw off makes the window invisible without
     * hiding it (no message, the desktop keeps its last frame) and drops
     * what was pending; redraw on makes it visible again (Wine 10.0
     * win32u/defwnd.c WM_SETREDRAW: set_window_style WS_VISIBLE, and
     * RDW_ALLCHILDREN | RDW_VALIDATE first when turned off; Wine's riched20
     * editor test "redraw is disabled by making the window invisible").
     * Enabling redraw also sets WS_VISIBLE on an originally hidden window.
     * USER still repaints the window when redraw comes back on. */
    if (w) {
      if (!wp && (w->style & WS_VISIBLE)) {
        RedrawWindow(h, 0, 0, 0x0008 /* RDW_VALIDATE */ | 0x0080 /* RDW_ALLCHILDREN */);
        if ((w = u32_window(h))) {
          w->style &= ~WS_VISIBLE;
          u32_paint_hidden(w);
          w->redraw_hid = 1;
          u32_sync_window(w);
        }
      } else if (wp) {
        BOOL show = !w->redraw_hid && !(w->style & WS_VISIBLE);
        w->style |= WS_VISIBLE;
        w->redraw_hid = 0;
        u32_sync_window(w);
        /* A previously hidden top-level window must also become visible
         * to the compositor, without ShowWindow's activation/messages. */
        if (show && (w = u32_window(h)) && !w->parent)
          u32_place(w);
      }
      if (!(w = u32_window(h)))
        return 0;
      w->redraw = !!wp;
      if (wp)
        u32_invalidate_frame(h); /* fx-bc-w32q round 6: what changed meanwhile, frame too */
      u32_mark();
    }
    return 0;
  case 0x0080: { /* WM_SETICON: ICON_SMALL 0, ICON_BIG 1; the previous icon */
    if (!w || wp > 1)
      return 0;
    HICON old = wp ? w->icon_big : w->icon_small;
    if (wp)
      w->icon_big = (HICON)lp;
    else
      w->icon_small = (HICON)lp;
    (void)u32_window_icon(w);
    return (LRESULT)old;
  }
  case 0x007f: /* WM_GETICON: ICON_SMALL2 2 is the small icon or the one made from the big */
    if (!w)
      return 0;
    return (LRESULT)(wp == 1 ? w->icon_big : wp == 0 ? w->icon_small : wp == 2 ? (w->icon_small ? w->icon_small : w->icon_big) : 0);
  case WM_GETTEXT:
    return title_copy(h, (char *)lp, (int)wp);
  case WM_GETTEXTLENGTH:
    return title_length(h);
  case WM_SETTEXT:
    if (!lp) return u32_fail(87);
    return store_window_text(h, (const char *)lp, 1);
  case 0x0055: /* WM_NOTIFYFORMAT: Windows 95/98 and Wine 10.0 win32u/defwnd.c
                * answer NFR_UNICODE (2) for a Unicode window, NFR_ANSI (1)
                * otherwise; common controls convert WM_NOTIFY text by it. */
    return IsWindowUnicode(h) ? 2 : 1;
  case WM_SETCURSOR:
    if (u32_help_mode()) {
      SetCursor((HCURSOR)(uintptr_t)32651u);   /* G15: What's This? keeps the help arrow over every window */
      return 1;
    }
    if (w && w->parent && SendMessageA(w->parent, WM_SETCURSOR, wp, lp))
      return 1;
    if ((HWND)wp != h) return 0; /* a parent's default does not claim its child's cursor */
    SetCursor((int16_t)lp == HTCLIENT && w && w->cls->c.hCursor
                  ? w->cls->c.hCursor : (HCURSOR)(uintptr_t)32512u);
    return 1;
  case WM_SYSCOMMAND:
    switch (wp & 0xfff0) {
    case SC_SCREENSAVE:
      u32_saver_command(SC_SCREENSAVE,-1);
      break;
    case SC_MONITORPOWER:
      u32_saver_command(SC_MONITORPOWER,(int)lp);
      break;
    case 0xf060:
      SendMessageA(h, WM_CLOSE, 0, 0);
      break;
    case 0xf020:
      ShowWindow(h, 6);
      break;
    case 0xf120:
      ShowWindow(h, 9);
      break;
    case 0xf030:
      ShowWindow(h, 3);
      break;
    }
    return 0;
  default:
    return 0;
  }
}

/* G15: the help topic number a window reports in HELPINFO.dwContextId
 * (SetWindowContextHelpId / GetWindowContextHelpId, user32 exports). */
BOOL W32API SetWindowContextHelpId(HWND h, DWORD id) {
  U32_GUARD;
  struct u32_window *w = u32_window(h);
  if (!w)
    return u32_fail(1400);
  w->help_id = id;
  return 1;
}
DWORD W32API GetWindowContextHelpId(HWND h) {
  U32_GUARD;
  struct u32_window *w = u32_window(h);
  if (!w) {
    u32_fail(1400);
    return 0;
  }
  return w->help_id;
}
