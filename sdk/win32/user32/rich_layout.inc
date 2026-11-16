/* Shared geometry for painting and all Rich Edit position/line queries.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
struct rich_font_state {
  DWORD original, current;
  struct wp_cattr attr;
  BOOL selected;
};
static void rich_font(HDC dc, struct rich_edit *r, struct wp_cattr a,
                      struct rich_font_state *state) {
  const struct u32_graphics *g = u32_graphics();
  if (!g || !dc)
    return;
  if (state->selected && wp_cattr_eq(&a, &state->attr))
    return;
  if (state->current) {
    g->select(U32_PTR(dc), state->original);
    g->delete_object(state->current);
  }
  struct u32_logfont f = {.height =
                              -(int)a.size * (r->dpi_y ? r->dpi_y : 96) / 144,
                          .weight = (a.flags & WP_BOLD) ? 700 : 400,
                          .italic = !!(a.flags & WP_ITALIC),
                          .underline = !!(a.flags & WP_UNDERLINE),
                          .strike = !!(a.flags & WP_STRIKE)};
  if (f.height > -1)
    f.height = -1;
  if (a.flags & CFE_LINK)
    f.underline = 1;
  u32_strcpy(f.face, 32, r->doc.fonts[a.font].name);
  state->current = g->font_indirect(&f);
  if (state->current)
    g->select(U32_PTR(dc), state->current);
  state->attr = a;
  state->selected = 1;
}
static int rich_glyph(HDC dc, struct rich_edit *r, UINT ch,
                      struct wp_cattr attr, int x, int origin,
                      const struct wp_pattr *p, int *height,
                      struct rich_font_state *font) {
  rich_font(dc, r, attr, font);
  const struct u32_graphics *g = u32_graphics();
  int h = (int)attr.size * 2 / 3 + 3, w = (int)attr.size / 3 + 1;
  if (h < 8)
    h = 8;
  if (w < 1)
    w = 1;
  if (dc && g) {
    struct u32_textmetric metrics;
    if (g->metrics(U32_PTR(dc), &metrics) && metrics.height > 0)
      h = metrics.height;
  }
  if (h > *height)
    *height = h;
  if (ch == '\t') {
    for (UINT i = 0; i < p->ntabs; i++) {
      int stop = origin + p->tabs[i] / 15;
      if (stop > x)
        return stop - x;
    }
    int at = (x - origin) % 48;
    if (at < 0)
      at += 48;
    return 48 - at;
  }
  if (ch < 32 || ch == 127 || ch == WP_SOFT_BREAK)
    return 0;
  if (dc && g) {
    WCHAR text[2];
    int n = 1;
    if (ch > 0xffff) {
      text[0] = (WCHAR)(0xd800 + ((ch - 0x10000) >> 10));
      text[1] = (WCHAR)(0xdc00 + ((ch - 0x10000) & 1023));
      n = 2;
    } else
      text[0] = (WCHAR)ch;
    U32SIZE size = {0};
    if (g->extent_w && g->extent_w(U32_PTR(dc), text, n, &size) && size.cx > 0)
      w = size.cx;
    else if (ch < 256) {
      char a = (char)u32_ansi(ch);
      if (g->extent(U32_PTR(dc), &a, 1, &size) && size.cx > 0)
        w = size.cx;
    }
  }
  return w;
}
static void rich_draw_glyph(HDC dc, struct rich_edit *r, UINT ch,
                            struct wp_cattr a, LONG cp, int x, int y, int width,
                            int height, struct rich_font_state *font) {
  const struct u32_graphics *g = u32_graphics();
  if (!g)
    return;
  rich_font(dc, r, a, font);
  BOOL selected =
      cp >= low(r) && cp < high(r) && (r->focused || !r->hide_selection);
  DWORD ink = selected               ? GetSysColor(COLOR_HIGHLIGHTTEXT)
              : (a.flags & CFE_LINK) ? 0xff0000u
              : a.color              ? rgb(r->doc.colors[a.color])
                                     : GetSysColor(COLOR_WINDOWTEXT);
  if (selected)
    u32_color_rect(dc, (RECT){x, y, x + width, y + height},
                   GetSysColor(COLOR_HIGHLIGHT));
  if (ch < 32 || ch == 127 || ch == WP_SOFT_BREAK)
    return;
  WCHAR text[2];
  int n = 1;
  if (ch > 0xffff) {
    text[0] = (WCHAR)(0xd800 + ((ch - 0x10000) >> 10));
    text[1] = (WCHAR)(0xdc00 + ((ch - 0x10000) & 1023));
    n = 2;
  } else
    text[0] = (WCHAR)ch;
  DWORD old = g->text_color(U32_PTR(dc), ink);
  int mode = g->bk_mode(U32_PTR(dc), 1);
  RECT cell = {x, y, x + width, y + height};
  g->draw_text(U32_PTR(dc), text, n, &cell, 0x920u, 1, 0);
  g->bk_mode(U32_PTR(dc), mode);
  g->text_color(U32_PTR(dc), old);
}
static POINT rich_layout(HWND h, struct rich_edit *r, HDC dc, LONG wanted,
                         POINT *hit, LONG *hitcp, int *lines, int wanted_row) {
  const struct u32_graphics *g = u32_graphics();
  RECT f = format_rect(h, r);
  if (r->target_width > 0)
    f.right =
        f.left + u32_muldiv(r->target_width, r->dpi_x ? r->dpi_x : 96, 1440);
  struct rich_font_state font = {0};
  if (g && dc)
    font.original =
        g->select(U32_PTR(dc), r->font ? U32_PTR(r->font) : g->stock(17));
  BOOL paint = wanted == -2;
  POINT result = {f.left, f.top};
  LONG cp = 0, nearest = 0;
  int row = 0, y = f.top - r->scroll_y, best_y = 0x7fffffff,
      best_x = 0x7fffffff;
  size_t at = 0;
  r->measured_start = r->measured_end = r->fitted_cp = 0;
  r->measured_line = 0;
  for (;;) {
    size_t begin = at, para_start = 0;
    wp_para_at(&r->doc, at, &para_start, 0);
    struct wp_pattr para = wp_pattr_at(&r->doc, at);
    int dx = r->dpi_x ? r->dpi_x : 96;
    int origin = f.left + u32_muldiv(para.left, dx, 1440) - r->scroll_x;
    int start = origin +
                (at == para_start ? u32_muldiv(para.first, dx, 1440) : 0) +
                (para.bullet ? 12 : 0);
    int right = f.right - u32_muldiv(para.right, dx, 1440),
        room = right - start, width = 0, height = 0;
    size_t end = begin, next = begin, last_break = begin;
    LONG endcp = cp, nextcp = cp, breakcp = cp;
    int breakwidth = 0;
    BOOL hard = 0;
    /* Measure one display line, remembering the last legal word boundary. */
    while (next < r->doc.len) {
      size_t old = next;
      UINT ch = scalar(r->doc.text, r->doc.len, &next);
      if (ch == '\n' || ch == WP_SOFT_BREAK) {
        end = old;
        endcp = nextcp;
        nextcp += (LONG)rich_units(r, ch);
        hard = 1;
        break;
      }
      struct wp_cattr a = wp_attr_of(&r->doc, old);
      int cw = rich_glyph(dc, r, ch, a, start + width, origin, &para, &height,
                          &font);
      if (!(r->options & ECO_AUTOHSCROLL) && width + cw > room && old > begin) {
        if (last_break > begin) {
          end = next = last_break;
          endcp = nextcp = breakcp;
          width = breakwidth;
        } else {
          end = next = old;
          endcp = nextcp;
        }
        break;
      }
      width += cw;
      nextcp += (LONG)rich_units(r, ch);
      end = next;
      endcp = nextcp;
      if (ch == ' ' || ch == '\t' || ch == '-') {
        last_break = next;
        breakcp = nextcp;
        breakwidth = width;
      }
    }
    if (!height) {
      struct wp_cattr a = wp_attr_at(&r->doc, begin);
      rich_glyph(dc, r, ' ', a, start, origin, &para, &height, &font);
    }
    if (height < 1)
      height = 16;
    /* Interactive controls show partial lines; page output must leave a
     * non-fitting line entirely for the next page, including its bullet. */
    if (r->printing && y + height > f.bottom)
      break;
    if (y + height <= f.bottom)
      r->fitted_cp = nextcp;
    int shift = 0;
    if (room > width) {
      if (para.align == WP_CENTER)
        shift = (room - width) / 2;
      else if (para.align == WP_RIGHT)
        shift = room - width;
    }
    int x = start + shift;
    if (wanted_row == row ||
        (wanted >= cp && (wanted < endcp || hard || end == r->doc.len))) {
      r->measured_start = cp;
      r->measured_end = endcp;
      r->measured_line = row;
      if (wanted_row == row)
        result = (POINT){start + shift, y};
    }
    if (paint && para.bullet && begin == para_start && y + height >= f.top &&
        y < f.bottom) {
      struct wp_cattr a = wp_attr_at(&r->doc, begin);
      rich_draw_glyph(dc, r, 0x2022, a, -1, start - 12, y, 10, height, &font);
    }
    LONG current = cp;
    size_t pos = begin;
    while (pos < end) {
      size_t old = pos;
      UINT ch = scalar(r->doc.text, r->doc.len, &pos);
      struct wp_cattr a = wp_attr_of(&r->doc, old);
      int dummy = 0, cw = rich_glyph(dc, r, ch, a, x, origin + shift, &para,
                                     &dummy, &font);
      if (wanted == current)
        result = (POINT){x, y};
      if (hit) {
        int dy = hit->y < y             ? y - hit->y
                 : hit->y >= y + height ? hit->y - (y + height - 1)
                                        : 0;
        int dx = hit->x - x;
        if (dx < 0)
          dx = -dx;
        if (dy < best_y || (dy == best_y && dx < best_x)) {
          best_y = dy;
          best_x = dx;
          nearest = current;
        }
      }
      if (paint && y + height >= f.top && y < f.bottom && x + cw >= f.left &&
          x < f.right)
        rich_draw_glyph(dc, r, ch, a, current, x, y, cw, height, &font);
      current += (LONG)rich_units(r, ch);
      x += cw;
    }
    if ((wanted == endcp && end == r->doc.len) ||
        (hard && wanted >= endcp && wanted < nextcp))
      result = (POINT){x, y};
    if (hit) {
      int dy = hit->y < y             ? y - hit->y
               : hit->y >= y + height ? hit->y - (y + height - 1)
                                      : 0;
      int dx = hit->x - x;
      if (dx < 0)
        dx = -dx;
      if (dy < best_y || (dy == best_y && dx < best_x)) {
        best_y = dy;
        best_x = dx;
        nearest = endcp;
      }
    }
    y += height;
    row++;
    if (next == r->doc.len && !hard)
      break;
    at = next;
    cp = nextcp;
  }
  if (hitcp)
    *hitcp = nearest;
  if (lines)
    *lines = row;
  r->total_lines = row;
  r->total_height = y + r->scroll_y - f.top;
  if (font.current && g) {
    g->select(U32_PTR(dc), font.original);
    g->delete_object(font.current);
  }
  return result;
}
static POINT walk(HWND h, struct rich_edit *r, HDC dc, LONG wanted, POINT *hit,
                  LONG *hitcp, int *lines) {
  return rich_layout(h, r, dc, wanted, hit, hitcp, lines, -1);
}
