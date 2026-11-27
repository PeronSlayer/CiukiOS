/* Native property-sheet manager, using USER's real modeless page dialogs.
 * The Wine COMCTL32 provider retains its own standard Win32 exports.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "unicode.h"
#include <w32/propsheet.h>
#define SHEET_PAGES 100u
#include <w32/ui_language.h>
#define SHEET_PROP "CiukiPropertySheet"
#define TAB_CLASS "CiukiPropertyTabs"
#define TAB_ID 0x3020u
#define SW_HIDE 0
#define SW_SHOW 5
extern HANDLE W32API FindResourceA(HINSTANCE, const char *, const char *);
extern HANDLE W32API FindResourceW(HINSTANCE, const WCHAR *, const WCHAR *);
extern DWORD W32API SizeofResource(HINSTANCE, HANDLE);
extern HANDLE W32API LoadResource(HINSTANCE, HANDLE);
struct property_page {
  struct property_page *next;
  union {
    PROPSHEETPAGEA a;
    PROPSHEETPAGEW w;
  } p;
  BOOL wide, attached, dirty, created;
  HWND hwnd;
  void *strings[5];
  char title[256], header[256], subtitle[512];
};
struct property_sheet {
  PROPSHEETHEADERA h;
  struct property_page *pages[SHEET_PAGES];
  UINT count, active, refs, buttons;
  HWND hwnd, tab, header, subtitle;
  BOOL wide, wizard, wizard97, ended, applying, changing, abandoned;
  BOOL explicit_buttons;
  intptr_t result;
  int width, height, page_height;
  HANDLE watermark, header_bitmap;
  BOOL own_watermark, own_header;
  HFONT bold;
};
static struct property_page *all_pages;
extern HANDLE W32API LoadBitmapA(HINSTANCE, const char *);
extern HANDLE W32API LoadBitmapW(HINSTANCE, const WCHAR *);
static struct property_sheet *sheet(HWND h) {
  return (void *)GetPropA(h, SHEET_PROP);
}
static struct property_page *page(HPROPSHEETPAGE h) {
  for (struct property_page *p = all_pages; p; p = p->next)
    if ((HANDLE)p == h)
      return p;
  return 0;
}
static UINT page_callback(struct property_page *p, UINT msg) {
  if (!(p->p.a.dwFlags & PSP_USECALLBACK))
    return 1;
  if (msg == PSPCB_ADDREF &&
      p->p.a.dwSize <= __builtin_offsetof(PROPSHEETPAGEA, pszHeaderTitle))
    return 1;
  if (p->wide)
    return p->p.w.pfnCallback ? p->p.w.pfnCallback(0, msg, &p->p.w) : 1;
  return p->p.a.pfnCallback ? p->p.a.pfnCallback(0, msg, &p->p.a) : 1;
}
static void page_free(struct property_page *p, BOOL callbacks) {
  struct property_page **q = &all_pages;
  while (*q && *q != p)
    q = &(*q)->next;
  if (*q)
    *q = p->next;
  if (callbacks)
    page_callback(p, PSPCB_RELEASE);
  if (callbacks && (p->p.a.dwFlags & PSP_USEREFPARENT) && p->p.a.pcRefParent)
    --*p->p.a.pcRefParent;
  for (UINT i = 0; i < 5; i++)
    u32_free(p->strings[i]);
  u32_free(p);
}
static void release_sheet(struct property_sheet *s) {
  if (--s->refs)
    return;
  for (UINT i = s->count; i; i--)
    page_free(s->pages[i - 1], !s->abandoned);
  const struct u32_graphics *g = u32_graphics();
  if (g) {
    if (s->own_watermark)
      g->delete_object(U32_PTR(s->watermark));
    if (s->own_header)
      g->delete_object(U32_PTR(s->header_bitmap));
    if (s->bold)
      g->delete_object(U32_PTR(s->bold));
  }
  u32_free(s);
}
void u32_property_sheet_cleanup(HWND h, BOOL abandoned) {
  struct property_sheet *s = sheet(h);
  if (!s)
    return;
  RemovePropA(h, SHEET_PROP);
  s->ended = 1;
  s->hwnd = 0;
  s->abandoned = abandoned;
  if (abandoned)
    s->refs = 1;
  release_sheet(s);
}
void u32_property_sheet_process_cleanup(void) {
  /* FreeLibrary follows the callback-free window teardown. No caller-owned
   * callback or reference-counter pointer is safe to touch at this point. */
  while (all_pages)
    page_free(all_pages, 0);
}
static void text(char *out, UINT cap, const void *in, BOOL wide,
                 HINSTANCE inst) {
  out[0] = 0;
  if (!in)
    return;
  if ((uintptr_t)in <= 65535) {
    LoadStringA(inst, (UINT)(uintptr_t)in, out, (int)cap);
    return;
  }
  if (wide)
    u32_to_ansi(out, cap, in, -1);
  else
    u32_strcpy(out, cap, in);
}
static void *copy_string(const void *in, BOOL wide) {
  if ((uintptr_t)in <= 65535)
    return (void *)in;
  size_t n = wide ? ((size_t)u32_wlen(in) + 1) * 2 : w32_strlen(in) + 1;
  if (n > UINT32_MAX)
    return 0;
  void *p = u32_alloc((DWORD)n);
  if (p)
    w32_copy(p, in, n);
  return p;
}
static HPROPSHEETPAGE make_page(const void *in, BOOL wide) {
  U32_GUARD;
  const PROPSHEETPAGEA *a = in;
  if (!a || a->dwSize < __builtin_offsetof(PROPSHEETPAGEA, pszHeaderTitle) ||
      a->dwSize > sizeof(*a) || !a->pfnDlgProc) {
    u32_fail(87);
    return 0;
  }
  struct property_page *p = u32_alloc(sizeof(*p));
  if (!p)
    return 0;
  w32_fill(p, 0, sizeof(*p));
  p->wide = wide;
  w32_copy(&p->p, in, a->dwSize < sizeof(p->p) ? a->dwSize : sizeof(p->p));
  /* Retain the advertised version; never read the trailing V2 fields of V1. */
  if (a->dwSize < sizeof(p->p)) {
    p->p.a.pszHeaderTitle = 0;
    p->p.a.pszHeaderSubTitle = 0;
  }
  const void *values[5] = {a->pszTemplate, a->pszIcon, a->pszTitle,
                           p->p.a.pszHeaderTitle, p->p.a.pszHeaderSubTitle};
  const void **slots[5] = {
      (const void **)&p->p.a.pszTemplate, (const void **)&p->p.a.pszIcon,
      (const void **)&p->p.a.pszTitle, (const void **)&p->p.a.pszHeaderTitle,
      (const void **)&p->p.a.pszHeaderSubTitle};
  UINT flags[5] = {PSP_DLGINDIRECT, PSP_USEICONID, PSP_USETITLE,
                   PSP_USEHEADERTITLE, PSP_USEHEADERSUBTITLE};
  for (UINT i = 0; i < 5; i++) {
    BOOL needed = i == 0 ? !(a->dwFlags & flags[i]) : !!(a->dwFlags & flags[i]);
    if (needed && (uintptr_t)values[i] > 65535) {
      p->strings[i] = copy_string(values[i], wide);
      if (!p->strings[i]) {
        for (UINT j = 0; j < i; j++)
          u32_free(p->strings[j]);
        u32_free(p);
        return 0;
      }
      *slots[i] = p->strings[i];
    }
  }
  if (a->dwFlags & PSP_USETITLE)
    text(p->title, sizeof(p->title), p->p.a.pszTitle, wide, a->hInstance);
  if (a->dwFlags & PSP_USEHEADERTITLE)
    text(p->header, sizeof(p->header), p->p.a.pszHeaderTitle, wide,
         a->hInstance);
  if (a->dwFlags & PSP_USEHEADERSUBTITLE)
    text(p->subtitle, sizeof(p->subtitle), p->p.a.pszHeaderSubTitle, wide,
         a->hInstance);
  if ((a->dwFlags & PSP_USEREFPARENT) && a->pcRefParent)
    ++*a->pcRefParent;
  p->next = all_pages;
  all_pages = p;
  page_callback(p, PSPCB_ADDREF);
  return (HANDLE)p;
}
HPROPSHEETPAGE W32API CreatePropertySheetPageA(const PROPSHEETPAGEA *p) {
  return make_page(p, 0);
}
HPROPSHEETPAGE W32API CreatePropertySheetPageW(const PROPSHEETPAGEW *p) {
  return make_page(p, 1);
}
BOOL W32API DestroyPropertySheetPage(HPROPSHEETPAGE h) {
  U32_GUARD;
  struct property_page *p = page(h);
  if (!p || p->attached)
    return u32_fail(87);
  if (p->hwnd && IsWindow(p->hwnd))
    DestroyWindow(p->hwnd);
  page_free(p, 1);
  return 1;
}
static BOOL page_template(struct property_page *p, struct u32_template *t) {
  const void *data = p->p.a.pResource;
  DWORD size = 1024 * 1024;
  if (!(p->p.a.dwFlags & PSP_DLGINDIRECT)) {
    HANDLE resource = p->wide
                          ? FindResourceW(p->p.a.hInstance, p->p.w.pszTemplate,
                                          (const WCHAR *)(uintptr_t)5)
                          : FindResourceA(p->p.a.hInstance, p->p.a.pszTemplate,
                                          (const char *)(uintptr_t)5);
    if (!resource)
      return 0;
    size = SizeofResource(p->p.a.hInstance, resource);
    data = LoadResource(p->p.a.hInstance, resource);
  }
  if (!data || !u32_template_parse(data, size, t))
    return 0;
  if (!(p->p.a.dwFlags & PSP_USETITLE))
    u32_strcpy(p->title, sizeof(p->title), t->title);
  return 1;
}
static int page_index(struct property_sheet *s, HPROPSHEETPAGE handle) {
  for (UINT i = 0; i < s->count; i++)
    if ((HANDLE)s->pages[i] == handle)
      return (int)i;
  return -1;
}
static int id_index(struct property_sheet *s, uintptr_t id) {
  for (UINT i = 0; i < s->count; i++)
    if ((uintptr_t)s->pages[i]->p.a.pszTemplate == id)
      return (int)i;
  return -1;
}
static int window_index(struct property_sheet *s, HWND hwnd) {
  for (UINT i = 0; i < s->count; i++)
    if (s->pages[i]->hwnd == hwnd && hwnd)
      return (int)i;
  return -1;
}
static LRESULT notify(struct property_sheet *s, UINT index, UINT code,
                      LPARAM param) {
  if (index >= s->count || !s->hwnd || s->ended)
    return 0;
  HWND hwnd = s->pages[index]->hwnd;
  if (!IsWindow(hwnd))
    return 0;
  PSHNOTIFY n = {{s->hwnd, 0, code}, param};
  SetWindowLongA(hwnd, DWL_MSGRESULT, 0);
  SendMessageA(hwnd, WM_NOTIFY, 0, (LPARAM)&n);
  return IsWindow(hwnd) ? (intptr_t)GetWindowLongA(hwnd, DWL_MSGRESULT) : 0;
}
static void button(HWND h, int id, BOOL show, BOOL enable) {
  HWND b = GetDlgItem(h, id);
  ShowWindow(b, show ? SW_SHOW : SW_HIDE);
  EnableWindow(b, enable);
}
static void buttons(struct property_sheet *s) {
  if (!s->hwnd)
    return;
  if (s->wizard) {
    button(s->hwnd, ID_WIZBACK, 1, !!(s->buttons & PSWIZB_BACK));
    BOOL finish = !!(s->buttons & (PSWIZB_FINISH | PSWIZB_DISABLEDFINISH));
    button(s->hwnd, ID_WIZNEXT,
           !!(s->h.dwFlags & PSH_WIZARDHASFINISH) || !finish,
           !!(s->buttons & PSWIZB_NEXT));
    button(s->hwnd, ID_WIZFINISH,
           !!(s->h.dwFlags & PSH_WIZARDHASFINISH) || finish,
           !!(s->buttons & PSWIZB_FINISH));
    SendMessageA(s->hwnd, DM_SETDEFID, finish ? ID_WIZFINISH : ID_WIZNEXT, 0);
  } else {
    BOOL dirty = 0;
    for (UINT i = 0; i < s->count; i++)
      dirty |= s->pages[i]->dirty;
    EnableWindow(GetDlgItem(s->hwnd, ID_APPLY_NOW), dirty);
  }
  if (s->h.dwFlags & PSH_HASHELP)
    button(s->hwnd, ID_HELP, 1,
           s->active < s->count &&
               !!(s->pages[s->active]->p.a.dwFlags & PSP_HASHELP));
}
static BOOL ensure_page(struct property_sheet *s, UINT i) {
  if (i >= s->count || s->ended || !s->hwnd)
    return 0;
  struct property_page *p = s->pages[i];
  if (IsWindow(p->hwnd))
    return 1;
  if (!page_callback(p, PSPCB_CREATE) || s->ended || !s->hwnd)
    return 0;
  struct u32_template *t = u32_alloc(sizeof(*t));
  if (!t)
    return 0;
  if (!page_template(p, t)) {
    u32_free(t);
    return 0;
  }
  t->style = (t->style & ~(WS_CAPTION | WS_SYSMENU | WS_VISIBLE | WS_POPUP)) |
             WS_CHILD | DS_CONTROL;
  t->ex |= WS_EX_CONTROLPARENT;
  t->x = 0;
  t->y = 0;
  p->hwnd = u32_dialog_create_ex(p->p.a.hInstance, t, s->hwnd,
                                 p->p.a.pfnDlgProc, (LPARAM)&p->p, 0, p->wide);
  u32_free(t);
  p->created = !!p->hwnd;
  return p->created && !s->ended;
}
static void position_page(struct property_sheet *s, struct property_page *p) {
  BOOL header = s->wizard97 && !(p->p.a.dwFlags & PSP_HIDEHEADER);
  int top = s->wizard ? (header ? 72 : 8) : 34;
  int left = s->wizard97 && !header && s->watermark ? 164 : 10;
  /* fx-bc-w32q round 6: the page shown goes on top of the sheet's
   * children (tab control, buttons), as comctl32 does (Wine 10.0
   * dlls/comctl32/propsheet.c PROPSHEET_SetCurSel: SetWindowPos HWND_TOP);
   * a new child is created at the bottom, so it is raised here. */
  SetWindowPos(p->hwnd, HWND_TOP, left, top, s->width - left - 10,
               s->page_height - top, SWP_NOACTIVATE);
  SetWindowTextA(s->header, header ? p->header : "");
  SetWindowTextA(s->subtitle, header ? p->subtitle : "");
  ShowWindow(s->header, header ? SW_SHOW : SW_HIDE);
  ShowWindow(s->subtitle, header ? SW_SHOW : SW_HIDE);
}
static BOOL activate(struct property_sheet *s, UINT index, BOOL kill) {
  if (index >= s->count || s->changing || s->ended)
    return 0;
  if (index == s->active && s->pages[index]->hwnd)
    return 1;
  int direction = s->active < s->count && index < s->active ? -1 : 1;
  s->changing = 1;
  BOOL ok = 0;
  if (kill && s->active < s->count && notify(s, s->active, PSN_KILLACTIVE, 0))
    goto done;
  if (s->ended)
    goto done;
  for (UINT tries = 0; tries < s->count; tries++) {
    if (!ensure_page(s, index))
      goto done;
    LRESULT answer = notify(s, index, PSN_SETACTIVE, 0);
    if (s->ended)
      goto done;
    if (!answer) {
      if (s->active < s->count)
        ShowWindow(s->pages[s->active]->hwnd, SW_HIDE);
      s->active = index;
      position_page(s, s->pages[index]);
      ShowWindow(s->pages[index]->hwnd, SW_SHOW);
      if (!s->buttons && !s->explicit_buttons)
        s->buttons = (index ? PSWIZB_BACK : 0) |
                     (index + 1 < s->count ? PSWIZB_NEXT : PSWIZB_FINISH);
      buttons(s);
      InvalidateRect(s->hwnd, 0, 1);
      InvalidateRect(s->tab, 0, 1);
      HWND focus = GetNextDlgTabItem(s->pages[index]->hwnd, 0, 0);
      if (focus)
        SetFocus(focus);
      ok = 1;
      break;
    }
    int next =
        answer == -1 ? (int)index + direction : id_index(s, (uintptr_t)answer);
    if (next < 0 || (UINT)next >= s->count)
      goto done;
    index = (UINT)next;
  }
done:
  s->changing = 0;
  return ok;
}
static void end_sheet(struct property_sheet *s, intptr_t result) {
  if (s->ended)
    return;
  s->result = result;
  s->ended = 1;
  if (s->h.dwFlags & PSH_MODELESS) {
    for (UINT i = 0; i < s->count; i++)
      ShowWindow(s->pages[i]->hwnd, SW_HIDE);
    /* Modeless property sheets stay alive until the application sees the
     * NULL current page and destroys the sheet, as the documented pump does. */
    s->active = UINT32_MAX;
  } else
    EndDialog(s->hwnd, result);
}
BOOL u32_property_sheet_key(HWND h, MSG *msg) {
  if (!msg || msg->message != WM_KEYDOWN || !(GetKeyState(VK_CONTROL) & 0x8000))
    return 0;
  struct property_sheet *s = sheet(h);
  if (!s || s->wizard || s->ended || !s->count ||
      (msg->hwnd != h && !IsChild(h, msg->hwnd)))
    return 0;
  if (msg->wParam != VK_TAB && msg->wParam != VK_PRIOR &&
      msg->wParam != VK_NEXT)
    return 0;
  BOOL back = msg->wParam == VK_PRIOR ||
              (msg->wParam == VK_TAB && (GetKeyState(VK_SHIFT) & 0x8000));
  UINT next =
      back ? (s->active + s->count - 1) % s->count : (s->active + 1) % s->count;
  s->refs++;
  activate(s, next, 1);
  release_sheet(s);
  return 1;
}
static BOOL apply(struct property_sheet *s, BOOL close) {
  if (s->applying || s->ended)
    return 0;
  s->applying = 1;
  BOOL ok = 0;
  if (s->active < s->count && notify(s, s->active, PSN_KILLACTIVE, 0))
    goto done;
  for (UINT i = 0; i < s->count && !s->ended; i++) {
    if (!s->pages[i]->created)
      continue;
    LRESULT answer = notify(s, i, PSN_APPLY, close);
    if (s->ended)
      goto done;
    if (answer) {
      if (answer != PSNRET_INVALID_NOCHANGEPAGE)
        activate(s, i, 0);
      goto done;
    }
    s->pages[i]->dirty = 0;
  }
  if (!s->ended) {
    buttons(s);
    ok = 1;
    if (close)
      end_sheet(s, s->result ? s->result : IDOK);
  }
done:
  s->applying = 0;
  return ok;
}
static void press(struct property_sheet *s, UINT command) {
  if (s->ended || s->changing || s->applying)
    return;
  if (command == IDCANCEL) {
    if (s->active < s->count && notify(s, s->active, PSN_QUERYCANCEL, 0))
      return;
    for (UINT i = 0; i < s->count && !s->ended; i++)
      notify(s, i, PSN_RESET, 0);
    if (!s->ended)
      end_sheet(s, 0);
  } else if (command == IDOK || command == ID_APPLY_NOW)
    apply(s, command == IDOK);
  else if (command == ID_HELP)
    notify(s, s->active, PSN_HELP, 0);
  else if (command == ID_WIZFINISH) {
    if (!notify(s, s->active, PSN_WIZFINISH, 0) && !s->ended)
      end_sheet(s, s->result ? s->result : IDOK);
  } else if (command == ID_WIZNEXT || command == ID_WIZBACK) {
    LRESULT answer = notify(
        s, s->active, command == ID_WIZNEXT ? PSN_WIZNEXT : PSN_WIZBACK, 0);
    if (answer == -1 || s->ended)
      return;
    int next = answer ? id_index(s, (uintptr_t)answer)
                      : (int)s->active + (command == ID_WIZNEXT ? 1 : -1);
    if (next >= 0 && (UINT)next < s->count)
      activate(s, (UINT)next, 1);
  }
}
static LRESULT W32API tabs_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  HWND owner = GetParent(h);
  struct property_sheet *s = sheet(owner);
  if (!s)
    return DefWindowProcA(h, m, wp, lp);
  s->refs++;
  LRESULT result = 0;
  if (m == WM_PAINT) {
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(h, &ps);
    RECT area;
    GetClientRect(h, &area);
    if (dc) {
      u32_color_rect(dc, area, GetSysColor(COLOR_BTNFACE));
      int x = 0;
      for (UINT i = 0; i < s->count; i++) {
        RECT tab = {x, 2, x + 90, area.bottom};
        DrawEdge(dc, &tab, i == s->active ? EDGE_RAISED : EDGE_ETCHED, BF_RECT);
        InflateRect(&tab, -5, -3);
        u32_mnemonic_text(dc, tab, s->pages[i]->title, 0,
                          GetSysColor(COLOR_BTNTEXT), 0x25u, 0);
        x += 90;
      }
      EndPaint(h, &ps);
    }
  } else if (m == WM_LBUTTONDOWN) {
    int index = (int16_t)lp / 90;
    if (index >= 0 && (UINT)index < s->count)
      activate(s, (UINT)index, 1);
  } else if (m == WM_NCHITTEST) {
    /* fx-sfix-r7: only the tab items take the mouse; the rest of the
     * strip is transparent (Wine 10.0 dlls/comctl32/tab.c TAB_NCHitTest:
     * HTTRANSPARENT where TAB_InternalHitTest finds no item). */
    POINT p = {(int16_t)lp, (int16_t)(lp >> 16)};
    RECT area;
    ScreenToClient(h, &p);
    GetClientRect(h, &area);
    result = p.x >= 0 && p.x < (LONG)s->count * 90 && p.y >= 2 && p.y < area.bottom ? HTCLIENT : HTTRANSPARENT;
  } else if (m == WM_GETDLGCODE)
    result = DLGC_WANTARROWS;
  else if (m == WM_KEYDOWN && s->count && !s->ended &&
           (wp == VK_LEFT || wp == VK_RIGHT || wp == VK_HOME || wp == VK_END)) {
    UINT next = wp == VK_HOME   ? 0
                : wp == VK_END  ? s->count - 1
                : wp == VK_LEFT ? (s->active + s->count - 1) % s->count
                                : (s->active + 1) % s->count;
    activate(s, next, 1);
  } else if (m == 0x130b)
    result = s->active; /* TCM_GETCURSEL */
  else if (m == 0x130c) {
    result = s->active;
    activate(s, (UINT)wp, 1);
  } else if (m == 0x1304)
    result = s->count; /* TCM_GETITEMCOUNT */
  else
    result = DefWindowProcA(h, m, wp, lp);
  release_sheet(s);
  return result;
}
static void paint_bitmap(HDC dc, HANDLE bitmap, int x, int y, int width,
                         int height) {
  const struct u32_graphics *g = u32_graphics();
  if (!g || !bitmap)
    return;
  struct {
    LONG type, width, height, widthbytes;
    uint16_t planes, bpp;
    void *bits;
  } b = {0};
  if (!g->object(U32_PTR(bitmap), sizeof(b), &b))
    return;
  DWORD mem = g->memory_dc(U32_PTR(dc));
  if (!mem)
    return;
  DWORD old = g->select(mem, U32_PTR(bitmap));
  if (width > b.width)
    width = b.width;
  if (height > b.height)
    height = b.height;
  g->bitblt(U32_PTR(dc), x, y, width, height, mem, 0, 0, 0xcc0020u);
  g->select(mem, old);
  g->delete_dc(mem);
}
static intptr_t W32API sheet_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  struct property_sheet *s = sheet(h);
  if (m == WM_INITDIALOG) {
    s = (void *)lp;
    s->refs++;
    s->hwnd = h;
    SetPropA(h, SHEET_PROP, (HANDLE)s);
    return 1;
  }
  if (!s)
    return 0;
  s->refs++;
  intptr_t result = 1;
  BOOL handled = 1;
  switch (m) {
  case WM_DESTROY:
    s->ended = 1;
    s->hwnd = 0;
    break;
  case WM_NCDESTROY:
    RemovePropA(h, SHEET_PROP);
    release_sheet(s);
    handled = 0;
    break;
  case WM_CLOSE:
    press(s, IDCANCEL);
    break;
  case WM_CTLCOLORSTATIC:
    if ((HWND)lp == s->header || (HWND)lp == s->subtitle) {
      const struct u32_graphics *g = u32_graphics();
      if (g) {
        g->bk_color((DWORD)wp, GetSysColor(COLOR_WINDOW));
        g->text_color((DWORD)wp, GetSysColor(COLOR_WINDOWTEXT));
      }
      result = (intptr_t)GetSysColorBrush(COLOR_WINDOW);
    } else {
      handled = 0;
      result = 0;
    }
    break;
  case WM_COMMAND:
    press(s, (UINT)wp & 65535u);
    break;
  case WM_PAINT: {
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(h, &ps);
    if (dc) {
      RECT f;
      GetClientRect(h, &f);
      u32_color_rect(dc, f, GetSysColor(COLOR_BTNFACE));
      if (s->wizard97 && s->active < s->count) {
        BOOL header = !(s->pages[s->active]->p.a.dwFlags & PSP_HIDEHEADER);
        if (header) {
          u32_color_rect(dc, (RECT){0, 0, s->width, 66},
                         GetSysColor(COLOR_WINDOW));
          paint_bitmap(dc, s->header_bitmap, s->width - 64, 0, 64, 64);
          RECT edge = {0, 65, s->width, 67};
          DrawEdge(dc, &edge, EDGE_ETCHED, BF_TOP);
        } else
          paint_bitmap(dc, s->watermark, 0, 0, 164, s->page_height);
      }
      RECT edge = {10, s->page_height + 5, s->width - 10, s->page_height + 7};
      DrawEdge(dc, &edge, EDGE_ETCHED, BF_TOP);
      EndPaint(h, &ps);
    }
    break;
  }
  case PSM_GETCURRENTPAGEHWND:
    result = !s->ended && s->active < s->count
                 ? (intptr_t)s->pages[s->active]->hwnd
                 : 0;
    break;
  case PSM_GETTABCONTROL:
    result = (intptr_t)s->tab;
    break;
  case PSM_SETCURSEL: {
    int i = lp ? page_index(s, (HANDLE)lp) : (int)wp;
    result = i >= 0 && activate(s, (UINT)i, 1);
    break;
  }
  case PSM_SETCURSELID: {
    int i = id_index(s, (uintptr_t)lp);
    result = i >= 0 && activate(s, (UINT)i, 1);
    break;
  }
  case PSM_CHANGED:
  case PSM_UNCHANGED: {
    int i = window_index(s, (HWND)wp);
    if (i >= 0)
      s->pages[i]->dirty = m == PSM_CHANGED;
    buttons(s);
    break;
  }
  case PSM_APPLY:
    result = apply(s, 0);
    break;
  case PSM_SETWIZBUTTONS:
    s->explicit_buttons = 1;
    s->buttons = (UINT)lp;
    buttons(s);
    break;
  case PSM_PRESSBUTTON: {
    static const UINT ids[] = {ID_WIZBACK,   ID_WIZNEXT, ID_WIZFINISH, IDOK,
                               ID_APPLY_NOW, IDCANCEL,   ID_HELP};
    if (wp < sizeof(ids) / sizeof(*ids))
      press(s, ids[wp]);
    break;
  }
  case PSM_RESTARTWINDOWS:
    s->result = 2;
    break;
  case PSM_REBOOTSYSTEM:
    s->result = 3;
    break;
  case PSM_CANCELTOCLOSE:
    SetDlgItemTextA(h, IDOK, W32_TEXT("Close", "Chiudi"));
    EnableWindow(GetDlgItem(h, IDCANCEL), 0);
    break;
  case PSM_GETRESULT:
    result = s->result;
    break;
  case PSM_ISDIALOGMESSAGE:
    result = lp && IsDialogMessageA(h, (MSG *)lp);
    break;
  case PSM_QUERYSIBLINGS:
    result = 0;
    for (UINT i = 0; i < s->count && !s->ended; i++) {
      HWND p = s->pages[i]->hwnd;
      if (p && (result = SendMessageA(p, PSM_QUERYSIBLINGS, wp, lp)))
        break;
    }
    break;
  case PSM_SETTITLEA:
  case PSM_SETTITLEW: {
    char caption[256];
    text(caption, sizeof(caption), (void *)lp, m == PSM_SETTITLEW,
         s->h.hInstance);
    SetWindowTextA(h, caption);
    break;
  }
  case PSM_SETFINISHTEXTA:
  case PSM_SETFINISHTEXTW: {
    char label[256];
    text(label, sizeof(label), (void *)lp, m == PSM_SETFINISHTEXTW,
         s->h.hInstance);
    SetDlgItemTextA(h, ID_WIZFINISH, label);
    s->buttons |= PSWIZB_FINISH;
    s->buttons &= ~PSWIZB_NEXT;
    buttons(s);
    break;
  }
  case PSM_SETHEADERTITLEA:
  case PSM_SETHEADERTITLEW:
  case PSM_SETHEADERSUBTITLEA:
  case PSM_SETHEADERSUBTITLEW:
    if (wp < s->count) {
      struct property_page *p = s->pages[wp];
      BOOL sub = m == PSM_SETHEADERSUBTITLEA || m == PSM_SETHEADERSUBTITLEW;
      text(sub ? p->subtitle : p->header,
           sub ? sizeof(p->subtitle) : sizeof(p->header), (void *)lp,
           m == PSM_SETHEADERTITLEW || m == PSM_SETHEADERSUBTITLEW,
           p->p.a.hInstance);
      if (wp == s->active)
        position_page(s, p);
    }
    break;
  case PSM_HWNDTOINDEX:
    result = window_index(s, (HWND)lp);
    break;
  case PSM_INDEXTOHWND:
    result = wp < s->count ? (intptr_t)s->pages[wp]->hwnd : 0;
    break;
  case PSM_PAGETOINDEX:
    result = page_index(s, (HANDLE)lp);
    break;
  case PSM_INDEXTOPAGE:
    result = wp < s->count ? (intptr_t)s->pages[wp] : 0;
    break;
  case PSM_IDTOINDEX:
    result = id_index(s, (uintptr_t)lp);
    break;
  case PSM_INDEXTOID:
    result = wp < s->count ? (intptr_t)s->pages[wp]->p.a.pszTemplate : 0;
    break;
  case PSM_ADDPAGE:
  case PSM_INSERTPAGE: {
    struct property_page *p = page((HANDLE)lp);
    result = 0;
    if (!p || p->attached || s->count == SHEET_PAGES || s->changing ||
        s->applying || s->ended)
      break;
    UINT index = s->count;
    if (m == PSM_INSERTPAGE) {
      int before =
          (uintptr_t)wp < SHEET_PAGES ? (int)wp : page_index(s, (HANDLE)wp);
      if (before >= 0 && (UINT)before < s->count)
        index = (UINT)before;
    }
    for (UINT i = s->count; i > index; i--)
      s->pages[i] = s->pages[i - 1];
    s->pages[index] = p;
    s->count++;
    p->attached = 1;
    if (index <= s->active)
      s->active++;
    if (p->p.a.dwFlags & PSP_PREMATURE)
      ensure_page(s, index);
    InvalidateRect(s->tab, 0, 1);
    result = 1;
    break;
  }
  case PSM_REMOVEPAGE: {
    int index = lp ? page_index(s, (HANDLE)lp) : (int)wp;
    if (index < 0 || (UINT)index >= s->count || s->changing || s->applying ||
        s->ended)
      break;
    struct property_page *p = s->pages[index];
    BOOL active = s->active == (UINT)index;
    if (p->hwnd)
      DestroyWindow(p->hwnd);
    for (UINT i = (UINT)index + 1; i < s->count; i++)
      s->pages[i - 1] = s->pages[i];
    s->count--;
    page_free(p, 1);
    if (active) {
      s->active = UINT32_MAX;
      if (s->count)
        activate(s, (UINT)index < s->count ? (UINT)index : s->count - 1, 0);
      else
        end_sheet(s, 0);
    } else if ((UINT)index < s->active)
      s->active--;
    InvalidateRect(s->tab, 0, 1);
    break;
  }
  case PSM_RECALCPAGESIZES:
    result = 1;
    break;
  default:
    handled = 0;
    result = 0;
    break;
  }
  if (IsWindow(h))
    SetWindowLongA(h, DWL_MSGRESULT, result);
  release_sheet(s);
  return m == WM_CTLCOLORSTATIC ? result : handled;
}
static HWND add_control(struct property_sheet *s, const char *klass,
                        const char *title, UINT id, int x, int y, int w, int h,
                        DWORD style) {
  return CreateWindowExA(0, klass, title, WS_CHILD | WS_VISIBLE | style, x, y,
                         w, h, s->hwnd, (HANDLE)(uintptr_t)id, s->h.hInstance,
                         0);
}
static intptr_t property_sheet(const void *header, BOOL wide) {
  U32_GUARD;
  const PROPSHEETHEADERA *in = header;
  if (!in || in->dwSize < __builtin_offsetof(PROPSHEETHEADERA, hbmWatermark) ||
      in->dwSize > sizeof(*in) || !in->nPages || in->nPages > SHEET_PAGES ||
      !in->ppsp) {
    u32_fail(87);
    return -1;
  }
  struct property_sheet *s = u32_alloc(sizeof(*s));
  if (!s)
    return -1;
  w32_fill(s, 0, sizeof(*s));
  w32_copy(&s->h, in, in->dwSize);
  s->refs = 1;
  s->wide = wide;
  s->active = UINT32_MAX;
  s->wizard = !!(in->dwFlags & (PSH_WIZARD | PSH_WIZARD97 | PSH_WIZARD97_OLD));
  s->wizard97 = !!(in->dwFlags & (PSH_WIZARD97 | PSH_WIZARD97_OLD));
  s->width = 450;
  s->page_height = s->wizard97 ? 300 : 270;
  const uint8_t *cursor = (const void *)in->ppsp;
  for (UINT i = 0; i < in->nPages; i++) {
    HPROPSHEETPAGE handle;
    if (in->dwFlags & PSH_PROPSHEETPAGE) {
      const PROPSHEETPAGEA *p = (const void *)cursor;
      handle = make_page(p, wide);
      if (p->dwSize < __builtin_offsetof(PROPSHEETPAGEA, pszHeaderTitle))
        goto fail;
      cursor += p->dwSize;
    } else
      handle = in->phpage[i];
    struct property_page *p = page(handle);
    if (!p || p->attached)
      goto fail;
    p->attached = 1;
    s->pages[s->count++] = p;
    struct u32_template *t = u32_alloc(sizeof(*t));
    if (!t)
      goto fail;
    w32_fill(t, 0, sizeof(*t));
    BOOL ok = page_template(p, t);
    int width = t->cx * 2 + 20, height = t->cy * 2 + (s->wizard97 ? 80
                                                      : s->wizard ? 16
                                                                  : 40);
    u32_free(t);
    if (!ok)
      goto fail;
    if (width > s->width)
      s->width = width;
    if (height > s->page_height)
      s->page_height = height;
  }
  s->height = s->page_height + 52;
  struct u32_template *t = u32_alloc(sizeof(*t));
  if (!t)
    goto fail;
  w32_fill(t, 0, sizeof(*t));
  t->style = WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER;
  t->cx = s->width / 2;
  t->cy = s->height / 2;
  text(t->title, sizeof(t->title), in->pszCaption, wide, in->hInstance);
  if (in->dwFlags & PSH_PROPTITLE) {
    char caption[256];
    u32_strcpy(caption, sizeof(caption), t->title);
    size_t n = w32_strlen(caption);
    if (n + 11 < sizeof(caption)) {
      w32_copy(caption + n, " Properties", 12);
      u32_strcpy(t->title, sizeof(t->title), caption);
    }
  }
  if ((in->dwFlags & PSH_USECALLBACK) && in->pfnCallback) {
    struct {
      DLGTEMPLATE d;
      uint16_t menu, klass, title;
    } raw = {{t->style, 0, 0, 0, 0, (int16_t)t->cx, (int16_t)t->cy}, 0, 0, 0};
    in->pfnCallback(0, PSCB_PRECREATE, (LPARAM)&raw);
    t->style = raw.d.style;
    t->cx = raw.d.cx;
    t->cy = raw.d.cy;
  }
  HWND h = u32_dialog_create(in->hInstance, t, in->hwndParent, sheet_proc,
                             (LPARAM)s, !(in->dwFlags & PSH_MODELESS));
  u32_free(t);
  if (!h)
    goto fail;
  /* WM_INITDIALOG gave the window its own reference. */
  RECT client;
  GetClientRect(h, &client);
  s->width = client.right;
  s->height = client.bottom;
  s->page_height = s->height - 52;
  const struct u32_graphics *g = u32_graphics();
  if (g) {
    struct u32_logfont lf = {.height = -13, .weight = 700};
    u32_strcpy(lf.face, 32, "MS Sans Serif");
    s->bold = (HANDLE)(uintptr_t)g->font_indirect(&lf);
  }
  s->header =
      add_control(s, "Static", "", 0x3100, 20, 12, s->width - 100, 20, 0);
  SendMessageA(s->header, WM_SETFONT, (WPARAM)s->bold, 0);
  s->subtitle =
      add_control(s, "Static", "", 0x3101, 32, 35, s->width - 112, 27, 0);
  if (in->dwFlags & PSH_WATERMARK) {
    s->watermark =
        (in->dwFlags & PSH_USEHBMWATERMARK) ? s->h.hbmWatermark
        : wide ? LoadBitmapW(in->hInstance, (const WCHAR *)s->h.pszbmWatermark)
               : LoadBitmapA(in->hInstance, s->h.pszbmWatermark);
    s->own_watermark = !(in->dwFlags & PSH_USEHBMWATERMARK);
  }
  if (in->dwFlags & PSH_HEADER) {
    s->header_bitmap =
        (in->dwFlags & PSH_USEHBMHEADER) ? s->h.hbmHeader
        : wide ? LoadBitmapW(in->hInstance, (const WCHAR *)s->h.pszbmHeader)
               : LoadBitmapA(in->hInstance, s->h.pszbmHeader);
    s->own_header = !(in->dwFlags & PSH_USEHBMHEADER);
  }
  if (!s->wizard) {
    if (!u32_class(TAB_CLASS, 0)) {
      WNDCLASSA c = {.lpfnWndProc = tabs_proc, .lpszClassName = TAB_CLASS};
      RegisterClassA(&c);
    }
    s->tab = add_control(s, TAB_CLASS, "", TAB_ID, 10, 8, s->width - 20, 26,
                         WS_TABSTOP);
  }
  int y = s->height - 34, x = s->width - 90;
  if (in->dwFlags & PSH_HASHELP) {
    add_control(s, "Button", W32_TEXT("Help", "Guida"), ID_HELP, x, y, 78, 24, WS_TABSTOP);
    x -= 84;
  }
  add_control(s, "Button", W32_TEXT("Cancel", "Annulla"), IDCANCEL, x, y, 78, 24, WS_TABSTOP);
  x -= 84;
  if (s->wizard) {
    add_control(s, "Button", W32_TEXT("&Finish", "&Fine"), ID_WIZFINISH, x, y, 78, 24, WS_TABSTOP);
    if (in->dwFlags & PSH_WIZARDHASFINISH)
      x -= 84;
    add_control(s, "Button", W32_TEXT("&Next >", "&Avanti >"), ID_WIZNEXT, x, y, 78, 24,
                WS_TABSTOP | BS_DEFPUSHBUTTON);
    x -= 84;
    add_control(s, "Button", W32_TEXT("< &Back", "< &Indietro"), ID_WIZBACK, x, y, 78, 24, WS_TABSTOP);
  } else {
    if (!(in->dwFlags & PSH_NOAPPLYNOW)) {
      add_control(s, "Button", W32_TEXT("Apply", "Applica"), ID_APPLY_NOW, x, y, 78, 24, WS_TABSTOP);
      x -= 84;
    }
    add_control(s, "Button", "OK", IDOK, x, y, 78, 24,
                WS_TABSTOP | BS_DEFPUSHBUTTON);
  }
  if ((in->dwFlags & PSH_USECALLBACK) && in->pfnCallback)
    in->pfnCallback(h, PSCB_INITIALIZED, 0);
  if (!s->hwnd) {
    release_sheet(s);
    return -1;
  }
  for (UINT i = 0; i < s->count; i++)
    if (s->pages[i]->p.a.dwFlags & PSP_PREMATURE)
      ensure_page(s, i);
  UINT start = in->nStartPage;
  if (in->dwFlags & PSH_USEPSTARTPAGE) {
    char name[256];
    text(name, sizeof(name), in->pStartPage, wide, in->hInstance);
    start = 0;
    for (UINT i = 0; i < s->count; i++)
      if (!u32_stricmp(name, s->pages[i]->title)) {
        start = i;
        break;
      }
  }
  if (start >= s->count)
    start = 0;
  if (!activate(s, start, 0)) {
    if (s->hwnd)
      DestroyWindow(h);
    release_sheet(s);
    return -1;
  }
  ShowWindow(h, SW_SHOW);
  intptr_t result;
  if (in->dwFlags & PSH_MODELESS)
    result = (intptr_t)h;
  else
    result = u32_dialog_run(h, in->hwndParent);
  release_sheet(s);
  return result;
fail:
  release_sheet(s);
  return -1;
}
intptr_t W32API PropertySheetA(const PROPSHEETHEADERA *h) {
  return property_sheet(h, 0);
}
intptr_t W32API PropertySheetW(const PROPSHEETHEADERW *h) {
  return property_sheet(h, 1);
}
