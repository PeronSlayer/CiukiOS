/* Native USER Rich Edit over the shared WordPad document/RTF engine.
 * Full Win32 RICHED20/RICHED32 providers remain the pinned Wine DLLs.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
/* Macro namespace must precede the shared model's declarations. */
// clang-format off
#include "rich_names.h"
#include "../../../apps/wordpad/rich.h"
// clang-format on
#include "unicode.h"
#include <w32/richedit.h>
#define WM_CUT 0x300u
#define WM_COPY 0x301u
#define WM_PASTE 0x302u
#define WM_CLEAR 0x303u
#define WM_UNDO 0x304u
#define EN_ERRSPACE 0x500u
extern HANDLE W32API GlobalFree(HANDLE);
extern DWORD W32API GlobalSize(HANDLE);

#define RICH_UNDO 32u
struct rich_snapshot {
  struct wp_doc doc;
  LONG anchor, caret;
};
struct rich_edit {
  struct wp_doc doc;
  struct wp_cattr typing, normal;
  struct rich_snapshot undo[RICH_UNDO], redo[RICH_UNDO];
  UINT nundo, nredo, undo_limit;
  LONG anchor, caret;
  DWORD eventmask, options, background, limit, textmode;
  BOOL modified, wide, legacy, selecting, hide_selection, auto_url, focused;
  int scroll_y, scroll_x;
  LONG measured_start, measured_end;
  int measured_line, total_lines, total_height;
  LONG fitted_cp, target_width;
  int dpi_x, dpi_y;
  UINT edit_message;
  WPARAM edit_wp;
  LPARAM edit_lp;
  RECT format;
  BOOL custom_rect, printing;
  HFONT font;
  UINT refs;
};
static struct rich_edit *rich(HWND h) {
  struct u32_window *w = u32_window(h);
  return w ? w->rich : 0;
}
static UINT scalar(const char *s, size_t n, size_t *at) {
  UINT c = (uint8_t)s[(*at)++];
  unsigned k = c < 128 ? 0 : c < 224 ? 1 : c < 240 ? 2 : 3;
  if (k)
    c &= (1u << (6 - k)) - 1;
  while (k-- && *at < n)
    c = (c << 6) | ((uint8_t)s[(*at)++] & 63);
  return c;
}
static LONG count_to(const struct wp_doc *d, size_t end) {
  LONG n = 0;
  size_t at = 0;
  while (at < end && at < d->len) {
    UINT c = scalar(d->text, d->len, &at);
    n += c > 0xffff ? 2 : 1;
  }
  return n;
}
static size_t byte_at(const struct wp_doc *d, LONG cp) {
  size_t at = 0;
  LONG n = 0;
  if (cp < 0)
    return d->len;
  while (at < d->len && n < cp) {
    size_t old = at;
    UINT c = scalar(d->text, d->len, &at);
    n += c > 0xffff ? 2 : 1;
    if (n > cp)
      return old;
  }
  return at;
}
static unsigned rich_units(struct rich_edit *r, UINT ch) {
  return r->legacy ? (ch == '\n' ? 2u : 1u) : (ch > 0xffff ? 2u : 1u);
}
static LONG position_count_doc(struct rich_edit *r, const struct wp_doc *d,
                               size_t end) {
  if (!r->legacy)
    return count_to(d, end);
  LONG n = 0;
  size_t at = 0;
  while (at < end && at < d->len)
    n += (LONG)rich_units(r, scalar(d->text, d->len, &at));
  return n;
}
static LONG position_count(struct rich_edit *r, size_t end) {
  return position_count_doc(r, &r->doc, end);
}
static size_t position_byte(struct rich_edit *r, LONG cp) {
  if (!r->legacy)
    return byte_at(&r->doc, cp);
  size_t at = 0;
  LONG n = 0;
  if (cp < 0)
    return r->doc.len;
  while (at < r->doc.len && n < cp) {
    size_t old = at;
    n += (LONG)rich_units(r, scalar(r->doc.text, r->doc.len, &at));
    if (n > cp)
      return old;
  }
  return at;
}
static LONG length(struct rich_edit *r) {
  return position_count(r, r->doc.len);
}
static LONG low(struct rich_edit *r) {
  return r->anchor < r->caret ? r->anchor : r->caret;
}
static LONG high(struct rich_edit *r) {
  return r->anchor > r->caret ? r->anchor : r->caret;
}
static void stack_free(struct rich_snapshot *s, UINT *n) {
  while (*n)
    wp_free(&s[--*n].doc);
}
static void release(struct rich_edit *r) {
  if (--r->refs)
    return;
  wp_free(&r->doc);
  stack_free(r->undo, &r->nundo);
  stack_free(r->redo, &r->nredo);
  u32_free(r);
}
void u32_rich_cleanup(HWND h, BOOL abandoned) {
  struct u32_window *w = u32_window(h);
  struct rich_edit *r = w ? w->rich : 0;
  if (!r)
    return;
  w->rich = 0;
  /* An abandoned owner thread cannot unwind its native procedure frames. */
  if (abandoned)
    r->refs = 1;
  release(r);
}
static BOOL checkpoint(struct rich_edit *r) {
  if (!r->undo_limit)
    return 1;
  struct rich_snapshot s = {0};
  if (wp_copy(&s.doc, &r->doc))
    return 0;
  s.anchor = r->anchor;
  s.caret = r->caret;
  if (r->nundo == r->undo_limit) {
    wp_free(&r->undo[0].doc);
    for (UINT i = 1; i < r->nundo; i++)
      r->undo[i - 1] = r->undo[i];
    r->nundo--;
  }
  r->undo[r->nundo++] = s;
  stack_free(r->redo, &r->nredo);
  return 1;
}
static BOOL history(struct rich_edit *r, BOOL redo) {
  struct rich_snapshot *src = redo ? r->redo : r->undo,
                       *dst = redo ? r->undo : r->redo;
  UINT *ns = redo ? &r->nredo : &r->nundo, *nd = redo ? &r->nundo : &r->nredo;
  if (!*ns)
    return 0;
  if (*nd == RICH_UNDO) {
    wp_free(&dst[0].doc);
    for (UINT i = 1; i < *nd; i++)
      dst[i - 1] = dst[i];
    --*nd;
  }
  dst[(*nd)++] = (struct rich_snapshot){r->doc, r->anchor, r->caret};
  struct rich_snapshot s = src[--*ns];
  r->doc = s.doc;
  r->anchor = s.anchor;
  r->caret = s.caret;
  r->typing = wp_attr_at(&r->doc, position_byte(r, r->caret));
  return 1;
}
static void command(HWND h, UINT code) {
  struct u32_window *w = u32_window(h);
  if (w && w->parent)
    SendMessageA(w->parent, WM_COMMAND, (w->id & 65535u) | (code << 16),
                 (LPARAM)h);
}
static void selection(HWND h, struct rich_edit *r, LONG a, LONG c) {
  LONG len = length(r);
  if (a < 0) {
    a = r->caret;
    c = a;
  }
  if (c < 0 || c > len)
    c = len;
  if (a > len)
    a = len;
  BOOL changed = a != r->anchor || c != r->caret;
  r->anchor = a;
  r->caret = c;
  r->typing = wp_attr_at(&r->doc, position_byte(r, c));
  InvalidateRect(h, 0, 1);
  if (changed && (r->eventmask & ENM_SELCHANGE)) {
    struct u32_window *w = u32_window(h);
    if (w && w->parent) {
      SELCHANGE s = {
          {h, w->id, EN_SELCHANGE}, {low(r), high(r)}, a == c ? 0 : 1};
      SendMessageA(w->parent, WM_NOTIFY, w->id, (LPARAM)&s);
    }
  }
}
static void changed(HWND h, struct rich_edit *r) {
  if (r->auto_url && r->doc.len) {
    struct wp_cstyle style = {-1, 0, -1, 0, CFE_LINK};
    wp_style_chars(&r->doc, 0, r->doc.len, &style);
    for (size_t at = 0; at < r->doc.len;) {
      size_t start = at;
      while (at < r->doc.len && (uint8_t)r->doc.text[at] > 32 &&
             r->doc.text[at] != '<' && r->doc.text[at] != '>')
        at++;
      size_t n = at - start;
      if ((n >= 7 && !__builtin_memcmp(r->doc.text + start, "http://", 7)) ||
          (n >= 8 && !__builtin_memcmp(r->doc.text + start, "https://", 8)) ||
          (n >= 7 && !__builtin_memcmp(r->doc.text + start, "mailto:", 7)) ||
          (n >= 6 && !__builtin_memcmp(r->doc.text + start, "ftp://", 6)) ||
          (n >= 4 && !__builtin_memcmp(r->doc.text + start, "www.", 4))) {
        style.set = CFE_LINK;
        style.clear = 0;
        wp_style_chars(&r->doc, start, at, &style);
      }
      if (at == start || at < r->doc.len)
        at++;
    }
  }
  r->modified = 1;
  InvalidateRect(h, 0, 1);
  if (r->eventmask & ENM_CHANGE)
    command(h, EN_CHANGE);
}
static char *input(const void *data, size_t bytes, BOOL wide, size_t *n) {
  if (bytes > UINT32_MAX / 3 - 4)
    return 0;
  char *out = u32_alloc((DWORD)(bytes * 3 + 4));
  if (!out)
    return 0;
  size_t used = 0;
  for (size_t i = 0; i < bytes;) {
    UINT c;
    if (wide) {
      if (i + 1 >= bytes) {
        u32_free(out);
        return 0;
      }
      const uint8_t *p = data;
      c = p[i] | (UINT)p[i + 1] << 8;
      i += 2;
      if (c >= 0xd800 && c <= 0xdbff && i + 1 < bytes) {
        UINT lo = p[i] | (UINT)p[i + 1] << 8;
        if (lo >= 0xdc00 && lo <= 0xdfff) {
          c = 0x10000 + ((c - 0xd800) << 10) + lo - 0xdc00;
          i += 2;
        }
      }
      if (c >= 0xd800 && c <= 0xdfff)
        c = 0xfffd;
    } else
      c = u32_scalar(((const uint8_t *)data)[i++]);
    if (!c)
      break;
    if (c == '\r') {
      c = '\n';
      if (wide) {
        const uint8_t *p = data;
        if (i + 1 < bytes && p[i] == 10 && !p[i + 1])
          i += 2;
      } else if (i < bytes && ((const char *)data)[i] == 10)
        i++;
    }
    used += wp_utf8_put(out + used, c);
  }
  out[used] = 0;
  *n = used;
  return out;
}
static size_t string_bytes(const void *data, BOOL wide) {
  if (!data)
    return 0;
  return wide ? (size_t)u32_wlen(data) * 2 : w32_strlen(data);
}
/* Text range output counts UTF-16 code units for Unicode, bytes for ANSI.
 * Rich Edit 2.0 ranges count one CR; WM_GETTEXT and GT_USECRLF expand CRLF. */
static size_t output(const struct wp_doc *d, size_t start, size_t end,
                     void *dst, size_t cap, UINT cp, BOOL crlf,
                     BOOL terminate) {
  size_t n = 0, at = start;
  BOOL wide = cp == 1200, utf8 = cp == 65001;
  while (at < end) {
    UINT c = scalar(d->text, d->len, &at);
    if (c == '\n')
      c = '\r';
    UINT v[2] = {c, 10};
    unsigned reps = (crlf && c == '\r') ? 2 : 1;
    for (unsigned rep = 0; rep < reps; rep++) {
      c = v[rep];
      uint8_t b[4];
      size_t k;
      if (wide) {
        if (c > 0xffff) {
          UINT hi = 0xd800 + ((c - 0x10000) >> 10),
               lo = 0xdc00 + ((c - 0x10000) & 1023);
          b[0] = hi;
          b[1] = hi >> 8;
          b[2] = lo;
          b[3] = lo >> 8;
          k = 4;
        } else {
          b[0] = c;
          b[1] = c >> 8;
          k = 2;
        }
      } else if (utf8)
        k = wp_utf8_put((char *)b, c);
      else {
        b[0] = (uint8_t)u32_ansi(c);
        k = 1;
      }
      if (dst && (n > cap || k > cap - n ||
                  (terminate && (wide ? 2u : 1u) > cap - n - k)))
        goto done;
      if (dst)
        w32_copy((uint8_t *)dst + n, b, k);
      n += k;
    }
  }
done:
  if (dst && terminate && cap >= (wide ? 2u : 1u)) {
    ((uint8_t *)dst)[n] = 0;
    if (wide)
      ((uint8_t *)dst)[n + 1] = 0;
  }
  return wide ? n / 2 : n;
}
static BOOL replace_doc(HWND h, struct rich_edit *r, const struct wp_doc *in,
                        BOOL selected, BOOL undo, BOOL enforce_limit) {
  size_t a = selected ? position_byte(r, low(r)) : 0,
         b = selected ? position_byte(r, high(r)) : r->doc.len;
  LONG added = position_count_doc(r, in, in->len);
  if (selected) {
    BOOL protected = 0;
    for (size_t at = a; at < b; at = wp_next(&r->doc, at))
      if (wp_attr_of(&r->doc, at).flags & CFE_PROTECTED) {
        protected = 1;
        break;
      }
    if (a == b && (r->typing.flags & CFE_PROTECTED))
      protected = 1;
    if (protected) {
      struct u32_window *w = u32_window(h);
      if (!(r->eventmask & ENM_PROTECTED) || !w || !w->parent)
        return 0;
      ENPROTECTED p = {{h, w->id, EN_PROTECTED},
                       r->edit_message,
                       r->edit_wp,
                       r->edit_lp,
                       {low(r), high(r)}};
      if (SendMessageA(w->parent, WM_NOTIFY, w->id, (LPARAM)&p) || rich(h) != r)
        return 0;
    }
  }
  if (enforce_limit &&
      (uint64_t)length(r) - (selected ? (high(r) - low(r)) : length(r)) +
              added > r->limit) {
    command(h, EN_MAXTEXT);
    return 0;
  }
  struct wp_doc next = {0};
  int error;
  if (!selected || (!a && b == r->doc.len))
    error = wp_copy(&next, in);
  else {
    error = wp_copy(&next, &r->doc);
    if (!error)
      error = wp_delete(&next, a, b);
    if (!error)
      error = wp_insert_slice(&next, a, in);
    /* A final paragraph imported at the document end brings its paragraph
     * format; an insertion inside a paragraph keeps the surviving mark. */
    if (!error && b == r->doc.len && in->npara)
      next.paras[next.npara - 1].a = in->paras[in->npara - 1].a;
  }
  if (error || (undo && !checkpoint(r))) {
    wp_free(&next);
    command(h, EN_ERRSPACE);
    return 0;
  }
  wp_free(&r->doc);
  r->doc = next;
  if (!undo) {
    stack_free(r->undo, &r->nundo);
    stack_free(r->redo, &r->nredo);
  }
  LONG cp = position_count(r, a) + added;
  selection(h, r, selected ? cp : 0, selected ? cp : 0);
  changed(h, r);
  return 1;
}
/* Character attributes index the owning document's tables. Keep those tables
 * in plain input slices so both whole replacements and wp_insert_slice's
 * destination remapping resolve the same font and colour values. */
static int plain_doc(struct wp_doc *d, const struct rich_edit *r,
                     const char *text, size_t bytes, BOOL selected) {
  int error = wp_init(d);
  if (error)
    return error;
  w32_copy(d->fonts, r->doc.fonts, sizeof(d->fonts));
  d->nfonts = r->doc.nfonts;
  w32_copy(d->colors, r->doc.colors, sizeof(d->colors));
  d->ncolors = r->doc.ncolors;
  return wp_insert(d, 0, text, bytes, selected ? &r->typing : &r->normal);
}
static BOOL replace_text(HWND h, struct rich_edit *r, const void *text,
                         size_t bytes, BOOL wide, BOOL selected, BOOL undo) {
  size_t n = 0;
  char *s = input(text, bytes, wide, &n);
  if (!s)
    return 0;
  struct wp_doc d = {0};
  int err = plain_doc(&d, r, s, n, selected);
  u32_free(s);
  BOOL ok = !err && replace_doc(h, r, &d, selected, undo, 1);
  wp_free(&d);
  return ok;
}
static BOOL signature(const void *text, BOOL wide) {
  if (!text)
    return 0;
  const char *patterns[] = {"{\\rtf", "{\\urtf"};
  for (UINT p = 0; p < 2; p++) {
    UINT i = 0;
    while (patterns[p][i] &&
           (wide ? ((const WCHAR *)text)[i] : ((const uint8_t *)text)[i]) ==
               (UINT)(uint8_t)patterns[p][i])
      i++;
    if (!patterns[p][i])
      return 1;
  }
  return 0;
}
/* The ASCII RTF signature takes precedence even for a Unicode window or
 * codepage=1200. The USER A/W thunk may also have widened an ANSI RTF string.
 * EM_REPLACESEL deliberately continues to use plain replace_text. */
static LRESULT set_string(HWND h, struct rich_edit *r, const void *text,
                          BOOL wide, BOOL selected, BOOL undo) {
  BOOL raw_rtf = signature(text, 0),
       wide_rtf = !raw_rtf && wide && signature(text, 1);
  struct wp_doc d = {0};
  char *converted = 0;
  size_t n = 0;
  int error;
  if (raw_rtf || wide_rtf) {
    const char *bytes = text;
    if (wide_rtf) {
      n = u32_wlen(text);
      converted = u32_alloc((DWORD)n + 1);
      if (!converted)
        return 0;
      u32_to_ansi(converted, (UINT)n + 1, text, -1);
      bytes = converted;
    } else
      n = w32_strlen(bytes);
    error = wp_rtf_read(&d, bytes, n, 0);
  } else {
    converted = input(text, string_bytes(text, wide), wide, &n);
    if (!converted)
      return 0;
    error = plain_doc(&d, r, converted, n, selected);
  }
  /* Wine credits the source RTF bytes; ordinary text counts document units. */
  LRESULT count = raw_rtf || wide_rtf ? (LRESULT)n
                                    : position_count_doc(r, &d, d.len);
  BOOL ok = !error && replace_doc(h, r, &d, selected, undo, 0);
  wp_free(&d);
  u32_free(converted);
  return ok ? (selected ? count : 1) : 0;
}
static LRESULT stream(HWND h, struct rich_edit *r, BOOL out, WPARAM flags,
                      EDITSTREAM *s) {
  if (!s || !s->pfnCallback)
    return 0;
  s->dwError = 0;
  BOOL rtf = (flags & 15) == SF_RTF || (flags & 15) == SF_RTFNOOBJS,
       wide = !!(flags & SF_UNICODE);
  BOOL selected = !!(flags & SFF_SELECTION);
  if (out) {
    struct wp_doc d = {0};
    const struct wp_doc *source = &r->doc;
    if (selected) {
      if (wp_slice(&d, &r->doc, position_byte(r, low(r)),
                   position_byte(r, high(r)))) {
        s->dwError = 8;
        return 0;
      }
      source = &d;
    }
    char *data = 0;
    size_t size = 0;
    if (rtf) {
      if (wp_rtf_write(source, &data, &size))
        s->dwError = 8;
    } else {
      size = output(source, 0, source->len, 0, 0, wide ? 1200 : 1252, 1, 0) *
             (wide ? 2u : 1u);
      data = u32_alloc((DWORD)size + 2);
      if (data)
        output(source, 0, source->len, data, size + 2, wide ? 1200 : 1252, 1,
               0);
      else
        s->dwError = 8;
    }
    size_t sent = 0, credited = 0;
    while (!s->dwError && sent < size) {
      LONG n = 0, want = (LONG)(size - sent > 4096 ? 4096 : size - sent);
      UINT saved = u32_suspend();
      DWORD error =
          s->pfnCallback(s->dwCookie, (uint8_t *)data + sent, want, &n);
      u32_resume(saved);
      if (error) {
        s->dwError = error;
        break;
      }
      if (n < 0 || n > want) {
        s->dwError = 13;
        break;
      }
      if (!n)
        break;
      /* Windows does not resend a short output acknowledgement. Only a
       * fully acknowledged chunk contributes to the return byte count. */
      if (n == want)
        credited += (size_t)n;
      sent += (size_t)want;
    }
    wp_free(&d);
    u32_free(data);
    return (LRESULT)credited;
  }
  char *data = 0;
  size_t size = 0, cap = 0;
  for (;;) {
    uint8_t buf[4096];
    LONG n = 0;
    UINT saved = u32_suspend();
    DWORD error = s->pfnCallback(s->dwCookie, buf, sizeof(buf), &n);
    u32_resume(saved);
    if (error) {
      s->dwError = error;
      break;
    }
    if (n < 0 || n > (LONG)sizeof(buf)) {
      s->dwError = 13;
      break;
    }
    if (!n)
      break;
    if (size + (size_t)n + 2 > cap) {
      size_t next = cap ? cap * 2 : 8192;
      while (next < size + (size_t)n + 2)
        next *= 2;
      if (next > WP_LIMIT) {
        s->dwError = 8;
        break;
      }
      char *p = u32_alloc((DWORD)next);
      if (!p) {
        s->dwError = 8;
        break;
      }
      if (data)
        w32_copy(p, data, size);
      u32_free(data);
      data = p;
      cap = next;
    }
    w32_copy(data + size, buf, (size_t)n);
    size += (size_t)n;
  }
  LRESULT result = 0;
  if (!s->dwError && rich(h) == r) {
    struct wp_doc d = {0};
    int err = 0;
    if (rtf)
      err = wp_rtf_read(&d, data ? data : "", size, 0);
    else {
      size_t n;
      char *text = input(data, size, wide, &n);
      if (!text)
        err = -12;
      else {
        err = plain_doc(&d, r, text, n, selected);
        u32_free(text);
      }
    }
    if (err)
      s->dwError = err == -12 ? 8 : 13;
    else {
      result = position_count_doc(r, &d, d.len);
      if (!replace_doc(h, r, &d, selected, selected, rtf)) {
        result = 0;
        s->dwError = 8;
      }
    }
    wp_free(&d);
  }
  u32_free(data);
  return result;
}
static DWORD rgb(DWORD bgr) {
  return (bgr & 0xff00) | ((bgr & 255) << 16) | (bgr >> 16 & 255);
}
static LRESULT char_format(HWND h, struct rich_edit *r, BOOL set, WPARAM flags,
                           void *ptr) {
  CHARFORMATA *f = ptr;
  UINT minimum = r->wide ? sizeof(CHARFORMATW) : sizeof(CHARFORMATA);
  if (!f || f->cbSize < minimum)
    return 0;
  size_t a = position_byte(r, low(r)), b = position_byte(r, high(r));
  if (flags & SCF_ALL) {
    a = 0;
    b = r->doc.len;
  }
  if (set) {
    struct wp_cstyle s = {-1, 0, -1, 0, 0};
    s.set = f->dwMask & f->dwEffects & 63;
    s.clear = f->dwMask & ~f->dwEffects & 63;
    if (f->dwMask & CFM_SIZE) {
      if (f->yHeight < 20 || f->yHeight > 4000)
        return 0;
      s.size = f->yHeight / 10;
    }
    if (f->dwMask & CFM_FACE) {
      char name[33];
      if (r->wide)
        u32_to_ansi(name, sizeof(name), ((CHARFORMATW *)f)->szFaceName, 32);
      else {
        w32_copy(name, f->szFaceName, 32);
        name[32] = 0;
      }
      s.font = wp_font_add(&r->doc, name, wp_family_for_name(name));
      if (s.font < 0)
        return 0;
    }
    if (f->dwMask & CFM_COLOR)
      s.color = (f->dwEffects & CFE_AUTOCOLOR)
                    ? 0
                    : wp_color_add(&r->doc, rgb(f->crTextColor));
    if (a != b && flags) {
      if (!checkpoint(r) || wp_style_chars(&r->doc, a, b, &s))
        return 0;
      changed(h, r);
    } else {
      struct wp_cattr *v = flags ? &r->typing : &r->normal;
      if (s.font >= 0)
        v->font = (uint8_t)s.font;
      if (s.size)
        v->size = (uint16_t)s.size;
      if (s.color >= 0)
        v->color = (uint8_t)s.color;
      v->flags = (uint8_t)((v->flags | s.set) & ~s.clear);
      if (!flags)
        r->typing = r->normal;
    }
    InvalidateRect(h, 0, 1);
    return 1;
  }
  struct wp_cattr v =
      flags ? (a == b ? r->typing : wp_attr_of(&r->doc, a)) : r->normal;
  DWORD mask = CFM_SIZE | CFM_FACE | CFM_COLOR | CFM_CHARSET | 63;
  for (size_t p = a; flags && p < b; p = wp_next(&r->doc, p)) {
    struct wp_cattr q = wp_attr_of(&r->doc, p);
    if (q.size != v.size)
      mask &= ~CFM_SIZE;
    if (q.font != v.font)
      mask &= ~CFM_FACE;
    if (q.color != v.color)
      mask &= ~CFM_COLOR;
    mask &= ~(DWORD)(q.flags ^ v.flags);
  }
  UINT size = f->cbSize;
  w32_fill(f, 0, minimum);
  f->cbSize = size;
  f->dwMask = mask;
  f->dwEffects = v.flags;
  if (!v.color)
    f->dwEffects |= CFE_AUTOCOLOR;
  f->yHeight = v.size * 10;
  f->crTextColor = rgb(r->doc.colors[v.color]);
  f->bCharSet = 1;
  if (r->wide) {
    CHARFORMATW *w = (void *)f;
    u32_to_wide(w->szFaceName, 32, r->doc.fonts[v.font].name, -1);
  } else
    u32_strcpy(f->szFaceName, 32, r->doc.fonts[v.font].name);
  return mask;
}
static LRESULT para_format(HWND h, struct rich_edit *r, BOOL set,
                           PARAFORMAT *f) {
  if (!f || f->cbSize < sizeof(*f))
    return 0;
  size_t a = position_byte(r, low(r)), b = position_byte(r, high(r));
  if (set) {
    struct wp_pstyle s = {0};
    if (f->dwMask & PFM_ALIGNMENT) {
      if (f->wAlignment < 1 || f->wAlignment > 4)
        return 0;
      s.mask |= WP_P_ALIGN;
      s.v.align = f->wAlignment == 2   ? WP_RIGHT
                  : f->wAlignment == 3 ? WP_CENTER
                  : f->wAlignment == 4 ? WP_JUSTIFY
                                       : WP_LEFT;
    }
    if (f->dwMask & PFM_STARTINDENT) {
      s.mask |= WP_P_LEFT;
      s.v.left = f->dxStartIndent;
    }
    if (f->dwMask & PFM_RIGHTINDENT) {
      s.mask |= WP_P_RIGHT;
      s.v.right = f->dxRightIndent;
    }
    if (f->dwMask & PFM_OFFSET) {
      s.mask |= WP_P_FIRST;
      s.v.first = f->dxOffset;
    }
    if (f->dwMask & PFM_NUMBERING) {
      s.mask |= WP_P_BULLET;
      s.v.bullet = f->wNumbering != 0;
    }
    if (f->dwMask & PFM_TABSTOPS) {
      if (f->cTabCount < 0 || f->cTabCount > WP_TABS)
        return 0;
      s.mask |= WP_P_TABS;
      s.v.ntabs = (uint8_t)f->cTabCount;
      for (unsigned i = 0; i < s.v.ntabs; i++)
        s.v.tabs[i] = f->rgxTabs[i];
    }
    if (!checkpoint(r) || wp_style_paras(&r->doc, a, b, &s))
      return 0;
    changed(h, r);
    return 1;
  }
  struct wp_pattr v = wp_pattr_at(&r->doc, a);
  DWORD mask = 0x3f;
  for (unsigned i = wp_para_at(&r->doc, a, 0, 0); i < r->doc.npara; i++) {
    struct wp_pattr q = r->doc.paras[i].a;
    if (q.align != v.align)
      mask &= ~PFM_ALIGNMENT;
    if (q.bullet != v.bullet)
      mask &= ~PFM_NUMBERING;
    if (q.left != v.left)
      mask &= ~PFM_STARTINDENT;
    if (q.right != v.right)
      mask &= ~PFM_RIGHTINDENT;
    if (q.first != v.first)
      mask &= ~PFM_OFFSET;
    if (q.ntabs != v.ntabs)
      mask &= ~PFM_TABSTOPS;
    for (unsigned t = 0; t < q.ntabs && t < v.ntabs; t++)
      if (q.tabs[t] != v.tabs[t])
        mask &= ~PFM_TABSTOPS;
    size_t start = 0;
    for (unsigned j = 0; j <= i; j++)
      start += r->doc.paras[j].len;
    if (start >= b)
      break;
  }
  UINT size = f->cbSize;
  w32_fill(f, 0, sizeof(*f));
  f->cbSize = size;
  f->dwMask = mask;
  f->wNumbering = v.bullet ? PFN_BULLET : 0;
  f->dxStartIndent = v.left;
  f->dxRightIndent = v.right;
  f->dxOffset = v.first;
  f->wAlignment = v.align == WP_RIGHT     ? 2
                  : v.align == WP_CENTER  ? 3
                  : v.align == WP_JUSTIFY ? 4
                                          : 1;
  f->cTabCount = v.ntabs;
  for (unsigned i = 0; i < v.ntabs; i++)
    f->rgxTabs[i] = v.tabs[i];
  return mask;
}

/* The layout walker serves painting, caret positioning and hit testing.
 * Character positions always remain UTF-16, independently of font fallback. */
static RECT format_rect(HWND h, struct rich_edit *r) {
  RECT f = r->format;
  if (!r->custom_rect) {
    GetClientRect(h, &f);
    InflateRect(&f, -3, -2);
  }
  return f;
}
#include "rich_layout.inc"
static LRESULT format_range(HWND h, struct rich_edit *r, BOOL render,
                            FORMATRANGE *range) {
  if (!range)
    return 0;
  if (!range->hdc || range->chrg.cpMin < 0 ||
      range->rc.right <= range->rc.left || range->rc.bottom <= range->rc.top)
    return 0;
  struct rich_edit *work = u32_alloc(sizeof(*work));
  if (!work)
    return 0;
  w32_fill(work, 0, sizeof(*work));
  size_t a = position_byte(r, range->chrg.cpMin),
         b = position_byte(r, range->chrg.cpMax);
  if (a > b || wp_slice(&work->doc, &r->doc, a, b)) {
    u32_free(work);
    return 0;
  }
  const struct u32_graphics *g = u32_graphics();
  HDC target = range->hdcTarget ? range->hdcTarget : range->hdc;
  work->dpi_x = g && g->device_caps ? g->device_caps(U32_PTR(target), 88) : 96;
  work->dpi_y = g && g->device_caps ? g->device_caps(U32_PTR(target), 90) : 96;
  if (work->dpi_x <= 0)
    work->dpi_x = 96;
  if (work->dpi_y <= 0)
    work->dpi_y = 96;
  work->custom_rect = 1;
  work->printing = 1;
  work->format = (RECT){u32_muldiv(range->rc.left, work->dpi_x, 1440),
                        u32_muldiv(range->rc.top, work->dpi_y, 1440),
                        u32_muldiv(range->rc.right, work->dpi_x, 1440),
                        u32_muldiv(range->rc.bottom, work->dpi_y, 1440)};
  work->legacy = r->legacy;
  work->font = r->font;
  work->hide_selection = 1;
  work->normal = r->normal;
  LRESULT result = range->chrg.cpMin;
  int saved = 0;
  if (render) {
    if (!g || !g->save_dc || !g->restore_dc || !g->intersect_clip_rect ||
        !(saved = g->save_dc(U32_PTR(range->hdc))))
      goto done;
    if (!g->intersect_clip_rect(U32_PTR(range->hdc), work->format.left,
                                work->format.top, work->format.right,
                                work->format.bottom))
      goto done;
  }
  walk(h, work, range->hdc, render ? -2 : -1, 0, 0, 0);
  result += work->fitted_cp;
done:
  if (saved)
    g->restore_dc(U32_PTR(range->hdc), saved);
  wp_free(&work->doc);
  u32_free(work);
  return result;
}
static void caret(HWND h, struct rich_edit *r) {
  if (GetFocus() != h)
    return;
  HDC dc = GetDC(h);
  POINT p = walk(h, r, dc, r->caret, 0, 0, 0);
  ReleaseDC(h, dc);
  SetCaretPos(p.x, p.y);
}
static LRESULT find_text(struct rich_edit *r, UINT msg, WPARAM flags,
                         void *ptr) {
  BOOL wide = msg == EM_FINDTEXTW || msg == EM_FINDTEXTEXW,
       extended = msg == EM_FINDTEXTEX || msg == EM_FINDTEXTEXW;
  FINDTEXTEXA *f = ptr;
  if (!f || !f->lpstrText)
    return -1;
  size_t n;
  char *needle =
      input(f->lpstrText, string_bytes(f->lpstrText, wide), wide, &n);
  if (!needle)
    return -1;
  LONG result = -1;
  size_t start = position_byte(r, f->chrg.cpMin),
         end = position_byte(r, f->chrg.cpMax);
  if (!n) {
    u32_free(needle);
    return -1;
  }
  size_t lo = (flags & FR_DOWN) ? start : 0,
         hi = (flags & FR_DOWN) ? end : start;
  if (!(flags & FR_DOWN) && f->chrg.cpMax >= 0)
    lo = end;
  for (size_t at = lo; at <= hi && n <= hi - at; at = wp_next(&r->doc, at)) {
    BOOL equal = 1;
    for (size_t i = 0; i < n; i++) {
      uint8_t a = (uint8_t)r->doc.text[at + i], b = (uint8_t)needle[i];
      if (!(flags & FR_MATCHCASE)) {
        if (a >= 'A' && a <= 'Z')
          a += 32;
        if (b >= 'A' && b <= 'Z')
          b += 32;
      }
      if (a != b) {
        equal = 0;
        break;
      }
    }
    if (equal && (flags & FR_WHOLEWORD)) {
      uint8_t a = at ? (uint8_t)r->doc.text[at - 1] : 0,
              b = at + n < r->doc.len ? (uint8_t)r->doc.text[at + n] : 0;
      if ((a >= '0' && a <= '9') || (a >= 'A' && a <= 'Z') ||
          (a >= 'a' && a <= 'z') || a == '_' || (b >= '0' && b <= '9') ||
          (b >= 'A' && b <= 'Z') || (b >= 'a' && b <= 'z') || b == '_')
        equal = 0;
    }
    if (equal) {
      result = position_count(r, at);
      if (extended)
        f->chrgText = (CHARRANGE){result, position_count(r, at + n)};
      if (flags & FR_DOWN)
        break;
    }
    if (at == hi)
      break;
  }
  if (result < 0 && extended)
    f->chrgText = (CHARRANGE){-1, -1};
  u32_free(needle);
  return result;
}
static BOOL clipboard_copy(HWND h, struct rich_edit *r, BOOL cut) {
  if (low(r) == high(r) || !OpenClipboard(h))
    return 0;
  BOOL ok = EmptyClipboard();
  size_t a = position_byte(r, low(r)), b = position_byte(r, high(r));
  size_t n = output(&r->doc, a, b, 0, 0, 1200, 1, 0);
  HANDLE mem = GlobalAlloc(2, (DWORD)(n + 1) * 2);
  if (mem) {
    void *p = GlobalLock(mem);
    output(&r->doc, a, b, p, (n + 1) * 2, 1200, 1, 1);
    GlobalUnlock(mem);
    if (!SetClipboardData(CF_UNICODETEXT, mem)) {
      GlobalFree(mem);
      ok = 0;
    }
  } else
    ok = 0;
  struct wp_doc slice = {0};
  char *rtf = 0;
  size_t size = 0;
  if (!wp_slice(&slice, &r->doc, a, b) && !wp_rtf_write(&slice, &rtf, &size)) {
    mem = GlobalAlloc(2, (DWORD)size + 1);
    if (mem) {
      void *p = GlobalLock(mem);
      w32_copy(p, rtf, size);
      ((char *)p)[size] = 0;
      GlobalUnlock(mem);
      if (!SetClipboardData(RegisterClipboardFormatA("Rich Text Format"), mem))
        GlobalFree(mem);
    }
  }
  wp_free(&slice);
  u32_free(rtf);
  CloseClipboard();
  if (ok && cut)
    replace_text(h, r, "", 0, 0, 1, 1);
  return ok;
}
static LRESULT rich_message(HWND h, UINT msg, WPARAM wp, LPARAM lp, BOOL wide,
                            BOOL legacy) {
  U32_GUARD;
  struct u32_window *w = u32_window(h);
  if (!w)
    return 0;
  if (msg == WM_NCCREATE) {
    if (!(wide ? DefWindowProcW(h, msg, wp, lp) : DefWindowProcA(h, msg, wp, lp)) ||
        !(w = u32_window(h)))
      return 0;
    struct rich_edit *r = u32_alloc(sizeof(*r));
    if (!r)
      return 0;
    w32_fill(r, 0, sizeof(*r));
    r->refs = 1;
    r->wide = wide;
    r->legacy = legacy;
    r->undo_limit = legacy ? 1 : RICH_UNDO;
    r->limit = 32767;
    r->background = GetSysColor(COLOR_WINDOW);
    r->textmode = TM_RICHTEXT | (legacy ? TM_SINGLELEVELUNDO | TM_SINGLECODEPAGE
                                        : TM_MULTILEVELUNDO | TM_MULTICODEPAGE);
    r->options = (w->style & ES_READONLY ? ECO_READONLY : 0) |
                 (w->style & ES_AUTOHSCROLL ? ECO_AUTOHSCROLL : 0);
    r->normal = r->typing = wp_default_cattr();
    r->hide_selection = !(w->style & ES_NOHIDESEL);
    if (wp_init(&r->doc)) {
      release(r);
      return 0;
    }
    w->rich = r;
    return 1;
  }
  struct rich_edit *r = w->rich;
  if (!r)
    return DefWindowProcA(h, msg, wp, lp);
  if (msg == WM_NCDESTROY) {
    w->rich = 0;
    release(r);
    return 0;
  }
  /* Callbacks and parent notifications may synchronously destroy the window. */
  r->refs++;
  LRESULT result = 0;
  UINT saved_message = r->edit_message;
  WPARAM saved_wp = r->edit_wp;
  LPARAM saved_lp = r->edit_lp;
  r->edit_message = msg;
  r->edit_wp = wp;
  r->edit_lp = lp;
  DWORD filter = (msg == WM_KEYDOWN || msg == WM_KEYUP || msg == WM_CHAR)
                     ? ENM_KEYEVENTS
                 : msg == 0x20a                          ? ENM_SCROLLEVENTS
                 : (msg >= WM_MOUSEMOVE && msg <= 0x209) ? ENM_MOUSEEVENTS
                                                         : 0;
  if ((r->eventmask & filter) && w->parent) {
    MSGFILTER m = {{h, w->id, EN_MSGFILTER}, msg, wp, lp};
    if (SendMessageA(w->parent, WM_NOTIFY, w->id, (LPARAM)&m) || rich(h) != r)
      goto done;
    msg = m.msg;
    wp = m.wParam;
    lp = m.lParam;
  }
  if ((r->eventmask & ENM_LINK) &&
      (msg == WM_LBUTTONDOWN || msg == WM_LBUTTONUP || msg == WM_MOUSEMOVE ||
       msg == WM_LBUTTONDBLCLK)) {
    POINT p = {(int16_t)lp, (int16_t)(lp >> 16)};
    LONG cp;
    HDC dc = GetDC(h);
    walk(h, r, dc, -1, &p, &cp, 0);
    ReleaseDC(h, dc);
    size_t at = position_byte(r, cp);
    if (at < r->doc.len && (wp_attr_of(&r->doc, at).flags & CFE_LINK)) {
      size_t a = at, b = wp_next(&r->doc, at);
      while (a && (wp_attr_of(&r->doc, wp_prev(&r->doc, a)).flags & CFE_LINK))
        a = wp_prev(&r->doc, a);
      while (b < r->doc.len && (wp_attr_of(&r->doc, b).flags & CFE_LINK))
        b = wp_next(&r->doc, b);
      ENLINK link = {{h, w->id, EN_LINK},
                     msg,
                     wp,
                     lp,
                     {position_count(r, a), position_count(r, b)}};
      if (w->parent &&
          (SendMessageA(w->parent, WM_NOTIFY, w->id, (LPARAM)&link) ||
           rich(h) != r))
        goto done;
    }
  }
  switch (msg) {
  case WM_CREATE:
    if (w->title[0])
      set_string(h, r, w->title, 0, 0, 0);
    r->modified = 0;
    break;
  case WM_SETTEXT:
    result = set_string(h, r, (void *)lp, wide, 0, 0);
    r->modified = 0;
    break;
  case WM_GETTEXT:
    result = output(&r->doc, 0, r->doc.len, (void *)lp,
                    (size_t)wp * (wide ? 2u : 1u), wide ? 1200 : 1252, 1, 1);
    break;
  case WM_GETTEXTLENGTH:
    result = output(&r->doc, 0, r->doc.len, 0, 0, wide ? 1200 : 1252, 1, 0);
    break;
  case EM_GETTEXTEX: {
    GETTEXTEX *g = (void *)wp;
    if (!g || !lp)
      break;
    if (g->codepage != 1200 && g->codepage != 1252 && g->codepage != 0 &&
        g->codepage != 65001) {
      result = u32_fail(87);
      break;
    }
    size_t a = g->flags & GT_SELECTION ? position_byte(r, low(r)) : 0,
           b = g->flags & GT_SELECTION ? position_byte(r, high(r)) : r->doc.len;
    if (g->lpUsedDefChar)
      *g->lpUsedDefChar = 0;
    result = output(&r->doc, a, b, (void *)lp, g->cb, g->codepage,
                    !!(g->flags & GT_USECRLF), 1);
    break;
  }
  case EM_GETTEXTLENGTHEX: {
    GETTEXTLENGTHEX *g = (void *)wp;
    if (!g)
      break;
    if ((g->flags & GTL_NUMCHARS) && (g->flags & GTL_NUMBYTES)) {
      result = -2147024809;
      break;
    }
    result = output(&r->doc, 0, r->doc.len, 0, 0,
                    (g->flags & GTL_NUMCHARS) ? 1200 : g->codepage,
                    !!(g->flags & GTL_USECRLF), 0);
    if ((g->flags & GTL_NUMBYTES) && g->codepage == 1200)
      result *= 2;
    break;
  }
  case EM_SETTEXTEX: {
    SETTEXTEX *s = (void *)wp;
    if (!s)
      break;
    BOOL modified = r->modified;
    result = set_string(h, r, (void *)lp, s->codepage == 1200,
                        !!(s->flags & ST_SELECTION), !!(s->flags & ST_KEEPUNDO));
    if (!(s->flags & ST_KEEPUNDO))
      r->modified = modified;
    break;
  }
  case EM_GETSEL:
    if (wp)
      *(DWORD *)wp = (DWORD)low(r);
    if (lp)
      *(DWORD *)lp = (DWORD)high(r);
    result = high(r) > 65535 ? -1 : low(r) | (high(r) << 16);
    break;
  case EM_SETSEL:
    selection(h, r, (LONG)wp, (LONG)lp);
    caret(h, r);
    break;
  case EM_EXGETSEL:
    if (lp)
      *(CHARRANGE *)lp = (CHARRANGE){low(r), high(r)};
    break;
  case EM_EXSETSEL:
    if (lp) {
      CHARRANGE s = *(CHARRANGE *)lp;
      selection(h, r, s.cpMin, s.cpMax);
      result = r->caret;
      caret(h, r);
    }
    break;
  case EM_REPLACESEL:
    result = replace_text(h, r, (void *)lp, string_bytes((void *)lp, wide),
                          wide, 1, !!wp);
    caret(h, r);
    break;
  case EM_GETSELTEXT:
    result =
        output(&r->doc, position_byte(r, low(r)), position_byte(r, high(r)),
               (void *)lp, UINT32_MAX, wide ? 1200 : 1252, r->legacy, 1);
    break;
  case EM_GETTEXTRANGE:
    if (lp) {
      TEXTRANGEA *t = (void *)lp;
      result = output(&r->doc, position_byte(r, t->chrg.cpMin),
                      position_byte(r, t->chrg.cpMax), t->lpstrText, UINT32_MAX,
                      wide ? 1200 : 1252, r->legacy, 1);
    }
    break;
  case EM_STREAMIN:
  case EM_STREAMOUT:
    result = stream(h, r, msg == EM_STREAMOUT, wp, (void *)lp);
    break;
  case EM_FORMATRANGE:
    result = format_range(h, r, !!wp, (void *)lp);
    break;
  case EM_SETTARGETDEVICE:
    r->target_width = wp && lp > 0 ? (LONG)lp : 0;
    if (!wp && lp)
      r->options |= ECO_AUTOHSCROLL;
    else
      r->options &= ~ECO_AUTOHSCROLL;
    InvalidateRect(h, 0, 1);
    result = 1;
    break;
  case EM_REQUESTRESIZE: {
    HDC dc = GetDC(h);
    walk(h, r, dc, -1, 0, 0, 0);
    ReleaseDC(h, dc);
    if ((r->eventmask & ENM_REQUESTRESIZE) && w->parent) {
      RECT area = format_rect(h, r);
      area.bottom = area.top + r->total_height;
      REQRESIZE resize = {{h, w->id, EN_REQUESTRESIZE}, area};
      SendMessageA(w->parent, WM_NOTIFY, w->id, (LPARAM)&resize);
    }
    break;
  }
  case EM_GETCHARFORMAT:
  case EM_SETCHARFORMAT:
    result = char_format(h, r, msg == EM_SETCHARFORMAT, wp, (void *)lp);
    break;
  case EM_GETPARAFORMAT:
  case EM_SETPARAFORMAT:
    result = para_format(h, r, msg == EM_SETPARAFORMAT, (void *)lp);
    break;
  case EM_GETEVENTMASK:
    result = r->eventmask;
    break;
  case EM_SETEVENTMASK:
    result = r->eventmask;
    r->eventmask = (DWORD)lp;
    break;
  case EM_GETMODIFY:
    result = r->modified;
    break;
  case EM_SETMODIFY:
    r->modified = !!wp;
    break;
  case EM_EXLIMITTEXT:
    if (lp >= 0)
      r->limit = lp ? (DWORD)lp : 65536;
    break;
  case EM_LIMITTEXT:
    r->limit = wp ? (DWORD)wp : 65536;
    break;
  case EM_GETLIMITTEXT:
  case WM_USER + 37:
    result = r->limit;
    break;
  case EM_CANUNDO:
    result = r->nundo != 0;
    break;
  case EM_CANREDO:
    result = r->nredo != 0;
    break;
  case WM_UNDO:
  case EM_UNDO:
  case EM_REDO:
    result = history(r, msg == EM_REDO || (r->legacy && !r->nundo));
    if (result) {
      changed(h, r);
      caret(h, r);
    }
    break;
  case EM_EMPTYUNDOBUFFER:
    stack_free(r->undo, &r->nundo);
    stack_free(r->redo, &r->nredo);
    break;
  case EM_SETUNDOLIMIT:
    r->undo_limit = wp > RICH_UNDO ? RICH_UNDO : (UINT)wp;
    while (r->nundo > r->undo_limit)
      wp_free(&r->undo[--r->nundo].doc);
    result = r->undo_limit;
    break;
  case EM_GETUNDONAME:
    result = r->nundo ? 1 : 0;
    break;
  case EM_GETREDONAME:
    result = r->nredo ? 1 : 0;
    break;
  case EM_STOPGROUPTYPING:
    break;
  case EM_SETREADONLY:
    if (wp)
      r->options |= ECO_READONLY;
    else
      r->options &= ~ECO_READONLY;
    w->style = wp ? w->style | ES_READONLY : w->style & ~ES_READONLY;
    u32_geometry_touch(); /* fx-xprocwin */
    result = 1;
    break;
  case EM_SETOPTIONS:
    if (wp == ECOOP_SET)
      r->options = (DWORD)lp;
    else if (wp == ECOOP_OR)
      r->options |= (DWORD)lp;
    else if (wp == ECOOP_AND)
      r->options &= (DWORD)lp;
    else if (wp == ECOOP_XOR)
      r->options ^= (DWORD)lp;
    r->hide_selection = !(r->options & ECO_NOHIDESEL);
    result = r->options;
    break;
  case EM_GETOPTIONS:
    result = r->options;
    break;
  case EM_SETTEXTMODE:
    if (r->doc.len)
      result = 0x80070057u;
    else {
      r->textmode = (DWORD)wp;
      result = 0;
    }
    break;
  case EM_GETTEXTMODE:
    result = r->textmode;
    break;
  case EM_AUTOURLDETECT:
    if (wp > 1)
      result = 0x80070057u;
    else
      r->auto_url = !!wp;
    break;
  case EM_GETAUTOURLDETECT:
    result = r->auto_url;
    break;
  case EM_SETBKGNDCOLOR:
    result = r->background;
    r->background = wp ? GetSysColor(COLOR_WINDOW) : (DWORD)lp;
    InvalidateRect(h, 0, 1);
    break;
  case EM_HIDESELECTION:
    r->hide_selection = !!wp;
    InvalidateRect(h, 0, 1);
    break;
  case EM_SELECTIONTYPE:
    result = low(r) == high(r) ? 0 : 1;
    break;
  case EM_FINDTEXT:
  case EM_FINDTEXTEX:
  case EM_FINDTEXTW:
  case EM_FINDTEXTEXW:
    result = find_text(r, msg, wp, (void *)lp);
    break;
  case EM_GETRECT:
    if (lp)
      *(RECT *)lp = format_rect(h, r);
    break;
  case EM_SETRECT:
  case EM_SETRECTNP:
    r->custom_rect = lp != 0;
    if (lp)
      r->format = *(RECT *)lp;
    if (msg == EM_SETRECT)
      InvalidateRect(h, 0, 1);
    break;
  case EM_GETFIRSTVISIBLELINE: {
    HDC dc = GetDC(h);
    RECT f = format_rect(h, r);
    POINT p = {f.left, f.top};
    LONG cp;
    walk(h, r, dc, -1, &p, &cp, 0);
    walk(h, r, dc, cp, 0, 0, 0);
    ReleaseDC(h, dc);
    result = r->measured_line;
    break;
  }
  case EM_GETLINECOUNT: {
    int lines;
    HDC dc = GetDC(h);
    walk(h, r, dc, -1, 0, 0, &lines);
    ReleaseDC(h, dc);
    result = lines;
    break;
  }
  case EM_LINEFROMCHAR:
  case EM_EXLINEFROMCHAR: {
    LONG p = msg == EM_EXLINEFROMCHAR ? (LONG)lp : (LONG)wp;
    if (p < 0)
      p = r->caret;
    HDC dc = GetDC(h);
    walk(h, r, dc, p, 0, 0, 0);
    ReleaseDC(h, dc);
    result = r->measured_line;
    break;
  }
  case EM_LINEINDEX:
  case EM_LINELENGTH:
  case EM_GETLINE: {
    HDC dc = GetDC(h);
    int row = (int)wp;
    if (msg == EM_LINELENGTH || row < 0) {
      walk(h, r, dc,
           msg == EM_LINELENGTH && (LONG)wp >= 0 ? (LONG)wp : r->caret, 0, 0,
           0);
      row = r->measured_line;
    }
    rich_layout(h, r, dc, -1, 0, 0, 0, row);
    ReleaseDC(h, dc);
    if (row < 0 || row >= r->total_lines) {
      result = msg == EM_LINEINDEX ? -1 : 0;
      break;
    }
    if (msg == EM_LINEINDEX)
      result = r->measured_start;
    else if (msg == EM_LINELENGTH)
      result = r->measured_end - r->measured_start;
    else if (lp) {
      size_t cap = *(uint16_t *)lp;
      result = output(&r->doc, position_byte(r, r->measured_start),
                      position_byte(r, r->measured_end), (void *)lp,
                      cap * (wide ? 2u : 1u), wide ? 1200 : 1252, 0, 0);
    }
    break;
  }
  case EM_LINESCROLL: {
    HDC dc = GetDC(h);
    RECT f = format_rect(h, r);
    POINT p = {f.left, f.top};
    LONG cp;
    walk(h, r, dc, -1, &p, &cp, 0);
    walk(h, r, dc, cp, 0, 0, 0);
    int row = r->measured_line + (int)lp;
    if (row < 0)
      row = 0;
    if (row >= r->total_lines)
      row = r->total_lines - 1;
    p = rich_layout(h, r, dc, -1, 0, 0, 0, row);
    ReleaseDC(h, dc);
    r->scroll_y += p.y - f.top;
    r->scroll_x += (int)wp * 8;
    if (r->scroll_y < 0)
      r->scroll_y = 0;
    if (r->scroll_x < 0)
      r->scroll_x = 0;
    InvalidateRect(h, 0, 1);
    result = 1;
    break;
  }
  case EM_SCROLL:
  case WM_VSCROLL: {
    RECT area = format_rect(h, r);
    int before = r->scroll_y, code = (int)wp & 65535;
    if (code == SB_LINEUP || code == SB_LINEDOWN)
      SendMessageA(h, EM_LINESCROLL, 0, code == SB_LINEUP ? -1 : 1);
    else if (code == SB_PAGEUP || code == SB_PAGEDOWN)
      r->scroll_y +=
          code == SB_PAGEUP ? area.top - area.bottom : area.bottom - area.top;
    else if (code == SB_TOP)
      r->scroll_y = 0;
    else if (code == SB_BOTTOM) {
      HDC dc = GetDC(h);
      walk(h, r, dc, -1, 0, 0, 0);
      ReleaseDC(h, dc);
      r->scroll_y = r->total_height - (area.bottom - area.top);
    } else if (code == SB_THUMBTRACK || code == SB_THUMBPOSITION)
      r->scroll_y = (int)(wp >> 16);
    if (r->scroll_y < 0)
      r->scroll_y = 0;
    InvalidateRect(h, 0, 1);
    result = 0x10000 | ((r->scroll_y - before) / 16 & 65535);
    if (before != r->scroll_y && (r->eventmask & ENM_SCROLL))
      command(h, 0x602);
    break;
  }
  case WM_HSCROLL:
    if (((UINT)wp & 65535) == SB_THUMBTRACK ||
        ((UINT)wp & 65535) == SB_THUMBPOSITION)
      r->scroll_x = (int)(wp >> 16);
    else
      r->scroll_x += ((UINT)wp & 65535) == SB_LINEUP ? -8 : 8;
    if (r->scroll_x < 0)
      r->scroll_x = 0;
    InvalidateRect(h, 0, 1);
    break;
  case 0x20a:
    SendMessageA(h, EM_LINESCROLL, 0, -(int16_t)(wp >> 16) / 120 * 3);
    break;
  case EM_SCROLLCARET:
  case WM_USER + 49: {
    HDC dc = GetDC(h);
    POINT p = walk(h, r, dc, r->caret, 0, 0, 0);
    ReleaseDC(h, dc);
    RECT f = format_rect(h, r);
    if (p.y < f.top)
      r->scroll_y -= f.top - p.y;
    else if (p.y + 16 > f.bottom)
      r->scroll_y += p.y + 16 - f.bottom;
    InvalidateRect(h, 0, 1);
    caret(h, r);
    break;
  }
  case EM_POSFROMCHAR:
  case WM_USER + 38: {
    HDC dc = GetDC(h);
    POINT p = walk(h, r, dc, (LONG)lp, 0, 0, 0);
    ReleaseDC(h, dc);
    if (wp)
      *(POINT *)wp = p;
    break;
  }
  case EM_CHARFROMPOS:
  case WM_USER + 39:
    if (lp) {
      POINT p = *(POINT *)lp;
      LONG cp;
      HDC dc = GetDC(h);
      walk(h, r, dc, -1, &p, &cp, 0);
      ReleaseDC(h, dc);
      result = cp;
    }
    break;
  case WM_COPY:
    result = clipboard_copy(h, r, 0);
    break;
  case WM_CUT:
    if (!(r->options & ECO_READONLY))
      result = clipboard_copy(h, r, 1);
    break;
  case WM_CLEAR:
    if (!(r->options & ECO_READONLY))
      result = replace_text(h, r, "", 0, 0, 1, 1);
    break;
  case EM_CANPASTE:
    result = wp ? IsClipboardFormatAvailable((UINT)wp)
                : IsClipboardFormatAvailable(CF_UNICODETEXT) ||
                      IsClipboardFormatAvailable(CF_TEXT);
    break;
  case WM_PASTE:
  case EM_PASTESPECIAL: {
    if (r->options & ECO_READONLY || !OpenClipboard(h))
      break;
    UINT rtf = RegisterClipboardFormatA("Rich Text Format");
    if (msg == WM_PASTE && IsClipboardFormatAvailable(rtf)) {
      HANDLE mem = GetClipboardData(rtf);
      void *p = GlobalLock(mem);
      DWORD bytes = GlobalSize(mem);
      struct wp_doc d = {0};
      BOOL parsed = p && !wp_rtf_read(&d, p, bytes, 0);
      if (p)
        GlobalUnlock(mem);
      if (parsed)
        result = replace_doc(h, r, &d, 1, 1, 1);
      wp_free(&d);
      if (parsed) {
        CloseClipboard();
        break;
      }
    }
    UINT fmt = msg == EM_PASTESPECIAL ? (UINT)wp : CF_UNICODETEXT;
    HANDLE mem = GetClipboardData(fmt);
    if (!mem && msg == WM_PASTE) {
      fmt = CF_TEXT;
      mem = GetClipboardData(fmt);
    }
    if (mem) {
      void *p = GlobalLock(mem);
      DWORD bytes = GlobalSize(mem);
      if (p) {
        result = replace_text(h, r, p, bytes, fmt == CF_UNICODETEXT, 1, 1);
        GlobalUnlock(mem);
      }
    }
    CloseClipboard();
    break;
  }
  case WM_GETFONT:
    result = (LRESULT)r->font;
    break;
  case WM_SETFONT: {
    const struct u32_graphics *g = u32_graphics();
    DWORD font = wp ? (DWORD)wp : g ? g->stock(13) : 0;
    struct u32_logfont lf = {0};
    if (!g || !font || !g->object(font, sizeof(lf), &lf))
      break;
    if (lf.height == INT32_MIN) {
      u32_fail(87);
      break;
    }
    int pixels = lf.height < 0 ? -lf.height : lf.height;
    HDC dc = GetDC(h);
    if (dc && lf.height >= 0) {
      DWORD old = g->select(U32_PTR(dc), font);
      struct u32_textmetric metrics;
      if (g->metrics(U32_PTR(dc), &metrics))
        pixels = metrics.height - metrics.internal;
      if (old)
        g->select(U32_PTR(dc), old);
    }
    if (dc)
      ReleaseDC(h, dc);
    if (pixels < 1)
      pixels = 13;
    int size = u32_muldiv(pixels, 144, 96);
    if (size < WP_SIZE_MIN)
      size = WP_SIZE_MIN;
    if (size > WP_SIZE_MAX)
      size = WP_SIZE_MAX;
    int name = wp_font_add(&r->doc, lf.face, wp_family_for_name(lf.face));
    if (name < 0) {
      u32_fail(8);
      break;
    }
    unsigned flags =
        (lf.weight >= 700 ? WP_BOLD : 0) | (lf.italic ? WP_ITALIC : 0) |
        (lf.underline ? WP_UNDERLINE : 0) | (lf.strike ? WP_STRIKE : 0);
    struct wp_cstyle style = {name, size, -1, flags, 15u & ~flags};
    if (r->doc.len &&
        (!checkpoint(r) || wp_style_chars(&r->doc, 0, r->doc.len, &style)))
      break;
    r->normal.font = (uint8_t)name;
    r->normal.size = (uint16_t)size;
    r->normal.flags = (uint8_t)((r->normal.flags & ~15u) | flags);
    r->typing = r->doc.len ? wp_attr_at(&r->doc, position_byte(r, r->caret))
                           : r->normal;
    r->font = (HFONT)(uintptr_t)font;
  }
    if (lp)
      InvalidateRect(h, 0, 1);
    break;
  case WM_SETFOCUS:
    r->focused = 1;
    CreateCaret(h, 0, 1, 16);
    caret(h, r);
    ShowCaret(h);
    command(h, EN_SETFOCUS);
    break;
  case WM_KILLFOCUS:
    r->focused = 0;
    DestroyCaret();
    InvalidateRect(h, 0, 1);
    command(h, EN_KILLFOCUS);
    break;
  case WM_LBUTTONDOWN:
  case WM_MOUSEMOVE: {
    if (msg == WM_MOUSEMOVE && !r->selecting)
      break;
    POINT p = {(int16_t)lp, (int16_t)(lp >> 16)};
    LONG cp;
    HDC dc = GetDC(h);
    walk(h, r, dc, -1, &p, &cp, 0);
    ReleaseDC(h, dc);
    if (msg == WM_LBUTTONDOWN) {
      SetFocus(h);
      SetCapture(h);
      r->selecting = 1;
    }
    selection(h, r,
              msg == WM_MOUSEMOVE || (GetKeyState(VK_SHIFT) & 0x8000)
                  ? r->anchor
                  : cp,
              cp);
    caret(h, r);
    break;
  }
  case WM_LBUTTONUP:
    r->selecting = 0;
    if (GetCapture() == h)
      ReleaseCapture();
    break;
  case WM_CAPTURECHANGED:
    r->selecting = 0;
    break;
  case WM_KEYDOWN: {
    BOOL ctrl = !!(GetKeyState(VK_CONTROL) & 0x8000),
         shift = !!(GetKeyState(VK_SHIFT) & 0x8000);
    LONG pos = r->caret;
    /* Dialog keys for a loop without IsDialogMessage (Wine 10.0
     * dlls/riched20/txthost.c: dialog-mode VK_ESCAPE, VK_TAB, VK_RETURN). */
    if (!ctrl && (wp == VK_RETURN || wp == VK_ESCAPE || wp == VK_TAB) &&
        (w->style & ES_MULTILINE) && u32_dialog_of(h)) {
      if (wp == VK_TAB)
        SendMessageA(u32_dialog_of(h), WM_NEXTDLGCTL, shift, 0);
      else if (u32_dialog_control_key(h, (UINT)wp,
                                      !!(w->style & ES_WANTRETURN)))
        ;
      else
        goto rich_key_default;
      break;
    }
  rich_key_default:
    if (ctrl && (wp == 'A' || wp == 'C' || wp == 'X' || wp == 'V' ||
                 wp == 'Z' || wp == 'Y')) {
      if (wp == 'A')
        selection(h, r, 0, -1);
      else
        SendMessageA(h,
                     wp == 'C'   ? WM_COPY
                     : wp == 'X' ? WM_CUT
                     : wp == 'V' ? WM_PASTE
                     : wp == 'Y' ? EM_REDO
                                 : EM_UNDO,
                     0, 0);
      break;
    }
    if (wp == VK_LEFT)
      pos = position_count(r, wp_prev(&r->doc, position_byte(r, pos)));
    else if (wp == VK_RIGHT)
      pos = position_count(r, wp_next(&r->doc, position_byte(r, pos)));
    else if (wp == VK_HOME) {
      size_t a;
      wp_para_at(&r->doc, position_byte(r, pos), &a, 0);
      pos = ctrl ? 0 : position_count(r, a);
    } else if (wp == VK_END) {
      size_t b;
      wp_para_at(&r->doc, position_byte(r, pos), 0, &b);
      pos = ctrl ? length(r) : position_count(r, b);
    } else if (wp == VK_UP || wp == VK_DOWN || wp == VK_PRIOR ||
               wp == VK_NEXT) {
      HDC dc = GetDC(h);
      POINT p = walk(h, r, dc, pos, 0, 0, 0);
      p.y += (wp == VK_UP      ? -16
              : wp == VK_DOWN  ? 16
              : wp == VK_PRIOR ? -160
                               : 160);
      walk(h, r, dc, -1, &p, &pos, 0);
      ReleaseDC(h, dc);
    } else if (wp == VK_DELETE && !(r->options & ECO_READONLY)) {
      if (low(r) == high(r))
        selection(h, r, pos,
                  position_count(r, wp_next(&r->doc, position_byte(r, pos))));
      replace_text(h, r, "", 0, 0, 1, 1);
      caret(h, r);
      break;
    } else {
      result = DefWindowProcA(h, msg, wp, lp);
      break;
    }
    selection(h, r, shift ? r->anchor : pos, pos);
    SendMessageA(h, EM_SCROLLCARET, 0, 0);
    break;
  }
  case WM_CHAR:
    if (r->options & ECO_READONLY)
      break;
    if (wp == 8) {
      if (low(r) == high(r))
        selection(
            h, r,
            position_count(r, wp_prev(&r->doc, position_byte(r, r->caret))),
            r->caret);
      replace_text(h, r, "", 0, 0, 1, 1);
    } else if (wp >= 32 || wp == 13 || wp == 9) {
      WCHAR c = (WCHAR)wp;
      char a = (char)wp;
      replace_text(h, r, wide ? (void *)&c : (void *)&a, wide ? 2 : 1, wide, 1,
                   1);
    }
    caret(h, r);
    break;
  case WM_PAINT: {
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(h, &ps);
    if (dc) {
      RECT f;
      GetClientRect(h, &f);
      u32_color_rect(dc, f, r->background);
      walk(h, r, dc, -2, 0, 0, 0);
      EndPaint(h, &ps);
    }
    if (w->style & WS_VSCROLL) {
      RECT f = format_rect(h, r);
      SCROLLINFO s = {sizeof(s),
                      SIF_RANGE | SIF_PAGE | SIF_POS,
                      0,
                      r->total_height - 1,
                      (UINT)(f.bottom - f.top),
                      r->scroll_y,
                      0};
      SetScrollInfo(h, SB_VERT, &s, 1);
    }
    break;
  }
  case WM_ERASEBKGND:
    result = 1;
    break;
  case WM_GETDLGCODE:
    result = DLGC_WANTCHARS | DLGC_WANTARROWS | DLGC_HASSETSEL;
    break;
  case WM_SIZE:
    InvalidateRect(h, 0, 1);
    break;
  default:
    result =
        wide ? DefWindowProcW(h, msg, wp, lp) : DefWindowProcA(h, msg, wp, lp);
    break;
  }
done:
  r->edit_message = saved_message;
  r->edit_wp = saved_wp;
  r->edit_lp = saved_lp;
  release(r);
  return result;
}
static LRESULT W32API rich_a(HWND h, UINT m, WPARAM w, LPARAM l) {
  return rich_message(h, m, w, l, 0, 0);
}
static LRESULT W32API rich_w(HWND h, UINT m, WPARAM w, LPARAM l) {
  return rich_message(h, m, w, l, 1, 0);
}
static LRESULT W32API rich_1(HWND h, UINT m, WPARAM w, LPARAM l) {
  return rich_message(h, m, w, l, 0, 1);
}
BOOL W32API CiukiRichEditRegister(void) {
  U32_GUARD;
  const char *names[] = {"RichEdit20A", "RichEdit20W", "RICHEDIT"};
  WNDPROC procs[] = {rich_a, rich_w, rich_1};
  for (UINT i = 0; i < 3; i++) {
    if (u32_class(names[i], 0))
      continue;
    WNDCLASSA c = {.lpfnWndProc = procs[i],
                   .cbWndExtra = sizeof(void *),
                   .lpszClassName = names[i]};
    ATOM a = RegisterClassA(&c);
    if (!a)
      return 0;
    if (i == 1)
      u32_class(names[i], 0)->unicode = 1;
  }
  return 1;
}
