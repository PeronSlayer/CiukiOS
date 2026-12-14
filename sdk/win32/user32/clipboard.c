/* SPDX-License-Identifier: LGPL-2.1-or-later */
#include "internal.h"
extern HANDLE W32API GlobalAlloc(DWORD, DWORD);
extern HANDLE W32API GlobalFree(HANDLE);
extern void *W32API GlobalLock(HANDLE);
extern BOOL W32API GlobalUnlock(HANDLE);
extern DWORD W32API GlobalSize(HANDLE);
static HANDLE owned[48], returned[48];
static uint8_t promised[48];
BOOL u32_clip_has_delayed(void) { for (UINT i=0;i<48;i++) if (promised[i]) return 1; return 0; }
static UINT formats[48]={CF_TEXT,CF_OEMTEXT,CF_UNICODETEXT,CF_DIB,CF_BITMAP};
static UINT format_count=5;
static DWORD returned_sequence;
static BOOL opened;
static DWORD open_tid;
/* upd13b: a record when SetClipboardData or GetClipboardData fails, with the format and the error code (the upd13
 * self-test's Win32 EDIT pasted nothing; the device log had no trace of the clipboard calls). */
static void clip_record(const char *what, UINT f, UINT source) {
#ifndef W32_HOST_MODEL
  extern int wsprintfA(char *,const char *,...);
  extern DWORD W32API GetCurrentProcessId(void);
  char line[160];
  wsprintfA(line,"[user32] clipboard %s failed pid=%u tid=%u format=%u source=%u error=%u",what,
            (UINT)GetCurrentProcessId(),u32_tid(),f,source,(UINT)GetLastError());
  u32_backend.gate(CIUKI_SYS_DEBUG_WRITE,U32_PTR(line),w32_strlen(line),0);
#else
  (void)what; (void)f; (void)source;
#endif
}
static void trim_formats(void) {
  for (UINT i=0;i<48;i++) if (owned[i] || returned[i] || promised[i]) return;
  format_count=5;
}
static void clear_returned(void) {
  for (UINT i=0;i<48;i++) if (returned[i]) {
    u32_clip_handle_free(formats[i],returned[i]);
    returned[i]=0;
  }
  trim_formats();
}
void u32_clipboard_changed(DWORD sequence) {
  if (returned_sequence!=sequence) { clear_returned(); returned_sequence=sequence; }
}
void u32_clipboard_owned_clear(void) {
  for (UINT i=0;i<48;i++) if (owned[i]) {
    if (formats[i]<0x200 || formats[i]>0x2ff) u32_clip_handle_free(formats[i],owned[i]);
    owned[i]=0;
  }
  for (UINT i=0;i<48;i++) promised[i]=0;
  trim_formats();
}
static UINT slot(UINT format) {
  for (UINT i=0;i<format_count;i++) if (formats[i]==format) return i;
  if (format_count==48) return 48;
  formats[format_count]=format; return format_count++;
}
static BOOL call(UINT op, HWND hwnd, UINT format, DWORD flags, const void *data,
                 DWORD bytes, struct w32r_reply *r, void *result, DWORD cap) {
  return u32_clip_call(op, hwnd, format, flags, data, bytes, r, result, cap);
}
BOOL W32API OpenClipboard(HWND h) {
  U32_GUARD;
  struct w32r_reply r;
  if (!call(W32R_CLIP_OPEN, h, 0, 0, 0, 0, &r, 0, 0)) {
    clip_record("open", 0, 0);   /* upd13b: a refused open (another window holds the clipboard open) */
    return 0;
  }
  opened = 1;
  open_tid = u32_tid();
  return 1;
}
BOOL W32API CloseClipboard(void) {
  U32_GUARD;
  if (!opened || open_tid!=u32_tid()) return u32_fail(1418);
  struct w32r_reply r;
  if (!call(W32R_CLIP_CLOSE, 0, 0, 0, 0, 0, &r, 0, 0))
    return 0;
  opened = 0;
  open_tid = 0;
  return 1;
}
BOOL W32API EmptyClipboard(void) {
  U32_GUARD;
  if (!opened || open_tid!=u32_tid()) return u32_fail(1418);
  struct w32r_reply r;
  if (!call(W32R_CLIP_EMPTY, 0, 0, 0, 0, 0, &r, 0, 0))
    return 0;
  if (r.disposition)
    SendMessageA((HWND)(uintptr_t)r.disposition, WM_DESTROYCLIPBOARD, 0, 0);
  u32_clipboard_owned_clear(); clear_returned();
  if (r.type)
    SendMessageA((HWND)(uintptr_t)r.type, WM_DRAWCLIPBOARD, 0, 0);
  return 1;
}
HWND W32API GetClipboardOwner(void) {
  U32_GUARD;
  struct w32r_reply r;
  return call(W32R_CLIP_OWNER, 0, 0, 0, 0, 0, &r, 0, 0) ? (HWND)(uintptr_t)r.key
                                                        : 0;
}
HWND W32API SetClipboardViewer(HWND h) {
  U32_GUARD;
  struct w32r_reply r;
  if (!call(W32R_CLIP_VIEWER,h,0,0,0,0,&r,0,0)) return 0;
  SendMessageA(h,WM_DRAWCLIPBOARD,0,0);
  return (HWND)(uintptr_t)r.key;
}
/* fx-hlrun (MFC imports them). The viewer chain and the opening window are
 * system-wide w32srv state: a CHAIN request that names no window changes
 * nothing and returns the first viewer (type) and the window that has the
 * clipboard open (count; 0 when it was opened without a window, as
 * Windows reports). Microsoft GetClipboardViewer/GetOpenClipboardWindow;
 * Wine 10.0 dlls/win32u/clipboard.c. */
static BOOL clip_state(struct w32r_reply *r) {
  return u32_directory(W32R_CLIP_CHAIN, 0, u32_tid(), 0, 0, "", 0, 0, r, 0, 0);
}
HWND W32API GetClipboardViewer(void) {
  U32_GUARD;
  struct w32r_reply r;
  return clip_state(&r) ? (HWND)(uintptr_t)r.type : 0;
}
HWND W32API GetOpenClipboardWindow(void) {
  U32_GUARD;
  struct w32r_reply r;
  return clip_state(&r) ? (HWND)(uintptr_t)r.count : 0;
}
BOOL W32API ChangeClipboardChain(HWND h, HWND next) {
  U32_GUARD;
  struct w32r_reply r;
  if (!call(W32R_CLIP_CHAIN, h, 0, U32_PTR(next), 0, 0, &r, 0, 0))
    return 0;
  if (r.type && r.type != U32_PTR(h))
    SendMessageA((HWND)(uintptr_t)r.type, WM_CHANGECBCHAIN, (WPARAM)h,
                 (LPARAM)next);
  return 1;
}
static BOOL available(UINT f) {
  struct w32r_reply r;
  return call(W32R_CLIP_QUERY, 0, f, 0, 0, 0, &r, 0, 0) && r.disposition;
}
BOOL W32API IsClipboardFormatAvailable(UINT f) {
  U32_GUARD;
  if (available(f))
    return 1;
  if (f == CF_TEXT || f == CF_OEMTEXT || f == CF_UNICODETEXT)
    return available(CF_TEXT) || available(CF_OEMTEXT) ||
           available(CF_UNICODETEXT);
  if (f == CF_BITMAP)
    return available(CF_DIB);
  if (f==CF_METAFILEPICT) return available(CF_ENHMETAFILE);
  if (f==CF_ENHMETAFILE) return available(CF_METAFILEPICT);
  return 0;
}
HANDLE W32API SetClipboardData(UINT f, HANDLE block) {
  U32_GUARD;
  if ((!opened || open_tid!=u32_tid()) && !u32_clip_rendering()) { u32_fail(1418); return 0; }
  if (!block) {
    struct w32r_reply r;
    if (!opened || open_tid!=u32_tid()) { u32_fail(1418); return 0; }
    if (call(W32R_CLIP_SET,0,f,0,0,0,&r,0,0)) { UINT i=slot(f); if (i<48 && f!=0x80) promised[i]=1; }
    return 0;
  }
  if (!f || slot(f)==48) {
    u32_fail(120);
    return 0;
  }
  UINT original_format = f;
  void *p = 0;
  DWORD n = 0;
  struct u32_surface bitmap = {0};
  uint8_t *dib = 0;
  if (f == CF_BITMAP || f==0x82) {
    u32_gdi_ensure();
    if (!u32_gdi || !u32_gdi->bitmap || !u32_gdi->bitmap(block, &bitmap, 0)) {
      u32_fail(120);
      return 0;
    }
    if (bitmap.width > 2048 || bitmap.height > 2048 ||
        bitmap.pitch * bitmap.height > DESK_CLIP_ITEM_MAX - 40) {
      u32_gdi->bitmap(block, &bitmap, 1);
      u32_fail(8);
      return 0;
    }
    n = 40 + bitmap.width * bitmap.height * 4;
    dib = HeapAlloc(GetProcessHeap(),8,n);
    if (!dib) {
      u32_gdi->bitmap(block, &bitmap, 1);
      return 0;
    }
    w32_put32(dib, 40);
    w32_put32(dib + 4, bitmap.width);
    w32_put32(dib + 8, -(LONG)bitmap.height);
    w32_put16(dib + 12, 1);
    w32_put16(dib + 14, 32);
    for (UINT y = 0; y < bitmap.height; y++)
      w32_copy(dib + 40 + y * bitmap.width * 4,
               (uint8_t *)bitmap.pixels + y * bitmap.pitch, bitmap.width * 4);
    p = dib;
  } else if (u32_clip_handle_format(f)) {
    dib=u32_clip_handle_pack(f,block,&n); if (!dib) return 0;
    p=dib;
  } else {
    n = GlobalSize(block);
    p = GlobalLock(block);
    /* fx-bc-w32q round 3: a text block is the string up to its terminator;
     * GlobalAlloc rounds sizes up and leaves the tail undefined, and Windows
     * readers stop at the NUL. Only the string goes to the store, which
     * requires the terminator to be the last character. */
    if (p && (f == CF_TEXT || f == CF_OEMTEXT)) {
      DWORD k = 0;
      while (k < n && ((const uint8_t *)p)[k]) k++;
      if (k < n) n = k + 1;
    } else if (p && f == CF_UNICODETEXT) {
      DWORD k = 0;
      while (k + 1 < n && (((const uint8_t *)p)[k] || ((const uint8_t *)p)[k + 1])) k += 2;
      if (k + 1 < n) n = k + 2;
    }
    if (!p || !n || n > DESK_CLIP_ITEM_MAX) {
      if (p)
        GlobalUnlock(block);
      u32_fail(87);
      return 0;
    }
    if (f == CF_UNICODETEXT && (n & 1)) {
      GlobalUnlock(block);
      u32_fail(87);
      return 0;
    }
  }
  struct w32r_reply r;
  BOOL ok = call(W32R_CLIP_SET, 0, f, 0, p, n, &r, 0, 0);
  if (!ok) clip_record("set", original_format, f);
  if (dib) {
    HeapFree(GetProcessHeap(),0,dib);
    if (original_format==2 || original_format==0x82) u32_gdi->bitmap(block, &bitmap, 1);
  } else
    GlobalUnlock(block);
  if (!ok)
    return 0;
  UINT index=slot(original_format);
  if (owned[index] && owned[index]!=block) {
    if (original_format<0x200 || original_format>0x2ff) u32_clip_handle_free(original_format,owned[index]);
  }
  for (UINT i=0;i<48;i++) if (returned[i]==block) returned[i]=0;
  owned[index] = block; promised[index]=0;
  if (r.type)
    SendMessageA((HWND)(uintptr_t)r.type, WM_DRAWCLIPBOARD, 0, 0);
  return block;
}
HANDLE W32API GetClipboardData(UINT f) {
  U32_GUARD;
  if (!opened || open_tid!=u32_tid()) {
    u32_fail(1418);
    return 0;
  }
  if (slot(f)==48) { u32_fail(8); return 0; }
  u32_clipboard_changed(GetClipboardSequenceNumber());
  if (returned[slot(f)]) return returned[slot(f)];
  UINT source = f;
  if (!available(source)) {
    if (f == CF_TEXT || f == CF_OEMTEXT || f == CF_UNICODETEXT)
      source = available(CF_UNICODETEXT) ? CF_UNICODETEXT
               : available(CF_TEXT)      ? CF_TEXT
                                         : CF_OEMTEXT;
    else if (f == CF_BITMAP)
      source = CF_DIB;
    else if (f==CF_METAFILEPICT) source=CF_ENHMETAFILE;
    else if (f==CF_ENHMETAFILE) source=CF_METAFILEPICT;
  }
  extern void *u32_clip_fetch(UINT, DWORD *);
  DWORD bytes=0;
  uint8_t *data=u32_clip_fetch(source,&bytes);
  if (!data) { clip_record("get", f, source); return 0; }
  returned_sequence=GetClipboardSequenceNumber();
  HANDLE h = 0;
  if (u32_clip_handle_format(f)) {
    h=f==source ? u32_clip_handle_unpack(f,data,bytes) : u32_clip_handle_synth(f,source,data,bytes);
    HeapFree(GetProcessHeap(),0,data);
    UINT i=slot(f); if (returned[i]) u32_clip_handle_free(f,returned[i]); returned[i]=h;
    if (!h) u32_fail(87); return h;
  }
  if (f == CF_BITMAP || f==0x82) {
    h = u32_dib_bitmap(data, bytes);
    HeapFree(GetProcessHeap(),0,data);
    if (!h)
      u32_fail(120);
    UINT i=slot(f); if (returned[i]) u32_clip_handle_free(f,returned[i]); returned[i]=h;
    return h;
  }
  if (f != source) {
    WCHAR *wide = HeapAlloc(GetProcessHeap(),8,131074);
    if (!wide) {
      HeapFree(GetProcessHeap(),0,data);
      return 0;
    }
    UINT count = 0;
    if (source == CF_UNICODETEXT) {
      for (UINT i = 0; i + 1 < bytes && w32_u16(data + i); i += 2)
        wide[count++] = w32_u16(data + i);
    } else {
      int n = MultiByteToWideChar(source == CF_OEMTEXT ? 437 : 1252, 0,
                                  (char *)data, bytes, wide, 65536);
      if (n > 0) {
        count = n;
        while (count && wide[count - 1] == 0)
          count--;
      }
    }
    wide[count++] = 0;
    HeapFree(GetProcessHeap(),0,data);
    if (f == CF_UNICODETEXT) {
      data = (uint8_t *)wide;
      bytes = count * 2;
    } else {
      data = u32_alloc(count);
      if (!data) {
        HeapFree(GetProcessHeap(),0,wide);
        return 0;
      }
      int n = WideCharToMultiByte(f == CF_OEMTEXT ? 437 : 1252, 0, wide, count,
                                  (char *)data, count, 0, 0);
      HeapFree(GetProcessHeap(),0,wide);
      if (n <= 0) {
        HeapFree(GetProcessHeap(),0,data);
        return 0;
      }
      bytes = n;
    }
  }
  h = GlobalAlloc(2 | 0x40, bytes);
  if (h) {
    void *p = GlobalLock(h);
    if (p) {
      w32_copy(p, data, bytes);
      GlobalUnlock(h);
    } else {
      GlobalFree(h);
      h = 0;
    }
  }
  HeapFree(GetProcessHeap(),0,data);
  UINT i = slot(f);
  if (returned[i])
    GlobalFree(returned[i]);
  returned[i] = h;
  return h;
}
void u32_clipboard_cleanup(DWORD tid) {
  if (opened && (!tid || open_tid == tid)) {
    u32_clip_abandon(open_tid);
    opened = 0; open_tid = 0;
    for (UINT i = 0; i < 48; i++) if (returned[i]) {
      u32_clip_handle_free(formats[i],returned[i]);
      returned[i] = 0;
    }
  }
  if (!tid) { clear_returned(); u32_clipboard_owned_clear(); }
}
/* f5-20B: the formats the clipboard holds, in ascending order, with the
 * ones GetClipboardData synthesises (text forms from each other, CF_BITMAP
 * from CF_DIB). The clipboard must be open on this thread. */
UINT W32API EnumClipboardFormats(UINT format) {
  U32_GUARD;
  extern UINT u32_clip_enum(UINT);
  if (!opened || open_tid!=u32_tid()) return u32_fail(1418);
  return u32_clip_enum(format);
}
DWORD W32API GetClipboardSequenceNumber(void) {
  U32_GUARD;
  struct w32r_reply r;
  return call(W32R_CLIP_QUERY,0,0,0,0,0,&r,0,0) ? r.disposition : 0;
}
