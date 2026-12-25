/* SPDX-License-Identifier: LGPL-2.1-or-later */
#include "../../../apps/desktop/input_text.h"
#include "internal.h"
#include <w32/controls.h>
#include <w32/services.h>
extern HANDLE W32API GetModuleHandleA(const char *);
/* fx-usbhid: the process image's MajorSubsystemVersion (kernel32
 * GetProcessVersion reads the same optional-header field). */
static unsigned image_subsystem_major(void) {
  static int cached = -1;
  if (cached < 0) {
    const uint8_t *base = (const uint8_t *)GetModuleHandleA(0);
    uint32_t nt = 0;
    uint16_t major = 0;
    if (base) {
      w32_copy(&nt, base + 60, 4);
      w32_copy(&major, base + nt + 24 + 48, 2);
    }
    cached = major;
  }
  return (unsigned)cached;
}
static uint8_t async_keys[256], lock_keys[256], key_vks[0x201];
UINT u32_pointer_changing;

static HWND click_window;
static UINT click_button;
static DWORD click_time;
static POINT click_pos;
static UINT help_swallow; /* G15: buttons whose release belongs to a What's This? click */
static RECT clip;
static BOOL clipped;
static HWND clip_window;
HWND u32_input_exclusive;
static HWND relative_window;
static BOOL pointer_request(HWND, BOOL);
/* fx-deskfocus round 3 (lead decision 1): the capture belongs to a thread
 * input. u32_capture holds the capture of the input that has the foreground;
 * a SetCapture from a thread whose input does not is accepted and waits in
 * that thread (dormant_capture) until its input is activated, as Wine keeps
 * shared->capture in the calling thread's input whether or not it is the
 * foreground one (server/queue.c set_capture_window; the request is refused
 * only for a window of another thread input, check_queue_input_window) and
 * honours it for hardware messages through the input of the window they are
 * for (find_hardware_message_window: the foreground input or the one under
 * the cursor). Microsoft SetCapture: "Only the foreground window can capture
 * the mouse. When a background window attempts to do so, the window receives
 * messages only for mouse events that occur when the cursor hot spot is
 * within the visible portion of the window." */
static BOOL thread_input_same(struct u32_thread *a, struct u32_thread *b) {
  return a && b && (a == b || a->input == b->input);
}
static struct u32_thread *dormant_holder(struct u32_thread *t) {
  for (UINT i = 0; t && i < U32_THREADS; i++) {
    struct u32_thread *o = u32_thread_slot(i);
    if (o && o->dormant_capture && thread_input_same(o, t))
      return o;
  }
  return 0;
}
HWND u32_capture_of(struct u32_thread *t) {
  struct u32_window *w = u32_window(u32_capture);
  if (t && w && (w->tid == t->id || u32_input_attached(w->tid, t->id)))
    return u32_capture;
  struct u32_thread *o = dormant_holder(t);
  return o && u32_window(o->dormant_capture) ? o->dormant_capture : 0;
}
/* The calling thread's input is not the foreground one: a foreground window
 * of this process belongs to a thread that does not share its input. Without a
 * known foreground window (the process is not active, or no activation event
 * has arrived) nothing is held back, as before. */
static BOOL input_in_background(struct u32_thread *t) {
  struct u32_window *f = u32_window(u32_foreground);
  return t && f && f->tid != t->id && !u32_input_attached(f->tid, t->id);
}
/* The capture an event delivered to ROOT is subject to: that of ROOT's thread
 * input (the desktop routes a captured event to the holder's window, and a
 * hit over another input's window is that input's own message). */
static BOOL input_visible(HWND h) {
  struct u32_window *w=u32_window(h),*root=u32_root(w);
  return w && root && IsWindowVisible(h) && !IsIconic(h) && !IsIconic(root->handle);
}
static HWND capture_for(struct u32_window *root) {
  struct u32_window *c = u32_window(u32_capture);
  if (!c || !input_visible(c->handle))
    return 0;
  if (!root || c->tid == root->tid || u32_input_attached(c->tid, root->tid))
    return u32_capture;
  struct u32_thread *rt = u32_existing_thread(root->tid);
  return rt && input_visible(rt->dormant_capture) ? rt->dormant_capture : 0;
}
int16_t W32API GetKeyState(int key) {
  U32_GUARD;
  struct u32_thread *t = u32_thread();
  if (!t || key < 0 || key > 255)
    return 0;
  u32_input_current(t);   /* fx-q3load */
  return (t->input->keys[key] & 128 ? 0x8000 : 0) | (t->input->keys[key] & 1);
}
int16_t W32API GetAsyncKeyState(int key) {
  U32_GUARD;
  if (key < 0 || key > 255)
    return 0;
  uint8_t v = async_keys[key];
  async_keys[key] &= 128;
  return (v & 128 ? 0x8000 : 0) | (v & 1);
}
BOOL W32API GetKeyboardState(uint8_t *keys) {
  U32_GUARD;
  struct u32_thread *t = u32_thread();
  if (!t || !keys)
    return u32_fail(87);
  u32_input_current(t);   /* fx-q3load */
  w32_copy(keys, t->input->keys, 256);
  return 1;
}
BOOL W32API SetKeyboardState(const uint8_t *keys) {
  U32_GUARD;
  struct u32_thread *t = u32_thread();
  if (!t || !keys)
    return u32_fail(87);
  w32_copy(t->input->keys, keys, 256);
  u32_shared_input_set(t,CIUKI_USER_INPUT_KEYS);
  return 1;
}
static void clear_input(BOOL keyboard) {
  if (keyboard) {
    w32_fill(async_keys, 0, 256);
    w32_fill(lock_keys, 0, 256);
    w32_fill(key_vks, 0, sizeof(key_vks));
  }
  HWND captured = u32_capture;
  BOOL had_clip = clipped;
  u32_capture = 0;
  clipped = 0;
  clip_window = 0;
  if (keyboard) {
    u32_clear_thread_input();
    u32_input_reset();
  }
  if (captured || had_clip)
    pointer_request(u32_foreground ? u32_foreground : captured, 0);
  if (captured)
    SendMessageA(captured, WM_CAPTURECHANGED, 0, 0);
  click_window = 0;
}
void u32_clear_input(void) {
  clear_input(1);
}
UINT W32API GetDoubleClickTime(void) {
  U32_GUARD;
  u32_input_refresh();return u32_input_value(DESK_INPUT_DOUBLE_CLICK);
}
BOOL W32API SetDoubleClickTime(UINT t) {
  U32_GUARD;
  return u32_input_setting(DESK_INPUT_DOUBLE_CLICK,t ? (t>5000 ? 5000 : t) : 500,0);
}
UINT u32_input_depth;
static HWND point_search(HWND parent, POINT p, UINT depth); /* fx-wormsmatch */
/* fx-w32resize: the window whose WM_NCHITTEST answer point_transparent took
 * last, and that answer: input makes its message from it (u32_input). */
static HWND point_hit_window;
static LRESULT point_hit;
static void input_event(struct u32_window *root, const struct ciuki_input_event *e, const POINT *history);
/* Quake III console (QEMU 2026-10-26, every other keystroke lost): the
 * settings refresh inside the key down (DESK_INPUT_SETTINGS, once a second)
 * is a wire round trip whose wait pumps the channel, so the same key's TEXT
 * and key up were handled first (WM_KEYUP before WM_KEYDOWN, the WM_CHAR
 * stranded with the previous key's time). Settings are refreshed by the pump
 * before a packet is taken; nothing inside an event may pump. */
void u32_input(struct u32_window *root, const struct ciuki_input_event *e) { u32_input_at(root, e, 0); }
/* fx-wormsmouse round 4 (review finding 4): HISTORY, when not null, is an
 * event the desktop sent before a SetCursorPos still in force (desktop.c
 * u32_pointer_warp_event): its message carries its own position (a move's
 * own point, a button's or wheel's the point stamped at the warp) and the
 * current cursor is not moved back to it. Wine 10.0 keeps the two apart:
 * server/queue.c queue_hardware_message stamps every hardware message with
 * the cursor position when it is queued (msg->x/y), win32u/message.c
 * peek_message gives MSG.pt and GetMessagePos that stamp and
 * process_mouse_message hit-tests it (window_from_point(msg->pt)), while
 * win32u/input.c get_cursor_pos reads the desktop's current cursor. */
void u32_input_at(struct u32_window *root, const struct ciuki_input_event *e, const POINT *history) {
  u32_input_depth++;
  input_event(root, e, history);
  u32_input_depth--;
}
/* fx-bksp round 2: the key downs USER queued, for TranslateMessage pairing.
 * The queue gives no message an identity of its own, so USER keeps each key
 * down as it queued it (hwnd, message, wParam, lParam, time) with a
 * sequence number. The queue is FIFO within the key class, so the oldest
 * still-queued record identical to a retrieved key down is that key down
 * (identical records are interchangeable); two Backspace presses of one
 * millisecond stay two keys. */
/* fx-cxkeys: unread input owns storage until retrieval/translation, rather
 * than losing ownership when a circular history wraps. Storage is charged to
 * USER's existing private heap limit; injected input reserves it before posting. */
void u32_text_remove(struct u32_thread *t, UINT i) {
  for (UINT j = i + 1; j < t->text_count; j++) {
    t->text[j - 1] = t->text[j];
    t->text_seq[j - 1] = t->text_seq[j];
  }
  t->text_count--;
}
BOOL u32_key_reserve(struct u32_thread *t) {
  if (t->key_log_count < t->key_log_capacity)
    return 1;
  /* The latest returned MSG and the key awaiting its TEXT stay valid. Only
   * positively identified older retrieved records can give up their text. */
  UINT n = 0;
  for (UINT i = 0; i < t->key_log_count; i++) {
    struct u32_key_record r = t->key_log[i];
    if (r.removed && r.seq != t->last_key_seq && r.seq != t->key_seq) {
      for (UINT j = 0; j < t->text_count;)
        if (t->text_seq[j] == r.seq) u32_text_remove(t, j);
        else j++;
    } else t->key_log[n++] = r;
  }
  t->key_log_count = n;
  if (n < t->key_log_capacity)
    return 1;
  UINT capacity = t->key_log_capacity ? t->key_log_capacity * 2 : U32_KEY_LOG;
  if (capacity < t->key_log_capacity || capacity > UINT32_MAX / sizeof(*t->key_log))
    return u32_fail(8);
  struct u32_key_record *records = u32_alloc(capacity * sizeof(*records));
  if (!records) return 0;
  if (n) w32_copy(records, t->key_log, n * sizeof(*records));
  u32_free(t->key_log);
  t->key_log = records;
  t->key_log_capacity = capacity;
  return 1;
}
UINT u32_key_posted(struct u32_thread *t, HWND h, UINT m, WPARAM wp, LPARAM lp, DWORD time) {
  if (!u32_key_reserve(t)) return 0;
  /* Sequence zero is reserved; do not reuse an identity that is still live
   * even when the monotonic counter wraps. */
  do {
    if (!++t->key_seq_next) t->key_seq_next = 1;
  } while (u32_key_record(t, t->key_seq_next));
  t->key_log[t->key_log_count++] =
      (struct u32_key_record){h, m, wp, lp, time, t->key_seq_next, 0, 0};
  return t->key_seq_next;
}
struct u32_key_record *u32_key_record(struct u32_thread *t, UINT seq) {
  for (UINT i = 0; seq && i < t->key_log_count; i++)
    if (t->key_log[i].seq == seq) return &t->key_log[i];
  return 0;
}
static BOOL key_same(const struct u32_key_record *r, const MSG *m) {
  return r->seq && r->hwnd == m->hwnd && r->message == m->message && r->wparam == m->wParam &&
         (DWORD)r->lparam == (DWORD)m->lParam && r->time == m->time;
}
/* The oldest identical unread record is the retrieved key. Window-filtered
 * retrieval never retires a key belonging to another window. */
UINT u32_key_retrieved(struct u32_thread *t, const MSG *m, BOOL remove) {
  for (UINT i = 0; i < t->key_log_count; i++) {
    struct u32_key_record *r = &t->key_log[i];
    if (!r->removed && key_same(r, m)) {
      if (remove) {
        if (!++t->key_removed_next) t->key_removed_next = 1;
        r->removed = t->key_removed_next;
      }
      return r->seq;
    }
  }
  return 0;
}
/* Prefer the most recently retrieved untranslated identical key, else the
 * oldest identical unread key (TranslateMessage on PM_NOREMOVE). */
UINT u32_key_lookup(struct u32_thread *t, const MSG *m) {
  struct u32_key_record *found = 0;
  for (UINT i = 0; i < t->key_log_count; i++) {
    struct u32_key_record *r = &t->key_log[i];
    if (key_same(r, m) && r->removed && !r->translated &&
        (!found || (int)(r->removed - found->removed) > 0)) found = r;
  }
  for (UINT i = 0; !found && i < t->key_log_count; i++) {
    struct u32_key_record *r = &t->key_log[i];
    if (key_same(r, m) && !r->removed) found = r;
  }
  return found ? found->seq : 0;
}
BOOL u32_text_reserve(struct u32_thread *t, UINT extra) {
  if (extra > UINT32_MAX - t->text_count) return u32_fail(8);
  if (t->text_count + extra <= t->text_capacity) return 1;
  /* Missing metadata never proves staleness. Unread keys always retain
   * their characters, even when another window is retrieved first. */
  for (UINT i = 0; i < t->text_count;) {
    struct u32_key_record *r = u32_key_record(t, t->text_seq[i]);
    if (r && r->removed && !r->translated && r->removed != t->key_removed_next &&
        r->seq != t->key_seq) u32_text_remove(t, i);
    else i++;
  }
  UINT need = t->text_count + extra;
  if (need <= t->text_capacity) return 1;
  UINT capacity = t->text_capacity ? t->text_capacity : 64;
  while (capacity < need) {
    if (capacity > UINT32_MAX / 2) return u32_fail(8);
    capacity *= 2;
  }
  if (capacity > UINT32_MAX / sizeof(*t->text)) return u32_fail(8);
  MSG *text = u32_alloc(capacity * sizeof(*text));
  if (!text) return 0;
  UINT *seq = u32_alloc(capacity * sizeof(*seq));
  if (!seq) {u32_free(text); return 0;}
  if (t->text_count) {
    w32_copy(text, t->text, t->text_count * sizeof(*text));
    w32_copy(seq, t->text_seq, t->text_count * sizeof(*seq));
  }
  u32_free(t->text); u32_free(t->text_seq);
  t->text = text; t->text_seq = seq; t->text_capacity = capacity;
  return 1;
}
void u32_text_push(struct u32_thread *t, MSG m, UINT seq) {
  if (!u32_text_reserve(t, 1)) return;
  t->text_seq[t->text_count] = seq;
  t->text[t->text_count++] = m;
}
void u32_key_clear(struct u32_thread *t) {
  u32_free(t->key_log); u32_free(t->text); u32_free(t->text_seq);
  t->key_log = 0; t->text = 0; t->text_seq = 0;
  t->key_log_count = t->key_log_capacity = t->text_count = t->text_capacity = 0;
  t->key_seq = t->last_key_seq = 0;
}
/* fx-bksp: the character TranslateMessage makes for a key at its key down,
 * from its virtual key and the modifier state (US kbdus.c aVkToWch1..4;
 * Wine 10.0 win32u/input.c kbd_tables_vkey_to_wchar). Returns the
 * character, -1 for a chord that makes none, -2 for any other key (its
 * TEXT event and the layout decide).
 * - Ctrl without Alt: every key, by virtual key, Shift and the US table
 *   (ciuki_input_ctrl_vk), so the TEXT of the chord is never used.
 * - Ctrl+Alt: AltGr gives a control key's plain column; Ctrl+Alt without
 *   AltGr none (kbd_tables_vkey_to_wchar without KLLF_ALTGR); the keypad
 *   none.
 * - Backspace, Tab, Enter, Esc, Ctrl+Break: their character
 *   (ciuki_input_control_key), with Shift or Alt too.
 * - The keypad without Ctrl or Alt (aVkToWch1/2 have no CONTROL column;
 *   Alt+keypad digits compose a code in the desktop), as digits only with
 *   NumLock on and no Shift (the caller already turned the others into
 *   navigation keys); *keypad tells the caller to compose it with a
 *   pending dead key, as ToUnicodeEx does (layout.c translate_key). */
static int key_character(UINT key, UINT code, BOOL *keypad) {
  BOOL ctrl = !!(async_keys[17] & 128), alt = !!(async_keys[18] & 128),
       altgr = !!(async_keys[165] & 128), shift = !!(async_keys[16] & 128);
  int c = ciuki_input_control_key(code);
  BOOL pad = key >= 0x60 && key <= 0x6f && key != 0x6c;
  *keypad = 0;
  if (ctrl && !alt)
    return ciuki_input_ctrl_vk(key, shift);
  if (ctrl && alt) {
    if (c != -2)
      return altgr ? c : -1;
    return pad ? -1 : -2;
  }
  if (c != -2)
    return c;
  if (pad) {
    /* Alt+keypad subtract is the layout-independent Alt+Hyphen MDI
     * command. Alt+digits remain reserved for numeric character entry. */
    if (alt && key != 0x6d)
      return -1;
    static const char ops[] = {'*', '+', 0, '-', '.', '/'};
    *keypad = 1;
    return key <= 0x69 ? (int)('0' + key - 0x60) : ops[key - 0x6a];
  }
  return -2;
}
static void input_event(struct u32_window *root, const struct ciuki_input_event *e, const POINT *history) {
  struct u32_thread *t = u32_thread();
  if (!root || !t)
    return;
  /* The desktop has already chosen the top-level recipient. A queued key
   * for the old root must not migrate to a newly activated window on the
   * same thread; only that root's focused descendant refines the target. */
  HWND h = t->input->focus && u32_root(u32_window(t->input->focus)) == root ?
             t->input->focus : root->handle;
  DWORD time = (DWORD)(e->monotonic_ns / 1000000);
  UINT m = 0, mask = QS_KEY;
  WPARAM wp = 0;
  LPARAM lp = 0;
  /* fx-wormsmouse round 4: a mouse message's MSG.pt is its own position;
   * a key's is the cursor's (Wine queue_hardware_message stamps both with
   * the cursor at queue time). */
  BOOL pointer_message = 0;
  POINT message_pt = {0, 0};
  if (e->type == CIUKI_INPUT_RESYNC) {
    /* fx-gamekeys: the input stream was cut (a full desktop transport gave
     * up a key edge for this window, a lost device byte): a key this thread
     * delivered as down gets its WM_KEYUP, and DirectInput its release,
     * before the state is cleared, as the desktop's own release does on a
     * focus change; a game never keeps a key the user has let go. */
    for (int code = 0; code <= 0x200; code++)
      if (key_vks[code]) {
        struct ciuki_input_event up = {.type = CIUKI_INPUT_KEY, .code = code,
                                       .source = e->source, .monotonic_ns = e->monotonic_ns};
        input_event(root, &up, 0);
      }
    u32_clear_input();
    return;
  }
  if (e->type != CIUKI_INPUT_MOTION)
    u32_input_notify(root->handle, e, 0);
  if (e->type == CIUKI_INPUT_KEY) {
    UINT key = u32_scan_vk(u32_thread_layout(t), e->code);
    if (e->code >= 0x47 && e->code <= 0x53 && key >= 0x60 && key <= 0x6e &&
        key != 0x6b && key != 0x6d &&
        (!(lock_keys[144] & 1) != !!(async_keys[16] & 128))) {
      static const uint8_t nav[] = {36, 38, 33, 0,  37, 12, 39,
                                    0,  35, 40, 34, 45, 46};
      key = nav[e->code - 0x47];
    }
    if (e->code >= 0 && e->code <= 0x200) {
      if (key_vks[e->code])
        key = key_vks[e->code];
      if (e->value)
        key_vks[e->code] = key;
      else
        key_vks[e->code] = 0;
    }
    if (!key)
      return;
    UINT physical = key;
    if (key >= 16 && key <= 18)
      physical = (key == 16   ? 160
                  : key == 17 ? 162
                              : 164) +
                 (key == 16 ? e->code == 0x36 : !!(e->code & 0x100));
    BOOL down = !!e->value,
         previous = e->value == 2 || !!(async_keys[physical] & 128),
         alt = !!(async_keys[18] & 128);
    m = alt || key == 18 || key == 0x79 ? (down ? WM_SYSKEYDOWN : WM_SYSKEYUP)
                                        : (down ? WM_KEYDOWN : WM_KEYUP);
    lp = u32_key_lparam(e->code, down, previous, alt);
    /* fx-gamekeys: autorepeats folded while this one waited unread
     * (value2): the repeat count of WM_KEYDOWN, bits 0-15 (Microsoft
     * "About Keyboard Input", Repeat Count); the WM_CHAR it translates to
     * carries the same lParam. */
    if (e->value == 2 && e->value2 > 0)
      lp = (lp & ~0xffffu) | (e->value2 >= 0xfffe ? 0xffffu : (UINT)e->value2 + 1u);
    wp = key;
    u32_key_state(lock_keys, key, e->code, down, e->value == 2);
    if (key >= 16 && key <= 18) {
      UINT left = key == 16 ? 160 : key == 17 ? 162 : 164;
      UINT side = left + (key == 16 ? e->code == 0x36 : !!(e->code & 0x100));
      async_keys[side] =
          (down ? 128 : 0) | (down && !previous ? 1 : async_keys[side] & 1);
      async_keys[key] = ((async_keys[left] | async_keys[left + 1]) & 128) |
                        (down && !previous ? 1 : async_keys[key] & 1);
    } else
      async_keys[key] =
          (down ? 128 : 0) | (down && !previous ? 1 : async_keys[key] & 1);
    if (key == 0x2c && down)
      return; /* Windows delivers Snapshot on release. */
    if (key == 27 && down && u32_help_mode()) { /* VK_ESCAPE */
      u32_help_end(); /* G15: Esc leaves What's This? */
      return;
    }
    if (u32_hooks(2, 0, key, lp)) {
      u32_hooks(5, 7 /* HCBT_KEYSKIPPED */, key, lp); /* fx-hlrun */
      return;
    }
    if (!time)
      time = u32_ticks(); /* the WM_KEYDOWN and its characters share one time */
    /* fx-bksp: a key's TEXT comes between its press and its release (the
     * kernel queues KEY, TEXT, ..., KEY up); a character after the release
     * is a character alone, posted at once, never one stranded behind a key
     * down that was already translated (the Win16 operator script types
     * "Company" after its Tab). */
    if (!down && (UINT)e->code == t->key_scan) {
      t->key_typed = 0;
      t->key_window = 0;
    }
    if (down) {
      t->key_scan=(UINT)e->code;
      t->key_window = h;
      t->key_time = time;
      t->key_lparam = (DWORD)lp;
      /* fx-bksp round 2: this key down's number; its characters carry it. */
      t->key_seq = u32_key_posted(t, h, m, wp, lp, time);
      if (!t->key_seq) {t->key_window = 0; t->key_typed = 0; return;}
      /* fx-bksp: the keys whose character no layout table holds (Backspace,
       * Tab, Enter, Esc, Ctrl+Break, the keypad) and every Ctrl chord type
       * it here, for TranslateMessage of this WM_KEYDOWN / WM_SYSKEYDOWN,
       * whatever TEXT the transport sends after it (none for Esc and the
       * keypad; the desktop's layout pass sent 0 or nothing for
       * Backspace/Tab/Enter, the letter for a Ctrl chord). */
      BOOL keypad = 0;
      int typed = key_character(key, (UINT)e->code, &keypad);
      t->key_typed = typed != -2;
      if (typed >= 0) {
        BOOL system = alt && !(async_keys[165] & 128);
        unsigned chars[2] = {(unsigned)typed, 0}, count = 1;
        /* fx-bksp round 2: a keypad character meets a pending dead key as
         * any character does (dead ^ then keypad 1 types "^1"), the same
         * composition ToUnicodeEx makes (layout.c translate_key). */
        if (keypad) {
          UINT layout = u32_thread_layout(t);
          if (t->dead_layout != layout + 1) {
            t->dead_accent = 0;
            t->dead_layout = layout + 1;
          }
          count = ciuki_input_compose_layout((int)layout, &t->dead_accent, chars[0], 0, chars);
        }
        for (unsigned k = 0; k < count; k++)
          u32_text_push(t, (MSG){h, system ? WM_SYSCHAR : WM_CHAR, (WPARAM)u32_ansi(chars[k]),
                                 lp, time, u32_pointer}, t->key_seq);
      }
    }
  } else if (e->type == CIUKI_INPUT_TEXT) {
    BOOL system=(async_keys[18]&128) && !(async_keys[165]&128);
    m=system ? WM_SYSCHAR : WM_CHAR;
    unsigned chars[2],layout=u32_thread_layout(t);
    unsigned mods=(async_keys[16]&128 ? CIUKI_KEYMAP_SHIFT : 0) |
        (async_keys[165]&128 || ((async_keys[17]&128) && (async_keys[18]&128)) ? CIUKI_KEYMAP_ALTGR : 0) |
        (async_keys[20]&1 ? CIUKI_KEYMAP_CAPS : 0);
    unsigned ch=(unsigned)e->code;
    BOOL paired=!ciuki_input_committed(e->source,e->sequence,e->generation) && t->key_window && u32_root(u32_window(t->key_window))==root;
    unsigned scan=paired ? t->key_scan : 0;
    BOOL printable=(scan>=2 && scan<=0x0d) || (scan>=0x10 && scan<=0x1b) ||
        (scan>=0x1e && scan<=0x29) || (scan>=0x2b && scan<=0x35) ||
        scan==0x39 || scan==0x56 || scan==0x73;
    /* fx-bksp: the key down typed its character itself (key_character);
     * the transport's TEXT for it (the kernel's '\b' '\t' '\r', or the 0
     * the desktop's layout pass leaves) is not a second one. */
    if (paired && t->key_typed) {t->key_typed=0;return;}
    /* fx-bksp round 2: a Ctrl chord (without Alt) typed its character, or
     * none, at its key down (key_character, by virtual key), so key_typed
     * already took its TEXT above. */
    if (!ciuki_input_committed(e->source,e->sequence,e->generation) && paired && printable) {
      ch=ciuki_keymap_char((int)layout,t->key_scan,mods);
      if (!ch) return;
    }
    if (!ch) return; /* fx-bksp: no character (never WM_DEADCHAR 0) */
    if (t->dead_layout!=layout+1) {t->dead_accent=0;t->dead_layout=layout+1;}
    unsigned count=ciuki_input_compose_layout((int)layout,&t->dead_accent,ch,
        !ciuki_input_committed(e->source,e->sequence,e->generation) && printable && ciuki_input_dead((int)layout,t->key_scan,mods),chars);
    if(!count) {chars[0]=ch;count=1;m=system ? 0x107 : 0x103;}
    lp = paired && t->key_lparam ? t->key_lparam : 1;
    HWND target = paired ? t->key_window : h;
    /* fx-bksp round 2: TranslateMessage already ran for this key down (the
     * TEXT came late): its characters go out at once. */
    struct u32_key_record *r = paired ? u32_key_record(t, t->key_seq) : 0;
    BOOL immediate=!paired || (r && r->translated);
    for(unsigned k=0;k<count;k++) {
      wp=u32_ansi(chars[k]);
      if(immediate)u32_queue(GetWindowThreadProcessId(target,0),target,m,wp,lp,QS_POSTMESSAGE,time,u32_pointer);
      else u32_text_push(t,(MSG){target,m,wp,lp,t->key_time,u32_pointer},t->key_seq);
    }
    return;
  } else {
    /* fx-wormsmouse round 4 (review finding 4): an event sent before a
     * SetCursorPos still in force (HISTORY) keeps its message position
     * apart from the cursor: hit-testing, hooks and the message use its
     * point, while GetCursorPos inside their callbacks stays the cursor's
     * current position, and a SetCursorPos made there is not undone. */
    POINT p = history ? *history : u32_pointer;
    if (e->type == CIUKI_INPUT_MOTION) {
      POINT so = u32_surface_origin(root);
      p = (POINT){e->value + so.x, e->value2 + so.y};
      if (!history)
        u32_pointer = p;
      u32_input_notify(root->handle, e, 0);
    }
    /* fx-q3cin: while a DirectInput mouse is acquired in exclusive mode
     * Windows generates no mouse messages (Microsoft, DirectInput
     * "Cooperative Levels": with exclusive access to the system mouse
     * "Windows is not allowed any access and no mouse messages are
     * generated"; Wine 10.0
     * dlls/dinput/dinput_main.c input_thread_update_devices registers the
     * exclusive mouse with RIDEV_NOLEGACY and server/queue.c
     * queue_hardware_message frees the message for such a process). The
     * device records above are the program's only view of the mouse: no
     * hit test (WM_NCHITTEST), no WH_MOUSE hook, no WM_MOUSEMOVE, button,
     * double-click or wheel message. A program that reads both paths
     * (Quake III: win_input.c IN_DIMouse and win_wndproc.c WM_LBUTTONDOWN ->
     * IN_MouseEvent each queue K_MOUSE1) saw every click twice. The cursor
     * position and the buttons' key state stay current, so messages after
     * the acquisition ends carry the true MK_* flags. */
    if (u32_input_exclusive && input_visible(u32_input_exclusive)) {
      if (e->type == CIUKI_INPUT_BUTTON) {
        UINT button = e->code == 1 ? 1 : e->code == 2 ? 2 : 4;
        async_keys[button] = e->value ? 129 : 0;
        click_window = 0;   /* no double click across the acquisition */
      }
      return;
    }
    pointer_message = 1;
    message_pt = p;
    /* fx-wormsmatch: the desktop sent this event to ROOT because a window
     * of this process is on top at P (or holds the pointer); the target is
     * found among this process's windows, as WindowFromPoint's own search
     * (WM_NCHITTEST transparency, hidden and disabled windows skipped).
     * Since fx-xprocwin round 2 the public WindowFromPoint also asks the
     * window server, and the desktop, whether another process's window is
     * on top: here that cost every pointer event a window-tree read of up
     * to 64 KiB, a DESK_V3_WINDOW_AT round trip and further tree reads when
     * the point was not over the foreground window (trial upd12r, Worms
     * Armageddon's front end with its frame disabled: about 370 exchanges a
     * second for 70 pointer events, the dialog's frames stopped while the
     * mouse moved and clicks waited behind the motion). Windows 98 finds
     * the window under the cursor in USER's own window list. */
    point_hit_window = 0;
    HWND cap = capture_for(root);   /* fx-deskfocus round 3 */
    h = cap ? cap : point_search(0, p, 0);
    HWND asked = point_hit_window;
    LRESULT answered = point_hit;
    if (!h)
      h = root->handle;
    POINT client = p;
    ScreenToClient(h, &client);
    lp = (uint16_t)client.x | ((uint32_t)(uint16_t)client.y << 16);
    /* f5-10C: points over a personality-owned band (menu bar, border,
     * scroll bar) become WM_NC* messages with the hit-test code. */
    UINT hit = cap ? 1 : u32_hit_test(h, p);
    /* fx-w32resize: the hit-test code is the window's own WM_NCHITTEST
     * answer, as Windows makes the mouse message from it (Wine 10.0
     * dlls/win32u/message.c process_mouse_message: a code other than
     * HTCLIENT makes the WM_NC* message with that wParam). A window without a
     * caption that answers HTCAPTION over its client area is dragged by it
     * (DefWindowProc: WM_NCLBUTTONDOWN -> SC_MOVE). HTNOWHERE and HTERROR keep
     * USER's own test. */
    if (!cap && asked == h && (int)answered >= 1)
      hit = (UINT)answered;
    mask = e->type == CIUKI_INPUT_MOTION ? QS_MOUSEMOVE : QS_MOUSEBUTTON;
    wp = (async_keys[1] & 128 ? 1 : 0) | (async_keys[2] & 128 ? 2 : 0) |
         (async_keys[16] & 128 ? 4 : 0) | (async_keys[17] & 128 ? 8 : 0) |
         (async_keys[4] & 128 ? 16 : 0);
    if (e->type == CIUKI_INPUT_MOTION)
      m = WM_MOUSEMOVE;
    else if (e->type == CIUKI_INPUT_WHEEL) {
      m = WM_MOUSEWHEEL;
      int64_t delta = (int64_t)e->value * 120;
      if (delta > 32760)
        delta = 32760;
      if (delta < -32760)
        delta = -32760;
      wp |= (uint32_t)(uint16_t)delta << 16;
      lp = (uint16_t)p.x | ((uint32_t)(uint16_t)p.y << 16);
    } else if (e->type == CIUKI_INPUT_HWHEEL) {
      /* fx-usbhid: WM_MOUSEHWHEEL (0x020E) exists from Windows Vista on
       * (Microsoft "WM_MOUSEHWHEEL message"): a program linked for Windows
       * 98/2000/XP never receives it, as on those systems; an image whose
       * MajorSubsystemVersion is 6 or later receives it as Vista sends it,
       * WHEEL_DELTA units, positive to the right. */
      if (image_subsystem_major() < 6)
        return;
      m = 0x020Eu;
      int64_t delta = (int64_t)e->value * 120;
      if (delta > 32760)
        delta = 32760;
      if (delta < -32760)
        delta = -32760;
      wp |= (uint32_t)(uint16_t)delta << 16;
      lp = (uint16_t)p.x | ((uint32_t)(uint16_t)p.y << 16);
    } else if (e->type == CIUKI_INPUT_BUTTON) {
      UINT button = e->code == 1   ? 1
                    : e->code == 2 ? 2
                                   : 4,
           flag = button == 1   ? 1
                  : button == 2 ? 2
                                : 16;
      async_keys[button] = e->value ? 129 : 0;
      /* G15: What's This? takes the next click (and its release) for itself. */
      if (e->value && u32_help_mode()) {
        help_swallow |= flag;
        u32_help_click(h, p);
        return;
      }
      if (!e->value && (help_swallow & flag)) {
        help_swallow &= ~flag;
        return;
      }
      if (e->value)
        wp |= flag;
      else
        wp &= ~flag;
      m = button == 1   ? (e->value ? WM_LBUTTONDOWN : WM_LBUTTONUP)
          : button == 2 ? (e->value ? WM_RBUTTONDOWN : WM_RBUTTONUP)
                        : (e->value ? WM_MBUTTONDOWN : WM_MBUTTONUP);
      if (e->value) {
        struct u32_window *w = u32_window(h);
        int dx = p.x - click_pos.x, dy = p.y - click_pos.y;
        /* fx-mdi: non-client double clicks need no CS_DBLCLKS (a child's
         * caption maximizes on a double click; Wine 10.0 win32u/message.c
         * process_mouse_message). */
        if (w && ((w->cls->c.style & 8) || hit > 1) && h == click_window &&
            click_button == button &&
            (DWORD)(time - click_time) <= GetDoubleClickTime() && dx >= -2 && dx <= 2 &&
            dy >= -2 && dy <= 2) {
          m++;
          m++;
          click_window = 0;
        } else {
          click_window = h;
          click_button = button;
          click_time = time;
          click_pos = p;
        }
      }
    }
    if (hit > 1 && m >= WM_MOUSEMOVE && m <= 0x209u) {
      m = m - WM_MOUSEMOVE + 0xa0u;
      wp = hit;
      lp = (uint16_t)p.x | ((uint32_t)(uint16_t)p.y << 16);
    }
    struct {
      POINT pt;
      HWND hwnd;
      UINT hit;
      uintptr_t extra;
    } mouse = {p, h, hit ? hit : 1, 0};
    if (u32_hooks(7, 0, m, (LPARAM)&mouse)) {
      u32_hooks(5, 6 /* HCBT_CLICKSKIPPED */, m, (LPARAM)&mouse); /* fx-hlrun */
      return;
    }
  }
  if (m) {
    DWORD tid = GetWindowThreadProcessId(h, 0);
    BOOL queued = u32_queue(tid, h, m, wp, lp, mask, time, pointer_message ? message_pt : u32_pointer);
    if (queued && mask == QS_MOUSEBUTTON)
      u32_click_queued(h, m, time); /* fx-wormsmatch */
    if (!queued && (m == WM_KEYDOWN || m == WM_SYSKEYDOWN)) {
      /* A refused post owns no unread key. Retire its metadata and text
       * instead of retaining unreachable entries until the thread exits. */
      for (UINT i = 0; i < t->text_count;)
        if (t->text_seq[i] == t->key_seq) u32_text_remove(t, i);
        else i++;
      for (UINT i = 0; i < t->key_log_count; i++)
        if (t->key_log[i].seq == t->key_seq) {
          for (UINT j = i + 1; j < t->key_log_count; j++) t->key_log[j - 1] = t->key_log[j];
          t->key_log_count--;
          break;
        }
      t->key_seq = 0; t->key_window = 0; t->key_typed = 0;
    }
  }
}
/* fx-wormsmatch: how long a mouse button took from the hardware event to
 * the program. The owner's clicks in Worms Armageddon's front end (trial
 * upd12r) "did not work or came very late" and the log had nothing to time
 * them by. For each button message USER queues it keeps the event's time
 * (the input device's timestamp, the message time) and when USER queued
 * it; when the program removes the message (PeekMessage PM_REMOVE or
 * GetMessage) one record gives both parts: desk_ms from the device to
 * USER's queue (the desktop and the transport), queue_ms in the queue (the
 * program's own loop, the messages ahead of it). At most 64 records per
 * process, then every 16th. */
#define U32_CLICKS 16
static struct {
  HWND hwnd;
  UINT message;
  DWORD time, queued;
} clicks[U32_CLICKS];
static UINT click_next, click_records;
void u32_click_queued(HWND h, UINT m, DWORD time) {
  UINT i = click_next++ % U32_CLICKS;
  clicks[i].hwnd = h;
  clicks[i].message = m;
  clicks[i].time = time;
  clicks[i].queued = u32_ticks();
}
void u32_click_retrieved(const MSG *m) {
  if (!((m->message >= 0x201u && m->message <= 0x209u) || (m->message >= 0xa1u && m->message <= 0xa9u)))
    return;
  for (UINT k = 0; k < U32_CLICKS; k++) {
    UINT i = (click_next - 1 - k) % U32_CLICKS;
    if (!clicks[i].queued || clicks[i].time != (DWORD)m->time || clicks[i].hwnd != m->hwnd ||
        clicks[i].message != m->message)
      continue;
    DWORD now = u32_ticks(), queued = clicks[i].queued;
    clicks[i].queued = 0;
    UINT n = click_records++;
    if (n >= 64 && n % 16)
      return;
    /* A device time on another base (an injected event without one) gives
     * desk_ms -1: unknown; queue_ms is USER's own clock at both ends. */
    int desk = (int)(queued - clicks[i].time), queue = (int)(now - queued);
    if (desk < 0 || desk > 60000)
      desk = -1;
    extern int wsprintfA(char *, const char *, ...);
    char line[200];
    wsprintfA(line, "[user32] click-delay hwnd=%u msg=%x desk_ms=%d queue_ms=%d total_ms=%d n=%u", U32_PTR(m->hwnd),
              m->message, desk, queue, desk < 0 ? -1 : desk + queue, n + 1);
    u32_debug_line(line);
    return;
  }
}
HWND W32API GetFocus(void) {
  U32_GUARD;
  struct u32_thread *t = u32_thread();
  u32_input_current(t);   /* fx-q3load */
  return t ? t->input->focus : 0;
}
HWND W32API GetActiveWindow(void) {
  U32_GUARD;
  struct u32_thread *t = u32_thread();
  u32_input_current(t);   /* fx-q3load */
  return t ? t->input->active : 0;
}
/* fx-hlreturn round 4 (review r3, finding 1): the program's view, which
 * names a claimed foreground (internal.h u32_claimed): SetCooperativeLevel's
 * activation of a hidden window makes it the foreground window on Windows
 * (Wine 10.0 dlls/ddraw/tests/ddraw7.c test_coop_level_activateapp, run on
 * Windows: WM_ACTIVATEAPP reaches the hidden window; Wine's
 * wined3d_device_acquire_focus_window -> SetWindowPos without
 * SWP_NOACTIVATE -> win32u set_foreground_window). */
HWND W32API GetForegroundWindow(void) {
  U32_GUARD;
  return u32_foreground_seen();
}
/* Round 4: the desktop's own foreground, for DirectDraw's activation policy
 * (ddraw native.c application_active): a claimed foreground is not the
 * desktop's, which grants a display mode only to the application it has
 * activated. Private (w32/user_surface.h). */
uintptr_t W32API w32_user_display_foreground(void) {
  U32_GUARD;
  return (uintptr_t)u32_foreground;
}
HWND W32API SetFocus(HWND h) {
  U32_GUARD;
  struct u32_thread *t = u32_thread();
  if (!t)
    return 0;
  if (h && (!IsWindowEnabled(h) || (u32_window(h) ? !u32_root(u32_window(h)) : !IsWindow(h)) ||
            !u32_input_attached(GetWindowThreadProcessId(h, 0), t->id))) {
    u32_fail(87);
    return 0;
  }
  HWND old = GetFocus();
  if (old == h)
    return old;
  /* fx-hlrun: WH_CBT HCBT_SETFOCUS (wParam gains, lParam loses the focus);
   * a nonzero result keeps the focus where it is and SetFocus returns 0. */
  if ((h || old) && u32_hooks(5, 9 /* HCBT_SETFOCUS */, (WPARAM)h, (LPARAM)old))
    return 0;
  t->dead_accent=0;
  t->input->focus = h;
  u32_shared_input_set(t,CIUKI_USER_INPUT_FOCUS);
  if (old)
    SendMessageA(old, WM_KILLFOCUS, (WPARAM)h, 0);
  if (t->input->focus == h && h)
    SendMessageA(h, WM_SETFOCUS, (WPARAM)old, 0);
  if (h && t->input->focus == h)
    u32_winevent(0x8005 /* EVENT_OBJECT_FOCUS */, h, -4 /* OBJID_CLIENT */);
  u32_caret_sync();
  return old;
}
/* fx-xprocwin round 4 (lead decision 2): FLASH 0 for SetActiveWindow, whose
 * refusal by the foreground lock is quiet (DESK_V3_ACTIVATE_QUIET: Microsoft
 * Learn names the taskbar flash for SetForegroundWindow only); 1 for the
 * activation of SetWindowPos and ShowWindow, a foreground request (ReactOS
 * win32ss/user/ntuser/winpos.c co_WinPosSetWindowPos calls
 * co_IntSetForegroundWindow, focus.c passes bFlash TRUE), which flashes. */
HWND W32API SetActiveWindow(HWND h) { return u32_set_active(h, 0); }
static HWND transfer_begin(struct u32_thread *t, HWND target);
static void transfer_end(struct u32_thread *t, HWND outer);
HWND u32_set_active(HWND h, BOOL flash) {
  U32_GUARD;
  struct u32_thread *t = u32_thread();
  struct u32_window *w = u32_window(h);
  if (!t)
    return 0;
  if(h && !w && t->input_registered && u32_input_attached(GetWindowThreadProcessId(h,0),t->id)) {
    HWND old=GetActiveWindow();
    SendMessageA(h,U32_FOREGROUND,2,0);
    u32_shared_input(t,CIUKI_USER_INPUT_GET,0,0);
    return old;
  }
  if (h && (!w || !u32_input_attached(w->tid, t->id) || w->parent)) {
    u32_fail(87);
    return 0;
  }
  if (w && !IsWindowVisible(h)) return 0;
  HWND old = GetActiveWindow();
  if (!h && old) {
    struct u32_window *previous = u32_window(old);
    if (previous) {
      uint8_t off[8] = {0};
      /* fx-gap61 w32r4: a deactivation the desktop did not answer within
       * the bounded wait (1460) was still delivered; the thread's own
       * activation state follows it, so DestroyWindow never leaves a
       * destroyed window active. */
      if (!u32_wire(previous, DESK_V3_ACTIVATE, off, 8, -1) && GetLastError() != 1460)
        return 0;
    }
    if (t->input->active == old) {
      t->input->active = 0;
      u32_shared_input_set(t,CIUKI_USER_INPUT_ACTIVE);
      SendMessageA(old, WM_NCACTIVATE, 0, 0);
      SendMessageA(old, WM_ACTIVATE, 0, 0);
    }
    if (u32_foreground == old) {
      u32_foreground = 0;
      t->app_active = 0;
      u32_display_foreground(); /* fx-ddrawtop round 2 */
    }
    if (u32_claimed == old) { /* fx-hlreturn round 4: as the foreground above */
      u32_claimed = 0;
      t->app_active = 0;
      /* Round 5 (review r4, finding 5): DirectInput's foreground check
       * follows every end of the claim (Wine 10.0 dinput_main.c
       * cbt_hook_proc -> handle_foreground_lost unacquires the
       * DISCL_FOREGROUND devices of the window that loses the activation). */
      u32_input_focus();
    }
  }
  if (h && w) {
    uint8_t b[8];
    desk_put32(b, 1);
    desk_put32(b + 4, flash ? 1 : 1 | DESK_V3_ACTIVATE_QUIET);
    /* fx-filedlg: an explicit activation of a hidden window is honoured. */
    if (!(w->style & WS_VISIBLE))
      w->focus_requested = 1;
    DWORD saved = GetLastError();
    struct u32_thread *own = w->tid == t->id ? t : 0; /* fx-hostred2c: one activation */
    HWND outer = transfer_begin(own, h);
    BOOL sent = u32_wire(w, DESK_V3_ACTIVATE, b, 8, -1);
    transfer_end(own, outer);
    if (!sent) {
      w->focus_requested = 0;
      /* fx-xprocwin round 3: refused by the foreground lock (the desktop
       * answers -EACCES): "The SetActiveWindow function activates a window,
       * but not if the application is in the background" (Microsoft Learn)
       * — the window becomes this thread's active window without the
       * foreground, as Windows does for a thread that is not the foreground
       * one (ReactOS win32ss/user/ntuser/focus.c co_IntSetActiveWindow; Wine
       * 10.0 win32u/input.c set_active_window). */
      if (GetLastError() == 5 && u32_window(h) == w && IsWindowVisible(h)) {
        SetLastError(saved);
        u32_activate_background(w);
        return old;
      }
      return 0;
    }
    /* The desktop gave this window the focus while it was hidden and
     * sends no new event for it: the deferred activation happens now. */
    if (w->focus_pending && u32_window(h) == w) {
      BOOL app = w->focus_pending > 1;
      u32_activate_thread(w, 1, app, w->focus_other_tid);
    }
  }
  return old;
}
/* fx-wormsauto: SetForegroundWindow of another process's window. Windows
 * activates any top-level window for the process the user is working in
 * (Microsoft Learn, SetForegroundWindow; Windows 98 grants it to the
 * foreground process), and Wine 10.0 win32u/input.c set_foreground_window
 * hands the activation of a window of another thread to that thread with
 * a notify message (WM_WINE_SETACTIVEWINDOW). Here the desktop connection
 * that can activate the window belongs to its process, so the request goes
 * to the window's thread (U32_FOREGROUND), which activates it as its own
 * SetForegroundWindow does. Before, the call failed with 1400 for every
 * window of another process: the Visual Basic runtime's AppActivate (the
 * Worms Armageddon CD autorun's "Switching to existing Setup") left the
 * first instance where it was. */
/* fx-wormsauto: the reason a foreground request was refused. */
static void foreground_record(HWND h, const char *reason, DWORD detail) {
  extern int wsprintfA(char *, const char *, ...);
  DWORD saved = GetLastError();
  char line[160];
  wsprintfA(line, "[user32] foreground refused hwnd=%08x reason=%s detail=%u pid=%u", U32_PTR(h),
            reason, detail, (unsigned)u32_pid());
  u32_debug_line(line);
  SetLastError(saved);
}
/* fx-xprocwin round 2: the Windows 98 foreground lock lives in the desktop,
 * which owns the foreground (apps/desktop/protocol.h DESK_V3_FOREGROUND,
 * client.c desk_fg_allowed). The connection's request; the desktop answers
 * its state (time-out, flash count, lock) before the RESULT. */
static DWORD fg_timeout = 200000, fg_flash = 3;
void u32_foreground_state(const struct desk_packet *p) {
  fg_timeout = p->index;
  fg_flash = p->values[0];
}
static BOOL fg_call(UINT action, DWORD value, UINT flags, HWND h) {
  uint8_t data[16];
  desk_put32(data, action);
  desk_put32(data + 4, value);
  desk_put32(data + 8, flags);
  desk_put32(data + 12, U32_PTR(h));
  static struct u32_window context; /* see u32_input_setting: 4 KiB frame limit */
  w32_fill(&context, 0, sizeof(context));
  return u32_wire(&context, DESK_V3_FOREGROUND, data, sizeof(data), -1);
}
/* fx-xprocwin round 3: the program entered or left a menu loop (menu.c run).
 * SetForegroundWindow's "No menus are active" (Microsoft Learn) holds for a
 * program's own menu too: the desktop refuses other programs' foreground
 * requests while it is open (apps/desktop/client.c desk_fg_menus_active).
 * Sent without waiting for the answer (desktop.c u32_wire_token), only on a
 * connection that already exists; the desktop keeps it per connection, so a
 * program that ends inside its menu leaves nothing behind. */
void u32_menu_mode(BOOL on, HWND owner) {
  if (!u32_connected())
    return;
  DWORD saved = GetLastError();
  (void)fg_call(DESK_FG_MENU, on ? 1u : 0u, 0, on ? owner : 0);
  SetLastError(saved);
}
/* fx-hlreturn round 3 (review r2, finding 2): may this process activate its
 * window H now? The desktop answers as DESK_V3_ACTIVATE would for H once
 * shown, and shows, activates and flashes nothing (DESK_FG_MAY). Only a
 * refusal (-EACCES) is an answer: a desktop that cannot say leaves the
 * decision to the activation itself, as before. */
static BOOL foreground_may(HWND h) {
  DWORD saved = GetLastError();
  BOOL may = fg_call(DESK_FG_MAY, 0, 0, h) || GetLastError() != 5;
  SetLastError(saved);
  return may;
}
/* LockSetForegroundWindow (Microsoft Learn): LSFW_LOCK 1, LSFW_UNLOCK 2; the
 * foreground process may lock; the system unlocks at an Alt press or a
 * foreground change the user makes. Windows 2000/Me export (Windows 98 SE's
 * USER32 has none, config/win98-exports.json); Wine 10.0 stubs it. */
BOOL W32API LockSetForegroundWindow(UINT code) {
  U32_GUARD;
  if (code != 1 && code != 2)
    return u32_fail(87);
  return fg_call(code, 0, 0, 0);
}
/* AllowSetForegroundWindow: "The function will fail if the calling process
 * cannot set the foreground window"; ASFW_ANY (-1) enables every process
 * until the user's next input. */
BOOL W32API AllowSetForegroundWindow(DWORD pid) {
  U32_GUARD;
  return fg_call(3, pid, 0, 0);
}
/* SPI_GET/SETFOREGROUNDLOCKTIMEOUT (0x2000/0x2001) and
 * SPI_GET/SETFOREGROUNDFLASHCOUNT (0x2004/0x2005): the value in pvParam;
 * setting the time-out needs the right to set the foreground (Wine 10.0
 * sysparams.c FIXME). SPIF_UPDATEINIFILE keeps it in desktop.cfg. */
BOOL u32_foreground_spi(UINT action, void *value, UINT flags) {
  BOOL get = action == 0x2000 || action == 0x2004;
  if (get && !value)
    return u32_fail(87);
  if (!fg_call(get ? 6 : action == 0x2001 ? 4 : 5, get ? 0 : (DWORD)(uintptr_t)value, get ? 0 : flags & 1, 0))
    return 0;
  if (get)
    *(DWORD *)value = action == 0x2000 ? fg_timeout : fg_flash;
  else if (flags & 2)
    for (UINT i = 0; i < U32_WINDOWS; i++)
      if (u32_windows[i].handle && !u32_windows[i].parent)
        u32_notify_system(u32_windows[i].handle, 0x1a, action, 0);
  return 1;
}
static BOOL foreign_foreground(HWND h) {
  struct w32r_window v;
  for (UINT i = 0; h && i < 64 && u32_directory_window(h, &v, 0) && v.parent; i++)
    h = (HWND)(uintptr_t)v.parent; /* its top-level window */
  if (!h || !IsWindow(h) || !IsWindowVisible(h)) {
    foreground_record(h, h && IsWindow(h) ? "hidden" : "no-window", 0);
    return u32_fail(1400);
  }
  /* fx-xprocwin round 2: the caller's right decides (Microsoft Learn,
   * SetForegroundWindow); granted, the window's own thread activates it
   * with that right, refused, its taskbar button flashes. A desktop that
   * does not answer (no lock to enforce) leaves the request as before. */
  DWORD pid = 0, saved = GetLastError();
  GetWindowThreadProcessId(h, &pid);
  if (pid && !fg_call(7, pid, 0, h)) {
    if (GetLastError() == 5) {
      foreground_record(h, "locked", 0);
      SetLastError(saved);
      return 0;
    }
    SetLastError(saved);
  }
  if (!SendNotifyMessageA(h, U32_FOREGROUND, 0, 0)) {
    foreground_record(h, "notify", GetLastError());
    return 0;
  }
  return 1;
}
/* The window's own thread: activate it, or, when the program left it
 * hidden or disabled (a Visual Basic ThunderRT5Main), the visible enabled
 * window it owns that is highest in the stacking order, as activating a
 * hidden owner from the taskbar does (GetLastActivePopup). */
LRESULT u32_foreground_request(HWND h) {
  struct u32_window *w = u32_root(u32_window(h));
  if (!w)
    return 0;
  struct u32_window *target = w;
  if (!IsWindowVisible(w->handle) || (w->style & WS_DISABLED)) {
    target = 0;
    for (UINT i = 0; i < U32_WINDOWS; i++) {
      struct u32_window *q = &u32_windows[i];
      if (q->handle && !q->parent && q->owner == w->handle && IsWindowVisible(q->handle) &&
          !(q->style & WS_DISABLED) && (!target || q->z > target->z))
        target = q;
    }
  }
  if (!target) {
    foreground_record(h, "hidden-owner", 0);
    return 0;
  }
  return SetForegroundWindow(target->handle);
}
BOOL W32API SetForegroundWindow(HWND h) {
  U32_GUARD;
  if (h && !u32_window(h))
    return foreign_foreground(h);
  struct u32_window *w = u32_root(u32_window(h));
  /* fx-hlreturn round 4: the claimed foreground window is the foreground
   * window ("If the window was brought to the foreground, the return value
   * is nonzero"); a hidden window is never asked of the desktop. Once shown
   * (DirectDraw's SetDisplayMode), the desktop is asked as for any window. */
  if (w && w->handle == u32_claimed && !IsWindowVisible(w->handle))
    return 1;
  if (!w || !IsWindowVisible(w->handle))
    return u32_fail(1400);
  uint8_t b[8];
  desk_put32(b, 1);
  desk_put32(b + 4, 1);
  /* fx-xprocwin round 2: refused by the foreground lock, the call returns
   * zero ("If the window was not brought to the foreground, the return value
   * is zero") and the desktop flashes the window's taskbar button. */
  DWORD saved = GetLastError();
  struct u32_thread *t = w->tid == u32_tid() ? u32_existing_thread(w->tid) : 0;
  HWND outer = transfer_begin(t, w->handle); /* fx-hostred2c: one activation */
  BOOL sent = u32_wire(w, DESK_V3_ACTIVATE, b, 8, -1);
  transfer_end(t, outer);
  if (sent)
    return 1;
  if (GetLastError() == 5)
    SetLastError(saved);
  return 0;
}
/* fx-xprocwin round 3: SetActiveWindow refused by the foreground lock. The
 * window becomes the thread's active window: WH_CBT HCBT_ACTIVATE, the
 * previous window's WM_NCACTIVATE(FALSE) and WM_ACTIVATE(WA_INACTIVE), the
 * window's WM_NCACTIVATE with FALSE (its caption is drawn active only for
 * the foreground queue's active window: ReactOS co_IntSendActivateMessages
 * "Window == gpqForeground->spwndActive", Wine set_active_window
 * "hwnd == NtUserGetForegroundWindow()") and WM_ACTIVATE(WA_ACTIVE), then the
 * thread's focus moves into it. Nothing reaches the desktop: the window
 * keeps its place behind the foreground one, the foreground window and
 * WM_ACTIVATEAPP do not change. When the desktop later activates the
 * program, u32_activate_thread draws the caption active (WM_NCACTIVATE TRUE). */
void u32_activate_background(struct u32_window *w) {
  struct u32_thread *t = u32_thread();
  HWND h = w->handle;
  if (!t || w->parent || !u32_input_attached(w->tid,t->id))
    return;
  HWND old = t->input->active;
  if (old == h)
    return;
  struct {
    BOOL mouse;
    HWND active;
  } cbt = {0, old};
  if (u32_hooks(5, 5 /* HCBT_ACTIVATE */, (WPARAM)h, (LPARAM)&cbt) || !u32_window(h))
    return;
  t->input->active = h;
  t->input->active_background = h;
  u32_shared_input_set(t,CIUKI_USER_INPUT_ACTIVE);
  for (struct u32_window *o = w; o; o = u32_window(o->owner)) {
    o->last_active = h;
    if (o->owner == o->handle)
      break;
  }
  /* fx-hlreturn round 4: the claimed foreground follows the thread's
   * activation of the hidden window only; another window activated without
   * the desktop's word ends it. */
  if (old && old == u32_claimed) {
    u32_claimed = 0;
    u32_input_focus();
  }
  if (old && u32_window(old))
    SendMessageA(old, WM_NCACTIVATE, 0, (LPARAM)h), SendMessageA(old, WM_ACTIVATE, 0, (LPARAM)h);
  if (u32_window(h) && t->input->active == h)
    SendMessageA(h, WM_NCACTIVATE, 0, (LPARAM)old), SendMessageA(h, WM_ACTIVATE, 1, (LPARAM)old);
  if (!u32_window(h) || t->input->active != h)
    return;
  if (!t->input->focus || u32_root(u32_window(t->input->focus)) != w)
    SetFocus(h);
}
void u32_activate(struct u32_window *w, BOOL focused, BOOL active) {
  DWORD other = focused && u32_foreground && u32_foreground != w->handle
                    ? GetWindowThreadProcessId(u32_foreground, 0) : 0;
  u32_activate_thread(w, focused, active, other);
}
/* fx-deskfocus round 3: the thread's input takes the foreground; the capture
 * it asked for in the background (SetCapture, dormant) takes effect. A
 * capture the slot still holds for the input that lost the foreground (the
 * desktop's release has not been read yet) ends with WM_CAPTURECHANGED to its
 * window, which names the new capture window. */
static void capture_wake(struct u32_thread *t) {
  struct u32_thread *o = dormant_holder(t);
  if (!o || !u32_window(o->dormant_capture))
    return;
  HWND h = o->dormant_capture, stale = u32_capture;
  o->dormant_capture = 0;
  u32_capture = h;
  if (stale && stale != h && u32_window(stale))
    SendNotifyMessageA(stale, WM_CAPTURECHANGED, 0, (LPARAM)h);
}
/* The thread of window H no longer counts as the active application (the
 * foreground window it had is gone): its next activation sends WM_ACTIVATEAPP. */
void u32_app_inactive(HWND h) {
  struct u32_window *w = u32_window(h);
  struct u32_thread *t = w ? u32_existing_thread(w->tid) : u32_thread();
  if (t)
    t->app_active = 0, t->app_unshown = 0;
}
/* UNSHOWN: the thread's activation of a hidden window, without the desktop
 * (w32_user_display_activate_app). */
static BOOL activate_thread(struct u32_window *w, BOOL focused, BOOL active, DWORD other_tid, BOOL unshown);
static void unshown_inactive(struct u32_thread *t);
/* fx-hlreturn round 7 (review r6, finding 4): the window being activated
 * that the next deactivation of activate_thread names in its pair's lParam
 * (0: none, or another application's); read and cleared at its entry. */
static HWND activate_next;
/* fx-hostred2c: a thread's own activation of one of its windows while
 * another of its windows is active is one activation on Windows: the
 * previous window's WM_NCACTIVATE(FALSE) and WM_ACTIVATE(WA_INACTIVE) name
 * the window being activated, the new window's WM_NCACTIVATE(TRUE) and
 * WM_ACTIVATE(WA_ACTIVE) name the previous one, and the focus moves last
 * (Microsoft Learn, WM_ACTIVATE: "If the low-order word of wParam is
 * WA_INACTIVE, lParam is the handle to the window being activated"; Wine
 * 10.0 win32u/input.c set_active_window sends both pairs with the two
 * windows, then set_focus_window). The window manager answers the request
 * (u32_set_active, SetForegroundWindow) with two DESK_V3_ACTIVATE events
 * before its RESULT: focused 0 for the window that loses the focus, its
 * second word saying that the activation stays in this application thread,
 * then focused 1 for the new window (desk_focus in the window manager's
 * input.c; tests/host/win32/installers/h1_game.c activate). Taken one at a
 * time, the previous window was deactivated with lParam 0, what a program
 * reads as another application taking the activation: Wine's WINHLP32
 * (programs/winhlp32/winhelp.c WINHELP_CheckPopup) then destroyed the
 * HELP_CONTEXTPOPUP window it had just shown, before WinHelp returned. While
 * the request waits, that deactivation is held (transfer_leaving) and the
 * activation that follows it moves the activation from the held window, as
 * Windows does. Anything else ends the hold first with the deactivation as it
 * came: another deactivation, an activation that does not take place (a
 * hidden window, a WH_CBT refusal), the end of the request. Key events the
 * window manager routes between the two (held modifiers for the new window)
 * do not end it: the activation moves in one step, as SetActiveWindow does.
 * Round 2 (review rv-hostred2c, finding 2): the same holds for a change the
 * window manager starts itself (Alt+Tab, an activation it starts) between two
 * top-level windows of this thread. Wine routes a foreground change inside one thread
 * through set_active_window(hwnd) (10.0 dlls/win32u/input.c
 * set_foreground_window, lines 2145-2146), whose WM_NCACTIVATE/WM_ACTIVATE
 * to the previous window name the new one (lines 1933-1938); only a change
 * to another thread passes 0 (lines 2136-2140, WM_WINE_SETACTIVEWINDOW in
 * message.c lines 2100-2106). The window manager's deactivation names the
 * new window's thread in its third word (the 12-byte form, desk_focus), so
 * one that names this thread is held without a request too. That hold lasts
 * one read of the channel at most: the end of the pump that read it settles
 * it (u32_activate_drained), so a pair split across two reads still comes
 * as it did, with lParam 0, and no deactivation is lost or delayed. The
 * 8-byte form and a zero thread id (the H1 adapter, a system-modal overlay
 * of another program) are delivered at once, as before. */
static void transfer_settle(struct u32_thread *t) {
  HWND leaving = t ? t->transfer_leaving : 0;
  if (!leaving)
    return;
  t->transfer_leaving = 0;
  struct u32_window *w = u32_window(leaving);
  if (w && t->input->active == leaving)
    activate_thread(w, 0, t->transfer_active, t->transfer_tid, 0);
}
/* A request inside a window procedure run by an earlier one keeps its own
 * target; the outer one is restored when it ends. */
static HWND transfer_begin(struct u32_thread *t, HWND target) {
  if (!t)
    return 0;
  transfer_settle(t);
  HWND outer = t->transfer_target;
  t->transfer_target = target;
  return outer;
}
/* Round 2 (finding 3): the held deactivation runs window procedures, which
 * may set the last error; the caller reads the request's own (5: refused by
 * the foreground lock) after this returns. */
static void transfer_end(struct u32_thread *t, HWND outer) {
  if (!t)
    return;
  DWORD error = GetLastError();
  transfer_settle(t);
  SetLastError(error);
  t->transfer_target = outer;
}
/* Round 2: the end of a pump, after u32_drain_channel read the channel. A
 * hold no request of the thread waits for ends here. */
void u32_activate_drained(struct u32_thread *t) {
  if (t && !t->transfer_target)
    transfer_settle(t);
}
/* Whether W's deactivation (focused 0, ACTIVE and OTHER_TID its words) is
 * held for the activation that follows it: W is this thread's active
 * top-level window, the activation stays in this application thread and
 * nothing is held yet. During the thread's request the new window is the
 * request's target; without one the event must name this thread. */
static BOOL transfer_holds(struct u32_thread *t, const struct u32_window *w, BOOL active, DWORD other_tid) {
  if (t->transfer_leaving || !active || w->tid != t->id || w->parent || t->input->active != w->handle)
    return 0;
  if (t->transfer_target)
    return (!other_tid || other_tid == t->id) && w->handle != t->transfer_target && u32_window(t->transfer_target);
  return other_tid && other_tid == t->id;
}
void u32_activate_thread(struct u32_window *w, BOOL focused, BOOL active, DWORD other_tid) {
  struct u32_thread *t = u32_existing_thread(u32_tid());
  if (t && !focused) {
    if (transfer_holds(t, w, active, other_tid)) {
      t->transfer_leaving = w->handle;
      t->transfer_active = active;
      t->transfer_tid = other_tid;
      return;
    }
    /* review rv-hostred2c-r2 Nit 2: the settled window's procedure may destroy this event's window
     * (WINHLP32 destroys its owned popup on lParam 0); its slot is then free. */
    HWND h = w->handle;
    transfer_settle(t);
    if (u32_window(h) != w) return;
  } else if (t && t->transfer_leaving) {
    HWND leaving = t->transfer_leaving;
    if (w->handle == leaving) {
      transfer_settle(t);
      if (u32_window(leaving) != w) return;
    } else {
      t->transfer_leaving = 0;
      if (!activate_thread(w, 1, active, other_tid, 0)) {
        /* not activated: the held deactivation as it came */
        t->transfer_leaving = leaving;
        transfer_settle(t);
      }
      return;
    }
  }
  activate_thread(w, focused, active, other_tid, 0);
}
/* fx-hlreturn: DirectDraw set the exclusive level on a hidden window while
 * another application is active. Windows leaves that window hidden (Wine
 * 10.0 dlls/ddraw/tests/ddraw7.c test_window_style, run on Windows) and
 * activates it: Wine's ddraw.c ddraw_set_cooperative_level ->
 * wined3d_device_acquire_focus_window places it with SetWindowPos without
 * SWP_NOACTIVATE, and test_coop_level_activateapp finds the WM_ACTIVATEAPP
 * of it on Windows. Round 2 (review finding 4): the whole activation, in the
 * order of any other one: WM_ACTIVATEAPP, WM_NCACTIVATE, WM_ACTIVATE and the
 * focus. WM_ACTIVATEAPP alone left a program that waits for WM_ACTIVATE
 * before it sets its mode waiting for good.
 * Round 3 (finding 2): the desktop's foreground policy is asked first
 * (foreground_may). Refused, the window is activated in the background, as
 * Windows does for a thread that may not take the foreground (ReactOS
 * win32ss/user/ntuser/focus.c co_IntSetForegroundAndFocusWindow ->
 * co_IntSetActiveWindow; u32_activate_background): WM_NCACTIVATE(FALSE),
 * WM_ACTIVATE(WA_ACTIVE) and the focus, no WM_ACTIVATEAPP, so the program
 * does not believe it is the active application and its first real
 * activation sends WM_ACTIVATEAPP(TRUE).
 * Round 4 (review r3, finding 1): allowed, the window is the foreground
 * window for the program at once (the claimed foreground, internal.h
 * u32_claimed), before WM_ACTIVATEAPP is sent, as on Windows: what a program
 * does at WM_ACTIVATEAPP, at WM_ACTIVATE or at initialisation that needs the
 * foreground (DirectInput's Acquire of a DISCL_FOREGROUND device,
 * GetForegroundWindow() == hWnd) succeeds there. The desktop keeps its own
 * foreground until SetDisplayMode shows the window and asks for it; its
 * activation then changes nothing the program can see, so the program
 * receives one WM_ACTIVATE(WA_ACTIVE), as on Windows (round 3 repeated it).
 * Round 4 (finding 5): the query waits for the desktop, which dispatches
 * desktop events and runs window procedures; what it found is asked again
 * afterwards. */
static BOOL activate_app_wanted(struct u32_window *w, struct u32_thread *t) {
  return w && !w->parent && t && w->tid == t->id && !(t->app_active && t->input->active == w->handle) &&
         /* the application is the active one (ddraw native.c application_active,
          * fx-hlvideo): a window of this process has the desktop's foreground */
         !(u32_foreground && u32_window(u32_foreground)) && !IsWindowVisible(w->handle);
}
/* Round 5 (review r4, finding 1): thread T holds hidden H in the background
 * form of the exclusive level's activation (refused at SetCooperativeLevel:
 * u32_activate_background, active without the foreground). */
static BOOL unshown_background(struct u32_thread *t, HWND h) {
  return t && h && t->app_unshown == h && t->input->active == h && t->input->active_background == h && !t->app_active;
}
void W32API w32_user_display_activate_app(uintptr_t hwnd) {
  U32_GUARD;
  struct u32_window *w = u32_window((HWND)hwnd);
  struct u32_thread *t = u32_thread();
  if (!activate_app_wanted(w, t))
    return;
  HWND h = w->handle;
  BOOL may = foreground_may(h);
  if (u32_window(h) != w || !activate_app_wanted(w, t))
    return;
  if (may) {
    /* Round 5 (review r4, finding 1): refused at an earlier
     * SetCooperativeLevel, the window is the thread's active window in the
     * background; the claim ends that form first (round 6: activate_thread,
     * where every activation does), so it is a complete one. */
    activate_thread(w, 1, 1, 0, 1);
    return;
  }
  /* Round 5 (review r4, finding 2): refused again while the window is
   * already the thread's active window (the background form of an earlier
   * call): nothing is sent, as Windows activates the active window without a
   * message (Wine 10.0 set_active_window: previous == hwnd) and as round 3
   * did; ending and restarting it cleared the keyboard state on every call. */
  if (t->input->active == h) {
    t->app_unshown = h;
    return;
  }
  /* A hidden window's earlier activation made the program active; with the
   * foreground refused now it is not (w32_user_display_activate_may). */
  unshown_inactive(t);
  if (u32_window(h) != w)
    return;
  u32_activate_background(w);
  if (u32_window(h) == w && t->input->active == h)
    t->app_unshown = h;
}
/* Round 3 (review r2, finding 2): the program's own activation of a hidden
 * window (w32_user_display_activate_app) told it that it is the active
 * application, and the desktop now refuses it the foreground: it is told it
 * is not, with the messages a switch to another application sends
 * (WM_NCACTIVATE(FALSE), WM_ACTIVATE(WA_INACTIVE), WM_ACTIVATEAPP(FALSE), the
 * focus leaves; Wine 10.0 win32u/input.c set_foreground_window ->
 * WM_WINE_SETACTIVEWINDOW(0) -> set_active_window), and the claimed
 * foreground ends before them. The desktop never knew of that activation, so
 * this is the only place it can end.
 * Round 4 (review r3, finding 3): the background form ends too
 * (WM_NCACTIVATE(FALSE), WM_ACTIVATE(WA_INACTIVE), the focus leaves; no
 * WM_ACTIVATEAPP, which it never sent): the window waits shown and not active
 * (ddraw native.c unshown_show), and the user's activation of it is then a
 * complete one (WM_ACTIVATEAPP(TRUE), WM_NCACTIVATE(TRUE), WM_ACTIVATE, the
 * focus), with WM_ACTIVATE at the foreground, which a program that acquires
 * its input there needs. */
static void unshown_inactive(struct u32_thread *t) {
  struct u32_window *w = t->app_unshown ? u32_window(t->app_unshown) : 0;
  if (w && (t->app_active || t->input->active == w->handle))
    activate_thread(w, 0, 0, 0, 1);
}
/* fx-hlreturn round 7 (review r6, finding 4): the end of the background form
 * right before NEXT, the same window, gains the foreground (activate_thread).
 * Its WM_NCACTIVATE(FALSE) and WM_ACTIVATE(WA_INACTIVE) name NEXT, the window
 * being activated (Microsoft Learn, WM_ACTIVATE: "If the low-order word of
 * wParam is WA_INACTIVE, lParam is the handle to the window being
 * activated"), as round 5 sent them; round 6 sent 0, which a program reads as
 * another application taking the screen (some games pause or minimise there)
 * right before WA_ACTIVE of the same window. Wine sends no pair here
 * (win32u/input.c set_active_window: previous == hwnd): the pair itself is
 * the deviation recorded in docs/design/fullscreen-lifecycle.md. */
static void unshown_inactive_for(struct u32_thread *t, HWND next) {
  activate_next = next;
  unshown_inactive(t);
  activate_next = 0;
}
/* Round 3 (review r2, finding 2): DirectDraw is about to show and activate
 * hidden HWND for its display mode (ddraw native.c unshown_show). TRUE when
 * the desktop's foreground policy allows it now; otherwise the mode fails
 * (DDERR_NOEXCLUSIVEMODE) and the program's own activation of the window ends
 * (unshown_inactive). HOW (w32/user_surface.h): U32_DISPLAY_ASK asks the
 * policy; U32_DISPLAY_REFUSED: the activation itself was refused after the
 * policy allowed it (a change in between, or a window DirectDraw did not ask
 * for: round 5, finding 3); only the end. Round 4 (finding 3): DirectDraw then
 * shows the window without activating it and asks for the foreground once,
 * whose refusal flashes its taskbar button.
 * Round 4 (review r3, finding 5): asked on a thread other than the window's
 * (a renderer thread's SetDisplayMode), the claimed foreground ends at once
 * and the window's thread is told (U32_FOREGROUND 4, messages.c), which ends
 * its activation there: the activation messages belong to that thread.
 * Round 5 (review r4, finding 1) ended a background activation of the window
 * (refused at SetCooperativeLevel) here when the policy allowed it, and told
 * a window on another thread (U32_FOREGROUND 5). Round 6 (review r5, finding
 * 1): that end belongs to the activation itself (activate_thread), which
 * every route to the foreground passes, after the window is shown and the
 * desktop granted it; the allowed answer ends nothing.
 * Finding 4: a notice goes only when there is something to end, and one at a
 * time: a renderer that retries while the window's thread is blocked does not
 * fill that thread's queue. The window's thread runs the notice with
 * U32_DISPLAY_NOTICE_END (U32_FOREGROUND 4). */
static HWND notice_sent; /* the window a notice is on its way to */
static void foreground_notice(struct u32_window *w) {
  if (notice_sent == w->handle)
    return;
  DWORD saved = GetLastError();
  if (SendNotifyMessageA(w->handle, U32_FOREGROUND, 4, 0))
    notice_sent = w->handle;
  SetLastError(saved);
}
BOOL W32API w32_user_display_activate_may(uintptr_t hwnd, BOOL how) {
  U32_GUARD;
  struct u32_window *w = u32_window((HWND)hwnd);
  struct u32_thread *t = u32_thread();
  if (how == U32_DISPLAY_NOTICE_END) {
    /* The window's thread reads a notice (messages.c); a stale one (the
     * desktop activated the window meanwhile, or it is gone) ends nothing. */
    if (notice_sent == (HWND)hwnd)
      notice_sent = 0;
    if (!w || w->parent || !t || w->tid != t->id)
      return 0;
    if (t->app_unshown == w->handle)
      unshown_inactive(t);
    return 0;
  }
  if (!w || w->parent)
    return 1;
  BOOL own = t && w->tid == t->id;
  if (how == U32_DISPLAY_ASK && foreground_may(w->handle))
    return 1;
  if (u32_window((HWND)hwnd) != w)
    return 0;
  if (!own) {
    struct u32_thread *o = u32_existing_thread(w->tid);
    BOOL pending = u32_claimed == w->handle || (o && o->app_unshown == w->handle);
    if (u32_claimed == w->handle) {
      u32_claimed = 0;
      u32_input_focus();
    }
    if (pending)
      foreground_notice(w);
    return 0;
  }
  if (t->app_unshown == w->handle)
    unshown_inactive(t);
  return 0;
}
/* Round 2: the exclusive level of HWND ended. When the desktop never came to
 * activate a window of its thread the application is not the active one, and
 * its next activation sends WM_ACTIVATEAPP(TRUE). Nothing is sent now:
 * DDSCL_NORMAL places the window with SWP_NOACTIVATE. Round 4: the claimed
 * foreground ends with the activation it stood for, as quietly. Round 5
 * (review r4, finding 5): DirectInput is told (u32_input_focus), as at every
 * other end of the claim: a DISCL_FOREGROUND device of the window loses its
 * acquisition, and the pointer state an exclusive mouse asked for meanwhile is
 * released at the desktop (CiukiUserInputPointer). */
void W32API w32_user_display_activate_end(uintptr_t hwnd) {
  U32_GUARD;
  struct u32_window *w = u32_window((HWND)hwnd);
  struct u32_thread *t = w ? u32_existing_thread(w->tid) : 0;
  if (t && t->app_unshown == w->handle) {
    t->app_active = 0;
    if (u32_claimed == w->handle) {
      u32_claimed = 0;
      u32_input_focus();
    }
  }
}
static BOOL activate_thread(struct u32_window *w, BOOL focused, BOOL active, DWORD other_tid, BOOL unshown) {
  HWND next = focused ? 0 : activate_next; /* round 7: only the deactivation that asked for it */
  activate_next = 0;
  /* A deferred activation can outlive a hide; it cannot show or focus it. */
  if (focused && !unshown && (!IsWindowVisible(w->handle) || w->parent)) return 0;
  HWND h = w->handle;
  struct u32_thread *t = u32_thread();
  if (!t)
    return 0;
  /* fx-filedlg: a hidden window is not activated (no WM_ACTIVATE,
   * WM_SETFOCUS or focus moves into its controls) until ShowWindow,
   * SetWindowPos or SetActiveWindow activates it: the Open dialog's
   * WM_INITDIALOG creates another top-level window (OleInitialize) and
   * the desktop events dispatched meanwhile must not run the dialog's
   * focus code before its WM_INITDIALOG has stored its state. */
  if (focused && !unshown && !(w->style & WS_VISIBLE) && !w->focus_requested) {
    w->focus_other_tid = other_tid;
    w->focus_pending = active ? 2 : 1;
    return 0;
  }
  w->focus_pending = w->focus_requested = 0;
  /* fx-hlreturn round 6 (review r5, finding 1): the thread holds H in the
   * background form of the exclusive level's activation (refused at
   * SetCooperativeLevel: u32_activate_background, active without the
   * foreground), and H now gains the foreground: the claim of an allowed
   * SetCooperativeLevel, the desktop's activation after an allowed
   * SetDisplayMode (also one asked on a renderer thread), the program's own
   * ShowWindow, or the user's click on the window. Activating the thread's
   * active window again sends no WM_ACTIVATE (Wine 10.0 win32u/input.c
   * set_active_window: previous == hwnd), so a program that acquires its
   * DISCL_FOREGROUND devices at WM_ACTIVATE never saw WA_ACTIVE with the
   * foreground. Every route meets here: the background form ends first
   * (WM_NCACTIVATE(FALSE), WA_INACTIVE, the focus leaves, no WM_ACTIVATEAPP),
   * and the activation below is a complete one. Round 5 ended it only at
   * DirectDraw's two entries, before the window was shown: other routes were
   * missed, and a WA_INACTIVE handler that left exclusive mode there
   * stranded the window hidden. A handler that destroys or hides the window
   * ends this activation as at the top. */
  if (focused && active && unshown_background(t, h)) {
    unshown_inactive_for(t, h);
    if (u32_window(h) != w || (!unshown && (!IsWindowVisible(h) || w->parent)))
      return 0;
  }
  HWND old = t->input->active;
  /* fx-hlrun: WH_CBT HCBT_ACTIVATE before the window becomes the active
   * window (CBTACTIVATESTRUCT: fMouse, hWndActive); a nonzero result keeps
   * the previous active window. */
  if (focused && old != h) {
    struct {
      BOOL mouse;
      HWND active;
    } cbt = {0, old};
    if (u32_hooks(5, 5 /* HCBT_ACTIVATE */, (WPARAM)h, (LPARAM)&cbt) || !u32_window(h))
      return 0;
  }
  if (focused) {
    t->input->active = h;
    /* fx-xprocwin round 2: GetLastActivePopup of the window and its owners. */
    for (struct u32_window *o = w; o; o = u32_window(o->owner)) {
      o->last_active = h;
      if (o->owner == o->handle)
        break;
    }
    /* fx-hlreturn round 4 (review r3, finding 1): the thread's own
     * activation of a hidden window the desktop's policy allowed claims the
     * foreground for the program before any message is sent (internal.h
     * u32_claimed); the desktop's own activation of any window ends the claim,
     * and of the claimed window it changes nothing the program can see. */
    if (unshown && active && u32_claimed != h) {
      u32_claimed = h;
      u32_winevent(3 /* EVENT_SYSTEM_FOREGROUND */, h, 0);
    }
    HWND claimed = unshown ? 0 : u32_claimed;
    if (!unshown)
      u32_claimed = 0;
    if (!unshown && u32_foreground != h) {
      u32_foreground = h;
      u32_display_foreground(); /* fx-ddrawtop round 2 */
      if (claimed != h)
        u32_winevent(3 /* EVENT_SYSTEM_FOREGROUND */, h, 0);
    }
    if (!unshown)
      capture_wake(t);
  } else {
    if (t->input->active == h)
      t->input->active = 0;
    if (!active && u32_foreground == h) {
      u32_foreground = 0;
      u32_display_foreground(); /* fx-ddrawtop round 2 */
    }
    if (!active && u32_claimed == h)
      u32_claimed = 0; /* round 4: before WM_ACTIVATEAPP(FALSE) (unshown_inactive) */
  }
  u32_input_focus();
  /* fx-bc-w32q round 5: the activation messages in Windows order (Wine
   * 10.0 win32u/input.c set_active_window; the Windows-recorded
   * create_parent_window_seq of Wine's comctl32 monthcal test, Win9x
   * included): the previous window's WM_NCACTIVATE/WM_ACTIVATE, the new
   * window's WM_QUERYNEWPALETTE, WM_ACTIVATEAPP when the application gains
   * or loses the foreground, then the new window's WM_NCACTIVATE and
   * WM_ACTIVATE and last the focus. */
  BOOL changed = old != t->input->active;
  /* fx-xprocwin round 3: a window SetActiveWindow activated in the
   * background now has the foreground: its caption is drawn active. */
  BOOL background = focused && !changed && t->input->active_background == h;
  if (changed || background)
    t->input->active_background = 0;
  u32_shared_input_set(t,CIUKI_USER_INPUT_ACTIVE);
  /* fx-hlreturn round 6 (review r5, finding 4): lParam of the deactivated
   * window's pair names the window being activated, 0 when this thread loses
   * the activation (Microsoft Learn, WM_ACTIVATE: "If the low-order word of
   * wParam is WA_INACTIVE, lParam is the handle to the window being
   * activated ... This handle can be NULL"; Wine 10.0 win32u/input.c
   * set_active_window sends both with the new active window, 0 for
   * set_active_window(0)). It named the deactivated window itself. Round 7:
   * the end of the background form names the window it precedes the
   * activation of (unshown_inactive_for). */
  if (changed && old)
    SendMessageA(old, WM_NCACTIVATE, 0, (LPARAM)(focused ? h : next)),
        SendMessageA(old, WM_ACTIVATE, 0, (LPARAM)(focused ? h : next));
  /* WM_QUERYNEWPALETTE: the window is about to receive the keyboard focus
   * and may realise its logical palette in the foreground. */
  if (focused && old != h && u32_window(h))
    SendMessageA(h, WM_QUERYNEWPALETTE, 0, 0);
  /* fx-deskfocus round 3: per thread, as Wine's old_thread != new_thread.
   * fx-hlreturn round 3 (review r2, finding 5): read after the window
   * procedures above, which run without the USER lock: the end of an
   * exclusive level on another thread (w32_user_display_activate_end) can
   * clear it meanwhile, and the activation must then send WM_ACTIVATEAPP. */
  BOOL was_app = t->app_active;
  if (!unshown || !focused)
    t->app_unshown = 0; /* the desktop's own word, or the end of the thread's own activation */
  else if (!was_app || t->app_unshown)
    t->app_unshown = h;
  if (was_app != active) {
    t->app_active = active;
    for (UINT i = 0; i < U32_WINDOWS; i++)
      if (u32_windows[i].handle && !u32_windows[i].parent && u32_windows[i].tid == w->tid)
        SendNotifyMessageA(u32_windows[i].handle, WM_ACTIVATEAPP, active, other_tid);
  }
  if (changed && focused && u32_window(h))
    SendMessageA(h, WM_NCACTIVATE, 1, (LPARAM)old),
        SendMessageA(h, WM_ACTIVATE, 1, (LPARAM)old);
  else if (background && u32_window(h))
    SendMessageA(h, WM_NCACTIVATE, 1, 0);
  if (focused) {
    if (!u32_window(h) || t->input->active != h)
      return 1;
    if (!t->input->focus || u32_root(u32_window(t->input->focus)) != w)
      SetFocus(h);
  } else if (t->input->focus && u32_root(u32_window(t->input->focus)) == w) {
    SetFocus(0);
    /* fx-deskfocus round 2: pointer interaction (capture, ClipCursor) belongs
     * to the thread input and survives an activation of another window of
     * the same thread input: this thread, or a thread attached to it by
     * AttachThreadInput (Wine 10.0 server/queue.c thread_input: capture is
     * per thread input; set_foreground_input resets the clip only when the
     * foreground input changes; a disabled owner is cancelled by
     * EnableWindow's WM_CANCELMODE, windows.c). Activating a window of
     * another thread input of this application (OTHER_TID names that
     * window's thread; the desktop applied the same rule and told the
     * holder with DESK_V3_POINTER_STATE) cancels pointer interaction
     * without resetting the keyboard queue. */
    if (active) {
      if (other_tid && !u32_input_attached(other_tid, t->id))
        clear_input(0);
    } else
      u32_clear_input();
  }
  return 1;
}
HWND W32API GetCapture(void) {
  U32_GUARD;
  struct u32_thread *t=u32_thread();
  if(u32_input_current(t))   /* fx-q3load: a shared group's capture is the desktop's */
    return (HWND)(uintptr_t)t->input_reply.capture;
  return u32_capture_of(t);   /* fx-deskfocus round 3: the thread input's own capture */
}
/* fx-hlperf: the last pointer state the desktop confirmed for one window
 * (its wire id and generation, the 20-byte POINTER payload). Half-Life sets
 * the same ClipCursor rectangle once a frame; each call was a synchronous
 * desktop round trip (trial upd12t: 13-61 POINTER requests every 2 s while
 * playing). An identical state is not asked again: the cursor is already
 * confined to that rectangle (Wine 10.0 server/queue.c set_clip_rectangle
 * stores the same rectangle and warps only a cursor outside it).
 * The desktop answers every accepted POINTER request with
 * DESK_V3_POINTER_STATE carrying the new flags just before its RESULT
 * (apps/desktop/client.c), and sends one whenever it changes or releases a
 * window's pointer state itself (desk_v3_pointer_release). Each one read from
 * the channel, in channel order, forgets the confirmation and is remembered
 * (u32_pointer_state_seen). A request is confirmed only when the newest state
 * read once its RESULT is in names its window with its flags: a release the
 * same drain read after the RESULT leaves it unconfirmed. */
static struct {
  BOOL valid;
  DWORD wire, generation;
  uint8_t payload[20];
} pointer_confirmed;
static DWORD pointer_state_wire, pointer_state_flags;
void u32_pointer_state_seen(DWORD wire, DWORD flags) {
  pointer_confirmed.valid = 0;
  pointer_state_wire = wire;
  pointer_state_flags = flags;
}
static BOOL pointer_wire(struct u32_window *w, const uint8_t *b) {
  if (pointer_confirmed.valid && pointer_confirmed.wire == w->wire &&
      pointer_confirmed.generation == w->generation) {
    UINT k = 0;
    while (k < 20 && pointer_confirmed.payload[k] == b[k])
      k++;
    if (k == 20)
      return 1;
  }
  pointer_confirmed.valid = 0;
  pointer_state_wire = 0;
  u32_pointer_changing++;
  BOOL ok = u32_wire(w, DESK_V3_POINTER, b, 20, -1);
  u32_pointer_changing--;
  if (ok && w->wire && pointer_state_wire == w->wire && pointer_state_flags == desk_get32(b)) {
    pointer_confirmed.wire = w->wire;
    pointer_confirmed.generation = w->generation;
    for (UINT k = 0; k < 20; k++)
      pointer_confirmed.payload[k] = b[k];
    pointer_confirmed.valid = 1;
  }
  return ok;
}
/* fx-hlreturn round 7 (review r6, finding 2): the request for the pointer
 * state RELATIVE and EXCLUSIVE describe, given explicitly; pointer_request
 * passes the process's own (relative_window, u32_input_exclusive). */
static BOOL pointer_request_state(HWND h, BOOL capture, HWND relative, HWND exclusive) {
  if (exclusive)
    h = exclusive;
  else if (!h)
    h = relative;
  struct u32_window *w = u32_root(u32_window(h));
  if (!w)
    return h ? 0 : 1;
  uint8_t b[20];
  if (exclusive) {
    RECT client;
    GetClientRect(h, &client);
    desk_put32(b, DESK_V3_CAPTURE | DESK_V3_CLIP | DESK_V3_RELATIVE |
                      DESK_V3_HIDDEN);
    desk_put32(b + 4, 0);
    desk_put32(b + 8, 0);
    desk_put32(b + 12, client.right);
    desk_put32(b + 16, client.bottom);
    return pointer_wire(w, b);
  }
  /* V3 requires capture or clip with RELATIVE. A nonexclusive reader uses
   * the ordinary screen bounds when no ordinary capture/clip exists. */
  BOOL screen_clip = relative && !capture && !clipped;
  BOOL use_clip = clipped || screen_clip;
  RECT bounds = clipped ? clip : (RECT){0, 0, u32_screen_w, u32_screen_h};
  desk_put32(b, (capture ? DESK_V3_CAPTURE : 0) |
                    (use_clip ? DESK_V3_CLIP : 0) |
                    (relative ? DESK_V3_RELATIVE : 0));
  POINT origin = u32_surface_origin(w);
  desk_put32(b + 4, use_clip ? bounds.left - origin.x : 0);
  desk_put32(b + 8, use_clip ? bounds.top - origin.y : 0);
  desk_put32(b + 12, use_clip ? bounds.right - bounds.left : 0);
  desk_put32(b + 16, use_clip ? bounds.bottom - bounds.top : 0);
  return pointer_wire(w, b);
}
static BOOL pointer_request(HWND h, BOOL capture) {
  return pointer_request_state(h, capture, relative_window, u32_input_exclusive);
}
/* fx-hlreturn round 5 (review r4, finding 5): the window whose pointer state
 * this process asked for while the desktop's foreground was not its own (a
 * DirectInput mouse acquired during a claimed foreground, internal.h
 * u32_claimed). The desktop keeps such a state dormant in the window's record
 * and applies it when that input becomes the foreground one
 * (apps/desktop/client.c DESK_V3_POINTER, input.c desk_pointer_wake). It
 * releases an active state itself when the foreground leaves
 * (desk_v3_pointer_release), never a dormant one, so the release is sent here
 * when the state ends; otherwise the user's click applied a hidden, relative,
 * clipped pointer that USER no longer knew of. Wine 10.0 dlls/dinput/mouse.c
 * mouse_unacquire releases the clip of an exclusive mouse (ClipCursor(NULL)). */
static HWND pointer_dormant;
/* The release of the dormant state of window H at the desktop: its record
 * without the relative or exclusive state (flags 0, or the ClipCursor
 * rectangle that still applies, as pointer_request sends it).
 * Round 7 (review r6, finding 2): built from explicit arguments. The request
 * waits for the desktop's answer, pumping and dropping USER (u32_wire): a
 * desktop activation dispatched there can run the program's WM_ACTIVATE, whose
 * DirectInput re-acquire sets a new pointer state (CiukiUserInputPointer).
 * Round 6 cleared both globals around the request and wrote the saved values
 * back after it, over that new state, so USER and the desktop's record
 * disagreed until the next Acquire (and other threads saw no state meanwhile). */
static void pointer_release_dormant(HWND h) {
  DWORD saved = GetLastError();
  (void)pointer_request_state(h, 0, 0, 0);
  SetLastError(saved);
}
BOOL W32API CiukiUserInputPointer(HWND hwnd, UINT flags) {
  U32_GUARD;
  if (flags & ~3u || (flags && !u32_window(hwnd)))
    return 0;
  HWND old = relative_window, exclusive = u32_input_exclusive, dormant = pointer_dormant;
  if (!flags && (!u32_foreground || (!old && !exclusive))) {
    relative_window = 0;
    u32_input_exclusive = 0;
    pointer_dormant = 0;
    if (dormant && !u32_foreground && u32_window(dormant))
      pointer_release_dormant(dormant);
    if (exclusive)
      u32_cursor_publish(); /* fx-gamecursor */
    return 1;
  }
  relative_window = flags & 1 ? hwnd : 0;
  u32_input_exclusive = flags & 2 ? hwnd : 0;
  HWND target = u32_input_exclusive ? u32_input_exclusive
                : u32_capture       ? u32_capture
                : u32_foreground    ? u32_foreground
                                    : old;
  if (!pointer_request(target, !!u32_capture)) {
    relative_window = old;
    u32_input_exclusive = exclusive;
    return 0;
  }
  pointer_dormant = !u32_foreground && (relative_window || u32_input_exclusive) ? target : 0;
  /* fx-hlreturn round 6 (review r5, finding 5): the state just asked for is
   * another window's (the desktop activated a window of this process on
   * another thread input while the claim held the dormant one): the desktop
   * replaces the dormant record only within the same thread input
   * (apps/desktop/client.c DESK_V3_POINTER), so the old one is released here,
   * or the window's later activation applied a hidden, relative, clipped
   * pointer that no device held (desk_pointer_wake). Nothing is sent outside
   * a dormant state. */
  if (dormant && u32_window(dormant) && u32_root(u32_window(dormant)) != u32_root(u32_window(target)))
    pointer_release_dormant(dormant);
  /* fx-gamecursor: the exclusive window's thread counts one lower (icons.c). */
  if (u32_input_exclusive != exclusive)
    u32_cursor_publish();
  return 1;
}
/* fx-deskfocus round 3: a capture request from a background thread input
 * carries the capture alone (the clip and the relative pointer of this
 * process belong to the foreground input), and the desktop keeps it dormant. */
static BOOL pointer_request_capture(HWND h, BOOL capture) {
  struct u32_window *w = u32_root(u32_window(h));
  if (!w)
    return 0;
  uint8_t b[20] = {0};
  desk_put32(b, capture ? DESK_V3_CAPTURE : 0);
  return pointer_wire(w, b);
}
HWND W32API SetCapture(HWND h) {
  U32_GUARD;
  struct u32_window *w = u32_window(h);
  if (!w) {
    u32_fail(1400);
    return 0;
  }
  struct u32_thread *t = u32_thread();
  HWND old = GetCapture();
  if (old == h)
    return old;
  BOOL background = input_in_background(t);
  if (!(background ? pointer_request_capture(h, 1) : pointer_request(h, 1)))
    return 0;
  if (background) {
    /* Dormant: this input's capture waits for its activation; a capture the
     * slot still holds for this input (the desktop's release has not been
     * read yet) is replaced. */
    struct u32_window *slot = u32_window(u32_capture);
    if (slot && (slot->tid == t->id || u32_input_attached(slot->tid, t->id)))
      u32_capture = 0;
    struct u32_thread *holder = dormant_holder(t);
    if (holder && holder != t)
      holder->dormant_capture = 0;
    t->dormant_capture = h;
  } else {
    struct u32_thread *holder = dormant_holder(t);
    if (holder)
      holder->dormant_capture = 0;
    u32_capture = h;
  }
  u32_shared_input_set(t,CIUKI_USER_INPUT_CAPTURE);
  if (old && old != h)
    SendMessageA(old, WM_CAPTURECHANGED, 0, (LPARAM)h);
  return old;
}
BOOL W32API ReleaseCapture(void) {
  U32_GUARD;
  struct u32_thread *t = u32_thread();
  HWND old = GetCapture();
  if (old) {
    if(!u32_window(old))return (BOOL)SendMessageA(old,U32_FOREGROUND,3,0);
    struct u32_thread *holder = dormant_holder(t);
    BOOL dormant = holder && holder->dormant_capture == old;
    if (!(dormant ? pointer_request_capture(old, 0) : pointer_request(old, 0)))
      return 0;
    if (dormant)
      holder->dormant_capture = 0;
    else
      u32_capture = 0;
    u32_shared_input_set(t,CIUKI_USER_INPUT_CAPTURE);
    SendMessageA(old, WM_CAPTURECHANGED, 0, 0);
  }
  return 1;
}
BOOL W32API ClipCursor(const RECT *r) {
  U32_GUARD;
  if (r && IsRectEmpty(r))
    return u32_fail(87);
  /* fx-hlrun: NULL frees the cursor (Microsoft ClipCursor); a cursor that
   * is not confined stays as it is and the desktop is not asked again
   * (Half-Life's launcher calls ClipCursor(NULL) on every idle pass). */
  if (!r && !clipped)
    return 1;
  RECT old = clip;
  BOOL prev = clipped;
  HWND old_window = clip_window;
  clipped = !!r;
  clip_window = r ? u32_foreground : 0;
  if (r)
    clip = *r;
  if (!pointer_request(u32_foreground, !!u32_capture)) {
    clip = old;
    clipped = prev;
    clip_window = old_window;
    return 0;
  }
  return 1;
}
BOOL W32API GetClipCursor(RECT *r) {
  U32_GUARD;
  if (!r)
    return u32_fail(87);
  if (u32_input_exclusive) {
    GetClientRect(u32_input_exclusive, r);
    POINT origin = {0, 0};
    ClientToScreen(u32_input_exclusive, &origin);
    OffsetRect(r, origin.x, origin.y);
  } else
    *r = clipped ? clip : (RECT){0, 0, u32_screen_w, u32_screen_h};
  return 1;
}
/* fx-deskfocus: the desktop changed or released the pointer state of window W
 * itself (a mode change, activation of another application, Alt+Tab, the
 * Start menu, a modal window): FLAGS is what remains (DESK_V3_POINTER_STATE).
 * Windows resets the cursor clip when the foreground thread input changes
 * (Wine 10.0 server/queue.c set_foreground_input: set_clip_rectangle(NULL))
 * and a display change by an application does the same (win32u/sysparams.c
 * display_mode_changed: NtUserClipCursor(NULL)); GetClipCursor then reports
 * the screen, and no later request may send the old rectangle again. The
 * relative and exclusive (DirectInput) acquisitions end with the pointer the
 * desktop took back. The capture itself is handled by the caller. */
void u32_pointer_state_lost(struct u32_window *w, DWORD flags) {
  /* fx-deskfocus round 3: a dormant capture the desktop dropped (another
   * window of its thread input replaced it, or its window went). */
  for (UINT i = 0; !(flags & DESK_V3_CAPTURE) && i < U32_THREADS; i++) {
    struct u32_thread *o = u32_thread_slot(i);
    HWND old = o ? o->dormant_capture : 0;
    if (old && u32_root(u32_window(old)) == w) {
      o->dormant_capture = 0;
      SendNotifyMessageA(old, WM_CAPTURECHANGED, 0, 0);
    }
  }
  if (!(flags & DESK_V3_CLIP) && clipped && clip_window &&
      u32_root(u32_window(clip_window)) == w) {
    clipped = 0;
    clip_window = 0;
  }
  if (flags & DESK_V3_RELATIVE)
    return;
  if (relative_window && u32_root(u32_window(relative_window)) == w)
    relative_window = 0;
  if (u32_input_exclusive && u32_root(u32_window(u32_input_exclusive)) == w) {
    u32_input_exclusive = 0;
    u32_cursor_publish();
  }
}
void u32_input_window_destroyed(HWND h) {
  for (UINT i = 0; i < U32_THREADS; i++) {
    struct u32_thread *o = u32_thread_slot(i);
    if (o && o->dormant_capture == h)
      o->dormant_capture = 0;   /* fx-deskfocus round 3 */
    if (o && h && o->app_unshown == h)
      o->app_active = 0, o->app_unshown = 0;   /* fx-hlreturn round 2 */
  }
  if (h && u32_claimed == h)
    u32_claimed = 0;   /* fx-hlreturn round 4: windows.c then tells DirectInput (u32_input_focus) */
  /* Round 5: the desktop drops the window's record at CLOSED; a notice on its
   * way to it finds no window (u32_invoke). */
  if (h && pointer_dormant == h) pointer_dormant = 0;
  if (h && notice_sent == h) notice_sent = 0;
  /* The desktop retires the authoritative pointer at CLOSED. Retire USER's
   * aliases too, so a later window cannot reissue a dead HWND's capture. */
  if (relative_window == h) relative_window = 0;
  if (u32_input_exclusive == h) u32_input_exclusive = 0;
  if (clip_window == h) { clipped = 0; clip_window = 0; }
}
/* fx-wormsmouse: one cursor position. Windows 98 keeps a single system
 * cursor position, which the mouse moves at interrupt time and SetCursorPos
 * sets; GetCursorPos returns it (Microsoft Learn, GetCursorPos; GetMessagePos
 * is the position of the last retrieved message). Wine 10.0: NtUserSetCursorPos
 * is a synchronous server set_cursor request, whose set_cursor_pos sets the
 * desktop's cursor and queues a WM_MOUSEMOVE at it (merged into the newest
 * queued one, merge_mousemove); NtUserGetCursorPos reads that position.
 * While the kernel routes this process's mouse (proc/lease_input.c) the
 * route's position is that one position: SetCursorPos sets it in the
 * kernel, in the route's own exclusion (the old DESK_V3_WARP reached only
 * the desktop, which no longer moves the routed mouse: Worms Armageddon's
 * recentring camera ran away, trial upd12t), and GetCursorPos reads it,
 * unread motion included. Coordinates are the route window's surface
 * coordinates, as its records carry them; a window the kernel no longer
 * routes to answers EAGAIN with the current one, and the call is made once
 * more. 0, or the kernel's negative errno (ENODEV: no route for this
 * process). */
static DWORD lease_cursor_window;
static BOOL desktop_warp(struct u32_window *w, POINT screen, const uint8_t *b); /* fx-wormsmouse round 5 */
static struct u32_window *lease_cursor_root(DWORD wire) {
  /* fx-hlfps: the slot found last is asked first (GoldSrc's mouse reads and
   * recentres the cursor twice a frame: four searches of every window). A
   * desktop window id names one window at most (desktop.c u32_create_wire
   * skips every id a window with a handle holds), so a slot that still
   * matches is the one the search would return. */
  static UINT slot;
  if (wire && slot < u32_window_end) {
    const struct u32_window *w = &u32_windows[slot];
    if (w->handle && !w->parent && !w->destroying && w->wire == wire)
      return &u32_windows[slot];
  }
  if (wire)
    U32_EACH_WINDOW(i) /* fx-hlfps: the windows in use only */
      if (u32_windows[i].handle && !u32_windows[i].parent && !u32_windows[i].destroying &&
          u32_windows[i].wire == wire) {
        slot = i;
        return &u32_windows[i];
      }
  HWND target = u32_input_exclusive ? u32_input_exclusive : u32_capture ? u32_capture : u32_foreground;
  return u32_root(u32_window(target));
}
#ifdef CIUKI_W32_QUEUE_CURSOR
/* fx-cursorshm: Wine 10.0 win32u/input.c get_cursor_pos and
 * winstation.c get_shared_desktop. The kernel writes the process page
 * with IRQs off. Sample the window with the coordinates, even if the
 * calling thread has no message queue. Zero sequence is a legacy page. */
static int lease_cursor_snapshot(struct ciuki_input_lease_cursor *c) {
  const volatile struct ciuki_w32_queue_status *page = u32_queue_page();
  if (!page)
    return -38;
  const volatile struct ciuki_w32_queue_cursor *s =
      (const volatile void *)((uintptr_t)page + CIUKI_W32_QUEUE_CURSOR);
  /* fx-cursorshm review r1: bounded; with no stable snapshot the
   * descriptor read (one gate call) is authoritative. */
  for (unsigned tries = 0; tries < 64; tries++) {
    uint32_t seq = __atomic_load_n(&s->sequence, __ATOMIC_ACQUIRE);
    if (!seq)
      return -38;
    if (seq & 1) {
      __asm__ __volatile__("rep; nop"); /* PAUSE, valid on every i686 */
      continue;
    }
    uint32_t armed = __atomic_load_n(&s->armed, __ATOMIC_RELAXED);
    c->window = __atomic_load_n(&s->window, __ATOMIC_RELAXED);
    c->x = __atomic_load_n(&s->x, __ATOMIC_RELAXED);
    c->y = __atomic_load_n(&s->y, __ATOMIC_RELAXED);
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    if (__atomic_load_n(&s->sequence, __ATOMIC_RELAXED) == seq)
      return armed ? 0 : -19;
  }
  return -38; /* no stable snapshot: the descriptor read is authoritative */
}
#endif
static int lease_cursor(UINT flags, POINT *screen) {
#ifndef CIUKI_INPUT_LEASE_CURSOR_FD
  (void)flags;
  (void)screen;
  return -38; /* ENOSYS: an SDK without fx-wormsmouse */
#else
  if (!u32_display_leased())
    return -19; /* ENODEV: no lease, no route */
  for (UINT attempt = 0; attempt < 2; attempt++) {
    struct ciuki_input_lease_cursor c = {.size = sizeof(c), .flags = flags};
    int r = -38; /* ENOSYS: missing page or old kernel */
    if (flags) {
      struct u32_window *root = lease_cursor_root(lease_cursor_window);
      POINT origin = root ? u32_surface_origin(root) : (POINT){0, 0};
      c.x = screen->x - origin.x;
      c.y = screen->y - origin.y;
      c.window = lease_cursor_window;
    }
#ifdef CIUKI_W32_QUEUE_CURSOR
    else
      r = lease_cursor_snapshot(&c);
#endif
    if (r == -38)
      r = (int)u32_backend.gate(CIUKI_SYS_INPUT_READ, (DWORD)CIUKI_INPUT_LEASE_CURSOR_FD, U32_PTR(&c),
                                sizeof(c));
    if (r && r != -11 /* EAGAIN */)
      return r;
    lease_cursor_window = c.window;
    if (r)
      continue;
    struct u32_window *root = lease_cursor_root(c.window);
    POINT origin = root ? u32_surface_origin(root) : (POINT){0, 0};
    *screen = (POINT){c.x + origin.x, c.y + origin.y};
    return 0;
  }
  return -11;
#endif
}
BOOL W32API SetCursorPos(int x, int y) {
  U32_GUARD;
  struct u32_window *w = u32_window(u32_foreground);
  if (!w)
    return u32_fail(5);
  RECT bounds;
  GetClipCursor(&bounds);
  if (x < bounds.left)
    x = bounds.left;
  if (y < bounds.top)
    y = bounds.top;
  if (x >= bounds.right)
    x = bounds.right - 1;
  if (y >= bounds.bottom)
    y = bounds.bottom - 1;
  /* fx-wormsmouse: the routed mouse's position is the kernel's; the route
   * queues the WM_MOUSEMOVE at the new position itself. The desktop's copy
   * is read back when the route is renewed or disarmed (input.c
   * lease_route_apply), as for every routed motion. */
  POINT at = {x, y};
  int routed = lease_cursor(CIUKI_INPUT_LEASE_CURSOR_WARP, &at);
  if (!routed) {
    u32_pointer = at;
    return 1;
  }
  /* fx-wormsmouse round 3 (review finding 1): the desktop's warp only when
   * this process has no route: ENODEV (no lease, or not the route's holder),
   * EBADF (a kernel without the pseudo descriptor), ENOSYS (an SDK without
   * it). A route that moved to another window under both attempts (EAGAIN)
   * or refused the record keeps its position: DESK_V3_WARP would move only
   * the desktop's copy, the round-1 defect, reported as success. The call
   * fails as this function's other refusal does (ERROR_ACCESS_DENIED); the
   * game's next SetCursorPos tries again. */
  if (routed != -19 && routed != -9 && routed != -38)
    return u32_fail(5);
  POINT p = {x, y};
  ScreenToClient(w->handle, &p);
  uint8_t b[8];
  desk_put32(b, p.x);
  desk_put32(b + 4, p.y);
  /* fx-wormsmouse: the mouse move at the new position (desktop.c), in the
   * receiving thread's queue (round 3); round 4: the events pending from
   * before the warp keep their positions; round 5: the cursor, the receiver
   * and the move change where the warp's RESULT is read (desktop_warp). */
  return desktop_warp(w, (POINT){x, y}, b);
}
BOOL W32API GetCursorPos(POINT *p) {
  U32_GUARD;
  if (!p)
    return u32_fail(87);
  POINT at;
  if (!lease_cursor(0, &at)) { /* fx-wormsmouse: the routed position, now */
    *p = at;
    return 1;
  }
  *p = u32_pointer;
  return 1;
}
/* fx-mdi: the topmost top-level window under the point, then down its
 * tree: the highest visible, enabled child under the point inside its
 * parent's client area, and so on (Microsoft Learn, WindowFromPoint and
 * ChildWindowFromPoint). Overlapping children (MDI documents) follow their
 * own stacking, not the order of creation of their descendants.
 * fx-sfix-r7 (review P1): the candidates are taken in Wine's order (Wine
 * 10.0 server/window.c get_window_children_from_point: a window's children
 * before the window itself, siblings from the top of the Z order down) and
 * each is sent WM_NCHITTEST; one that answers HTTRANSPARENT is passed over
 * for the next candidate (Wine 10.0 dlls/win32u/window.c window_from_point;
 * Microsoft Learn, WM_NCHITTEST: "HTTRANSPARENT: In a window currently
 * covered by another window in the same thread, the message will be sent to
 * underlying windows in the same thread until one of them returns a code
 * that is not HTTRANSPARENT"). A window of another thread is taken as
 * HTCLIENT, unasked, as Wine does. Children are created at the bottom of the
 * Z order, so a group box, an SS_ETCHEDFRAME static or a tab control
 * created before the controls it frames lies above them; without this the
 * controls under it were unclickable. Hidden and disabled windows are never
 * candidates ("WindowFromPoint does not retrieve a handle to a hidden or
 * disabled window"). */
static BOOL point_candidate(struct u32_window *w, HWND parent, POINT p) {
  RECT r;
  return w->handle && w->parent == parent && (w->style & WS_VISIBLE) &&
         !(w->style & (WS_DISABLED|WS_MINIMIZE)) && GetWindowRect(w->handle, &r) && PtInRect(&r, p);
}
/* A candidate's place in the Z order (parent 0: the top-level windows,
 * WS_EX_TOPMOST above the others), unique by its table index. */
static uint64_t point_rank(HWND parent, UINT i) {
  struct u32_window *w = &u32_windows[i];
  uint64_t z = (uint64_t)w->z + (!parent && (w->exstyle & WS_EX_TOPMOST) ? 0x100000000ull : 0);
  return z << 16 | i;
}
/* The next candidate below rank limit among parent's children, or -1. */
static int point_next(HWND parent, POINT p, uint64_t limit) {
  int best = -1;
  uint64_t best_rank = 0;
  for (UINT i = 0; i < U32_WINDOWS; i++) {
    if (!point_candidate(&u32_windows[i], parent, p))
      continue;
    uint64_t rank = point_rank(parent, i);
    if (rank < limit && (best < 0 || rank > best_rank))
      best = (int)i, best_rank = rank;
  }
  return best;
}
/* 1: h answers HTTRANSPARENT to WM_NCHITTEST (or vanished while asked). */
static BOOL point_transparent(HWND h, POINT p) {
  struct u32_window *w = u32_window(h);
  if (!w)
    return 1;
  if (w->tid != u32_tid())
    return 0;
  LRESULT r = SendMessageA(h, WM_NCHITTEST, 0, (LPARAM)((uint16_t)p.x | ((uint32_t)(uint16_t)p.y << 16)));
  point_hit_window = h;
  point_hit = r;
  return (int)r == HTTRANSPARENT || !u32_window(h);
}
static HWND point_search(HWND parent, POINT p, UINT depth) {
  if (depth >= U32_WINDOWS)
    return 0;
  uint64_t limit = ~(uint64_t)0;
  for (int i; (i = point_next(parent, p, limit)) >= 0;) {
    struct u32_window *w = &u32_windows[i];
    HWND h = w->handle;
    limit = point_rank(parent, (UINT)i);
    RECT client;
    GetClientRect(h, &client);
    POINT o = u32_origin(w);
    OffsetRect(&client, o.x, o.y);
    if (PtInRect(&client, p)) {
      HWND inner = point_search(h, p, depth + 1);
      if (inner)
        return inner;
    }
    if (!point_transparent(h, p))
      return h;
  }
  return 0;
}
/* fx-xprocwin round 2: which process's window is on top at a point only the
 * desktop knows (DESK_V3_WINDOW_AT); below another process's top-level
 * window the window server's children answer (foreign.c). This process's own
 * windows, and a desktop that does not answer, keep the local search with
 * its WM_NCHITTEST transparency.
 * fx-wormsmouse round 4 (review finding 2): each request waits for its own
 * answer. The desktop answers with the request's token (apps/desktop/
 * client.c: desk_v3_message(..., p.request, 0, 0) before v3_reply), and
 * whichever thread pumps the channel while USER is released in the wait
 * (desktop.c u32_wire_token) stores it in the record of that token. One
 * process-wide answer let a second thread's query, or a late answer to a
 * query that had timed out, be taken for the first caller's point.
 * Round 5 (review finding P1): the records are USER heap blocks that carry
 * their thread's ID, linked under USER. A thread terminated during the wait
 * (TerminateThread; ExitThread from a procedure the wait pumped) never
 * unlinks its record and its stack goes back to the kernel: the thread
 * cleanup (desktop.c u32_desktop_cleanup) frees that thread's records,
 * reading only the heap, as fx-exitq3b requires of every cleanup path. A
 * record also carries a SetCursorPos (desktop_warp): its DESK_V3_WARP token
 * and point; round 6: the desktop answers the window at the point with that
 * token (protocol.h DESK_V3_WINDOW_AT), and a record whose thread ended
 * before the warp's RESULT stays, orphaned, until that RESULT applies it. */
struct window_at_wait {
  struct window_at_wait *next;
  DWORD tid;
  DWORD token; /* the DESK_V3_WINDOW_AT request */
  BOOL answered;
  uint32_t hwnd;
  DWORD warp; /* round 5: the DESK_V3_WARP request (0: WindowFromPoint, or applied) */
  POINT to;
  BOOL orphan; /* round 6: its thread ended; the warp's RESULT frees it */
};
static struct window_at_wait *window_at_waits;
static struct window_at_wait *window_at_open(void) {
  struct window_at_wait *w = u32_alloc(sizeof(*w));
  if (!w)
    return 0;
  w32_fill(w, 0, sizeof(*w));
  w->tid = u32_tid();
  w->next = window_at_waits;
  window_at_waits = w;
  return w;
}
static void window_at_close(struct window_at_wait *w) {
  struct window_at_wait **link = &window_at_waits;
  while (*link && *link != w)
    link = &(*link)->next;
  if (*link)
    *link = w->next;
  u32_free(w);
}
/* Round 6 (review 4, finding 3): a terminated thread's SetCursorPos whose
 * RESULT has not been read is kept: the desktop applied (or will apply) the
 * warp, and its RESULT moves this process's cursor and queues the move for
 * the surviving threads (u32_warp_result), as Wine's set_cursor request
 * completes in the server whatever happens to the caller. Only the record
 * is touched (heap), never the dead thread's stack. TID 0 (the process
 * detaches) frees every record. */
void u32_window_at_cleanup(DWORD tid) {
  struct window_at_wait **link = &window_at_waits;
  while (*link) {
    struct window_at_wait *w = *link;
    if (tid && w->tid == tid && w->warp && !w->orphan) {
      w->orphan = 1;
      link = &w->next;
    } else if (!tid || (w->tid == tid && !w->orphan)) {
      *link = w->next;
      u32_free(w);
    } else
      link = &w->next;
  }
}
void u32_window_at_answer(const struct desk_packet *p) {
  for (struct window_at_wait *w = window_at_waits; w; w = w->next)
    if ((w->token && w->token == p->request) || (w->warp && w->warp == p->request)) {
      w->hwnd = p->values[0];
      w->answered = 1;
      return;
    }
  /* No caller waits for this token (it gave up after two seconds): dropped. */
}
/* Whether another process's visible top-level window covers P, from the
 * window server (no desktop round trip). Delphi's TApplication.Idle
 * (DoMouseIdle, FindDragTarget) calls WindowFromPoint after every message
 * batch: a desktop request there each time kept Inno Setup's wizard
 * repainting and its census run never saw it still (fx-xprocwin round 2).
 * Round 5: TOPMOST asks only for a window with WS_EX_TOPMOST (over a window
 * only a topmost one can cover). Round 6 (review 4, finding 2): the tree is
 * read at every call. Its answer was kept 250 ms per point, so a window
 * another process showed meanwhile, topmost or not, was not seen: Windows
 * 98's WindowFromPoint walks the one window list at the call (Wine 10.0
 * win32u/window.c window_from_point lists the windows at the point from the
 * server each time). One w32srv request (W32R_WINDOW_CHILDREN, one page for
 * up to W32R_DATA bytes of records) per call; the cost is in
 * docs/validation/fx-wormsmouse.md, round 6. */
static BOOL foreign_covers(POINT p, BOOL topmost) {
  BOOL covered = 0, covered_topmost = 0;
  struct u32_tree t;
  if (u32_tree_read(0, 0, &t)) {
    for (UINT i = 0; i < t.count && !covered_topmost; i++) {
      const struct w32r_window *v = &t.items[i].v;
      RECT r = {v->window_left, v->window_top, v->window_right, v->window_bottom};
      if (!u32_window(u32_hwnd_of(v->hwnd)) && (v->flags & (WS_VISIBLE | WS_MINIMIZE)) == WS_VISIBLE &&
          PtInRect(&r, p)) {
        covered = 1;
        covered_topmost = (v->exstyle & WS_EX_TOPMOST) != 0;
      }
    }
    u32_tree_free(&t);
  }
  return topmost ? covered_topmost : covered;
}
/* The top-level window the desktop names at P (DESK_V3_WINDOW_AT); 0 when
 * the desktop did not answer. The wait releases USER: no window-table
 * pointer a caller holds is valid after it. Round 7: BELOW, when not 0, is
 * a window passed over at P; the desktop names the next window down its
 * order (protocol.h). */
static BOOL desktop_window_at(POINT p, HWND below, HWND *at) {
  *at = 0;
  uint8_t data[12];
  desk_put32(data, (uint32_t)p.x);
  desk_put32(data + 4, (uint32_t)p.y);
  desk_put32(data + 8, U32_PTR(below));
  static struct u32_window context; /* see u32_input_setting: 4 KiB frame limit; always zero */
  w32_fill(&context, 0, sizeof(context));
  struct window_at_wait *wait = window_at_open();
  if (!wait)
    return 0;
  /* The token is stored before the wait pumps (u32_wire_token). */
  BOOL sent = u32_connected() &&
              u32_wire_token(&context, DESK_V3_WINDOW_AT, data, below ? 12u : 8u, -1, &wait->token);
  BOOL answered = wait->answered;
  uint32_t hwnd = wait->hwnd;
  window_at_close(wait);
  *at = answered ? u32_hwnd_of(hwnd) : 0;
  return sent && answered;
}
/* fx-wormsmouse round 5: this process's top-level window on top at screen
 * point P, shallow (no WM_NCHITTEST), as Wine's server-side search
 * (shallow_window_from_point); a visible window counts even when disabled:
 * the desktop sends this process the moves over it (WAGame's frame under a
 * modal dialog), input_event gives them to its root. */
struct u32_window *u32_pointer_top(POINT p) {
  struct u32_window *root = 0;
  uint64_t best = 0;
  for (UINT i = 0; i < U32_WINDOWS; i++) {
    struct u32_window *w = &u32_windows[i];
    RECT r;
    if (!w->handle || w->parent || w->destroying || !(w->style & WS_VISIBLE) || !GetWindowRect(w->handle, &r) ||
        !PtInRect(&r, p))
      continue;
    uint64_t rank = point_rank(0, i);
    if (!root || rank > best)
      root = w, best = rank;
  }
  return root;
}
/* fx-wormsmouse round 5 (review findings 2 and 1-partial): SetCursorPos on
 * the desktop's path. Wine 10.0 server/queue.c set_cursor_pos runs inside
 * the one set_cursor request: the cursor moves, the receiving thread is
 * found over every process's windows (queue_hardware_message,
 * find_hardware_message_window) and the WM_MOUSEMOVE is queued or merged
 * there, at once, before any later input. Here the desktop owns the cursor
 * and the stacking: it answers the DESK_V3_WARP with the window at the new
 * position (DESK_V3_WINDOW_AT with the WARP's token; 0: the shell, the
 * taskbar, a native window or any window without a Win32 identity,
 * protocol.h), found in the turn that applies the warp, before its RESULT;
 * the warp takes effect where that RESULT is read (u32_warp_result), in the
 * channel's order: whichever thread pumps it, nothing read before it is
 * newer and nothing read after it older. Round 4 resolved the receiver
 * after the RESULT with a second wait; meanwhile the receiving thread could
 * dispatch later motion and a second SetCursorPos take effect first, and
 * the older warp then moved the cursor back. The coverage test of round 3-4
 * (foreign_covers) is gone from this path: its 250 ms reuse let a window
 * shown meanwhile be passed over, and it never saw native windows.
 * Round 6 (review 4, finding 1): round 5 sent a DESK_V3_WINDOW_AT ahead of
 * the WARP. The desktop reads at most 16 packets of a connection a turn
 * (client.c desk_receive_turn), so the two could be taken in different
 * turns, and another program could show a window at the point in between:
 * the move went to the window that had been there. */
static BOOL desktop_warp(struct u32_window *w, POINT screen, const uint8_t *b) {
  struct window_at_wait *wait = window_at_open();
  if (!wait)
    return u32_fail(8);
  wait->to = screen;
  /* The WARP's token is stored before the wait pumps (u32_wire_token). */
  BOOL ok = u32_wire_token(w, DESK_V3_WARP, b, 8, -1, &wait->warp);
  window_at_close(wait);
  return ok;
}
void u32_warp_result(const struct desk_packet *p) {
  struct window_at_wait *w = window_at_waits;
  while (w && (!w->warp || w->warp != p->request))
    w = w->next;
  if (!w)
    return;
  w->warp = 0;
  BOOL answered = w->answered;
  uint32_t hwnd = w->hwnd;
  POINT to = w->to;
  if (w->orphan) /* round 6: its thread ended; this RESULT is the record's last use */
    window_at_close(w);
  if (p->result)
    return; /* refused: nothing moved (SetCursorPos fails, u32_wire_token) */
  /* The receiver: the capture's window (Wine: the foreground input's
   * capture), else the window the desktop named, when it is this process's
   * (resolved now, by handle: handles are never reused, w32srv wr_new_id);
   * another process's window or 0 means none here. A desktop that gave no
   * answer leaves this process's own window on top. */
  struct u32_window *root;
  if (u32_capture)
    root = u32_root(u32_window(u32_capture));
  else if (!answered)
    root = u32_pointer_top(to);
  else
    root = hwnd ? u32_root(u32_window(u32_hwnd_of(hwnd))) : 0;
  POINT from = u32_pointer;
  u32_pointer = to;
  u32_pointer_warp_event(from, to, root);
}
/* fx-wormsmouse round 7: the window at P in the tree of this process's
 * top-level window H, in Wine's candidate order (its children at P, then H:
 * Wine 10.0 server/window.c get_window_children_from_point) with the local
 * search's checks (point_candidate, point_transparent); 0 when the tree
 * passes the point on. Round 5's point_within returned H itself, disabled
 * or HTTRANSPARENT. */
static HWND point_within(HWND h, POINT p) {
  struct u32_window *w = u32_window(h);
  if (w)
    w = u32_root(w);
  if (!w || w->destroying || !point_candidate(w, 0, p))
    return 0;
  h = w->handle;
  RECT client;
  GetClientRect(h, &client);
  POINT o = u32_origin(w);
  OffsetRect(&client, o.x, o.y);
  HWND inner = PtInRect(&client, p) ? point_search(h, p, 1) : 0;
  if (inner)
    return inner;
  return point_transparent(h, p) ? 0 : h;
}
/* Round 7: the most desktop questions one WindowFromPoint asks. */
#define POINT_WALK 8u
HWND W32API WindowFromPoint(POINT p) {
  U32_GUARD;
  HWND local = point_search(0, p, 0);
  struct u32_window *root = local ? u32_root(u32_window(local)) : 0;
  /* fx-wormsmatch: while this process holds the full-screen lease the
   * screen shows its windows only (the desktop composes nothing else on a
   * leased screen and sends the pointer to this process): a point over one
   * of them is answered without the window server or the desktop. A
   * full-screen front end whose frame is disabled under a modal dialog
   * (Worms Armageddon's WAGame) is not the foreground window. */
  if (local && u32_display_leased())
    return local;
  /* Round 5 (review finding 3): the foreground window is above every other
   * process's window but another process's topmost one, so over it only such
   * a window makes the desktop be asked (before, a point over the foreground
   * window was answered locally even under a foreign topmost window, which
   * Microsoft Learn's WindowFromPoint returns: "the window that contains the
   * point"). Round 6 (review 4, finding 2): the same holds over this
   * process's WS_EX_TOPMOST window. Over any other window of this process,
   * another process's window or a native window (a desktop client without a
   * Win32 identity: the shell's areas, Files, any native program) can lie
   * above it, and only the desktop knows that order: it is asked at every
   * call. A native window is in no window server record, so the tree cannot
   * rule it out; on Windows 98 every window is in USER's one list
   * (Resource Kit, chapter 28, "Core System Components"). Over no window of
   * this process the desktop is asked only when another process's window
   * covers the point: a native window there is no window either way (the
   * desktop answers 0). The tree is read at every call (foreign_covers). */
  BOOL above = root && ((u32_foreground && root->handle == u32_foreground) || (root->exstyle & WS_EX_TOPMOST));
  DWORD saved = GetLastError();
  if ((!root || above) && !foreign_covers(p, above)) {
    SetLastError(saved);
    return local;
  }
  /* The desktop's answer decides (round 5, review finding 3): 0 (the shell,
   * the taskbar, a window without a Win32 identity) is no window; another
   * process's window, its child at P (Wine: another thread's window is
   * HTCLIENT, unasked). LOCAL is not used after the wait, which releases
   * USER (another thread can destroy it).
   * Round 7 (review 5): a window of this process the desktop names is the
   * top of the candidates: its tree is searched, and nothing above it in
   * USER's own z values counts. The desktop's order is authoritative: a
   * window the user clicked is raised there (apps/desktop/input.c) while
   * USER's activation does not restack it, so two overlapping windows of
   * this process can be ordered differently in the two; round 6 restarted
   * the whole local search and answered the window USER had on top. Within
   * the named tree the local search's checks hold (round 6: hidden and
   * disabled windows are no candidates, WM_NCHITTEST HTTRANSPARENT passes
   * on). A tree that passes the point on sends the question down the
   * desktop's order, below that window (protocol.h DESK_V3_WINDOW_AT, 12
   * bytes), as Wine 10.0 win32u/window.c window_from_point walks the
   * server's ordered list of the windows at the point (server/window.c
   * get_window_children_from_point: a window's children at the point, then
   * the window, top-level windows from the top down, every process's). Each
   * answer lies strictly below the last, so the walk ends after at most one
   * question per window at the point; POINT_WALK bounds it all the same (a
   * window that vanished meanwhile restarts from the top), after which, or
   * when the desktop does not answer, the local search decides. */
  root = 0;
  local = 0;
  HWND below = 0, at;
  for (UINT step = 0; step < POINT_WALK; step++) {
    BOOL asked = desktop_window_at(p, below, &at);
    SetLastError(saved);
    if (!asked)
      break;
    if (!at)
      return 0;
    HWND found = u32_window(at) ? point_within(at, p) : u32_foreign_window_at(at, p);
    SetLastError(saved);
    if (found)
      return found;
    below = at;
  }
  HWND found = point_search(0, p, 0);
  SetLastError(saved);
  return found;
}
/* fx-mdi: a mouse button pressed over a child window sends WM_PARENTNOTIFY
 * to each ancestor in turn (point in that ancestor's client coordinates),
 * until a window with WS_EX_NOPARENTNOTIFY or a top-level window; double
 * and non-client clicks report the plain button-down message. Sent when
 * the message is removed from the queue, not while the mouse is captured,
 * and only for real input: a posted mouse message is no hardware message
 * (Microsoft Learn, WM_PARENTNOTIFY; Wine 10.0 win32u/message.c
 * process_mouse_message, send_parent_notify; fx-winpos, MDI review
 * finding 3). The MDI client activates the child under the point this way. */
void u32_mouse_notify(const MSG *m) {
  BOOL captured = !!u32_capture_of(u32_thread());   /* fx-deskfocus round 3: this thread input's capture */
  if (!captured && ((m->message >= WM_MOUSEMOVE && m->message <= 0x209u) ||
                      (m->message >= WM_NCMOUSEMOVE && m->message <= 0xadu))) {
    struct u32_thread *t = u32_thread();
    if (t) t->cursor_window = m->hwnd;
    UINT hit = m->message >= WM_MOUSEMOVE ? HTCLIENT : (UINT)m->wParam;
    SendMessageA(m->hwnd, WM_SETCURSOR, (WPARAM)m->hwnd,
                 (LPARAM)(hit | (m->message << 16)));
  }
  UINT event;
  switch (m->message) {
  case WM_LBUTTONDOWN:
  case WM_LBUTTONDBLCLK:
  case WM_NCLBUTTONDOWN:
  case WM_NCLBUTTONDBLCLK:
    event = WM_LBUTTONDOWN;
    break;
  case WM_RBUTTONDOWN:
  case WM_RBUTTONDBLCLK:
  case WM_NCRBUTTONDOWN:
  case 0xa6u: /* WM_NCRBUTTONDBLCLK */
    event = WM_RBUTTONDOWN;
    break;
  case WM_MBUTTONDOWN:
  case WM_MBUTTONDBLCLK:
  case 0xa7u: /* WM_NCMBUTTONDOWN */
  case 0xa9u: /* WM_NCMBUTTONDBLCLK */
    event = WM_MBUTTONDOWN;
    break;
  default:
    return;
  }
  if (captured)
    return;
  HWND h = m->hwnd;
  for (UINT depth = 0; depth < U32_WINDOWS; depth++) {
    struct u32_window *w = u32_window(h);
    if (!w || w->tid != u32_tid() || (w->style & (WS_CHILD | WS_POPUP)) != WS_CHILD ||
        (w->exstyle & WS_EX_NOPARENTNOTIFY) || !w->parent)
      return;
    HWND parent = w->parent;
    POINT q = m->pt;
    ScreenToClient(parent, &q);
    SendMessageA(parent, WM_PARENTNOTIFY, event,
                 (uint16_t)q.x | ((uint32_t)(uint16_t)q.y << 16));
    h = parent;
  }
}
