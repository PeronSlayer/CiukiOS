/* SPDX-License-Identifier: LGPL-2.1-or-later */
#include "../../../apps/desktop/input_text.h"
#include "internal.h"
#include "../../../apps/desktop/input_vk.h"
UINT u32_scan_vk(UINT layout, UINT code) {
  return ciuki_input_vk(layout, code);
}

UINT u32_dik(UINT code) {
  if (code == 0x200)
    return 0xc5;
  return code < 0x80 ? code
                     : (code >= 0x100 && code < 0x180 ? (code & 127) | 128 : 0);
}
DWORD u32_key_lparam(UINT code, BOOL down, BOOL previous, BOOL alt) {
  UINT scan = code == 0x200 ? 0x45 : code & 255;
  return 1u | (scan << 16) | ((code & 0x100) || code == 0x45 ? 1u << 24 : 0) |
         (alt ? 1u << 29 : 0) | (previous || !down ? 1u << 30 : 0) |
         (!down ? 1u << 31 : 0);
}
void u32_key_state(uint8_t *keys, UINT key, UINT code, BOOL down, BOOL repeat) {
  if (key == 16 || key == 17 || key == 18) {
    UINT left = key == 16 ? 160 : key == 17 ? 162 : 164;
    UINT side = left + (key == 16 ? code == 0x36 : !!(code & 0x100));
    keys[side] = down ? 128 : 0;
    keys[key] = (keys[left] | keys[left + 1]) & 128;
  } else {
    if (down && !repeat && !(keys[key] & 128) &&
        (key == 20 || key == 144 || key == 145))
      keys[key] ^= 1;
    keys[key] = (keys[key] & 1) | (down ? 128 : 0);
  }
}
static UINT scan_code(UINT code) {
  return (code & 0xff00) == 0xe000 ? 0x100 | (code & 255) : code;
}
static int layout_id(uintptr_t h) {
  if (!h) return (int)u32_thread_layout(u32_thread());
  return h<=0xffffffffu ? ciuki_keymap_hkl((unsigned)h) : -1;
}
static UINT installed_layouts(void) {
  UINT mask=u32_input_value(DESK_INPUT_INSTALLED)&CIUKI_LAYOUT_ALL;
  return mask ? mask : 3;
}
void u32_layout_publish(struct u32_thread *t,BOOL process) {
  if(!t)return;
  for(UINT i=0;i<U32_WINDOWS;i++) {
    struct u32_window *w=&u32_windows[i];
    if(!w->handle || !w->wire || w->parent || (!process && w->tid!=t->id))continue;
    uint8_t data[12];desk_put32(data,DESK_INPUT_LAYOUT);
    desk_put32(data+4,u32_thread_layout(process ? u32_existing_thread(w->tid) : t));
    desk_put32(data+8,DESK_INPUT_THREAD_LAYOUT);
    (void)u32_wire(w,DESK_INPUT_SETTINGS,data,sizeof(data),-1);
  }
}
uintptr_t W32API GetKeyboardLayout(DWORD tid) {
  U32_GUARD;
  u32_settings();
  struct u32_thread *t=tid ? u32_existing_thread(tid) : u32_thread();
  if (!t) return 0;
  const struct ciuki_layout_info *info=ciuki_keymap_info(u32_thread_layout(t));
  return info ? info->hkl : 0;
}
int W32API GetKeyboardLayoutList(int count, uintptr_t *list) {
  U32_GUARD;
  if (count<0 || (count && !list)) return u32_fail(87),0;
  u32_settings();
  UINT mask=installed_layouts(), total=0, active=u32_thread_layout(u32_thread());
  for (UINT k=0;k<CIUKI_LAYOUT_COUNT;k++) {
    UINT id=(active+k)%CIUKI_LAYOUT_COUNT;
    if (!(mask&(1u<<id))) continue;
    if (list && total<(UINT)count) list[total]=ciuki_keymap_info(id)->hkl;
    total++;
  }
  return count && total>(UINT)count ? count : (int)total;
}
BOOL W32API GetKeyboardLayoutNameA(char *out) {
  U32_GUARD;
  if (!out) return u32_fail(87);
  uintptr_t active=GetKeyboardLayout(0);
  const struct ciuki_layout_info *info=ciuki_keymap_info((unsigned)layout_id(active));
  if (!info) return 0;
  static const char hex[]="0123456789ABCDEF";
  for (UINT k=0;k<8;k++) out[k]=hex[(info->klid>>((7-k)*4))&15];
  out[8]=0;return 1;
}
BOOL W32API GetKeyboardLayoutNameW(WCHAR *out) {
  char name[9];
  if (!out || !GetKeyboardLayoutNameA(name)) return 0;
  for (UINT i=0;i<9;i++) out[i]=(uint8_t)name[i];
  return 1;
}
uintptr_t W32API ActivateKeyboardLayout(uintptr_t h, UINT flags) {
  U32_GUARD;
  uintptr_t old=GetKeyboardLayout(0);
  UINT mask=installed_layouts();
  int id;
  if (h==0 || h==1) {
    id=layout_id(old);
    for (UINT k=0;k<CIUKI_LAYOUT_COUNT;k++) {
      id=(id+CIUKI_LAYOUT_COUNT+(h==0 ? -1 : 1))%CIUKI_LAYOUT_COUNT;
      if (mask&(1u<<id)) break;
    }
  } else {
    id=layout_id(h);
    if (h<=0xffffu) for (UINT k=0;k<CIUKI_LAYOUT_COUNT;k++)
      if ((mask&(1u<<k)) && (ciuki_keymap_info(k)->hkl&65535)==h) {id=(int)k;break;}
  }
  if (id<0 || !(mask&(1u<<id))) return u32_fail(87),0;
  struct u32_thread *t=u32_thread();
  if (!t) return 0;
  BOOL changed=u32_thread_layout(t)!=(UINT)id;
  if (flags&0x100) {u32_keyboard_reset();u32_layout=(UINT)id;}
  else t->keyboard_layout=(UINT)id+1;
  u32_layout_publish(t,!!(flags&0x100));
  if (changed || (flags&0x100)) {
    t->dead_accent=0;t->dead_layout=0;
    for (UINT i=0;i<U32_WINDOWS;i++) if (u32_windows[i].handle && !u32_windows[i].parent &&
        ((flags&0x100) || GetWindowThreadProcessId(u32_windows[i].handle,0)==t->id))
      SendNotifyMessageA(u32_windows[i].handle,0x51,0,ciuki_keymap_info((unsigned)id)->hkl);
  }
  return old;
}
/* fx-inst-engines: LoadKeyboardLayoutA/W, Windows 95/98 USER32 exports
 * (Ghost Installer's GIShell.exe imports LoadKeyboardLayoutA; the loader
 * refused it). Microsoft Learn, LoadKeyboardLayoutA: pwszKLID names the
 * layout as eight hexadecimal digits ("00000409"); the result is the input
 * locale identifier of that layout, and "if no matching locale is
 * available, the return value is the default language of the system".
 * KLF_ACTIVATE (1) activates it as ActivateKeyboardLayout does, with
 * KLF_SETFORPROCESS (0x100). Wine 10.0 dlls/user32/input.c parses the
 * identifier the same way. CiukiOS loads no layout the user has not
 * installed in Control Panel: such an identifier, like an unknown one,
 * answers the system default. */
uintptr_t W32API LoadKeyboardLayoutA(const char *klid, UINT flags) {
  U32_GUARD;
  if (!klid) return u32_fail(87),0;
  UINT value=0,digits=0;
  for (;klid[digits] && digits<8;digits++) {
    char c=klid[digits];
    UINT v=c>='0' && c<='9' ? (UINT)(c-'0') : c>='a' && c<='f' ? (UINT)(c-'a'+10) : c>='A' && c<='F' ? (UINT)(c-'A'+10) : 16;
    if (v>15) break;
    value=value<<4|v;
  }
  u32_settings();
  UINT mask=installed_layouts();
  const struct ciuki_layout_info *info=0;
  if (digits==8 && !klid[8])
    for (UINT k=0;k<CIUKI_LAYOUT_COUNT;k++)
      if ((mask&(1u<<k)) && ciuki_keymap_info(k)->klid==value) {info=ciuki_keymap_info(k);break;}
  if (!info) info=ciuki_keymap_info(u32_layout<CIUKI_LAYOUT_COUNT ? u32_layout : 0);
  if (!info) return 0;
  if (flags&1) ActivateKeyboardLayout(info->hkl,flags&0x100);
  return info->hkl;
}
uintptr_t W32API LoadKeyboardLayoutW(const WCHAR *klid, UINT flags) {
  if (!klid) return LoadKeyboardLayoutA(0,flags);
  char name[10];   /* a ninth character makes the A parser refuse it, as a longer name */
  UINT i=0;
  for (;klid[i] && i<9;i++) name[i]=klid[i]<128 ? (char)klid[i] : '?';
  name[i]=0;
  return LoadKeyboardLayoutA(name,flags);
}
int W32API GetKeyboardType(int type) {
  return type == 0 ? 4 : type == 1 ? 0 : type == 2 ? 12 : 0;
}
UINT W32API MapVirtualKeyExA(UINT code, UINT type, uintptr_t h) {
  U32_GUARD;
  int layout = layout_id(h);
  if (layout < 0)
    return 0;
  if (type == 1 || type == 3) {
    UINT scan = scan_code(code), key = u32_scan_vk(layout, scan);
    if (type == 3 && key >= 16 && key <= 18)
      return key == 16   ? (scan == 0x36 ? 161 : 160)
             : key == 17 ? (scan & 0x100 ? 163 : 162)
                         : (scan & 0x100 ? 165 : 164);
    return key;
  }
  if (type == 0) {
    if (code >= 160 && code <= 165) {
      static const UINT sides[] = {0x2a, 0x36, 0x1d, 0x1d, 0x38, 0x38};
      return sides[code - 160];
    }
    if (code == 0x13)
      return 0x45;
    for (UINT scan = 1; scan < 0x59; scan++)
      if (u32_scan_vk(layout, scan) == code)
        return scan;
    for (UINT scan = 0x100; scan < 0x160; scan++)
      if (u32_scan_vk(layout, scan) == code)
        return scan & 255;
    return 0;
  }
  if (type == 2) {
    if (code >= 0x60 && code <= 0x69)
      return '0' + code - 0x60;
    if (code == 8 || code == 9 || code == 13 || code == 27)
      return code;
    UINT scan = MapVirtualKeyExA(code, 0, h);
    unsigned c = ciuki_keymap_char(layout, scan, 0);
    return (c >= 'a' && c <= 'z' ? c-32 : c) |
        (ciuki_input_dead(layout,scan,0) ? 0x80000000u : 0);
  }
  return 0;
}
UINT W32API MapVirtualKeyA(UINT code, UINT type) {
  return MapVirtualKeyExA(code, type, GetKeyboardLayout(0));
}
UINT W32API MapVirtualKeyW(UINT code, UINT type) {
  return MapVirtualKeyA(code, type);
}
UINT W32API MapVirtualKeyExW(UINT code, UINT type, uintptr_t h) {
  return MapVirtualKeyExA(code, type, h);
}
int16_t W32API VkKeyScanExA(char c, uintptr_t h) {
  U32_GUARD;
  int layout = layout_id(h);
  if (layout < 0)
    return -1;
  unsigned cp = u32_scalar((uint8_t)c);
  if (!cp)
    return -1;
  if (cp == 8 || cp == 9 || cp == 13 || cp == 27)
    return cp;
  for (UINT mods = 0; mods < 8; mods++) {
    if ((mods & 6) && (mods & 6) != 6)
      continue;
    unsigned flags = (mods & 1 ? CIUKI_KEYMAP_SHIFT : 0) |
                     ((mods & 6) == 6 ? CIUKI_KEYMAP_ALTGR : 0);
    for (UINT scan = 1; scan <= 0x56; scan++)
      if (ciuki_keymap_char(layout, scan, flags) == cp)
        return u32_scan_vk(layout, scan) | (mods << 8);
  }
  return -1;
}
int16_t W32API VkKeyScanA(char c) {
  return VkKeyScanExA(c, GetKeyboardLayout(0));
}
static int translate_key(UINT v, UINT scan, const uint8_t *keys,
                         unsigned out[2], UINT flags, uintptr_t h) {
  (void)flags;
  int layout=layout_id(h);
  if (!keys || layout<0 || (scan&0x8000)) return 0;
  unsigned c=0, mods=(keys[16]&128 ? CIUKI_KEYMAP_SHIFT : 0) |
      (keys[20]&1 ? CIUKI_KEYMAP_CAPS : 0) |
      ((keys[165]&128) || ((keys[17]&128) && (keys[18]&128)) ? CIUKI_KEYMAP_ALTGR : 0);
  /* fx-bksp round 2: Ctrl without Alt makes the character from the
   * virtual key and Shift by the US table (ciuki_input_ctrl_vk; Wine 10.0
   * kbd_tables_vkey_to_wchar), as WM_CHAR does (input.c key_character):
   * Ctrl+A..Z 0x01..0x1a, Ctrl+Backspace 0x7f, Ctrl+Enter '\n', Ctrl+Space
   * ' ', Ctrl+Break 0x03, Ctrl+Shift+2/6/- 0x00/0x1e/0x1f, the Italian ù
   * (VK_OEM_5) 0x1c; Ctrl+Tab, Ctrl+keypad, Ctrl+Shift+Backspace/Enter/
   * Space nothing. Without Ctrl, Backspace, Tab, Enter, Esc and Ctrl+Break
   * keep their character; the keypad composes like any character. */
  if ((keys[17]&128) && !(mods&CIUKI_KEYMAP_ALTGR)) {
    int k=ciuki_input_ctrl_vk(v,!!(keys[16]&128));
    if (k<0) return 0;
    out[0]=(unsigned)k;return 1;
  }
  if (v>=0x60 && v<=0x69) c='0'+v-0x60;
  else if (v==0x6a) c='*';
  else if (v==0x6b) c='+';
  else if (v==0x6d) c='-';
  else if (v==0x6e) c='.';
  else if (v==0x6f) c='/';
  else if (v==8 || v==9 || v==13 || v==27 || v==3) {
    out[0]=(unsigned)ciuki_input_control_key(v==8 ? 0x0e : v==9 ? 0x0f : v==13 ? 0x1c : v==27 ? 0x01 : 0x146);
    return 1;
  } else {
    if (v>=0x21 && v<=0x2e) return 0;
    if (!scan) scan=MapVirtualKeyExA(v,0,h);
    c=ciuki_keymap_char(layout,scan&255,mods);
  }
  if (!c) return 0;
  struct u32_thread *thread=u32_thread();
  if (thread && thread->dead_layout!=(UINT)layout+1) {
    thread->dead_accent=0;thread->dead_layout=(UINT)layout+1;
  }
  unsigned pending=thread ? thread->dead_accent : 0;
  unsigned count=ciuki_input_compose_layout(layout,&pending,c,ciuki_input_dead(layout,scan&255,mods),out);
  if(thread)thread->dead_accent=pending;
  if(!count) {out[0]=c;return -1;}
  return (int)count;
}
int W32API ToUnicodeEx(UINT v, UINT scan, const uint8_t *keys, WCHAR *out,
                      int capacity, UINT flags, uintptr_t h) {
  U32_GUARD;
  if(!out || capacity<=0) return 0;
  unsigned chars[2];int count=translate_key(v,scan,keys,chars,flags,h);
  int written=count<0 ? 1 : count;
  if(written>capacity)written=capacity;
  for(int k=0;k<written;k++)out[k]=(WCHAR)chars[k];
  return count<0 ? -1 : written;
}
int W32API ToUnicode(UINT v, UINT scan, const uint8_t *keys, WCHAR *out,
                    int capacity, UINT flags) {
  return ToUnicodeEx(v,scan,keys,out,capacity,flags,GetKeyboardLayout(0));
}
int W32API ToAsciiEx(UINT v, UINT scan, const uint8_t *keys, uint16_t *out,
                    UINT flags, uintptr_t h) {
  U32_GUARD;
  if(!out)return 0;
  unsigned chars[2];int count=translate_key(v,scan,keys,chars,flags,h);
  if(!count)return 0;
  *out=(uint16_t)u32_ansi(chars[0]);
  if(count==2)*out|=(uint16_t)(uint8_t)u32_ansi(chars[1])<<8;
  return count;
}
int W32API ToAscii(UINT v, UINT scan, const uint8_t *keys, uint16_t *out, UINT flags) {
  return ToAsciiEx(v,scan,keys,out,flags,GetKeyboardLayout(0));
}
DWORD W32API OemKeyScan(uint16_t ch) {
  if (ch > 255)
    return 0xffffffffu;
  char byte = (char)ch;
  WCHAR cp;
  if (!MultiByteToWideChar(437, 0, &byte, 1, &cp, 1))
    return 0xffffffffu;
  int ansi = u32_ansi(cp);
  if (u32_scalar((uint8_t)ansi) != cp)
    return 0xffffffffu;
  int16_t key = VkKeyScanA((char)ansi);
  if (key == -1 || ((key >> 8) & 6) == 6)
    return 0xffffffffu;
  return MapVirtualKeyA(key & 255, 0) | ((DWORD)(uint16_t)key >> 8 << 16);
}
int W32API GetKeyNameTextA(LONG lp, char *out, int count) {
  U32_GUARD;
  if (!out || count <= 0)
    return 0;
  UINT scan = ((DWORD)lp >> 16) & 255, ext = ((DWORD)lp >> 24) & 1;
  const char *name = 0;
  char tmp[16] = {0};
  /* fx-l10n: key names come from the keyboard layout, as in Windows (the
   * layout DLL's name tables): an Italian layout gives the names Italian
   * Windows reports (kbdit), CP1252. */
  const struct ciuki_layout_info *layout_info = ciuki_keymap_info(u32_thread_layout(u32_thread()));
  int italian = layout_info && (layout_info->hkl & 0x3ffu) == 0x10u;
#define K(english, italian_name) (italian ? (italian_name) : (english))
  UINT key = scan == 0x45 ? (ext ? 144 : 19)
                          : u32_scan_vk(u32_thread_layout(u32_thread()), scan | (ext ? 0x100 : 0));
  if ((DWORD)lp & (1u << 25)) {
    if (key == 16)
      name = K("Shift", "Maiusc");
    if (key == 17)
      name = K("Ctrl", "Ctrl");
    if (key == 18)
      name = K("Alt", "Alt");
  }
  if (!name)
    switch (key) {
    case 8:
      name = K("Backspace", "Backspace");
      break;
    case 9:
      name = K("Tab", "Tab");
      break;
    case 13:
      name = ext ? K("Num Enter", "Invio (tast. num.)") : K("Enter", "Invio");
      break;
    case 16:
      name = scan == 0x36 ? K("Right Shift", "Maiusc destro") : K("Left Shift", "Maiusc");
      break;
    case 17:
      name = ext ? K("Right Ctrl", "Ctrl destro") : K("Left Ctrl", "Ctrl");
      break;
    case 18:
      name = ext ? K("Right Alt", "Alt Gr") : K("Left Alt", "Alt");
      break;
    case 19:
      name = K("Pause", "Pausa");
      break;
    case 20:
      name = K("Caps Lock", "Bloc Maiusc");
      break;
    case 27:
      name = K("Esc", "Esc");
      break;
    case 32:
      name = K("Space", "Barra spaziatrice");
      break;
    case 33:
      name = K("Page Up", "Pag su");
      break;
    case 34:
      name = K("Page Down", "Pag gi\xf9");
      break;
    case 35:
      name = K("End", "Fine");
      break;
    case 36:
      name = K("Home", "Home");
      break;
    case 37:
      name = K("Left", "Sinistra");
      break;
    case 38:
      name = K("Up", "Su");
      break;
    case 39:
      name = K("Right", "Destra");
      break;
    case 40:
      name = K("Down", "Gi\xf9");
      break;
    case 44:
      name = K("Print Screen", "Stamp");
      break;
    case 45:
      name = K("Insert", "Ins");
      break;
    case 46:
      name = K("Delete", "Canc");
      break;
    case 144:
      name = K("Num Lock", "Bloc Num");
      break;
    case 145:
      name = K("Scroll Lock", "Bloc Scorr");
      break;
    case 3:
      name = K("Break", "Interr");
      break;
    default:
      break;
    }
  if (!name) {
    if (key >= 0x70 && key <= 0x7b) {
      tmp[0] = 'F';
      UINT n = key - 0x6f;
      tmp[1] = n < 10 ? '0' + n : '1';
      if (n >= 10)
        tmp[2] = '0' + n % 10;
    } else if (key >= 0x60 && key <= 0x69) {
      w32_copy(tmp, "Num ", 4);
      tmp[4] = '0' + key - 0x60;
    } else {
      unsigned c = ciuki_keymap_char((int)u32_thread_layout(u32_thread()), scan, 0);
      if (c >= 'a' && c <= 'z')
        c -= 32;
      tmp[0] = (char)u32_ansi(c);
    }
    name = tmp;
  }
#undef K
  UINT n = w32_strlen(name);
  if (n >= (UINT)count)
    n = count - 1;
  w32_copy(out, name, n);
  out[n] = 0;
  return n;
}
int W32API GetKeyNameTextW(LONG lp, WCHAR *out, int count) {
  char name[64];
  if (!out || count <= 0)
    return 0;
  int n = GetKeyNameTextA(lp, name, 64);
  if (n >= count)
    n = count - 1;
  for (int i = 0; i < n; i++)
    out[i] = u32_scalar((uint8_t)name[i]);
  out[n] = 0;
  return n;
}
