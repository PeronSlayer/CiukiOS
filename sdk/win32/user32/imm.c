/* Bounded no-IME startup facade. Contexts live with USER, not the loader.
 * See docs/design/research/fx-beta-imm.md.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "internal.h"
#include "imm.h"

#define U32_IMM_CONTEXTS 128
struct imm_context {
  HANDLE handle;
  DWORD tid;
  BOOL is_default;
};
static struct imm_context contexts[U32_IMM_CONTEXTS];
/* Never recycle a token, even when a table slot or thread ID is reused. */
static DWORD serial;

static struct imm_context *context(HANDLE handle) {
  if (handle)
    for (UINT i = 0; i < U32_IMM_CONTEXTS; i++)
      if (contexts[i].handle == handle)
        return &contexts[i];
  return 0;
}
static HANDLE create_context(DWORD tid, BOOL is_default) {
  if (serial < 0x00ffffffu)
    for (UINT i = 0; i < U32_IMM_CONTEXTS; i++)
      if (!contexts[i].handle) {
        struct imm_context *c = &contexts[i];
        c->handle = (HANDLE)(uintptr_t)(0x1c000000u | ++serial);
        c->tid = tid;
        c->is_default = is_default;
        return c->handle;
      }
  SetLastError(8);
  return 0;
}
static HANDLE window_context(struct u32_window *w) {
  if (w->imm_assigned)
    return w->imm_context;
  struct u32_thread *t = u32_thread_for(w->tid);
  if (!t)
    return 0;
  if (!t->imm_default)
    t->imm_default = create_context(w->tid, 1);
  return t->imm_default;
}
static struct imm_context *owned_context(HANDLE h) {
  struct imm_context *c = context(h);
  if (!c)
    SetLastError(6);
  else if (c->tid != u32_tid()) {
    SetLastError(5);
    c = 0;
  }
  return c;
}
HANDLE W32API ImmCreateContext(void) {
  U32_GUARD;
  /* Register the thread even when it never creates a window, so normal
   * and forced USER thread cleanup include this context's lifetime. */
  if (!u32_thread())
    return 0;
  return create_context(u32_tid(), 0);
}
BOOL W32API ImmDestroyContext(HANDLE h) {
  U32_GUARD;
  struct imm_context *c = owned_context(h);
  if (!c || c->is_default)
    return 0;
  /* Applications must detach first. Clear any remaining association too:
   * a stale token must never expose a recycled slot or restore a default. */
  for (UINT i = 0; i < U32_WINDOWS; i++)
    if (u32_windows[i].imm_assigned && u32_windows[i].imm_context == h)
      u32_windows[i].imm_context = 0;
  w32_fill(c, 0, sizeof(*c));
  return 1;
}
HANDLE W32API ImmGetContext(HWND h) {
  U32_GUARD;
  struct u32_window *w = u32_window(h);
  if (!w) {
    SetLastError(1400);
    return 0;
  }
  return window_context(w);
}
HANDLE W32API ImmAssociateContext(HWND h, HANDLE next) {
  U32_GUARD;
  struct u32_window *w = u32_window(h);
  if (!w) {
    SetLastError(1400);
    return 0;
  }
  if (w->tid != u32_tid()) {
    SetLastError(5);
    return 0;
  }
  if (next && !owned_context(next))
    return 0;
  HANDLE previous = window_context(w);
  /* Do not change a default association when allocating it failed. */
  if (!previous && !w->imm_assigned)
    return 0;
  w->imm_context = next;
  w->imm_assigned = 1;
  return previous;
}
BOOL W32API ImmReleaseContext(HWND h, HANDLE c) {
  /* Wine 10.0 has no reference-counted borrow here, even for invalid args. */
  (void)h; (void)c;
  return 1;
}
BOOL W32API ImmSetOpenStatus(HANDLE h, BOOL open) {
  U32_GUARD;
  if (!owned_context(h))
    return 0;
  if (open)
    return u32_fail(120); /* no installed IME can be opened */
  return 1;
}
BOOL W32API ImmGetOpenStatus(HANDLE h) {
  U32_GUARD;
  if (!context(h)) SetLastError(6);
  return 0;
}
BOOL W32API ImmNotifyIME(HANDLE h, DWORD action, DWORD index, DWORD value) {
  U32_GUARD;
  (void)action; (void)index; (void)value;
  if (!h) {
    SetLastError(0); /* Wine's explicit NULL-HIMC convention */
    return 0;
  }
  if (!owned_context(h))
    return 0;
  return u32_fail(120);
}
BOOL W32API ImmIsIME(HANDLE layout) { (void)layout; return 0; }
HWND W32API ImmGetDefaultIMEWnd(HWND h) { (void)h; return 0; }
LONG W32API ImmGetCompositionStringA(HANDLE h, DWORD index, void *out, DWORD bytes) {
  U32_GUARD;
  (void)index; (void)out; (void)bytes;
  if (!context(h)) { SetLastError(6); return -2; }
  return -1; /* IMM_ERROR_NODATA, including a size-only query */
}
LONG W32API ImmGetCompositionStringW(HANDLE h, DWORD index, void *out, DWORD bytes) {
  return ImmGetCompositionStringA(h, index, out, bytes);
}
BOOL W32API ImmSetCompositionFontA(HANDLE h, const void *font) {
  U32_GUARD;
  if (!owned_context(h)) return 0;
  if (!font) return u32_fail(87);
  return u32_fail(120);
}
BOOL W32API ImmSetCompositionFontW(HANDLE h, const void *font) {
  return ImmSetCompositionFontA(h, font);
}
BOOL W32API ImmSetCompositionWindow(HANDLE h, const void *form) {
  return ImmSetCompositionFontA(h, form);
}
BOOL W32API ImmIsUIMessageA(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
  (void)h; (void)msg; (void)wp; (void)lp;
  return 0;
}
BOOL W32API ImmIsUIMessageW(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
  return ImmIsUIMessageA(h, msg, wp, lp);
}
void u32_imm_cleanup(DWORD tid) {
  /* Called under USER after window callbacks, before the thread is erased. */
  for (UINT i = 0; i < U32_IMM_CONTEXTS; i++)
    if (!tid || contexts[i].tid == tid)
      w32_fill(&contexts[i], 0, sizeof(contexts[i]));
}
