/* MessageBox(Ex): a dialog built by the dialog manager with the message
 * font, stock icons, button sets, default button and owner disabling.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "unicode.h"
#include <w32/ui_language.h>
#define ICON_ID 0x14
#define TEXT_ID 0xffff
#define MARGIN 12
#define BUTTON_W 75
#define BUTTON_H 23
#define BUTTON_GAP 6
struct box {
  UINT type, buttons[4], count;
  BOOL cancel;
  const char *text;
  HICON icon;              /* fx-pointprint c33: MB_USERICON's icon (MessageBoxIndirect) */
  uintptr_t help_id;       /* dwContextHelpId */
  MSGBOXCALLBACK callback; /* lpfnMsgBoxCallback */
};
/* Italian: Windows 98 Italian edition; the access keys of each button set
 * stay unique (In&terrompi / &Riprova / &Ignora). */
static const char *button_text(UINT id, int italian) {
  switch (id) {
  case IDOK:
    return "OK";
  case IDCANCEL:
    return italian ? "Annulla" : "Cancel";
  case IDABORT:
    return italian ? "In&terrompi" : "&Abort";
  case IDRETRY:
    return italian ? "&Riprova" : "&Retry";
  case IDIGNORE:
    return italian ? "&Ignora" : "&Ignore";
  case IDYES:
    return italian ? "&S\xec" : "&Yes";
  case IDNO:
    return "&No";
  case IDHELP:
    return italian ? "Guida" : "Help";
  default:
    return "";
  }
}
static UINT buttons_for(UINT type, UINT *out, BOOL *cancel) {
  static const UINT sets[6][3] = {{IDOK, 0, 0},
                                  {IDOK, IDCANCEL, 0},
                                  {IDABORT, IDRETRY, IDIGNORE},
                                  {IDYES, IDNO, IDCANCEL},
                                  {IDYES, IDNO, 0},
                                  {IDRETRY, IDCANCEL, 0}};
  UINT set = type & MB_TYPEMASK, n = 0;
  if (set > 5)
    set = 0;
  for (UINT i = 0; i < 3 && sets[set][i]; i++)
    out[n++] = sets[set][i];
  if (type & MB_HELP)
    out[n++] = IDHELP;
  *cancel = set == 0 || set == 1 || set == 3 || set == 5;
  return n;
}
static int icon_for(UINT type) {
  switch (type & MB_ICONMASK) {
  case MB_ICONHAND:
    return 32513;
  case MB_ICONQUESTION:
    return 32514;
  case MB_ICONEXCLAMATION:
    return 32515;
  case MB_ICONASTERISK:
    return 32516;
  default:
    return 0;
  }
}
/* Wrapped text extent with the dialog's font. */
static RECT measure(HWND dlg, const char *text, int width) {
  RECT r = {0, 0, width, 0};
  const struct u32_graphics *g = u32_graphics();
  HFONT font = (HFONT)SendMessageA(dlg, WM_GETFONT, 0, 0);
  if (g && g->memory_dc) {
    DWORD dc = g->memory_dc(0);
    if (dc) {
      DWORD old = font ? g->select(dc, U32_PTR(font)) : 0;
      g->draw_text(dc, text, -1, &r, 0x400u | 0x10u | 0x40u | 0x800u, 0, 0);
      if (old)
        g->select(dc, old);
      g->delete_dc(dc);
      return r;
    }
  }
  const struct u32_font_info *f = u32_font_info(font);
  int lines = 1, x = 0, widest = 0;
  for (const char *p = text; *p; p++) {
    if (*p == '\n' || x + f->widths[(uint8_t)*p] > width) {
      lines++;
      x = 0;
      if (*p == '\n')
        continue;
    }
    x += f->widths[(uint8_t)*p];
    if (x > widest)
      widest = x;
  }
  r.right = widest;
  r.bottom = lines * f->height;
  return r;
}
static void layout(HWND dlg, struct box *b) {
  int screen = GetSystemMetrics(0);
  HWND icon = GetDlgItem(dlg, ICON_ID), text = GetDlgItem(dlg, TEXT_ID);
  int icon_w = icon ? 32 : 0, text_x = MARGIN + (icon ? icon_w + MARGIN : 0);
  int limit = screen * 5 / 8 - text_x - MARGIN;
  if (limit < 100)
    limit = 100;
  RECT t = measure(dlg, b->text, limit);
  int text_h = t.bottom - t.top, text_w = t.right - t.left;
  int content_h = text_h > icon_w ? text_h : icon_w;
  int text_y = MARGIN + (icon && text_h < icon_w ? (icon_w - text_h) / 2 : 0);
  int row = (int)b->count * BUTTON_W + ((int)b->count - 1) * BUTTON_GAP;
  int width = text_x + text_w + MARGIN;
  if (width < row + 2 * MARGIN)
    width = row + 2 * MARGIN;
  char caption[256];
  GetWindowTextA(dlg, caption, sizeof(caption));
  const struct u32_font_info *cf = u32_font_info(0);
  int caption_w = u32_text_width(cf, caption, (int)w32_strlen(caption)) + 48;
  if (width < caption_w)
    width = caption_w;
  int buttons_y = MARGIN + content_h + MARGIN;
  int height = buttons_y + BUTTON_H + MARGIN;
  if (icon)
    MoveWindow(icon, MARGIN, MARGIN, 32, 32, 0);
  if (text)
    MoveWindow(text, text_x, text_y, text_w + 1, text_h, 0);
  int x = (width - row) / 2;
  for (UINT i = 0; i < b->count; i++) {
    HWND button = GetDlgItem(dlg, (int)b->buttons[i]);
    if (button)
      MoveWindow(button, x, buttons_y, BUTTON_W, BUTTON_H, 0);
    x += BUTTON_W + BUTTON_GAP;
  }
  RECT window = {0, 0, width, height};
  AdjustWindowRectEx(&window, (DWORD)GetWindowLongA(dlg, GWL_STYLE), 0,
                     (DWORD)GetWindowLongA(dlg, GWL_EXSTYLE));
  int ww = window.right - window.left, wh = window.bottom - window.top;
  RECT area = {0, 0, screen, GetSystemMetrics(1)};
  SystemParametersInfoA(48, 0, &area, 0);
  HWND owner = GetWindow(dlg, 4);
  RECT center = area;
  if (owner && IsWindowVisible(owner))
    GetWindowRect(owner, &center);
  int left = (center.left + center.right - ww) / 2,
      top = (center.top + center.bottom - wh) / 2;
  if (left + ww > area.right)
    left = area.right - ww;
  if (top + wh > area.bottom)
    top = area.bottom - wh;
  if (left < area.left)
    left = area.left;
  if (top < area.top)
    top = area.top;
  MoveWindow(dlg, left, top, ww, wh, 0);
}
/* fx-pointprint c33: a help event of the box (Wine 10.0 dlls/user32/msgbox.c MSGBOX_DlgProc WM_HELP; Microsoft,
 * MSGBOXPARAMS: "dwContextHelpId: Identifies a help context. If a help event occurs, this value is specified in the
 * HELPINFO structure that the message box sends to the owner window or callback function"; "lpfnMsgBoxCallback: ... If
 * this member is NULL, then the message box sends WM_HELP messages to the owner window"): the box's context help id in
 * dwContextId, to the callback when there is one, else WM_HELP to the owner. */
static void box_help(HWND dlg, struct box *b, const HELPINFO *in) {
  HELPINFO hi = *in;
  hi.dwContextId = GetWindowContextHelpId(dlg);
  if (b->callback) {
    b->callback(&hi);
    return;
  }
  HWND owner = GetWindow(dlg, 4);
  if (owner)
    SendMessageA(owner, WM_HELP, 0, (LPARAM)&hi);
}
static intptr_t W32API box_proc(HWND dlg, UINT m, WPARAM wp, LPARAM lp) {
  struct box *b = (struct box *)GetPropA(dlg, "CiukiMessageBox");
  if (m == WM_INITDIALOG) {
    b = (struct box *)lp;
    SetPropA(dlg, "CiukiMessageBox", (HANDLE)b);
    SetWindowContextHelpId(dlg, (DWORD)b->help_id); /* c33 (Wine: before MSGBOX_OnInit) */
    if (b->icon)                                     /* c33: MB_USERICON (Wine MSGBOX_OnInit) */
      SendDlgItemMessageA(dlg, ICON_ID, STM_SETICON, (WPARAM)b->icon, 0);
    HWND label = GetDlgItem(dlg, TEXT_ID);
    if (label && w32_strlen(b->text) > 255)
      SetWindowTextA(label, b->text);
    layout(dlg, b);
    UINT index = (b->type & MB_DEFMASK) >> 8;
    if (index >= b->count)
      index = 0;
    HWND def = GetDlgItem(dlg, (int)b->buttons[index]);
    SendMessageA(dlg, DM_SETDEFID, b->buttons[index], 0);
    if (def)
      u32_dialog_focus(dlg, def);
    if (b->type & MB_SETFOREGROUND)
      SetForegroundWindow(dlg);
    return 0;
  }
  if (m == WM_HELP && b && lp) {
    /* fx-pointprint c34: F1 in any message box (with or without MB_HELP) is a help event of the box, as Windows does:
     * Wine 10.0 dlls/user32/msgbox.c MSGBOX_DlgProc handles WM_HELP for every box (the HELPINFO with the box's
     * context id to lpfnMsgBoxCallback, else WM_HELP to the owner); Microsoft, MessageBox: "MB_HELP: Adds a Help
     * button to the message box. When the user clicks the Help button or presses F1, the system sends a WM_HELP
     * message to the owner" (F1 is the help key of every window, DefWindowProc; MB_HELP only adds the button). */
    box_help(dlg, b, (const HELPINFO *)lp);
    return 1;
  }
  if (m == WM_COMMAND && b) {
    UINT id = (UINT)(wp & 0xffff);
    if (id == IDHELP) {
      /* G15 (MB_HELP): the Help button sends WM_HELP to the owner window (c33: or calls lpfnMsgBoxCallback), with
       * the box's dwContextHelpId. */
      HELPINFO hi;
      hi.cbSize = sizeof(hi);
      hi.iContextType = HELPINFO_WINDOW;
      hi.iCtrlId = IDHELP;
      hi.hItemHandle = GetDlgItem(dlg, IDHELP);
      hi.dwContextId = 0;
      GetCursorPos(&hi.MousePos);
      box_help(dlg, b, &hi);
      return 1;
    }
    if (id == IDCANCEL && !GetDlgItem(dlg, IDCANCEL)) {
      if (!b->cancel)
        return 1;
      id = b->buttons[0];
    }
    for (UINT i = 0; i < b->count; i++)
      if (b->buttons[i] == id) {
        RemovePropA(dlg, "CiukiMessageBox");
        EndDialog(dlg, (intptr_t)id);
        return 1;
      }
    return 1;
  }
  return 0;
}
static int message_box(HWND owner, const char *text, const char *caption,
                       UINT type, uint16_t language, HICON user_icon,
                       uintptr_t help_id, MSGBOXCALLBACK callback) {
  int italian = w32_ui_italian(language); /* wLanguageId: the predefined buttons' language */
  struct box b = {0};
  b.type = type;
  b.text = text ? text : "";
  b.icon = user_icon;
  b.help_id = help_id;
  b.callback = callback;
  b.count = buttons_for(type, b.buttons, &b.cancel);
  struct u32_template *t = u32_alloc(sizeof(*t));
  if (!t)
    return u32_fail(8);
  w32_fill(t, 0, sizeof(*t));
  /* fx-hlis5: MB_SYSTEMMODAL makes a system-modal box (DS_SYSMODAL), which
   * the first-ShowWindow STARTUPINFO override never hides. */
  t->style = WS_POPUP | WS_CAPTION | 0x80000u | DS_MODALFRAME | DS_SETFONT |
             WS_VISIBLE | (type & MB_SYSTEMMODAL ? DS_SYSMODAL : 0);
  t->ex = (type & (MB_SYSTEMMODAL | MB_TOPMOST)) ? WS_EX_TOPMOST : 0;
  t->cx = t->cy = 40;
  t->has_font = 1;
  t->point = 8;
  u32_strcpy(t->face, sizeof(t->face), "MS Sans Serif");
  u32_strcpy(t->title, sizeof(t->title), caption ? caption : italian ? "Errore" : "Error");
  UINT n = 0;
  int icon = icon_for(type);
  if (icon || user_icon) {
    /* c33: MB_USERICON's icon is set by WM_INITDIALOG (STM_SETICON), as Wine's MSGBOX_OnInit does; a user icon
     * that did not load leaves no icon, as Windows lays the box out without one. */
    struct u32_template_item *it = &t->items[n++];
    u32_strcpy(it->klass, sizeof(it->klass), "STATIC");
    it->style = WS_CHILD | WS_VISIBLE | SS_ICON;
    it->id = ICON_ID;
    it->text_ordinal = (UINT)icon;
    it->cx = it->cy = 21;
  }
  struct u32_template_item *label = &t->items[n++];
  u32_strcpy(label->klass, sizeof(label->klass), "STATIC");
  label->style = WS_CHILD | WS_VISIBLE | WS_GROUP | SS_NOPREFIX |
                 (type & MB_RIGHT ? SS_RIGHT : SS_LEFT);
  label->id = TEXT_ID;
  u32_strcpy(label->text, sizeof(label->text), b.text);
  UINT index = (type & MB_DEFMASK) >> 8;
  if (index >= b.count)
    index = 0;
  for (UINT i = 0; i < b.count; i++) {
    struct u32_template_item *it = &t->items[n++];
    u32_strcpy(it->klass, sizeof(it->klass), "BUTTON");
    it->style = WS_CHILD | WS_VISIBLE | WS_TABSTOP | (i ? 0 : WS_GROUP) |
                (i == index ? BS_DEFPUSHBUTTON : BS_PUSHBUTTON);
    it->id = b.buttons[i];
    u32_strcpy(it->text, sizeof(it->text), button_text(b.buttons[i], italian));
    it->cx = 50;
    it->cy = 14;
  }
  t->count = n;
  /* Long texts exceed the 255-byte template field; WM_INITDIALOG sets the
   * label from the caller's buffer before the layout. */
  HWND top = owner;
  while (top && (GetWindowLongA(top, GWL_STYLE) & WS_CHILD))
    top = GetParent(top);
  HWND disabled[U32_WINDOWS];
  UINT disabled_count = 0;
  if ((type & MB_MODEMASK) == MB_TASKMODAL && !top) {
    for (UINT i = 0; i < U32_WINDOWS; i++) {
      struct u32_window *w = &u32_windows[i];
      if (w->handle && !(w->style & WS_CHILD) && w->tid == u32_tid() &&
          IsWindowEnabled(w->handle) && IsWindowVisible(w->handle)) {
        EnableWindow(w->handle, 0);
        disabled[disabled_count++] = w->handle;
      }
    }
  }
  MessageBeep(type & MB_ICONMASK);
  t->diagnostic_kind = CIUKI_W32_UI_MESSAGE;
  HWND dlg = u32_dialog_create(0, t, top, box_proc, (LPARAM)&b, 1);
  u32_free(t);
  if (!dlg) {
    for (UINT i = 0; i < disabled_count; i++)
      if (IsWindow(disabled[i]))
        EnableWindow(disabled[i], 1);
    return 0;
  }
  intptr_t result = u32_dialog_run(dlg, top);
  for (UINT i = 0; i < disabled_count; i++)
    if (IsWindow(disabled[i]))
      EnableWindow(disabled[i], 1);
  return result > 0 ? (int)result : 0;
}
int W32API MessageBoxExA(HWND owner, const char *text, const char *caption,
                         UINT type, uint16_t language) {
  U32_GUARD;
  return message_box(owner, text, caption, type, language, 0, 0, 0);
}
int W32API MessageBoxA(HWND owner, const char *text, const char *caption,
                       UINT type) {
  return MessageBoxExA(owner, text, caption, type, 0);
}
/* fx-pointprint c33: MessageBoxIndirect as Windows (Microsoft, MSGBOXPARAMS and MessageBoxIndirect; Wine 10.0
 * dlls/user32/msgbox.c MessageBoxIndirectA/W and MSGBOX_OnInit, read only):
 *  - lpszText and lpszCaption are strings or MAKEINTRESOURCE string ids of hInstance's string table (Wine: LoadStringW
 *    of the id; a caption id that does not load gives the default caption "Error", a text id the empty text);
 *  - MB_USERICON (80h): the icon lpszIcon (a name or MAKEINTRESOURCE id) of hInstance, LoadIcon(hInstance, lpszIcon), in
 *    the box's icon place; one that does not load leaves the box without an icon;
 *  - dwContextHelpId: the box's context help id, given in the HELPINFO of its help events; lpfnMsgBoxCallback: receives
 *    them instead of the owner's WM_HELP;
 *  - dwLanguageId: the language of the predefined buttons, as MessageBoxEx's wLanguageId.
 * Strings up to 1023 characters are taken from a string table, as LoadString into the box's text buffer. */
#define BOX_RESOURCE_TEXT 1024
HICON W32API LoadIconW(HINSTANCE, const WCHAR *);   /* wide.c */
static int indirect(const MSGBOXPARAMSA *p, const char *text, const char *caption, HICON icon) {
  UINT type = p->dwStyle;
  if ((type & MB_ICONMASK) == 0x80u)
    type &= ~0x80u; /* no stock icon; the user icon (if it loaded) takes the place */
  return message_box(p->hwndOwner, text, caption, type, (uint16_t)p->dwLanguageId,
                     (p->dwStyle & MB_ICONMASK) == 0x80u ? icon : 0, p->dwContextHelpId,
                     p->lpfnMsgBoxCallback);
}
int W32API MessageBoxIndirectA(const MSGBOXPARAMSA *p) {
  U32_GUARD;
  if (!p || p->cbSize != sizeof(*p))
    return u32_fail(87);
  char *buffer = 0;
  const char *text = p->lpszText, *caption = p->lpszCaption;
  if ((text && !((uintptr_t)text >> 16)) || (caption && !((uintptr_t)caption >> 16))) {
    if (!(buffer = u32_alloc(2 * BOX_RESOURCE_TEXT)))
      return u32_fail(8);
    if (text && !((uintptr_t)text >> 16)) {
      if (LoadStringA(p->hInstance, (UINT)(uintptr_t)text, buffer, BOX_RESOURCE_TEXT) <= 0)
        buffer[0] = 0;
      text = buffer;
    }
    if (caption && !((uintptr_t)caption >> 16)) {
      char *c = buffer + BOX_RESOURCE_TEXT;
      caption = LoadStringA(p->hInstance, (UINT)(uintptr_t)caption, c, BOX_RESOURCE_TEXT) > 0 ? c : 0;
    }
  }
  HICON icon = (p->dwStyle & MB_ICONMASK) == 0x80u ? LoadIconA(p->hInstance, p->lpszIcon) : 0;
  int r = indirect(p, text, caption, icon);
  if (buffer)
    u32_free(buffer);
  return r;
}
int W32API MessageBoxIndirectW(const MSGBOXPARAMSW *p) {
  U32_GUARD;
  if (!p || p->cbSize != sizeof(*p))
    return u32_fail(87);
  /* The A form's block with narrowed strings; ids and the icon name pass through LoadStringW and LoadIconW. */
  MSGBOXPARAMSA a = {sizeof(a), p->hwndOwner, p->hInstance, 0, 0, p->dwStyle, 0,
                     p->dwContextHelpId, p->lpfnMsgBoxCallback, p->dwLanguageId};
  WCHAR *wide = 0;
  char *text = 0, *caption = 0;
  int r = 0, failed = 0;
  const WCHAR *t = p->lpszText, *c = p->lpszCaption;
  if ((t && !((uintptr_t)t >> 16)) || (c && !((uintptr_t)c >> 16))) {
    if (!(wide = u32_alloc(2 * BOX_RESOURCE_TEXT * sizeof(WCHAR))))
      return u32_fail(8);
    if (t && !((uintptr_t)t >> 16)) {
      if (LoadStringW(p->hInstance, (UINT)(uintptr_t)t, wide, BOX_RESOURCE_TEXT) <= 0)
        wide[0] = 0;
      t = wide;
    }
    if (c && !((uintptr_t)c >> 16)) {
      WCHAR *w = wide + BOX_RESOURCE_TEXT;
      c = LoadStringW(p->hInstance, (UINT)(uintptr_t)c, w, BOX_RESOURCE_TEXT) > 0 ? w : 0;
    }
  }
  if (t && !(text = u32_narrow(t)))
    failed = 1;
  if (c && !(caption = u32_narrow(c)))
    failed = 1;
  HICON icon = (p->dwStyle & MB_ICONMASK) == 0x80u ? LoadIconW(p->hInstance, p->lpszIcon) : 0;
  if (failed)
    u32_fail(8);
  else
    r = indirect(&a, text, caption, icon);
  u32_text_free(text);
  u32_text_free(caption);
  if (wide)
    u32_free(wide);
  return r;
}
