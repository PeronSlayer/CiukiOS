/* Production USER/v3/kernel queue fixture with original DirectInput engine.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#define main user32_original_main
#include "../user32/user32_test.c"
#undef main
#include "input_tables.h"
#include "layout_vectors.h"
#include "../../../../apps/desktop/keymap.h"
#include "../../../../apps/desktop/input_vk.h"
#include <w32/dinput.h>
#include <w32/input_bridge.h>
#include <stdbool.h>
static unsigned notifications;
static unsigned play_queued,play_state,play_buffered;
extern void observer_bridge_begin(unsigned,unsigned,unsigned);
extern void observer_bridge_input(const char *);
extern bool observer_bridge_delivered(void);
extern bool observer_bridge_pending(void);
static bool observe_lifecycle;
void host_play_input_observe(const char *event,const char *module,const char *detail)
{
  if (strcmp(event,"play") || strcmp(module,"dinput.dll")) return;
  if (!strncmp(detail,"queue-",6)) play_queued++;
  else if (!strncmp(detail,"state-",6)) play_state++;
  else if (!strncmp(detail,"input-",6)) play_buffered++;
  else if (!strncmp(detail,"clear-",6)) {}
  else CHECK(0);
  if (observe_lifecycle) observer_bridge_input(detail);
}
static unsigned language_changes;
static uintptr_t language_hkl;
static LRESULT W32API layout_procedure(HWND h,UINT m,WPARAM wp,LPARAM lp) {
  if(m==0x51) {language_changes++;language_hkl=(uintptr_t)lp;}
  return procedure(h,m,wp,lp);
}
BOOL W32API SetEvent(HANDLE h) {
  CHECK(h == (HANDLE)77);
  notifications++;
  return 1;
}
static void di_event(HWND h, UINT opcode, UINT type, UINT code, int x, int y,
                     DWORD stamp) {
  struct u32_window *w = u32_window(h);
  struct ciuki_input_event e = {.type = type,
                                .code = code,
                                .value = x,
                                .value2 = y,
                                .monotonic_ns = (uint64_t)stamp * 1000000};
  UINT values[10] = {0};
  w32_copy(values, &e, 40);
  event(w, opcode, values, 10);
  u32_pump();
}
/* The same packet left in the channel for the next USER pump. */
static void di_event_queued(HWND h, UINT opcode, UINT type, UINT code, int x,
                            int y, DWORD stamp) {
  struct u32_window *w = u32_window(h);
  struct ciuki_input_event e = {.type = type,
                                .code = code,
                                .value = x,
                                .value2 = y,
                                .monotonic_ns = (uint64_t)stamp * 1000000};
  UINT values[10] = {0};
  w32_copy(values, &e, 40);
  event(w, opcode, values, 10);
}
static unsigned enum_count, enum_size;
static BOOL W32API count_object(const void *record, void *context) {
  (void)context;
  enum_count++;
  CHECK(w32_u32(record) == enum_size);
  return 1;
}
static void layouts(void) {
  uint8_t keys[256] = {0};
  uint16_t out = 0;
  char name[64];
  uintptr_t list[2];
  CHECK(GetKeyboardLayoutList(0, 0) == 2 &&
        GetKeyboardLayoutList(2, list) == 2);
  CHECK(GetKeyboardType(0) == 4 && GetKeyboardType(2) == 12);
  for (UINT layout = 0; layout < 2; layout++) {
    u32_layout = layout;
    uintptr_t h = layout ? 0x04100410 : 0x04090409;
    CHECK(GetKeyboardLayoutNameA(name) &&
          !strcmp(name, layout ? "00000410" : "00000409"));
    for (UINT i = 0; i < sizeof(pinned_keys) / sizeof(*pinned_keys); i++) {
      const unsigned *row = pinned_keys[i];
      CHECK(u32_scan_vk(layout, row[0]) == row[1 + layout]);
      CHECK(u32_dik(row[0]) == row[3]);
      CHECK(u32_key_lparam(row[0], 1, 0, 0) == row[4]);
      CHECK(MapVirtualKeyExA(row[0], 1, h) == row[1 + layout]);
    }
    for (UINT i = 0; i < sizeof(pinned_chars) / sizeof(*pinned_chars); i++) {
      const unsigned *r = pinned_chars[i];
      if (r[0] != layout)
        continue;
      memset(keys, 0, 256);
      keys[16] = r[2] & 1 ? 128 : 0;
      keys[165] = r[2] & 2 ? 128 : 0;
      keys[20] = r[2] & 4 ? 1 : 0;
      UINT vk = u32_scan_vk(layout, r[1]);
      /* G12: Italian Shift+^ is a dead key. Consume it with Space so each
       * pinned scalar remains independent of the preceding table row. */
      BOOL dead = layout == 1 && r[1] == 0x0d && (r[2] & 1);
      CHECK(ToAsciiEx(vk, r[1], keys, &out, 0, h) == (dead ? -1 : 1) &&
            out == u32_ansi(r[3]));
      if (dead)
        CHECK(ToAsciiEx(' ', 0x39, keys, &out, 0, h) == 1 && out == r[3]);
    }
    CHECK(MapVirtualKeyA('Q', 0) == 0x10 && MapVirtualKeyA('Q', 2) == 'Q');
    CHECK(MapVirtualKeyA(0x36, 3) == 161 && MapVirtualKeyA(0xe01d, 3) == 163);
    CHECK(MapVirtualKeyA(165, 0) == 0x38);
    /* fx-l10n: key names follow the thread's layout (kbdit names in Italian);
     * the loop above leaves the Italian layout selected, these are kbdus. */
    u32_layout = 0;
    CHECK(GetKeyNameTextA(0x11d0000, name, 64) && !strcmp(name, "Right Ctrl"));
    CHECK(GetKeyNameTextA(0x37 << 16 | 1u << 24, name, 64) &&
          !strcmp(name, "Print Screen"));
    CHECK(VkKeyScanA('A') == ('A' | 0x100));
    CHECK(OemKeyScan('a') == 0x1e && OemKeyScan(0xffff) == 0xffffffffu);
  }
  u32_layout = 1;
  memset(keys, 0, 256);
  keys[16] = 128;
  CHECK(ToAscii(0xdd, 0x0d, keys, &out, 0) == -1 && out == '^');
  keys[16] = 0;
  CHECK(ToAscii('A', 0x1e, keys, &out, 0) == 1 && out == 0xe2); /* â */
  CHECK(VkKeyScanA((char)0x80) == ('E' | 0x600));
  CHECK(ActivateKeyboardLayout(0x04090409, 0) == 0x04100410 &&
        GetKeyboardLayout(0) == 0x04090409);
  CHECK(ToAscii(0x67, 0x47, keys, &out, 0) == 1 && out == '7');
  CHECK(ToAscii(0x24, 0x47, keys, &out, 0) == 0);
  puts("PASS pinned US/Italian scan VK DIK lParam characters; spacing accents "
       "and dead-key composition");
}
static void extended_layouts(void) {
  uintptr_t list[CIUKI_LAYOUT_COUNT];WCHAR out[2];uint16_t ansi;uint8_t keys[256]={0};
  shared_input[DESK_INPUT_INSTALLED-1]=CIUKI_LAYOUT_ALL;
  u32_input_snapshot(shared_input);
  ActivateKeyboardLayout(0x04090409,0x100);
  CHECK(GetKeyboardLayoutList(0,0)==CIUKI_LAYOUT_COUNT);
  CHECK(GetKeyboardLayoutList(CIUKI_LAYOUT_COUNT,list)==CIUKI_LAYOUT_COUNT);
  for(UINT k=0;k<sizeof(source_layouts)/sizeof(source_layouts[0]);k++) {
    const struct layout_identity *r=&source_layouts[k];
    const struct ciuki_layout_info *info=ciuki_keymap_info(r->layout);
    CHECK(info->klid==r->klid && info->hkl==r->hkl);
    BOOL found=0;
    for(UINT i=0;i<CIUKI_LAYOUT_COUNT;i++)if(list[i]==r->hkl)found=1;
    CHECK(found);
  }
  CHECK(GetKeyboardLayoutList(1,list)==1 && !GetKeyboardLayoutList(-1,list));
  for(UINT k=0;k<CIUKI_LAYOUT_COUNT;k++) {
    uintptr_t old=GetKeyboardLayout(0),h=ciuki_keymap_info(k)->hkl;
    for (UINT scan=0;scan<=0x200;scan++)
      CHECK(u32_scan_vk(k,scan)==ciuki_input_vk(k,scan));
    unsigned before=language_changes;
    CHECK(ActivateKeyboardLayout(h,0)==old && GetKeyboardLayout(0)==h);
    CHECK(old==h || (language_changes>before && language_hkl==h));
    char name[9],expected[9];snprintf(expected,sizeof(expected),"%08X",ciuki_keymap_info(k)->klid);
    CHECK(GetKeyboardLayoutNameA(name) && !strcmp(name,expected));
  }
  CHECK(ActivateKeyboardLayout(1,0)==ciuki_keymap_info(CIUKI_LAYOUT_COUNT-1)->hkl);
  CHECK(GetKeyboardLayout(0)==ciuki_keymap_info(0)->hkl);
  CHECK(ActivateKeyboardLayout(0,0)==ciuki_keymap_info(0)->hkl);
  CHECK(GetKeyboardLayout(0)==ciuki_keymap_info(CIUKI_LAYOUT_COUNT-1)->hkl);
  CHECK(!ActivateKeyboardLayout(0xdeadbeef,0));
  CHECK(MapVirtualKeyExA(0x15,1,0x04070407)=='Z');
  CHECK(MapVirtualKeyExA(0x10,1,0x040c040c)=='A');
  CHECK(MapVirtualKeyExA('M',0,0x040c040c)==0x27);
  CHECK(MapVirtualKeyExA(0x32,1,0x040c040c)==0xbc);
  CHECK(ToUnicodeEx(0xdd,0,keys,out,2,0,0x040c040c)==-1 && out[0]=='^');
  CHECK(ToUnicodeEx(32,0x39,keys,out,2,0,0x040c040c)==1);
  for(UINT k=0;k<sizeof(source_chars)/sizeof(source_chars[0]);k++) {
    const struct layout_character *r=&source_chars[k];uintptr_t h=ciuki_keymap_info(r->layout)->hkl;
    memset(keys,0,sizeof(keys));keys[16]=r->mods&1 ? 128 : 0;
    keys[165]=r->mods&2 ? 128 : 0;keys[20]=r->mods&4 ? 1 : 0;
    /* Non-character scan positions have separate VK/control semantics. */
    if(!r->cp)continue;
    UINT vk=u32_scan_vk(r->layout,r->scan);
    CHECK(ToUnicodeEx(vk,r->scan,keys,out,2,0,h)==(r->dead ? -1 : 1) && out[0]==r->cp);
    if(r->dead) {
      uint8_t plain[256]={0};CHECK(ToUnicodeEx(32,0x39,plain,out,2,0,h)==1 && out[0]==r->cp);
    }
    CHECK(ToAsciiEx(vk,r->scan,keys,&ansi,0,h)==(r->dead ? -1 : 1) && ansi==u32_ansi(r->cp));
    if(r->dead) {uint8_t plain[256]={0};CHECK(ToUnicodeEx(32,0x39,plain,out,2,0,h)==1);}
  }
  for(UINT k=0;k<sizeof(source_pairs)/sizeof(source_pairs[0]);k++) {
    const struct layout_pair *r=&source_pairs[k];
    u32_thread()->dead_accent=r->accent;u32_thread()->dead_layout=r->layout+1;
    memset(keys,0,sizeof(keys));uintptr_t h=ciuki_keymap_info(r->layout)->hkl;
    BOOL found=0;
    for(UINT mods=0;mods<8 && !found;mods++)for(UINT scan=1;scan<0x74;scan++) {
      if(ciuki_keymap_char((int)r->layout,scan,mods)!=r->base)continue;
      keys[16]=mods&1 ? 128 : 0;keys[165]=mods&2 ? 128 : 0;keys[20]=mods&4 ? 1 : 0;
      CHECK(ToUnicodeEx(u32_scan_vk(r->layout,scan),scan,keys,out,2,0,h)==1 && out[0]==r->result);
      found=1;break;
    }
    CHECK(found);
  }
  memset(keys,0,sizeof(keys));ActivateKeyboardLayout(ciuki_keymap_info(CIUKI_LAYOUT_US_INTL)->hkl,0);
  CHECK(ToUnicode(0xde,0x28,keys,out,2,0)==-1 && out[0]==0x27);
  CHECK(ToUnicode('X',0x2d,keys,out,2,0)==2 && out[0]==0x27 && out[1]=='x');
  CHECK(ToUnicode('A',0x1e,keys,out,0,0)==0);
  CHECK(ToUnicode('A',0x801e,keys,out,2,0)==0);
  unsigned owner=ui_kernel_current();DWORD tid=ui_kernel_tid();
  uintptr_t main_layout=GetKeyboardLayout(0);
  ui_kernel_switch(1);DWORD other=ui_kernel_tid();
  CHECK(GetKeyboardLayout(0)==0x04090409 && GetKeyboardLayout(tid)==main_layout);
  CHECK(ActivateKeyboardLayout(ciuki_keymap_info(CIUKI_LAYOUT_DE)->hkl,0)==0x04090409);
  CHECK(GetKeyboardLayout(tid)==main_layout);
  ui_kernel_switch(owner);
  CHECK(GetKeyboardLayout(0)==main_layout && GetKeyboardLayout(other)==0x04070407);
  CHECK(!GetKeyboardLayout(0xffffffffu));
  ActivateKeyboardLayout(ciuki_keymap_info(CIUKI_LAYOUT_FR)->hkl,0x100);
  CHECK(GetKeyboardLayout(0)==0x040c040c && GetKeyboardLayout(other)==0x040c040c);
  ActivateKeyboardLayout(0x04090409,0x100);
  ActivateKeyboardLayout(0x409,0);CHECK(GetKeyboardLayout(0)==0x04090409);
  shared_input[0]=0;shared_input[DESK_INPUT_INSTALLED-1]=3;u32_input_snapshot(shared_input);u32_layout=0;
  CHECK(!ActivateKeyboardLayout(ciuki_keymap_info(CIUKI_LAYOUT_DE)->hkl,0));
  puts("PASS fx-layouts: installed HKL list, activation, KLIDs, all source characters, ANSI, Unicode and dead compositions");
  puts("PASS fx-layouts independent thread HKLs, TID query and process activation");
}
static MSG next_key(HWND h) {
  MSG m;
  CHECK(PeekMessageA(&m, h, WM_KEYDOWN, WM_SYSKEYUP, PM_REMOVE));
  return m;
}
static void extended_messages(HWND h) {
  shared_input[0]=CIUKI_LAYOUT_DE;shared_input[DESK_INPUT_INSTALLED-1]=3|(1u<<CIUKI_LAYOUT_DE)|(1u<<CIUKI_LAYOUT_US_INTL);
  u32_input_snapshot(shared_input);
  CHECK(language_hkl==0x04070407);
  u32_clear_input();MSG msg;
  while(PeekMessageA(&msg,0,WM_KEYDOWN,WM_SYSKEYUP,PM_REMOVE)) {}
  di_event(h,DESK_KEY,CIUKI_INPUT_KEY,0x29,1,0,190);
  di_event(h,DESK_KEY,CIUKI_INPUT_TEXT,'^',0,0,190);
  msg=next_key(h);CHECK(msg.message==WM_KEYDOWN && TranslateMessage(&msg));
  CHECK(PeekMessageA(&msg,h,0x103,0x103,PM_REMOVE) && msg.wParam=='^');
  di_event(h,DESK_KEY,CIUKI_INPUT_KEY,0x29,0,0,191);(void)next_key(h);
  di_event(h,DESK_KEY,CIUKI_INPUT_KEY,0x1e,1,0,192);
  di_event(h,DESK_KEY,CIUKI_INPUT_TEXT,'a',0,0,192);
  msg=next_key(h);CHECK(msg.message==WM_KEYDOWN && TranslateMessage(&msg));
  CHECK(PeekMessageA(&msg,h,WM_CHAR,WM_CHAR,PM_REMOVE) && msg.wParam==0xe2);
  di_event(h,DESK_KEY,CIUKI_INPUT_KEY,0x1e,0,0,193);(void)next_key(h);
  ActivateKeyboardLayout(ciuki_keymap_info(CIUKI_LAYOUT_US_INTL)->hkl,0);
  /* The desktop supplies German ä, but this thread selected US-International. */
  di_event(h,DESK_KEY,CIUKI_INPUT_KEY,0x28,1,0,194);
  di_event(h,DESK_KEY,CIUKI_INPUT_TEXT,0xe4,0,0,194);
  msg=next_key(h);CHECK(TranslateMessage(&msg));
  CHECK(PeekMessageA(&msg,h,0x103,0x103,PM_REMOVE) && msg.wParam==0x27);
  di_event(h,DESK_KEY,CIUKI_INPUT_KEY,0x28,0,0,195);(void)next_key(h);
  di_event(h,DESK_KEY,CIUKI_INPUT_KEY,0x1e,1,0,196);
  di_event(h,DESK_KEY,CIUKI_INPUT_TEXT,'a',0,0,196);
  msg=next_key(h);CHECK(TranslateMessage(&msg));
  CHECK(PeekMessageA(&msg,h,WM_CHAR,WM_CHAR,PM_REMOVE) && msg.wParam==0xe1);
  di_event(h,DESK_KEY,CIUKI_INPUT_KEY,0x1e,0,0,197);(void)next_key(h);
  shared_input[DESK_INPUT_INSTALLED-1]&=~(1u<<CIUKI_LAYOUT_US_INTL);
  u32_input_snapshot(shared_input);CHECK(GetKeyboardLayout(0)==0x04070407);
  CHECK(language_hkl==0x04070407);
  shared_input[0]=0;shared_input[DESK_INPUT_INSTALLED-1]=3;u32_input_snapshot(shared_input);
  puts("PASS fx-layouts WM_INPUTLANGCHANGE, German WM_DEADCHAR and composed WM_CHAR");
  puts("PASS fx-layouts thread-local text translation and removal of an activated layout");
}
static void message_edges(HWND h) {
  MSG msg;
  while (PeekMessageA(&msg, 0, WM_KEYDOWN, WM_SYSKEYUP, PM_REMOVE)) {
  }
  u32_clear_input();
  di_event(h, DESK_KEY, CIUKI_INPUT_KEY, 0x2a, 1, 0, 200);
  di_event(h, DESK_KEY, CIUKI_INPUT_KEY, 0x36, 1, 0, 201);
  di_event(h, DESK_KEY, CIUKI_INPUT_KEY, 0x2a, 0, 0, 202);
  CHECK(GetAsyncKeyState(16) & 0x8000);
  CHECK(!(GetAsyncKeyState(160) & 0x8000));
  CHECK(GetAsyncKeyState(161) & 0x8000);
  CHECK(next_key(h).lParam == 0x002a0001);
  CHECK(next_key(h).lParam == 0x00360001);
  next_key(h);
  CHECK(GetKeyState(16) & 0x8000);
  CHECK(GetKeyState(161) & 0x8000);
  di_event(h, DESK_KEY, CIUKI_INPUT_KEY, 0x36, 0, 0, 203);
  next_key(h);
  CHECK(!GetKeyState(16));
  di_event(h, DESK_KEY, CIUKI_INPUT_KEY, 0x47, 1, 0, 204);
  CHECK(next_key(h).wParam == 36);
  di_event(h, DESK_KEY, CIUKI_INPUT_KEY, 0x47, 0, 0, 205);
  next_key(h);
  di_event(h, DESK_KEY, CIUKI_INPUT_KEY, 0x45, 1, 0, 206);
  next_key(h);
  di_event(h, DESK_KEY, CIUKI_INPUT_KEY, 0x45, 2, 0, 207);
  CHECK((DWORD)next_key(h).lParam == 0x41450001);
  di_event(h, DESK_KEY, CIUKI_INPUT_KEY, 0x45, 0, 0, 208);
  next_key(h);
  CHECK(GetKeyState(144) == 1);
  char lock_name[32];
  CHECK(GetKeyNameTextA(0x01450001, lock_name, 32) &&
        !strcmp(lock_name, "Num Lock"));
  CHECK(GetKeyNameTextA(0x00450001, lock_name, 32) &&
        !strcmp(lock_name, "Pause"));
  di_event(h, DESK_KEY, CIUKI_INPUT_KEY, 0x44, 1, 0, 208);
  msg = next_key(h);
  CHECK(msg.message == WM_SYSKEYDOWN && !((DWORD)msg.lParam & (1u << 29)));
  di_event(h, DESK_KEY, CIUKI_INPUT_KEY, 0x44, 0, 0, 208);
  CHECK(next_key(h).message == WM_SYSKEYUP);
  di_event(h, DESK_KEY, CIUKI_INPUT_KEY, 0x47, 1, 0, 209);
  CHECK(next_key(h).wParam == 0x67);
  di_event(h, DESK_KEY, CIUKI_INPUT_KEY, 0x2a, 1, 0, 210);
  next_key(h);
  di_event(h, DESK_KEY, CIUKI_INPUT_KEY, 0x47, 0, 0, 211);
  CHECK(next_key(h).wParam == 0x67);
  di_event(h, DESK_KEY, CIUKI_INPUT_KEY, 0x2a, 0, 0, 212);
  next_key(h);
  di_event(h, DESK_KEY, CIUKI_INPUT_KEY, 0x200, 1, 0, 213);
  msg = next_key(h);
  CHECK(msg.wParam == 19 && (DWORD)msg.lParam == 0x00450001);
  di_event(h, DESK_KEY, CIUKI_INPUT_KEY, 0x200, 0, 0, 214);
  CHECK((DWORD)next_key(h).lParam == 0xc0450001);
  di_event(h, DESK_KEY, CIUKI_INPUT_KEY, 0x146, 1, 0, 215);
  CHECK(next_key(h).wParam == 3);
  di_event(h, DESK_KEY, CIUKI_INPUT_KEY, 0x146, 0, 0, 216);
  next_key(h);
  di_event(h, DESK_KEY, CIUKI_INPUT_KEY, 0x137, 1, 0, 217);
  CHECK(!PeekMessageA(&msg, h, WM_KEYDOWN, WM_SYSKEYUP, PM_REMOVE));
  di_event(h, DESK_KEY, CIUKI_INPUT_KEY, 0x137, 0, 0, 218);
  msg = next_key(h);
  CHECK(msg.wParam == 44 && (DWORD)msg.lParam == 0xc1370001);
  di_event(h, DESK_MOTION, CIUKI_INPUT_WHEEL, 0, -2, 0, 219);
  CHECK(PeekMessageA(&msg, h, WM_MOUSEWHEEL, WM_MOUSEWHEEL, PM_REMOVE) &&
        (int16_t)(msg.wParam >> 16) == -240);
  DWORD lines = 0;
  CHECK(SystemParametersInfoA(104, 0, &lines, 0) && lines == 3);
  di_event(h, DESK_KEY, CIUKI_INPUT_KEY, 0x1e, 1, 0, 220);
  ui_kernel_switch(1);
  CHECK(!GetKeyState('A') && (GetAsyncKeyState('A') & 0x8000));
  ui_kernel_switch(0);
  next_key(h);
  CHECK(GetKeyState('A') & 0x8000);
  u32_clear_input();
  CHECK(!GetKeyState('A') && !GetAsyncKeyState('A'));
  RECT old_clip = {15, 40, 50, 70};
  CHECK(ClipCursor(&old_clip));
  u32_clear_input();
  RECT bounds;
  CHECK(GetClipCursor(&bounds) && bounds.right == (LONG)u32_screen_w);
  CHECK(outgoing[outgoing_count - 1].data[1] == DESK_V3_POINTER &&
        !desk_get32(outgoing[outgoing_count - 1].data + 16));
  puts("PASS modifier sides, lock repeats, keypad, Pause/Break, Snapshot-up, "
       "wheel and thread/global key state");
}
static IDirectInputDevice *device(IDirectInput *input, const GUID *guid,
                                  const DIDATAFORMAT *f, HWND h, UINT coop) {
  IDirectInputDevice *d = 0;
  CHECK(input->lpVtbl->CreateDevice(input, guid, &d, 0) == DI_OK && d);
  CHECK(d->lpVtbl->SetDataFormat(d, f) == DI_OK);
  CHECK(d->lpVtbl->SetCooperativeLevel(d, h, coop) == DI_OK);
  return d;
}
static void observer_devices(IDirectInput *input,HWND h) {
  DIOBJECTDATAFORMAT escape_object={&GUID_Key,0,DIDFT_BUTTON|DIDFT_MAKEINSTANCE(1),0};
  DIDATAFORMAT escape={sizeof(escape),sizeof(escape_object),DIDF_RELAXIS,1,1,&escape_object};
  IDirectInputDevice *a=device(input,&GUID_SysKeyboard,&c_dfDIKeyboard,h,
                               DISCL_BACKGROUND|DISCL_NONEXCLUSIVE);
  IDirectInputDevice *b=device(input,&GUID_SysKeyboard,&escape,h,
                               DISCL_BACKGROUND|DISCL_NONEXCLUSIVE);
  DIPROPDWORD buffer={{20,16,0,0},8};
  CHECK(a->lpVtbl->SetProperty(a,DIPROP_BUFFERSIZE,&buffer.diph)==DI_OK);
  CHECK(b->lpVtbl->SetProperty(b,DIPROP_BUFFERSIZE,&buffer.diph)==DI_OK);
  CHECK(a->lpVtbl->Acquire(a)==DI_OK && b->lpVtbl->Acquire(b)==DI_OK);
  uint8_t keys[256],escape_state=255;
  DIDEVICEOBJECTDATA records[8]; DWORD count;

  observer_bridge_begin(2,65537,0x1e); observe_lifecycle=true;
  di_event(h,DESK_KEY,CIUKI_INPUT_KEY,0x1e,1,0,1041);
  CHECK(observer_bridge_pending() && !observer_bridge_delivered());
  CHECK(b->lpVtbl->Unacquire(b)==DI_OK);
  CHECK(observer_bridge_pending() && !observer_bridge_delivered());
  CHECK(a->lpVtbl->GetDeviceState(a,256,keys)==DI_OK && keys[0x1e]==128);
  CHECK(observer_bridge_delivered());
  observe_lifecycle=false;
  di_event(h,DESK_KEY,CIUKI_INPUT_KEY,0x1e,0,0,1042);
  CHECK(a->lpVtbl->Unacquire(a)==DI_OK && a->lpVtbl->Acquire(a)==DI_OK);
  CHECK(b->lpVtbl->Acquire(b)==DI_OK);
  puts("PASS fx-playobs two keyboards: clearing B preserves A's unread edge");

  observer_bridge_begin(2,65537,0x1e); observe_lifecycle=true;
  di_event(h,DESK_KEY,CIUKI_INPUT_KEY,0x1e,1,0,1043);
  CHECK(observer_bridge_pending() && !observer_bridge_delivered());
  CHECK(b->lpVtbl->GetDeviceState(b,1,&escape_state)==DI_OK && !escape_state);
  CHECK(!observer_bridge_delivered());
  count=8;
  CHECK(b->lpVtbl->GetDeviceData(b,sizeof(*records),records,&count,0)==DI_OK && !count);
  CHECK(!observer_bridge_delivered());
  CHECK(b->lpVtbl->Release(b)==0 && observer_bridge_pending());
  count=8;
  CHECK(a->lpVtbl->GetDeviceData(a,sizeof(*records),records,&count,DIGDD_PEEK)==DI_OK && count==1);
  CHECK(!observer_bridge_delivered());
  count=8;
  CHECK(a->lpVtbl->GetDeviceData(a,sizeof(*records),records,&count,0)==DI_OK && count==1 &&
        records[0].dwOfs==0x1e && records[0].dwData==128);
  CHECK(observer_bridge_delivered());
  observe_lifecycle=false;
  di_event(h,DESK_KEY,CIUKI_INPUT_KEY,0x1e,0,0,1044);
  CHECK(a->lpVtbl->Unacquire(a)==DI_OK && a->lpVtbl->Acquire(a)==DI_OK);
  puts("PASS fx-playobs two formats: B's zero state/empty buffer cannot acknowledge A; A's buffered read does");

  /* Both devices can retain the same edge. Clearing either one must leave
   * the other's actual unread receipt available, regardless of queue order. */
  b=device(input,&GUID_SysKeyboard,&c_dfDIKeyboard,h,DISCL_BACKGROUND|DISCL_NONEXCLUSIVE);
  CHECK(b->lpVtbl->Acquire(b)==DI_OK);
  observer_bridge_begin(2,65537,0x1e); observe_lifecycle=true;
  di_event(h,DESK_KEY,CIUKI_INPUT_KEY,0x1e,1,0,1045);
  CHECK(b->lpVtbl->Unacquire(b)==DI_OK && observer_bridge_pending());
  CHECK(a->lpVtbl->GetDeviceState(a,256,keys)==DI_OK && keys[0x1e]==128);
  CHECK(observer_bridge_delivered());
  observe_lifecycle=false;
  di_event(h,DESK_KEY,CIUKI_INPUT_KEY,0x1e,0,0,1046);
  CHECK(b->lpVtbl->Acquire(b)==DI_OK);
  observer_bridge_begin(2,65537,0x1e); observe_lifecycle=true;
  di_event(h,DESK_KEY,CIUKI_INPUT_KEY,0x1e,1,0,1047);
  CHECK(a->lpVtbl->Unacquire(a)==DI_OK && observer_bridge_pending());
  CHECK(b->lpVtbl->GetDeviceState(b,256,keys)==DI_OK && keys[0x1e]==128);
  CHECK(observer_bridge_delivered()); observe_lifecycle=false;
  di_event(h,DESK_KEY,CIUKI_INPUT_KEY,0x1e,0,0,1048);
  CHECK(a->lpVtbl->Release(a)==0 && b->lpVtbl->Release(b)==0);
  puts("PASS fx-playobs duplicate device edges remain independent in either clear order");
}
static void versions(HWND h) {
  const GUID *iids[] = {&IID_IDirectInputA,  &IID_IDirectInputW,
                        &IID_IDirectInput2A, &IID_IDirectInput2W,
                        &IID_IDirectInput7A, &IID_IDirectInput7W,
                        &IID_IDirectInput8A, &IID_IDirectInput8W};
  const GUID *diids[] = {&IID_IDirectInputDeviceA,  &IID_IDirectInputDeviceW,
                         &IID_IDirectInputDevice2A, &IID_IDirectInputDevice2W,
                         &IID_IDirectInputDevice7A, &IID_IDirectInputDevice7W,
                         &IID_IDirectInputDevice8A, &IID_IDirectInputDevice8W};
  DWORD versions[] = {0x300, 0x500, 0x700, 0x800};
  for (UINT v = 0; v < 4; v++)
    for (UINT wide = 0; wide < 2; wide++) {
      IDirectInput *input = 0;
      CHECK(DirectInputCreateEx(0, versions[v], iids[v * 2 + wide],
                                (void **)&input, 0) == DI_OK);
      enum_count = 0;
      enum_size =
          versions[v] < 0x500 ? (wide ? 1080 : 560) : (wide ? 1100 : 580);
      CHECK(input->lpVtbl->EnumDevices(input, 0, count_object, 0,
                                       DIEDFL_ATTACHEDONLY) == DI_OK &&
            enum_count == 2);
      enum_count = 0;
      CHECK(input->lpVtbl->EnumDevices(input, 4, count_object, 0, 1) == DI_OK &&
            enum_count == 0);
      enum_count = 0;
      CHECK(input->lpVtbl->EnumDevices(input, 1, count_object, 0, 1) == DI_OK &&
            enum_count == 0);
      enum_count = 0;
      CHECK(input->lpVtbl->EnumDevices(input, 2, count_object, 0, 1) == DI_OK &&
            enum_count == 1);
      for (UINT kind = 0; kind < 2; kind++) {
        IDirectInputDevice *d = 0;
        CHECK(input->lpVtbl->CreateDevice(
                  input, kind ? &GUID_SysMouse : &GUID_SysKeyboard, &d, 0) ==
              DI_OK);
        IDirectInputDevice *view = 0;
        CHECK(d->lpVtbl->QueryInterface(d, diids[v * 2 + wide],
                                        (void **)&view) == DI_OK);
        enum_count = 0;
        enum_size =
            versions[v] < 0x500 ? (wide ? 552 : 292) : (wide ? 576 : 316);
        CHECK(view->lpVtbl->EnumObjects(view, count_object, 0, 0) == DI_OK &&
              enum_count == (kind ? 11 : 256));
        uint8_t info[1104];
        memset(info, 0xa5, sizeof(info));
        w32_put32(info, wide ? 1080 : 560);
        CHECK(view->lpVtbl->GetDeviceInfo(view, info) == DI_OK &&
              info[wide ? 1080 : 560] == 0xa5);
        w32_put32(info, wide ? 1100 : 580);
        CHECK(view->lpVtbl->GetDeviceInfo(view, info) == DI_OK &&
              info[wide ? 1100 : 580] == 0xa5);
        w32_put32(info, 12);
        CHECK(view->lpVtbl->GetDeviceInfo(view, info) == DIERR_INVALIDPARAM);
        DIDEVCAPS caps = {.dwSize = 24};
        CHECK(view->lpVtbl->GetCapabilities(view, &caps) == DI_OK &&
              caps.dwButtons == (kind ? 8 : 256));
        caps.dwSize = 44;
        CHECK(view->lpVtbl->GetCapabilities(view, &caps) == DI_OK);
        DWORD old_size = wide ? 552 : 292, full_size = old_size + 24;
        DWORD object = kind ? DIDFT_AXIS | DIDFT_MAKEINSTANCE(1)
                            : DIDFT_BUTTON | DIDFT_MAKEINSTANCE(30);
        memset(info, 0xa5, sizeof(info));
        w32_put32(info, old_size);
        CHECK(view->lpVtbl->GetObjectInfo(view, info, object, DIPH_BYID) ==
                  DI_OK &&
              info[old_size] == 0xa5);
        w32_put32(info, full_size);
        CHECK(view->lpVtbl->GetObjectInfo(view, info, object, DIPH_BYID) ==
                  DI_OK &&
              info[full_size] == 0xa5);
        w32_put32(info, full_size - 1);
        CHECK(view->lpVtbl->GetObjectInfo(view, info, object, DIPH_BYID) ==
              DIERR_INVALIDPARAM);
        caps.dwSize = 25;
        CHECK(view->lpVtbl->GetCapabilities(view, &caps) == DIERR_INVALIDPARAM);
        CHECK(view->lpVtbl->SetDataFormat(
                  view, kind ? &c_dfDIMouse : &c_dfDIKeyboard) == DI_OK);
        CHECK(view->lpVtbl->SetCooperativeLevel(
                  view, h, DISCL_FOREGROUND | DISCL_NONEXCLUSIVE) == DI_OK);
        CHECK(view->lpVtbl->Acquire(view) == DI_OK &&
              view->lpVtbl->Acquire(view) == DI_NOEFFECT);
        uint8_t state[256];
        CHECK(view->lpVtbl->GetDeviceState(view, kind ? 16 : 256, state) ==
              DI_OK);
        CHECK(view->lpVtbl->GetDeviceState(view, kind ? 20 : 255, state) ==
              DIERR_INVALIDPARAM);
        CHECK(view->lpVtbl->SetDataFormat(view, &c_dfDIMouse2) ==
              DIERR_ACQUIRED);
        DWORD count = DI_INFINITE;
        DIDEVICEOBJECTDATA data;
        CHECK(view->lpVtbl->GetDeviceData(view, 16, &data, &count, 0) ==
                  DIERR_NOTBUFFERED &&
              count == 0);
        DIPROPDWORD prop = {{20, 16, 0, 0}, 4};
        CHECK(view->lpVtbl->SetProperty(view, DIPROP_BUFFERSIZE, &prop.diph) ==
              DIERR_ACQUIRED);
        CHECK(view->lpVtbl->Poll(view) == DI_NOEFFECT &&
              view->lpVtbl->RunControlPanel(view, h, 0) == DI_OK);
        CHECK(view->lpVtbl->Unacquire(view) == DI_OK);
        CHECK(view->lpVtbl->GetDeviceState(view, kind ? 16 : 256, state) ==
              DIERR_NOTACQUIRED);
        if (kind)
          CHECK(view->lpVtbl->SetDataFormat(view, &c_dfDIMouse2) == DI_OK);
        CHECK(view->lpVtbl->Initialize(view, 0, versions[v],
                                       kind ? &GUID_SysMouse
                                            : &GUID_SysKeyboard) == DI_OK);
        CHECK(view->lpVtbl->BuildActionMap(view, 0, 0, 0) == DIERR_UNSUPPORTED);
        void *effect = (void *)1;
        CHECK(view->lpVtbl->CreateEffect(view, 0, 0, &effect, 0) ==
                  DIERR_UNSUPPORTED &&
              !effect);
        CHECK(view->lpVtbl->EnumCreatedEffectObjects(view, 0, 0, 0) ==
              DIERR_UNSUPPORTED);
        view->lpVtbl->Release(view);
        CHECK(d->lpVtbl->Release(d) == 0);
      }
      if (v == 3) {
        const IDirectInput8Vtbl *vt = (const void *)input->lpVtbl;
        CHECK(vt->EnumDevicesBySemantics(input, 0, 0, 0, 0, 0) == DI_OK);
        CHECK(vt->ConfigureDevices(input, 0, 0, 0, 0) == DIERR_UNSUPPORTED);
      } else {
        IDirectInputDevice *d = 0;
        CHECK(input->lpVtbl->CreateDeviceEx(input, &GUID_SysKeyboard,
                                            diids[v * 2 + wide], (void **)&d,
                                            0) == DI_OK);
        d->lpVtbl->Release(d);
      }
      CHECK(input->lpVtbl->Release(input) == 0);
    }
  puts("PASS all interface versions A/W, sizes, objects and standard formats");
}
static void stream(HWND h) {
  IDirectInput *input = 0;
  CHECK(DirectInput8Create(0, 0x800, &IID_IDirectInput8A, (void **)&input, 0) ==
        DI_OK);
  HWND popup =
      CreateWindowExA(0, "input fixture", "Owned", WS_POPUP | WS_VISIBLE, 15,
                      15, 60, 60, h, 0, 0, 0);
  HWND child_window =
      CreateWindowExA(0, "input fixture", "Child", WS_CHILD | WS_VISIBLE, 1, 1,
                      20, 20, h, 0, 0, 0);
  CHECK(popup && child_window && GetParent(popup) == h);
  IDirectInputDevice *probe = 0;
  CHECK(input->lpVtbl->CreateDevice(input, &GUID_SysKeyboard, &probe, 0) ==
        DI_OK);
  CHECK(probe->lpVtbl->SetCooperativeLevel(
            probe, popup, DISCL_FOREGROUND | DISCL_NONEXCLUSIVE) == DI_OK);
  CHECK(probe->lpVtbl->SetCooperativeLevel(
            probe, child_window, DISCL_FOREGROUND | DISCL_NONEXCLUSIVE) ==
        DIERR_INVALIDPARAM);
  CHECK(probe->lpVtbl->Release(probe) == 0);
  CHECK(DestroyWindow(child_window) && DestroyWindow(popup));
  IDirectInputDevice *mouse = device(input, &GUID_SysMouse, &c_dfDIMouse2, h,
                                     DISCL_EXCLUSIVE | DISCL_FOREGROUND);
  const IDirectInputDeviceVtbl *vt = mouse->lpVtbl;
  DIPROPDWORD prop = {{20, 16, 0, 0}, 2};
  CHECK(vt->SetProperty(mouse, DIPROP_BUFFERSIZE, &prop.diph) == DI_OK);
  CHECK(vt->SetEventNotification(mouse, (HANDLE)77) == DI_OK);
  RECT ordinary = {15, 40, 65, 80};
  CHECK(SetCapture(h) == 0);
  CHECK(ClipCursor(&ordinary));
  CHECK(vt->Acquire(mouse) == DI_OK);
  RECT actual;
  CHECK(GetClipCursor(&actual) && memcmp(&actual, &ordinary, sizeof(actual)));
  CHECK(CiukiUserInputPointer(h, 3));
  for (UINT i = 0; i < sizeof(raw_session) / sizeof(*raw_session); i++) {
    const int *r = raw_session[i];
    di_event(h, r[0], r[1], r[3], r[4], r[5], r[6]);
    if (!i)
      CHECK(SetCursorPos(55, 60));
  }
  CHECK(notifications == 4);
  DIMOUSESTATE2 state;
  CHECK(vt->GetDeviceState(mouse, 20, &state) == DI_OK && state.lX == 13 &&
        state.lY == -6);
  CHECK(vt->GetDeviceState(mouse, 20, &state) == DI_OK && !state.lX &&
        !state.lY);
  DIDEVICEOBJECTDATA data[8];
  DWORD count = DI_INFINITE;
  CHECK(vt->GetDeviceData(mouse, 20, data, &count, DIGDD_PEEK) ==
            DI_BUFFEROVERFLOW &&
        count == 2);
  CHECK(data[0].dwOfs == 0 && data[0].dwData == 17 &&
        data[0].dwTimeStamp == 1001 && data[0].uAppData == 0);
  CHECK(data[1].dwOfs == 4 && (LONG)data[1].dwData == -9 &&
        data[0].dwSequence == data[1].dwSequence);
  DWORD first = data[0].dwSequence;
  count = 1;
  CHECK(vt->GetDeviceData(mouse, 16, data, &count, 0) == DI_BUFFEROVERFLOW &&
        count == 1);
  count = DI_INFINITE;
  CHECK(vt->GetDeviceData(mouse, 20, 0, &count, DIGDD_PEEK) == DI_OK &&
        count == 1);
  count = DI_INFINITE;
  CHECK(vt->GetDeviceData(mouse, 20, 0, &count, 0) == DI_OK && count == 1);
  di_event(h, DESK_MOTION, CIUKI_INPUT_WHEEL, 0, 2, 0, 1010);
  CHECK(vt->GetDeviceState(mouse, 20, &state) == DI_OK && state.lZ == 240);
  count = 8;
  CHECK(vt->GetDeviceData(mouse, 20, data, &count, 0) == DI_OK && count == 1 &&
        data[0].dwSequence > first);
  /* fx-q3mesa: Quake III's IN_DIMouse reads one record per call. A request
   * the buffer satisfies returns without a USER pump; the first request it
   * cannot satisfy pumps, so later arrivals follow older records. */
  count = DI_INFINITE;
  CHECK(vt->GetDeviceData(mouse, 20, 0, &count, 0) == DI_OK);
  di_event_queued(h, DESK_V3_RELATIVE_EVENT, CIUKI_INPUT_MOTION, 0, 1, 0, 1020);
  di_event_queued(h, DESK_V3_RELATIVE_EVENT, CIUKI_INPUT_MOTION, 0, 2, 0, 1021);
  unsigned queued = notifications;
  count = 1;
  CHECK(vt->GetDeviceData(mouse, 20, data, &count, 0) == DI_OK && count == 1 &&
        data[0].dwOfs == 0 && data[0].dwData == 1 && notifications == queued + 2);
  di_event_queued(h, DESK_V3_RELATIVE_EVENT, CIUKI_INPUT_MOTION, 0, 3, 0, 1022);
  count = 1;
  CHECK(vt->GetDeviceData(mouse, 20, data, &count, 0) == DI_OK && count == 1 &&
        data[0].dwData == 2 && notifications == queued + 2);
  count = 1;
  CHECK(vt->GetDeviceData(mouse, 20, data, &count, 0) == DI_OK && count == 1 &&
        data[0].dwData == 3 && notifications == queued + 3);
  count = 1;
  CHECK(vt->GetDeviceData(mouse, 20, data, &count, 0) == DI_OK && count == 0);
  puts("PASS fx-q3mesa DirectInput buffered reads pump only when the buffer is short");
  /* fx-cxkeys supersedes the transition-eviction policy: a full buffer
   * preserves the unread samples (including after peek) and drops incoming
   * button events. GetDeviceState still reports current buttons and motion. */
  count = DI_INFINITE;
  CHECK(vt->GetDeviceData(mouse, 20, 0, &count, 0) == DI_OK);
  di_event(h, DESK_V3_RELATIVE_EVENT, CIUKI_INPUT_MOTION, 0, 1, 0, 1030);
  di_event(h, DESK_V3_RELATIVE_EVENT, CIUKI_INPUT_MOTION, 0, 2, 0, 1031);
  di_event(h, DESK_BUTTON, CIUKI_INPUT_BUTTON, 1, 1, 0, 1032);   /* the buffer is full: X, X */
  count = 8;
  CHECK(vt->GetDeviceData(mouse, 20, data, &count, DIGDD_PEEK) ==
            DI_BUFFEROVERFLOW &&
        count == 2);
  CHECK(data[0].dwOfs == 0 && data[0].dwData == 1 && data[1].dwOfs == 0 &&
        data[1].dwData == 2);
  di_event(h, DESK_BUTTON, CIUKI_INPUT_BUTTON, 1, 0, 0, 1033);   /* full again */
  count = 8;
  CHECK(vt->GetDeviceData(mouse, 20, data, &count, 0) == DI_BUFFEROVERFLOW &&
        count == 2);
  CHECK(data[0].dwOfs == 0 && data[0].dwData == 1 && data[1].dwOfs == 0 &&
        data[1].dwData == 2 && data[0].dwTimeStamp == 1030 && data[1].dwTimeStamp == 1031);
  CHECK(vt->GetDeviceState(mouse, 20, &state) == DI_OK && !state.rgbButtons[0]);
  /* Full of transitions: the newest transition is the one given up (the
   * program's immediate state, GetDeviceState, stays exact). */
  di_event(h, DESK_BUTTON, CIUKI_INPUT_BUTTON, 1, 1, 0, 1034);
  di_event(h, DESK_BUTTON, CIUKI_INPUT_BUTTON, 1, 0, 0, 1035);
  di_event(h, DESK_BUTTON, CIUKI_INPUT_BUTTON, 1, 1, 0, 1036);
  count = 8;
  CHECK(vt->GetDeviceData(mouse, 20, data, &count, 0) == DI_BUFFEROVERFLOW &&
        count == 2 && data[0].dwData == 128 && data[1].dwData == 0);
  CHECK(vt->GetDeviceState(mouse, 20, &state) == DI_OK && state.rgbButtons[0] == 128);
  di_event(h, DESK_BUTTON, CIUKI_INPUT_BUTTON, 1, 0, 0, 1037);
  count = 8;
  (void)vt->GetDeviceData(mouse, 20, data, &count, 0);
  puts("PASS fx-cxkeys DirectInput overflow preserves samples and immediate button state");
  CHECK(vt->Unacquire(mouse) == DI_OK && GetClipCursor(&actual) &&
        !memcmp(&actual, &ordinary, sizeof(actual)));
  CHECK(GetCapture() == h);
  DIOBJECTDATAFORMAT custom[] = {
      {&GUID_YAxis, 0, DIDFT_RELAXIS | DIDFT_MAKEINSTANCE(1), 0},
      {&GUID_Button, 7, DIDFT_BUTTON | DIDFT_MAKEINSTANCE(1), 0},
      {&GUID_XAxis, 8, DIDFT_RELAXIS, 0}};
  DIDATAFORMAT fmt = {sizeof(fmt), sizeof(*custom), DIDF_RELAXIS, 12,
                      3,           custom};
  CHECK(vt->SetDataFormat(mouse, &fmt) == DI_OK);
  DIDEVICEOBJECTINSTANCEA info = {.dwSize = sizeof(info)};
  CHECK(vt->GetObjectInfo(mouse, &info, 0, DIPH_BYOFFSET) == DI_OK &&
        info.guidType.Data1 == GUID_YAxis.Data1);
  CHECK(vt->GetObjectInfo(mouse, &info, 99, DIPH_BYOFFSET) == DIERR_NOTFOUND);
  custom[2].dwOfs = 0;
  CHECK(vt->SetDataFormat(mouse, &fmt) == DIERR_INVALIDPARAM);
  custom[2].dwOfs = 8;
  fmt.dwObjSize--;
  CHECK(vt->SetDataFormat(mouse, &fmt) == DIERR_INVALIDPARAM);
  fmt.dwObjSize++;
  CHECK(vt->Acquire(mouse) == DI_OK);
  di_event(h, DESK_V3_RELATIVE_EVENT, CIUKI_INPUT_MOTION, 0, 6, -2, 1020);
  di_event(h, DESK_BUTTON, CIUKI_INPUT_BUTTON, 2, 1, 0, 1021);
  uint8_t packed[12];
  CHECK(vt->GetDeviceState(mouse, 12, packed) == DI_OK &&
        (LONG)w32_u32(packed) == -2 && packed[7] == 128 &&
        w32_u32(packed + 8) == 6);
  CHECK(vt->Unacquire(mouse) == DI_OK);
  prop = (DIPROPDWORD){{20, 16, 0, 0}, DIPROPAXISMODE_ABS};
  CHECK(vt->SetProperty(mouse, DIPROP_AXISMODE, &prop.diph) == DI_OK);
  DIPROPRANGE range = {{24, 16, 0, DIPH_BYOFFSET}, -100, 100};
  CHECK(vt->SetProperty(mouse, DIPROP_RANGE, &range.diph) == DI_OK);
  prop = (DIPROPDWORD){{20, 16, 0, DIPH_BYOFFSET}, 0};
  CHECK(vt->GetProperty(mouse, DIPROP_GRANULARITY, &prop.diph) == DI_OK &&
        prop.dwData == 1);
  prop.dwData = 300;
  CHECK(vt->SetProperty(mouse, DIPROP_DEADZONE, &prop.diph) == DI_OK);
  prop.dwData = 0;
  CHECK(vt->GetProperty(mouse, DIPROP_DEADZONE, &prop.diph) == DI_OK &&
        prop.dwData == 300);
  CHECK(vt->Acquire(mouse) == DI_OK && SetCursorPos(55, 60));
  /* f5-13 amendment 1: absolute mouse axes are accumulated raw counts from an
   * arbitrary origin (Microsoft, Interpreting Mouse Axis Data), so neither the
   * cursor position nor the -100..100 DIPROP_RANGE applies, and a read does
   * not reset them. */
  CHECK(vt->GetDeviceState(mouse, 12, packed) == DI_OK && !w32_u32(packed) &&
        !w32_u32(packed + 8));
  di_event(h, DESK_V3_RELATIVE_EVENT, CIUKI_INPUT_MOTION, 0, 6, -2, 1022);
  di_event(h, DESK_V3_RELATIVE_EVENT, CIUKI_INPUT_MOTION, 0, 150, 5, 1023);
  CHECK(SetCursorPos(10, 10));
  for (UINT i = 0; i < 2; i++)
    CHECK(vt->GetDeviceState(mouse, 12, packed) == DI_OK &&
          (LONG)w32_u32(packed) == 3 && (LONG)w32_u32(packed + 8) == 156);
  IDirectInputDevice *conflict = device(input, &GUID_SysMouse, &c_dfDIMouse, h,
                                        DISCL_EXCLUSIVE | DISCL_FOREGROUND);
  CHECK(conflict->lpVtbl->Acquire(conflict) == DIERR_OTHERAPPHASPRIO);
  conflict->lpVtbl->Release(conflict);
  IDirectInputDevice *keyboard =
      device(input, &GUID_SysKeyboard, &c_dfDIKeyboard, h,
             DISCL_BACKGROUND | DISCL_NONEXCLUSIVE);
  CHECK(keyboard->lpVtbl->SetCooperativeLevel(
            keyboard, h, DISCL_BACKGROUND | DISCL_EXCLUSIVE) ==
        DIERR_UNSUPPORTED);
  CHECK(keyboard->lpVtbl->Acquire(keyboard) == DI_OK);
  /* A key edge discarded by Unacquire must not be acknowledged by the
   * all-zero state after a release while unacquired and a fresh Acquire. */
  observer_bridge_begin(2,65537,0x1e); observe_lifecycle=true;
  di_event(h, DESK_KEY, CIUKI_INPUT_KEY, 0x1e, 1, 0, 1024);
  CHECK(observer_bridge_pending() && !observer_bridge_delivered());
  CHECK(keyboard->lpVtbl->Unacquire(keyboard)==DI_OK);
  CHECK(!observer_bridge_pending());
  di_event(h, DESK_KEY, CIUKI_INPUT_KEY, 0x1e, 0, 0, 1025);
  CHECK(keyboard->lpVtbl->Acquire(keyboard)==DI_OK);
  uint8_t stale_keys[256];
  CHECK(keyboard->lpVtbl->GetDeviceState(keyboard,256,stale_keys)==DI_OK && !stale_keys[0x1e]);
  CHECK(!observer_bridge_delivered());
  di_event(h, DESK_KEY, CIUKI_INPUT_KEY, 0x1e, 1, 0, 1026);
  CHECK(keyboard->lpVtbl->GetDeviceState(keyboard,256,stale_keys)==DI_OK && stale_keys[0x1e]==128);
  CHECK(observer_bridge_delivered()); observe_lifecycle=false;
  di_event(h, DESK_KEY, CIUKI_INPUT_KEY, 0x1e, 0, 0, 1027);
  puts("PASS fx-playobs DirectInput-to-observer unacquire/release/reacquire invalidates stale edge");
  di_event(h, DESK_KEY, CIUKI_INPUT_KEY, 0x200, 1, 0, 1028);
  uint8_t pause_keys[256];
  CHECK(keyboard->lpVtbl->GetDeviceState(keyboard, 256, pause_keys) == DI_OK &&
        pause_keys[0xc5] == 128);
  di_event(h, DESK_KEY, CIUKI_INPUT_KEY, 0x200, 0, 0, 1029);
  CHECK(keyboard->lpVtbl->GetDeviceState(keyboard, 256, pause_keys) == DI_OK &&
        !pause_keys[0xc5]);
  di_event(h, DESK_KEY, CIUKI_INPUT_KEY, 0x1e, 1, 0, 1030);
  uint8_t keys[256];
  CHECK(keyboard->lpVtbl->GetDeviceState(keyboard, 256, keys) == DI_OK &&
        keys[0x1e] == 128);
  UINT off[] = {0, 0};
  event(u32_window(h), DESK_V3_ACTIVATE, off, 2);
  u32_pump();
  CHECK(vt->GetDeviceState(mouse, 12, packed) == DIERR_INPUTLOST);
  CHECK(vt->Acquire(mouse) == DIERR_OTHERAPPHASPRIO);
  CHECK(keyboard->lpVtbl->GetDeviceState(keyboard, 256, keys) == DI_OK &&
        !keys[0x1e]);
  CHECK(!GetAsyncKeyState('A') && !GetKeyState('A'));
  CHECK(keyboard->lpVtbl->Unacquire(keyboard) == DI_OK &&
        keyboard->lpVtbl->Acquire(keyboard) == DI_OK);
  UINT on[] = {1, 1};
  event(u32_window(h), DESK_V3_ACTIVATE, on, 2);
  u32_pump();
  CHECK(vt->Acquire(mouse) == DI_OK);
  di_event(h, DESK_KEY, CIUKI_INPUT_RESYNC, 0, 0, 0, 1040);
  CHECK(vt->GetDeviceState(mouse, 12, packed) == DIERR_INPUTLOST);
  CHECK(keyboard->lpVtbl->GetDeviceState(keyboard, 256, keys) == DI_OK &&
        !keys[0x1e]);
  CHECK(vt->Unacquire(mouse) == DI_NOEFFECT &&
        vt->GetDeviceState(mouse, 12, packed) == DIERR_NOTACQUIRED);
  CHECK(vt->Release(mouse) == 0);
  CHECK(keyboard->lpVtbl->Release(keyboard) == 0);
  observer_devices(input,h);
  CHECK(input->lpVtbl->Release(input) == 0);
  ClipCursor(0);
  ReleaseCapture();
  puts("PASS buffered timestamps sequence peek overflow notification and raw "
       "counts independent of warp");
  puts("PASS foreground exclusive loss/reacquire/resync and background "
       "nonexclusive cleared state");
}
/* fx-gamekeys: repeat counts, released keys after a cut stream, and a full
 * DirectInput keyboard buffer that must keep every release. */
static DWORD gamekeys_records(IDirectInputDevice *k, DIDEVICEOBJECTDATA *r, HRESULT *hr) {
  DWORD count = 16;
  *hr = k->lpVtbl->GetDeviceData(k, sizeof(*r), r, &count, 0);
  return count;
}
static MSG gk_next(HWND h, int line) {
  MSG m;
  if (!PeekMessageA(&m, h, WM_KEYDOWN, WM_SYSKEYUP, PM_REMOVE)) {
    fprintf(stderr, "fx-gamekeys: no key message at line %d\n", line);
    CHECK(0);
  }
  return m;
}
static void gamekeys_session(HWND h) {
  MSG msg;
  u32_clear_input();
  while (PeekMessageA(&msg, 0, WM_KEYDOWN, 0x103, PM_REMOVE)) {}
  /* WM_KEYDOWN: first press bit 30 clear, autorepeat bit 30 set, a folded
   * autorepeat's count in bits 0-15; its WM_CHAR carries the same lParam;
   * WM_KEYUP bits 30 and 31. */
  di_event(h, DESK_KEY, CIUKI_INPUT_KEY, 0x1e, 1, 0, 300);
  CHECK((DWORD)gk_next(h, __LINE__).lParam == 0x001e0001);
  di_event(h, DESK_KEY, CIUKI_INPUT_KEY, 0x1e, 2, 0, 301);
  CHECK((DWORD)gk_next(h, __LINE__).lParam == 0x401e0001);
  di_event(h, DESK_KEY, CIUKI_INPUT_KEY, 0x1e, 2, 9, 302);
  di_event(h, DESK_KEY, CIUKI_INPUT_TEXT, 'a', 0, 0, 302);
  msg = gk_next(h, __LINE__);
  CHECK(msg.message == WM_KEYDOWN && (DWORD)msg.lParam == 0x401e000a && TranslateMessage(&msg));
  CHECK(PeekMessageA(&msg, h, WM_CHAR, WM_CHAR, PM_REMOVE) && (DWORD)msg.lParam == 0x401e000a);
  di_event(h, DESK_KEY, CIUKI_INPUT_KEY, 0x1e, 2, 0xfffe, 303);    /* the largest count */
  CHECK((DWORD)gk_next(h, __LINE__).lParam == 0x401effff);
  di_event(h, DESK_KEY, CIUKI_INPUT_KEY, 0x1e, 0, 0, 304);
  msg = gk_next(h, __LINE__);
  CHECK(msg.message == WM_KEYUP && (DWORD)msg.lParam == 0xc01e0001);
  CHECK(!(GetAsyncKeyState('A') & 0x8000));
  puts("PASS fx-gamekeys WM_KEYDOWN/WM_CHAR repeat count and bit 30/31 for press, autorepeat, folded autorepeats, release");

  /* USER's deferred queue (a window being created; Quake III's second
   * thread draining the channel for the main thread): 300 autorepeats with
   * their TEXT fold into one counted autorepeat, and the release arrives. */
  struct u32_window *w = u32_window(h);
  w->creating = 1;
  di_event(h, DESK_KEY, CIUKI_INPUT_KEY, 0x1e, 1, 0, 305);
  di_event(h, DESK_KEY, CIUKI_INPUT_TEXT, 'a', 0, 0, 305);
  for (UINT i = 0; i < 300; i++) {
    di_event(h, DESK_KEY, CIUKI_INPUT_KEY, 0x1e, 2, 0, 306);
    di_event(h, DESK_KEY, CIUKI_INPUT_TEXT, 'a', 0, 0, 306);
  }
  di_event(h, DESK_KEY, CIUKI_INPUT_KEY, 0x1e, 0, 0, 307);
  CHECK(!PeekMessageA(&msg, h, WM_KEYDOWN, WM_SYSKEYUP, PM_REMOVE));
  struct u32_thread *owner = u32_thread_for(w->tid);
  CHECK(owner && owner->event_count == 5);
  w->creating = 0;
  u32_pump();
  CHECK((DWORD)gk_next(h, __LINE__).lParam == 0x001e0001);
  msg = gk_next(h, __LINE__);
  CHECK(msg.message == WM_KEYDOWN && (DWORD)msg.lParam == 0x401e012c);
  msg = gk_next(h, __LINE__);
  CHECK(msg.message == WM_KEYUP);
  while (PeekMessageA(&msg, 0, WM_KEYDOWN, 0x103, PM_REMOVE)) {}
  /* A full deferred queue of characters still takes a key's release. */
  w->creating = 1;
  di_event(h, DESK_KEY, CIUKI_INPUT_KEY, 0x11, 1, 0, 308);
  for (UINT i = 0; i < 300; i++) di_event(h, DESK_KEY, CIUKI_INPUT_TEXT, 'w', 0, 0, 308);
  CHECK(owner->event_count == 256);
  di_event(h, DESK_KEY, CIUKI_INPUT_KEY, 0x11, 0, 0, 309);
  CHECK(owner->event_count == 257);
  w->creating = 0;
  u32_pump();
  BOOL up = 0;
  while (PeekMessageA(&msg, h, WM_KEYDOWN, WM_SYSKEYUP, PM_REMOVE)) up = msg.message == WM_KEYUP && msg.wParam == 'W';
  CHECK(up && !(GetAsyncKeyState('W') & 0x8000));
  while (PeekMessageA(&msg, 0, WM_KEYDOWN, 0x103, PM_REMOVE)) {}
  SetLastError(0);
  puts("PASS fx-gamekeys USER deferred queue: autorepeats fold into one counted WM_KEYDOWN, a release passes a full queue");

  IDirectInput *input = 0;
  CHECK(DirectInput8Create(0, 0x800, &IID_IDirectInput8A, (void **)&input, 0) == DI_OK);
  IDirectInputDevice *k = device(input, &GUID_SysKeyboard, &c_dfDIKeyboard, h,
                                 DISCL_BACKGROUND | DISCL_NONEXCLUSIVE);
  DIPROPDWORD buffer = {{20, 16, 0, 0}, 8};
  CHECK(k->lpVtbl->SetProperty(k, DIPROP_BUFFERSIZE, &buffer.diph) == DI_OK);
  CHECK(k->lpVtbl->Acquire(k) == DI_OK);
  DIDEVICEOBJECTDATA r[16];
  HRESULT hr;
  uint8_t keys[256];
  /* RESYNC with W and Ctrl held: USER posts their WM_KEYUP, DirectInput
   * records their releases; nothing stays held anywhere. */
  di_event(h, DESK_KEY, CIUKI_INPUT_KEY, 0x11, 1, 0, 310);
  di_event(h, DESK_KEY, CIUKI_INPUT_KEY, 0x1d, 1, 0, 311);
  (void)gk_next(h, __LINE__); (void)gk_next(h, __LINE__);
  CHECK(gamekeys_records(k, r, &hr) == 2 && hr == DI_OK);
  di_event(h, DESK_KEY, CIUKI_INPUT_RESYNC, 0, 0, 0, 312);
  unsigned ups = 0;
  while (PeekMessageA(&msg, h, WM_KEYDOWN, WM_SYSKEYUP, PM_REMOVE)) {
    CHECK(msg.message == WM_KEYUP && (msg.lParam & 0xc0000000u) == 0xc0000000u);
    ups++;
  }
  CHECK(ups == 2 && !(GetAsyncKeyState('W') & 0x8000) && !(GetKeyState(VK_CONTROL) & 0x8000));
  CHECK(k->lpVtbl->GetDeviceState(k, 256, keys) == DI_OK && !keys[0x11] && !keys[0x1d]);
  DWORD n = gamekeys_records(k, r, &hr);
  CHECK(n == 2 && !r[0].dwData && !r[1].dwData && r[0].dwOfs != r[1].dwOfs);
  puts("PASS fx-gamekeys RESYNC releases held keys: WM_KEYUP and DirectInput release records");

  /* A: a release overflows unread presses; preserve every unread press. */
  for (UINT c = 0x10; c < 0x18; c++) di_event(h, DESK_KEY, CIUKI_INPUT_KEY, c, 1, 0, 320);
  di_event(h, DESK_KEY, CIUKI_INPUT_KEY, 0x10, 0, 0, 321);
  n = gamekeys_records(k, r, &hr);
  CHECK(hr == DI_BUFFEROVERFLOW && n == 8);
  for (DWORD i = 0; i < n; i++) CHECK(r[i].dwOfs == 0x10 + i && r[i].dwData == 128);
  CHECK(k->lpVtbl->GetDeviceState(k, 256, keys) == DI_OK && !keys[0x10] && keys[0x11] == 128);
  for (UINT c = 0x11; c < 0x18; c++) di_event(h, DESK_KEY, CIUKI_INPUT_KEY, c, 0, 0, 322);
  CHECK(gamekeys_records(k, r, &hr) == 7 && hr == DI_OK);
  /* B: a release cannot delete complete unread taps. */
  di_event(h, DESK_KEY, CIUKI_INPUT_KEY, 0x1e, 1, 0, 330);
  CHECK(gamekeys_records(k, r, &hr) == 1);
  for (UINT c = 0x20; c < 0x24; c++) {
    di_event(h, DESK_KEY, CIUKI_INPUT_KEY, c, 1, 0, 331);
    di_event(h, DESK_KEY, CIUKI_INPUT_KEY, c, 0, 0, 331);
  }
  di_event(h, DESK_KEY, CIUKI_INPUT_KEY, 0x1e, 0, 0, 332);
  n = gamekeys_records(k, r, &hr);
  CHECK(hr == DI_BUFFEROVERFLOW && n == 8);
  for (DWORD i = 0; i < n; i++) CHECK(r[i].dwOfs == 0x20 + i/2 && r[i].dwData == (i%2 ? 0u : 128u));
  /* C: a release cannot replace the newest unread press either. */
  di_event(h, DESK_KEY, CIUKI_INPUT_KEY, 0x1e, 1, 0, 340);
  CHECK(gamekeys_records(k, r, &hr) == 1);
  for (UINT c = 0x10; c < 0x18; c++) di_event(h, DESK_KEY, CIUKI_INPUT_KEY, c, 1, 0, 341);
  di_event(h, DESK_KEY, CIUKI_INPUT_KEY, 0x1e, 0, 0, 342);
  n = gamekeys_records(k, r, &hr);
  CHECK(hr == DI_BUFFEROVERFLOW && n == 8);
  for (DWORD i = 0; i < n; i++) CHECK(r[i].dwOfs == 0x10 + i && r[i].dwData == 128);
  for (UINT c = 0x10; c < 0x18; c++) di_event(h, DESK_KEY, CIUKI_INPUT_KEY, c, 0, 0, 343);
  n = gamekeys_records(k, r, &hr);
  CHECK(n == 8 && hr == DI_OK);
  CHECK(k->lpVtbl->GetDeviceState(k, 256, keys) == DI_OK);
  for (UINT c = 0; c < 256; c++) CHECK(!keys[c]);
  while (PeekMessageA(&msg, 0, WM_KEYDOWN, 0x103, PM_REMOVE)) {}
  CHECK(k->lpVtbl->Release(k) == 0);
  CHECK(input->lpVtbl->Release(input) == 0);
  u32_clear_input();
  puts("PASS fx-cxkeys DirectInput full keyboard buffer preserves unread presses and taps");
}
/* fx-q3keys: Quake III 1.11 (the demo's quake3.exe, "Q3 1.11"): the keyboard
 * through WM_KEYDOWN/WM_SYSKEYDOWN and WM_KEYUP/WM_SYSKEYUP, each key named
 * by MapKey(lParam) from the scan code and the extended bit (win_wndproc.c),
 * its message loop PeekMessage(PM_NOREMOVE), GetMessage, TranslateMessage,
 * DispatchMessage (win_main.c Sys_GetEvent); the mouse through DirectInput,
 * exclusive foreground, a 16-record buffer read one record per call, then
 * GetDeviceState for the motion (win_input.c IN_DIMouse). The trial (upd12o
 * boot 63) delivered 7485 routed mouse events, 46 key presses, 46 releases
 * and 25 autorepeats, and overflowed this buffer once. */
static uint8_t q3_down[512];
static unsigned q3_presses, q3_releases, q3_repeats;
/* fx-q3cin: Quake III queues K_MOUSE1 from two places, the DirectInput
 * buffer (win_input.c IN_DIMouse, DIMOFS_BUTTON0) and the window messages
 * (win_wndproc.c WM_LBUTTONDOWN..WM_MOUSEMOVE -> IN_MouseEvent, the MK_*
 * flags of wParam against s_wmv.oldButtonState). Windows sends no mouse
 * message while the DirectInput mouse is acquired in exclusive mode, so a
 * click is one K_MOUSE1. q3_k_mouse1 counts the K_MOUSE1 downs of both
 * paths, q3_wm_mouse the mouse messages the window procedure received. */
static unsigned q3_k_mouse1, q3_wm_mouse, q3_wm_buttons;
static int q3_mapkey(LPARAM lp) {
  return (int)((((DWORD)lp >> 16) & 255) | ((DWORD)lp & (1u << 24) ? 256u : 0u));
}
static LRESULT W32API q3_procedure(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  switch (m) {
  case WM_SYSKEYDOWN:
    if (wp == 13)
      return 0; /* Alt+Enter: vid_restart */
    /* fall through */
  case WM_KEYDOWN:
    if ((DWORD)lp & (1u << 30))
      q3_repeats++;
    else
      q3_presses++;
    q3_down[q3_mapkey(lp)] = 1;
    break;
  case WM_SYSKEYUP:
  case WM_KEYUP:
    if (q3_down[q3_mapkey(lp)])
      q3_releases++;
    q3_down[q3_mapkey(lp)] = 0;
    break;
  case WM_LBUTTONDOWN:
  case WM_LBUTTONUP:
  case WM_RBUTTONDOWN:
  case WM_RBUTTONUP:
  case WM_MBUTTONDOWN:
  case WM_MBUTTONUP:
  case WM_MOUSEMOVE: {   /* win_wndproc.c MainWndProc, win_input.c IN_MouseEvent */
    unsigned state = (wp & 1 ? 1u : 0u) | (wp & 2 ? 2u : 0u) | (wp & 16 ? 4u : 0u);
    q3_wm_mouse++;
    if ((state & 1) && !(q3_wm_buttons & 1))
      q3_k_mouse1++;
    q3_wm_buttons = state;
    break;
  }
  default:
    if (m >= 0x200 && m <= 0x20e)
      q3_wm_mouse++;
    break;
  }
  return DefWindowProcA(h, m, wp, lp);
}
static unsigned q3_mouse_down, q3_mouse_presses, q3_mouse_releases, q3_mouse_overflows;
static int64_t q3_motion_x, q3_motion_y;
static void q3_frame(IDirectInputDevice *mouse) {
  MSG msg;
  BOOL overflow = 0;
  unsigned spins = 0;
  while (PeekMessageA(&msg, 0, 0, 0, PM_NOREMOVE)) {
    CHECK(++spins < 100000);   /* a message that never leaves the queue */
    if (!GetMessageA(&msg, 0, 0, 0))
      break;
    TranslateMessage(&msg);
    DispatchMessageA(&msg);
  }
  for (;;) {
    DIDEVICEOBJECTDATA od;
    DWORD n = 1;
    HRESULT hr = mouse->lpVtbl->GetDeviceData(mouse, 16, &od, &n, 0);   /* DirectX 3-7 record */
    if (hr == DIERR_INPUTLOST || hr == DIERR_NOTACQUIRED) {
      mouse->lpVtbl->Acquire(mouse);
      return;
    }
    if (hr == DI_BUFFEROVERFLOW) {overflow = 1; q3_mouse_overflows++;}
    if (hr < 0 || !n)
      break;
    if (od.dwOfs >= 12 && od.dwOfs < 15) {   /* DIMOFS_BUTTON0..2 */
      unsigned bit = 1u << (od.dwOfs - 12);
      if (od.dwData & 0x80) {
        if (od.dwOfs == 12) q3_k_mouse1++;   /* Sys_QueEvent(SE_KEY, K_MOUSE1, qtrue) */
        if (!(q3_mouse_down & bit)) q3_mouse_presses++;
        q3_mouse_down |= bit;
      } else {
        if (q3_mouse_down & bit) q3_mouse_releases++;
        q3_mouse_down &= ~bit;
      }
    }
  }
  DIMOUSESTATE state;
  /* fx-cxkeys: overflow is truncated success, not lost acquisition. This
   * host consumer reconciles buttons from current state after draining;
   * an unmodified application may instead tolerate the missing events. */
  /* Quake III passes sizeof(DIDEVICEOBJECTDATA) of its DirectX 3 headers,
   * 16 bytes, which is also sizeof(DIMOUSESTATE). */
  CHECK(mouse->lpVtbl->GetDeviceState(mouse, 16, &state) == DI_OK);
  if (overflow) {
    q3_mouse_down = 0;
    for (UINT i=0;i<3;i++) if (state.rgbButtons[i] & 128) q3_mouse_down |= 1u << i;
  }
  q3_motion_x += state.lX;
  q3_motion_y += state.lY;
}
static void q3keys_session(HWND h) {
  WNDCLASSA cls = {.lpfnWndProc = q3_procedure, .lpszClassName = "Quake 3: Arena"};
  CHECK(RegisterClassA(&cls));
  HWND q3 = CreateWindowExA(0, "Quake 3: Arena", "Quake 3: Arena", WS_POPUP | WS_VISIBLE | WS_SYSMENU,
                            0, 0, 64, 48, 0, 0, 0, 0);
  CHECK(q3);
  UINT on[] = {1, 1};
  event(u32_window(q3), DESK_V3_ACTIVATE, on, 2);
  u32_pump();
  u32_clear_input();
  MSG msg;
  while (PeekMessageA(&msg, 0, WM_KEYDOWN, 0x109, PM_REMOVE) || PeekMessageA(&msg, 0, 0x200, 0x20e, PM_REMOVE)) {}
  IDirectInput *input = 0;
  CHECK(DirectInput8Create(0, 0x800, &IID_IDirectInput8A, (void **)&input, 0) == DI_OK);
  IDirectInputDevice *mouse = device(input, &GUID_SysMouse, &c_dfDIMouse, q3, DISCL_EXCLUSIVE | DISCL_FOREGROUND);
  DIPROPDWORD buffer = {{20, 16, 0, 0}, 16};   /* DINPUT_BUFFERSIZE */
  CHECK(mouse->lpVtbl->SetProperty(mouse, DIPROP_BUFFERSIZE, &buffer.diph) == DI_OK);
  CHECK(mouse->lpVtbl->Acquire(mouse) == DI_OK);
  /* default.cfg bindings: W/A/S/D and the arrows (extended) move, Space
   * +moveup, C +movedown, Ctrl +attack, Shift +speed, Alt +strafe, Tab +scores. */
  static const UINT keys[] = {0x11, 0x1f, 0x1e, 0x20, 0x39, 0x2e, 0x1d, 0x2a, 0x0f,
                              0x148, 0x150, 0x14b, 0x14d, 0x38};
  const UINT nkeys = sizeof(keys) / sizeof(keys[0]);
  q3_presses = q3_releases = q3_repeats = 0;
  q3_mouse_down = q3_mouse_presses = q3_mouse_releases = q3_mouse_overflows = 0;
  q3_motion_x = q3_motion_y = 0;
  w32_fill(q3_down, 0, sizeof(q3_down));
  int64_t sent_x = 0, sent_y = 0;
  unsigned events = 0, presses = 0, repeats = 0, clicks = 0;
  DWORD stamp = 5000;
  UINT held = 0;
  /* fx-q3cin: one click on a menu item (trial upd13f: the Cinematics menu).
   * The pointer moves to the item (the client position record and the raw
   * delta), the button goes down and up. Quake III must queue one K_MOUSE1:
   * two made q3_ui run "disconnect; cinematic <name>.RoQ" twice in one
   * frame, and the second "disconnect" stopped the first cinematic, whose
   * RoQShutdown (cl_cin.c) appended "nextmap" = "ui_cinematics <n>": the
   * full-screen menu came back over the second cinematic, which then played
   * its sound with SCR_DrawCinematic skipped (cl_scrn.c UI_IS_FULLSCREEN). */
  q3_k_mouse1 = q3_wm_mouse = q3_wm_buttons = 0;
  di_event(q3, DESK_MOTION, CIUKI_INPUT_MOTION, 0, 20, 12, stamp++);
  di_event(q3, DESK_BUTTON, CIUKI_INPUT_BUTTON, 1, 1, 0, stamp++);
  q3_frame(mouse);
  di_event(q3, DESK_BUTTON, CIUKI_INPUT_BUTTON, 1, 0, 0, stamp++);
  di_event(q3, DESK_MOTION, CIUKI_INPUT_MOTION, 0, 21, 12, stamp++);
  di_event(q3, DESK_V3_RELATIVE_EVENT, CIUKI_INPUT_MOTION, 0, 1, 0, stamp++);
  q3_frame(mouse);
  if (q3_k_mouse1 != 1 || q3_wm_mouse)
    fprintf(stderr, "fx-q3cin: K_MOUSE1 downs=%u mouse messages=%u for one click under exclusive DirectInput\n",
            q3_k_mouse1, q3_wm_mouse);
  CHECK(q3_k_mouse1 == 1 && !q3_wm_mouse);
  CHECK(q3_mouse_presses == 1 && q3_mouse_releases == 1 && !q3_mouse_down);
  CHECK(!(GetAsyncKeyState(1) & 0x8000));   /* the key state followed the release */
  /* The wheel is the device's z axis only (Quake III also maps WM_MOUSEWHEEL). */
  di_event(q3, DESK_MOTION, CIUKI_INPUT_WHEEL, 0, 1, 0, stamp++);
  q3_frame(mouse);
  CHECK(!q3_wm_mouse);
  /* Unacquired (the console on the desktop, Alt+Tab): the messages are the
   * mouse again, with the true button flags, one K_MOUSE1 for a click. */
  CHECK(mouse->lpVtbl->Unacquire(mouse) == DI_OK);
  q3_k_mouse1 = q3_wm_mouse = q3_wm_buttons = 0;
  di_event(q3, DESK_MOTION, CIUKI_INPUT_MOTION, 0, 20, 12, stamp++);
  di_event(q3, DESK_BUTTON, CIUKI_INPUT_BUTTON, 1, 1, 0, stamp++);
  di_event(q3, DESK_BUTTON, CIUKI_INPUT_BUTTON, 1, 0, 0, stamp++);
  while (PeekMessageA(&msg, 0, 0, 0, PM_REMOVE))
    DispatchMessageA(&msg);
  CHECK(q3_k_mouse1 == 1 && q3_wm_mouse >= 3 && !q3_wm_buttons);
  CHECK(mouse->lpVtbl->Acquire(mouse) == DI_OK);
  q3_frame(mouse);
  q3_mouse_down = q3_mouse_presses = q3_mouse_releases = q3_mouse_overflows = 0;
  q3_motion_x = q3_motion_y = 0;
  q3_k_mouse1 = q3_wm_mouse = q3_wm_buttons = 0;
  puts("PASS fx-q3cin exclusive DirectInput mouse: one click is one K_MOUSE1 (device record only), no mouse "
       "message while acquired, messages again after Unacquire");
  for (unsigned step = 0; events < 7485; step++) {
    /* A level load or a vid_restart: the game reads nothing for 150 events. */
    BOOL stalled = (step % 600) >= 450;
    int dx = (int)(step % 7) - 3, dy = (int)(step % 5) - 2;
    if (!dx && !dy)
      dx = 1;
    di_event(q3, DESK_V3_RELATIVE_EVENT, CIUKI_INPUT_MOTION, 0, dx, dy, stamp++);
    sent_x += dx;
    sent_y += dy;
    events++;
    if (step % 40 == 20 && events < 7485 - 4) {   /* a click (+attack) */
      di_event(q3, DESK_BUTTON, CIUKI_INPUT_BUTTON, 1, 1, 0, stamp++);
      di_event(q3, DESK_BUTTON, CIUKI_INPUT_BUTTON, 1, 0, 0, stamp++);
      events += 2;
      clicks++;
    }
    if (step % 50 == 10 && presses < 46) {   /* a key held for a while... */
      held = keys[(step / 50) % nkeys];
      di_event(q3, DESK_KEY, CIUKI_INPUT_KEY, held, 1, 0, stamp++);
      events++;
      presses++;
    } else if (held && step % 50 == 30) {
      if (repeats < 25) {
        di_event(q3, DESK_KEY, CIUKI_INPUT_KEY, held, 2, 0, stamp++);
        events++;
        repeats++;
      }
      if (step % 100 == 30 && presses < 46) {   /* ...with another tapped meanwhile */
        UINT tapped = keys[(step / 50 + 5) % nkeys];
        if (tapped == held) tapped = keys[(step / 50 + 6) % nkeys];
        di_event(q3, DESK_KEY, CIUKI_INPUT_KEY, tapped, 1, 0, stamp++);
        di_event(q3, DESK_KEY, CIUKI_INPUT_KEY, tapped, 0, 0, stamp++);
        events += 2;
        presses++;
      }
      di_event(q3, DESK_KEY, CIUKI_INPUT_KEY, held, 0, 0, stamp++);
      events++;
      held = 0;
    }
    if (!stalled && step % 3 == 2)   /* about 30 frames a second at a 100 Hz mouse */
      q3_frame(mouse);
  }
  CHECK(!held && presses == 46 && repeats == 25);
  /* A buffer full of clicks: Mouse1 down and read, then the game stalls while
   * the right button is tapped eight times (16 records); the release of
   * Mouse1 is lost from buffered delivery; immediate state is still up. */
  q3_frame(mouse);
  di_event(q3, DESK_BUTTON, CIUKI_INPUT_BUTTON, 1, 1, 0, stamp++);
  q3_frame(mouse);
  CHECK(q3_mouse_down == 1);
  for (UINT i = 0; i < 8; i++) {
    di_event(q3, DESK_BUTTON, CIUKI_INPUT_BUTTON, 2, 1, 0, stamp++);
    di_event(q3, DESK_BUTTON, CIUKI_INPUT_BUTTON, 2, 0, 0, stamp++);
  }
  di_event(q3, DESK_BUTTON, CIUKI_INPUT_BUTTON, 1, 0, 0, stamp++);
  q3_frame(mouse);
  q3_frame(mouse);
  if (q3_mouse_down || q3_presses != 46 || q3_releases != 46 || q3_repeats != 25)
    fprintf(stderr, "fx-q3keys: mouse=%#x presses=%u releases=%u repeats=%u clicks=%u/%u\n", q3_mouse_down,
            q3_presses, q3_releases, q3_repeats, q3_mouse_presses, q3_mouse_releases);
  CHECK(!q3_mouse_down && q3_mouse_overflows);   /* truncated clicks need not balance */
  CHECK(q3_presses == 46 && q3_releases == 46 && q3_repeats == 25);
  for (UINT k = 0; k < 512; k++)
    CHECK(!q3_down[k]);
  CHECK(q3_motion_x == sent_x && q3_motion_y == sent_y);   /* GetDeviceState stays exact */
  CHECK(!q3_wm_mouse);   /* fx-q3cin: 7485 routed events, not one mouse message */
  DIMOUSESTATE state;
  CHECK(mouse->lpVtbl->GetDeviceState(mouse, sizeof(state), &state) == DI_OK &&
        !state.rgbButtons[0] && !state.rgbButtons[1] && !state.rgbButtons[2]);
  for (UINT k = 0; k < nkeys; k++)
    CHECK(!(GetAsyncKeyState((int)u32_scan_vk(0, keys[k])) & 0x8000));
  CHECK(mouse->lpVtbl->Release(mouse) == 0);
  CHECK(input->lpVtbl->Release(input) == 0);
  CHECK(DestroyWindow(q3));
  CHECK(UnregisterClassA("Quake 3: Arena", 0));
  event(u32_window(h), DESK_V3_ACTIVATE, on, 2);
  u32_pump();
  u32_clear_input();
  while (PeekMessageA(&msg, 0, WM_KEYDOWN, 0x109, PM_REMOVE) || PeekMessageA(&msg, 0, 0x200, 0x20e, PM_REMOVE)) {}
  printf("PASS fx-q3keys Quake III session: %u routed events, 46 presses, 46 releases, 25 repeats, %u clicks "
         "through a 16-record DirectInput buffer overflowed by stalls; keys balanced, buttons reconciled from state, motion exact\n",
         events, clicks);
}
#include "wormscrash_test.inc"
/* fx-gtamenu: GTA III's mouse (re3 src/skel/win/win.cpp, read only as a
 * hint of the calls the original makes: _InputInitialiseMouse creates
 * GUID_SysMouse with c_dfDIMouse2 at DISCL_NONEXCLUSIVE | DISCL_FOREGROUND
 * and acquires it; each frame CPad::UpdateMouse reads GetDeviceState(20) and
 * re-acquires on DIERR_INPUTLOST/NOTACQUIRED; the menu pointer takes its
 * position from WM_MOUSEMOVE's lParam in the window procedure). Windows
 * keeps the system mouse messages flowing to a window whose DirectInput
 * mouse is non-exclusive (DirectInput "Cooperative Levels": only exclusive
 * access suppresses them), so both paths must see one move and one click. */
static unsigned gta_moves, gta_downs, gta_ups;
static LPARAM gta_last;
static LRESULT W32API gta_procedure(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  if (m == WM_MOUSEMOVE) { gta_moves++; gta_last = lp; }
  if (m == WM_LBUTTONDOWN) gta_downs++;
  if (m == WM_LBUTTONUP) gta_ups++;
  return DefWindowProcA(h, m, wp, lp);
}
static void gta_pump(void) {
  MSG msg;
  while (PeekMessageA(&msg, 0, 0, 0, PM_REMOVE)) {
    TranslateMessage(&msg);
    DispatchMessageA(&msg);
  }
}
static void gtamenu_session(void) {
  WNDCLASSA cls = {.lpfnWndProc = gta_procedure, .lpszClassName = "Grand theft auto 3"};
  CHECK(RegisterClassA(&cls));
  HWND gta = CreateWindowExA(0, "Grand theft auto 3", "GTA3", WS_POPUP | WS_VISIBLE, 0, 0, 640, 480, 0, 0, 0, 0);
  CHECK(gta);
  UINT on[] = {1, 1};
  event(u32_window(gta), DESK_V3_ACTIVATE, on, 2);
  u32_pump();
  u32_clear_input();
  gta_pump();
  IDirectInput *input = 0;
  CHECK(DirectInput8Create(0, 0x800, &IID_IDirectInput8A, (void **)&input, 0) == DI_OK);
  IDirectInputDevice *mouse = device(input, &GUID_SysMouse, &c_dfDIMouse2, gta, DISCL_NONEXCLUSIVE | DISCL_FOREGROUND);
  CHECK(mouse->lpVtbl->Acquire(mouse) == DI_OK);
  DIMOUSESTATE2 state;
  CHECK(mouse->lpVtbl->GetDeviceState(mouse, sizeof(state), &state) == DI_OK);
  gta_moves = gta_downs = gta_ups = 0;
  DWORD stamp = 9000;
  /* The desktop's client position record and the raw delta of one move,
   * then a click (as fx-q3cin above). */
  di_event(gta, DESK_MOTION, CIUKI_INPUT_MOTION, 0, 320, 200, stamp++);
  di_event(gta, DESK_V3_RELATIVE_EVENT, CIUKI_INPUT_MOTION, 0, 6, -4, stamp++);
  gta_pump();
  CHECK(mouse->lpVtbl->GetDeviceState(mouse, sizeof(state), &state) == DI_OK);
  if (!gta_moves || state.lX != 6 || state.lY != -4)
    fprintf(stderr, "fx-gtamenu: moves=%u last=%ld,%ld state=%ld,%ld\n", gta_moves, (long)(short)((DWORD)gta_last & 0xffff),
            (long)(short)((DWORD)gta_last >> 16), (long)state.lX, (long)state.lY);
  CHECK(gta_moves >= 1 && ((DWORD)gta_last & 0xffff) == 320 && ((DWORD)gta_last >> 16) == 200);
  CHECK(state.lX == 6 && state.lY == -4 && !(state.rgbButtons[0] & 0x80));
  di_event(gta, DESK_BUTTON, CIUKI_INPUT_BUTTON, 1, 1, 0, stamp++);
  gta_pump();
  CHECK(mouse->lpVtbl->GetDeviceState(mouse, sizeof(state), &state) == DI_OK);
  CHECK(gta_downs == 1 && (state.rgbButtons[0] & 0x80) && !state.lX && !state.lY);
  di_event(gta, DESK_BUTTON, CIUKI_INPUT_BUTTON, 1, 0, 0, stamp++);
  gta_pump();
  CHECK(mouse->lpVtbl->GetDeviceState(mouse, sizeof(state), &state) == DI_OK);
  CHECK(gta_ups == 1 && !(state.rgbButtons[0] & 0x80));
  CHECK(mouse->lpVtbl->Unacquire(mouse) == DI_OK);
  mouse->lpVtbl->Release(mouse);
  input->lpVtbl->Release(input);
  CHECK(DestroyWindow(gta));
  CHECK(UnregisterClassA("Grand theft auto 3", 0));
  u32_clear_input();
  puts("PASS fx-gtamenu non-exclusive foreground DirectInput mouse: WM_MOUSEMOVE position, GetDeviceState motion "
       "and the click both ways");
}
static void input_run(void) {
  ui_kernel_init();
  struct wr_io io;
  char dir[] = "build/host/win32/input/state-XXXXXX";
  CHECK(mkdtemp(dir));
  wr_posix_io(&io, dir);
  CHECK(wr_init(&server, &io, 0));
  struct u32_backend backend = {ui_kernel_call, w32r_gate,     w32r_exchange,
                                ui_kernel_tid,  ui_kernel_pid, ui_kernel_ticks,
                                surface,        drop,          ui_kernel_pause,
                                release_descriptor, 0 /* fx-hlplay yield: none in this fixture */,
                                fixture_queue_status /* fx-q3msg: as user32_test.c */};
  u32_set_backend(&backend);
  u32_set_gdi(&test_gdi);
  /* This host intentionally links only synthetic GDI and DirectInput.
   * Exercise the shared schedules' explicit mechanism exclusion too. */
  test_hlmenu6("all");
  WNDCLASSA cls = {.lpfnWndProc = layout_procedure, .lpszClassName = "input fixture"};
  CHECK(RegisterClassA(&cls));
  HWND h = CreateWindowExA(0, "input fixture", "Input", WS_VISIBLE | WS_CAPTION,
                           10, 10, 100, 100, 0, 0, 0, 0);
  CHECK(h);
  UINT on[] = {1, 1};
  event(u32_window(h), DESK_V3_ACTIVATE, on, 2);
  u32_pump();
  layouts();
  extended_layouts();
  extended_messages(h);
  message_edges(h);
  gamekeys_session(h);
  q3keys_session(h);
  gtamenu_session();
  /* The fixture window is the foreground again for the sessions below. */
  event(u32_window(h), DESK_V3_ACTIVATE, on, 2);
  u32_pump();
  versions(h);
  stream(h);
  wormscrash_session(h);
  CHECK(DestroyWindow(h));
  CHECK(UnregisterClassA("input fixture", 0));
  /* fx-cxkeys: input storage now belongs to the USER thread heap. Exercise
   * its production teardown before requiring zero remaining allocations. */
  w32_user_thread_cleanup(ui_kernel_tid());
  wr_destroy(&server);
  for (UINT i = 0; i < 2; i++) {
    char path[256];
    snprintf(path, sizeof(path), "%s/SERVICE.CRS.%u", dir, i);
    unlink(path);
  }
  rmdir(dir);
  CHECK(!allocations);
  ui_kernel_finish();
  CHECK(play_queued && play_state && play_buffered);
  puts("PASS INPUT production USER/v3 DirectInput");
}
int main(void) {
  setbuf(stdout, 0);
  setbuf(stderr, 0);
  void *stack = mmap(0, 4 * 1024 * 1024, PROT_READ | PROT_WRITE,
                     MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT, -1, 0);
  assert(stack != MAP_FAILED);
  ucontext_t current, low;
  getcontext(&low);
  low.uc_stack.ss_sp = stack;
  low.uc_stack.ss_size = 4 * 1024 * 1024;
  low.uc_link = &current;
  makecontext(&low, input_run, 0);
  swapcontext(&current, &low);
  munmap(stack, 4 * 1024 * 1024);
  return 0;
}
