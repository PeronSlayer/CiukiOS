/* Desktop-owned console presentation; included once in shell.c.
 * SPDX-License-Identifier: MIT */
#include "../libdeskui/clipboard.h"
#include "../w32srv/console_protocol.h"
#include "input_vk.h"
#include "desk_tr.h"   /* fx-l10n */
extern uint32_t desk_w32_exchange(const void *, uint32_t, void *, uint32_t,
                                  uint32_t *) __attribute__((weak));
extern int desk_w32_console_ready(void) __attribute__((weak));
extern int du_system_clipboard_text_set(const char *, size_t)
    __attribute__((weak));
extern const char *du_system_clipboard_text_get(void) __attribute__((weak));
struct desk_console_view {
  struct w32c_state state;
  CHAR_INFO cells[W32C_MAX_WIDTH * W32C_ROWS];
  uint32_t top, revision;
  int follow, mark, selecting, selected, x0, y0, x1, y1, properties,
      swallow_key;
  char notice[128];
  char *paste;
  unsigned paste_at;
};
static uint32_t dc_rpc(unsigned action, uint32_t id, uint32_t type,
                       uint32_t flags, const void *data, uint32_t bytes,
                       void *output, uint32_t cap, struct w32r_reply *reply) {
  if (!desk_w32_exchange)
    return 1062;
  uint8_t input[sizeof(struct w32r_request) + 2 + 32 * sizeof(INPUT_RECORD)] = {
      0};
  struct w32r_reply small_response;
  if (bytes > sizeof(input) - sizeof(struct w32r_request) - 2 ||
      cap > W32R_DATA)
    return 87;
  size_t size = sizeof(struct w32r_request) + 2 + bytes;
  uint8_t *out =
      cap ? malloc(sizeof(*reply) + cap) : (uint8_t *)&small_response;
  if (!out)
    return 8;
  struct w32r_request a = {.version = 1,
                           .op = W32C_OP,
                           .index = action,
                           .key = id,
                           .type = type,
                           .flags = flags,
                           .path_bytes = 1,
                           .name_bytes = 1,
                           .data_bytes = bytes};
  memcpy(input, &a, sizeof(a));
  if (bytes)
    memcpy(input + sizeof(a) + 2, data, bytes);
  uint32_t used = 0, e = desk_w32_exchange(input, (uint32_t)size, out,
                                           sizeof(*reply) + cap, &used);
  if (!e) {
    if (used < sizeof(*reply))
      e = 13;
    else {
      memcpy(reply, out, sizeof(*reply));
      if (reply->version != 1 || reply->data_bytes > cap ||
          used != sizeof(*reply) + reply->data_bytes)
        e = 13;
      else if (reply->error)
        e = reply->error;
      else if (reply->data_bytes)
        memcpy(output, out + sizeof(*reply), reply->data_bytes);
    }
  }
  if (cap)
    free(out);
  return e;
}
static uint32_t dc_simple(unsigned action, uint32_t id, uint32_t type,
                          uint32_t flags, const void *data, uint32_t bytes) {
  struct w32r_reply r;
  return dc_rpc(action, id, type, flags, data, bytes, NULL, 0, &r);
}
static void dc_notice(struct desk_console_view *v, const char *text) {
  snprintf(v->notice, sizeof(v->notice), "%s", text);
}
static void dc_geometry(struct desktop *d, int index) {
  struct desk_client *c = &d->clients[index];
  struct desk_console_view *v = c->console_view;
  unsigned height = v->state.font ? v->state.font : 16, width = height / 2;
  damage(d, desk_outer(c));
  c->info.width = 80 * width;
  c->info.height = 25 * height + 48;
  c->frame.w = desk_frame(c->info.width, c->info.height, 0, 0).w;
  c->frame.h = desk_frame(c->info.width, c->info.height, 0, 0).h;
  damage(d, desk_outer(c));
}
static void dc_release(struct desktop *d, int index) {
  struct desk_console_view *v = d->clients[index].console_view;
  if (v) {
    dc_simple(W32C_CLOSE, v->state.id, 0, 0, NULL, 0);
    free(v->paste);
    free(v);
    d->clients[index].console_view = NULL;
  }
}
static void dc_paste_start(struct desk_console_view *v) {
  const char *text =
      du_system_clipboard_text_get ? du_system_clipboard_text_get() : NULL;
  if (!text) {
    dc_notice(v, DESK_TR(N_("The clipboard has no text.")));
    return;
  }
  size_t n = 0;
  while (n < 32769 && text[n])
    n++;
  if (n > 32768) {
    dc_notice(v, DESK_TR(N_("The clipboard text exceeds 32768 bytes.")));
    return;
  }
  char *copy = malloc(n + 1);
  if (!copy) {
    dc_notice(v, DESK_TR(N_("Not enough memory to paste.")));
    return;
  }
  memcpy(copy, text, n + 1);
  free(v->paste);
  v->paste = copy;
  v->paste_at = 0;
  dc_notice(v, DESK_TR(N_("Pasting text...")));
}
static void dc_paste_tick(struct desk_console_view *v) {
  if (!v->paste || v->mark || v->properties)
    return;
  INPUT_RECORD keys[32];
  unsigned count = 0, at = v->paste_at;
  while (v->paste[at] && count < 32) {
    size_t used = 0;
    unsigned ch = desk_utf8_decode(v->paste + at, &used);
    if (!used)
      break;
    at += (unsigned)used;
    if (ch == '\r' && v->paste[at] == '\n')
      at++;
    if (ch == '\n')
      ch = '\r';
    if (ch > 65535)
      ch = '?';
    keys[count++] = (INPUT_RECORD){
        .EventType = KEY_EVENT,
        .Event.KeyEvent = {.bKeyDown = 1,
                           .wRepeatCount = 1,
                           .wVirtualKeyCode = ch == '\r' ? 13 : 0,
                           .uChar.UnicodeChar = (uint16_t)ch}};
  }
  if (count) {
    uint32_t e =
        dc_simple(W32C_INJECT, v->state.id, 0, 0, keys, count * sizeof(*keys));
    if (e) {
      if (e != 8)
        dc_notice(v, DESK_TR(N_("Paste failed.")));
      return;
    }
  }
  v->paste_at = at;
  if (!v->paste[at]) {
    free(v->paste);
    v->paste = NULL;
    dc_notice(v, DESK_TR(N_("Paste completed.")));
  }
}
void desk_console_poll(struct desktop *d) {
  /* Console enumeration has no launch token until its first snapshot. Keep
   * server-side consoles pending while an exclusive session owns display. */
  if (d->sh.lowres.memory.fullscreen || d->v3_lease_state)
    return;
  int changed=desk_w32_console_ready ? desk_w32_console_ready() : 0;
  if (!changed && !d->console_dirty)
    return;
  d->console_dirty = 0;
  uint32_t ids[16], revisions[16], pids[16];
  unsigned count = 0;
  for (; count < 16; count++) {
    struct w32r_reply r = {0};
    uint32_t e = dc_rpc(W32C_ENUM, count, 0, 0, NULL, 0, NULL, 0, &r);
    if (e == 259)
      break;
    if (e)
      return;
    ids[count] = r.key;
    revisions[count] = r.type;
    pids[count] = r.disposition;
  }
  for (int i = 0; i < DESK_CLIENTS; i++)
    if (d->clients[i].console_view) {
      struct desk_console_view *v = d->clients[i].console_view;
      unsigned k = 0;
      while (k < count && ids[k] != v->state.id)
        k++;
      if (k == count) {
        free(v->paste);
        free(v);
        d->clients[i].console_view = NULL;
        desk_drop_client(d, i);
      }
    }
  for (unsigned k = 0; k < count; k++) {
    int index = 0;
    while (index < DESK_CLIENTS &&
           (!d->clients[index].console_view ||
            ((struct desk_console_view *)d->clients[index].console_view)
                    ->state.id != ids[k]))
      index++;
    if (index == DESK_CLIENTS) {
      struct desk_console_view *v = calloc(1, sizeof(*v));
      if (!v)
        return;
      v->state.id = ids[k];
      v->state.font = 16;
      v->follow = 1;
      v->revision = ~0u;
      index = desk_internal_open(d, DESK_INTERNAL_CONSOLE);
      if (index < 0) {
        free(v);
        return;
      }
      d->clients[index].console_view = v;
      dc_geometry(d, index);
    }
    struct desk_console_view *v = d->clients[index].console_view;
    d->clients[index].pid = pids[k];
    if (v->mark || v->revision == revisions[k]) {
      dc_paste_tick(v);
      continue;
    }
    /* About 16 KiB: on the heap, the target's frame limit is 4 KiB. */
    enum { DC_SNAPSHOT_BYTES = sizeof(struct w32c_state) +
                               W32C_MAX_WIDTH * 25 * sizeof(CHAR_INFO) };
    uint8_t *output = malloc(DC_SNAPSHOT_BYTES);
    if (!output)
      return;
    struct w32r_reply r = {0};
    if (!dc_rpc(W32C_SNAPSHOT, ids[k], v->follow ? ~0u : v->top, v->revision,
                NULL, 0, output, DC_SNAPSHOT_BYTES, &r) &&
        r.data_bytes) {
      struct w32c_state state;
      if (r.data_bytes >= sizeof(state))
        memcpy(&state, output, sizeof(state));
      if (r.data_bytes < sizeof(state) || state.info.dwSize.X < 80 ||
          state.info.dwSize.X > (int)W32C_MAX_WIDTH ||
          state.info.dwSize.Y < 25 ||
          r.data_bytes != sizeof(state) + (unsigned)state.info.dwSize.X * 25 *
                                              sizeof(CHAR_INFO)) {
        free(output);
        continue;
      }
      unsigned old_font = v->state.font;
      if(d->focus==index && (v->state.info.dwCursorPosition.X!=state.info.dwCursorPosition.X ||
          v->state.info.dwCursorPosition.Y!=state.info.dwCursorPosition.Y)) {
        d->shell_caret_hidden=0;d->shell_caret_next=0;
      }
      v->state = state;
      v->revision = state.revision;
      if (v->follow)
        v->top = (unsigned)state.info.srWindow.Top;
      memcpy(v->cells, output + sizeof(state), r.data_bytes - sizeof(state));
      snprintf(d->clients[index].title, sizeof(d->clients[index].title), "%.*s",
               (int)sizeof(d->clients[index].title) - 1, state.title);
      if (old_font != state.font)
        dc_geometry(d, index);
      damage(d, desk_outer(&d->clients[index]));
    }
    free(output);
    dc_paste_tick(v);
  }
}
static uint32_t dc_colour(unsigned n) {
  static const uint32_t colours[16] = {0,        0x0000aa, 0x00aa00, 0x00aaaa,
                                       0xaa0000, 0xaa00aa, 0xaa5500, 0xaaaaaa,
                                       0x555555, 0x5555ff, 0x55ff55, 0x55ffff,
                                       0xff5555, 0xff55ff, 0xffff55, 0xffffff};
  return colours[n & 15];
}
static int dc_selected(const struct desk_console_view *v, int x, int y) {
  int x0 = v->x0 < v->x1 ? v->x0 : v->x1, x1 = v->x0 > v->x1 ? v->x0 : v->x1;
  int y0 = v->y0 < v->y1 ? v->y0 : v->y1, y1 = v->y0 > v->y1 ? v->y0 : v->y1;
  return v->selected && x >= x0 && x <= x1 && y >= y0 && y <= y1;
}
static void dc_copy(struct desk_console_view *v) {
  if (!v->selected) {
    dc_notice(v, DESK_TR(N_("Choose Mark, then select text.")));
    return;
  }
  unsigned at = 0;
  int x0 = v->x0 < v->x1 ? v->x0 : v->x1, x1 = v->x0 > v->x1 ? v->x0 : v->x1;
  int y0 = v->y0 < v->y1 ? v->y0 : v->y1, y1 = v->y0 > v->y1 ? v->y0 : v->y1;
  /* Up to three UTF-8 bytes per cell and CR LF per row, on the heap. */
  char *text = malloc((size_t)(x1 - x0 + 1) * 3 * (size_t)(y1 - y0 + 1) +
                      2 * (size_t)(y1 - y0) + 1);
  if (!text) {
    dc_notice(v, DESK_TR(N_("Copy failed.")));
    return;
  }
  for (int y = y0; y <= y1; y++) {
    for (int x = x0; x <= x1; x++) {
      unsigned ch = v->cells[y * (unsigned)v->state.info.dwSize.X + x +
                             (unsigned)v->state.info.srWindow.Left]
                        .Char.UnicodeChar;
      at +=
          ciuki_input_utf8(ch >= 0xd800 && ch <= 0xdfff ? '?' : ch, text + at);
    }
    if (y < y1) {
      text[at++] = '\r';
      text[at++] = '\n';
    }
  }
  text[at] = 0;
  int error =
      !du_system_clipboard_text_set || du_system_clipboard_text_set(text, at);
  free(text);
  dc_notice(v, error ? DESK_TR(N_("Copy failed.")) : DESK_TR(N_("Text copied.")));
  if (!error)
    v->mark = v->selecting = v->selected = 0;
}
static struct desk_box dc_caret(struct desktop *d,int index)
{
  struct desk_console_view *v=d->clients[index].console_view;
  if(!v || d->focus!=index || !v->state.cursor.bVisible || v->mark || v->properties)return (struct desk_box){0};
  int h=(int)v->state.font,w=h/2;
  int x=v->state.info.dwCursorPosition.X-v->state.info.srWindow.Left;
  int y=v->state.info.dwCursorPosition.Y-(int)v->top;
  if(x<0 || x>=80 || y<0 || y>=25)return (struct desk_box){0};
  int height=(h*(int)v->state.cursor.dwSize+99)/100;
  if(height<1)height=1;
  if(height>h)height=h;
  struct desk_box body=desk_content(&d->clients[index]);
  return (struct desk_box){body.x+x*w,body.y+28+(y+1)*h-height,w,height};
}
static void dc_paint(struct desktop *d, int index, struct du_canvas *canvas,
                     struct desk_box body) {
  (void)d;
  struct desk_console_view *v = d->clients[index].console_view;
  if (!v)
    return;
  int h = (int)v->state.font, w = h / 2;
  du_fill(canvas, R(body), 0);
  du_fill(canvas, (struct du_rect){body.x, body.y, body.w, 28}, SH_FACE);
  /* fx-l10n: each command sits in its click zone (dc_click); English keeps
   * its original one-line rendering. */
  static const char *const bar[] = {N_("Mark"), N_("Copy"), N_("Paste"), N_("Properties"), N_("Up"), N_("Down"), N_("Live")};
  static const int zone[] = {0, 54, 110, 172, 270, 310, 365};
  if (ciuki_intl_language() == CIUKI_LANG_EN)
    du_text(canvas, body.x + 8, body.y + 6,
            "Mark    Copy    Paste    Properties    Up    Down    Live", SH_INK);   /* l10n-ignore: English layout */
  else
    for (unsigned k = 0; k < 7; k++)
      du_text(canvas, body.x + zone[k] + 8, body.y + 6, DESK_TR(bar[k]), SH_INK);
  unsigned columns = (unsigned)v->state.info.dwSize.X;
  if (columns < 80)
    return;
  for (int y = 0; y < 25; y++)
    for (int x = 0; x < 80; x++) {
      CHAR_INFO cell =
          v->cells[y * columns + x + (unsigned)v->state.info.srWindow.Left];
      unsigned attr = cell.Attributes;
      uint32_t fg = dc_colour(attr), bg = dc_colour(attr >> 4);
      if (dc_selected(v, x, y)) {
        uint32_t c = fg;
        fg = bg;
        bg = c;
      }
      int px = body.x + x * w, py = body.y + 28 + y * h;
      du_fill(canvas, (struct du_rect){px, py, w, h}, bg);
      char text[5];
      unsigned ch = cell.Char.UnicodeChar;
      if (!ch)
        ch = ' ';
      if (ch >= 0xd800 && ch <= 0xdfff)
        ch = '?';
      text[ciuki_input_utf8(ch, text)] = 0;
      uint32_t glyph[8 * 16];
      for (unsigned n = 0; n < 128; n++)
        glyph[n] = bg;
      struct du_canvas g = {glyph, 8, 16, {0, 0, 8, 16}};
      du_text_font(&g, DESK_FONT_MONO, 0, 0, text, fg);
      for (int dy = 0; dy < h; dy++)
        for (int dx = 0; dx < w; dx++)
          if (px + dx >= canvas->clip.x &&
              px + dx < canvas->clip.x + canvas->clip.w &&
              py + dy >= canvas->clip.y &&
              py + dy < canvas->clip.y + canvas->clip.h && px + dx >= 0 &&
              px + dx < canvas->width && py + dy >= 0 &&
              py + dy < canvas->height)
            canvas->pixels[(py + dy) * canvas->width + px + dx] =
                glyph[(dy * 16 / h) * 8 + dx * 8 / w];
    }
  if(!d->shell_caret_hidden) {
    struct desk_box r=dc_caret(d,index);
    du_fill(canvas,(struct du_rect){r.x,r.y,r.w,r.h},dc_colour(v->state.info.wAttributes));
  }
  du_fill(canvas, (struct du_rect){body.x, body.y + body.h - 20, body.w, 20},
          SH_FACE);
  du_text(canvas, body.x + 4, body.y + body.h - 17, v->notice, SH_INK);
  if (v->properties) {
    du_fill(canvas, (struct du_rect){body.x + 24, body.y + 60, 420, 118},
            SH_FACE);
    du_edge(canvas, (struct du_rect){body.x + 24, body.y + 60, 420, 118},
            DU_RAISED);
    char label[100];
    snprintf(label, sizeof(label), DESK_TR(N_("Properties: font %u px, buffer %d x %d")),
             v->state.font, v->state.info.dwSize.X, v->state.info.dwSize.Y);
    du_text(canvas, body.x + 36, body.y + 74, label, SH_INK);
    du_text(canvas, body.x + 36, body.y + 103,
            DESK_TR(N_("Font: 12 / 16 / 20       Buffer: 300 / 1000 / 2000")), SH_INK);
    du_text(canvas, body.x + 36, body.y + 134,
            DESK_TR(N_("Click Font or Buffer to change. Enter / Esc: Done")), SH_INK);
  }
}
static int dc_click(struct desktop *d, int index, int x, int y) {
  struct desk_console_view *v = d->clients[index].console_view;
  if (!v)
    return 1;
  struct desk_box b = desk_content(&d->clients[index]);
  x -= b.x;
  y -= b.y;
  if (v->properties) {
    if (y >= 95 && y < 125) {
      unsigned font = v->state.font, rows = (unsigned)v->state.info.dwSize.Y;
      if (x < 220)
        font = font == 12 ? 16 : font == 16 ? 20 : 12;
      else
        rows = rows == 300 ? 1000 : rows == 1000 ? 2000 : 300;
      if (dc_simple(W32C_PROPERTIES, v->state.id, 80u | (rows << 16), font,
                    NULL, 0))
        dc_notice(v, DESK_TR(N_("Cannot apply console properties.")));
      v->revision = ~0u;
      d->console_dirty = 1;
      desk_console_poll(d);
    }
  } else if (y < 28) {
    if (x < 54) {
      v->mark = 1;
      v->selected = v->selecting = 0;
      dc_notice(v, DESK_TR(N_("Drag across text, then choose Copy or press Enter.")));
    } else if (x < 110)
      dc_copy(v);
    else if (x < 172) {
      v->mark = v->selecting = v->selected = 0;
      dc_paste_start(v);
    } else if (x < 270)
      v->properties = 1;
    else if (x < 310) {
      v->follow = 0;
      v->top = v->top > 25 ? v->top - 25 : 0;
      v->revision = ~0u;
    } else if (x < 365) {
      v->follow = 0;
      unsigned max = (unsigned)v->state.info.dwSize.Y - 25;
      v->top = v->top + 25 < max ? v->top + 25 : max;
      v->revision = ~0u;
    } else {
      v->follow = 1;
      v->revision = ~0u;
    }
  } else if (v->mark) {
    int cx = x / ((int)v->state.font / 2), cy = (y - 28) / (int)v->state.font;
    if (cx >= 0 && cx < 80 && cy >= 0 && cy < 25) {
      v->x0 = v->x1 = cx;
      v->y0 = v->y1 = cy;
      v->selected = v->selecting = 1;
    }
  }
  d->console_dirty = 1;
  damage(d, desk_outer(&d->clients[index]));
  return 1;
}
int desk_console_pointer(struct desktop *d) {
  if (d->focus < 0)
    return 0;
  int index = d->focus;
  struct desk_console_view *v = d->clients[index].console_view;
  if (!v || !v->selecting)
    return 0;
  struct desk_box b = desk_content(&d->clients[index]);
  int x = (d->mouse_x - b.x) / ((int)v->state.font / 2),
      y = (d->mouse_y - b.y - 28) / (int)v->state.font;
  if (x < 0)
    x = 0;
  if (x > 79)
    x = 79;
  if (y < 0)
    y = 0;
  if (y > 24)
    y = 24;
  v->x1 = x;
  v->y1 = y;
  if (!(d->buttons & 1))
    v->selecting = 0;
  damage(d, desk_outer(&d->clients[index]));
  return 1;
}
static int dc_key(struct desktop *d, int index, int code, int value) {
  if(value) {d->shell_caret_hidden=0;d->shell_caret_next=0;}
  struct desk_console_view *v = d->clients[index].console_view;
  if (!v)
    return 1;
  if (code >= 0 && code <= 0x200)
    d->keys[code] = (uint8_t)(value != 0);
  if (!value && v->swallow_key && v->swallow_key == code) {
    v->swallow_key = 0;
    return 1;
  }
  if ((d->sh.modifiers & DU_ALT) && code == DU_KEY_ENTER) {
    if (value) {
      v->swallow_key = code;
      dc_notice(v, DESK_TR(N_("Full screen is unavailable. This console stays windowed.")));
      damage(d, desk_outer(&d->clients[index]));
    }
    return 1;
  }
  if (v->properties || v->mark) {
    if (value && (code == DU_KEY_ESC || code == DU_KEY_ENTER)) {
      v->swallow_key = code;
      if (v->mark && code == DU_KEY_ENTER) {
        dc_copy(v);
        if (v->mark)
          return 1;
      }
      v->properties = v->mark = v->selecting = v->selected = 0;
      d->console_dirty = 1;
      damage(d, desk_outer(&d->clients[index]));
    }
    return 1;
  }
  unsigned ch = d->sh.text_insert ? d->sh.text_insert : ciuki_keymap_char(d->sh.cfg.keyboard, (unsigned)code,
                                  keymap_mods(d) |
                                      (d->text_caps ? CIUKI_KEYMAP_CAPS : 0));
  unsigned vk = ciuki_input_vk((unsigned)d->sh.cfg.keyboard, (unsigned)code);
  if (code == DU_KEY_ENTER || code == 0x11c)
    ch = '\r';
  else if (code == DU_KEY_BACKSPACE)
    ch = '\b';
  else if (code == DU_KEY_TAB)
    ch = '\t';
  else if (code == DU_KEY_ESC)
    ch = 27;
  if (code == CIUKI_KEY_PAUSE && (d->sh.modifiers & DU_CTRL))
    vk = 3;
  unsigned control = (d->keys[0x1d] ? 8u : 0u) | (d->keys[0x11d] ? 4u : 0u) |
                     (d->keys[0x38] ? 2u : 0u) | (d->keys[0x138] ? 1u : 0u);
  if (!(control & 12) && (d->sh.modifiers & DU_CTRL))
    control |= 8;
  if (!(control & 3) && (d->sh.modifiers & DU_ALT))
    control |= 2;
  if ((control & 12) && vk >= 'A' && vk <= 'Z')
    ch = vk - 'A' + 1;
  INPUT_RECORD record = {
      .EventType = KEY_EVENT,
      .Event.KeyEvent = {.bKeyDown = !!value,
                         .wRepeatCount = 1,
                         .wVirtualKeyCode = (uint16_t)vk,
                         .wVirtualScanCode = (uint16_t)(code & 255),
                         .uChar.UnicodeChar = (uint16_t)(ch > 65535 ? 0 : ch),
                         .dwControlKeyState =
                             control | (d->sh.modifiers & DU_SHIFT ? 16u : 0u) |
                             (code & 0x100 ? 256u : 0u) |
                             (d->text_caps ? 128u : 0u)}};
  if (dc_simple(W32C_INJECT, v->state.id, 0, 0, &record, sizeof(record)))
    dc_notice(v, DESK_TR(N_("The console input queue is full.")));
  return 1;
}
