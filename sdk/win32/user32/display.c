/* Owner-thread v3 lease control; workers read value-only snapshots.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "internal.h"
#include <w32/services.h>
#include <ciuki/present_abi.h>
/* Startup/transition records only, never the per-frame cached lease path.
 * Preserve GetLastError: formatting/debug transport is not part of CDS. */
static void display_record(const char *phase, HWND hwnd, DWORD width, DWORD height,
                           DWORD bpp, LONG result, DWORD error) {
  extern int wsprintfA(char *, const char *, ...);
  DWORD saved=GetLastError();
  char line[240];
  wsprintfA(line,"[user32] display phase=%s hwnd=%u size=%ux%ux%u result=%d error=%u foreground=%u",
      phase,U32_PTR(hwnd),width,height,bpp,result,error,U32_PTR(GetForegroundWindow()));
#ifdef W32_HOST_MODEL
  const struct w32_services *s=w32_get_services ? w32_get_services() : 0;
  if (s && s->diagnostic) s->diagnostic(s->opaque,"info","user32.dll",line);
#else
  u32_backend.gate(CIUKI_SYS_DEBUG_WRITE,U32_PTR(line),w32_strlen(line),0);
#endif
  SetLastError(saved);
}
/* area3d round 2: one diagnostic line of another USER part (owner-drawn
 * controls, erase-time painting), through the same channel as the display
 * records above. */
void u32_debug_line(const char *line) {
  DWORD saved=GetLastError();
#ifdef W32_HOST_MODEL
  const struct w32_services *s=w32_get_services ? w32_get_services() : 0;
  if (s && s->diagnostic) s->diagnostic(s->opaque,"info","user32.dll",line);
#else
  u32_backend.gate(CIUKI_SYS_DEBUG_WRITE,U32_PTR(line),w32_strlen(line),0);
#endif
  SetLastError(saved);
}
#define DD_INVALID ((int32_t)0x80070057u)
#define DD_NOCLIP ((int32_t)0x887602cdu)
#define DD_MORE ((int32_t)0x887602b2u)
#define DD_EXCLUSIVE ((int32_t)0x887600e1u)
#define DD_UNSUPPORTED ((int32_t)0x80004001u)
/* Atomic scalars avoid C data races while a GUI writer replaces a snapshot.
 * A reader gives up after bounded retries, never waits for the GUI thread. */
struct cached {
  uintptr_t handle;
  DWORD seq, lease[DD_LEASE_WORDS], count, rects[U32_RECTS * 4];
};
static struct cached cached[U32_WINDOWS];
static struct {
  BOOL active, changing;
  DWORD width, height, bpp;
  HWND carrier;
} cds_mode;
/* fx-hltrain: the full-screen mode as one published word (bit 31 active,
 * bpp << 24, height << 12, width; every accepted mode is at most 2048 wide
 * and high), read by w32_user_display_mode without USER's lock. gdi32 and
 * opengl32 ask for it inside their own locks (ChoosePixelFormat and
 * DescribePixelFormat under GDI's): a query that took USER there inverted
 * the USER -> GDI order against any thread drawing from inside USER. Trial
 * upd13h, Half-Life's Training: the main thread in ChoosePixelFormat held
 * GDI and waited for USER ("warning check=user-lock-wait"), the launcher's
 * animation thread held USER and waited for GDI (kind=word in gdi32's
 * data), for 60 s until the owner ended the task. */
static volatile DWORD cds_published;
static void cds_publish(void) {
  __atomic_store_n(&cds_published, cds_mode.active ? 0x80000000u | (cds_mode.bpp & 0x7fu) << 24 |
      (cds_mode.height & 0xfffu) << 12 | (cds_mode.width & 0xfffu) : 0u, __ATOMIC_RELEASE);
}
static void release_window(struct u32_window *);
static void cds_release(void);
static BOOL subtract(struct u32_region *r, RECT cut) {
  struct u32_region out = {0};
  for (UINT i = 0; i < r->n; i++) {
    RECT a = r->r[i], x;
    if (!IntersectRect(&x, &a, &cut)) {
      if (out.n == U32_RECTS) return 0;
      out.r[out.n++] = a;
      continue;
    }
    RECT pieces[4] = {{a.left,a.top,a.right,x.top},{a.left,x.bottom,a.right,a.bottom},
                     {a.left,x.top,x.left,x.bottom},{x.right,x.top,a.right,x.bottom}};
    for (UINT k = 0; k < 4; k++) if (!IsRectEmpty(&pieces[k])) {
      if (out.n == U32_RECTS) return 0;
      out.r[out.n++] = pieces[k];
    }
  }
  *r = out; return 1;
}
static BOOL client_screen(struct u32_window *w, RECT *out) {
  RECT r = {0, 0, w->rect.right - w->rect.left, w->rect.bottom - w->rect.top};
  int bx, by;
  u32_frame(w->style, w->exstyle, &bx, &by);
  r.right -= 2 * bx;
  r.bottom -= by + bx;
  if (r.right < 0) r.right = 0;
  if (r.bottom < 0) r.bottom = 0;
  POINT o = u32_origin(w);
  OffsetRect(&r, o.x, o.y);
  *out = r;
  return !IsRectEmpty(&r);
}
/* Whether OWNER is W's owner, or its owner's owner, and so on. */
static BOOL owns(const struct u32_window *owner, const struct u32_window *w) {
  UINT depth = 0;
  for (struct u32_window *o = u32_window(w->owner); o && depth < U32_WINDOWS; o = u32_window(o->owner), depth++)
    if (o == owner)
      return 1;
  return 0;
}
/* fx-hlmenu3: whether top-level window Q is above top-level window W.
 * "An owned window is always above its owner in the z-order", and "All
 * topmost windows appear in the z-order before any non-topmost windows"
 * (Microsoft Learn, Window Features); then the order inside the band. The
 * owner rule comes first: a dialog owned by a WS_EX_TOPMOST frame is above
 * the frame whatever its own bit says (fx-wormsmatch, root_obscured). Every
 * question "what of W does Q cover" asks this one rule; the band-first
 * comparison alone made a TOPMOST launcher cover its own dialog (uncovered,
 * trial upd13q boot 147). */
static BOOL stacked_above(const struct u32_window *q, const struct u32_window *w) {
  if (owns(q, w))
    return 0;
  if (owns(w, q))
    return 1;
  BOOL top = !!(q->exstyle & WS_EX_TOPMOST), ours = !!(w->exstyle & WS_EX_TOPMOST);
  return top > ours || (top == ours && q->z > w->z);
}
/* Screen-coordinate visible client area of W: its client rectangle clipped
 * by every ancestor's client area and the screen, minus this process's
 * visible top-level windows above its root. Other processes' windows are
 * known only to the desktop compositor, which clips the published surface. */
static void visible_area(struct u32_window *w, struct u32_region *visible) {
  visible->n = 0;
  struct u32_window *root = u32_root(w);
  if (!w->handle || w->destroying || !root || root->destroying ||
      !IsWindowVisible(w->handle) || IsIconic(root->handle))
    return;
  RECT r, a, screen = {0, 0, u32_screen_w, u32_screen_h};
  if (!client_screen(w, &r) || !IntersectRect(&r, &r, &screen))
    return;
  UINT depth = 0;
  for (struct u32_window *p = u32_window(w->parent); p && depth < U32_WINDOWS;
       p = u32_window(p->parent), depth++)
    if (!client_screen(p, &a) || !IntersectRect(&r, &r, &a))
      return;
  visible->r[0] = r;
  visible->n = 1;
  for (UINT j = 0; j < U32_WINDOWS; j++) {
    struct u32_window *q = &u32_windows[j];
    if (q == root || !q->handle || q->parent || q->destroying ||
        !IsWindowVisible(q->handle) || IsIconic(q->handle))
      continue;
    if (!stacked_above(q, root)) /* fx-hlmenu3 */
      continue;
    if (!subtract(visible, q->rect)) {
      visible->n = 0;
      return;
    }
  }
}
/* fx-wormsmatch: whether nothing of W's top-level window can be seen, so
 * Windows 98 gives W no update region and no WM_PAINT. Windows clips a
 * window's update region to its visible region, and a top-level window's
 * visible region excludes the visible top-level windows above it and what
 * lies off the screen: a window completely covered gets no WM_PAINT until
 * it is uncovered (Microsoft Learn, "The WM_PAINT Message": BeginPaint
 * clips to the visible portion; R. Chen, The Old New Thing 2003-08-29,
 * "Painting only when your window is visible on the screen": a covered
 * window is delivered no WM_PAINT). Here the windows keep their surfaces
 * and the update region stays pending, so the window paints the moment
 * anything of it shows again, as Windows would after invalidating the
 * exposed part. Trial upd12r (boot 74): Worms Armageddon creates its game
 * window Worms2 (WS_POPUP, -64,-64 to 704,512) under its WS_EX_TOPMOST
 * WAGame frame, which covers the 640x480 leased screen, then drains its
 * queue with PeekMessage(PM_REMOVE)/DispatchMessage before its engine
 * exists (wa.exe 48B1E1h); the window procedure answers WM_PAINT with 0
 * until then (484130h). On Windows 98 the covered window has nothing to
 * paint and the loop ends at once; here WM_PAINT came back on every call:
 * a black screen, 95 % of a CPU in user32 and no frame. Only this process's
 * windows are known here (another process's window above is the
 * desktop's), and the screen is known exactly only while this process
 * holds the full-screen lease (the kernel's mode is the lease's): off the
 * screen counts only then. A window with a window region, a transparent or
 * a layered window covers nothing. */
static BOOL lease_screen(RECT *out) {
  for (UINT i = 0; i < u32_window_end; i++) {
    const struct u32_window *w = &u32_windows[i];
    if (w->handle && !w->parent && !w->destroying && w->lease.active && w->lease.width &&
        w->lease.height) {
      *out = (RECT){0, 0, (LONG)w->lease.width, (LONG)w->lease.height};
      return 1;
    }
  }
  return 0;
}
/* fx-ddrawtop round 2: the desktop's lease band rule, as USER sees it.
 * While a top-level window of this process holds the full-screen lease
 * (LEASE_HOLDER: the drawable, wanted, CDS or active), the desktop raises
 * the foreground window of the leasing program into the drawable's
 * topmost band (apps/desktop/client.c stack_band, the Quake III console
 * rule of fx-q3load). Windows ranks an unowned MessageBox(NULL) of a
 * WS_EX_TOPMOST DirectDraw window below it (fx-ddrawtop round 1, Wine
 * 10.0 ddraw7.c test_window_style); the desktop shows it above, which is
 * the lead's decision (round 2, decision 1): USER clips and composes the
 * LEASE_PEER as the desktop shows it, so that what the screen shows is
 * what USER paints. It is not above a lease holder in USER's own order
 * (EnumWindows, GetWindow and stacked_above keep Windows' order). */
static BOOL lease_holder(const struct u32_window *q) {
  return q->lease_wanted || q->lease_cds || q->lease.active;
}
static BOOL lease_peer(const struct u32_window *root) {
  return u32_display_leased() && root->handle && !root->parent && !lease_holder(root) && root->handle == u32_foreground;
}
/* fx-ddrawtop round 4 (review F1, F8): the lease peer, if any, and the
 * highest stacking serial among the visible, not minimised top-level windows
 * the desktop puts in the band it raises the peer into; the peer is composed
 * just above that window. The desktop (client.c stack_band, leased state):
 * when the drawable is DESK_V3_TOPMOST, the focused window of the leasing
 * program is band 3, and so is every WS_EX_TOPMOST window of the program
 * (2 + TOPMOST); inside a band the last activated window is on top. So
 * with a topmost lease holder the peer is above every topmost window of the
 * process (the game's owned 640x480 pages: Storm's SDlg dialogs, the
 * Half-Life launcher's pages, which link_top makes topmost above their
 * frame), not only above the holders: a MessageBox(NULL) activated over a
 * Storm page is shown and painted there. Without a topmost holder the peer
 * shares band 2 with the holders and stays below the topmost windows.
 * fx-ddrawtop round 5 (review 2, N1): only a peer that is not itself
 * WS_EX_TOPMOST is lifted above the band's other topmost windows. The
 * desktop moves only such a peer into band 3 by focus; a topmost peer (the
 * Half-Life launcher's or the Worms front end's foreground page) is in band
 * 3 already and both sides order it by stacking, so its own ComboBox
 * dropdown, menu popups and tooltips (WS_EX_TOPMOST, shown later with
 * SWP_NOACTIVATE / SW_SHOWNA: controls.c, menu.c) stay above it. Windows
 * owned by the peer's tree never count either ("An owned window is always
 * above its owner in the z-order", Microsoft Learn, Window Features, Owned
 * Windows): a ComboLBox is owned by the combo child, so the owner's root is
 * compared. */
static BOOL compose_shown(const struct u32_window *q) {
  return q->handle && !q->parent && !q->destroying && (q->style & WS_VISIBLE) && !(q->style & WS_MINIMIZE);
}
static BOOL owned_by_tree(const struct u32_window *q, const struct u32_window *peer) {
  UINT depth = 0;
  for (struct u32_window *o = u32_window(q->owner); o && depth < U32_WINDOWS; o = u32_window(o->owner), depth++)
    if (o == peer || u32_root(o) == peer)
      return 1;
  return 0;
}
static struct u32_window *compose_peer(UINT *above) {
  *above = 0;
  struct u32_window *peer = u32_foreground ? u32_window(u32_foreground) : 0;
  if (!peer || !lease_peer(peer))
    return 0;
  /* A shown lease holder is WS_EX_TOPMOST (the desktop's band 3) and the
   * peer is not: the desktop lifts the peer into that band. */
  BOOL band = 0;
  for (UINT i = 0; i < u32_window_end && !band && !(peer->exstyle & WS_EX_TOPMOST); i++) {
    const struct u32_window *q = &u32_windows[i];
    band = compose_shown(q) && lease_holder(q) && (q->exstyle & WS_EX_TOPMOST);
  }
  for (UINT i = 0; i < u32_window_end; i++) {
    const struct u32_window *q = &u32_windows[i];
    if (q != peer && compose_shown(q) &&
        (lease_holder(q) || (band && (q->exstyle & WS_EX_TOPMOST) && !owned_by_tree(q, peer))) && q->z > *above)
      *above = q->z;
  }
  return *above > peer->z ? peer : 0;
}
/* fx-ddrawtop round 4: paint.c's DC clipping asks the same question. */
const struct u32_window *u32_display_peer(UINT *above) { return compose_peer(above); }
/* Composition order (bottom first): the stacking serial, with the peer moved
 * just above the highest window of its band (compose_peer). A total order:
 * serials are unique. */
static uint64_t compose_key(const struct u32_window *w, const struct u32_window *peer, UINT above) {
  return w == peer ? ((uint64_t)above << 1) | 1u : (uint64_t)w->z << 1;
}
static BOOL root_obscured(struct u32_window *root) {
  RECT r = root->rect, screen;
  if (IsRectEmpty(&r))
    return 0; /* nothing to clip: the empty client area rule decides (fx-inst-engines) */
  if (lease_screen(&screen) && !IntersectRect(&r, &r, &screen))
    return 1;
  struct u32_region left = {.r = {r}, .n = 1};
  /* fx-ddrawtop round 4 (review F1): for the lease peer the desktop shows
   * above part of the program's windows, covered is decided by the
   * composition order (compose_key), as gdi_compose draws it. */
  UINT above;
  const struct u32_window *peer = compose_peer(&above);
  if (peer != root)
    peer = 0;
  uint64_t key = peer ? compose_key(root, peer, above) : 0;
  for (UINT j = 0; j < u32_window_end; j++) {
    struct u32_window *q = &u32_windows[j];
    /* Top-level windows: visible and minimized are their own style bits. */
    if (q == root || !q->handle || q->parent || q->destroying || q->rgn || !(q->style & WS_VISIBLE) ||
        (q->style & WS_MINIMIZE) || (q->exstyle & (0x20u /* WS_EX_TRANSPARENT */ | 0x80000u /* WS_EX_LAYERED */)))
      continue;
    /* "An owned window is always above its owner in the z-order"
     * (Microsoft Learn, Window Features, Owned Windows): a dialog owned by a
     * WS_EX_TOPMOST frame (the Worms front end's screens) is above it
     * whatever its own bit says; the frame never covers it. */
    if (owns(q, root))
      continue;
    /* DESKTOP raises the foreground GDI peer into the retained drawable's
     * effective band. Keep screen/other-window clipping, but do not let the
     * local requested TOPMOST bit suppress all of this peer's WM_PAINT. */
    if (peer ? compose_key(q, peer, above) < key
             : !stacked_above(q, root)) /* fx-hlmenu3: the one stacking rule */
      continue;
    if (!subtract(&left, q->rect))
      return 0; /* too many pieces to follow: treated as visible */
    if (!left.n)
      return 1;
  }
  return 0;
}
/* A window still to paint stays so while it is covered, and USER asks
 * about every such window at every u32_mark and PeekMessage: inside one
 * scan the answer for a top-level window is computed once. A scan
 * (messages.c u32_paint_scan around u32_mark's own-thread loop and
 * PeekMessage's paint selection) calls nothing that releases the USER lock
 * or runs a window procedure, so no window changes while it lasts. */
static struct {
  BOOL active;
  UINT serial, memo_serial;
  HWND root;
  BOOL result;
} scan;
void u32_paint_scan(BOOL begin) {
  scan.active = begin;
  if (begin)
    scan.serial++;
}
BOOL u32_display_obscured(struct u32_window *w) {
  struct u32_window *root = w ? u32_root(w) : 0;
  if (!root || !root->handle || root->destroying || root->parent)
    return 0;
  if (scan.active && scan.memo_serial == scan.serial && scan.root == root->handle)
    return scan.result;
  BOOL result = root_obscured(root);
  if (scan.active) {
    scan.memo_serial = scan.serial;
    scan.root = root->handle;
    scan.result = result;
  }
  return result;
}
/* fx-hlvideo: set by u32_display_cache when a top-level window of this
 * process holds an active full-screen lease (the GDI presenter's gate). */
static BOOL gdi_leased;
BOOL u32_display_leased(void) { return gdi_leased; }
static void placement_check(void); /* fx-gamemenus */
/* fx-ddrawtop round 2: the foreground window changed. On the leased screen
 * the foreground peer is composed above the lease holders (compose_key), so
 * an activation without a restack can still change what shows where: the
 * placement check follows the composition order and exposes what changed. */
void u32_display_foreground(void) {
  if (gdi_leased)
    placement_check();
}
static void primary_check(void); /* fx-hlplay round 2 */
static void resident_windows_check(void);
static BOOL resident_windows_drop(void);
static void placement_drawn(struct u32_window *root); /* fx-hltrain */
#ifdef W32_HOST_MODEL
UINT u32_display_cache_writes; /* host tests: cache slots republished */
#endif
/* fx-q3fps4: true when slot c already holds what a reader would get from
 * this tuple (handle, lease words, visible count and rectangles: all that
 * snapshot reads). Only the USER thread holding the lock writes cached[],
 * so its own relaxed loads see its last stores. */
static BOOL cache_same(const struct cached *c, uintptr_t handle, const DWORD *lease,
                       const struct u32_region *visible) {
  if (__atomic_load_n(&c->handle, __ATOMIC_RELAXED) != handle ||
      __atomic_load_n(&c->count, __ATOMIC_RELAXED) != visible->n)
    return 0;
  for (UINT k = 0; k < DD_LEASE_WORDS; k++)
    if (__atomic_load_n(&c->lease[k], __ATOMIC_RELAXED) != lease[k])
      return 0;
  for (UINT k = 0; k < visible->n * 4; k++) {
    DWORD word;
    w32_copy(&word, (const uint8_t *)visible->r + k * 4, 4);
    if (__atomic_load_n(&c->rects[k], __ATOMIC_RELAXED) != word)
      return 0;
  }
  return 1;
}
void u32_display_cache(void) {
  u32_geometry_touch(); /* fx-xprocwin: every placement and restacking comes here */
  gdi_leased = 0;
  for (UINT i = 0; i < U32_WINDOWS; i++)
    if (u32_windows[i].handle && !u32_windows[i].parent && u32_windows[i].lease.active)
      gdi_leased = 1;
  /* fx-q3fps4: a slot whose tuple did not change is not rewritten. Every
   * call used to zero a 1028-byte region and make about a dozen sequentially
   * consistent stores (each a locked XCHG on i686) for all 512 slots, empty
   * ones included: on the T23, Quake III's full-screen frames spent about
   * 2,900 IRQ0 samples of 233 seconds in this function and the memset
   * (w32_fill) it called (boot 141). Readers (snapshot) see the same values
   * either way; visible_area sets the count before any rectangle. */
  for (UINT i = 0; i < U32_WINDOWS; i++) {
    struct u32_window *w = &u32_windows[i];
    struct cached *c = &cached[i];
    struct u32_region visible;
    visible_area(w, &visible);
    DWORD values[DD_LEASE_WORDS];
    w32_copy(values, &w->lease, sizeof(values));
    if (w->parent)
      w32_fill(values, 0, sizeof(values));
    if (cache_same(c, (uintptr_t)w->handle, values, &visible))
      continue;
#ifdef W32_HOST_MODEL
    u32_display_cache_writes++;
#endif
    __atomic_add_fetch(&c->seq, 1, __ATOMIC_SEQ_CST);
    __atomic_store_n(&c->handle, (uintptr_t)w->handle, __ATOMIC_SEQ_CST);
    for (UINT k = 0; k < DD_LEASE_WORDS; k++)
      __atomic_store_n(&c->lease[k], values[k], __ATOMIC_SEQ_CST);
    __atomic_store_n(&c->count, visible.n, __ATOMIC_SEQ_CST);
    for (UINT k = 0; k < visible.n * 4; k++) {
      DWORD word;
      w32_copy(&word, (uint8_t *)visible.r + k * 4, 4);
      __atomic_store_n(&c->rects[k], word, __ATOMIC_SEQ_CST);
    }
    __atomic_add_fetch(&c->seq, 1, __ATOMIC_SEQ_CST);
  }
  placement_check();
  primary_check();
  resident_windows_check();
}
/* 1 copied, 0 no such window, -1 a writer kept the slot busy. */
static int snapshot(uintptr_t hwnd, struct dd_lease *lease, RECT *r,
                    DWORD *count) {
  for (UINT i = 0; hwnd && i < U32_WINDOWS; i++) {
    struct cached *c = &cached[i];
    if (__atomic_load_n(&c->handle, __ATOMIC_SEQ_CST) != hwnd)
      continue;
    for (UINT tries = 0; tries < 256; tries++) {
      DWORD seq = __atomic_load_n(&c->seq, __ATOMIC_SEQ_CST);
      if (seq & 1)
        continue;
      DWORD words[DD_LEASE_WORDS], n = __atomic_load_n(&c->count, __ATOMIC_SEQ_CST);
      if (n > U32_RECTS)
        continue;
      for (UINT k = 0; k < DD_LEASE_WORDS; k++)
        words[k] = __atomic_load_n(&c->lease[k], __ATOMIC_SEQ_CST);
      if (r)
        for (UINT k = 0; k < n * 4; k++) {
          DWORD word = __atomic_load_n(&c->rects[k], __ATOMIC_SEQ_CST);
          w32_copy((uint8_t *)r + k * 4, &word, 4);
        }
      if (seq != __atomic_load_n(&c->seq, __ATOMIC_SEQ_CST) ||
          __atomic_load_n(&c->handle, __ATOMIC_SEQ_CST) != hwnd)
        continue;
      if (lease)
        w32_copy(lease, words, sizeof(words));
      if (count)
        *count = n;
      return 1;
    }
    return -1;
  }
  return 0;
}
/* A busy slot leaves the caller's previous tuple untouched, so a pacing
 * worker never mistakes a concurrent GUI update for a revocation. */
void W32API w32_user_display_poll(uintptr_t hwnd, struct dd_lease *out) {
  /* Only a value snapshot is read by pacing workers. The drawable's cached
   * tuple is filled by the owner-thread lease call below. */
  if (out && !snapshot(hwnd, out, 0, 0))
    w32_fill(out, 0, sizeof(*out));
}
int32_t W32API w32_user_display_clip(uintptr_t hwnd, RECT *out, DWORD *count) {
  if (!count)
    return DD_INVALID;
  RECT r[U32_RECTS];
  DWORD n = 0;
  if (snapshot(hwnd, 0, r, &n) != 1) {
    *count = 0;
    return DD_NOCLIP;
  }
  DWORD cap = *count;
  *count = n;
  if (!out)
    return 0;
  if (cap < n)
    return DD_MORE;
  w32_copy(out, r, n * sizeof(*r));
  return 0;
}
/* fx-hlplay-gl: whether the GL drawable W (client CW x CH) presents through
 * the full-screen lease. A top-level captionless popup qualifies when it is
 * visible, and also while still hidden when it is the window of the
 * full-screen mode: sized to the mode this process set with
 * ChangeDisplaySettings, or, with no such mode, to the whole display.
 * Full-screen engines create their window hidden, bind the GL context to it
 * and show it afterwards (Half-Life's hl.exe: ChangeDisplaySettings, then
 * hw.dll's ChoosePixelFormat/SetPixelFormat/wglCreateContext/
 * wglMakeCurrent on the hidden main window, then SetWindowPos with
 * SWP_SHOWWINDOW and SetForegroundWindow). On Windows 98 the ICD binds the
 * hardware context to the window whatever its visibility (Microsoft,
 * wglMakeCurrent and SetPixelFormat place no visibility condition on the
 * window). CiukiOS's hardware GL provider is chosen once, at the first
 * wglMakeCurrent, from this answer (opengl32 gl_mesa_bind): a hidden window
 * refused here kept the context on the CPU provider for its whole life, at
 * full CPU and with no frame on the screen. A small hidden window (a helper
 * window that probes extensions) never qualifies, so it never changes the
 * display mode. */
static BOOL display_query(struct ciuki_display_info *d);
BOOL u32_gl_lease_eligible(struct u32_window *w, LONG cw, LONG ch) {
  if (!w || w->lease_failed || w->parent || w->destroying || (w->style & WS_CAPTION) ||
      !(w->style & WS_POPUP))
    return 0;
  if (IsWindowVisible(w->handle))
    return 1;
  if (cw <= 0 || ch <= 0)
    return 0;
  if (cds_mode.active)
    return (DWORD)cw == cds_mode.width && (DWORD)ch == cds_mode.height;
  struct ciuki_display_info d;
  return display_query(&d) && (DWORD)cw == d.width && (DWORD)ch == d.height;
}
int32_t W32API w32_user_display_lease(uintptr_t hwnd, DWORD width, DWORD height,
                                    DWORD bpp, struct dd_lease *out) {
  U32_GUARD;
  if (out) w32_fill(out, 0, sizeof(*out));
  struct u32_window *w = u32_window((HWND)hwnd);
  if (!w || w->parent || w->destroying || w->tid != u32_tid() || !out ||
      !width || !height || width > 2048 || height > 2048 || (bpp != 8 && bpp != 16 && bpp != 32)) {
    display_record("lease-input",(HWND)hwnd,width,height,bpp,DD_INVALID,0);
    return DD_INVALID;
  }
  if (cds_mode.changing && w->handle != cds_mode.carrier) return DD_EXCLUSIVE;
  struct u32_window *carrier = u32_window(cds_mode.carrier);
  if (cds_mode.active && carrier && carrier != w && carrier->lease.active) {
    if (width == cds_mode.width && height == cds_mode.height && bpp == cds_mode.bpp) {
      if (w->lease_carrier != carrier->handle || w->lease.token != carrier->lease.token ||
          w->lease.generation != carrier->lease.generation) {
        HWND helper=carrier->handle;
        struct dd_lease tuple=carrier->lease;
        uint8_t b[16]; desk_put32(b,DESK_V3_LEASE_BORROW);
        desk_put32(b+4,width); desk_put32(b+8,height); desk_put32(b+12,bpp);
        if (!u32_wire(w,DESK_V3_LEASE,b,sizeof(b),-1)) return DD_EXCLUSIVE;
        /* The synchronous wait drops USER. The tuple and both handles must
         * still be the ones whose association the desktop acknowledged. */
        carrier=u32_window(helper);
        if (u32_window((HWND)hwnd)!=w || w->destroying || w->closing ||
            !cds_mode.active || cds_mode.carrier!=helper || !carrier || !carrier->lease.active ||
            carrier->lease.token!=tuple.token || carrier->lease.generation!=tuple.generation)
          return DD_EXCLUSIVE;
      }
      w->lease = carrier->lease;
      w->lease_carrier = carrier->handle;
      w->lease_cds = 1;
      w->lease_failed = 0;
      *out = w->lease;
      u32_display_cache();
      return 0;
    }
    /* A render-resolution/depth shim may use another frame layout. Prove
     * that layout with its own grant instead of submitting the wrong size
     * to the preflight token. The recorded application mode stays intact. */
    release_window(carrier);
  }
  if (w->lease_carrier) release_window(w);
  if (w->lease_wanted && w->lease_w == width && w->lease_h == height && w->lease_bpp == bpp) {
    *out = w->lease; return 0;
  }
  if (w->lease_wanted) w32_user_display_release(hwnd);
  uint8_t b[16]; desk_put32(b, (w->handle == cds_mode.carrier ? DESK_V3_LEASE_CARRIER : 1u) |
                                (cds_mode.active && w->handle != cds_mode.carrier ? DESK_V3_LEASE_CDS : 0u) |
                                (w->lease_keep ? DESK_V3_LEASE_KEEP_WINDOW : 0u));
  desk_put32(b+4, width); desk_put32(b+8, height); desk_put32(b+12, bpp);
  w->lease_w = width; w->lease_h = height; w->lease_bpp = bpp; w->lease_wanted = 1;
  BOOL granted=u32_wire(w, DESK_V3_LEASE, b, sizeof(b), -1);
  /* The wait drops USER. CLOSED or a peer GUI thread can retire/reuse this
   * window slot before the answer; never write the old pointer afterwards. */
  if (u32_window((HWND)hwnd)!=w || w->destroying || w->closing)
    return DD_INVALID;
  if (!granted) {
    DWORD error=GetLastError();
    w->lease_failed = error == 31;
    w->lease_wanted = 0; w32_fill(&w->lease, 0, sizeof(w->lease)); u32_display_cache();
    display_record("lease",w->handle,width,height,bpp,-1,error);
    return error == 170 ? DD_EXCLUSIVE : DD_UNSUPPORTED;
  }
  w->lease_failed = 0;
  w->lease_cds = cds_mode.active && w->handle != cds_mode.carrier;
  display_record("lease",w->handle,width,height,bpp,(LONG)w->lease.active,0);
  *out = w->lease; u32_display_cache(); return 0;
}
static void release_window(struct u32_window *w) {
  /* Materialize retained GDI images while this tuple is still admitted. */
  if (w->lease_wanted && !resident_windows_drop()) return;
  if (!u32_display_primary_release(w)) return;
  HWND borrowed = w->lease_carrier;
  w->lease_carrier = 0;
  w->lease_cds = 0;
  struct u32_window *carrier = u32_window(borrowed);
  if (carrier && carrier != w) release_window(carrier);
  BOOL wanted = w->lease_wanted;
  struct dd_lease before = w->lease;
  if (wanted)
    for (UINT i = 0; i < U32_WINDOWS; i++)
      if (u32_windows[i].lease_carrier == w->handle ||
          (before.active && u32_windows[i].lease.token == before.token &&
           u32_windows[i].lease.generation == before.generation)) {
        w32_fill(&u32_windows[i].lease, 0, sizeof(w->lease));
        u32_windows[i].lease_carrier = 0;
      }
  if (w->destroying && w->handle == cds_mode.carrier) {
    cds_mode.active = 0;
    cds_mode.carrier = 0;
    cds_publish();
  }
  w->lease_wanted = 0; w32_fill(&w->lease, 0, sizeof(w->lease)); u32_display_cache();
  if (wanted && w->wire && !u32_exiting) { uint8_t b[16] = {0}; u32_wire(w, DESK_V3_LEASE, b, sizeof(b), -1); }
}
/* fx-alttab: DirectDraw's SetCooperativeLevel (exclusive, full screen)
 * says whether DirectDraw may minimise and restore the cooperative window on
 * activation: not with DDSCL_NOWINDOWCHANGES (Microsoft Learn,
 * IDirectDraw7::SetCooperativeLevel). The desktop, which takes the mode back
 * from a deactivated program, applies that policy (apps/desktop/client.c
 * desk_v3_lease_minimize); the window's next lease request carries it. Only
 * the window's own thread, as SetCooperativeLevel ("must be called by the
 * same thread that created the application window"). */
void W32API w32_user_display_window_changes(uintptr_t hwnd, BOOL allowed) {
  U32_GUARD;
  struct u32_window *w = u32_window((HWND)hwnd);
  if (!w || w->parent || w->tid != u32_tid()) return;
  w->lease_keep = !allowed;
}
/* A CDS helper exists before WGL can bind the real drawable. A failed
 * renderer can destroy that window without ever borrowing the helper's
 * tuple. Retire the process mode when its last full-screen window goes,
 * including the helper, rather than requiring a successful GL bind first.
 * Visibility is deliberately irrelevant: GLimp_Shutdown hides then destroys.
 * Children, owned dialogs and small extension probes do not own this mode. */
static BOOL cds_drawable(struct u32_window *w) {
  if (!w->handle || w->handle == cds_mode.carrier || w->parent) return 0;
  if (w->lease_cds) return 1;
  if (w->owner ||
      !(w->style & WS_POPUP) || (w->style & WS_CAPTION))
    return 0;
  if (w->lease_carrier == cds_mode.carrier)
    return 1; /* a borrowed drawable may have moved before destruction */
  RECT r;
  return client_screen(w, &r) && r.left == 0 && r.top == 0 &&
         (DWORD)(r.right - r.left) == cds_mode.width &&
         (DWORD)(r.bottom - r.top) == cds_mode.height;
}
void W32API w32_user_display_release(uintptr_t hwnd) {
  U32_GUARD;
  struct u32_window *w = u32_window((HWND)hwnd);
  if (!w || w->parent || (!w->destroying && w->tid != u32_tid())) return;
  u32_display_primary_release(w);
  if (w->destroying && cds_mode.active && cds_drawable(w)) {
    BOOL another = 0;
    for (UINT i = 0; i < u32_window_end; i++)
      if (&u32_windows[i] != w && !u32_windows[i].destroying && cds_drawable(&u32_windows[i])) {
        another = 1;
        break;
      }
    if (!another) {
      cds_release();
      return;
    }
    if (w->lease_carrier == cds_mode.carrier) {
      /* Other drawables still use this private helper. Destruction removes
       * only this alias; an explicit release continues to retire the tuple. */
      w->lease_carrier = 0;
      w->lease_cds = 0;
      w32_fill(&w->lease, 0, sizeof(w->lease));
      u32_display_cache();
      return;
    }
  }
  release_window(w);
}
void u32_display_event(struct u32_window *w, const struct desk_packet *p) {
  struct dd_lease before = w->lease;
  if (p->opcode == DESK_V3_ACTIVATE && !p->focused && !p->flags)
    w32_fill(&w->lease, 0, sizeof(w->lease));
  if (p->opcode == DESK_V3_LEASE_EVENT) {
    w32_fill(&w->lease, 0, sizeof(w->lease));
    /* A failed grant also drops the desktop's retained mode (no regrant). */
    if (p->flags == 3 && p->result < 0)
      w->lease_wanted = 0;
    if (w->lease_wanted && p->flags == 1 && p->lease.token && p->lease.generation &&
        p->width == w->lease_w && p->height == w->lease_h && p->bpp == w->lease_bpp &&
        p->lease.surface.width == p->width && p->lease.surface.height == p->height)
      w->lease = (struct dd_lease){1, p->lease.token, p->lease.generation,
          p->width, p->height, p->bpp, p->lease.surface.pitch, p->lease.surface.format};
  }
  /* A CDS carrier's aliases have no independent grant. Clear them before a
   * deactivation callback or a pacing worker can reuse a revoked token. */
  if (w->handle == cds_mode.carrier && before.active && !w->lease.active)
    for (UINT i = 0; i < U32_WINDOWS; i++)
      if (u32_windows[i].lease.token == before.token &&
          u32_windows[i].lease.generation == before.generation)
        w32_fill(&u32_windows[i].lease, 0, sizeof(w->lease));
  u32_display_cache();
}

/* fx-hlvideo: the exclusive GDI presenter.
 *
 * Under Windows 98 a full-screen program owns the primary surface, which is
 * the screen; GDI keeps drawing there. Programs that use DirectDraw only to
 * set the mode and draw with GDI (Half-Life's launcher menu, 640x480x16,
 * buttons and bitmaps in ordinary child windows), and the dialogs a
 * full-screen program opens, appear on the leased screen in the program's
 * mode (Microsoft, IDirectDraw7::SetCooperativeLevel and GetGDISurface:
 * GDI output goes to the primary surface). CiukiOS composes windows in the
 * desktop, which the lease suspends, so USER puts this process's own GDI
 * output on the leased screen through the same W32_DISPLAY_FRAME the
 * DirectDraw and OpenGL presenters use:
 *  - a lease no DirectDraw/OpenGL frame has reached yet gets one complete
 *    composition (black, then this process's visible top-level windows
 *    bottom to top) 250 ms after the grant, so a GL or DirectDraw program
 *    keeps presenting its own first frame;
 *  - afterwards only the rectangles GDI drew are sent, as partial frames
 *    over what is on the screen, the way GDI writes only the pixels it
 *    paints on a Windows 98 primary surface.
 * 8-bit leases are left to their program (a GDI colour needs the program's
 * palette). The trial log showed 10 s of an uncomposed 640x480 mode until
 * the kernel's first-frame watchdog revoked the launcher's lease. */
#define GDI_RECTS 8
#define GDI_GRACE_MS 250
/* fx-hlfix: a refused GDI frame is retried after one frame interval, never
 * on the next flush (a PeekMessage loop flushes hundreds of times a second),
 * and a generation whose frames keep failing stops composing until the next
 * grant. The trial machine's Half-Life launcher recomposed and resubmitted
 * the same 640x480 rectangle about 110 times a second for minutes: 92 % of a
 * CPU in gdi_compose and the byte helpers, while the kernel refused every
 * damaged FRAME before dispatch and the screen kept the first composition. */
#define GDI_RETRY_MS 16
#define GDI_FAIL_LIMIT 8
static struct {
  DWORD token, generation, width, height, bpp, pitch, bytes, granted, retry_at;
  BOOL x555; /* fx-hlplay round 4: the 16-bit lease is XRGB1555 (a 5:5:5 mode) */
  uint8_t *pixels;
  uint8_t *back; /* fx-hlplay round 3: the primary window's drawing buffer */
  DWORD back_bytes;
  BOOL full, busy, damaged, retry, halted, reported;
  UINT n, failures;
  RECT dirty[GDI_RECTS];
  DWORD resident_id;
  DWORD resident_serial;
  BOOL resident_refused;
  DWORD resident_due;
  DWORD compose_error,compose_primary,resident_error;
  BOOL resident_lost; /* fx-hlblack: the kernel allocated a new primary; every older handle is gone */
  UINT resident_recoveries; /* consecutive recoveries without a presented frame */
  BOOL resident_fresh; /* fx-hlblack: a primary obtained after frames went another way; its rows hold none of them */
  BOOL composed; /* fx-hlblack2: the desktop composes this lease's windows from their window surfaces */
  BOOL again; /* a kernel answer was EAGAIN since the last composition probe */
  DWORD probe_at;
} gdi;
static DWORD app_serial,app_token,app_generation;
static DWORD resident_submit(struct ciuki_present2d *q) {
  struct ciuki_w32_display_args a={.header={1,sizeof(a),W32_DISPLAY,0},.action=W32_DISPLAY_SURFACE,
      .token=gdi.token,.generation=gdi.generation,.address=U32_PTR(q),.count=sizeof(*q)};
  int32_t r=(int32_t)u32_backend.gate(CIUKI_SYS_W32,U32_PTR(&a),sizeof(a),0);
  DWORD e=r<0 ? (DWORD)-r : a.error ? a.error : a.result ? 0u : 5u;
  if (e==11) gdi.again=1; /* fx-hlblack2: perhaps the desktop composes (desktop_composes) */
  return e;
}
/* fx-hlmenu3 round 2 (lead decision 3): a refused offscreen allocation of
 * this lease, resident primary or resident window storage, with its reason.
 * Which path a window takes on the trial machine (the page as the resident
 * primary in boot 141, resident windows in boot 147) depends on these
 * refusals, which USER dropped silently. Bounded: one record per kind,
 * reason and error in the process (a lease generation's refusal that
 * repeats an earlier one, as on hardware with no offscreen storage at all,
 * is not recorded again), at most 8 per process; never per frame. The
 * record names the generation of the first refusal. */
static void resident_refused_record(const char *kind, const char *reason, HWND hwnd,
                                    DWORD width, DWORD height, DWORD error) {
  static UINT records;
  static DWORD seen[8];
  static const char *const reasons[] = {"create", "slots", "memory", "move", "bind"};
  UINT why = 0;
  for (; why + 1 < sizeof(reasons) / sizeof(reasons[0]); why++) {
    UINT k = 0;
    while (reasons[why][k] && reasons[why][k] == reason[k]) k++;
    if (reasons[why][k] == reason[k]) break;
  }
  DWORD key = ((kind[0] == 'w' ? 1u : 2u) << 28) | (why << 24) | (error & 0xffffffu);
  for (UINT i = 0; i < records; i++)
    if (seen[i] == key) return;
  if (records >= 8) return;
  seen[records++] = key;
  extern int wsprintfA(char *, const char *, ...);
  char line[160];
  wsprintfA(line, "[user32] resident-refused kind=%s reason=%s hwnd=%u size=%ux%ux%u error=%u generation=%u",
            kind, reason, U32_PTR(hwnd), width, height, gdi.bpp, error, gdi.generation);
  u32_debug_line(line);
}
/* fx-hlblack: does the kernel still know this allocation? A one-pixel READ
 * without a front proof: EACCES (no such handle, or no resident state at
 * all after resident_forget) and EPERM (the tuple is no longer the
 * holder's) say the VRAM image is gone for good; a busy or composing lease
 * (EAGAIN/EBUSY) and an engine fault say nothing about the handle. */
static BOOL resident_handle_lost(DWORD id) {
  uint8_t pixel[4];
  struct ciuki_present2d q={.size=sizeof(q),.operation=CIUKI_PRESENT2D_READ,.id=id,.width=1,.height=1,
      .address=U32_PTR(pixel),.pitch=4};
  DWORD e=id ? resident_submit(&q) : 13u;
  return e==13 || e==1;
}
static BOOL resident_begin(void) {
  DWORD serial=__atomic_load_n(&app_serial,__ATOMIC_SEQ_CST);
  if (gdi.resident_id && gdi.resident_serial==serial) { gdi.resident_error=0;return 1; }
  if (gdi.resident_refused && (int32_t)(u32_ticks()-gdi.resident_due)<0) return 0;
  struct ciuki_present2d q={.size=sizeof(q),.operation=CIUKI_PRESENT2D_CREATE,.width=gdi.width,.height=gdi.height};
  DWORD e=resident_submit(&q);
  if (e || !q.id) {
    gdi.resident_error=e ? e : 5u;gdi.resident_refused=1; gdi.resident_due=u32_ticks()+100;
    resident_refused_record("primary","create",0,gdi.width,gdi.height,gdi.resident_error);
    return 0;
  }
  /* fx-hlblack: a different primary is either the displayed member of a
   * DirectDraw flip chain (the former id still exists: the kernel swaps
   * records, it never frees one) or a new allocation after the kernel
   * forgot the lease's resident storage (the desktop composed, the cache
   * epoch changed, a 3D owner took the rows). In the second case no handle
   * or VRAM image of this presenter survives; it recovers in USER context
   * (resident_recover), never inside a GDI call. */
  if (gdi.resident_id && gdi.resident_id!=q.id && resident_handle_lost(gdi.resident_id)) gdi.resident_lost=1;
  /* The first primary of this generation may arrive after RAM frames were
   * already shown at row 0 (the accelerator's initialisation outlasted the
   * grace period: trial upd13f, the 1024x768x16 leases, first-frame
   * path=direct). The kernel places it in the offscreen rows and clears
   * it; SHOW then displays those rows, so the first composition onto it is
   * complete, never only the next damage. */
  if (!gdi.resident_id) gdi.resident_fresh=1;
  gdi.resident_id=q.id;
  gdi.resident_serial=serial;
  gdi.resident_refused=0;gdi.resident_error=0;
  return 1;
}
/* A stale front is a refused transaction, never permission to replay its
 * pixels on a new front. The next composition performs a fresh lookup. */
static DWORD resident_primary_submit(struct ciuki_present2d *q) {
  DWORD e=resident_submit(q);
  if (e==11 || e==16) {
    gdi.resident_serial=__atomic_load_n(&app_serial,__ATOMIC_SEQ_CST)-1u;
    gdi.resident_refused=0;gdi.resident_error=e;
  }
  return e;
}
static int resident_reply(DWORD e) { return !e ? 1 : e==11 || e==16 ? -(int)e : -1; }
/* Private f5-10B DIB prefix; the complete layout remains owned by GDI. */
struct resident_dib { uint8_t *bits; DWORD width,height,pitch,size,bpp,top_down; };
/* A window keeps its shared XRGB surface for desktop handback. Its DCs
 * draw on this native staging layout backed by a retained VRAM allocation.
 * Presenter copies use ids, never the stale staging image. */
static struct resident_window {
  HWND handle;
  void *shared;
  struct u32_surface native;
  DWORD id;
} resident_windows[31];
static struct resident_window *resident_window_find(HWND h) {
  for (UINT i=0;i<31;i++) if (h && resident_windows[i].handle==h) return &resident_windows[i];
  return 0;
}
static DWORD resident_source(const void *bits) {
  if (bits==gdi.pixels) return resident_begin() ? gdi.resident_id : 0;
  for (UINT i=0;i<31;i++) if (resident_windows[i].id && resident_windows[i].native.pixels==bits)
    return resident_windows[i].id;
  return 0;
}
static int W32API resident_gdi_call(void *opaque, unsigned operation, const RECT *r,
                                   const void *input, const POINT *p, DWORD colour) {
  if (operation==~0u) return opaque ? 0 : (int)__atomic_load_n(&app_serial,__ATOMIC_SEQ_CST);
  if (!opaque && !resident_begin()) return resident_reply(gdi.resident_error);
  /* fx-hlblack: between the kernel's loss of the resident storage and the
   * presenter's recovery no draw may read the new, cleared front into the
   * staging image (the only picture left) or write a dead window handle
   * (a latched fault). A transient refusal: the windows repaint afterwards. */
  if (gdi.resident_lost) return -11;
  const struct resident_dib *s=input;
  RECT all;
  BOOL seed=0;
  if (!operation) {
    if (!s) return -1;
    /* A DirectDraw presentation already owns the shared primary pixels.
     * Binding a window DC must not seed it from the older window image. */
    if (!opaque && __atomic_load_n(&app_token,__ATOMIC_SEQ_CST)==gdi.token &&
        __atomic_load_n(&app_generation,__ATOMIC_SEQ_CST)==gdi.generation) return 1;
    all=(RECT){0,0,(LONG)s->width,(LONG)s->height};
    operation=CIUKI_PRESENT2D_WRITE;r=&all;seed=1;
  }
  struct ciuki_present2d q={.size=sizeof(q),.operation=operation,.id=opaque ? *(const DWORD *)opaque : gdi.resident_id,
      .x=r->left,.y=r->top,.width=(DWORD)(r->right-r->left),.height=(DWORD)(r->bottom-r->top),.colour=colour};
  if (!opaque) q.primary=q.id;
  if (operation==CIUKI_PRESENT2D_COPY) {
    if (!s || !p) return -1;
    if (!(q.source=resident_source(s->bits))) return s->bits==gdi.pixels ? resident_reply(gdi.resident_error) : -1;
    if (opaque && s->bits==gdi.pixels) q.primary=q.source;
    q.source_x=p->x; q.source_y=p->y;
  } else if (operation==CIUKI_PRESENT2D_READ || operation==CIUKI_PRESENT2D_WRITE) {
    if (!s) return -1;
    POINT at=p ? *p : (POINT){r->left,r->top};
    q.address=U32_PTR(s->bits+(DWORD)at.y*s->pitch+(DWORD)at.x*(s->bpp/8)); q.pitch=s->pitch;
  }
  if (!gdi.resident_id) return -1;
  DWORD e=q.primary ? resident_primary_submit(&q) : resident_submit(&q);
  gdi.resident_error=e;
  /* fx-hlblack2: 2 tells GDI that VRAM now is a copy of the staging image
   * (gdi32 resident.c: nothing to read back before the first CPU draw). */
  return seed && !e ? 2 : resident_reply(e);
}
/* The staging image of a lost allocation goes back to the window surface
 * without a readback, and the window repaints (see resident_recover). */
static void resident_abandon(struct u32_surface *native, struct u32_window *w) {
  (void)u32_gdi_resident_surface(native,0,0);
  if (!w) return;
  if (!u32_gdi->move(native,&w->surface)) u32_dcs_retarget(w);
  /* fx-hlblack2: the window surface holds the picture again; whoever
   * composes it (the desktop during its composition, this presenter
   * otherwise) gets all of it, before any repaint. */
  u32_region_add(&w->damage,(RECT){0,0,(LONG)w->surface.width,(LONG)w->surface.height});
  RedrawWindow(w->handle,0,0,0x1|0x4|0x80|0x400); /* RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_FRAME */
}
static BOOL resident_window_drop(struct resident_window *s) {
  if (!s->handle) return 1;
  struct u32_window *w=u32_window(s->handle);
  if (w && !w->destroying && w->surface.pixels==s->shared) {
    if (!u32_gdi->move(&s->native,&w->surface)) {
      if (gdi.resident_error==11 || gdi.resident_error==16) return 0;
      /* fx-hlblack: a failed readback of a handle the kernel no longer
       * knows can never succeed later; halting on it left the presenter
       * stopped for the rest of the lease and blocked the next grant. */
      if (!resident_handle_lost(s->id)) {
        gdi.halted=1;
        return 0; /* retain the sole current image and every bound DC */
      }
      resident_abandon(&s->native,w);
    }
  }
  (void)u32_gdi_resident_surface(&s->native,0,0);
  struct ciuki_present2d q={.size=sizeof(q),.operation=CIUKI_PRESENT2D_DESTROY,.id=s->id};
  (void)resident_submit(&q);
  u32_free(s->native.pixels);
  *s=(struct resident_window){0};
  return 1;
}
static BOOL resident_windows_drop(void) {
  BOOL ok=1;
  for (UINT i=0;i<31;i++) if (!resident_window_drop(&resident_windows[i])) ok=0;
  return ok;
}
static BOOL resident_window_eligible(struct u32_window *w) {
  return w && w->handle && !w->parent && !w->destroying && !w->pixel_format &&
      w->surface.pixels && w->surface.format==U32_SURFACE_XRGB8888 &&
      IsWindowVisible(w->handle) && !IsIconic(w->handle) &&
      w->surface.width && w->surface.height && w->surface.width<=gdi.width && w->surface.height<=gdi.height;
}
static void resident_windows_check(void) {
  for (UINT i=0;i<31;i++) {
    struct resident_window *s=&resident_windows[i];
    if (!s->handle) continue;
    struct u32_window *w=u32_window(s->handle);
    if (!gdi_leased || !resident_window_eligible(w) || w->surface.pixels!=s->shared ||
        w->surface.width!=s->native.width || w->surface.height!=s->native.height)
      resident_window_drop(s);
  }
}
static void resident_windows_update(void) {
  if (!gdi.resident_id || !u32_gdi || u32_gdi->version<7 || !u32_gdi->move) return;
  resident_windows_check();
  for (UINT i=0;i<U32_WINDOWS;i++) {
    struct u32_window *w=&u32_windows[i];
    if (!resident_window_eligible(w) || resident_window_find(w->handle)) continue;
    UINT slot=0;
    while (slot<31 && resident_windows[slot].handle) slot++;
    if (slot==31) {
      resident_refused_record("window","slots",w->handle,w->surface.width,w->surface.height,0);
      return;
    }
    struct ciuki_present2d q={.size=sizeof(q),.operation=CIUKI_PRESENT2D_CREATE,
        .source=CIUKI_PRESENT2D_OFFSCREEN,.width=w->surface.width,.height=w->surface.height};
    DWORD e=resident_submit(&q);
    if (e || !q.id) {
      resident_refused_record("window","create",w->handle,w->surface.width,w->surface.height,e ? e : 5u);
      continue;
    }
    struct resident_window *s=&resident_windows[slot];
    DWORD pitch=(q.width*(gdi.bpp/8)+3u)&~3u;
    void *pixels=u32_alloc(pitch*q.height);
    if (!pixels) {
      resident_refused_record("window","memory",w->handle,q.width,q.height,8);
      q.operation=CIUKI_PRESENT2D_DESTROY; (void)resident_submit(&q); continue;
    }
    *s=(struct resident_window){.handle=w->handle,.shared=w->surface.pixels,.id=q.id,
        .native={pixels,q.width,q.height,pitch,gdi.bpp==32 ? U32_SURFACE_XRGB8888 :
            gdi.x555 ? U32_SURFACE_XRGB1555 : U32_SURFACE_RGB565,-1}};
    BOOL moved=u32_gdi->move(&w->surface,&s->native);
    if (!moved || !u32_gdi_resident_surface(&s->native,resident_gdi_call,&s->id)) {
      resident_refused_record("window",moved ? "bind" : "move",w->handle,q.width,q.height,0);
      if (moved && !u32_gdi->move(&s->native,&w->surface)) u32_dcs_retarget(w);
      (void)u32_gdi_resident_surface(&s->native,0,0);
      q.operation=CIUKI_PRESENT2D_DESTROY; (void)resident_submit(&q);
      u32_free(pixels); *s=(struct resident_window){0}; continue;
    }
    display_record("gdi-resident-window",w->handle,q.width,q.height,gdi.bpp,1,0);
  }
}
/* The last lease token/generation a DirectDraw or OpenGL frame reached
 * (written by their presenting threads, read under USER). */
void W32API w32_user_display_presented(DWORD token, DWORD generation) {
  __atomic_store_n(&app_generation, generation, __ATOMIC_SEQ_CST);
  __atomic_store_n(&app_token, token, __ATOMIC_SEQ_CST);
  __atomic_add_fetch(&app_serial,1,__ATOMIC_SEQ_CST);
}
static BOOL gdi_lease(struct dd_lease *out) {
  if (!gdi_leased)
    return 0;
  for (UINT i = 0; i < u32_window_end; i++) {
    struct u32_window *w = &u32_windows[i];
    if (w->handle && !w->parent && !w->destroying && w->lease.active && w->lease.token) {
      *out = w->lease;
      return 1;
    }
  }
  return 0;
}
static uint64_t gdi_area(const RECT *r) {
  return (uint64_t)(r->right - r->left) * (uint64_t)(r->bottom - r->top);
}
/* fx-hlplay round 2-3: the primary surface of a 16- or 32-bit lease.
 *
 * On a Windows 98 16-bit full-screen mode GDI draws window DCs into the
 * primary surface, in the mode's own format (Microsoft Learn,
 * IDirectDraw7::GetGDISurface: "the surface memory that GDI is treating as
 * the primary surface"); a same-format SRCCOPY is a row copy (Wine 10.0
 * dibdrv primitives.c copy_rect_16: memmove per row). Here a buffer in the
 * lease's own layout (RGB565, or XRGB1555 on a 5:5:5 mode since round 4;
 * the lease pitch) is that surface while one
 * window of this process covers the whole leased screen with nothing of this
 * process above it (Half-Life's engine window, 640x480x16): its DCs draw
 * straight into it and its damage goes to FRAME without composition.
 * Before, every frame was drawn into the XRGB8888 window surface (16->32),
 * composed back to RGB565 here (32->16) and copied once more by the kernel.
 * The move between the two surfaces converts the pixels once and rebinds
 * the window's DCs under the GDI lock (w32_gdi_move_surface), so a drawing
 * thread never loses a blit. The window surface is brought up to date when
 * the window stops qualifying: another window of the process above it, a
 * move, resize or hide, ScrollWindowEx's pixel move, the end of the lease.
 *
 * Round 3: the same for a 32-bit lease (XRGB8888 at the lease pitch), and
 * the primary surface is double-buffered. The window's DCs draw into a back
 * buffer in the lease's layout (gdi.back); before each FRAME the presenter
 * copies the rectangles it submits from the back buffer into the screen copy
 * (gdi.pixels) under the GDI lock (u32_gdi->copy, w32_gdi_copy_surface).
 * FRAME therefore reads complete blits only while the game draws its next
 * frame into the back buffer: no frame is torn between two game frames. The
 * copy runs where the presenter runs: on the drawing thread itself right
 * after its outermost GDI call (the unlock hook, Wine 10.0 dibdrv/dc.c
 * unlock_surface's flush point), or on another GUI thread's flush, between
 * two blits. fbdev offers no generic vertical-blank wait, so the swap is at
 * the end of the game's frame; FRAME keeps its 60 Hz pacing. A frame takes
 * three passes (the game's blit, this copy, the kernel's write), one fewer
 * than the four of composing XRGB8888 window surfaces. */
static struct u32_surface primary;
static HWND primary_root;
/* fx-hlblack: which storage PRIMARY is. TRUE: the lease shadow bound to the
 * resident front (gdi-resident-primary; every draw reaches VRAM through the
 * GDI binding). FALSE: the RAM back buffer (gdi-primary), entered while the
 * kernel offered no resident storage; its pixels reach the screen only
 * through primary_swap. The resident id alone does not tell them apart: it
 * can appear after the back buffer was entered (the accelerator finishes its
 * initialisation after the grant). */
static BOOL primary_resident;
static BOOL drawn_over_others(const struct u32_window *w); /* fx-hltrain round 2 */
#ifdef W32_HOST_MODEL
UINT u32_primary_evaluations; /* host tests: primary_qualifies runs */
BOOL u32_primary_memo_off;    /* host tests: the answer recomputed on every call (before fx-hlshell round 2) */
#endif
static BOOL primary_qualifies(struct u32_window *w) {
  struct dd_lease l;
#ifdef W32_HOST_MODEL
  if (w && w->handle) u32_primary_evaluations++;
#endif
  /* fx-hltrain round 2: the primary window's surface becomes the screen,
   * every pixel of it. A window that has not drawn all of its surface yet
   * while another window of the program shows below it (a page just shown
   * above the launcher: the fresh surface is black) stays composed by what
   * it has drawn until it has drawn everything (the presenter looks again
   * at every frame). The window that holds the lease is the primary surface
   * from the grant (a game's window that only ever blits frames), and so is
   * a window with nothing below it. */
  if (w && w->handle && !w->parent && !w->pixel_format && drawn_over_others(w))
    return 0;
  if (!w || !w->handle || w->parent || w->destroying || !w->surface.pixels ||
      w->pixel_format || w->surface.format != U32_SURFACE_XRGB8888 || !IsWindowVisible(w->handle) ||
      IsIconic(w->handle) || !gdi_leased || !gdi.token || !gdi.pixels || gdi.halted ||
      (gdi.bpp != 16 && gdi.bpp != 32) || !u32_gdi || u32_gdi->version < 7 || !u32_gdi->move ||
      !u32_gdi->copy ||
      !gdi_lease(&l) || l.token != gdi.token || l.generation != gdi.generation)
    return 0;
  POINT o = u32_surface_origin(w);
  if (o.x || o.y || w->surface.width != gdi.width || w->surface.height != gdi.height)
    return 0;
  RECT screen = {0, 0, (LONG)gdi.width, (LONG)gdi.height};
  /* fx-ddrawtop round 2: "above" in the composition order (compose_key):
   * the lease holder under the foreground peer is not the whole screen. */
  UINT above;
  const struct u32_window *peer = compose_peer(&above);
  uint64_t key = compose_key(w, peer, above);
  for (UINT i = 0; i < U32_WINDOWS; i++) {
    struct u32_window *q = &u32_windows[i];
    RECT r, hit;
    if (q == w || !q->handle || q->parent || q->destroying || compose_key(q, peer, above) <= key ||
        !IsWindowVisible(q->handle) || IsIconic(q->handle) || !GetWindowRect(q->handle, &r))
      continue;
    if (IntersectRect(&hit, &r, &screen))
      return 0;
  }
  return 1;
}
/* The window surface takes the screen's pixels back and its DCs draw there
 * again. Nothing is published: the screen already shows these pixels, and
 * the desktop, suspended by the lease, composes every surface again when it
 * gets the screen back. */
static BOOL primary_leave(void) {
  if (!primary_root)
    return 1;
  struct u32_window *w = u32_window(primary_root);
  if (!w || w->destroying || !w->surface.pixels) {
    primary_root = 0;
    primary_resident = 0;
    (void)u32_gdi_resident_surface(&primary,0,0);
    return 1; /* destroyed: its DCs were released with it */
  }
  if (!u32_gdi->move(&primary, &w->surface)) {
    if (gdi.resident_error==11 || gdi.resident_error==16) return 0;
    if (!primary_resident || !resident_handle_lost(gdi.resident_id)) {
      gdi.halted=1;
      return 0;
    }
    resident_abandon(&primary,w); /* fx-hlblack: the front it was bound to is gone */
  }
  primary_root=0;
  if (primary_resident || gdi.resident_id) (void)u32_gdi_resident_surface(&primary,0,0);
  primary_resident=0;
  display_record("gdi-primary-leave", w->handle, gdi.width, gdi.height, gdi.bpp, 0, 0);
  return 1;
}
static struct u32_surface screen_surface(uint8_t *pixels) {
  return (struct u32_surface){pixels, gdi.width, gdi.height, gdi.pitch,
                              gdi.bpp == 32 ? U32_SURFACE_XRGB8888 :
                              gdi.x555 ? U32_SURFACE_XRGB1555 : U32_SURFACE_RGB565, -1};
}
static void primary_enter(struct u32_window *w) {
  if (gdi.resident_id) {
    primary=screen_surface(gdi.pixels);
    if (!u32_gdi->move(&w->surface,&primary)) {
      resident_refused_record("primary","move",w->handle,gdi.width,gdi.height,0);
      return;
    }
    if (u32_gdi_resident_surface(&primary,resident_gdi_call,0)) {
      primary_root=w->handle;
      primary_resident=1;
      display_record("gdi-resident-primary",w->handle,gdi.width,gdi.height,gdi.bpp,1,0);
      return;
    }
    resident_refused_record("primary","bind",w->handle,gdi.width,gdi.height,0);
    if (!u32_gdi->move(&primary,&w->surface)) u32_dcs_retarget(w);
    return;
  }
  DWORD bytes = gdi.pitch * gdi.height;
  if (bytes > gdi.back_bytes) {
    u32_free(gdi.back);
    gdi.back = u32_alloc(bytes);
    gdi.back_bytes = gdi.back ? bytes : 0;
    if (!gdi.back)
      return; /* the window keeps composing its own surface */
  }
  primary = screen_surface(gdi.back);
  if (!u32_gdi->move(&w->surface, &primary))
    return;
  /* The screen copy starts equal to the back buffer; what the screen does
   * not show yet is still in the pending damage. */
  struct u32_surface front = screen_surface(gdi.pixels);
  RECT all = {0, 0, (LONG)gdi.width, (LONG)gdi.height};
  if (!u32_gdi->copy(&primary, &front, &all)) {
    if (!u32_gdi->move(&primary, &w->surface))
      u32_dcs_retarget(w);
    return;
  }
  primary_root = w->handle;
  primary_resident = 0;
  display_record("gdi-primary", w->handle, gdi.width, gdi.height, gdi.bpp, 1, 0);
}
/* Before FRAME takes AREA of the screen copy: the back buffer's complete
 * blits, under the GDI lock. */
static BOOL primary_swap(const RECT *area) {
  if (!primary_root || primary_resident)
    return 1;
  struct u32_surface front = screen_surface(gdi.pixels);
  if (!u32_gdi->copy(&primary, &front, area))
    return 0;
  /* fx-hlblack: SHOW presents the resident front, which holds only what was
   * written to it. A back-buffered primary is RAM: its damage is uploaded
   * (the WRITE gdi_compose uses for a window without resident storage)
   * before gdi_submit shows the front. Trial upd13f (Half-Life launcher,
   * 640x480x16; Quake III's 800x600 GDI phase): the id appeared after
   * gdi-primary, this function returned without a copy, and every SHOW
   * flipped to the cleared allocation: a black screen for the whole session. */
  if (gdi.resident_id) {
    RECT r = {area->left < 0 ? 0 : area->left, area->top < 0 ? 0 : area->top,
              area->right > (LONG)gdi.width ? (LONG)gdi.width : area->right,
              area->bottom > (LONG)gdi.height ? (LONG)gdi.height : area->bottom};
    gdi.compose_primary = gdi.resident_id;
    gdi.compose_error = 0;
    if (r.left < r.right && r.top < r.bottom) {
      struct ciuki_present2d q={.size=sizeof(q),.operation=CIUKI_PRESENT2D_WRITE,.id=gdi.resident_id,
          .primary=gdi.resident_id,.x=r.left,.y=r.top,.width=(DWORD)(r.right-r.left),.height=(DWORD)(r.bottom-r.top),
          .address=U32_PTR(gdi.pixels+(DWORD)r.top*gdi.pitch+(DWORD)r.left*(gdi.bpp/8)),.pitch=gdi.pitch};
      gdi.compose_error = resident_primary_submit(&q);
    }
  }
  return 1;
}
/* fx-hlblack: the kernel forgot this lease's resident allocations
 * (display_present.c resident_forget: composition by the desktop, a cache
 * epoch change, a 3D takeover) and resident_begin received a new primary.
 * Windows model: the display surface was lost, so every window repaints
 * (Microsoft Learn, WM_DISPLAYCHANGE / IDirectDrawSurface7::Restore: a lost
 * surface's memory is undefined after it is restored and the owner redraws
 * it; Windows 98 sends WM_PAINT to every window when the screen returns).
 * The RAM staging image of each resident window is the last picture USER
 * still owns: it goes back to the window surface without a readback (the
 * handle is dead; a READ would fail and poison the binding), the bindings
 * are detached (clearing any latched fault), the windows are invalidated
 * and the next composition is complete. The trial showed the alternative:
 * a COPY from a dead window handle is EINVAL, eight of them stopped the
 * presenter (gdi-halted error=22) and the screen stayed black. */
static void gdi_drop_all(void);
static void resident_detach(void) {
  for (UINT i=0;i<31;i++) {
    struct resident_window *s=&resident_windows[i];
    if (!s->handle) continue;
    struct u32_window *w=u32_window(s->handle);
    resident_abandon(&s->native,w && !w->destroying && w->surface.pixels==s->shared ? w : 0);
    u32_free(s->native.pixels);
    *s=(struct resident_window){0};
  }
  if (primary_root && primary_resident) {
    struct u32_window *w=u32_window(primary_root);
    resident_abandon(&primary,w && !w->destroying && w->surface.pixels ? w : 0);
    primary_root=0;primary_resident=0;
  }
}
static void resident_recover(void) {
  gdi.resident_lost=0;
  gdi.resident_recoveries++;
  resident_detach();
  /* A back-buffered primary keeps its whole image in RAM: upload it all. */
  gdi.full=1;gdi.damaged=1;gdi.n=0;
  gdi.retry=0;
  display_record("gdi-resident-lost",0,gdi.width,gdi.height,gdi.bpp,1,0);
}
/* fx-hlblack2: is the desktop composing this lease (display_present.c
 * compose: a window of the program above its drawable, a system dialog)?
 * While it does, the kernel answers every request of the holder EAGAIN
 * (admission) and has forgotten the resident storage (resident_forget); the
 * desktop draws this process's windows from their window surfaces. A window
 * whose picture lives elsewhere (a resident window's VRAM and staging image,
 * the primary's lease-format buffer) showed the image of the moment it left
 * its window surface: the Half-Life launcher behind its quit dialog, trial
 * upd13f. Windows 98 has one screen surface and no such copy to go stale;
 * here, as soon as the composition is known, every picture returns to its
 * window surface (the staging image follows every engine draw, gdi32
 * resident.c, so no readback is needed), the windows are damaged and
 * invalidated, and USER presents nothing until the desktop gives the screen
 * back; then a new primary is looked up and everything is composed again.
 * The probe is a one-pixel READ without a front proof: admission runs first,
 * so EAGAIN means a composition or its transfer, whatever the handle is.
 * No ABI change. It runs after an EAGAIN answer, at most every
 * COMPOSE_WATCH_MS while a picture lives outside its window surface, and
 * every COMPOSE_POLL_MS during a composition (u32_display_gdi_due). */
#define COMPOSE_WATCH_MS 250
#define COMPOSE_POLL_MS 100
static BOOL primary_leave(void);
static BOOL desktop_composes(void) {
  DWORD now=u32_ticks();
  if (gdi.composed) {
    if ((int32_t)(now-gdi.probe_at)<COMPOSE_POLL_MS) return 1;
  } else if (!gdi.again) {
    BOOL outside=primary_root!=0;
    for (UINT i=0;!outside && i<31;i++) outside=resident_windows[i].handle!=0;
    if (!outside || (int32_t)(now-gdi.probe_at)<COMPOSE_WATCH_MS) return 0;
  }
  uint8_t pixel[4];
  /* Handle 0 never exists: outside a composition the answer is EACCES
   * before any engine work. */
  struct ciuki_present2d q={.size=sizeof(q),.operation=CIUKI_PRESENT2D_READ,.width=1,.height=1,
      .address=U32_PTR(pixel),.pitch=4};
  BOOL composing=resident_submit(&q)==11;
  gdi.probe_at=now;gdi.again=0;
  if (composing && !gdi.composed) {
    resident_detach();
    HWND back=primary_root;
    if (back && !primary_leave()) return 0; /* a RAM back buffer: retried at the next pass */
    struct u32_window *w=back ? u32_window(back) : 0;
    if (w && !w->destroying && w->surface.pixels) /* primary_leave publishes nothing */
      u32_region_add(&w->damage,(RECT){0,0,(LONG)w->surface.width,(LONG)w->surface.height});
    gdi.composed=1;
    gdi_drop_all();
    display_record("gdi-desktop-composes",0,gdi.width,gdi.height,gdi.bpp,1,0);
  } else if (!composing && gdi.composed) {
    gdi.composed=0;
    /* The kernel forgot the resident storage when the composition began. */
    gdi.resident_serial=__atomic_load_n(&app_serial,__ATOMIC_SEQ_CST)-1u;
    gdi.resident_refused=0;
    gdi.full=1;gdi.damaged=1;gdi.n=0;gdi.retry=0;
    display_record("gdi-desktop-composes",0,gdi.width,gdi.height,gdi.bpp,0,0);
  }
  return gdi.composed;
}
static void back_free(void) {
  u32_free(gdi.back);
  gdi.back = 0;
  gdi.back_bytes = 0;
}
/* The surface ROOT's DCs draw on. */
const struct u32_surface *u32_display_target(struct u32_window *root) {
  struct resident_window *s=resident_window_find(root ? root->handle : 0);
  if (s) return &s->native;
  return root && primary_root && root->handle == primary_root ? &primary : &root->surface;
}
BOOL u32_display_primary(const struct u32_window *root) {
  return root && ((primary_root && root->handle == primary_root) || resident_window_find(root->handle));
}
/* Before anything writes ROOT's window surface itself or replaces it. */
BOOL u32_display_primary_release(struct u32_window *root) {
  struct resident_window *s=resident_window_find(root ? root->handle : 0);
  if (s && !resident_window_drop(s)) return 0;
  if (root && primary_root && root->handle==primary_root)
    return primary_leave();
  return 1;
}
/* A hardware ICD OPEN can reuse every resident row. Preserve all retained
 * window images before the renderer asks the kernel to transfer that heap.
 * A software GL implementation continues drawing on the ordinary surfaces. */
BOOL u32_display_gpu_handoff(void) {
  if (!resident_windows_drop() || !primary_leave()) return 0;
  gdi.resident_id=0;
  return 1;
}
/* fx-hlshell round 2: primary_qualifies' answer per generation of its inputs.
 *
 * Trial boot 141, Half-Life's launcher menu and settings dialogs:
 * user32.dll!primary_qualifies was user32's largest item (7377 samples in the
 * prof64 top lists, absent from boot 137's). primary_update ran it for every
 * window slot at every present and at every u32_display_cache call, and each
 * run walked every window again (drawn_over_others and the windows above),
 * through IsWindowVisible, IsIconic and GetWindowRect, which find a window by
 * a linear search of the 512 slots. The answer changes only when one of its
 * inputs does: the stacking, placement, style (shown, minimized), surface,
 * drawn state and lease of a top-level window, or the GDI lease state. The
 * generation below is those inputs, compared exactly at every present (one
 * pass over the slots, no lookup); a qualifying primary window and "no window
 * qualifies" are kept for the generation they were computed in, as Wine 10.0
 * keeps a DC's visible region: dlls/win32u/dce.c recomputes it
 * (update_visible_region) only from update_dc when the DC is dirty, and
 * invalidate_dce ("called from SetWindowPos()") marks it dirty; a paint alone
 * reuses it. A child window counts only by its existence: every loop of
 * primary_qualifies skips children. */
struct primary_input {
  HWND handle, parent;
  const void *pixels, *menu;
  RECT rect, drawn;
  UINT z;
  DWORD style, exstyle, width, height, format, lease_active, lease_token, lease_generation;
  BOOL destroying, partial;
  int pixel_format;
};
static struct primary_input primary_inputs[U32_WINDOWS];
static struct {
  UINT end;
  BOOL leased, halted, resident_windows;
  DWORD token, generation, width, height, bpp;
  const void *pixels, *ops;
  HWND peer; /* fx-ddrawtop round 2: the composition order's foreground peer */
} primary_state;
static UINT primary_generation = 1;
static struct { UINT generation; HWND root; } primary_root_memo;
static UINT primary_none_memo; /* the generation in which no window qualified (0: none) */
static struct drawn_part *drawn_part_of(const struct u32_window *w);
static BOOL primary_inputs_changed(void) {
  BOOL changed = 0;
  BOOL resident = 0;
  for (UINT i = 0; i < 31; i++) if (resident_windows[i].handle) resident = 1;
  UINT above;
  const struct u32_window *peer_window = compose_peer(&above);
  HWND peer = peer_window ? peer_window->handle : 0;
  if (primary_state.peer != peer) {
    primary_state.peer = peer;
    changed = 1;
  }
  if (primary_state.end != u32_window_end || primary_state.leased != gdi_leased ||
      primary_state.halted != gdi.halted || primary_state.resident_windows != resident ||
      primary_state.token != gdi.token || primary_state.generation != gdi.generation ||
      primary_state.width != gdi.width || primary_state.height != gdi.height || primary_state.bpp != gdi.bpp ||
      primary_state.pixels != gdi.pixels || primary_state.ops != (const void *)u32_gdi) {
    primary_state.end = u32_window_end; primary_state.leased = gdi_leased; primary_state.halted = gdi.halted;
    primary_state.resident_windows = resident; primary_state.token = gdi.token; primary_state.generation = gdi.generation;
    primary_state.width = gdi.width; primary_state.height = gdi.height; primary_state.bpp = gdi.bpp;
    primary_state.pixels = gdi.pixels; primary_state.ops = u32_gdi;
    changed = 1;
  }
  for (UINT i = 0; i < u32_window_end && i < U32_WINDOWS; i++) {
    struct u32_window *w = &u32_windows[i];
    struct primary_input now;
    w32_fill(&now, 0, sizeof(now));
    now.handle = w->handle; now.parent = w->parent;
    if (w->handle && !w->parent) {
      now.pixels = w->surface.pixels; now.menu = w->menu; now.rect = w->rect; now.drawn = w->drawn; now.z = w->z;
      now.style = w->style; now.exstyle = w->exstyle; now.width = w->surface.width; now.height = w->surface.height;
      now.format = (DWORD)w->surface.format; now.lease_active = w->lease.active; now.lease_token = w->lease.token;
      now.lease_generation = w->lease.generation; now.destroying = w->destroying; now.pixel_format = w->pixel_format;
      now.partial = drawn_part_of(w) != 0;
    }
    const uint8_t *a = (const uint8_t *)&now, *b = (const uint8_t *)&primary_inputs[i];
    BOOL same = 1;
    for (UINT k = 0; k < sizeof(now) && same; k++) same = a[k] == b[k];
    if (!same) { primary_inputs[i] = now; changed = 1; }
  }
  if (changed && !++primary_generation) primary_generation = 1;
  return changed;
}
static BOOL primary_memo_on(void) {
#ifdef W32_HOST_MODEL
  if (u32_primary_memo_off) return 0;
#endif
  return 1;
}
/* A window above, a move, a hide: stop drawing on the screen copy at once
 * (u32_display_cache runs after every z-order, placement and lease change;
 * the generation sees the change there or at the next present). */
static void primary_check(void) {
  if (!primary_root)
    return;
  (void)primary_inputs_changed();
  if (primary_memo_on() && primary_root_memo.generation == primary_generation && primary_root_memo.root == primary_root)
    return;
  if (primary_qualifies(u32_window(primary_root))) {
    primary_root_memo.generation = primary_generation; primary_root_memo.root = primary_root;
    return;
  }
  primary_root_memo.root = 0;
  primary_leave();
}
static void primary_update(void) {
  primary_check();
  for (UINT i=0;i<31;i++) if (resident_windows[i].handle) return;
  if (primary_root || !gdi_leased || !gdi.pixels || (gdi.bpp != 16 && gdi.bpp != 32))
    return;
  (void)primary_inputs_changed();
  if (primary_memo_on() && primary_none_memo == primary_generation)
    return;
  for (UINT i = 0; i < U32_WINDOWS; i++)
    if (primary_qualifies(&u32_windows[i])) {
      primary_enter(&u32_windows[i]);
      return;
    }
  primary_none_memo = primary_generation;
}
/* Screen damage R of the lease. Merge only while the union stays inside
 * INSIDE (a union across windows could cover pixels no GDI window owns: the
 * program's own frame) and, fx-hlfix, only while it does not mostly cover
 * pixels nobody drew: an animation in one corner and a button in the other
 * stay two small rectangles instead of one full-screen frame per paint. */
static void gdi_dirty(RECT r, RECT inside) {
  if (IsRectEmpty(&r))
    return;
  gdi.damaged = 1;
  UINT best = GDI_RECTS;
  uint64_t growth = 0;
  for (UINT i = 0; i < gdi.n; i++) {
    RECT both, cut;
    UnionRect(&both, &gdi.dirty[i], &r);
    if (!IntersectRect(&cut, &both, &inside) || !EqualRect(&cut, &both))
      continue;
    uint64_t parts = gdi_area(&gdi.dirty[i]) + gdi_area(&r), whole = gdi_area(&both);
    if (whole <= 2 * parts) {
      gdi.dirty[i] = both;
      return;
    }
    if (best == GDI_RECTS || whole - parts < growth) {
      best = i;
      growth = whole - parts;
    }
  }
  if (gdi.n < GDI_RECTS)
    gdi.dirty[gdi.n++] = r;
  else if (best < GDI_RECTS)
    UnionRect(&gdi.dirty[best], &gdi.dirty[best], &r);
  else
    gdi.full = 1; /* too many separate updates: recompose the whole screen */
}
/* fx-hltrain: a top-level window is on the leased screen only where its
 * program has drawn.
 *
 * Windows 98 has one screen surface. A window that is shown changes no
 * pixel by itself: the screen keeps what was there until the window's
 * WM_ERASEBKGND and WM_PAINT handlers draw (Microsoft Learn, "When to Draw
 * in a Window": the system "marks the affected portion of the window as
 * ready for updating and, at the next opportunity, sends a WM_PAINT
 * message"; the drawing is the application's,
 * https://learn.microsoft.com/en-us/windows/win32/gdi/when-to-draw-in-a-window).
 * Here every top-level window has its own
 * surface, zero (black) when the kernel makes it, and the presenter
 * composes the surfaces: a window composed at its show put a black
 * rectangle on the screen until its handlers had drawn. Trial upd13h, the
 * Half-Life launcher: every section of the menu is a 640x480 dialog; the
 * owner saw the screen "refresh" and the new section arrive late (the
 * handlers load and blit their bitmaps for several hundred milliseconds:
 * "[3d] prof pid=26 ... user=583" in the second the New Game page opened).
 *
 * DRAWN is the bounding box of the window's damage since its surface was
 * made (paint.c flush; the whole surface after a resize, whose new surface
 * carries the old bits and the class background). The composition takes a
 * window's pixels inside it only: outside it the windows below stay, as
 * the screen under an unpainted window does on Windows. A window whose
 * pixels belong to an OpenGL driver is exempt (it occludes with the
 * neutral picture until its first frame, gdi_compose). */
/* Round 2: inside the box, exactly what was drawn. A window that paints its
 * controls one by one before (or without) its background showed its fresh
 * surface, black, between them. While a top-level window's surface is only
 * partly drawn, the rectangles drawn so far are kept here (an exact union,
 * paint.c u32_region_add) and the composition copies those only: between
 * them the windows below stay, as the old screen contents do on Windows
 * until WM_ERASEBKGND paints the class background brush there. The entry
 * goes when the union covers the surface (the usual case: one background
 * erase), when the surface is replaced or the window is gone. Without a
 * free entry, or past U32_RECTS separate pieces, the box alone decides. */
#define DRAWN_PARTS 16
static struct drawn_part {
  HWND handle;
  const void *pixels;
  struct u32_region region;
} drawn_parts[DRAWN_PARTS];
static struct drawn_part *drawn_part_of(const struct u32_window *w) {
  for (UINT i = 0; i < DRAWN_PARTS; i++)
    if (drawn_parts[i].handle && drawn_parts[i].handle == w->handle) {
      if (drawn_parts[i].pixels == w->surface.pixels)
        return &drawn_parts[i];
      drawn_parts[i].handle = 0; /* another surface: its box is what counts */
    }
  return 0;
}
static BOOL drawn_rect(const struct u32_window *w, RECT *out);
/* W has not drawn its whole surface and another window shows below it. */
static BOOL drawn_over_others(const struct u32_window *w) {
  RECT whole = {0, 0, (LONG)w->surface.width, (LONG)w->surface.height}, below, hit;
  if (EqualRect(&w->drawn, &whole) && !drawn_part_of(w))
    return 0;
  if (w->lease.active)
    return 0; /* the lease's own window: the leased screen is its surface from the grant */
  POINT o = u32_surface_origin((struct u32_window *)w);
  OffsetRect(&whole, o.x, o.y);
  UINT above; /* fx-ddrawtop round 2: below in the composition order */
  const struct u32_window *peer = compose_peer(&above);
  uint64_t key = compose_key(w, peer, above);
  for (UINT i = 0; i < U32_WINDOWS; i++) {
    struct u32_window *q = &u32_windows[i];
    if (q == w || !q->handle || q->parent || q->destroying || !q->surface.pixels || compose_key(q, peer, above) >= key ||
        !IsWindowVisible(q->handle) || IsIconic(q->handle))
      continue;
    if (drawn_rect(q, &below) && IntersectRect(&hit, &below, &whole))
      return 1;
  }
  return 0;
}
static void drawn_part_add(struct u32_window *w, RECT r, RECT whole, BOOL first) {
  struct drawn_part *p = drawn_part_of(w);
  if (first) {
    if (p) p->handle = 0;
    p = 0;
    if (EqualRect(&r, &whole))
      return;
    for (UINT i = 0; i < DRAWN_PARTS && !p; i++) {
      struct u32_window *other = drawn_parts[i].handle ? u32_window(drawn_parts[i].handle) : 0;
      if (!other || other->destroying || other->surface.pixels != drawn_parts[i].pixels)
        p = &drawn_parts[i];
    }
    if (!p)
      return;
    p->handle = w->handle;
    p->pixels = w->surface.pixels;
    p->region.n = 0;
  }
  if (!p)
    return;
  u32_region_add(&p->region, r);
  if (p->region.n == 1 && EqualRect(&p->region.r[0], &whole))
    p->handle = 0; /* complete */
}
void u32_display_drawn(struct u32_window *root, RECT r) {
  if (!root || root->parent || IsRectEmpty(&r))
    return;
  RECT whole = {0, 0, (LONG)root->surface.width, (LONG)root->surface.height};
  if (!IntersectRect(&r, &r, &whole))
    return;
  RECT before = root->drawn;
  drawn_part_add(root, r, whole, IsRectEmpty(&before));
  if (IsRectEmpty(&root->drawn))
    root->drawn = r;
  else
    UnionRect(&root->drawn, &root->drawn, &r);
  /* The window's place on the leased screen changed (it appeared, or grew):
   * recorded now, so that hiding it later exposes what it covered. Nothing
   * is exposed here: the damage that made it grow is composed anyway. */
  if (gdi_leased && !EqualRect(&before, &root->drawn))
    placement_drawn(root);
}
/* The screen rectangle of W's drawn pixels; FALSE: none yet. */
static BOOL drawn_rect(const struct u32_window *w, RECT *out) {
  POINT o = u32_surface_origin((struct u32_window *)w);
  RECT r = w->pixel_format ? (RECT){0, 0, (LONG)w->surface.width, (LONG)w->surface.height} : w->drawn;
  if (IsRectEmpty(&r))
    return 0;
  OffsetRect(&r, o.x, o.y);
  *out = r;
  return 1;
}
/* fx-hltrain round 2: the part of screen rectangle R that top-level window
 * W shows: R less what the windows above W cover (an OpenGL window its
 * whole rectangle, a GDI window what it has drawn). Windows 98: a window's
 * visible region excludes the windows above it, and a DC draws only inside
 * it (Wine 10.0 server/window.c get_visible_region subtracts the windows
 * above from a window's visible region). Before, the
 * damage of a covered window was composed all the same: with the game's
 * OpenGL window above the Half-Life launcher, each frame of the launcher's
 * animation thread sent the launcher's pixels to the leased screen, over
 * the game's picture (host model: six frames for six animation frames).
 * Scratch under the USER lock. */
static struct u32_region uncovered_scratch;
static const struct u32_region *uncovered(struct u32_window *w, RECT r) {
  struct u32_region *out = &uncovered_scratch;
  out->n = 0;
  if (IsRectEmpty(&r))
    return out;
  out->r[0] = r;
  out->n = 1;
  /* fx-ddrawtop round 4 (review F1): as root_obscured, the peer is
   * covered only by what is above it in the composition order. */
  UINT above;
  const struct u32_window *peer = compose_peer(&above);
  if (peer != w)
    peer = 0;
  uint64_t key = peer ? compose_key(w, peer, above) : 0;
  for (UINT j = 0; j < U32_WINDOWS && out->n; j++) {
    struct u32_window *q = &u32_windows[j];
    if (q == w || !q->handle || q->parent || q->destroying || !q->surface.pixels ||
        !IsWindowVisible(q->handle) || IsIconic(q->handle))
      continue;
    /* fx-ddrawtop round 2: the desktop shows the foreground peer above the
     * lease holders and, round 4, the program's other windows of their
     * band (compose_peer); their GDI pixels do not hide its paints.
     * fx-hlmenu3: otherwise Windows' stacking (stacked_above). Band first
     * alone, a WS_EX_TOPMOST frame covered the dialog it owns, and every
     * paint of that dialog was dropped here (trial upd13q, boot 147). */
    if (peer ? compose_key(q, peer, above) < key : !stacked_above(q, w))
      continue;
    RECT box;
    if (!drawn_rect(q, &box))
      continue;
    const struct drawn_part *part = q->pixel_format ? 0 : drawn_part_of(q);
    if (!part) {
      u32_region_sub(out, box);
      continue;
    }
    POINT o = u32_surface_origin(q);
    for (UINT k = 0; k < part->region.n && out->n; k++) {
      RECT piece = part->region.r[k];
      OffsetRect(&piece, o.x, o.y);
      u32_region_sub(out, piece);
    }
  }
  return out;
}
/* ROOT's damage R (root-surface coordinates) as screen pixels of the lease. */
void u32_display_gdi_damage(struct u32_window *root, RECT r) {
  if (!gdi_leased || !root || root->parent)
    return;
  POINT o = u32_surface_origin(root);
  OffsetRect(&r, o.x, o.y);
  RECT inside = {o.x, o.y, o.x + (LONG)root->surface.width, o.y + (LONG)root->surface.height};
  const struct u32_region *shown = uncovered(root, r); /* fx-hltrain round 2 */
  for (UINT i = 0; i < shown->n; i++)
    gdi_dirty(shown->r[i], inside);
}
static BOOL app_frames(void) {
  return gdi.token && __atomic_load_n(&app_token, __ATOMIC_SEQ_CST) == gdi.token &&
         __atomic_load_n(&app_generation, __ATOMIC_SEQ_CST) == gdi.generation;
}
/* fx-gamemenus: a top-level window of this process appeared, disappeared,
 * moved, changed size or changed its place in the stacking order while the
 * process holds the lease. Windows 98 has one screen surface: what a hidden,
 * moved or destroyed window covered is exposed and the windows below repaint
 * it; a window shown or raised paints its own area. Here every top-level
 * window keeps its pixels in its own surface and the presenter composes them,
 * so the screen needs only the composition of the area that changed: the old
 * and the new rectangle, as Wine 10.0 server/window.c expose_window repaints
 * the union of the old and new visible regions of a composited window.
 * Without it the leased screen kept the pixels of closed dialogs (the
 * Half-Life launcher's video modes list under its video page, upd12h) and
 * showed a moved dialog only where it painted again afterwards.
 * Over a program that presents its own frames (DirectDraw, OpenGL) only the
 * parts other GDI windows still cover are recomposed: the rest belongs to
 * the program's frame, whose next present replaces it, as on a Windows 98
 * primary surface the program owns. */
static void gdi_expose(RECT r) {
  RECT screen = {0, 0, (LONG)gdi.width, (LONG)gdi.height};
  if (!gdi_leased || !gdi.width || !gdi.height || !IntersectRect(&r, &r, &screen))
    return;
  if (!app_frames()) {
    gdi_dirty(r, screen);
    return;
  }
  for (UINT i = 0; i < U32_WINDOWS; i++) {
    struct u32_window *w = &u32_windows[i];
    if (!w->handle || w->parent || w->destroying || !w->surface.pixels ||
        !IsWindowVisible(w->handle) || IsIconic(w->handle))
      continue;
    RECT inside, cut;
    if (!drawn_rect(w, &inside) || !IntersectRect(&cut, &r, &inside)) /* fx-hltrain */
      continue;
    /* Round 2: only where W is the window on top; under a window above it
     * the exposed pixels are that window's (the program's frame under an
     * OpenGL window). */
    const struct u32_region *shown = w->pixel_format ? 0 : uncovered(w, cut);
    for (UINT k = 0; shown && k < shown->n; k++)
      gdi_dirty(shown->r[k], inside);
  }
}
/* Where each top-level window was on the screen the last time USER looked:
 * its surface rectangle, whether it was composed, and its composition key
 * then (compose_key). Keys are renumbered on every restack, so only two
 * keys of the same look are compared: every look stores every key. */
static struct {
  HWND handle;
  RECT rect;
  uint64_t key;
  BOOL shown;
} placed[U32_WINDOWS];
static BOOL placed_valid;
static void placement_drawn(struct u32_window *root) {
  UINT i = (UINT)(root - u32_windows);
  if (!placed_valid || i >= U32_WINDOWS || placed[i].handle != root->handle || !placed[i].shown)
    return;
  RECT r = {0, 0, 0, 0};
  (void)drawn_rect(root, &r);
  placed[i].rect = r;
}
static void placement_check(void) {
  /* Only while this process holds the lease; its grant composes the whole
   * screen, so the first look under a lease only records. */
  if (!gdi_leased) {
    placed_valid = 0;
    return;
  }
  BOOL expose = placed_valid;
  placed_valid = 1;
  /* Scratch tables, under the USER lock like cached[] (4 KiB frame limit). */
  static BOOL shown[U32_WINDOWS], kept[U32_WINDOWS], restacked[U32_WINDOWS];
  static RECT rect[U32_WINDOWS];
  static uint64_t key[U32_WINDOWS];
  /* fx-ddrawtop round 2: the composition order (compose_key), so that the
   * peer's activation, which moves it above the game on the screen without
   * a restack, exposes what it changed. */
  UINT above;
  const struct u32_window *peer = compose_peer(&above);
  for (UINT i = 0; i < U32_WINDOWS; i++) {
    struct u32_window *w = &u32_windows[i];
    HWND handle = w->handle && !w->parent ? w->handle : 0;
    shown[i] = w->handle && !w->parent && !w->destroying && w->surface.pixels &&
               IsWindowVisible(w->handle) && !IsIconic(w->handle);
    rect[i] = (RECT){0, 0, 0, 0};
    /* fx-hltrain: a window is on the screen where it has drawn; one that
     * has drawn nothing yet has an empty rectangle there. */
    if (shown[i])
      (void)drawn_rect(w, &rect[i]);
    key[i] = shown[i] ? compose_key(w, peer, above) : 0;
    kept[i] = shown[i] && placed[i].shown && placed[i].handle == handle;
    restacked[i] = 0;
  }
  /* fx-ddrawtop round 4 (review F2): what a change of order shows anew.
   * A z-order change exposes only what it uncovers: Wine 10.0
   * server/window.c set_window_pos -> expose_window invalidates the new
   * visible region less the old one. A window shown or raised *below* W
   * uncovers nothing of W, and two windows still shown whose order swapped
   * exchange only their common rectangle. Ranks used to expose a window's
   * whole rectangle when any window appeared below it, so a MessageBox(NULL)
   * shown under a topmost DirectDraw game, and every activation of it, put
   * the game's GDI backing store over its last frame. */
  for (UINT i = 0; i < U32_WINDOWS; i++) {
    if (!kept[i])
      continue;
    for (UINT j = i + 1; j < U32_WINDOWS; j++) {
      if (!kept[j] || (placed[i].key < placed[j].key) == (key[i] < key[j]))
        continue;
      restacked[i] = restacked[j] = 1;
      RECT both;
      if (expose && IntersectRect(&both, &rect[i], &rect[j]))
        gdi_expose(both);
    }
  }
  for (UINT i = 0; i < U32_WINDOWS; i++) {
    struct u32_window *w = &u32_windows[i];
    HWND handle = w->handle && !w->parent ? w->handle : 0;
    BOOL moved = !(placed[i].handle == handle && placed[i].shown == shown[i] &&
                   (!shown[i] || EqualRect(&placed[i].rect, &rect[i])));
    placed[i].key = key[i];
    if (!moved && !restacked[i])
      continue;
    /* A window shown, hidden, moved or resized: its old and new places. */
    if (moved && expose && placed[i].shown)
      gdi_expose(placed[i].rect);
    if (moved && expose && shown[i])
      gdi_expose(rect[i]);
    /* T23 evidence, at most 48 per process: which window changed and how
     * (0 hidden or destroyed, 1 shown, 2 moved or resized, 3 restacked). */
    static UINT exposures;
    if (expose && exposures < 48 && (placed[i].shown || shown[i])) {
      extern int wsprintfA(char *, const char *, ...);
      char line[160];
      RECT o = placed[i].rect, n = rect[i];
      wsprintfA(line, "[user32] lease-expose hwnd=%u change=%u old=%d,%d-%d,%d new=%d,%d-%d,%d",
                U32_PTR(handle ? handle : placed[i].handle),
                !shown[i] ? 0u : !placed[i].shown || placed[i].handle != handle ? 1u
                : !EqualRect(&placed[i].rect, &rect[i]) ? 2u : 3u,
                (int)o.left, (int)o.top, (int)o.right, (int)o.bottom, (int)n.left, (int)n.top, (int)n.right,
                (int)n.bottom);
      u32_debug_line(line);
      exposures++;
    }
    placed[i].handle = handle;
    placed[i].rect = rect[i];
    placed[i].shown = shown[i];
  }
}
/* Compose AREA (screen pixels inside the lease) from this process's visible
 * top-level windows, bottom to top; with BLACK, uncovered pixels are black.
 * fx-hlfix: whole-word loads/stores and inline RGB565 packing; the former
 * per-pixel calls to the out-of-line byte helpers (w32_u32, w32_put16,
 * byte-wise w32_fill) made one 640x480 composition cost several ms. */
static void gdi_compose(RECT area, BOOL black) {
  DWORD primary=gdi.resident_id;gdi.compose_primary=primary;
  gdi.compose_error=0;
  struct u32_window *order[U32_WINDOWS];
  UINT n = 0, above;
  /* fx-ddrawtop round 2: the foreground peer is composed above the lease
   * holders, as the desktop stacks it (lease_peer). */
  const struct u32_window *peer = compose_peer(&above);
  for (UINT i = 0; i < U32_WINDOWS; i++) {
    struct u32_window *w = &u32_windows[i];
    if (!w->handle || w->parent || w->destroying || !w->surface.pixels || w->surface.format != 1 ||
        !IsWindowVisible(w->handle) || IsIconic(w->handle))
      continue;
    UINT at = n++;
    uint64_t key = compose_key(w, peer, above);
    while (at && compose_key(order[at - 1], peer, above) > key) {
      order[at] = order[at - 1];
      at--;
    }
    order[at] = w;
  }
  UINT bytes = gdi.bpp / 8;
  if (black && primary) {
    /* fx-hlquit: black only where no window's pixels follow. The resident
     * primary can be the page on the screen (a primary on the visible rows,
     * or the flipped page it shows), and the whole AREA filled black before
     * the windows were copied over it was seen: the launcher menu blanked
     * and redrew itself in steps (trial upd13m, boot 137, Half-Life's
     * launcher after the game, "present2d method=visible ... row=0", every
     * window composed by WRITE because the engine had no offscreen rows
     * yet). Windows 98 GDI draws each window straight over the old pixels
     * and paints the background only where no window is. What a GDI window
     * has drawn (drawn_rect and its pieces, exactly what the loop below
     * writes) is taken out; an OpenGL window keeps the black neutral
     * picture (its ICD owns the pixels). u32_region_sub may merge pieces
     * into their bounding box: the fill is then larger, never smaller. */
    static struct u32_region fill;
    fill.n = 1; fill.r[0] = area;
    for (UINT k = 0; k < n && fill.n; k++) {
      struct u32_window *w = order[k];
      RECT box;
      if (w->pixel_format || !drawn_rect(w, &box))
        continue;
      const struct drawn_part *part = drawn_part_of(w);
      if (!part) { u32_region_sub(&fill, box); continue; }
      POINT o = u32_surface_origin(w);
      for (UINT j = 0; j < part->region.n && fill.n; j++) {
        RECT piece = part->region.r[j];
        OffsetRect(&piece, o.x, o.y);
        u32_region_sub(&fill, piece);
      }
    }
    for (UINT j = 0; j < fill.n; j++) {
      RECT r = fill.r[j];
      if (!IntersectRect(&r, &r, &area))
        continue;
      struct ciuki_present2d q={.size=sizeof(q),.operation=CIUKI_PRESENT2D_FILL,.id=primary,.primary=primary,
          .x=r.left,.y=r.top,.width=(DWORD)(r.right-r.left),.height=(DWORD)(r.bottom-r.top)};
      if ((gdi.compose_error=resident_primary_submit(&q))) return;
    }
  } else if (black)
    for (LONG y = area.top; y < area.bottom; y++)
      __builtin_memset(gdi.pixels + y * gdi.pitch + area.left * bytes, 0,
                       (area.right - area.left) * bytes);
  for (UINT k = 0; k < n; k++) {
    struct u32_window *w = order[k];
    POINT o = u32_surface_origin(w);
    RECT r, whole_cut;
    if (!drawn_rect(w, &r) || !IntersectRect(&whole_cut, &r, &area)) /* fx-hltrain: only what the program drew */
      continue;
    /* Round 2: the pieces drawn so far while the surface is partly drawn. */
    const struct drawn_part *part = w->pixel_format ? 0 : drawn_part_of(w);
    UINT pieces = part ? part->region.n : 1;
    for (UINT piece = 0; piece < pieces; piece++) {
    RECT cut = whole_cut;
    if (part) {
      RECT on_screen = part->region.r[piece];
      OffsetRect(&on_screen, o.x, o.y);
      if (!IntersectRect(&cut, &on_screen, &area))
        continue;
    }
    struct resident_window *resident_window=resident_window_find(w->handle);
    if (primary && resident_window) {
      struct ciuki_present2d q={.size=sizeof(q),.operation=CIUKI_PRESENT2D_COPY,
          .id=primary,.primary=primary,.source=resident_window->id,.x=cut.left,.y=cut.top,
          .source_x=cut.left-o.x,.source_y=cut.top-o.y,
          .width=(DWORD)(cut.right-cut.left),.height=(DWORD)(cut.bottom-cut.top)};
      if ((gdi.compose_error=resident_primary_submit(&q))) {
        /* fx-hlblack: any refusal that is not a busy or stale front means
         * the copy cannot work as asked; when the kernel no longer knows
         * this window's allocation (EINVAL for the missing source) it is a
         * lost surface, recovered before the retry instead of counting the
         * presenter towards its halt. Three recoveries without a presented
         * frame leave the refusal to gdi_refused's limit. */
        if (gdi.compose_error!=11 && gdi.compose_error!=16 && gdi.resident_recoveries<3 &&
            resident_handle_lost(resident_window->id)) {
          gdi.resident_lost=1;gdi.compose_error=11;
        }
        return;
      }
      continue;
    }
    LONG count = cut.right - cut.left;
    if (w->pixel_format) {
      /* Its ICD owns the pixels, not the GDI allocation. Before the first
       * renderer frame it occludes lower windows with the neutral picture;
       * higher GDI dialogs still paint normally. Never copy its backing. */
      if (black)
        for (LONG y=cut.top;y<cut.bottom;y++)
          __builtin_memset(gdi.pixels+y*gdi.pitch+cut.left*bytes,0,(size_t)count*bytes);
      continue;
    }
    for (LONG y = cut.top; y < cut.bottom; y++) {
      const uint8_t *src = (const uint8_t *)w->surface.pixels + (y - o.y) * w->surface.pitch + (cut.left - o.x) * 4;
      uint8_t *dst = gdi.pixels + y * gdi.pitch + cut.left * bytes;
      if (bytes == 4)
        for (LONG x = 0; x < count; x++) {
          uint32_t p;
          __builtin_memcpy(&p, src + x * 4, 4);
          p &= 0xffffffu;
          __builtin_memcpy(dst + x * 4, &p, 4);
        }
      else if (gdi.x555) /* fx-hlplay round 4: a 5:5:5 lease */
        for (LONG x = 0; x < count; x++) {
          uint32_t p;
          __builtin_memcpy(&p, src + x * 4, 4);
          uint16_t v = (uint16_t)(((p >> 9) & 0x7c00u) | ((p >> 6) & 0x3e0u) | ((p >> 3) & 0x1fu));
          __builtin_memcpy(dst + x * 2, &v, 2);
        }
      else
        for (LONG x = 0; x < count; x++) {
          uint32_t p;
          __builtin_memcpy(&p, src + x * 4, 4);
          uint16_t v = (uint16_t)(((p >> 8) & 0xf800u) | ((p >> 5) & 0x7e0u) | ((p >> 3) & 0x1fu));
          __builtin_memcpy(dst + x * 2, &v, 2);
        }
    }
    if (primary) {
      /* An unsupported layout or exhausted VRAM uses only this window's
       * clipped damage as staging; never upload the composed screen. */
      struct ciuki_present2d q={.size=sizeof(q),.operation=CIUKI_PRESENT2D_WRITE,.id=primary,.primary=primary,
          .x=cut.left,.y=cut.top,.width=(DWORD)(cut.right-cut.left),.height=(DWORD)(cut.bottom-cut.top),
          .address=U32_PTR(gdi.pixels+(DWORD)cut.top*gdi.pitch+(DWORD)cut.left*bytes),.pitch=gdi.pitch};
      if ((gdi.compose_error=resident_primary_submit(&q))) return;
    }
    } /* piece */
  }
}
/* 0 presented; otherwise the native errno of the refusal. */
static DWORD gdi_submit(const RECT *area) {
  DWORD primary=gdi.compose_primary ? gdi.compose_primary : gdi.resident_id;
  if (primary) {
    if (gdi.compose_error) return gdi.compose_error;
    struct ciuki_present2d q={.size=sizeof(q),.operation=CIUKI_PRESENT2D_SHOW,.id=primary,.primary=primary,
        .width=gdi.width,.height=gdi.height};
    return resident_primary_submit(&q);
  }
  struct ciuki_w32_display_args a = {.header = {1, sizeof(a), W32_DISPLAY, 0},
                                     .action = W32_DISPLAY_FRAME,
                                     .token = gdi.token,
                                     .generation = gdi.generation,
                                     .address = U32_PTR(gdi.pixels)};
  if (area) {
    a.first = (DWORD)area->left | (DWORD)area->top << 16;
    a.count = (DWORD)(area->right - area->left) | (DWORD)(area->bottom - area->top) << 16;
  }
  gdi.busy = 1;
  /* FRAME paces to the presenter's slot; never hold USER across it. The
   * shadow belongs to this call while BUSY. */
  UINT saved = u32_suspend();
  int32_t r = (int32_t)u32_backend.gate(CIUKI_SYS_W32, U32_PTR(&a), sizeof(a), 0);
  u32_resume(saved);
  gdi.busy = 0;
  if (r == -11 || (r >= 0 && a.error == 11))
    gdi.again = 1; /* fx-hlblack2: desktop_composes probes */
  if (r < 0)
    return (DWORD)-r;
  return a.error ? a.error : a.result ? 0 : 5 /* EIO */;
}
static void gdi_drop(void) {
  gdi.n = 0;
  gdi.damaged = 0;
  gdi.full = 0;
  gdi.retry = 0;
}
/* fx-hlfix: what a refused frame means.
 *  EACCES/EPERM: the token or generation is no longer the holder's (revoked,
 *    regranted, secure console): drop; a new grant recomposes everything.
 *  EINVAL on a partial frame: the kernel does not take this rectangle (an
 *    older validator, or outside the surface); without program frames send
 *    the whole screen instead, with program frames drop it (a whole GDI
 *    composition would paint black over the program's own frame).
 *  anything else (EBUSY: a DirectDraw/OpenGL frame of this program is in
 *    flight; ENOMEM, EIO): keep the update and retry one frame later.
 * Every refusal counts; GDI_FAIL_LIMIT consecutive refusals stop this
 * generation's presenter, so no error can turn into a composing loop. */
static void gdi_drop_all(void) { gdi_drop(); }
static void gdi_refused(DWORD error, BOOL partial, BOOL app) {
  if (!gdi.reported) {
    gdi.reported = 1;
    display_record(partial ? "gdi-refused-partial" : "gdi-refused", 0, gdi.width, gdi.height,
                   gdi.bpp, -1, error);
  }
  /* A frame in flight (EBUSY/EAGAIN) is transient by construction: it is
   * paced by the retry delay but never stops the presenter. */
  if (error != 16 /* EBUSY */ && error != 11 /* EAGAIN */ && ++gdi.failures >= GDI_FAIL_LIMIT) {
    gdi.halted = 1;
    gdi_drop();
    display_record("gdi-halted", 0, gdi.width, gdi.height, gdi.bpp, -1, error);
    return;
  }
  if (error == 13 /* EACCES */ || error == 1 /* EPERM */) {
    gdi_drop();
    return;
  }
  if (error == 22 /* EINVAL */ && partial) {
    if (app) { /* the caller did not keep the rectangle */
      if (!gdi.n)
        gdi.damaged = 0;
      return;
    }
    gdi.full = 1;
    gdi.damaged = 1;
    gdi.n = 0;
  }
  gdi.retry = 1;
  gdi.retry_at = u32_ticks() + GDI_RETRY_MS;
}
static void gdi_presented(void) {
  gdi.resident_recoveries = 0;
  gdi.failures = 0;
  gdi.retry = 0;
}
/* A selected GL pixel format is already a rendering target before its ICD
 * has produced a frame. Do not substitute the unrendered GDI backing store
 * after a timer expires. GDI dialogs above that target may still paint.
 * This is only consulted before the first app frame, never per game frame.
 * fx-ddrawtop round 3 (lead decision 1): "above" is the composition order
 * (compose_key), as in gdi_compose, primary_qualifies, drawn_over_others
 * and placement_check: the foreground lease peer (Quake III's console, a
 * MessageBox(NULL)) that the desktop shows above the WS_EX_TOPMOST GL
 * window covers it here too, so USER composes and presents it before the
 * first GL frame instead of keeping the unrendered GL front. */
static BOOL gdi_gl_front(void) {
  UINT above;
  const struct u32_window *peer = compose_peer(&above);
  for (UINT i=0;i<u32_window_end;i++) {
    struct u32_window *w=&u32_windows[i];
    RECT r;
    if (!w->handle || w->parent || w->destroying || !w->pixel_format ||
        !IsWindowVisible(w->handle) || IsIconic(w->handle) || !client_screen(w,&r) ||
        r.left || r.top || r.right!=(LONG)gdi.width || r.bottom!=(LONG)gdi.height)
      continue;
    BOOL covered=0;
    uint64_t key=compose_key(w,peer,above);
    for (UINT j=0;j<u32_window_end;j++) {
      struct u32_window *q=&u32_windows[j]; RECT a,cut;
      if (q!=w && q->handle && !q->parent && !q->destroying && compose_key(q,peer,above)>key &&
          IsWindowVisible(q->handle) && !IsIconic(q->handle) && client_screen(q,&a) &&
          IntersectRect(&cut,&r,&a)) { covered=1; break; }
    }
    if (!covered) return 1;
  }
  return 0;
}
void u32_display_gdi_present(void) {
  struct dd_lease l;
  if (gdi.busy)
    return;
  if (!gdi_lease(&l) || (l.bpp != 16 && l.bpp != 32) || l.width > 2048 || l.height > 2048 ||
      l.pitch < l.width * (l.bpp / 8)) {
    if (!resident_windows_drop() || !primary_leave()) return;
    gdi.token = gdi.generation = 0;
    gdi_drop();
    if (gdi.pixels && !gdi_leased) { /* the lease ended: give the shadow back */
      u32_free(gdi.pixels);
      gdi.pixels = 0;
      gdi.bytes = 0;
      back_free();
    }
    return;
  }
  if (l.token != gdi.token || l.generation != gdi.generation) {
    if (!resident_windows_drop() || !primary_leave()) return;
    DWORD bytes = l.pitch * l.height;
    if (bytes > gdi.bytes) {
      back_free(); /* primary_leave above took the pixels back */
      u32_free(gdi.pixels);
      gdi.pixels = u32_alloc(bytes);
      gdi.bytes = gdi.pixels ? bytes : 0;
      if (!gdi.pixels)
        return;
    }
    gdi.token = l.token; gdi.generation = l.generation;
    gdi.resident_id=0; gdi.resident_refused=0; gdi.resident_lost=0; gdi.resident_recoveries=0; gdi.resident_fresh=0;
    gdi.composed=0; gdi.again=0; gdi.probe_at=u32_ticks();
    gdi.width = l.width; gdi.height = l.height; gdi.bpp = l.bpp; gdi.pitch = l.pitch;
    gdi.x555 = dd_lease_555(&l);
    gdi.granted = u32_ticks();
    gdi.failures = 0;
    gdi.retry = gdi.halted = gdi.reported = 0;
    gdi.full = 1; /* updates recorded since the grant are kept (GDI_DAMAGE runs first) */
    /* A CDS preflight has no rendered contents yet. Its offscreen carrier
     * and a new window's backing allocation are not GDI paints. Real GDI
     * damage is recorded by the normal DC/paint flush, including launchers
     * that use CDS with GDI. DirectDraw's GDI primary keeps its restore. */
    if (!cds_mode.active && !cds_mode.changing) gdi.damaged = 1;
  }
  if (gdi.halted) {
    resident_windows_drop();
    primary_leave();
    gdi_drop();
    return;
  }
  BOOL app = __atomic_load_n(&app_token, __ATOMIC_SEQ_CST) == l.token &&
             __atomic_load_n(&app_generation, __ATOMIC_SEQ_CST) == l.generation;
  if (gdi.full && !app && gdi_gl_front()) { primary_leave(); return; }
  if (desktop_composes()) return; /* fx-hlblack2: the desktop shows the window surfaces */
  if (!resident_begin() && gdi.resident_id) return;
  if (gdi.resident_lost) resident_recover();
  if (gdi.resident_fresh) {
    gdi.resident_fresh=0;
    /* With program frames the front is the program's: only new GDI paints. */
    if (!app) { gdi.full=1;gdi.damaged=1;gdi.n=0; }
  }
  if (!primary_root) resident_windows_update();
  primary_update();
  gdi.compose_error=0;gdi.compose_primary=0;
  if (gdi.retry && (int32_t)(u32_ticks() - gdi.retry_at) < 0)
    return; /* nothing is composed before the retry is due */
  RECT screen = {0, 0, (LONG)gdi.width, (LONG)gdi.height};
  if (gdi.full && !app) {
    /* A program that presents its own frames within the grace period
     * keeps the screen for its first frame. */
    if (!gdi.damaged || (int32_t)(u32_ticks() - gdi.granted) < GDI_GRACE_MS)
      return;
    if (primary_root && !primary_swap(&screen))
      primary_leave(); /* compose from the window surface instead */
    if (!primary_root)
      gdi_compose(screen, 1);
    DWORD e = gdi_submit(0);
    if (e) {
      gdi_refused(e, 0, 0);
      return;
    }
    gdi_presented();
    gdi.full = 0;
    gdi.n = 0;
    gdi.damaged = 0;
    display_record("gdi-frame", 0, gdi.width, gdi.height, gdi.bpp, 1, 0);
    return;
  }
  if (gdi.full) { /* the program presents its own frames: from now on only new GDI paints */
    gdi_drop();
    return;
  }
  /* Each FRAME waits for its presenter slot. Without program frames every
   * pixel of the screen is GDI's, so the pending rectangles go as one
   * bounding frame instead of one paced frame each. */
  if (!app && gdi.n > 1) {
    for (UINT i = 1; i < gdi.n; i++)
      UnionRect(&gdi.dirty[0], &gdi.dirty[0], &gdi.dirty[i]);
    gdi.n = 1;
  }
  while (gdi.n) {
    /* Taken off the list before the call: another GUI thread of this
     * process may record new damage while USER is suspended. */
    RECT d = gdi.dirty[0], r;
    gdi.dirty[0] = gdi.dirty[--gdi.n];
    if (!IntersectRect(&r, &d, &screen))
      continue;
    /* fx-gamemenus: without program frames every pixel of the screen is
     * GDI's, and one no window covers is black, as in the complete
     * composition (an exposed area nothing covers any more). */
    gdi.compose_primary=0;
    if (!primary_root)
      gdi_compose(r, !app);
    else if (!primary_swap(&r)) {
      primary_leave();
      gdi_compose(r, !app);
    }
    DWORD e = gdi_submit(&r);
    if (gdi.token != l.token || gdi.generation != l.generation)
      break; /* regranted during the call: the new generation starts over */
    if (e) {
      BOOL keep = e != 13 && e != 1 && !(e == 22 && app);
      if (keep) {
        if (gdi.n < GDI_RECTS)
          gdi.dirty[gdi.n++] = d;
        else
          UnionRect(&gdi.dirty[0], &gdi.dirty[0], &d);
      }
      gdi_refused(e, 1, app);
      return;
    }
    gdi_presented();
  }
  if (!gdi.n)
    gdi.damaged = 0;
}
/* fx-hlfix: milliseconds until the presenter has work that is due (the
 * grace period's complete composition, a refused frame's retry), or
 * 0xffffffff when nothing waits. A thread about to block in its message wait
 * bounds the wait by it, so a launcher waiting in GetMessage still gets its
 * first composition and its retried frame without another event. */
DWORD u32_display_gdi_due(void) {
  if (!gdi_leased || !gdi.token || gdi.halted || gdi.busy)
    return 0xffffffffu;
  BOOL app = __atomic_load_n(&app_token, __ATOMIC_SEQ_CST) == gdi.token &&
             __atomic_load_n(&app_generation, __ATOMIC_SEQ_CST) == gdi.generation;
  if (gdi.full && !app && gdi_gl_front())
    return 0xffffffffu; /* includes a GDI retry owed before GL selected its format */
  DWORD now = u32_ticks(), at;
  if (gdi.composed) /* fx-hlblack2: notice the end of the desktop's composition without another event */
    at = gdi.probe_at + COMPOSE_POLL_MS;
  else if (gdi.retry && (gdi.n || gdi.full))
    at = gdi.retry_at;
  else if (gdi.full && gdi.damaged && !app)
    at = gdi.granted + GDI_GRACE_MS;
  else
    return 0xffffffffu;
  int32_t left = (int32_t)(at - now);
  return left > 0 ? (DWORD)left : 0;
}

/* f7 (Quake III Arena): ChangeDisplaySettings and EnumDisplaySettings.
 *
 * Windows 98 (ChangeDisplaySettingsA, EnumDisplaySettingsA, DEVMODEA in the
 * Platform SDK): CDS_FULLSCREEN makes a temporary mode change for the
 * program; ChangeDisplaySettings(NULL, 0) returns to the registry mode;
 * CDS_TEST only validates. On CiukiOS the desktop composes every window and
 * owns the physical mode; a Win32 program reaches the display only through
 * the full-screen lease (DESK_V3_LEASE). Acquire synchronously through an
 * offscreen tool window: CDS commonly precedes creation of the drawable.
 * The drawable reuses the lease so that success means the driver accepted
 * the mode, including when firmware is quarantined. Persisting a mode (CDS_UPDATEREGISTRY,
 * CDS_GLOBAL, CDS_SET_PRIMARY, CDS_NORESET) is the Display control panel's
 * job: DISP_CHANGE_NOTUPDATED. A mode is valid under the DirectDraw rule
 * (sdk/win32/ddraw/device.c mode_supported): 8, 16 or 32 bits per pixel and
 * either a hardware mode size or one of the logical sizes the presenter
 * scales, with a 16/32-bit hardware mode at least that large. */
#define DISP_SUCCESSFUL 0
#define DISP_FAILED (-1)
#define DISP_BADMODE (-2)
#define DISP_NOTUPDATED (-3)
#define DISP_BADFLAGS (-4)
#define DISP_BADPARAM (-5)
#define CDS_UPDATEREGISTRY_ 1u
#define CDS_TEST_ 2u
#define CDS_FULLSCREEN_ 4u
#define CDS_PERSIST_ (1u | 8u | 0x10u | 0x10000000u) /* registry, global, primary, noreset */
#define CDS_RESET_ 0x40000000u
#define DM_BITSPERPEL_ 0x40000u
#define DM_PELSWIDTH_ 0x80000u
#define DM_PELSHEIGHT_ 0x100000u
#define DM_DISPLAYFLAGS_ 0x200000u
#define DM_DISPLAYFREQUENCY_ 0x400000u
/* DEVMODEA offsets: dmSize, dmFields, dmBitsPerPel, dmPelsWidth,
 * dmPelsHeight, dmDisplayFlags, dmDisplayFrequency; the minimum dmSize that
 * holds them (the Windows 95 DEVMODE through dmDisplayFrequency). The
 * Unicode forms use the same mode and presenter policy. */
struct devmode_layout { UINT size, fields, bpp, width, height, flags, freq, minimum; };
static const struct devmode_layout devmode_a = {36, 40, 104, 108, 112, 116, 120, 124};
static const struct devmode_layout devmode_w = {68, 72, 168, 172, 176, 180, 184, 188};
static const DWORD logical_sizes[][2] = {{320, 200}, {320, 240}, {400, 300}, {512, 384},
                                         {640, 400}, {640, 480}, {800, 600}, {1024, 768}};
static BOOL display_query(struct ciuki_display_info *d) {
  w32_fill(d, 0, sizeof(*d));
  d->version = CIUKI_DISPLAY_VERSION;
  d->size = sizeof(*d);
  return (int32_t)u32_backend.gate(CIUKI_SYS_DISPLAY, CIUKI_DISPLAY_QUERY, U32_PTR(d), 0) == 0 &&
         d->width && d->height && d->mode_count <= CIUKI_DISPLAY_MAX_MODES;
}
static BOOL mode_valid(const struct ciuki_display_info *d, DWORD w, DWORD h, DWORD bpp) {
  if (!w || !h || (bpp != 8 && bpp != 16 && bpp != 32))
    return 0;
  BOOL listed = w==d->width && h==d->height;
  for (UINT i = 0; i < 8; i++)
    if (logical_sizes[i][0] == w && logical_sizes[i][1] == h)
      listed = 1;
  for (UINT i = 0; i < d->mode_count; i++)
    if (d->modes[i].width == w && d->modes[i].height == h)
      listed = 1;
  if (!listed)
    return 0;
  if (w==d->width && h==d->height && bpp==(d->bpp==8 || d->bpp==16 ? d->bpp : 32)) return 1;
  for (UINT i = 0; i < d->mode_count; i++)
    if (d->modes[i].width >= w && d->modes[i].height >= h &&
        (d->modes[i].bpp == 8 || d->modes[i].bpp == 16 || d->modes[i].bpp == 32))
      return 1;
  return 0;
}
/* The bpp a program sees for the composed desktop (its DIB surfaces). */
static DWORD desktop_bpp(const struct ciuki_display_info *d) {
  return d->bpp == 8 || d->bpp == 16 ? d->bpp : 32;
}
static void cds_release(void) {
  BOOL changing = cds_mode.changing;
  cds_mode.changing = 1; /* u32_wire drops USER: exclude CDS until all leases are cleared */
  HWND carrier = cds_mode.carrier;
  cds_mode.active = 0;
  cds_mode.carrier = 0;
  cds_publish();
  if (carrier) {
    struct u32_window *w = u32_window(carrier);
    if (w) {
      release_window(w);
      /* This private STATIC has no application callbacks. A drawable can
       * be torn down on another GUI thread; public DestroyWindow/release
       * intentionally reject that thread, leaving the helper behind. */
      if (u32_window(carrier) == w && !w->destroying)
        u32_destroy(w, U32_TEARDOWN); /* the release wait can retire/reuse W */
    }
  }
  /* Clear aliases of the carrier tuple as well as leases reacquired by the
   * real drawable after Alt-Tab. No stale exclusive snapshot survives CDS(0). */
  for (UINT i = 0; i < U32_WINDOWS; i++) {
    struct u32_window *w = &u32_windows[i];
    if (w->handle) {
      /* CDS resets the process mode, including a real drawable reacquired
       * by another GUI thread after Alt-Tab. The public release API keeps
       * its owner-thread rule; this internal reset runs under USER's lock. */
      if (w->lease_wanted) release_window(w);
      w32_fill(&w->lease, 0, sizeof(w->lease));
      w->lease_carrier = 0;
      w->lease_cds = 0;
      w->lease_failed = 0;
    }
  }
  u32_display_cache();
  cds_mode.changing = changing;
}
static LONG change_settings(const uint8_t *dm, const struct devmode_layout *l, DWORD flags) {
  U32_GUARD;
  if (cds_mode.changing) { display_record("cds-changing",0,0,0,0,DISP_FAILED,0); return DISP_FAILED; }
  struct u32_window *owner = u32_window(cds_mode.carrier);
  if (owner && owner->tid != u32_tid()) { display_record("cds-thread",owner->handle,0,0,0,DISP_FAILED,0); return DISP_FAILED; }
  if (flags & ~(CDS_PERSIST_ | CDS_TEST_ | CDS_FULLSCREEN_ | CDS_RESET_))
    { display_record("cds-flags",0,0,0,0,DISP_BADFLAGS,flags); return DISP_BADFLAGS; }
  if ((flags & CDS_FULLSCREEN_) && (flags & CDS_UPDATEREGISTRY_))
    { display_record("cds-flags",0,0,0,0,DISP_BADFLAGS,flags); return DISP_BADFLAGS; }
  if (!dm) {
    if (!(flags & CDS_TEST_))
      cds_release();
    display_record("cds-restore",0,0,0,0,DISP_SUCCESSFUL,0);
    return DISP_SUCCESSFUL;
  }
  DWORD size = w32_u16(dm + l->size);
  if (size < l->minimum)
    { display_record("cds-size",0,0,0,0,DISP_BADPARAM,size); return DISP_BADPARAM; }
  DWORD fields = w32_u32(dm + l->fields);
  if (l == &devmode_w &&
      (((fields & 0x20u) && (w32_u32(dm + 76) || w32_u32(dm + 80))) ||
       ((fields & 0x80u) && w32_u32(dm + 84))))
    { display_record("cds-orientation",0,0,0,0,DISP_BADMODE,0); return DISP_BADMODE; } /* one unrotated primary display */
  struct ciuki_display_info d;
  if (!display_query(&d))
    { display_record("cds-query",0,0,0,0,DISP_BADMODE,0); return DISP_BADMODE; }
  DWORD w = fields & DM_PELSWIDTH_ ? w32_u32(dm + l->width) : d.width;
  DWORD h = fields & DM_PELSHEIGHT_ ? w32_u32(dm + l->height) : d.height;
  DWORD bpp = fields & DM_BITSPERPEL_ ? w32_u32(dm + l->bpp) : desktop_bpp(&d);
  if (bpp == 15)
    bpp = 16;
  /* dmDisplayFrequency is accepted and ignored: the presenter paces at the
   * mode's own rate, as Windows 98 drivers without refresh control did. */
  if (!mode_valid(&d, w, h, bpp))
    { display_record("cds-mode",0,w,h,bpp,DISP_BADMODE,0); return DISP_BADMODE; }
  if (flags & CDS_TEST_)
    return DISP_SUCCESSFUL;
  if (flags & CDS_PERSIST_)
    return DISP_NOTUPDATED;
  struct u32_window *old = u32_window(cds_mode.carrier);
  if (!(flags & CDS_RESET_) && cds_mode.active && old && old->lease.active && cds_mode.width == w &&
      cds_mode.height == h && cds_mode.bpp == bpp) return DISP_SUCCESSFUL;
  cds_mode.changing = 1;
  cds_release();
  HWND previous = GetForegroundWindow();
  HWND carrier = CreateWindowExA(WS_EX_TOOLWINDOW, "STATIC", "", WS_POPUP | WS_VISIBLE,
                                  -8192, -8192, 32, 32, 0, 0, 0, 0);
  cds_mode.carrier = carrier;
  struct dd_lease lease = {0};
  const char *stage="cds-create";
  BOOL ok=carrier!=0;
  if (ok) { stage="cds-activate"; ok=SetForegroundWindow(carrier); }
  if (ok) { stage="cds-lease"; ok=!w32_user_display_lease((uintptr_t)carrier,w,h,bpp,&lease) && lease.active; }
  display_record(ok ? "cds-ready" : stage,carrier,w,h,bpp,ok ? DISP_SUCCESSFUL : DISP_FAILED,ok ? 0 : GetLastError());
  if (!ok) {
    if (carrier) DestroyWindow(carrier);
    cds_mode.carrier = 0;
    if (previous && IsWindow(previous)) SetForegroundWindow(previous);
    cds_mode.changing = 0;
    return DISP_FAILED;
  }
  cds_mode.carrier = carrier;
  cds_mode.active = 1;
  cds_mode.width = w;
  cds_mode.height = h;
  cds_mode.bpp = bpp;
  cds_publish();
  cds_mode.changing = 0;
  return DISP_SUCCESSFUL;
}
LONG W32API ChangeDisplaySettingsA(void *dm, DWORD flags) {
  return change_settings(dm, &devmode_a, flags);
}
LONG W32API ChangeDisplaySettingsW(void *dm, DWORD flags) {
  return change_settings(dm, &devmode_w, flags);
}
static BOOL display_name(const WCHAR *name) {
  if (!name || !*name) return 1;
  static const char *const names[] = {"DISPLAY", "\\\\.\\DISPLAY1"};
  for (UINT n = 0; n < 2; n++) {
    UINT i = 0;
    while (names[n][i] && (name[i] == names[n][i] ||
           (name[i] >= 'a' && name[i] <= 'z' && name[i] - 32 == names[n][i]))) i++;
    if (!names[n][i] && !name[i]) return 1;
  }
  return 0;
}
LONG W32API ChangeDisplaySettingsExW(const WCHAR *device, void *dm, HWND hwnd,
                                     DWORD flags, void *reserved) {
  if (!display_name(device) || hwnd || reserved) return DISP_BADPARAM;
  return change_settings(dm, &devmode_w, flags);
}
/* Value-only display query for gdi32 GetDeviceCaps (HORZRES, VERTRES,
 * BITSPIXEL of display DCs): width, height and bits per pixel of the
 * physical mode as programs see the composed desktop (8 or 16 as is, 24
 * and 32 as 32, the depth of every window surface). */
BOOL W32API w32_user_display_caps(DWORD *out) {
  struct ciuki_display_info d;
  if (!out || !display_query(&d))
    return 0;
  out[0] = d.width;
  out[1] = d.height;
  out[2] = desktop_bpp(&d);
  return 1;
}
/* Private GDI seam: the same physical device as display_caps, followed by
 * RGB masks. Do not extend the public three-DWORD caps output buffer. */
BOOL W32API w32_user_display_format(DWORD *out) {
  struct ciuki_display_info d;
  if (!out || !display_query(&d))
    return 0;
  BOOL x555 = 0;
  for (DWORD i = 0; i < d.mode_count; i++)
    if (d.modes[i].current && d.modes[i].bpp == 16)
      x555 = !!(d.modes[i].linear & CIUKI_DISPLAY_MODE_X1R5G5B5);
  out[0] = d.width;
  out[1] = d.height;
  out[2] = desktop_bpp(&d);
  out[3] = out[2] == 16 ? (x555 ? 0x7c00 : 0xf800) : out[2] == 32 ? 0xff0000 : 0;
  out[4] = out[2] == 16 ? (x555 ? 0x3e0 : 0x7e0) : out[2] == 32 ? 0xff00 : 0;
  out[5] = out[2] >= 16 ? (out[2] == 16 ? 0x1f : 0xff) : 0;
  return 1;
}
/* Value-only query for gdi32 (device gamma ramps): the full-screen mode this
 * process set with ChangeDisplaySettings, if any (width, height, bpp). */
BOOL W32API w32_user_display_mode(DWORD *out) {
  /* fx-hltrain: never USER's lock; the callers hold GDI's or opengl32's. */
  DWORD m = __atomic_load_n(&cds_published, __ATOMIC_ACQUIRE);
  if (!(m & 0x80000000u))
    return 0;
  if (out) {
    out[0] = m & 0xfffu;
    out[1] = m >> 12 & 0xfffu;
    out[2] = m >> 24 & 0x7fu;
  }
  return 1;
}
/* ENUM_CURRENT_SETTINGS (-1) is the program's full-screen mode while one is
 * set, else the physical mode; ENUM_REGISTRY_SETTINGS (-2) the desktop's
 * physical mode; 0, 1, ... the modes ChangeDisplaySettings accepts, by
 * bits per pixel, then width, then height, each reported at 60 Hz. */
static BOOL enum_settings(const char *device, DWORD index, uint8_t *dm, const struct devmode_layout *l) {
  U32_GUARD;
  if (device && *device && w32_stricmp(device, "DISPLAY") && w32_stricmp(device, "\\\\.\\DISPLAY1"))
    return u32_fail(87);
  if (!dm || w32_u16(dm + l->size) < l->minimum)
    return u32_fail(87);
  struct ciuki_display_info d;
  if (!display_query(&d))
    return u32_fail(31);
  DWORD w = 0, h = 0, bpp = 0;
  if (index == 0xffffffffu && cds_mode.active) {
    w = cds_mode.width; h = cds_mode.height; bpp = cds_mode.bpp;
  } else if (index == 0xffffffffu || index == 0xfffffffeu) {
    w = d.width; h = d.height; bpp = desktop_bpp(&d);
  } else {
    DWORD sizes[9 + CIUKI_DISPLAY_MAX_MODES][2], count = 0;
    for (UINT i = 0; i < 9 + d.mode_count; i++) {
      DWORD sw = i < 8 ? logical_sizes[i][0] : i==8 ? d.width : d.modes[i - 9].width;
      DWORD sh = i < 8 ? logical_sizes[i][1] : i==8 ? d.height : d.modes[i - 9].height;
      BOOL seen = 0;
      for (DWORD k = 0; k < count; k++)
        if (sizes[k][0] == sw && sizes[k][1] == sh)
          seen = 1;
      if (seen)
        continue;
      DWORD at = count++;
      while (at && (sizes[at - 1][0] > sw || (sizes[at - 1][0] == sw && sizes[at - 1][1] > sh))) {
        sizes[at][0] = sizes[at - 1][0];
        sizes[at][1] = sizes[at - 1][1];
        at--;
      }
      sizes[at][0] = sw;
      sizes[at][1] = sh;
    }
    DWORD n = 0;
    for (DWORD b = 8; b <= 32 && !bpp; b *= 2)
      for (DWORD k = 0; k < count && !bpp; k++)
        if (mode_valid(&d, sizes[k][0], sizes[k][1], b) && n++ == index) {
          w = sizes[k][0]; h = sizes[k][1]; bpp = b;
        }
    if (!bpp) {
      /* fx-hlvideo: one record when a program reaches the end of the list:
       * how many modes it was offered (result = INDEX). */
      display_record("enum-settings", 0, d.width, d.height, desktop_bpp(&d), (LONG)index, 18);
      return u32_fail(18); /* ERROR_NO_MORE_FILES: past the last mode */
    }
  }
  w32_put32(dm + l->fields, DM_BITSPERPEL_ | DM_PELSWIDTH_ | DM_PELSHEIGHT_ |
                                DM_DISPLAYFLAGS_ | DM_DISPLAYFREQUENCY_);
  w32_put32(dm + l->bpp, bpp);
  w32_put32(dm + l->width, w);
  w32_put32(dm + l->height, h);
  w32_put32(dm + l->flags, 0);
  w32_put32(dm + l->freq, 60);
  return 1;
}
BOOL W32API EnumDisplaySettingsA(const char *device, DWORD index, void *dm) {
  return enum_settings(device, index, dm, &devmode_a);
}
BOOL W32API EnumDisplaySettingsExW(const WCHAR *device, DWORD index, void *dm, DWORD flags) {
  if (!display_name(device) || (flags & ~3u)) return u32_fail(87);
  uint8_t *out = dm;
  _Alignas(WCHAR) uint8_t mode[188] = {0};
  if (!out || w32_u16(out + 68) < sizeof(mode)) return u32_fail(87);
  uint16_t size = w32_u16(out + 68);
  w32_put16(mode + 68, sizeof(mode));
  if (!enum_settings(0, index, mode, &devmode_w)) return 0;
  u32_to_wide((WCHAR *)mode, 32, "DISPLAY", -1);
  w32_put16(mode + 64, 0x401); w32_put16(mode + 66, 0x401);
  w32_put16(mode + 68, size);
  w32_put32(mode + 72, w32_u32(mode + 72) | 0x20u); /* primary dmPosition = (0,0) */
  w32_copy(out, mode, sizeof(mode));
  return 1;
}
BOOL W32API EnumDisplaySettingsW(const WCHAR *device, DWORD index, void *dm) {
  return EnumDisplaySettingsExW(device, index, dm, 0);
}
/* DISPLAY_DEVICEW is a fixed 840-byte Platform SDK record. Keep the ABI
 * local to this facade, as with the existing DEVMODE conversion above. */
BOOL W32API EnumDisplayDevicesW(const WCHAR *device, DWORD index, void *record, DWORD flags) {
  U32_GUARD;
  uint8_t *out = record;
  if (!out || w32_u32(out) != 840 || (flags & ~1u)) return u32_fail(87);
  if (flags) return u32_fail(50); /* no Vista monitor interface-name namespace */
  if (index || !display_name(device)) return 0;
  struct ciuki_display_info d;
  if (!display_query(&d)) return u32_fail(31);
  w32_fill(out + 4, 0, 836);
  BOOL monitor = device && *device;
  u32_to_wide((WCHAR *)(out + 4), 32, monitor ? "\\\\.\\DISPLAY1\\Monitor0" : "\\\\.\\DISPLAY1", -1);
  u32_to_wide((WCHAR *)(out + 68), 128, monitor ? "CiukiOS display monitor" :
               (d.product[0] && d.product[63] == 0 ? d.product : "CiukiOS display adapter"), -1);
  w32_put32(out + 324, monitor ? 3u : 5u); /* attached/primary; monitor active/attached */
  char identity[] = "PCI\\VEN_0000&DEV_0000";
  for (UINT i = 0; i < 4; i++) {
    identity[8 + i] = "0123456789ABCDEF"[(d.pci_vendor >> (12 - i * 4)) & 15];
    identity[17 + i] = "0123456789ABCDEF"[(d.pci_device >> (12 - i * 4)) & 15];
  }
  u32_to_wide((WCHAR *)(out + 328), 128, monitor ? "MONITOR\\CIUKI0001" :
               (d.pci_vendor && d.pci_vendor != 0xffff ? identity : "CIUKIOS\\DISPLAY1"), -1);
  return 1;
}
