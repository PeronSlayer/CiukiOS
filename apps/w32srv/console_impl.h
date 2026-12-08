/* Original session console engine. Included once by registry.c.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "console_protocol.h"
struct wr_console_member {
  uint32_t pid, controls, closed, ignore, reading, interrupted, worker;
};
/* An inactive screen buffer (CreateConsoleScreenBuffer). The active buffer's
 * cells, information, cursor and output mode live in struct wr_console, so
 * the desktop snapshot and every output call see the active one; activation
 * exchanges them with the stored record (Wine conhost screen_buffer_activate). */
struct wc_buffer {
  uint32_t handle, output_mode, closed;
  CHAR_INFO *cells;
  CONSOLE_SCREEN_BUFFER_INFO info;
  CONSOLE_CURSOR_INFO cursor;
};
struct wr_console {
  struct wr_console *next;
  struct w32c_state state;
  CHAR_INFO *cells;
  uint32_t input_mode, output_mode, queued, line_length, line_cursor, ready,
      read_at;
  INPUT_RECORD input[W32C_QUEUE];
  uint16_t line[W32C_LINE];
  COORD line_home;
  int editing;
  int hidden; /* fx-followups8: CREATE_NO_WINDOW, no desktop window (ENUM skips it) */
  struct wr_console_member members[WR_LIVE];
  uint32_t active, active_closed, next_buffer;
  struct wc_buffer stored[W32C_BUFFERS + 1];
};
static void wc_free(struct wr_console *c) {
  free(c->cells);
  for (unsigned i = 0; i <= W32C_BUFFERS; i++)
    free(c->stored[i].cells);
  free(c);
}
static struct wc_buffer *wc_stored(struct wr_console *c, uint32_t handle) {
  for (unsigned i = 0; i <= W32C_BUFFERS; i++)
    if (c->stored[i].cells && c->stored[i].handle == handle)
      return &c->stored[i];
  return NULL;
}
static void wc_exchange(struct wr_console *c, struct wc_buffer *b) {
  struct wc_buffer t = *b;
  b->cells = c->cells;
  b->info = c->state.info;
  b->cursor = c->state.cursor;
  b->output_mode = c->output_mode;
  c->cells = t.cells;
  c->state.info = t.info;
  c->state.cursor = t.cursor;
  c->output_mode = t.output_mode;
}
static struct wr_console_member *wc_member(struct wr_console *c, uint32_t pid) {
  for (unsigned i = 0; i < WR_LIVE; i++)
    if (c->members[i].pid == pid)
      return &c->members[i];
  return NULL;
}
static struct wr_console *wc_for_pid(struct wr_server *s, uint32_t pid) {
  for (struct wr_console *c = s->consoles; c; c = c->next)
    if (wc_member(c, pid))
      return c;
  return NULL;
}
static void wc_destroy(struct wr_server *s) {
  while (s->consoles) {
    struct wr_console *c = s->consoles;
    s->consoles = c->next;
    wc_free(c);
  }
}
static void wc_exit(struct wr_server *s, uint32_t pid) {
  struct wr_console **at = &s->consoles;
  while (*at) {
    struct wr_console *c = *at;
    struct wr_console_member *m = wc_member(c, pid);
    if (m) {
      if (m->worker && s->session_notify)
        s->session_notify(m->pid, m->worker);
      memset(m, 0, sizeof(*m));
      c->state.processes--;
      c->state.revision++;
      if (s->console_notify)
        s->console_notify();
    }
    if (!c->state.processes) {
      *at = c->next;
      wc_free(c);
    } else
      at = &c->next;
  }
}
static uint32_t wc_join(struct wr_console *c, uint32_t pid, uint32_t ignore) {
  if (wc_member(c, pid))
    return 0;
  for (unsigned i = 0; i < WR_LIVE; i++)
    if (!c->members[i].pid) {
      c->members[i] = (struct wr_console_member){.pid = pid, .ignore = ignore};
      c->state.processes++;
      c->state.revision++;
      return 0;
    }
  return 8;
}
static void wc_view(struct wr_console *c) {
  CONSOLE_SCREEN_BUFFER_INFO *i = &c->state.info;
  if (i->dwCursorPosition.X < i->srWindow.Left)
    i->srWindow.Left = i->dwCursorPosition.X;
  if (i->dwCursorPosition.X > i->srWindow.Right)
    i->srWindow.Left = i->dwCursorPosition.X - 79;
  i->srWindow.Right = i->srWindow.Left + 79;
  if (i->dwCursorPosition.Y < i->srWindow.Top)
    i->srWindow.Top = i->dwCursorPosition.Y;
  if (i->dwCursorPosition.Y > i->srWindow.Bottom)
    i->srWindow.Top = i->dwCursorPosition.Y - W32C_ROWS + 1;
  i->srWindow.Bottom = i->srWindow.Top + W32C_ROWS - 1;
  c->state.revision++;
}
static void wc_scroll(struct wr_console *c) {
  CONSOLE_SCREEN_BUFFER_INFO *i = &c->state.info;
  if (i->dwCursorPosition.Y < i->dwSize.Y)
    return;
  unsigned width = (unsigned)i->dwSize.X,
           count = width * (unsigned)(i->dwSize.Y - 1);
  memmove(c->cells, c->cells + width, count * sizeof(CHAR_INFO));
  for (unsigned x = 0; x < width; x++)
    c->cells[count + x] =
        (CHAR_INFO){.Char.UnicodeChar = ' ', .Attributes = i->wAttributes};
  i->dwCursorPosition.Y = i->dwSize.Y - 1;
  if (c->editing && c->line_home.Y > 0)
    c->line_home.Y--;
}
static void wc_put(struct wr_console *c, uint16_t ch) {
  CONSOLE_SCREEN_BUFFER_INFO *i = &c->state.info;
  if (c->output_mode & ENABLE_PROCESSED_OUTPUT) {
    if (ch == '\r') {
      i->dwCursorPosition.X = 0;
      return;
    }
    if (ch == '\n') {
      i->dwCursorPosition.Y++;
      wc_scroll(c);
      return;
    }
    if (ch == '\b') {
      if (i->dwCursorPosition.X)
        i->dwCursorPosition.X--;
      return;
    }
    if (ch == '\t') {
      unsigned n = 8 - (unsigned)i->dwCursorPosition.X % 8;
      while (n--)
        wc_put(c, ' ');
      return;
    }
    if (ch == 7)
      return;
  }
  c->cells[(unsigned)i->dwCursorPosition.Y * (unsigned)i->dwSize.X +
           (unsigned)i->dwCursorPosition.X] =
      (CHAR_INFO){.Char.UnicodeChar = ch, .Attributes = i->wAttributes};
  if (++i->dwCursorPosition.X == i->dwSize.X) {
    if (c->output_mode & ENABLE_WRAP_AT_EOL_OUTPUT) {
      i->dwCursorPosition.X = 0;
      i->dwCursorPosition.Y++;
      wc_scroll(c);
    } else
      i->dwCursorPosition.X--;
  }
}
static void wc_echo(struct wr_console *c, unsigned old) {
  if (!(c->input_mode & ENABLE_ECHO_INPUT))
    return;
  CONSOLE_SCREEN_BUFFER_INFO *i = &c->state.info;
  i->dwCursorPosition = c->line_home;
  for (unsigned k = 0; k < c->line_length; k++)
    wc_put(c, c->line[k]);
  for (unsigned k = c->line_length; k < old; k++)
    wc_put(c, ' ');
  unsigned pos = (unsigned)c->line_home.Y * (unsigned)i->dwSize.X +
                 (unsigned)c->line_home.X + c->line_cursor;
  i->dwCursorPosition =
      (COORD){pos % (unsigned)i->dwSize.X, pos / (unsigned)i->dwSize.X};
  wc_view(c);
}
static void wc_pop(struct wr_console *c) {
  if (c->input[0].Event.KeyEvent.wRepeatCount > 1) {
    c->input[0].Event.KeyEvent.wRepeatCount--;
    return;
  }
  c->queued--;
  memmove(c->input, c->input + 1, c->queued * sizeof(INPUT_RECORD));
}
static unsigned wc_read(struct wr_console *c, uint16_t *out, unsigned limit) {
  if (!limit)
    return 0;
  if (!(c->input_mode & ENABLE_LINE_INPUT)) {
    unsigned n = 0;
    while (c->queued && n < limit) {
      INPUT_RECORD e = c->input[0];
      wc_pop(c);
      if (e.EventType != KEY_EVENT || !e.Event.KeyEvent.bKeyDown ||
          !e.Event.KeyEvent.uChar.UnicodeChar)
        continue;
      out[n++] = e.Event.KeyEvent.uChar.UnicodeChar;
      if (c->input_mode & ENABLE_ECHO_INPUT)
        wc_put(c, out[n - 1]);
    }
    if (n)
      wc_view(c);
    return n;
  }
  if (!c->editing && !c->ready) {
    c->line_home = c->state.info.dwCursorPosition;
    c->editing = 1;
  }
  while (c->queued && !c->ready) {
    INPUT_RECORD e = c->input[0];
    wc_pop(c);
    if (e.EventType != KEY_EVENT || !e.Event.KeyEvent.bKeyDown)
      continue;
    KEY_EVENT_RECORD k = e.Event.KeyEvent;
    unsigned old = c->line_length;
    uint16_t ch = k.uChar.UnicodeChar;
    if (ch == '\r' || ch == '\n') {
      c->line[c->line_length++] = '\r';
      c->line[c->line_length++] = '\n';
      c->ready = c->line_length;
      c->read_at = 0;
      c->editing = 0;
      if (c->input_mode & ENABLE_ECHO_INPUT) {
        wc_put(c, '\r');
        wc_put(c, '\n');
        wc_view(c);
      }
      break;
    }
    if (k.wVirtualKeyCode == 0x25) {
      if (c->line_cursor)
        c->line_cursor--;
    } else if (k.wVirtualKeyCode == 0x27) {
      if (c->line_cursor < c->line_length)
        c->line_cursor++;
    } else if (k.wVirtualKeyCode == 0x24)
      c->line_cursor = 0;
    else if (k.wVirtualKeyCode == 0x23)
      c->line_cursor = c->line_length;
    else if (k.wVirtualKeyCode == 0x2d)
      c->input_mode ^= ENABLE_INSERT_MODE;
    else if (ch == '\b' || k.wVirtualKeyCode == 0x2e) {
      if (ch == '\b' && c->line_cursor)
        c->line_cursor--;
      else if (ch == '\b')
        continue;
      if (c->line_cursor < c->line_length) {
        memmove(c->line + c->line_cursor, c->line + c->line_cursor + 1,
                (c->line_length - c->line_cursor - 1) * 2);
        c->line_length--;
      }
    } else if (ch >= 32 && c->line_length < W32C_LINE - 2) {
      if ((c->input_mode & ENABLE_INSERT_MODE) ||
          c->line_cursor == c->line_length) {
        memmove(c->line + c->line_cursor + 1, c->line + c->line_cursor,
                (c->line_length - c->line_cursor) * 2);
        c->line_length++;
      }
      c->line[c->line_cursor++] = ch;
    }
    wc_echo(c, old);
  }
  unsigned n = c->ready - c->read_at;
  if (n > limit)
    n = limit;
  memcpy(out, c->line + c->read_at, n * 2);
  c->read_at += n;
  if (c->ready && c->read_at == c->ready)
    c->ready = c->read_at = c->line_length = c->line_cursor = 0;
  return n;
}
static uint32_t wc_resize(struct wr_console *c, COORD size) {
  if (size.X < 80 || size.X > (int)W32C_MAX_WIDTH || size.Y < 25 ||
      size.Y > (int)W32C_MAX_ROWS)
    return 87;
  CHAR_INFO *cells =
      malloc((unsigned)size.X * (unsigned)size.Y * sizeof(*cells));
  if (!cells)
    return 8;
  CONSOLE_SCREEN_BUFFER_INFO *i = &c->state.info;
  for (unsigned y = 0; y < (unsigned)size.Y; y++)
    for (unsigned x = 0; x < (unsigned)size.X; x++)
      cells[y * (unsigned)size.X + x] =
          x < (unsigned)i->dwSize.X && y < (unsigned)i->dwSize.Y
              ? c->cells[y * (unsigned)i->dwSize.X + x]
              : (CHAR_INFO){.Char.UnicodeChar = ' ',
                            .Attributes = i->wAttributes};
  free(c->cells);
  c->cells = cells;
  i->dwSize = size;
  if (i->dwCursorPosition.X >= size.X)
    i->dwCursorPosition.X = size.X - 1;
  if (i->dwCursorPosition.Y >= size.Y)
    i->dwCursorPosition.Y = size.Y - 1;
  if (i->srWindow.Left > size.X - 80)
    i->srWindow.Left = size.X - 80;
  i->srWindow.Right = i->srWindow.Left + 79;
  if (i->srWindow.Top > size.Y - 25)
    i->srWindow.Top = size.Y - 25;
  if (c->line_home.X >= size.X)
    c->line_home.X = size.X - 1;
  if (c->line_home.Y >= size.Y)
    c->line_home.Y = size.Y - 1;
  wc_view(c);
  return 0;
}
static int wc_control_event(const struct wr_console *c,
                            const KEY_EVENT_RECORD *key) {
  if (!key->bKeyDown || !(key->dwControlKeyState & 12))
    return -1;
  if (key->wVirtualKeyCode == 3)
    return CTRL_BREAK_EVENT;
  if ((key->uChar.UnicodeChar == 3 || key->wVirtualKeyCode == 'C') &&
      (c->input_mode & ENABLE_PROCESSED_INPUT))
    return CTRL_C_EVENT;
  return -1;
}
/* An output handle names the original buffer (closed per member, as before)
 * or a CreateConsoleScreenBuffer buffer, active or stored. */
static int wc_buffer_open(struct wr_console *c,
                          const struct wr_console_member *m, uint32_t key) {
  if (key == W32C_OUTPUT_HANDLE)
    return !(m->closed & 2u);
  if (!W32C_IS_BUFFER_HANDLE(key))
    return 0;
  if (key == c->active)
    return !c->active_closed;
  const struct wc_buffer *b = wc_stored(c, key);
  return b && !b->closed;
}
static uint32_t wc_new_buffer(struct wr_console *c, uint32_t *handle) {
  struct wc_buffer *slot = NULL;
  for (unsigned i = 0; i <= W32C_BUFFERS && !slot; i++)
    if (!c->stored[i].cells)
      slot = &c->stored[i];
  uint32_t chosen = 0;
  for (unsigned n = 1; n <= W32C_BUFFERS && !chosen; n++) {
    uint32_t h = W32C_BUFFER_HANDLE(n);
    if (h != c->active && !wc_stored(c, h))
      chosen = h;
  }
  if (!slot || !chosen)
    return 8;
  const CONSOLE_SCREEN_BUFFER_INFO *a = &c->state.info;
  unsigned count = (unsigned)a->dwSize.X * (unsigned)a->dwSize.Y;
  CHAR_INFO *cells = malloc(count * sizeof(*cells));
  if (!cells)
    return 8;
  for (unsigned i = 0; i < count; i++)
    cells[i] = (CHAR_INFO){.Char.UnicodeChar = ' ', .Attributes = a->wAttributes};
  /* Wine create_screen_buffer: the active buffer's size, attributes, window
   * extent and maximum window; cursor at the origin, 25% and visible,
   * processed output with wrap. */
  *slot = (struct wc_buffer){
      .handle = chosen,
      .output_mode = ENABLE_PROCESSED_OUTPUT | ENABLE_WRAP_AT_EOL_OUTPUT,
      .cells = cells,
      .info = {.dwSize = a->dwSize,
               .wAttributes = a->wAttributes,
               .srWindow = {0, 0, (int16_t)(a->srWindow.Right - a->srWindow.Left),
                            (int16_t)(a->srWindow.Bottom - a->srWindow.Top)},
               .dwMaximumWindowSize = a->dwMaximumWindowSize},
      .cursor = {25, 1}};
  *handle = chosen;
  return 0;
}
static uint32_t wc_activate(struct wr_console *c, uint32_t key) {
  if (key == c->active) {
    wc_view(c);
    return 0;
  }
  struct wc_buffer *b = wc_stored(c, key);
  if (!b)
    return 6;
  uint32_t old = c->active;
  int destroy = c->active_closed && old != W32C_OUTPUT_HANDLE;
  wc_exchange(c, b);
  if (destroy) {
    free(b->cells);
    *b = (struct wc_buffer){0};
  } else {
    b->handle = old;
    b->closed = 0;
  }
  c->active = key;
  c->active_closed = 0;
  wc_view(c);
  return 0;
}
/* Wine 10.0 programs/conhost/conhost.c scroll_output. */
static uint32_t wc_scroll_output(struct wr_console *c, const struct w32c_scroll *p) {
  CONSOLE_SCREEN_BUFFER_INFO *i = &c->state.info;
  int width = i->dwSize.X, height = i->dwSize.Y;
  int xsrc = p->scroll.Left, ysrc = p->scroll.Top,
      w = p->scroll.Right - p->scroll.Left + 1,
      h = p->scroll.Bottom - p->scroll.Top + 1;
  SMALL_RECT clip = {p->clip.Left > 0 ? p->clip.Left : 0, p->clip.Top > 0 ? p->clip.Top : 0,
                     (int16_t)(p->clip.Right < width - 1 ? p->clip.Right : width - 1),
                     (int16_t)(p->clip.Bottom < height - 1 ? p->clip.Bottom : height - 1)};
  if (clip.Left > clip.Right || clip.Top > clip.Bottom || p->scroll.Left < 0 ||
      p->scroll.Top < 0 || p->scroll.Right >= width || p->scroll.Bottom >= height ||
      p->scroll.Right < p->scroll.Left || p->scroll.Top > p->scroll.Bottom ||
      p->origin.X < 0 || p->origin.X >= width || p->origin.Y < 0 || p->origin.Y >= height)
    return 87;
  SMALL_RECT src = {xsrc > clip.Left ? (int16_t)xsrc : clip.Left,
                    ysrc > clip.Top ? (int16_t)ysrc : clip.Top,
                    (int16_t)(xsrc + w - 1 < clip.Right ? xsrc + w - 1 : clip.Right),
                    (int16_t)(ysrc + h - 1 < clip.Bottom ? ysrc + h - 1 : clip.Bottom)};
  SMALL_RECT dst = {p->origin.X, p->origin.Y, (int16_t)(p->origin.X + w - 1),
                    (int16_t)(p->origin.Y + h - 1)};
  if (dst.Left < clip.Left) {
    xsrc += clip.Left - dst.Left;
    w -= clip.Left - dst.Left;
    dst.Left = clip.Left;
  }
  if (dst.Top < clip.Top) {
    ysrc += clip.Top - dst.Top;
    h -= clip.Top - dst.Top;
    dst.Top = clip.Top;
  }
  if (dst.Right > clip.Right)
    w -= dst.Right - clip.Right;
  if (dst.Bottom > clip.Bottom)
    h -= dst.Bottom - clip.Bottom;
  if (w > 0 && h > 0) {
    if (ysrc < dst.Top)
      for (int y = h - 1; y >= 0; y--)
        memmove(&c->cells[(dst.Top + y) * width + dst.Left],
                &c->cells[(ysrc + y) * width + xsrc], (size_t)w * sizeof(CHAR_INFO));
    else
      for (int y = 0; y < h; y++)
        memmove(&c->cells[(dst.Top + y) * width + dst.Left],
                &c->cells[(ysrc + y) * width + xsrc], (size_t)w * sizeof(CHAR_INFO));
  }
  for (int y = src.Top; y <= src.Bottom; y++) {
    int left = src.Left, right = src.Right;
    if (dst.Top <= y && y <= dst.Bottom) {
      if (dst.Left <= src.Left && left < dst.Right + 1)
        left = dst.Right + 1;
      if (dst.Left >= src.Left && right > dst.Left - 1)
        right = dst.Left - 1;
    }
    for (int x = left; x <= right; x++)
      c->cells[y * width + x] = p->fill;
  }
  wc_view(c);
  return 0;
}
static uint32_t wc_dispatch(struct wr_server *s, uint32_t pid,
                        const struct w32r_request *a, const char *title,
                        const void *data, struct w32r_reply *r, uint8_t *out,
                        size_t cap) {
  if (s->secured)
    return 5; /* SYSTEM registry brokers never expose consoles */
  if (a->index < W32C_ALLOC || a->index > W32C_LAST)
    return 87;
  struct wr_console *c = wc_for_pid(s, pid);
  int desktop = a->index >= W32C_ENUM && a->index <= W32C_CLOSE;
  if (desktop) {
    if (!s->compat_writer_pid || pid != s->compat_writer_pid)
      return 5;
    c = s->consoles;
    unsigned n = 0;
    if (a->index == W32C_ENUM) {
      for (; c; c = c->next)
        if (!c->hidden && n++ == a->key)
          break;
      if (!c)
        return 259;
      r->key = c->state.id;
      r->type = c->state.revision;
      /* Private desktop enumeration: identify the process represented by
       * this desktop-owned console window, including after an owner exits. */
      for (unsigned m = 0; m < WR_LIVE; m++)
        if (c->members[m].pid) { r->disposition = c->members[m].pid; break; }
      return 0;
    }
    while (c && c->state.id != a->key)
      c = c->next;
  }
  if (a->index == W32C_ALLOC) {
    if (c)
      return 5;
    unsigned count = 0;
    for (c = s->consoles; c; c = c->next)
      count++;
    if (count >= 16 || s->next_console == 0xffffffffu)
      return 8;
    if (strlen(title) >= sizeof(c->state.title))
      return 87;
    c = calloc(1, sizeof(*c));
    if (!c)
      return 8;
    c->state.info =
        (CONSOLE_SCREEN_BUFFER_INFO){.dwSize = {80, 300},
                                     .wAttributes = 7,
                                     .srWindow = {0, 0, 79, 24},
                                     .dwMaximumWindowSize = {80, 25}};
    c->state.cursor = (CONSOLE_CURSOR_INFO){25, 1};
    c->state.font = 16;
    c->input_mode = 7 | ENABLE_INSERT_MODE;
    c->output_mode = 3;
    c->state.id = ++s->next_console;
    c->hidden = !!(a->flags & W32C_ALLOC_NO_WINDOW);
    c->active = W32C_OUTPUT_HANDLE;
    strcpy(c->state.title, title);
    c->cells = malloc(80 * 300 * sizeof(CHAR_INFO));
    if (!c->cells) {
      free(c);
      return 8;
    }
    for (unsigned i = 0; i < 80 * 300; i++)
      c->cells[i] = (CHAR_INFO){.Char.UnicodeChar = ' ', .Attributes = 7};
    wc_join(c, pid, 0);
    c->next = s->consoles;
    s->consoles = c;
  } else if (a->index == W32C_ATTACH) {
    if (c && a->key)
      return 5;
    if (!c) {
      uint32_t target = a->key;
      if (target == 0xffffffffu)
        target = s->console_parent ? s->console_parent(pid) : 0;
      c = target ? wc_for_pid(s, target) : NULL;
      if (!c)
        return 6;
      uint32_t e = wc_join(c, pid, 0);
      if (e)
        return e;
    }
  }
  if (!c)
    return a->index == W32C_FREE ? 0 : 6;
  struct wr_console_member *member = wc_member(c, pid);
  r->key = c->state.id;
  if (a->index == W32C_ALLOC || a->index == W32C_ATTACH) {
    r->type = c->input_mode;
    r->disposition = member->ignore;
    return 0;
  }
  if (a->index == W32C_FREE) {
    wc_exit(s, pid);
    return 0;
  }
  if (a->index == W32C_CHILD) {
    if (!a->key || !s->console_parent || s->console_parent(a->key) != pid)
      return 5;
    struct wr_console *prior = wc_for_pid(s, a->key);
    if (prior && prior != c)
      return 5;
    return wc_join(c, a->key, a->flags & 1);
  }
  int input = a->key == W32C_INPUT_HANDLE;
  if (!desktop && a->index != W32C_TITLE && a->index != W32C_GETTITLE &&
      a->index != W32C_CONTROL && a->index != W32C_NEWBUFFER &&
      !(input ? !(member->closed & 1u) : wc_buffer_open(c, member, a->key)))
    return 6;
  CONSOLE_SCREEN_BUFFER_INFO *i = &c->state.info;
  unsigned cells = (unsigned)i->dwSize.X * (unsigned)i->dwSize.Y;
  unsigned pos = (a->type & 65535u) + (a->type >> 16) * (unsigned)i->dwSize.X;
  switch (a->index) {
  case W32C_HANDLE_CLOSE:
    if (input || a->key == W32C_OUTPUT_HANDLE)
      member->closed |= input ? 1u : 2u;
    else if (a->key == c->active)
      c->active_closed = 1; /* destroyed when another buffer is activated */
    else {
      struct wc_buffer *b = wc_stored(c, a->key);
      free(b->cells);
      *b = (struct wc_buffer){0};
    }
    return 0;
  case W32C_NEWBUFFER: {
    uint32_t handle = 0, e = wc_new_buffer(c, &handle);
    if (!e)
      r->type = handle;
    return e;
  }
  case W32C_ACTIVATE:
    return input ? 6 : wc_activate(c, a->key);
  case W32C_SCROLL: {
    struct w32c_scroll v;
    if (input)
      return 6;
    if (a->data_bytes != sizeof(v))
      return 87;
    memcpy(&v, data, sizeof(v));
    return wc_scroll_output(c, &v);
  }
  case W32C_READOUT: {
    if (input)
      return 6;
    unsigned x = a->type & 65535u, y = a->type >> 16;
    if (a->flags == W32C_READ_CELLS) {
      unsigned width = a->access & 65535u, rows = a->access >> 16;
      if (!width || !rows || x >= (unsigned)i->dwSize.X || y >= (unsigned)i->dwSize.Y ||
          cap < sizeof(SMALL_RECT) + width * sizeof(CHAR_INFO))
        return 87;
      if (width > (unsigned)i->dwSize.X - x)
        width = (unsigned)i->dwSize.X - x;
      if (rows > (unsigned)i->dwSize.Y - y)
        rows = (unsigned)i->dwSize.Y - y;
      if (rows > (cap - sizeof(SMALL_RECT)) / (width * sizeof(CHAR_INFO)))
        rows = (unsigned)((cap - sizeof(SMALL_RECT)) / (width * sizeof(CHAR_INFO)));
      SMALL_RECT region = {(int16_t)x, (int16_t)y, (int16_t)(x + width - 1),
                           (int16_t)(y + rows - 1)};
      memcpy(out, &region, sizeof(region));
      for (unsigned row = 0; row < rows; row++)
        memcpy(out + sizeof(region) + row * width * sizeof(CHAR_INFO),
               &c->cells[(y + row) * (unsigned)i->dwSize.X + x], width * sizeof(CHAR_INFO));
      r->data_bytes = (uint32_t)(sizeof(region) + rows * width * sizeof(CHAR_INFO));
      return 0;
    }
    if (a->flags > W32C_READ_ATTR)
      return 87;
    if (x >= (unsigned)i->dwSize.X || y >= (unsigned)i->dwSize.Y)
      return 0; /* Wine read_output: nothing read, success */
    r->count = a->access < cells - pos ? a->access : cells - pos;
    if (r->count > cap / 2)
      r->count = (uint32_t)(cap / 2);
    for (unsigned n = 0; n < r->count; n++) {
      uint16_t value = a->flags == W32C_READ_ATTR ? c->cells[pos + n].Attributes
                                                  : c->cells[pos + n].Char.UnicodeChar;
      memcpy(out + n * 2, &value, 2);
    }
    r->data_bytes = r->count * 2;
    return 0;
  }
  case W32C_CONTROL:
    if (a->flags == 2) {
      member->ignore = !!a->type;
      return 0;
    }
    if (a->type)
      member->worker = a->type;
    if (a->flags == 1) {
      if (member->worker && s->session_notify)
        s->session_notify(pid, member->worker);
      return 0;
    }
    if (member->controls) {
      for (unsigned b = 0; b < 3; b++)
        if (member->controls & (1u << b)) {
          member->controls &= ~(1u << b);
          r->type = b;
          r->count = 1;
          break;
        }
    }
    return 0;
  case W32C_GETMODE:
    r->type = input ? c->input_mode : c->output_mode;
    return 0;
  case W32C_SETMODE:
    if (a->type & ~(input ? 0xffu : 3u))
      return 87;
    if (input) {
      if ((a->type & 4) && !(a->type & 2))
        return 87;
      c->input_mode = a->type;
    } else
      c->output_mode = a->type;
    return 0;
  case W32C_WRITE:
    if (input)
      return 6;
    if (a->data_bytes % 2)
      return 87;
    for (unsigned k = 0; k < a->data_bytes / 2; k++) {
      uint16_t ch;
      memcpy(&ch, (const uint8_t *)data + k * 2, 2);
      wc_put(c, ch);
    }
    r->count = a->data_bytes / 2;
    wc_view(c);
    return 0;
  case W32C_READ:
    if (!input)
      return 6;
    if (member->interrupted) {
      member->interrupted = member->reading = 0;
      return 995;
    }
    r->count = wc_read(c, (uint16_t *)out,
                       a->type < cap / 2 ? a->type : (unsigned)cap / 2);
    member->reading = !r->count && a->type;
    r->data_bytes = r->count * 2;
    return r->count || !a->type ? 0 : 232;
  case W32C_PEEK:
  case W32C_EVENTS:
    if (!input)
      return 6;
    r->count = a->type < c->queued ? a->type : c->queued;
    if (r->count > cap / sizeof(INPUT_RECORD))
      return 87;
    r->data_bytes = r->count * sizeof(INPUT_RECORD);
    memcpy(out, c->input, r->data_bytes);
    if (a->index == W32C_EVENTS) {
      c->queued -= r->count;
      memmove(c->input, c->input + r->count, c->queued * sizeof(INPUT_RECORD));
    }
    return r->count || a->index == W32C_PEEK ? 0 : 232;
  case W32C_INPUT:
    r->count = c->queued;
    return input ? 0 : 6;
  case W32C_FLUSH:
    if (!input)
      return 6;
    c->queued = c->line_length = c->line_cursor = c->ready = c->read_at = 0;
    c->editing = 0;
    return 0;
  case W32C_INFO:
    if (input)
      return 6;
    if (cap < sizeof(*i))
      return 87;
    memcpy(out, i, sizeof(*i));
    r->data_bytes = sizeof(*i);
    return 0;
  case W32C_CURSOR:
    if (input)
      return 6;
    if ((a->type & 65535u) >= (unsigned)i->dwSize.X ||
        (a->type >> 16) >= (unsigned)i->dwSize.Y)
      return 87;
    i->dwCursorPosition = (COORD){a->type & 65535u, a->type >> 16};
    wc_view(c);
    return 0;
  case W32C_CURSORINFO:
    if (input)
      return 6;
    if (a->data_bytes) {
      CONSOLE_CURSOR_INFO v;
      if (a->data_bytes != sizeof(v))
        return 87;
      memcpy(&v, data, sizeof(v));
      if (!v.dwSize || v.dwSize > 100)
        return 87;
      c->state.cursor = v;
      wc_view(c);
    }
    if (cap < sizeof(c->state.cursor))
      return 87;
    memcpy(out, &c->state.cursor, sizeof(c->state.cursor));
    r->data_bytes = sizeof(c->state.cursor);
    return 0;
  case W32C_ATTR:
    if (input)
      return 6;
    i->wAttributes = (uint16_t)a->type;
    wc_view(c);
    return 0;
  case W32C_LINEAR:
    if (input)
      return 6;
    if (a->data_bytes % 2 || (a->type & 65535u) >= (unsigned)i->dwSize.X ||
        (a->type >> 16) >= (unsigned)i->dwSize.Y || a->flags > 1)
      return 87;
    r->count = a->data_bytes / 2;
    if (r->count > cells - pos)
      r->count = cells - pos;
    for (unsigned n = 0; n < r->count; n++) {
      uint16_t value;
      memcpy(&value, (const uint8_t *)data + n * 2, 2);
      if (a->flags)
        c->cells[pos + n].Attributes = value;
      else
        c->cells[pos + n].Char.UnicodeChar = value;
    }
    wc_view(c);
    return 0;
  case W32C_FILLCHAR:
  case W32C_FILLATTR:
    if (input)
      return 6;
    if ((a->type & 65535u) >= (unsigned)i->dwSize.X ||
        (a->type >> 16) >= (unsigned)i->dwSize.Y)
      return 87;
    r->count = a->access < cells - pos ? a->access : cells - pos;
    for (unsigned n = 0; n < r->count; n++)
      if (a->index == W32C_FILLATTR)
        c->cells[pos + n].Attributes = (uint16_t)a->flags;
      else
        c->cells[pos + n].Char.UnicodeChar = (uint16_t)a->flags;
    wc_view(c);
    return 0;
  case W32C_RECT: {
    if (input)
      return 6;
    struct w32c_rect v;
    if (a->data_bytes < sizeof(v))
      return 87;
    memcpy(&v, data, sizeof(v));
    if (v.size.X <= 0 || v.size.Y <= 0 || v.origin.X < 0 || v.origin.Y < 0 ||
        v.origin.X >= v.size.X || v.origin.Y >= v.size.Y ||
        (uint32_t)v.size.X * (uint32_t)v.size.Y >
            (W32R_DATA - sizeof(v)) / sizeof(CHAR_INFO) ||
        a->data_bytes != sizeof(v) + (unsigned)v.size.X * (unsigned)v.size.Y *
                                         sizeof(CHAR_INFO))
      return 87;
    SMALL_RECT clipped = v.region;
    if (clipped.Left < 0)
      clipped.Left = 0;
    if (clipped.Top < 0)
      clipped.Top = 0;
    if (clipped.Right >= i->dwSize.X)
      clipped.Right = i->dwSize.X - 1;
    if (clipped.Bottom >= i->dwSize.Y)
      clipped.Bottom = i->dwSize.Y - 1;
    int right = v.region.Left + v.size.X - v.origin.X - 1,
        bottom = v.region.Top + v.size.Y - v.origin.Y - 1;
    if (clipped.Right > right)
      clipped.Right = right;
    if (clipped.Bottom > bottom)
      clipped.Bottom = bottom;
    if (clipped.Right < clipped.Left || clipped.Bottom < clipped.Top)
      clipped = (SMALL_RECT){0, 0, -1, -1};
    for (int y = clipped.Top; y <= clipped.Bottom; y++)
      for (int x = clipped.Left; x <= clipped.Right; x++) {
        unsigned src =
            (unsigned)(y - v.region.Top + v.origin.Y) * (unsigned)v.size.X +
            (unsigned)(x - v.region.Left + v.origin.X);
        memcpy(&c->cells[(unsigned)y * (unsigned)i->dwSize.X + (unsigned)x],
               (const uint8_t *)data + sizeof(v) + src * sizeof(CHAR_INFO),
               sizeof(CHAR_INFO));
      }
    if (cap < sizeof(clipped))
      return 87;
    memcpy(out, &clipped, sizeof(clipped));
    r->data_bytes = sizeof(clipped);
    wc_view(c);
    return 0;
  }
  case W32C_SIZE: {
    if (input || a->data_bytes != sizeof(COORD))
      return 87;
    COORD v;
    memcpy(&v, data, sizeof(v));
    return wc_resize(c, v);
  }
  case W32C_TITLE:
    if (strlen(title) >= sizeof(c->state.title))
      return 87;
    strcpy(c->state.title, title);
    wc_view(c);
    return 0;
  case W32C_GETTITLE:
    r->data_bytes = (uint32_t)strlen(c->state.title) + 1;
    if (r->data_bytes > cap)
      return 87;
    memcpy(out, c->state.title, r->data_bytes);
    return 0;
  case W32C_SNAPSHOT: {
    if (a->flags == c->state.revision)
      return 0;
    unsigned row = a->type == 0xffffffffu ? (unsigned)i->srWindow.Top : a->type;
    if (row > (unsigned)i->dwSize.Y - 25)
      row = (unsigned)i->dwSize.Y - 25;
    unsigned n = 25u * (unsigned)i->dwSize.X * sizeof(CHAR_INFO);
    if (cap < sizeof(c->state) + n)
      return 87;
    memcpy(out, &c->state, sizeof(c->state));
    memcpy(out + sizeof(c->state), c->cells + row * (unsigned)i->dwSize.X, n);
    r->data_bytes = sizeof(c->state) + n;
    return 0;
  }
  case W32C_INJECT: {
    if (a->data_bytes % sizeof(INPUT_RECORD))
      return 87;
    unsigned queued = 0;
    for (unsigned n = 0; n < a->data_bytes / sizeof(INPUT_RECORD); n++) {
      INPUT_RECORD e;
      memcpy(&e, (const uint8_t *)data + n * sizeof(e), sizeof(e));
      if (e.EventType != KEY_EVENT || !e.Event.KeyEvent.wRepeatCount)
        return 87;
      if (wc_control_event(c, &e.Event.KeyEvent) < 0)
        queued++;
    }
    if (queued > W32C_QUEUE - c->queued)
      return 8;
    for (unsigned n = 0; n < a->data_bytes / sizeof(INPUT_RECORD); n++) {
      INPUT_RECORD e;
      memcpy(&e, (const uint8_t *)data + n * sizeof(e), sizeof(e));
      int event = wc_control_event(c, &e.Event.KeyEvent);
      if (event >= 0) {
        for (unsigned m = 0; m < WR_LIVE; m++)
          if (c->members[m].pid && (event || !c->members[m].ignore)) {
            c->members[m].controls |= 1u << event;
            if (c->members[m].reading)
              c->members[m].interrupted = 1;
          }
        c->editing = 0;
        c->line_length = c->line_cursor = c->ready = c->read_at = 0;
      } else
        c->input[c->queued++] = e;
    }
    return 0;
  }
  case W32C_PROPERTIES: {
    COORD size = {(int16_t)(a->type & 65535u), (int16_t)(a->type >> 16)};
    if (a->flags != 12 && a->flags != 16 && a->flags != 20)
      return 87;
    uint32_t e = wc_resize(c, size);
    if (!e)
      c->state.font = a->flags;
    return e;
  }
  case W32C_CLOSE:
    for (unsigned m = 0; m < WR_LIVE; m++)
      if (c->members[m].pid)
        c->members[m].controls |= 1u << 2;
    return 0;
  default:
    return 87;
  }
}

/* The server is single threaded: enrollment, mutation and notification are
 * ordered before the next wait. A worker latch coalesces input bursts. */
static uint32_t wc_call(struct wr_server *s, uint32_t pid,
                        const struct w32r_request *a, const char *title,
                        const void *data, struct w32r_reply *r, uint8_t *out,
                        size_t cap) {
  struct wr_console *before = wc_for_pid(s, pid);
  uint32_t revision = before ? before->state.revision : 0;
  uint32_t queued = before ? before->queued : 0;
  /* Output data operations on an inactive screen buffer run on that buffer:
   * exchange it with the active one around the call. */
  struct wc_buffer *swap = NULL;
  int data_op = a->index == W32C_WRITE || a->index == W32C_GETMODE ||
                a->index == W32C_SETMODE || (a->index >= W32C_INFO && a->index <= W32C_SIZE) ||
                a->index == W32C_CURSORINFO || a->index == W32C_LINEAR ||
                a->index == W32C_READOUT || a->index == W32C_SCROLL;
  if (before && data_op && W32C_IS_BUFFER_HANDLE(a->key) && a->key != before->active) {
    swap = wc_stored(before, a->key);
    if (swap)
      wc_exchange(before, swap);
  } else if (before && data_op && a->key == W32C_OUTPUT_HANDLE &&
             before->active != W32C_OUTPUT_HANDLE) {
    swap = wc_stored(before, W32C_OUTPUT_HANDLE);
    if (swap)
      wc_exchange(before, swap);
  }
  /* The line editor's anchor belongs to the active buffer, where input
   * echoes; scrolling or resizing an inactive buffer must not move it. */
  COORD home = before ? before->line_home : (COORD){0, 0};
  uint32_t e = wc_dispatch(s, pid, a, title, data, r, out, cap);
  if (swap) {
    wc_exchange(before, swap);
    before->line_home = home;
  }
  struct wr_console *c = wc_for_pid(s, pid);
  int changed = c && (!before || c->state.revision != revision || c->queued != queued);
  int input = !e && (a->index == W32C_INJECT || a->index == W32C_CLOSE ||
              a->index == W32C_SETMODE || a->index == W32C_HANDLE_CLOSE ||
              a->index == W32C_FLUSH);
  if (input) {
    if (pid == s->compat_writer_pid) {
      c = s->consoles;
      while (c && c->state.id != a->key) c = c->next;
    }
    if (c && s->session_notify)
      for (unsigned i = 0; i < WR_LIVE; i++)
        if (c->members[i].worker)
          s->session_notify(c->members[i].pid, c->members[i].worker);
  }
  if (s->console_notify && (changed || input || (!e &&
      (a->index == W32C_CHILD || a->index == W32C_PROPERTIES))))
    s->console_notify();
  return e;
}
