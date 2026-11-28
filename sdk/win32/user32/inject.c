/* Synthesized input: keybd_event, mouse_event and SendInput (Windows 98
 * USER; Microsoft "keybd_event", "mouse_event", "SendInput", "INPUT",
 * "KEYBDINPUT", "MOUSEINPUT"; Wine 10.0 dlls/win32u/input.c
 * NtUserSendInput and dlls/user32/input.c keybd_event/mouse_event).
 * Physical events enter the desktop input path (u32_input); Unicode
 * packets queue VK_PACKET and text for TranslateMessage. The caller's
 * windows see the usual WM_KEY*, WM_CHAR, WM_MOUSE* sequence. CiukiOS delivers to
 * the windows of the calling thread's process: the target is the active
 * window of the calling thread (keyboard) or the root window under the
 * pointer (mouse); input for another process is dropped, as the desktop owns
 * the other processes' input. SPDX-License-Identifier: LGPL-2.1-or-later */
#include "internal.h"
#include <ciuki/mouse_motion.h>

#define KEYEVENTF_EXTENDEDKEY 1u
#define KEYEVENTF_KEYUP 2u
#define KEYEVENTF_UNICODE 4u
#define KEYEVENTF_SCANCODE 8u
#define MOUSEEVENTF_MOVE 1u
#define MOUSEEVENTF_LEFTDOWN 2u
#define MOUSEEVENTF_LEFTUP 4u
#define MOUSEEVENTF_RIGHTDOWN 8u
#define MOUSEEVENTF_RIGHTUP 0x10u
#define MOUSEEVENTF_MIDDLEDOWN 0x20u
#define MOUSEEVENTF_MIDDLEUP 0x40u
#define MOUSEEVENTF_WHEEL 0x800u
#define MOUSEEVENTF_ABSOLUTE 0x8000u

static uint64_t now_ns(void) { return (uint64_t)u32_ticks() * 1000000u; }
static struct u32_window *key_root(void) {
  HWND h = GetActiveWindow();
  if (!h)
    h = GetFocus();
  if (!h && u32_foreground && GetWindowThreadProcessId(u32_foreground, 0) == u32_tid())
    h = u32_foreground;
  return h ? u32_root(u32_window(h)) : 0;
}
static void deliver_from(struct u32_window *root, UINT source, UINT type, int code, int value, int value2) {
  struct ciuki_input_event e = {0};
  e.source = source;
  e.type = type;
  e.code = code;
  e.value = value;
  e.value2 = value2;
  e.monotonic_ns = now_ns();
  u32_input(root, &e);
}
static void deliver(struct u32_window *root, UINT type, int code, int value, int value2) {
  deliver_from(root, 0, type, code, value, value2);
}
/* One key transition: the KEY record, and for a key press the character it
 * types (USER pairs the two for TranslateMessage). */
static BOOL key(UINT vk, UINT scan, DWORD flags) {
  struct u32_window *root = key_root();
  if (!root)
    return 0;
  if (flags & KEYEVENTF_UNICODE) {
    /* KEYBDINPUT: Unicode input is a VK_PACKET keystroke. Posting WM_CHAR
     * here overtakes preceding keys whose text awaits TranslateMessage. */
    if (vk || (flags & ~(KEYEVENTF_UNICODE | KEYEVENTF_KEYUP)))
      return u32_fail(87);
    struct u32_thread *t = u32_thread();
    if (!t) return 0;
    BOOL down = !(flags & KEYEVENTF_KEYUP);
    HWND h = t->input->focus && u32_root(u32_window(t->input->focus)) == root ? t->input->focus : root->handle;
    DWORD time = u32_ticks();
    LPARAM lp = u32_key_lparam(scan & 255, down, !down, 0);
    /* fx-cxkeys: accepted VK_PACKET downs must retain their character.
     * Reserve before posting, so exhaustion fails SendInput without a
     * keydown whose live text was discarded (or an evicted unread key). */
    if (down && (!u32_key_reserve(t) || !u32_text_reserve(t, 1))) return 0;
    if (!u32_queue(t->id, h, down ? WM_KEYDOWN : WM_KEYUP, 0xe7 /* VK_PACKET */,
                   lp, QS_KEY, time, u32_pointer)) return 0;
    if (down) {
      /* The reserved key record and character now belong to this packet. */
      UINT seq = u32_key_posted(t, h, WM_KEYDOWN, 0xe7, lp, time);
      u32_text_push(t, (MSG){h, WM_CHAR, (WPARAM)u32_ansi(scan & 0xffff), lp, time, u32_pointer}, seq);
      /* Retain the Unicode text notification for subscribed input clients. */
      struct ciuki_input_event e = {.source=2,.type=CIUKI_INPUT_TEXT,.code=(int)(scan & 0xffff),
                                    .monotonic_ns=(uint64_t)time*1000000u};
      u32_input_depth++;
      u32_input_notify(root->handle,&e,0);
      u32_input_depth--;
    }
    return 1;
  }
  if (!(flags & KEYEVENTF_SCANCODE) || !scan)
    scan = scan ? scan : MapVirtualKeyA(vk, 0 /* MAPVK_VK_TO_VSC */);
  if (!scan)
    return 0;
  int code = (int)(scan & 0xff) | ((flags & KEYEVENTF_EXTENDEDKEY) ? 0x100 : 0);
  BOOL down = !(flags & KEYEVENTF_KEYUP);
  deliver(root, CIUKI_INPUT_KEY, code, down, 0);
  if (down) {
    UINT ch = MapVirtualKeyA(vk ? vk : MapVirtualKeyA(scan, 1 /* MAPVK_VSC_TO_VK */), 2 /* MAPVK_VK_TO_CHAR */);
    if (ch & 0xffff)
      deliver(root, CIUKI_INPUT_TEXT, (int)(ch & 0xffff), 0, 0);
  }
  return 1;
}
static BOOL mouse(int dx, int dy, DWORD data, DWORD flags) {
  POINT p = u32_pointer;
  if (flags & MOUSEEVENTF_MOVE) {
    if (flags & MOUSEEVENTF_ABSOLUTE) {
      /* Normalized 0..65535 across the primary screen. */
      int w = GetSystemMetrics(0), h = GetSystemMetrics(1);
      p.x = (int)(((int64_t)dx * w) / 65536);
      p.y = (int)(((int64_t)dy * h) / 65536);
    } else {
      int params[3], speed;
      if(!SystemParametersInfoA(3,0,params,0) || !SystemParametersInfoA(112,0,&speed,0)) return 0;
      static int32_t rx,ry;
      uint32_t num=ciuki_mouse_numerator((unsigned)speed);
      int32_t x=ciuki_mouse_motion(dx,(uint32_t)params[0],(uint32_t)params[1],(uint32_t)params[2],num,&rx);
      int32_t y=ciuki_mouse_motion(dy,(uint32_t)params[0],(uint32_t)params[1],(uint32_t)params[2],num,&ry);
      int64_t nx=(int64_t)p.x+x,ny=(int64_t)p.y+y;
      p.x=nx<0 ? 0 : nx>=GetSystemMetrics(0) ? GetSystemMetrics(0)-1 : (int)nx;
      p.y=ny<0 ? 0 : ny>=GetSystemMetrics(1) ? GetSystemMetrics(1)-1 : (int)ny;
    }
  }
  HWND under = WindowFromPoint(p);
  struct u32_window *root = under ? u32_root(u32_window(under)) : key_root();
  if (!root)
    return 0;
  if (flags & MOUSEEVENTF_MOVE) {
    POINT so = u32_surface_origin(root);
    deliver(root, CIUKI_INPUT_MOTION, 0, p.x - so.x, p.y - so.y);
  }
  static const struct { DWORD flag; int button, value; } buttons[] = {
      {MOUSEEVENTF_LEFTDOWN, 1, 1}, {MOUSEEVENTF_LEFTUP, 1, 0},
      {MOUSEEVENTF_RIGHTDOWN, 2, 1}, {MOUSEEVENTF_RIGHTUP, 2, 0},
      {MOUSEEVENTF_MIDDLEDOWN, 3, 1}, {MOUSEEVENTF_MIDDLEUP, 3, 0}};
  for (UINT i = 0; i < sizeof(buttons) / sizeof(buttons[0]); i++)
    if (flags & buttons[i].flag)
      deliver(root, CIUKI_INPUT_BUTTON, buttons[i].button, buttons[i].value, 0);
  if (flags & MOUSEEVENTF_WHEEL)
    deliver(root, CIUKI_INPUT_WHEEL, 0, (int)(int16_t)(uint16_t)data / 120, 0);
  return 1;
}
void W32API keybd_event(uint8_t vk, uint8_t scan, DWORD flags, uintptr_t extra) {
  U32_GUARD;
  (void)extra;
  key(vk, scan, flags);
}
void W32API mouse_event(DWORD flags, DWORD dx, DWORD dy, DWORD data, uintptr_t extra) {
  U32_GUARD;
  (void)extra;
  mouse((int)dx, (int)dy, data, flags);
}
/* INPUT: DWORD type, then MOUSEINPUT {LONG dx, dy; DWORD mouseData,
 * dwFlags, time; ULONG_PTR extra} or KEYBDINPUT {WORD wVk, wScan; DWORD
 * dwFlags, time; ULONG_PTR extra}; 28 bytes on i386. */
UINT W32API SendInput(UINT count, const void *inputs, int size) {
  U32_GUARD;
  if (!inputs || size != 28) {
    u32_fail(87);
    return 0;
  }
  const uint8_t *p = inputs;
  UINT done = 0;
  for (; done < count; done++, p += 28) {
    DWORD type = w32_u32(p);
    BOOL ok;
    if (type == 0 /* INPUT_MOUSE */)
      ok = mouse((int)w32_u32(p + 4), (int)w32_u32(p + 8), w32_u32(p + 12), w32_u32(p + 16));
    else if (type == 1 /* INPUT_KEYBOARD */)
      ok = key(w32_u16(p + 4), w32_u16(p + 6), w32_u32(p + 8));
    else if (type == 2 /* INPUT_HARDWARE */)
      ok = 1; /* no hardware-message source to feed (Windows 9x-only packet) */
    else {
      u32_fail(87);
      break;
    }
    if (!ok)
      break;
  }
  return done;
}
