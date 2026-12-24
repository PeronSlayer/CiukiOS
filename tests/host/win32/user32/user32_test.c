/* Linux transport/scheduler adapter. All USER and queue policy is production.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#define _GNU_SOURCE
#include "../../fullscreen_model_client.h"
#include "../../../../sdk/win32/user32/internal.h"
#include <ciuki/lease_input.h>
#include <ciuki/present_abi.h>
int w32_record_validate(const void *record, uint32_t bytes, _Bool win32); /* records.c */
#include "../../../../apps/desktop/keymap.h"
#include "../../../../apps/desktop/thread_input.h"
static struct desk_thread_inputs *wg_input_server;
static unsigned wg_input_requests;
static int wg_input_error;
#include <w32/controls.h>
#include <w32/input_bridge.h>
#include "../../../../sdk/win32/user32/unicode.h"
#include "../../../../apps/desktop/high_contrast.h"
#include "../../../../apps/desktop/help_request.h"
#include "../../../../sdk/win32/help/winhelp_wire.h"
#include "../../../../apps/desktop/sounds.h"
#include "../../../../apps/desktop/appearance_spi.h"   /* fx-xprocwin round 5 */
#include <assert.h>
#include "../../desktop/legacy_dib_fixtures.h"
#include <stdio.h>
#include <time.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <ucontext.h>
#undef _SC_PAGESIZE
#undef _SC_OPEN_MAX
#undef _SC_ARG_MAX
#undef _SC_THREAD_KEYS_MAX
#undef _SC_THREAD_STACK_MIN
#include "../../../../apps/w32srv/registry.h"
#include "session.h"
#include <unistd.h>
extern pid_t waitpid(pid_t, int *, int);
void W32API mouse_event(DWORD,DWORD,DWORD,DWORD,uintptr_t);
UINT W32API SendInput(UINT,const void *,int);
#include <pthread.h>
#include <sched.h>
#include <sys/syscall.h>
#include <linux/futex.h>
#include <ciuki/present_abi.h>
#define CHECK(x)                                                               \
  do {                                                                         \
    if (!(x)) {                                                                \
      fprintf(stderr, "USER CHECK %s:%d: %s (error %u)\n", __FILE__, __LINE__, \
              #x, GetLastError());                                             \
      abort();                                                                 \
    }                                                                          \
  } while (0)
void ui_kernel_init(void), ui_kernel_finish(void), ui_kernel_switch(unsigned),
    ui_kernel_schedule(void (*)(void)), ui_kernel_pause(uint32_t),
    ui_kernel_refuse_send(uint32_t);
unsigned ui_kernel_current(void);
uint32_t ui_kernel_tid(void), ui_kernel_pid(void), ui_kernel_ticks(void);
int32_t ui_kernel_call(void *, uint32_t);
uint32_t ui_kernel_child_handle(uint32_t);
void ui_kernel_close_handle(uint32_t), ui_kernel_child_wait(uint32_t, uint32_t),
    ui_kernel_child_alive(uint32_t);
void ui_kernel_session_notify(uint32_t,uint32_t);
void ui_kernel_fonts_changed(void);
const volatile struct ciuki_w32_queue_status *ui_kernel_queue_status(void);
unsigned ui_kernel_message_calls(unsigned);
void ui_kernel_idle_begin(uint32_t);
unsigned ui_kernel_idle_end(uint64_t *);
DWORD W32API WaitForInputIdle(HANDLE, DWORD);
static DWORD errors[5];
DWORD W32API GetLastError(void) { return errors[ui_kernel_current()]; }
void W32API SetLastError(DWORD n) { errors[ui_kernel_current()] = n; if (n && getenv("CIUKI_USER_ERRTRACE")) fprintf(stderr, "LASTERROR %u\n", n); }
DWORD W32API GetCurrentThreadId(void) { return ui_kernel_tid(); }
DWORD W32API GetCurrentProcessId(void) { return ui_kernel_pid(); }
/* fx-bc-pr gdi32 spool records stamp submission times; this fixture has no kernel32 clock. */
__attribute__((weak)) void W32API GetSystemTime(SYSTEMTIME *out) { memset(out,0,sizeof(*out)); }
DWORD W32API GetTickCount(void) { return ui_kernel_ticks(); }
static int g23_files_enabled,g23_temporary,g23_flush_failure,g23_rename_failure;
/* fx-settings-save-2: the session's USERPROFILE and the desktop.cfg it
 * selects (DOS spelling for CreateFileA, native for the rename gate). */
static const char *g23_profile;
static const char *g23_dos="C:\\system\\settings\\desktop.cfg",*g23_dos_temp="C:\\system\\settings\\desktop.cfg.appearance.tmp";
static const char *g23_native="/system/settings/desktop.cfg",*g23_native_temp="/system/settings/desktop.cfg.appearance.tmp";
__attribute__((weak)) DWORD W32API GetEnvironmentVariableA(const char *name,char *out,DWORD cap) {
  if(!g23_profile || strcmp(name,"USERPROFILE")) return 0;
  DWORD n=(DWORD)strlen(g23_profile); if(n>=cap) return n+1;
  strcpy(out,g23_profile); return n;
}
static BOOL message_drive_held, use_appearance_snapshot;
static BOOL snapshot_skin_caption; /* fx-xprocwin round 4: DESK_INPUT_SKIN_CAPTION on the fixture's record */
static unsigned gaps_publications;
static BOOL access_subscribed;
static UINT message_file_requests, appearance_fixture_serial;
static char snapshot_appearance[AP_HEX_BYTES+1];
static char g23_config[65536],g23_pending[65536];
BOOL host_appearance_write(void *h,const void *data,DWORD bytes,DWORD *written) {
  if(!g23_files_enabled || (uintptr_t)h!=0x732 || bytes>=sizeof(g23_pending)) return 0;
  w32_copy(g23_pending,data,bytes);g23_pending[bytes]=0;if(written)*written=bytes;return 1;
}
BOOL host_appearance_flush(void *h) {
  return g23_files_enabled && (uintptr_t)h==0x732 && !g23_flush_failure;
}
/* Shared bitmap tests are also compiled by the dialogs/input consumers.
 * Their file-service boundary is selected below; the test state stays in
 * scope even when an enclosing harness supplies the module callbacks. */
static const unsigned char *bmp_fixture;
static DWORD bmp_fixture_bytes;
#ifndef U32_TEST_EXTERNAL_MODULES
/* tests/host/win32/dialogs supplies file, module and resource services. */
#include "../../../../assets/cursors/hourglass.h"
static const unsigned char *cursor_fixture;
static DWORD cursor_fixture_bytes;
static DWORD bmp_fixture_at;
static int g18_snapshot_fds[8];
static unsigned g18_snapshot_closes,g18_snapshot_maps,g18_snapshot_unmaps;
static int g18_snapshot(const char *);
extern int host_app_file(unsigned,uintptr_t,uintptr_t,uintptr_t,uintptr_t,uintptr_t *) __attribute__((weak));
HANDLE W32API CreateFileA(const char *name, DWORD access, DWORD share,
                          SECURITY_ATTRIBUTES *security, DWORD creation,
                          DWORD flags, HANDLE template) {
  uintptr_t app_result;if(host_app_file && host_app_file(1,(uintptr_t)name,access,creation,0,&app_result))return (HANDLE)app_result;
  message_file_requests++; CHECK(!message_drive_held);
  if(cursor_fixture && !strcmp(name,"a.ani")) return (HANDLE)0x733;
  if(bmp_fixture && !strcmp(name,"Graphics\\Background Stuff\\stars.bmp")) { bmp_fixture_at=0; return (HANDLE)0x734; }
  if(g23_files_enabled && !strcmp(name,g23_dos)) return (HANDLE)0x731;
  if(g23_files_enabled && !strcmp(name,g23_dos_temp)) {
    if(creation!=1 || g23_temporary) {SetLastError(183);return K32_INVALID;}
    g23_temporary=1;g23_pending[0]=0;return (HANDLE)0x732;
  }
  (void)name;
  (void)access;
  (void)share;
  (void)security;
  (void)creation;
  (void)flags;
  (void)template;
  (void)name;
  return K32_INVALID;
}
DWORD W32API GetFileSize(HANDLE h,DWORD *high) {
  uintptr_t result;if(host_app_file && host_app_file(3,(uintptr_t)h,(uintptr_t)high,0,0,&result))return (DWORD)result;
  if(high)*high=0;
  if(cursor_fixture && (uintptr_t)h==0x733) return cursor_fixture_bytes;
  (void)h;return ~0u;
}
BOOL W32API ReadFile(HANDLE h, void *data, DWORD bytes, DWORD *count,
                     OVERLAPPED *o) {
  uintptr_t result;if(host_app_file && host_app_file(2,(uintptr_t)h,(uintptr_t)data,bytes,(uintptr_t)count,&result))return (BOOL)result;
  message_file_requests++; CHECK(!message_drive_held);
  if(cursor_fixture && (uintptr_t)h==0x733) {
    DWORD n=cursor_fixture_bytes<bytes ? cursor_fixture_bytes : bytes;
    w32_copy(data,cursor_fixture,n); *count=n; return 1;
  }
  if(bmp_fixture && (uintptr_t)h==0x734) {
    DWORD left=bmp_fixture_bytes-bmp_fixture_at, n=left<bytes ? left : bytes;
    w32_copy(data,bmp_fixture+bmp_fixture_at,n); bmp_fixture_at+=n; *count=n; return 1;
  }
  if(g23_files_enabled && (uintptr_t)h==0x731) {
    DWORD n=(DWORD)strlen(g23_config); if(n>bytes)n=bytes;w32_copy(data,g23_config,n);*count=n;return 1;
  }
  (void)h;
  (void)data;
  (void)bytes;
  (void)count;
  (void)o;
  (void)h;(void)data;(void)bytes;(void)count;
  return 0;
}
BOOL W32API CloseHandle(HANDLE h) {
  uintptr_t result;if(host_app_file && host_app_file(6,(uintptr_t)h,0,0,0,&result))return (BOOL)result;
  (void)h;
  return 1;
}
/* Input reuses the USER fixture without gdi_host.c's file adapters. */
__attribute__((weak)) BOOL W32API WriteFile(HANDLE h, const void *data,
                                            DWORD bytes, DWORD *written,
                                            OVERLAPPED *o) {
  (void)o;
  uintptr_t result;if(host_app_file && host_app_file(5,(uintptr_t)h,(uintptr_t)data,bytes,(uintptr_t)written,&result))return (BOOL)result;
  return host_appearance_write(h, data, bytes, written);
}
__attribute__((weak)) BOOL W32API FlushFileBuffers(HANDLE h) {
  uintptr_t result;if(host_app_file && host_app_file(7,(uintptr_t)h,0,0,0,&result))return (BOOL)result;
  return host_appearance_flush(h);
}
__attribute__((weak)) BOOL W32API DeleteFileA(const char *name) {
  uintptr_t result;if(host_app_file && host_app_file(8,(uintptr_t)name,0,0,0,&result))return (BOOL)result;
  if (g23_files_enabled &&
      !strcmp(name, g23_dos_temp) &&
      g23_temporary) {
    g23_temporary = 0;
    return 1;
  }
  SetLastError(2);
  return 0;
}
#endif
HANDLE W32API GetProcessHeap(void) { return (HANDLE)1; }
static unsigned allocations,allocation_calls;
static unsigned heap_fail_after; /* one-shot input-reservation failure */
/* One-shot regression hook: recycle a retired GlobalAlloc block, poisoning
 * its old payload so reconstruction must restore the serialized bytes. */
static HANDLE global_reuse_once;
static BOOL global_reuse_ready;
void *W32API HeapAlloc(HANDLE h, DWORD flags, DWORD n) {
  (void)h;
  (void)flags;
  if (heap_fail_after && !--heap_fail_after) return 0;
  DWORD size = (n + 32 + 4095) & ~4095u;
  DWORD *p = mmap(0, size, PROT_READ | PROT_WRITE,
                  MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT, -1, 0);
  if (p == MAP_FAILED)
    return 0;
  p[0] = size;
  p[1] = n;
  allocations++;
  allocation_calls++;
  return p + 8;
}
BOOL W32API HeapFree(HANDLE h, DWORD flags, void *v) {
  (void)h;
  (void)flags;
  if (v) {
    DWORD *p = (DWORD *)v - 8;
    CHECK(!munmap(p, p[0]));
    allocations--;
  }
  return 1;
}
HANDLE W32API GlobalAlloc(DWORD flags, DWORD n) {
  if (global_reuse_ready) {
    HANDLE h=global_reuse_once;
    CHECK(h && ((DWORD *)h)[-7]==n);
    global_reuse_once=0;
    global_reuse_ready=0;
    memset(h,0,n);
    allocations++;
    allocation_calls++;
    return h;
  }
  return HeapAlloc((HANDLE)1, flags, n);
}
static HANDLE fm2_raw_block;
static unsigned fm2_raw_block_frees;
HANDLE W32API GlobalFree(HANDLE h) {
  if(h && h==fm2_raw_block)fm2_raw_block_frees++;
  if (h && h==global_reuse_once) {
    CHECK(!global_reuse_ready);
    memset(h,0xa5,((DWORD *)h)[-7]);
    global_reuse_ready=1;
    allocations--;
    return 0;
  }
  HeapFree((HANDLE)1, 0, h);
  return 0;
}
void *W32API GlobalLock(HANDLE h) { return h; }
BOOL W32API GlobalUnlock(HANDLE h) {
  (void)h;
  return 0;
}
DWORD W32API GlobalSize(HANDLE h) { return h ? ((DWORD *)h)[-7] : 0; }
/* fx-pointprint c33: the resources of a module MessageBoxIndirect names (msgboxindirect_test.inc): handle, size. */
static HANDLE (*mbi_find)(HANDLE module, const void *name, const void *type);
static const void *(*mbi_bytes)(HANDLE resource, DWORD *size);
#ifndef U32_TEST_EXTERNAL_MODULES
/* fx-t31-ui: one RT_ANICURSOR resource (id 5) when ani_resource is set. */
static int ani_resource;
HANDLE W32API FindResourceA(HANDLE h, const void *n, const void *t) {
  if (ani_resource && (uintptr_t)t == 21 && (uintptr_t)n == 5) return (HANDLE)0x744;
  if (mbi_find) return mbi_find(h, n, t);
  return 0;
}
HANDLE W32API FindResourceW(HANDLE h,const WCHAR *name,const WCHAR *type) {
  char *a=u32_narrow(name),*b=u32_narrow(type);
  HANDLE resource=FindResourceA(h,a,b);u32_text_free(a);u32_text_free(b);return resource;
}
HANDLE W32API LoadResource(HANDLE h, HANDLE r) {
  (void)h;
  if (mbi_bytes && mbi_bytes(r, 0)) return (HANDLE)mbi_bytes(r, 0);   /* c33 */
  return ani_resource && r == (HANDLE)0x744 ? (HANDLE)cursor_fixture : 0;
}
DWORD W32API SizeofResource(HANDLE h, HANDLE r) {
  (void)h;
  DWORD n = 0;
  if (mbi_bytes && mbi_bytes(r, &n)) return n;                       /* c33 */
  return ani_resource && r == (HANDLE)0x744 ? cursor_fixture_bytes : 0;
}
HANDLE W32API GetModuleHandleA(const char *);
HANDLE W32API LoadLibraryA(const char *s) { return GetModuleHandleA(s); }
/* fx-d3dsav round 14: the authored DirectDraw's caps question (ddraw/glcaps.c)
 * unloads a library it loaded; this harness never loads one. */
__attribute__((weak)) BOOL W32API FreeLibrary(HANDLE h) { (void)h; return 1; }
#endif
/* Until the GDI phase USER runs on the fixture adapter (test_gdi below); then
 * gdi32.dll and user32.dll resolve to the production objects linked in. */
static BOOL host_modules, real_gdi, test_regions;
static DWORD display_override[3]; /* fx-wormsplay: width, height, bpp the display query reports */
static BOOL display_rgb555; /* current-mode layout in the authored display inventory */
static BOOL edid_display_inventory;
/* fx-d3d89 round 3: the display record's PCI identity and firmware product
 * string (zero: no PCI display function, no product). */
static struct { uint16_t vendor, device, cls; char product[64]; } display_identity;
#ifndef U32_TEST_EXTERNAL_MODULES
static BOOL host_help;
static BOOL host_wine_help;
#endif
#define HOST_GDI ((HANDLE)(uintptr_t)0x6d000000)
#define HOST_USER ((HANDLE)(uintptr_t)0x6e000000)
#define HOST_KERNEL ((HANDLE)(uintptr_t)0x6f000000)
#ifndef U32_TEST_EXTERNAL_MODULES
static DWORD W32API help_fullpath(const char *input,DWORD size,char *out,char **part)
{
    (void)part;
    const char *prefix=input[1]==':' ? "" : "C:\\Help\\";
    unsigned n=(unsigned)(strlen(prefix)+strlen(input));
    if (size<=n) return n+1;
    snprintf(out,size,"%s%s",prefix,input); return n;
}
static DWORD W32API help_attributes(const char *path)
{ if (strstr(path,"missing")) { SetLastError(2); return UINT32_MAX; } return 0x20; }
static const char *host_module_file;   /* fx-aboutui: GetModuleFileNameA of the test program */
static DWORD W32API help_module_file(HANDLE module,char *path,DWORD size)
{
    (void)module;
    DWORD n=host_module_file ? (DWORD)strlen(host_module_file) : 0;
    if(!n || n>=size)return 0;
    memcpy(path,host_module_file,n+1);return n;
}
static DWORD W32API help_windows_directory(char *path,UINT size)
{
    static const char value[]="C:\\WINDOWS";
    if(!host_wine_help || size<sizeof(value))return 0;
    memcpy(path,value,sizeof(value));return sizeof(value)-1;
}
#endif
/* Weak: tests/host/win32/input reuses this harness without gdi32/ddraw. */
__attribute__((weak)) void *host_gdi_proc(const char *);
#ifndef U32_TEST_EXTERNAL_MODULES
HANDLE W32API GetModuleHandleA(const char *s) {
  if (host_help && s && !strcmp(s,"kernel32.dll")) return HOST_KERNEL;
  if (test_regions && s && !strcmp(s, "gdi32.dll")) return HOST_GDI;
  if (!host_modules || !s)
    return 0;
  return !strcmp(s, "gdi32.dll") ? HOST_GDI
         : !strcmp(s, "user32.dll") ? HOST_USER
                                    : 0;
}
#define USER_EXPORT(name) {#name, (void *)name}
extern BOOL W32API hm9_thread_priority(HANDLE,int) __attribute__((weak));
void *W32API GetProcAddress(HANDLE h, const char *s) {
  if(h==HOST_KERNEL && !strcmp(s,"SetThreadPriority"))
    return hm9_thread_priority ? (void *)hm9_thread_priority : 0;
  if (h==HOST_KERNEL) return !strcmp(s,"GetFullPathNameA") ? (void *)help_fullpath : !strcmp(s,"GetFileAttributesA") ? (void *)help_attributes :
      !strcmp(s,"GetWindowsDirectoryA") ? (void *)help_windows_directory :
      !strcmp(s,"GetModuleFileNameA") ? (void *)help_module_file : 0;
  static const struct {
    const char *name;
    void *proc;
  } user[] = {USER_EXPORT(w32_user_display_lease),
              USER_EXPORT(w32_user_display_release),
              USER_EXPORT(w32_user_display_poll),
              USER_EXPORT(w32_user_display_clip),
              USER_EXPORT(w32_user_display_window_changes), /* fx-alttab */
              USER_EXPORT(w32_user_display_activate_app), /* fx-hlreturn */
              USER_EXPORT(w32_user_display_activate_end),
              USER_EXPORT(w32_user_display_activate_may), /* fx-hlreturn round 3 */
              USER_EXPORT(w32_user_display_foreground), /* fx-hlreturn round 4 */
              USER_EXPORT(w32_user_display_show_mode), /* fx-hlreturn round 6 */
              USER_EXPORT(w32_user_display_show_mode_end), /* fx-hlreturn round 7 */
              USER_EXPORT(w32_user_thread_cleanup),
              USER_EXPORT(GetDC),
              USER_EXPORT(ReleaseDC),
              USER_EXPORT(ClientToScreen),
              USER_EXPORT(GetWindowLongA),
              USER_EXPORT(AdjustWindowRectEx),
              USER_EXPORT(SetWindowPos),
              USER_EXPORT(ShowWindow),
              USER_EXPORT(SetForegroundWindow),
              USER_EXPORT(GetWindowThreadProcessId),
              USER_EXPORT(GetWindowRect),   /* fx-wormsplay: dd_native_fullscreen_window */
              USER_EXPORT(IsWindowVisible),
              USER_EXPORT(GetForegroundWindow), /* fx-ddrawtop: as user32.dll exports it */
              USER_EXPORT(SetTimer),            /* fx-ddrawtop: the topmost restore timer */
              USER_EXPORT(KillTimer)};
  if (h == HOST_GDI)
    return host_gdi_proc ? host_gdi_proc(s) : 0;
  for (UINT i = 0; h == HOST_USER && i < sizeof(user) / sizeof(*user); i++)
    if (!strcmp(user[i].name, s))
      return user[i].proc;
  return 0;
}
#endif
/* fx-exitproc: DirectDraw's pacing worker is a handle only; the fixture
 * drives w32_ddraw_tick itself. */
#define PACING_WORKER ((HANDLE)(uintptr_t)0x7e570)
static UINT pacing_starts;
/* The dialogs build links this file without DirectDraw or gdi_host.c. */
extern uint32_t host_exit_tid __attribute__((weak));
extern BOOL u32_host_thread_start(DWORD(W32API *)(void *),void *) __attribute__((weak));
HANDLE W32API CreateThread(SECURITY_ATTRIBUTES *security, DWORD stack,
                          DWORD(W32API *entry)(void *), void *argument,
                          DWORD flags, DWORD *id) {
  (void)security;
  (void)stack;
  (void)entry;
  (void)argument;
  (void)flags;
  (void)id;
  pacing_starts++;
  if(u32_host_thread_start)(void)u32_host_thread_start(entry,argument);
  return PACING_WORKER;
}
DWORD W32API WaitForSingleObject(HANDLE h, DWORD ms) {
  (void)ms;
  if (h == PACING_WORKER && &host_exit_tid && host_exit_tid) {
    puts("FAIL DLL_PROCESS_DETACH waited for the DirectDraw pacing worker ExitProcess terminated");
    abort();
  }
  return 0;
}
int32_t w32_ciuki_call(void *r, uint32_t n) { return ui_kernel_call(r, n); }
static unsigned imm_diagnostics;
#ifdef HLMENU9_REPLAY
static unsigned hm9_lock_records;
static char hm9_lock_line[256];
static unsigned hm9_show_records;
static char hm9_show_line[256];
static void (*hm9_show_log_hook)(void);
static void (*hm9_lock_log_hook)(void);
static void (*hm9_line_hook)(const char *);
#endif
static unsigned hlblack3_show_records; /* fx-hlblack3: "[user32] show" records (hlblack3_test.inc) */
static unsigned hlmenu3_kept_records, hlmenu3_refused_records, hlmenu3_owned_records; /* fx-hlmenu3 round 2 */
extern void host_play_input_observe(const char *,const char *,const char *) __attribute__((weak));
void w32_diag(const char *a, const char *b, const char *c) {
#ifdef HLMENU9_REPLAY
  if(hm9_line_hook)hm9_line_hook(c);
  if (!strncmp(c,"[user32] lock-wait ",18)) {
    hm9_lock_records++;snprintf(hm9_lock_line,sizeof(hm9_lock_line),"%s",c);
    if(hm9_lock_log_hook)hm9_lock_log_hook();
  }
  if (!strncmp(c,"[user32] first-show ",19)) {
    hm9_show_records++;snprintf(hm9_show_line,sizeof(hm9_show_line),"%s",c);
    if(hm9_show_log_hook)hm9_show_log_hook();
  }
#endif
  if (host_play_input_observe) host_play_input_observe(a,b,c);
  if (!strcmp(b,"imm32.dll") || !strncmp(c,"Imm",3)) imm_diagnostics++;
  if (!strncmp(c,"[user32] show hwnd=",19)) hlblack3_show_records++;
  /* fx-hlmenu3 round 2: the bounded trial records (hlmenu3_test.inc) */
  if (!strncmp(c,"[user32] exstyle-topmost-kept ",30)) hlmenu3_kept_records++;
  if (!strncmp(c,"[user32] resident-refused ",26)) hlmenu3_refused_records++;
  if (!strncmp(c,"[user32] topmost-owned ",23)) hlmenu3_owned_records++;
  printf("[win32] %s %s!%s\n", a, b, c);
}
/* This shared USER fixture models the English installation. The focused
 * OEM fixture links the real KERNEL32 selector for both installations. */
DWORD W32API GetOEMCP(void) { return 437; }
/* fx-inst-sysfacts round 2: kernel32's lead-byte ranges for CharNextExA
 * (sdk/win32/kernel32/text.c: 932 Shift-JIS; 1252 has none). */
BOOL W32API IsDBCSLeadByteEx(DWORD cp, uint8_t ch) {
  return cp == 932 && ((ch >= 0x81 && ch <= 0x9f) || (ch >= 0xe0 && ch <= 0xfc));
}
extern char *W32API CharNextExA(uint16_t, const char *, DWORD);
extern char *W32API CharPrevExA(uint16_t, const char *, const char *, DWORD);
extern BOOL W32API DrawAnimatedRects(HWND, int, const RECT *, const RECT *);
extern BOOL W32API AttachThreadInput(DWORD, DWORD, BOOL);   /* fx-deskfocus round 2 */
static void win98_text_surface(void) {
  static const char sjis[] = "\x82\xa0" "a", latin[] = "\x82\xa0";
  CHECK(CharNextExA(932, sjis, 0) == sjis + 2 && CharNextExA(932, sjis + 2, 0) == sjis + 3);
  CHECK(CharNextExA(932, sjis + 3, 0) == sjis + 3);              /* NUL is not stepped over */
  CHECK(CharNextExA(1252, latin, 0) == latin + 1);
  static const char lone[] = "\x82";                              /* lead byte before the NUL */
  CHECK(CharNextExA(932, lone, 0) == lone + 1);
  CHECK(CharPrevExA(932, sjis, sjis + 2, 0) == sjis && CharPrevExA(932, sjis, sjis + 3, 0) == sjis + 2);
  CHECK(CharPrevExA(932, sjis, sjis, 0) == sjis);
  RECT a = {0, 0, 10, 10}, b = {5, 5, 50, 50};
  CHECK(DrawAnimatedRects(0, 3, &a, &b));
  puts("PASS Windows 98 SE text surface: CharNextExA/CharPrevExA, DrawAnimatedRects");
}
int W32API MultiByteToWideChar(DWORD page, DWORD flags, const char *s, int n,
                               WCHAR *out, int cap) {
  (void)page;
  (void)flags;
  if (n < 0)
    n = strlen(s) + 1;
  if (out && cap < n)
    return 0;
  for (int i = 0; out && i < n; i++)
    out[i] = u32_scalar((uint8_t)s[i]);
  return n;
}
int W32API WideCharToMultiByte(DWORD page, DWORD flags, const WCHAR *s, int n,
                               char *out, int cap, const char *def,
                               BOOL *used) {
  (void)page;
  (void)flags;
  (void)def;
  (void)used;
  if (n < 0) {
    n = 0;
    do {
      n++;
    } while (s[n - 1]);
  }
  if (out && cap < n)
    return 0;
  for (int i = 0; out && i < n; i++)
    out[i] = u32_ansi(s[i]);
  return n;
}
static struct wr_server server;
static UINT exchanges;
static UINT session_polls;
static DWORD exchange_window_get_cap; /* fx-xprocwin round 7: the largest reply capacity of a W32R_WINDOW_GET */
DWORD w32r_exchange(const void *r, DWORD n, void *out, DWORD cap, DWORD *used) {
  exchanges++;
  const struct w32r_request *request=r;
  if (request->op == W32R_WINDOW_GET && cap > exchange_window_get_cap)
    exchange_window_get_cap = cap;
  if(request->op==W32R_ENDSESSION){
    CHECK(cap==sizeof(struct w32r_reply));
    if(request->index==W32R_SESSION_POLL)session_polls++;
  }
  size_t total = 0;
  DWORD error = wr_dispatch(&server, ui_kernel_pid(), r, n, out, cap, &total);
  *used = total;
  return error;
}
/* fx-bc-w32q round 4: enough for 256 top-level windows and their replacements. */
#define HARNESS_SURFACES 640
static struct {
  int fd;
  struct u32_surface s;
} surfaces[HARNESS_SURFACES];
static int next_fd = 100;
static BOOL surface(UINT w, UINT h, struct u32_surface *s) {
  for (UINT i = 0; i < HARNESS_SURFACES; i++)
    if (!surfaces[i].fd) {
      void *p = HeapAlloc((HANDLE)1, 8, w * h * 4);
      if (!p)
        return 0;
      *s = (struct u32_surface){p, w, h, w * 4, 1, next_fd++};
      surfaces[i].fd = s->fd;
      surfaces[i].s = *s;
      return 1;
    }
  return 0;
}
UINT released_descriptors; /* external: only some harness modes read it */
static void drop(struct u32_surface *s) {
  if (s->pixels) {
    /* By mapping: USER may already have released the descriptor. */
    for (UINT i = 0; i < HARNESS_SURFACES; i++)
      if (surfaces[i].fd && surfaces[i].s.pixels == s->pixels)
        surfaces[i].fd = 0;
    HeapFree((HANDLE)1, 0, s->pixels);
  }
  memset(s, 0, sizeof(*s));
  s->fd = -1;
}
/* fx-bc-w32q round 4: the desktop holds the surface; USER keeps the mapping. */
static void release_descriptor(struct u32_surface *s) {
  if (s->fd >= 0)
    released_descriptors++;
  s->fd = -1;
}
#ifndef U32_TEST_EXTERNAL_MODULES
static int g18_snapshot(const char *text) {
  unsigned bytes=(unsigned)strlen(text);
  for(unsigned k=0;k<8;k++)if(!g18_snapshot_fds[k]) {
    struct u32_surface s;
    CHECK(surface(1024,(bytes+4+4095)/4096,&s));
    w32_put32(s.pixels,bytes);memcpy((uint8_t *)s.pixels+4,text,bytes);
    g18_snapshot_fds[k]=s.fd;return s.fd;
  }
  CHECK(0);return -1;
}
static void g18_snapshot_length(int fd,DWORD length) {
  for(unsigned k=0;k<HARNESS_SURFACES;k++)if(surfaces[k].fd==fd) {
    w32_put32(surfaces[k].s.pixels,length);return;
  }
  CHECK(0);
}
#endif
/* A clipped GDI update can publish several disjoint rectangles. This is a
 * history of many test scenarios, not the channel's live queue capacity. */
static struct ciuki_message outgoing[4096], incoming[256];
static UINT outgoing_peak;
static UINT outgoing_count, in_head, in_tail, reject_opcode;
/* fx-xprocwin round 2: the desktop's foreground lock (DESK_V3_FOREGROUND)
 * and WindowFromPoint (DESK_V3_WINDOW_AT) answers. */
static UINT fg_fixture_timeout = 200000, fg_fixture_flash = 3, fg_fixture_requests, window_at_requests;
static int fg_fixture_error, activate_fixture_error;
/* fx-hlreturn round 3: DESK_FG_MAY (may-activate query) answers as the
 * desktop's activation would (activate_fixture_error); may_fixture_race
 * answers 0 although the activation is then refused (the policy changed in
 * between). may_fixture_requests counts the queries. */
static BOOL may_fixture_race;
static UINT may_fixture_requests;
static uint32_t fg_fixture_last[4], window_at_fixture;
/* fx-wormsmouse round 4: window_at_by_point, when set, answers DESK_V3_WINDOW_AT by the
 * point (else window_at_fixture); window_at_hold: the next requests' answer and RESULT are
 * kept back (the desktop has not answered yet) until window_at_release sends them. */
static uint32_t (*window_at_by_point)(int32_t x, int32_t y);
static UINT window_at_hold, window_at_held;
static struct ciuki_message window_at_pending[8];
/* fx-wormsmouse round 5: with neither window_at_fixture nor window_at_by_point, the desktop names this
 * process's window on top at the point (u32_pointer_top), as the real desktop does for it; window_at_zero:
 * the answer 0 (the shell, the taskbar, a native window: no Win32 identity, protocol.h). desk_stall_op: the
 * desktop has not answered the next request with that opcode yet; everything it sends for it (and for
 * requests after it) waits, in order, until desk_stall_release (the desktop answers a connection's requests
 * in order: a DESK_V3_WINDOW_AT sent ahead before the WARP's RESULT). */
static BOOL window_at_zero;
/* fx-wormsmouse round 6: the desktop answers an accepted DESK_V3_WARP with the window at the new position
 * (DESK_V3_WINDOW_AT with the WARP's token, before its RESULT; protocol.h), chosen as a DESK_V3_WINDOW_AT
 * answer is; warp_answers counts them. */
static UINT warp_answers;
/* fx-wormsmouse round 7: window_at_order, when its count is set, is the desktop's stacking at the asked point,
 * top first (handles of this process's and other processes' windows); the answer is its first entry, or the
 * entry below the request's optional third word (protocol.h: a window passed over), 0 past the last one.
 * window_at_below counts the requests that carried one; window_at_last_below is the last request's word. */
static uint32_t window_at_order[8], window_at_last_below;
static UINT window_at_order_count, window_at_below;
static UINT desk_stall_op, desk_stalled;
static BOOL desk_stalling;
static struct ciuki_message desk_stalled_msgs[16];
/* fx-xprocwin round 3: the menu-mode notices (DESK_FG_MENU) the desktop heard. */
static UINT fg_fixture_menu_enters, fg_fixture_menu_leaves;
static uint32_t fg_fixture_menu_hwnd;
/* fx-xprocwin round 5: the desktop's answer to a SystemParametersInfo appearance write (DESK_APPEARANCE_SPI):
 * the last write's bytes, and, while the fixture serves an appearance record, that record with the write applied
 * (the fixture's record is the Win32 view itself) sent back before the RESULT, as the desktop does. */
static UINT spi_fixture_requests;
static int spi_fixture_error;
static uint8_t spi_fixture_last[AP_SPI_BYTES];
static DWORD lease_token = 0x40, lease_generation = 0x80, lease_serial;
static BOOL lease_eio;
#ifdef MODESEAM_CHAIN
static BOOL seam_chain_active;
extern void modeseam_chain_init(void),modeseam_chain_fault(unsigned),modeseam_chain_finish(void);
extern int modeseam_chain_request(unsigned,unsigned,unsigned,unsigned,uint32_t *);
#endif
static DWORD lease_refuse_w; /* fx-modeseam round 2: the desktop refuses grants of this width (-EIO) */
static int lease_retry_error;
/* fx-hlreturn round 7: an EBUSY refusal while the desktop's focus is another
 * application's (the program only claims the foreground): USER does not retry it. */
static BOOL lease_busy_other;
static UINT lease_retry_count,lease_release_retries;
static DWORD lease_hold_ms,lease_hold_until;
static DWORD frames_seen, frames_refused, frame_token, frame_generation;
static DWORD frame_first, frame_count, frame_address; /* fx-hlvideo */
/* fx-hlfix: the kernel's copied-record rule and FRAME damage bounds, and
 * injected FRAME refusals (errno, how many). frames_invalid counts records
 * the kernel refuses before dispatch; frame_calls every FRAME record. */
static DWORD frames_invalid, frame_calls, frame_inject_error, frame_inject_count;
/* fx-hlplay round 3: run once inside the next admitted FRAME, while the
 * kernel would be reading the screen copy (another thread drawing). */
static void (*frame_during)(void);
static void gm_scanout_frame(const struct ciuki_w32_display_args *r); /* fx-gamemenus */
static DWORD lease_surface_w = 320, lease_surface_h = 200;
static DWORD fslife_pitch,fslife_bpp;
static BOOL lease_indexed; /* fx-wormsmatch round 2: the lease's scanout shows the palette */
#include "resident_model.inc"
static uint64_t fake_ns;
/* q3exec3: a test may add the desktop's own events around a request's
 * RESULT (a PING queued before the desktop read a DESK_CLOSE, the
 * DESK_CLOSED it sends after the RESULT). */
static void (*desk_reply_hook)(const struct ciuki_message *sent, BOOL after_result);
/* fx-aboutui round 4: the fake desktop's About window. A ShellAbout request it accepts is closed by the user at once
 * (about_close_after 0: DESK_V3_ABOUT_CLOSED right after the RESULT) or after that many empty polls of the channel
 * (the call must stay blocked until then); about_never leaves it open (the connection ends the wait). */
static UINT about_close_after, about_polls_left, about_requests, about_closes;
static DWORD about_token;
static BOOL about_never;
/* fx-gap61 w32r4: the desktop leaves a deactivation (DESK_V3_ACTIVATE with
 * focused 0) unanswered, as in the riched20 richole stall. A held answer is
 * delivered after deactivate_late_ms so that a wrong unbounded wait ends
 * with a failed check instead of hanging the fixture. */
static BOOL deactivate_silent;
static UINT deactivate_held;
static DWORD deactivate_token, deactivate_wire, deactivate_generation, deactivate_since;
static const DWORD deactivate_late_ms = 10000;
static UINT about_drop_after;   /* with about_never: the connection ends after this many empty polls */
/* fx-hlplay round 4: the desktop granted a 16-bit lease on a 5:5:5 mode. */
static BOOL lease_555;
/* Fake desktop lease: GRANTED (state 1) carries the full 72-byte tuple. */
static void lease_event(DWORD id, DWORD generation, DWORD state, DWORD w,
                        DWORD h, DWORD bpp) {
  extern int modeseam_inventory;
  if(fslife_client_mode)fslife_client_mode(state==1);
  CHECK(in_tail - in_head < 256);
  struct ciuki_message *m = &incoming[in_tail++ % 256];
  desk_v3_message(m, DESK_V3_LEASE_EVENT, 72, 0, id, generation);
  uint8_t *b = m->data + 16;
  DWORD pitch = (w * (bpp / 8) + 3) & ~3u;
  DWORD words[18] = {state, ++lease_serial, w, h, bpp};
  if (state == 1) {
    lease_surface_w = w;
    lease_surface_h = h;fslife_pitch=pitch;fslife_bpp=bpp;
    DWORD tuple[13] = {++lease_token, ++lease_generation, 7, 1, w, h, pitch,
                       pitch * h, bpp == 8 ? 4 : bpp == 16 ? (lease_555 ? 3 : 2) : 1, 800, 600,
                       32, 0};
    if(modeseam_inventory){tuple[9]=w;tuple[10]=h;tuple[11]=bpp;}
    memcpy(words + 5, tuple, sizeof(tuple));
  }
  for (UINT i = 0; i < 18; i++)
    desk_put32(b + i * 4, words[i]);
}
static UINT shared_input[DESK_INPUT_VALUES]={0,1,31,530,0,0,3,0,10,500,1,3,0,1,0,2,0,2,2,1,300,0x1fe,0x7e,1000,1000,500,0,0x3e,0x7e,80,3000,8,0,300000,6,10,1};
static UINT saved_input[DESK_INPUT_VALUES]={0,1,31,530,0,0,3,0,10,500,1,3,0,1,0,2,0,2,2,1,300,0x1fe,0x7e,1000,1000,500,0,0x3e,0x7e,80,3000,8,0,300000,6,10,1};
static struct ciuki_screen_control saver_policy={.version=1,.size=sizeof(saver_policy),.timeout=600,.saver=1};
#include "g5_clipboard_fixture.h"
/* fx-dinputdirect: the kernel's routed mouse records (CIUKI_INPUT_LEASE_FD). */
static struct ciuki_input_event lease_queue[16];
static UINT lease_queued, lease_reads;
static UINT lease_cover, lease_cover_reads;   /* fx-scperf round 3: the route is a COVER route */
static UINT lease_relative, lease_buttons;
static void (*lease_read_hook)(void);
static void W32API lease_sink(void *context, HWND h, const struct ciuki_input_event *e, UINT kind) {
  (void)context; (void)h;
  if (kind == 1 && e && e->type == CIUKI_INPUT_MOTION && e->value == 3) lease_relative++;
  if (e && e->type == CIUKI_INPUT_BUTTON) lease_buttons++;   /* fx-q3cin */
}
static void lease_race_press(void);
/* fx-q3msg: this fixture's lease_queue stands for the kernel's lease ring
 * (proc/lease_input.c), so it also publishes what the kernel's
 * w32_status_process publishes from lease_input_pending. */
const volatile struct ciuki_w32_queue_status *ui_kernel_queue_status(void);
static const volatile struct ciuki_w32_queue_status *fixture_queue_status(void) {
  volatile struct ciuki_w32_queue_status *s = (volatile struct ciuki_w32_queue_status *)ui_kernel_queue_status();
  if (s) s->flags = lease_queued ? s->flags | CIUKI_W32_QUEUE_LEASE : s->flags & ~CIUKI_W32_QUEUE_LEASE;
  if (s) s->flags = lease_cover ? s->flags | CIUKI_W32_QUEUE_LEASE_COVER : s->flags & ~CIUKI_W32_QUEUE_LEASE_COVER;
  return s;
}
static void lease_race_press(void);
/* fx-wormsmouse: the kernel route's cursor position for
 * CIUKI_INPUT_LEASE_CURSOR_FD, as proc/lease_input.c lease_input_cursor
 * keeps it (lease_input_test.c runs the production one): one position in
 * the route window's surface coordinates, moved by routed motion and set by
 * a WARP naming the route's window; the unread position records after the
 * last button take the new position, else one is queued at it. */
static BOOL route_armed, route_refuse;
/* fx-wormsmouse round 3: route_rewire: the route moves to another window
 * under every WARP (EAGAIN each attempt); route_error: the call's error. */
static BOOL route_rewire;
static int route_error;
static int32_t route_x, route_y, route_w = 640, route_h = 480;
static DWORD route_window;
static UINT route_warps, route_gets, route_refused, route_superseded, route_appended, route_gates;
static void route_publish(void) {
  lease_cursor_publish((void *)ui_kernel_queue_status(), route_armed && !route_refuse, route_window, route_x, route_y);
}
static int32_t route_clamp(int32_t v, int32_t hi) { return v < 0 ? 0 : v > hi ? hi : v; }
static void route_motion(int32_t dx, int32_t dy) {
  route_x = route_clamp(route_x + dx, route_w - 1);
  route_y = route_clamp(route_y + dy, route_h - 1);
  route_publish();
  CHECK(lease_queued < 16);
  lease_queue[lease_queued++] = (struct ciuki_input_event){.type = CIUKI_INPUT_MOTION, .code = 0, .value = route_x,
      .value2 = route_y, .source = CIUKI_INPUT_SOURCE_LEASE, .generation = route_window};
}
static DWORD route_cursor_call(struct ciuki_input_lease_cursor *c, DWORD bytes) {
  route_gates++;
  if (!route_armed || route_refuse) return (DWORD)-19;
  if (route_error) return (DWORD)route_error;
  if (route_rewire && c->flags) { route_window++; route_publish(); }
  if (bytes != sizeof(*c) || c->size != sizeof(*c) || (c->flags & ~CIUKI_INPUT_LEASE_CURSOR_WARP)) return (DWORD)-22;
  DWORD r = 0;
  if (!c->flags) route_gets++;
  else if (c->window != route_window) { route_refused++; r = (DWORD)-11; }
  else {
    route_warps++;
    route_x = route_clamp(c->x, route_w - 1);
    route_y = route_clamp(c->y, route_h - 1);
    route_publish();
    UINT merged = 0;
    for (UINT k = lease_queued; k > 0; k--) {
      struct ciuki_input_event *e = &lease_queue[k - 1];
      if (e->type != CIUKI_INPUT_MOTION) break;
      if (!e->code) { e->value = route_x; e->value2 = route_y; merged++; }
    }
    route_superseded += merged;
    if (!merged) {
      CHECK(lease_queued < 16);
      route_appended++;
      lease_queue[lease_queued++] = (struct ciuki_input_event){.type = CIUKI_INPUT_MOTION, .code = 0, .value = route_x,
          .value2 = route_y, .source = CIUKI_INPUT_SOURCE_LEASE, .generation = route_window};
    }
  }
  c->x = route_x; c->y = route_y; c->window = route_window; c->sequence = 0;
  return r;
}
static DWORD desk_gate(DWORD call, DWORD a, DWORD b, DWORD c);
/* fx-wormsmouse round 5: desk_stall_op holds what the desktop sends from the request with that opcode on. */
DWORD w32r_gate(DWORD call, DWORD a, DWORD b, DWORD c) {
  if(call==CIUKI_SYS_WAKE_WORD)
    return (DWORD)syscall(SYS_futex,(void *)(uintptr_t)a,FUTEX_WAKE_PRIVATE,b,0,0,0);
  const struct ciuki_message *sent = (const void *)(uintptr_t)b;
  if (call == CIUKI_SYS_CHANNEL_SEND && desk_stall_op && sent->data[0] == DESK_V3_VERSION &&
      sent->data[1] == desk_stall_op) {
    desk_stall_op = 0;
    desk_stalling = 1;
  }
  UINT start = in_tail;
  BOOL stalled = call == CIUKI_SYS_CHANNEL_SEND && desk_stalling;
  DWORD r = desk_gate(call, a, b, c);
  if (stalled) {
    CHECK(in_tail - start <= 16);
    for (UINT k = start; k != in_tail; k++) {
      CHECK(desk_stalled < 16);
      desk_stalled_msgs[desk_stalled++] = incoming[k % 256];
    }
    in_tail = start;
  }
  return r;
}
/* The desktop's DESK_V3_WINDOW_AT answer (token TOKEN) for screen point X,Y. */
static struct ciuki_message fixture_window_at(DWORD token, int32_t x, int32_t y, uint32_t below) {
  struct u32_window *top = u32_pointer_top((POINT){x, y});
  uint32_t hwnd = window_at_by_point ? window_at_by_point(x, y)
                  : window_at_fixture ? window_at_fixture : window_at_zero || !top ? 0u : U32_PTR(top->handle);
  if (window_at_order_count) { /* fx-wormsmouse round 7 */
    UINT k = 0;
    while (below && k < window_at_order_count && window_at_order[k] != below)
      k++;
    k = k < window_at_order_count ? k + (below ? 1u : 0u) : 0u; /* a window not in the stacking: from the top */
    hwnd = k < window_at_order_count ? window_at_order[k] : 0u;
  }
  struct ciuki_message answer;
  desk_v3_message(&answer, DESK_V3_WINDOW_AT, 12, token, 0, 0);
  desk_put32(answer.data + 16, hwnd);
  desk_put32(answer.data + 20, hwnd ? 77u : 0u);
  desk_put32(answer.data + 24, 0);
  return answer;
}
static void desk_stall_release(void) {
  desk_stalling = 0;
  for (UINT k = 0; k < desk_stalled; k++) {
    CHECK(in_tail - in_head < 256);
    incoming[in_tail++ % 256] = desk_stalled_msgs[k];
  }
  desk_stalled = 0;
}
static DWORD flash_fixture_previous;
static DWORD desk_gate(DWORD call, DWORD a, DWORD b, DWORD c) {
  if (call == CIUKI_SYS_INPUT_READ && (int32_t)a == CIUKI_INPUT_LEASE_CURSOR_FD)
    return route_cursor_call((struct ciuki_input_lease_cursor *)(uintptr_t)b, c);
  /* fx-scperf: the cover-only read answers -ENODEV unless the route is a COVER route. */
  if (call == CIUKI_SYS_INPUT_READ && (int32_t)a == CIUKI_INPUT_LEASE_COVER_FD && !lease_cover) {
    lease_reads++;
    return (DWORD)-19;
  }
  if (call == CIUKI_SYS_INPUT_READ && ((int32_t)a == CIUKI_INPUT_LEASE_FD || (int32_t)a == CIUKI_INPUT_LEASE_COVER_FD)) {
    lease_reads++;
    if ((int32_t)a == CIUKI_INPUT_LEASE_COVER_FD) lease_cover_reads++;
    if (!lease_queued) return (DWORD)-11;
    UINT n = lease_queued < c ? lease_queued : c;
    memcpy((void *)(uintptr_t)b, lease_queue, n * sizeof(*lease_queue));
    memmove(lease_queue, lease_queue + n, (lease_queued - n) * sizeof(*lease_queue));
    lease_queued -= n;
    if (lease_read_hook) { void (*hook)(void) = lease_read_hook; lease_read_hook = 0; hook(); }   /* fx-phantomclick: the desktop writes while the kernel reads */
    return n;
  }
  if (call==CIUKI_SYS_SURFACE_REOPEN) {
    CHECK(!b && !c);
    for (UINT i=0;i<HARNESS_SURFACES;i++)
      if (surfaces[i].fd && U32_PTR(surfaces[i].s.pixels)==a) return (DWORD)surfaces[i].fd;
    return (DWORD)-22;
  }
  if(call==CIUKI_SYS_RENAME && g23_files_enabled) {
    CHECK(!strcmp((const char *)(uintptr_t)a,g23_native_temp));
    CHECK(!strcmp((const char *)(uintptr_t)b,g23_native));
    if(g23_rename_failure) return (DWORD)-5;
    strcpy(g23_config,g23_pending);g23_temporary=0;return 0;
  }
  (void)a;
  (void)c;
#ifndef U32_TEST_EXTERNAL_MODULES
  for(unsigned k=0;k<8;k++)if(g18_snapshot_fds[k])
    for(unsigned j=0;j<HARNESS_SURFACES;j++)if(surfaces[j].fd==g18_snapshot_fds[k]) {
      struct u32_surface *s=&surfaces[j].s;
      if(a==(DWORD)s->fd && call==CIUKI_SYS_SURFACE_MAP) {
        CHECK(b==1 && !c);g18_snapshot_maps++;return U32_PTR(s->pixels);
      }
      if(a==U32_PTR(s->pixels) && call==CIUKI_SYS_MUNMAP) {
        CHECK(b==s->pitch*s->height && !c);g18_snapshot_unmaps++;return 0;
      }
      if(a==(DWORD)s->fd && call==CIUKI_SYS_CLOSE) {
        drop(s);g18_snapshot_fds[k]=0;g18_snapshot_closes++;return 0;
      }
    }
#endif
  if (call==CIUKI_SYS_DISPLAY && a==CIUKI_DISPLAY_SCREEN) {
    struct ciuki_screen_control *q=(void *)(uintptr_t)b;
    int old=(int)saver_policy.running;
    if (q->action==15) saver_policy.timeout=(UINT)q->value;
    if (q->action==17) saver_policy.enabled=q->value!=0;
    if (q->action==97) saver_policy.running=q->value!=0;
    if (q->action==0xf140 || q->action==0xf170) { saver_policy.command=q->action; saver_policy.argument=q->value; }
    saver_policy.flags=q->flags; *q=saver_policy; q->value=old; return 0;
  }
  if (call == CIUKI_SYS_CHANNEL_SEND) {
    struct ciuki_message *publication=(void *)(uintptr_t)b;
    if(publication->data[1]==DESK_ACCESS_SUBSCRIBE)
      access_subscribed=desk_get32(publication->data+16)!=0;
    if(publication->data[1]==DESK_ACCESS_PUBLISH) {
      gaps_publications++;
      if(access_subscribed) {
        CHECK(in_tail-in_head<256);
        struct ciuki_message *event=&incoming[in_tail++%256];
        desk_v3_message(event,DESK_ACCESS_EVENT,28,0,0,0);
        memcpy(event->data+16,publication->data+16,28);
        desk_put32(event->data+40,u32_pid()); /* authenticated publisher */
      }
      return 0;
    }
    /* fx-inst-win16: an original installer on the Win16 harness paints for
     * minutes; CIUKI_USER_OUTGOING_RING keeps the newest half instead of
     * stopping (the assertions of every other fixture keep the full log). */
    if (outgoing_count == sizeof(outgoing) / sizeof(outgoing[0]) && getenv("CIUKI_USER_OUTGOING_RING")) {
      memmove(outgoing, outgoing + outgoing_count / 2, (outgoing_count - outgoing_count / 2) * sizeof(outgoing[0]));
      outgoing_count -= outgoing_count / 2;
    }
    CHECK(outgoing_count < sizeof(outgoing) / sizeof(outgoing[0]));
    struct ciuki_message *sent = (void *)(uintptr_t)b;
    outgoing[outgoing_count++] = *sent;
    if (sent->data[1]==DESK_HELLO) {
      /* A new private channel has no unread packets from the old shell. */
      in_head=in_tail=0;
      desk_v3_message(&incoming[in_tail++],DESK_V3_SHELL_READY,0,0,0,0);
      return 0;
    }
    if (outgoing_count > outgoing_peak) outgoing_peak = outgoing_count;
    if (desk_reply_hook)
      desk_reply_hook(sent, 0);
    if(sent->data[1]==DESK_INPUT_SETTINGS) {
      UINT key=desk_get32(sent->data+16),value=desk_get32(sent->data+20),flags=desk_get32(sent->data+24);
      if(key && key<=DESK_INPUT_VALUES && !(flags&DESK_INPUT_THREAD_LAYOUT)) {
        unsigned count=1+(sent->length-28)/4;
        for(unsigned k=0;k<count;k++) {
          UINT v=k ? desk_get32(sent->data+24+k*4) : value;
          if(key==DESK_INPUT_STICKY || key==DESK_INPUT_FILTER || key==DESK_INPUT_ACCESS_TOGGLE || key==DESK_INPUT_MOUSE_KEYS) {if(!k)v|=2;}
          shared_input[key+k-1]=v;if(flags&1)saved_input[key+k-1]=v;
        }
      }
      if(!++appearance_fixture_serial)++appearance_fixture_serial;
      for(UINT part=0;part<(use_appearance_snapshot ? DESK_APPEARANCE_PARTS : 1u);part++) {
        CHECK(in_tail-in_head<256);
        struct ciuki_message *state=&incoming[in_tail++%256];
        UINT snapshot_values=use_appearance_snapshot ? DESK_INPUT_V2_VALUES : DESK_INPUT_VALUES;
        desk_v3_message(state,DESK_INPUT_STATE,snapshot_values*4+8+(use_appearance_snapshot ? 8+DESK_APPEARANCE_PART_BYTES : 0),desk_get32(sent->data+4),desk_get32(sent->data+8),desk_get32(sent->data+12));
        for(UINT k=0;k<snapshot_values;k++)desk_put32(state->data+16+k*4,shared_input[k]);
        if(flags&DESK_INPUT_THREAD_LAYOUT)desk_put32(state->data+16,value);
        desk_put32(state->data+16+snapshot_values*4,key);
        desk_put32(state->data+20+snapshot_values*4,flags|(use_appearance_snapshot && snapshot_skin_caption ? DESK_INPUT_SKIN_CAPTION : 0));
        if(use_appearance_snapshot) {
          UINT at=24+snapshot_values*4;
          desk_put32(state->data+at,appearance_fixture_serial);desk_put32(state->data+at+4,part);
          for(UINT k=0;k<DESK_APPEARANCE_PART_BYTES;k++) {
            uint32_t byte=0;CHECK(ap_unhex(snapshot_appearance+2*(part*DESK_APPEARANCE_PART_BYTES+k),2,&byte));
            state->data[at+8+k]=(uint8_t)byte;
          }
        }
      }
    }
    if (sent->data[1]==DESK_V3_FOREGROUND) {
      fg_fixture_requests++;
      for (UINT k=0;k<4;k++) fg_fixture_last[k]=desk_get32(sent->data+16+4*k);
      if (!fg_fixture_error && fg_fixture_last[0]==4) fg_fixture_timeout=fg_fixture_last[1];
      if (!fg_fixture_error && fg_fixture_last[0]==5) fg_fixture_flash=fg_fixture_last[1];
      if (fg_fixture_last[0]==DESK_FG_MAY) may_fixture_requests++;
      if (fg_fixture_last[0]==8) {
        if (fg_fixture_last[1]) fg_fixture_menu_enters++, fg_fixture_menu_hwnd=fg_fixture_last[3];
        else fg_fixture_menu_leaves++;
      }
      if (desk_get32(sent->data+4)) {
        CHECK(in_tail-in_head<256);
        struct ciuki_message *state=&incoming[in_tail++%256];
        desk_v3_message(state,DESK_V3_FOREGROUND,12,desk_get32(sent->data+4),0,0);
        desk_put32(state->data+16,fg_fixture_timeout); desk_put32(state->data+20,fg_fixture_flash); desk_put32(state->data+24,0);
      }
    }
    if (sent->data[1]==DESK_V3_THREAD_INPUT && wg_input_server) {
      wg_input_requests++;   /* fx-q3fps30: round trips to the desktop */
      struct ciuki_user_input q;memcpy(&q,sent->data+16,sizeof(q));
      wg_input_error=desk_ti_request(wg_input_server,ui_kernel_pid(),ui_kernel_tid(),ui_kernel_pid(),&q);
      if(!wg_input_error && q.action!=CIUKI_USER_INPUT_REMOVE) {
        CHECK(in_tail-in_head<256);struct ciuki_message *state=&incoming[in_tail++%256];
        desk_v3_message(state,DESK_V3_THREAD_INPUT,sizeof(q),desk_get32(sent->data+4),0,0);
        memcpy(state->data+16,&q,sizeof(q));
      }
      if(!wg_input_error && (q.action==CIUKI_USER_INPUT_SET || q.action==CIUKI_USER_INPUT_ATTACH || q.action==CIUKI_USER_INPUT_DETACH || q.action==CIUKI_USER_INPUT_REMOVE))for(UINT k=0;k<CIUKI_THREAD_MAX;k++)if(wg_input_server->queue[k].state.tid) {
        struct ciuki_user_input state=wg_input_server->queue[k].state;
        state.action=CIUKI_USER_INPUT_GET;state.peer_tid=0;
        state.mask=desk_ti_private(wg_input_server,k) ? CIUKI_USER_INPUT_PRIVATE : 0;   /* as client.c thread_input_publish */
        CHECK(in_tail-in_head<256);struct ciuki_message *notification=&incoming[in_tail++%256];
        desk_v3_message(notification,DESK_V3_THREAD_INPUT,sizeof(state),0,0,0);
        memcpy(notification->data+16,&state,sizeof(state));
      }
    }
    if (sent->data[1]==DESK_APPEARANCE_SPI) {
      struct desk_packet parsed; struct ap_spi q;
      CHECK(desk_parse(sent,1,0,&parsed) && ap_spi_decode(&q,sent->data+16,sent->length-16));
      spi_fixture_requests++; memcpy(spi_fixture_last,sent->data+16,AP_SPI_BYTES);
      struct appearance record;
      if (!spi_fixture_error && use_appearance_snapshot && ap_decode(&record,snapshot_appearance)) {
        struct appearance before=record;
        CHECK(!ap_spi_apply(&record,&before,0,&q));
        if (memcmp(&record,&before,sizeof(record))) {
          ap_encode(&record,snapshot_appearance);
          if(!++appearance_fixture_serial)++appearance_fixture_serial;
          for(UINT part=0;part<DESK_APPEARANCE_PARTS;part++) {
            CHECK(in_tail-in_head<256);
            struct ciuki_message *state=&incoming[in_tail++%256];
            desk_v3_message(state,DESK_INPUT_STATE,DESK_INPUT_V2_VALUES*4+8+8+DESK_APPEARANCE_PART_BYTES,0,0,0);
            for(UINT k=0;k<DESK_INPUT_V2_VALUES;k++)desk_put32(state->data+16+k*4,shared_input[k]);
            desk_put32(state->data+20+DESK_INPUT_V2_VALUES*4,snapshot_skin_caption ? DESK_INPUT_SKIN_CAPTION : 0);
            UINT at=24+DESK_INPUT_V2_VALUES*4;
            desk_put32(state->data+at,appearance_fixture_serial);desk_put32(state->data+at+4,part);
            for(UINT k=0;k<DESK_APPEARANCE_PART_BYTES;k++) {
              uint32_t byte=0;CHECK(ap_unhex(snapshot_appearance+2*(part*DESK_APPEARANCE_PART_BYTES+k),2,&byte));
              state->data[at+8+k]=(uint8_t)byte;
            }
          }
        }
      }
    }
    if (sent->data[1]==DESK_V3_WARP && desk_get32(sent->data+4) && sent->data[1]!=reject_opcode) {
      struct u32_window *target=0;
      for (UINT i=0;i<U32_WINDOWS;i++)
        if (u32_windows[i].handle && u32_windows[i].wire==desk_get32(sent->data+8) &&
            u32_windows[i].generation==desk_get32(sent->data+12)) target=&u32_windows[i];
      if (target) {   /* the new position in screen units: the client origin and the logical client point */
        POINT o=u32_origin(target);
        CHECK(in_tail-in_head<256);
        incoming[in_tail++%256]=fixture_window_at(desk_get32(sent->data+4),o.x+(int32_t)desk_get32(sent->data+16),
                                                  o.y+(int32_t)desk_get32(sent->data+20),0);
        warp_answers++;
      }
    }
    if (sent->data[1]==DESK_V3_WINDOW_AT) {
      window_at_requests++;
      CHECK(sent->length==DESK_V3_HEADER+8 || sent->length==DESK_V3_HEADER+12);   /* protocol.h; round 7: 12 */
      window_at_last_below=sent->length==DESK_V3_HEADER+12 ? desk_get32(sent->data+24) : 0;
      if (window_at_last_below) window_at_below++;
      struct ciuki_message answer=fixture_window_at(desk_get32(sent->data+4),(int32_t)desk_get32(sent->data+16),
                                                    (int32_t)desk_get32(sent->data+20),window_at_last_below);
      if (window_at_hold) {   /* fx-wormsmouse round 4: answered later (window_at_release) */
        window_at_hold--;
        CHECK(window_at_held+2<=8);
        window_at_pending[window_at_held++]=answer;
        struct ciuki_message *result=&window_at_pending[window_at_held++];
        desk_v3_message(result,DESK_V3_RESULT,8,desk_get32(sent->data+4),0,0);
        desk_put32(result->data+16,DESK_V3_WINDOW_AT); desk_put32(result->data+20,0);
        return 0;
      }
      CHECK(in_tail-in_head<256);
      incoming[in_tail++%256]=answer;
    }
    if (sent->data[1]==DESK_V3_CLIPBOARD) { fixture_clipboard(sent); return 0; }
    BOOL carrier_invalid=0;
    if (sent->data[1]==DESK_V3_LEASE && desk_get32(sent->data+16)==DESK_V3_LEASE_CARRIER) {
      struct u32_window *carrier=0;
      for (UINT i=0;i<U32_WINDOWS;i++)
        if (u32_windows[i].wire==desk_get32(sent->data+8) &&
            u32_windows[i].generation==desk_get32(sent->data+12)) carrier=&u32_windows[i];
      CHECK(carrier);
      /* Use the desktop's actual style admission, not an unconditional
       * fake grant which concealed the captionless CDS regression. */
      carrier_invalid=!desk_v3_lease_carrier_valid(u32_style(carrier),!!u32_wire_owner(carrier));
    }
    int lease_error=0;
    if(sent->data[1]==DESK_V3_LEASE) {
      BOOL grant=desk_get32(sent->data+16)!=0 && desk_get32(sent->data+16)!=DESK_V3_LEASE_RESTORE;
      lease_error=lease_eio ? -5 : 0;
      if(grant && lease_refuse_w && desk_get32(sent->data+20)==lease_refuse_w) lease_error=-5;
      if(grant && lease_retry_count) {
        lease_retry_count--;lease_error=lease_retry_error;
        /* A BUSY prepare retry belongs to the current foreground window.
         * Ordinary fixture activations have no compositor focus event. */
        if(lease_error==-16 && !lease_busy_other)for(UINT i=0;i<U32_WINDOWS;i++)
          if(u32_windows[i].wire==desk_get32(sent->data+8))u32_foreground=u32_windows[i].handle;
      }
      if(!grant && lease_release_retries) {lease_release_retries--;lease_error=-110;}
      if(lease_hold_ms) {lease_hold_until=GetTickCount()+lease_hold_ms;lease_hold_ms=0;}
    }
#ifdef MODESEAM_CHAIN
    if(sent->data[1]==DESK_V3_LEASE && seam_chain_active){
      uint32_t words[18];
      lease_error=modeseam_chain_request(desk_get32(sent->data+16),desk_get32(sent->data+20),
          desk_get32(sent->data+24),desk_get32(sent->data+28),words);
      if(words[0]){
        CHECK(in_tail-in_head<256);
        struct ciuki_message *m=&incoming[in_tail++ % 256];
        desk_v3_message(m,DESK_V3_LEASE_EVENT,72,0,desk_get32(sent->data+8),desk_get32(sent->data+12));
        for(UINT i=0;i<18;i++)desk_put32(m->data+16+4*i,words[i]);
      }
    }
#endif
    if (sent->data[1] == DESK_V3_LEASE && desk_get32(sent->data+16)!=DESK_V3_LEASE_BORROW &&
        sent->data[1] != reject_opcode && !lease_error && !carrier_invalid
#ifdef MODESEAM_CHAIN
        && !seam_chain_active
#endif
        ) {
      DWORD flags = desk_get32(sent->data + 16);
      if (flags==DESK_V3_LEASE_RESTORE) flags=0;
      /* Production desktop lease_request retires the previous HWND when
       * this process replaces its tuple through another window. Previously
       * an intermediate release hid this missing fixture event. */
      if (flags) for (UINT i=0;i<u32_window_end;i++) {
        struct u32_window *old=&u32_windows[i];
        if (old->handle && old->wire!=desk_get32(sent->data+8) && old->lease.active &&
            !old->lease_carrier && old->lease.token==lease_token && old->lease.generation==lease_generation)
          lease_event(old->wire,old->generation,3,old->lease_w,old->lease_h,old->lease_bpp);
      }
      lease_event(desk_get32(sent->data + 8), desk_get32(sent->data + 12),
                  flags ? 1 : 3, flags ? desk_get32(sent->data + 20) : 320,
                  flags ? desk_get32(sent->data + 24) : 200,
                  flags ? desk_get32(sent->data + 28) : 8);
    }
    if (deactivate_silent && sent->data[1] == DESK_V3_ACTIVATE && !desk_get32(sent->data + 16) &&
        !deactivate_token) {
      deactivate_held++; deactivate_token = desk_get32(sent->data + 4);
      deactivate_wire = desk_get32(sent->data + 8); deactivate_generation = desk_get32(sent->data + 12);
      deactivate_since = GetTickCount();
      return 0;
    }
    if (sent->data[0] == 3 && desk_get32(sent->data + 4)) {
      CHECK(in_tail - in_head < 256);
      struct ciuki_message *reply = &incoming[in_tail++ % 256];
      desk_v3_message(reply, DESK_V3_RESULT, 8, desk_get32(sent->data + 4),
                      desk_get32(sent->data + 8), desk_get32(sent->data + 12));
      desk_put32(reply->data + 16, sent->data[1]);
      DWORD flash_previous=flash_fixture_previous;
      if (sent->data[1]==DESK_V3_FLASH && sent->length==DESK_V3_HEADER+8)
        for (UINT k=0;k<U32_WINDOWS;k++)
          if (u32_windows[k].handle && u32_windows[k].wire==desk_get32(sent->data+8) &&
              u32_windows[k].generation==desk_get32(sent->data+12))
            flash_previous=(u32_foreground==u32_windows[k].handle)!=!!u32_windows[k].flash;
      desk_put32(reply->data + 20,
                 carrier_invalid ? (DWORD)-22 :
                 sent->data[1] == DESK_V3_FLASH ? flash_previous :
                 sent->data[1] == DESK_V3_THREAD_INPUT && wg_input_server ? (DWORD)wg_input_error :
                 sent->data[1] == DESK_V3_LEASE && lease_error ? (DWORD)lease_error :
                 sent->data[1] == DESK_V3_FOREGROUND && fg_fixture_error ? (DWORD)fg_fixture_error :
                 sent->data[1] == DESK_V3_FOREGROUND && desk_get32(sent->data + 16) == DESK_FG_MAY &&
                         activate_fixture_error && !may_fixture_race ? (DWORD)activate_fixture_error :
                 sent->data[1] == DESK_APPEARANCE_SPI && spi_fixture_error ? (DWORD)spi_fixture_error :
                 sent->data[1] == DESK_V3_ACTIVATE && activate_fixture_error && desk_get32(sent->data + 16) ?
                     (DWORD)activate_fixture_error :
                 sent->data[1] == reject_opcode ? (DWORD)-12 : 0);
      if (sent->data[1] == reject_opcode)
        reject_opcode = 0;
      else if (sent->data[1] == DESK_LAUNCH && !strncmp((const char *)sent->data + 20, "ciukiabout:", 11)) {
        about_requests++;
        if (about_never) { about_drop_after = 4; about_token = 0; }
        else if (!about_close_after) {
          CHECK(in_tail - in_head < 256);
          desk_v3_message(&incoming[in_tail++ % 256], DESK_V3_ABOUT_CLOSED, 0, desk_get32(sent->data + 4), 0, 0);
          about_closes++;
        } else {
          about_token = desk_get32(sent->data + 4);
          about_polls_left = about_close_after;
        }
      }
    }
    if (desk_reply_hook)
      desk_reply_hook(sent, 1);
    return 0;
  }
  if (call == CIUKI_SYS_CHANNEL_RECV) {
    if(lease_hold_until && (int32_t)(GetTickCount()-lease_hold_until)<0)return (DWORD)-11;
    if (deactivate_token && GetTickCount() - deactivate_since >= deactivate_late_ms) {
      CHECK(in_tail - in_head < 256);
      struct ciuki_message *late = &incoming[in_tail++ % 256];
      desk_v3_message(late, DESK_V3_RESULT, 8, deactivate_token, deactivate_wire, deactivate_generation);
      desk_put32(late->data + 16, DESK_V3_ACTIVATE); desk_put32(late->data + 20, 0);
      deactivate_token = 0;
    }
    lease_hold_until=0;
    if (in_head == in_tail && about_drop_after && !--about_drop_after)
      u32_desktop.disconnected = 1;
    if (in_head == in_tail && about_token && !--about_polls_left) {
      desk_v3_message(&incoming[in_tail++ % 256], DESK_V3_ABOUT_CLOSED, 0, about_token, 0, 0);
      about_token = 0;
      about_closes++;
    }
    if (in_head == in_tail)
      return (DWORD)-11;
    *(struct ciuki_message *)(uintptr_t)b = incoming[in_head++ % 256];
    return 1;
  }
  if (call == CIUKI_SYS_SURFACE_INFO) {
    for (UINT i = 0; i < HARNESS_SURFACES; i++)
      if (surfaces[i].fd == (int)a) {
        struct u32_surface *s = &surfaces[i].s;
        *(struct ciuki_surface_info *)(uintptr_t)b =
            (struct ciuki_surface_info){sizeof(struct ciuki_surface_info),
                                        s->width,
                                        s->height,
                                        s->pitch,
                                        1,
                                        (s->pitch * s->height + 4095) & ~4095u};
        return 0;
      }
    return (DWORD)-9;
  }
  if (call == CIUKI_SYS_SURFACE_MAP) {
    for (UINT i=0;i<HARNESS_SURFACES;i++) if (surfaces[i].fd==(int)a) return U32_PTR(surfaces[i].s.pixels);
    return (DWORD)-9;
  }
  if (call == CIUKI_SYS_MUNMAP) return 0;
  if (call == CIUKI_SYS_W32 && host_modules) {
    struct ciuki_w32_display_args *r = (void *)(uintptr_t)a;
    if (r->header.operation != W32_DISPLAY)
      return (DWORD)-38;
    /* fx-hlfix: the kernel's own w32_record_validate (records.c, linked
     * through kernel_bridge.c) runs before dispatch, as in w32_syscall. */
    if (w32_record_validate(r, sizeof(*r), 1)) {
      __atomic_add_fetch(&frames_invalid, 1, __ATOMIC_SEQ_CST);
      return (DWORD)-22;
    }
    if (r->action == W32_DISPLAY_FRAME)
      __atomic_add_fetch(&frame_calls, 1, __ATOMIC_SEQ_CST);
    if (r->action == W32_DISPLAY_FRAME && frame_inject_count) {
      frame_inject_count--;
      r->error = frame_inject_error;
      __atomic_add_fetch(&frames_refused, 1, __ATOMIC_SEQ_CST);
      return 0;
    }
    /* display_present.c frame_damage: EINVAL outside the leased surface. */
    if (r->action == W32_DISPLAY_FRAME && r->count &&
        ((r->first & 0xffffu) + (r->count & 0xffffu) > lease_surface_w ||
         (r->first >> 16) + (r->count >> 16) > lease_surface_h)) {
      r->error = 22;
      __atomic_add_fetch(&frames_refused, 1, __ATOMIC_SEQ_CST);
      return 0;
    }
    /* The kernel admits only the current holder's token and generation. */
    if (r->token != lease_token || r->generation != lease_generation) {
      r->error = 1;
      __atomic_add_fetch(&frames_refused, 1, __ATOMIC_SEQ_CST);
      return 0;
    }
    if (resident_model_enabled && resident_model_composing && r->action==W32_DISPLAY_FRAME) {
      r->error = 11; /* fx-hlblack2: the desktop composes (admission) */
      resident_model_refused++;
      return 0;
    }
    if (r->action==W32_DISPLAY_SURFACE && resident_model_enabled) {
      r->error=resident_model_call((void *)(uintptr_t)r->address);
      r->result=!r->error;
      return 0;
    }
    if (r->action == W32_DISPLAY_FRAME) {
      frame_token = r->token;
      frame_generation = r->generation;
      frame_first = r->first;
      frame_count = r->count;
      frame_address = r->address;
      gm_scanout_frame(r);
      if(fslife_client_frame && r->address && fslife_pitch)
        fslife_client_frame((void *)(uintptr_t)r->address,lease_surface_w,lease_surface_h,fslife_pitch,fslife_bpp);
      __atomic_add_fetch(&frames_seen, 1, __ATOMIC_SEQ_CST);
      if (frame_during) {
        void (*during)(void) = frame_during;
        frame_during = 0;
        during();
      }
    }
    if(r->action==W32_DISPLAY_PALETTE && fslife_client_palette && r->address)
      fslife_client_palette((void *)(uintptr_t)r->address,r->first,r->count);
    /* fx-wormsmatch round 2: display_present.c answers PALETTE with
     * W32_DISPLAY_PALETTE_SHOWN on an indexed scanout (an INDEX8 lease on
     * an 8-bpp mode, the T23's mode 257); this fixture's lease converts
     * (800x600x32) unless lease_indexed says otherwise. */
    r->result = r->action == W32_DISPLAY_PALETTE && lease_indexed ? W32_DISPLAY_PALETTE_SHOWN : 1;
    return 0;
  }
  if (call == CIUKI_SYS_CLOCK_GETTIME && host_modules) {
    uint64_t ns = __atomic_add_fetch(&fake_ns, 20000000ull, __ATOMIC_SEQ_CST);
    struct ciuki_timespec *t = (void *)(uintptr_t)b;
    t->tv_sec = (int64_t)(ns / 1000000000ull);
    t->tv_nsec = (int32_t)(ns % 1000000000ull);
    return 0;
  }
  if (call == CIUKI_SYS_DISPLAY && host_modules && (a == CIUKI_DISPLAY_QUERY || a == CIUKI_DISPLAY_REGISTRY_QUERY)) {
    struct ciuki_display_info *info = (void *)(uintptr_t)b;
    CHECK(info->version==CIUKI_DISPLAY_VERSION && info->size==sizeof(*info));
    *info = (struct ciuki_display_info){.version = CIUKI_DISPLAY_VERSION,
                                        .size = sizeof(*info),
                                        .width = 800,
                                        .height = 600,
                                        .bpp = 32,
                                        .pitch = 3200,
                                        .vram_bytes = 8u << 20,
                                        .mode_count = 2};
    info->modes[0] = (struct ciuki_display_mode){1, 640, 480, 32, 2560, 1, 0};
    info->modes[1] = (struct ciuki_display_mode){2, 800, 600, 32, 3200, 1, 1};
    extern int modeseam_inventory;
    extern DWORD modeseam_registry[3];
    if(modeseam_inventory){info->mode_count=3;info->modes[2]=(struct ciuki_display_mode){3,1024,768,16,2048,1,0};}
    if (a==CIUKI_DISPLAY_REGISTRY_QUERY && modeseam_registry[0]) {
      info->width=modeseam_registry[0];info->height=modeseam_registry[1];info->bpp=modeseam_registry[2];
      info->pitch=info->width*(info->bpp/8);
    }
    if (a==CIUKI_DISPLAY_QUERY && display_override[0]) { /* fx-wormsplay: the mode the kernel has set (a desktop or a lease) */
      info->width = display_override[0];
      info->height = display_override[1];
      info->bpp = display_override[2];
      info->pitch = display_override[0] * (display_override[2] / 8);
      info->modes[1] = (struct ciuki_display_mode){2, info->width, info->height, info->bpp,
          info->pitch, CIUKI_DISPLAY_MODE_LINEAR | (display_rgb555 ? CIUKI_DISPLAY_MODE_X1R5G5B5 : 0), 1};
    }
    if (edid_display_inventory) {
      info->mode_count=40;info->width=1366;info->height=768;info->pitch=5464;
      for (UINT i=2;i<40;i++)
        info->modes[i]=(struct ciuki_display_mode){0x100+i,1024,768,32,4096,1,0};
      info->modes[39]=(struct ciuki_display_mode){0x160,1366,768,32,5464,1,1};
      if (edid_display_inventory==2) {
        info->bpp=8;info->pitch=1366;info->mode_count=1;
        info->modes[0]=(struct ciuki_display_mode){0x160,1366,768,8,1366,1,1};
      }
    }
    info->pci_vendor = display_identity.vendor;
    info->pci_device = display_identity.device;
    info->pci_class = display_identity.cls;
    memcpy(info->product, display_identity.product, sizeof(info->product));
    return 0;
  }
  if (call == CIUKI_SYS_CLOSE) {
    for (UINT i=0;i<HARNESS_SURFACES;i++) if (surfaces[i].fd==(int)a && clip_temp[i]) { clip_temp[i]=0; drop(&surfaces[i].s); }
    return 0;
  }
  if (call == CIUKI_SYS_SLEEP_MS) {
    ui_kernel_pause(a);
    return 0;
  }
  /* fx-ddrawtop: DirectDraw's band record reaches the trace (other debug
   * lines stay unsupported here, as before). */
  if (call == CIUKI_SYS_DEBUG_WRITE && a && b < 240 && !strncmp((const char *)(uintptr_t)a, "[ddraw] exclusive-band ", 23)) {
    printf("%.*s\n", (int)b, (const char *)(uintptr_t)a);
    return 0;
  }
  return (DWORD)-38;
}
struct test_dc {
  struct u32_surface surface;
  POINT origin;
  RECT clip[64], excluded[128], touched[64];
  UINT clips, excludes, count;
};
static UINT gdi_acquires; /* fx-q3load: device contexts USER asked the graphics layer for */
static HDC acquire(const struct u32_surface *s, POINT o, const RECT *r, UINT n,
                   const RECT *ex, UINT en) {
  struct test_dc *dc = HeapAlloc((HANDLE)1, 8, sizeof(*dc));
  CHECK(dc);
  gdi_acquires++;
  dc->surface = *s;
  dc->origin = o;
  dc->clips = n;
  dc->excludes = en;
  memcpy(dc->clip, r, n * sizeof(*r));
  memcpy(dc->excluded, ex, en * sizeof(*ex));
  return dc;
}
static UINT release(HDC h, RECT *r, UINT cap) {
  struct test_dc *dc = h;
  CHECK(dc->count <= cap);
  UINT n = dc->count;
  memcpy(r, dc->touched, n * sizeof(*r));
  HeapFree((HANDLE)1, 0, dc);
  return n;
}
static BOOL fill(HDC h, const RECT *rect, HBRUSH brush) {
  (void)brush;
  struct test_dc *dc = h;
  RECT r = *rect;
  OffsetRect(&r, dc->origin.x, dc->origin.y);
  for (UINT i = 0; i < dc->clips; i++) {
    RECT hit;
    if (!IntersectRect(&hit, &r, &dc->clip[i]))
      continue;
    for (int y = hit.top; y < hit.bottom; y++)
      for (int x = hit.left; x < hit.right; x++) {
        BOOL excluded = 0;
        for (UINT e = 0; e < dc->excludes; e++)
          if (PtInRect(&dc->excluded[e], (POINT){x, y}))
            excluded = 1;
        if (!excluded)
          w32_put32((uint8_t *)dc->surface.pixels + y * dc->surface.pitch +
                        x * 4,
                    0x00aabbcc);
      }
    CHECK(dc->count < 64);
    dc->touched[dc->count++] = hit;
  }
  return 1;
}
/* q3exec4 review: the v3 tail replaces a busy DC's visible region. */
static BOOL visible(HDC h, const RECT *r, UINT n) {
  struct test_dc *dc = h;
  CHECK(n <= 64);
  dc->clips = n;
  if (n)
    memcpy(dc->clip, r, n * sizeof(*r));
  return 1;
}
/* fx-wormsauto: the v4 tail moves a held DC to its window's new surface. */
static UINT retargets;
static BOOL retarget(HDC h, const struct u32_surface *s) {
  struct test_dc *dc = h;
  dc->surface = *s;
  retargets++;
  return 1;
}
static struct u32_gdi test_gdi = {
    .version = 4, .acquire = acquire, .release = release, .fill = fill,
    .visible = visible, .retarget = retarget};
static HWND windows[3], child;
static struct {
  HWND h;
  UINT m;
  WPARAM wp;
  LPARAM lp;
} trace[2048];
static UINT traces;
static int nesting;
static int minmax_set;
static int keep_on_close; /* G3: WM_CLOSE answered by a cancelled "Save changes?" */
static int ignore_sc_close; /* T23 c42f556e: the Quake III installer background ignores SC_CLOSE */
static unsigned g5_render_count,g5_all_count;
static UINT g5_silent_format, g5_silent_renders;   /* fx-explorerperf round 5 */
static HWND g5_all_window;
static HANDLE g5b_bitmap;
static HANDLE g5b_metafile;
static unsigned g5b_metafile_format,g5b_metafile_renders;
static unsigned g5b_bitmap_renders,g5b_display_paints,g5b_display_sizes,g5b_display_scrolls,g5b_locale_renders;
static unsigned g5b_locale_value=0x409;
static BOOL g5b_display;

static void (*quake_hook)(HWND h, UINT m);
/* fx-aboutui round 4: a message posted before ShellAbout is dispatched by its wait loop; the owner is disabled then. */
#define ABOUT_PROBE (0x8000u + 0x2b)   /* WM_APP + 0x2b */
static UINT about_probes, about_probe_disabled, about_probe_polls;
static LRESULT W32API procedure(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  if (m==ABOUT_PROBE) { about_probes++; about_probe_polls=about_polls_left; about_probe_disabled+=!IsWindowEnabled(h); return 0; }
  if (quake_hook && (m==WM_KEYDOWN || m==WM_KEYUP || m==WM_CHAR || m==WM_SIZE)) quake_hook(h,m);
  if (m==WM_RENDERFORMAT && wp==CF_LOCALE) {
    HANDLE locale=GlobalAlloc(2,4); CHECK(locale); w32_put32(GlobalLock(locale),g5b_locale_value);
    CHECK(SetClipboardData(CF_LOCALE,locale)==locale); g5b_locale_renders++; return 0;
  }
  if (m==WM_RENDERFORMAT && wp==CF_BITMAP && g5b_bitmap) {
    CHECK(SetClipboardData(CF_BITMAP,g5b_bitmap)==g5b_bitmap); g5b_bitmap_renders++; return 0;
  }
  if (m==WM_RENDERFORMAT && wp==g5b_metafile_format && g5b_metafile) {
    CHECK(SetClipboardData((UINT)wp,g5b_metafile)==g5b_metafile);g5b_metafile_renders++;return 0;
  }
  if (g5b_display) {
    if (m==WM_ASKCBFORMATNAME) { CHECK(wp>=10); memcpy((void *)lp,"G5b owner",10); return 0; }
    if (m==WM_SIZECLIPBOARD) { CHECK(GlobalSize((HANDLE)lp)==sizeof(RECT)); g5b_display_sizes++; return 0; }
    if (m==WM_VSCROLLCLIPBOARD || m==WM_HSCROLLCLIPBOARD) { g5b_display_scrolls++; return 0; }
    if (m==WM_PAINTCLIPBOARD) {
      PAINTSTRUCT *p=GlobalLock((HANDLE)lp); CHECK(p && p->hdc);
      CHECK(FillRect(p->hdc,&p->rcPaint,(HBRUSH)6)); GlobalUnlock((HANDLE)lp); g5b_display_paints++; return 0;
    }
  }
  if (m==WM_RENDERALLFORMATS && h==g5_all_window) {
    CHECK(OpenClipboard(h));
    CHECK(GetClipboardOwner()==h);
    HANDLE text=GlobalAlloc(2,5); CHECK(text); memcpy(GlobalLock(text),"all!",5);
    CHECK(SetClipboardData(CF_TEXT,text)==text); CHECK(CloseClipboard()); g5_all_count++; return 0;
  }
  if (m==0x305 && g5_silent_format && wp==g5_silent_format) { g5_silent_renders++; return 0; }   /* round 5: renders nothing */
  if (m==0x305) {
    HANDLE text=GlobalAlloc(2,6); CHECK(text); memcpy(GlobalLock(text),"later",6);
    CHECK(SetClipboardData((UINT)wp,text)==text); g5_render_count++; return 0;
  }
  CHECK(traces < 2048);
  trace[traces].h = h;
  trace[traces].m = m;
  trace[traces].wp = wp;
  trace[traces++].lp = lp;
  if (m == WM_CLOSE && keep_on_close)
    return 0;
  if (m == WM_SYSCOMMAND && (wp & 0xfff0) == SC_CLOSE && ignore_sc_close)
    return 0;
  if (m == WM_USER + 1) {
    CHECK(InSendMessage());
    CHECK(SendMessageA(windows[0], WM_USER + 2, 0, 0) == 22);
    return 11;
  }
  if (m == WM_USER + 2) {
    CHECK(InSendMessage());
    return 22;
  }
  if (m == WM_USER + 3) {
    CHECK(ReplyMessage(33));
    CHECK(!ReplyMessage(44));
    return 55;
  }
  if (m == WM_USER + 7)
    return 0x103;
  if (m == WM_USER + 8)
    return 0x10000;
  if (m == WM_COPYDATA) {
    const COPYDATASTRUCT *c = (void *)lp;
    CHECK(c->dwData == 7 && c->cbData == 3 && !memcmp(c->lpData, "hi", 3));
    return 66;
  }
  if (m == WM_GETMINMAXINFO && minmax_set) {
    MINMAXINFO *info = (MINMAXINFO *)lp;
    info->ptMinTrackSize = (POINT){200, 100};
    info->ptMaxTrackSize = (POINT){500, 400};
    return 0;
  }
  if (m == WM_PAINT) {
    PAINTSTRUCT ps;
    CHECK(BeginPaint(h, &ps));
    RECT r;
    GetClientRect(h, &r);
    CHECK(real_gdi ? FillRect(ps.hdc, &r, (HBRUSH)1) : fill(ps.hdc, &r, (HBRUSH)1));
    CHECK(EndPaint(h, &ps));
    return 0;
  }
  return DefWindowProcA(h, m, wp, lp);
}
static UINT peer = 1;
static void schedule_peer(void) {
  if (nesting > 4)
    return;
  nesting++;
  unsigned before = ui_kernel_current();
  ui_kernel_switch(before == peer ? 0 : peer);
  MSG m;
  PeekMessageA(&m, 0, 0, 0, QS_SENDMESSAGE << 16);
  ui_kernel_switch(before);
  nesting--;
}
/* fx-wormsmouse round 4: the held DESK_V3_WINDOW_AT answers and RESULTs, in the order asked. */
static void window_at_release(void) {
  for (UINT k = 0; k < window_at_held; k++) {
    CHECK(in_tail - in_head < 256);
    incoming[in_tail++ % 256] = window_at_pending[k];
  }
  window_at_held = 0;
}
static void event(struct u32_window *w, UINT op, const UINT *values,
                  UINT count) {
  CHECK(in_tail - in_head < 256);
  struct ciuki_message *m = &incoming[in_tail++ % 256];
  desk_v3_message(m, op, count * 4, 0, w->wire, w->generation);
  for (UINT i = 0; i < count; i++)
    desk_put32(m->data + 16 + i * 4, values[i]);
}
/* fx-hlperf: the desktop's answer to an accepted DESK_V3_POINTER before its
 * RESULT (client.c: desk_v3_pointer_release sends POINTER_STATE 0 to the
 * window that held the pointer, then the new flags). pointer_release_after:
 * the desktop also releases the pointer right after the RESULT (a focus
 * change), read by the same drain. */
static BOOL pointer_release_after;
static void pointer_state_echo(const struct ciuki_message *sent, BOOL after_result) {
  if (sent->data[0] != 3 || sent->data[1] != DESK_V3_POINTER) return;
  if (after_result) {
    if (!pointer_release_after) return;
    CHECK(in_tail - in_head < 256);
    struct ciuki_message *m = &incoming[in_tail++ % 256];
    desk_v3_message(m, DESK_V3_POINTER_STATE, 4, 0, desk_get32(sent->data + 8), desk_get32(sent->data + 12));
    desk_put32(m->data + 16, 0);
    return;
  }
  if (reject_opcode == DESK_V3_POINTER) return;   /* a refused request changes nothing */
  for (UINT k = 0; k < 2; k++) {
    CHECK(in_tail - in_head < 256);
    struct ciuki_message *m = &incoming[in_tail++ % 256];
    desk_v3_message(m, DESK_V3_POINTER_STATE, 4, 0, desk_get32(sent->data + 8), desk_get32(sent->data + 12));
    desk_put32(m->data + 16, k ? desk_get32(sent->data + 16) : 0);
  }
}
static void lease_race_press(void) {
  UINT data[10] = {0, 0, 0, CIUKI_INPUT_BUTTON, 0, 0, 1, 1, 0, 0};
  event(u32_window(u32_capture), DESK_BUTTON, data, 10);
}
static void input_event(struct u32_window *w, UINT type, UINT code,
                        UINT value) {
  UINT data[10] = {0, 0, 0, type, 0, 0, code, value, 0, 0};
  event(w, DESK_KEY, data, 10);
}
/* fx-inst-win16: the operator's "defaults" action (h1_game.c
 * "defaults=IDLE_MS,MAX"): Enter (key down, TEXT CR, key up) for a window,
 * so a dialog of an original installer takes its default button. */
void ui_fixture_input(HWND window, UINT scancode, UINT ch);
void ui_fixture_enter(HWND window) { ui_fixture_input(window, 28, '\r'); }
/* A key (SET 1 scancode, 0 for none) and its character (0 for none) for the
 * topmost enabled window: a typed letter is a character alone. */
void ui_fixture_input(HWND window, UINT scancode, UINT ch) {
  struct u32_window *w = window ? u32_window(window) : 0;
  /* No window named: the topmost visible enabled top-level window. */
  for (UINT i = 0; !window && i < U32_WINDOWS; i++) {
    struct u32_window *c = &u32_windows[i];
    if (c->handle && !c->parent && (c->style & 0x10000000u) && !(c->style & 0x08000000u) && (!w || c->z > w->z))
      w = c;
  }
  if (!w || in_tail - in_head > 250) return;
  if (scancode) input_event(w, CIUKI_INPUT_KEY, scancode, 1);
  if (ch) input_event(w, CIUKI_INPUT_TEXT, ch, 0);
  if (scancode) input_event(w, CIUKI_INPUT_KEY, scancode, 0);
}
/* fx-bksp: one key with its TEXT in the shape the transport delivers it:
 * text >= 0 sends that code (0 is what the desktop's layout pass sent for
 * Backspace before fx-bksp), text < 0 sends none. */
void ui_fixture_key(HWND window, UINT scancode, int text);
void ui_fixture_key(HWND window, UINT scancode, int text) {
  struct u32_window *w = window ? u32_window(window) : 0;
  for (UINT i = 0; !window && i < U32_WINDOWS; i++) {
    struct u32_window *c = &u32_windows[i];
    if (c->handle && !c->parent && (c->style & 0x10000000u) && !(c->style & 0x08000000u) && (!w || c->z > w->z))
      w = c;
  }
  if (!w || in_tail - in_head > 250) return;
  input_event(w, CIUKI_INPUT_KEY, scancode, 1);
  if (text >= 0) input_event(w, CIUKI_INPUT_TEXT, (UINT)text, 0);
  input_event(w, CIUKI_INPUT_KEY, scancode, 0);
}
/* win16fix: the operator's mouse resting/moving over a program window: one
 * motion event (surface coordinates x, y) for the topmost visible enabled
 * top-level window, or for `window`, as the desktop sends DESK_MOTION. */
void ui_fixture_motion(HWND window, int x, int y);
void ui_fixture_motion(HWND window, int x, int y) {
  struct u32_window *w = window ? u32_window(window) : 0;
  for (UINT i = 0; !window && i < U32_WINDOWS; i++) {
    struct u32_window *c = &u32_windows[i];
    if (c->handle && !c->parent && (c->style & 0x10000000u) && !(c->style & 0x08000000u) && (!w || c->z > w->z))
      w = c;
  }
  if (!w || in_tail - in_head > 250) return;
  UINT data[10] = {0, 0, 0, CIUKI_INPUT_MOTION, 0, 0, 0, (UINT)x, (UINT)y, 0};
  event(w, DESK_MOTION, data, 10);
}
static void g12_input_event(struct u32_window *w,UINT type,UINT code,UINT value)
{
  UINT data[10]={0,0,0,type,1000000000,0,code,value,0,0};event(w,DESK_KEY,data,10);
}
static void discard(void) {
  MSG msg;
  for (UINT i = 0; i < 1000 && PeekMessageA(&msg, 0, 0, 0, 1); i++)
    if (msg.message == WM_PAINT)
      DispatchMessageA(&msg);
  /* fx-xprocwin: the placements made so far reach the window server now,
   * not at the next idle wait (which would wake once for them). */
  u32_geometry_publish();
}
static UINT close_acks(UINT from, UINT wire) {
  UINT n = 0;
  for (UINT i = from; i < outgoing_count; i++)
    if (outgoing[i].data[0] == 3 && outgoing[i].data[1] == DESK_CLOSE_ACK) {
      CHECK(desk_get32(outgoing[i].data + 8) == wire &&
            !desk_get32(outgoing[i].data + 16));
      n++;
    }
  return n;
}
/* Review 3, finding 5: the desktop admits a program's save prompt from the
 * reserved prompt slot only when its CREATE packet already says modal and
 * names the owner; a later PLACE is too late. DialogBox must send it at
 * creation, a modeless CreateDialog must not. */
static intptr_t W32API end_at_init(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  (void)wp; (void)lp;
  if (m == WM_INITDIALOG) { EndDialog(h, 7); return 1; }
  return 0;
}
/* The template header and its three empty arrays (menu, class, title). */
static const struct { DLGTEMPLATE t; uint16_t menu, klass, title; } prompt_template = {   /* no padding: the WORDs follow the 18-byte header */
    .t = {.style = WS_POPUP | WS_CAPTION | WS_VISIBLE | DS_MODALFRAME, .cdit = 0, .x = 10, .y = 10, .cx = 120, .cy = 60}};
/* Review 4, finding 6: windows created while a modal dialog is being set up
 * (inside its WM_INITDIALOG) are not modal themselves. */
static HWND nested_window, nested_dialog;
static intptr_t W32API nest_at_init(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  (void)wp; (void)lp;
  if (m == WM_INITDIALOG) {
    nested_window = CreateWindowExA(0, "USER fixture", "nested", WS_VISIBLE | WS_CAPTION, 50, 50, 80, 60, h, 0, 0, 0);
    nested_dialog = CreateDialogIndirectParamA(0, &prompt_template.t, h, end_at_init, 0);
    EndDialog(h, 9);
    return 1;
  }
  return 0;
}
static int create_style_after(UINT from, UINT *style, UINT *owner) {
  for (UINT i = from; i < outgoing_count; i++)
    if (outgoing[i].data[0] == 3 && outgoing[i].data[1] == DESK_CREATE_WINDOW) {
      *style = desk_get32(outgoing[i].data + 16); *owner = desk_get32(outgoing[i].data + 20);
      return 1;
    }
  return 0;
}
static void test_modal_prompt_wire(void) {
  HWND owner = CreateWindowExA(0, "USER fixture", "program", WS_VISIBLE | WS_CAPTION, 40, 40, 200, 120, 0, 0, 0, 0);
  CHECK(owner);
  struct u32_window *ow = u32_window(owner);
  CHECK(ow && ow->wire);
  const DLGTEMPLATE *prompt = &prompt_template.t;
  UINT before = outgoing_count, style = 0, wire_owner = 0;
  CHECK(DialogBoxIndirectParamA(0, prompt, owner, end_at_init, 0) == 7);
  CHECK(create_style_after(before, &style, &wire_owner));
  CHECK((style & DESK_V3_MODAL) && wire_owner == ow->wire);
  before = outgoing_count;
  HWND modeless = CreateDialogIndirectParamA(0, prompt, owner, end_at_init, 0);
  CHECK(modeless && create_style_after(before, &style, &wire_owner));
  CHECK(!(style & DESK_V3_MODAL) && wire_owner == ow->wire);
  DestroyWindow(modeless);
  /* Nested creations during the modal dialog's WM_INITDIALOG: exactly one
   * CREATE packet is modal (the dialog's), the nested window's and the
   * nested modeless dialog's are not, and an ordinary owned window created
   * afterwards is not either. */
  before = outgoing_count;
  CHECK(DialogBoxIndirectParamA(0, prompt, owner, nest_at_init, 0) == 9);
  UINT modal_creates = 0, plain_creates = 0;
  for (UINT i = before; i < outgoing_count; i++)
    if (outgoing[i].data[0] == 3 && outgoing[i].data[1] == DESK_CREATE_WINDOW) {
      if (desk_get32(outgoing[i].data + 16) & DESK_V3_MODAL) modal_creates++; else plain_creates++;
    }
  CHECK(modal_creates == 1 && plain_creates == 2);
  CHECK(nested_window && nested_dialog && !IsWindow(nested_window) && !IsWindow(nested_dialog));   /* owned by the ended dialog */
  before = outgoing_count;
  HWND plain = CreateWindowExA(0, "USER fixture", "plain owned", WS_VISIBLE | WS_CAPTION, 60, 60, 80, 60, owner, 0, 0, 0);
  CHECK(plain && create_style_after(before, &style, &wire_owner) && !(style & DESK_V3_MODAL) && !(GetWindowLongA(plain, GWL_EXSTYLE) & U32_EX_MODAL_PROMPT));
  DestroyWindow(plain);
  DestroyWindow(owner);
  puts("PASS T23 modal prompt wire: DialogBox creates its desktop window modal and owned, CreateDialog and nested creations do not");
}
/* G3: the desktop's close request reaches WM_CLOSE; a window that survives
 * (the program's prompt was cancelled) declines with CLOSE_ACK 0, so the
 * desktop's "Closing..." ends; a destroyed window sends no decline. */
static UINT shell_created_message, shell_readds;
static UINT shell_reconnects;
static BOOL shell_fail_connect;
static int32_t shell_backend_call(void *record,uint32_t bytes) {
  struct ciuki_w32_header *header=record;
  if (header->operation==W32_SERVICE) {
    struct ciuki_w32_service_args *a=record;
    if (a->action==W32_SVC_RECONNECT) {
      shell_reconnects++;
      if (shell_fail_connect) { a->error=1062; return 0; }
    }
  }
  return ui_kernel_call(record,bytes);
}
extern BOOL W32API CiukiShellNotify(DWORD,void *,BOOL);
static LRESULT W32API tray_restart_proc(HWND h, UINT message, WPARAM wp, LPARAM lp) {
  if (message==shell_created_message) {
    uint8_t icon[88]={0};
    w32_put32(icon,88); w32_put32(icon+4,U32_PTR(h)); w32_put32(icon+8,7);
    w32_put32(icon+12,5); w32_put32(icon+16,WM_USER+70); memcpy(icon+24,"Tray restart",13);
    CHECK(CiukiShellNotify(0,icon,0)); shell_readds++;
    return 0;
  }
  return DefWindowProcA(h,message,wp,lp);
}
/* fx-inst-engines: an application may register far more than 64 window classes (the Unreal
 * Tournament setup registers one per WWindow subclass and asserted at the 65th). */
static void test_class_table(void) {
  enum { MANY = 300 };
  static ATOM atoms[MANY];
  char name[32];
  for (UINT i = 0; i < MANY; i++) {
    snprintf(name, sizeof(name), "FxManyClass%u", i);
    WNDCLASSEXA c = {.cbSize = sizeof(c), .lpfnWndProc = DefWindowProcA, .lpszClassName = name};
    atoms[i] = RegisterClassExA(&c);
    CHECK(atoms[i] >= 0xc000);
    for (UINT j = 0; j < i; j++)
      CHECK(atoms[j] != atoms[i]);
  }
  snprintf(name, sizeof(name), "FxManyClass%u", MANY - 1);
  HWND last = CreateWindowExA(0, name, "many", WS_CAPTION, 10, 10, 60, 60, 0, 0, 0, 0);
  CHECK(last && DestroyWindow(last));
  for (UINT i = 0; i < MANY; i++) {
    snprintf(name, sizeof(name), "FxManyClass%u", i);
    CHECK(UnregisterClassA(name, 0));
  }
  printf("TRACE fx-inst-engines class table: %u classes registered, windowed and unregistered\n", (unsigned)MANY);
}
static void test_shell_restart(void) {
  shell_created_message=RegisterWindowMessageA("TaskbarCreated"); CHECK(shell_created_message>=0xc000);
  WNDCLASSEXA cls={.cbSize=sizeof(cls),.lpfnWndProc=tray_restart_proc,.lpszClassName="Tray restart fixture"};
  CHECK(RegisterClassExA(&cls));
  HWND hidden=CreateWindowExA(0,cls.lpszClassName,"hidden tray",WS_CAPTION,20,20,80,80,0,0,0,0);
  HWND shown=CreateWindowExA(0,cls.lpszClassName,"shown tray",WS_VISIBLE|WS_CAPTION,30,30,80,80,0,0,0,0);
  CHECK(hidden && shown && !IsWindowVisible(hidden));
  struct u32_window *w=u32_window(hidden); void *pixels=w->surface.pixels;
  HDC dc=GetDC(hidden); CHECK(dc); /* Outstanding DC keeps the same pixel pointers. */
  DWORD old_generation=w->generation;
  int32_t (*previous_call)(void *,uint32_t)=u32_backend.call;
  u32_backend.call=shell_backend_call; shell_reconnects=0;
  u32_desktop.disconnected=1;
  u32_shell_changed(0x12345678); u32_pump();
  CHECK(!u32_desktop.disconnected && w->wire && w->generation!=old_generation);
  CHECK(w->surface.pixels==pixels && !IsWindowVisible(hidden) && IsWindowVisible(shown));
  MSG message;
  for (unsigned i=0;i<100 && PeekMessageA(&message,0,0,0,PM_REMOVE);i++) DispatchMessageA(&message);
  CHECK(shell_readds==2 && shell_created_message==RegisterWindowMessageA("TaskbarCreated"));
  u32_shell_changed(0x12345678); u32_pump();
  CHECK(shell_readds==2 && shell_reconnects==1); /* Same publication on another thread. */
  shell_fail_connect=1;
  u32_shell_changed(0x12345679); u32_pump();
  CHECK(shell_reconnects==2);
  for (unsigned i=0;i<3;i++) u32_pump();
  CHECK(shell_reconnects==2); /* Failed discovery does not start polling. */
  shell_fail_connect=0;
  u32_shell_changed(0x12345680); u32_pump();
  for (unsigned i=0;i<100 && PeekMessageA(&message,0,0,0,PM_REMOVE);i++) DispatchMessageA(&message);
  CHECK(shell_reconnects==3 && shell_readds==4 && w->surface.pixels==pixels);
  u32_backend.call=previous_call;
  CHECK(ReleaseDC(hidden,dc));
  CHECK(DestroyWindow(hidden) && DestroyWindow(shown));
  CHECK(UnregisterClassA(cls.lpszClassName,0));
  puts("PASS tray restart: retained HDC pixels, fresh tuples, hidden and shown TaskbarCreated, application icon re-add, duplicate episode ignored");
}
static UINT ended_on_close;
static intptr_t W32API end_on_close(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  (void)wp; (void)lp;
  if (m == WM_INITDIALOG) return 1;
  if (m == WM_CLOSE) { ended_on_close++; EndDialog(h, 15); return 1; }
  return 0;
}
static void test_desktop_close(void) {
  MSG msg;
  HWND h = CreateWindowExA(0, "USER fixture", "closing", WS_VISIBLE | WS_CAPTION,
                           40, 40, 60, 60, 0, 0, 0, 0);
  CHECK(h);
  ValidateRect(h, 0);
  struct u32_window *w = u32_window(h);
  CHECK(w && w->wire);
  UINT wire = w->wire, before = outgoing_count;
  keep_on_close = 1;
  event(w, DESK_CLOSE_REQUEST, 0, 0);
  for (UINT i = 0; i < 100 && PeekMessageA(&msg, 0, 0, 0, 1); i++)
    DispatchMessageA(&msg);
  CHECK(IsWindow(h) && close_acks(before, wire) == 1 && !w->desktop_close);
  before = outgoing_count; /* the program's own WM_CLOSE is not the desktop's */
  CHECK(PostMessageA(h, WM_CLOSE, 0, 0));
  for (UINT i = 0; i < 100 && PeekMessageA(&msg, 0, 0, 0, 1); i++)
    DispatchMessageA(&msg);
  CHECK(IsWindow(h) && !close_acks(before, wire));
  keep_on_close = 0;
  before = outgoing_count;
  event(w, DESK_CLOSE_REQUEST, 0, 0);
  for (UINT i = 0; i < 100 && PeekMessageA(&msg, 0, 0, 0, 1); i++)
    DispatchMessageA(&msg);
  CHECK(!IsWindow(h) && !close_acks(before, wire));
  puts("PASS G3 desktop close: WM_CLOSE posted, a surviving window declines once, own WM_CLOSE silent, destroyed window silent");
  /* T23 c42f556e: the close request is Windows' close button, WM_SYSCOMMAND
   * SC_CLOSE. The Quake III installer's background grays Close in its system
   * menu and ignores SC_CLOSE: it must survive (one decline, no WM_CLOSE);
   * a direct WM_CLOSE reached DefWindowProc and destroyed it. */
  h = CreateWindowExA(0, "USER fixture", "VISE background", WS_VISIBLE | WS_CAPTION | 0x80000u /* WS_SYSMENU */,
                      40, 40, 60, 60, 0, 0, 0, 0);
  CHECK(h);
  ValidateRect(h, 0);
  w = u32_window(h);
  CHECK(w && w->wire);
  wire = w->wire;
  ignore_sc_close = 1;
  before = outgoing_count;
  UINT first = traces;
  event(w, DESK_CLOSE_REQUEST, 0, 0);
  for (UINT i = 0; i < 100 && PeekMessageA(&msg, 0, 0, 0, 1); i++)
    DispatchMessageA(&msg);
  BOOL syscommand = 0, closed = 0;
  for (UINT i = first; i < traces; i++) {
    if (trace[i].h == h && trace[i].m == WM_SYSCOMMAND && (trace[i].wp & 0xfff0) == SC_CLOSE) syscommand = 1;
    if (trace[i].h == h && trace[i].m == WM_CLOSE) closed = 1;
  }
  CHECK(IsWindow(h) && syscommand && !closed && close_acks(before, wire) == 1 && !w->desktop_close);
  ignore_sc_close = 0;
  /* Close grayed in the system menu: declined at once, nothing dispatched. */
  CHECK(EnableMenuItem(GetSystemMenu(h, 0), SC_CLOSE, MF_BYCOMMAND | MF_GRAYED) != (UINT)-1);
  before = outgoing_count;
  first = traces;
  event(w, DESK_CLOSE_REQUEST, 0, 0);
  for (UINT i = 0; i < 100 && PeekMessageA(&msg, 0, 0, 0, 1); i++)
    DispatchMessageA(&msg);
  for (UINT i = first; i < traces; i++)
    CHECK(!(trace[i].h == h && (trace[i].m == WM_CLOSE || trace[i].m == WM_SYSCOMMAND)));
  CHECK(IsWindow(h) && close_acks(before, wire) == 1 && !w->desktop_close);
  /* Enabled again, the close button closes it through DefWindowProc. */
  CHECK(EnableMenuItem(GetSystemMenu(h, 0), SC_CLOSE, MF_BYCOMMAND) != (UINT)-1);
  before = outgoing_count;
  event(w, DESK_CLOSE_REQUEST, 0, 0);
  for (UINT i = 0; i < 100 && PeekMessageA(&msg, 0, 0, 0, 1); i++)
    DispatchMessageA(&msg);
  CHECK(!IsWindow(h) && !close_acks(before, wire));
  puts("PASS T23 desktop close is SC_CLOSE: an SC_CLOSE-ignoring window survives and declines, grayed Close declines at once, enabled Close destroys");
  /* fx-gamesquit (trial upd12n, Worms Armageddon): a modeless dialog whose
   * WM_CLOSE calls EndDialog (MFC's modal loop over CreateDialog destroys it
   * later) is ending: no decline after the SC_CLOSE dispatch, and none when
   * it is destroyed. */
  HWND dlg = CreateDialogIndirectParamA(0, &prompt_template.t, 0, end_on_close, 0);
  CHECK(dlg);
  ValidateRect(dlg, 0);
  w = u32_window(dlg);
  CHECK(w && w->wire);
  wire = w->wire;
  before = outgoing_count;
  ended_on_close = 0;
  event(w, DESK_CLOSE_REQUEST, 0, 0);
  for (UINT i = 0; i < 100 && PeekMessageA(&msg, 0, 0, 0, 1); i++)
    DispatchMessageA(&msg);
  CHECK(ended_on_close == 1 && IsWindow(dlg) && !close_acks(before, wire) && w->desktop_close);
  CHECK(DestroyWindow(dlg) && !close_acks(before, wire));
  puts("PASS fx-gamesquit desktop close of a dialog that calls EndDialog: no decline, destroyed silently");
}
#include "t23logs_test.inc"
/* f5-19b (Win16 contract P2): the wait hooks run at the two blocking sites
 * only, always with the USER lock released (token before USER lock), in
 * matched pairs; with no table USER behaves as before. */
static unsigned hook_before, hook_after, hook_depth;
static void hook_block_before(void) {
  CHECK(u32_suspend() == 0);                 /* the USER lock is not held here */
  CHECK(hook_depth == 0);
  hook_depth++; hook_before++;
}
static void hook_block_after(void) {
  CHECK(u32_suspend() == 0);                 /* nor here: taken back after the hook */
  CHECK(hook_depth == 1);
  hook_depth--; hook_after++;
}
static void test_win16_wait_hooks(void) {
  static const struct u32_wait_hooks hooks = {1, hook_block_before, hook_block_after};
  static const struct u32_wait_hooks wrong = {2, hook_block_before, hook_block_after};
  uintptr_t result = 0;
  CiukiUserSetWaitHooks(&wrong);
  CHECK(MsgWaitForMultipleObjectsEx(0, 0, 2, QS_POSTMESSAGE, 0) == W32_WAIT_TIMEOUT);
  CHECK(hook_before == 0);                   /* an unknown table version is ignored */
  CiukiUserSetWaitHooks(&hooks);
  CHECK(MsgWaitForMultipleObjectsEx(0, 0, 0, QS_POSTMESSAGE, 0) == W32_WAIT_TIMEOUT);
  CHECK(hook_before == 0);                   /* a poll does not block: no yield */
  /* fx-inst-msi: QS_ALLINPUT of an XP-era header (0x4FF, QS_RAWINPUT) and of
   * Wine 10.0's (0x1CFF, QS_TOUCH/QS_POINTER) and QS_ALLPOSTMESSAGE are valid
   * masks, as Wine-built DLLs (MSI, COMBASE) pass them. */
  CHECK(MsgWaitForMultipleObjectsEx(0, 0, 0, 0x4ffu, 0) == W32_WAIT_TIMEOUT);
  CHECK(MsgWaitForMultipleObjects(0, 0, 0, 0, 0x1cffu) == W32_WAIT_TIMEOUT);
  CHECK(MsgWaitForMultipleObjectsEx(0, 0, 0, 0x100u | 0x40u | 0x20u, 0) == W32_WAIT_TIMEOUT);
  CHECK(hook_before == 0);
  CHECK(MsgWaitForMultipleObjectsEx(0, 0, 5, QS_POSTMESSAGE, 0) == W32_WAIT_TIMEOUT);
  CHECK(hook_before >= 1 && hook_after == hook_before && !hook_depth);
  unsigned waits = hook_before;
  CHECK(!SendMessageTimeoutA(windows[1], WM_USER + 4, 0, 0, 0, 3, &result) &&
        GetLastError() == 1460);
  CHECK(hook_before > waits && hook_after == hook_before && !hook_depth); /* the reply pause */
  CiukiUserSetWaitHooks(0);
  unsigned total = hook_before;
  CHECK(MsgWaitForMultipleObjectsEx(0, 0, 5, QS_POSTMESSAGE, 0) == W32_WAIT_TIMEOUT);
  CHECK(!SendMessageTimeoutA(windows[1], WM_USER + 4, 0, 0, 0, 3, &result));
  CHECK(hook_before == total);
  printf("TRACE f5-19b wait hooks: waits=%u sends=%u lock-order=token-before-USER\n", waits, total - waits);
}
static void test_send(void) {
  ui_kernel_schedule(schedule_peer);
  traces = 0;
  CHECK(SendMessageA(windows[1], WM_USER + 1, 0, 0) == 11);
  CHECK(traces == 2 && trace[0].m == WM_USER + 1 && trace[1].m == WM_USER + 2);
  printf("TRACE nested-send: peer:%u caller:%u reply=22 reply=11\n", trace[0].m,
         trace[1].m);
  CHECK(SendMessageA(windows[1], WM_USER + 3, 0, 0) == 33);
  CHECK(SendMessageA(windows[1], WM_SETTEXT, 0, (LPARAM) "relay title"));
  char title[64];
  memset(title, 0x5a, sizeof(title));
  CHECK(SendMessageA(windows[1], WM_GETTEXT, 64, (LPARAM)title) == 11 &&
        !strcmp(title, "relay title") && title[12] == 0x5a);
  COPYDATASTRUCT copy = {7, 3, "hi"};
  CHECK(SendMessageA(windows[1], WM_COPYDATA, 0, (LPARAM)&copy) == 66);
  CHECK(SendMessageA(windows[1], WM_USER + 7, 0, 0) == 0x103);
  CHECK(SendMessageA(windows[1], WM_USER + 8, 0, 0) == 0x10000);
  peer = 2;
  CHECK(SendMessageA(windows[2], WM_COPYDATA, 0, (LPARAM)&copy) == 66);
  peer = 1;
  ui_kernel_schedule(0);
  uintptr_t result = 0;
  CHECK(!SendMessageTimeoutA(windows[1], WM_USER + 4, 0, 0, 0, 3, &result) &&
        GetLastError() == 1460);
  test_win16_wait_hooks();
  CHECK(SendNotifyMessageA(windows[1], WM_USER + 5, 0, 0));
  ui_kernel_switch(1);
  MSG m;
  CHECK(!PeekMessageA(&m, 0, WM_USER, WM_USER + 100, 1));
  ui_kernel_switch(0);
  CHECK(!SendMessageA(windows[2], WM_GETMINMAXINFO, 0, (LPARAM)&copy) &&
        GetLastError() == 87);
  printf("TRACE sends: early-reply=33 copied-text copied-copydata timeout "
         "notify pointer-refusal\n");
}
static void test_queues(void) {
  MSG m;
  ValidateRect(windows[0], 0);
  CHECK(PostMessageA(windows[0], WM_USER + 10, 1, 0));
  CHECK(PeekMessageA(&m, windows[0], WM_USER + 10, WM_USER + 10, 0) &&
        m.wParam == 1);
  CHECK(MsgWaitForMultipleObjectsEx(0, 0, 0, QS_POSTMESSAGE, 0) ==
        W32_WAIT_TIMEOUT);
  CHECK(MsgWaitForMultipleObjectsEx(0, 0, 0, QS_POSTMESSAGE,
                                    MWMO_INPUTAVAILABLE) == 0);
  CHECK(PeekMessageA(&m, windows[0], WM_USER + 10, WM_USER + 10, 1));
  CHECK(PostMessageA(windows[0], WM_USER + 11, 1, 0));
  CHECK(PostMessageA(child, WM_USER + 12, 2, 0));
  CHECK(PeekMessageA(&m, windows[0], WM_USER + 12, WM_USER + 12, 1) &&
        m.hwnd == child);
  CHECK(PeekMessageA(&m, windows[0], WM_USER + 11, WM_USER + 11, 1));
  struct u32_window *w = u32_window(windows[0]);
  UINT activate[2] = {1, 1};
  event(w, DESK_V3_ACTIVATE, activate, 2);
  discard();
  CHECK(GetFocus() == windows[0]);
  input_event(w, CIUKI_INPUT_KEY, 30, 1);
  CHECK(PostMessageA(windows[0], WM_USER + 13, 0, 0));
  CHECK(InvalidateRect(windows[0], &(RECT){1, 1, 2, 2}, 0));
  CHECK(SetTimer(windows[0], 1, 10, 0) == 1);
  ui_kernel_pause(10);
  CHECK(PeekMessageA(&m, 0, 0, 0, 1) && m.message == WM_USER + 13);
  CHECK(PeekMessageA(&m, 0, 0, 0, 1) && m.message == WM_KEYDOWN);
  CHECK(PeekMessageA(&m, 0, 0, 0, 1) && m.message == WM_PAINT);
  CHECK(PeekMessageA(&m, 0, 0, 0, 1) && m.message == WM_PAINT);
  DispatchMessageA(&m);
  /* A deferred surface resize may invalidate parent/children again on
   * ReleaseDC. Every such paint still precedes the due timer. */
  for (UINT i = 0; i < 64; i++) {
    CHECK(PeekMessageA(&m, 0, 0, 0, 1));
    if (m.message == WM_TIMER) break;
    CHECK(m.message == WM_PAINT);
    DispatchMessageA(&m);
  }
  CHECK(m.message == WM_TIMER);
  CHECK(!PeekMessageA(&m, 0, 0, 0, 1));
  CHECK(KillTimer(windows[0], 1));
  PostQuitMessage(7);
  PostQuitMessage(8);
  CHECK(PeekMessageA(&m, child, 0x7000, 0x7fff, 0) && m.message == WM_QUIT &&
        m.wParam == 8);
  CHECK(GetMessageA(&m, child, 0x7000, 0x7fff) == 0 && m.wParam == 8);
  CHECK(!PeekMessageA(&m, 0, 0, 0, 1));
  printf(
      "TRACE modal-filter new-input: posted input paint paint timer quit=8\n");
}
/* Quake III Arena 1.11 console (QEMU, 2026-10-26): "map q3dm17" arrived as
 * "ma 3m7", every other keystroke lost at any typing speed. Its pump is
 * PeekMessage(PM_NOREMOVE), GetMessage, TranslateMessage, DispatchMessage
 * per message; the console text comes from WM_CHAR. Each key is a KEY down,
 * its TEXT and a KEY up with its own millisecond stamp. */
static void q3_event(struct u32_window *w, UINT type, UINT code, UINT value, UINT ms)
{
  UINT data[10]={0,0,0,type,ms*1000000u,0,code,value,0,0};event(w,DESK_KEY,data,10);
}
static void q3_key(struct u32_window *w, char c, UINT ms)
{
  static const UINT scan[128]={['m']=0x32,['a']=0x1e,['p']=0x19,[' ']=0x39,['q']=0x10,['3']=0x04,['d']=0x20,['1']=0x02,['7']=0x08};
  q3_event(w,CIUKI_INPUT_KEY,scan[(unsigned char)c],1,ms);
  q3_event(w,CIUKI_INPUT_TEXT,(unsigned char)c,0,ms);
  q3_event(w,CIUKI_INPUT_KEY,scan[(unsigned char)c],0,ms+40);
}
/* Real CreateWindow: nested synchronous requests pump the desktop while
 * WM_CREATE is still running. Retrying that pump must not rotate typeahead. */
static LRESULT W32API typeahead_proc(HWND h,UINT m,WPARAM wp,LPARAM lp)
{
  if (m==WM_NCCREATE) return 1;
  if (m==WM_CREATE) {
    struct u32_window *w=u32_window(h); CHECK(w && w->creating);
    q3_key(w,'m',1000); q3_key(w,'a',1050); q3_key(w,'p',1200);
    u32_pump();
    struct u32_pending_event *head=u32_thread()->events;
    CHECK(head && u32_thread()->event_count>=9);
    for (UINT k=0;k<5;k++) {
      u32_pump();
      CHECK(u32_thread()->events==head); /* oldest stays oldest until ready */
    }
    return 0;
  }
  return DefWindowProcA(h,m,wp,lp);
}
static void test_creation_typeahead(void)
{
  discard(); u32_clear_input();
  WNDCLASSA cls={.lpfnWndProc=typeahead_proc,.lpszClassName="Typeahead fixture"};
  CHECK(RegisterClassA(&cls));
  HWND h=CreateWindowExA(0,cls.lpszClassName,"Typeahead",WS_VISIBLE|WS_CAPTION,
                         20,20,200,120,0,0,0,0);
  CHECK(h); SetFocus(h);
  char typed[8]; UINT n=0,downs=0,ups=0; MSG msg;
  while (PeekMessageA(&msg,0,0,0,PM_REMOVE)) {
    TranslateMessage(&msg);
    if (msg.message==WM_KEYDOWN) { CHECK(msg.hwnd==h); downs++; }
    if (msg.message==WM_KEYUP) { CHECK(msg.hwnd==h); ups++; }
    if (msg.message==WM_CHAR) { CHECK(msg.hwnd==h && n<7); typed[n++]=(char)msg.wParam; }
    DispatchMessageA(&msg);
  }
  typed[n]=0;
  CHECK(!strcmp(typed,"map") && downs==3 && ups==3 && !u32_thread()->event_count);
  /* A packet already addressed to the previous top-level window may be
   * delivered after activation changed. It must not use the new root's
   * focused child simply because both windows share this UI thread. */
  q3_event(u32_window(windows[0]),CIUKI_INPUT_TEXT,'q',0,900);
  q3_event(u32_window(windows[0]),CIUKI_INPUT_KEY,0x10,1,900);
  q3_event(u32_window(windows[0]),CIUKI_INPUT_KEY,0x10,0,901);
  n=downs=ups=0;
  while (PeekMessageA(&msg,0,0,0,PM_REMOVE)) {
    if (msg.message==WM_KEYDOWN) { CHECK(msg.hwnd==windows[0]); downs++; }
    if (msg.message==WM_KEYUP) { CHECK(msg.hwnd==windows[0]); ups++; }
    if (msg.message==WM_CHAR) { CHECK(msg.hwnd==windows[0] && msg.wParam=='q'); n++; }
    DispatchMessageA(&msg);
  }
  CHECK(n==1 && downs==1 && ups==1 && GetFocus()==h);
  CHECK(DestroyWindow(h)); discard(); CHECK(UnregisterClassA(cls.lpszClassName,0));
  puts("PASS fx-inputlat Win32: real WM_CREATE, nested pumps, ordered typeahead at 0/50/200 ms");
}
/* Where the next key's three events reach the client, relative to Quake's
 * loop: 0 before PeekMessage (one key per pump), 1 all keys before one pump
 * (a slow software-GL frame), 2 between PeekMessage and GetMessage, 3
 * between GetMessage and TranslateMessage (TranslateMessage drains the
 * desktop channel itself), 4 between TranslateMessage and DispatchMessage,
 * 5 inside the window procedure during a SetCursorPos round trip (Quake's
 * mouse code recentres the cursor; the wire request pumps the channel). */
static struct u32_window *quake_window; static const char *quake_next; static UINT quake_ms;
static void quake_feed(void) { if (quake_next && *quake_next) { q3_key(quake_window,*quake_next,quake_ms); quake_ms+=400; quake_next++; } }
static void quake_cursor_hook(HWND h, UINT m) { (void)h; (void)m; quake_feed(); CHECK(SetCursorPos(100,100)); }
static void quake_pump(struct u32_window *w, const char *line, unsigned delivery)
{
  char typed[32]; UINT n=0, downs=0, ups=0; MSG msg;
  quake_window=w; quake_next=line; quake_ms=5000; quake_hook=delivery==5 ? quake_cursor_hook : 0;
  if (delivery==1) while (*quake_next) quake_feed();
  if (delivery==2 || delivery==3 || delivery==4 || delivery==5) quake_feed();   /* the first key starts the loop */
  for (;;) {
    if (delivery==0) quake_feed();
    BOOL pending=PeekMessageA(&msg,0,0,0,0);
    if (delivery==2 && pending) quake_feed();
    if (!pending) { if (*quake_next) { if (delivery!=0) quake_feed(); continue; } break; }
    CHECK(GetMessageA(&msg,0,0,0));
    if (delivery==3 && msg.message==WM_KEYDOWN) quake_feed();
    TranslateMessage(&msg);
    if (delivery==4 && msg.message==WM_KEYDOWN) quake_feed();
    if (msg.message==WM_CHAR && n<31) typed[n++]=(char)msg.wParam;
    if (msg.message==WM_KEYDOWN) downs++;
    if (msg.message==WM_KEYUP) ups++;
    DispatchMessageA(&msg);
  }
  quake_hook=0; typed[n]=0;
  if (strcmp(typed,line)) fprintf(stderr,"quake pump delivery=%u: \"%s\" -> \"%s\" downs=%u ups=%u\n",delivery,line,typed,downs,ups);
  CHECK(!strcmp(typed,line) && downs==strlen(line) && ups==strlen(line));
}
/* delivery 6: Quake III's second thread (Sys_InitStreamThread) drains the
 * desktop channel while the key is down; the key down is deferred to the
 * window's thread, which then drains the TEXT and the key up itself. The
 * deferred key down must still come first (every other keystroke was lost
 * in the console, QEMU 2026-10-26: the pump handled new packets before the
 * deferred ones, so the WM_CHAR stayed pending with the previous key's time). */
static void quake_other_thread_pump(struct u32_window *w, const char *line, const char *reordered)
{
  char typed[32]; UINT n=0, ms=9000, downs=0, ups=0; MSG msg;
  for (const char *c=line; *c; c++, ms+=400) {
    static const UINT scan[128]={['m']=0x32,['a']=0x1e,['p']=0x19,[' ']=0x39,['q']=0x10,['3']=0x04,['d']=0x20,['1']=0x02,['7']=0x08};
    q3_event(w,CIUKI_INPUT_KEY,scan[(unsigned char)*c],1,ms);
    if (strchr(reordered,*c)) {                                 /* the other thread drains this key down */
      ui_kernel_switch(1); u32_pump(); ui_kernel_switch(0);
      CHECK(u32_thread()->event_count==1);                      /* deferred to the window's thread */
    }
    q3_event(w,CIUKI_INPUT_TEXT,(unsigned char)*c,0,ms);
    q3_event(w,CIUKI_INPUT_KEY,scan[(unsigned char)*c],0,ms+40);
    while (PeekMessageA(&msg,0,0,0,0)) {
      CHECK(GetMessageA(&msg,0,0,0));
      TranslateMessage(&msg);
      if (msg.message==WM_CHAR && n<31) typed[n++]=(char)msg.wParam;
      if (msg.message==WM_KEYDOWN) downs++;
      if (msg.message==WM_KEYUP) ups++;
      DispatchMessageA(&msg);
    }
  }
  typed[n]=0;
  if (strcmp(typed,line)) fprintf(stderr,"quake pump other thread (%s): \"%s\" -> \"%s\" downs=%u ups=%u\n",reordered,line,typed,downs,ups);
  CHECK(!strcmp(typed,line) && downs==strlen(line) && ups==strlen(line));
  CHECK(!u32_thread()->text_count);                             /* no character left pending */
}
/* The QEMU case: 0.4 s per key and the one-second settings refresh
 * (DESK_INPUT_SETTINGS) due inside every other key down; each key's three
 * packets are already in the channel when the pump takes the key down. */
static void quake_refresh_pump(struct u32_window *w, const char *line)
{
  char typed[32]; UINT n=0, ms=12000, downs=0, ups=0; MSG msg;
  for (const char *c=line; *c; c++, ms+=400) {
    ui_kernel_pause(400);
    q3_key(w,*c,ms);
    while (PeekMessageA(&msg,0,0,0,0)) {
      CHECK(GetMessageA(&msg,0,0,0));
      TranslateMessage(&msg);
      if (msg.message==WM_CHAR && n<31) typed[n++]=(char)msg.wParam;
      if (msg.message==WM_KEYDOWN) downs++;
      if (msg.message==WM_KEYUP) ups++;
      DispatchMessageA(&msg);
    }
  }
  typed[n]=0;
  UINT refreshes=0;
  for (UINT k=0;k<outgoing_count;k++) if (outgoing[k].data[0]==DESK_V3_VERSION && outgoing[k].data[1]==DESK_INPUT_SETTINGS) refreshes++;
  fprintf(stderr,"quake pump settings refresh: \"%s\" -> \"%s\" downs=%u ups=%u settings_requests=%u pending=%u\n",line,typed,downs,ups,refreshes,u32_thread()->text_count);
  CHECK(refreshes>=3);                                            /* the one-second refresh fired during the typing */
  CHECK(!strcmp(typed,line) && downs==strlen(line) && ups==strlen(line) && !u32_thread()->text_count);
}
/* Codex review P2: a deferred DESK_CONFIGURE runs WM_SIZE, which releases
 * the USER lock; the other thread drains and defers the next key down during
 * it, and its TEXT and key up arrive afterwards. The pump must take that key
 * down before the newer packets. */
static unsigned size_hooks; static HWND size_window;
static void size_hook(HWND h, UINT m)
{
  if (m!=WM_SIZE || h!=size_window) return;
  size_hooks++;
  struct u32_window *w=u32_window(size_window);
  q3_event(w,CIUKI_INPUT_KEY,0x20,1,20000);                      /* 'd' down arrives while WM_SIZE runs */
  ui_kernel_switch(1); u32_pump(); ui_kernel_switch(0);           /* the other thread defers it to us */
  CHECK(u32_thread()->event_count==1);
  q3_event(w,CIUKI_INPUT_TEXT,'d',0,20000);                       /* its TEXT and key up come after */
  q3_event(w,CIUKI_INPUT_KEY,0x20,0,20040);
}
static void quake_configure_callback_pump(void)
{
  /* A window of its own: the CONFIGURE resizes it, the shared fixture
   * windows keep their surfaces for the later tests. */
  size_window=CreateWindowExA(0,"USER fixture","console",WS_VISIBLE|WS_CAPTION,20,20,200,120,0,0,0,0);
  CHECK(size_window); discard();
  struct u32_window *w=u32_window(size_window);
  discard(); u32_clear_input(); SetFocus(size_window);
  UINT configure[]={264,120,(UINT)w->serial+1,9,0,32,0,0};
  event(w,DESK_CONFIGURE,configure,8);
  ui_kernel_switch(1); u32_pump(); ui_kernel_switch(0);           /* the CONFIGURE is deferred to our thread */
  CHECK(u32_thread()->event_count==1);
  quake_hook=size_hook; size_hooks=0;
  char typed[8]; UINT n=0; MSG msg;
  while (PeekMessageA(&msg,0,0,0,0)) {                            /* the pump runs the deferred CONFIGURE: WM_SIZE */
    CHECK(GetMessageA(&msg,0,0,0));
    TranslateMessage(&msg);
    if (msg.message==WM_CHAR && n<7) typed[n++]=(char)msg.wParam;
    DispatchMessageA(&msg);
  }
  quake_hook=0; typed[n]=0;
  if (strcmp(typed,"d")) fprintf(stderr,"quake pump configure callback: typed \"%s\" size_hooks=%u pending=%u\n",typed,size_hooks,u32_thread()->text_count);
  CHECK(size_hooks==1 && !strcmp(typed,"d") && !u32_thread()->text_count);
  CHECK(DestroyWindow(size_window)); size_window=0; discard();
}
/* Codex review P2: the settings refresh must survive a failed 32 KiB
 * allocation (the guard was left set for the life of the process). */
static void settings_allocation_failure(void)
{
  void *hog=u32_alloc(4*1024*1024-32*1024-64); CHECK(hog);      /* leaves less than 32769 bytes of USER heap */
  ui_kernel_pause(1100); u32_pump();                             /* refresh due: the allocation fails */
  u32_free(hog);
  UINT before=outgoing_count;
  ui_kernel_pause(1100); u32_pump();                             /* due again: refreshes */
  UINT refreshes=0;
  for (UINT k=before;k<outgoing_count;k++) if (outgoing[k].data[0]==DESK_V3_VERSION && outgoing[k].data[1]==DESK_INPUT_SETTINGS) refreshes++;
  CHECK(refreshes==1);
  puts("PASS settings refresh: a failed allocation does not disable it");
}
/* Another task owns C: throughout the owner-thread message retrieval.
 * The file adapters reject any admission; resident desktop settings and
 * owner-thread PONG must still complete, including a due settings refresh. */
static struct desk_packet appearance_half(const struct appearance *value,UINT serial,UINT part) {
  struct ciuki_message m;UINT at=24+DESK_INPUT_V2_VALUES*4;
  desk_v3_message(&m,DESK_INPUT_STATE,DESK_INPUT_V2_VALUES*4+16+DESK_APPEARANCE_PART_BYTES,0,0,0);
  CHECK(m.length<=CIUKI_MESSAGE_PAYLOAD_MAX);
  desk_put32(m.data+at,serial);desk_put32(m.data+at+4,part);
  if(value) {
    char encoded[AP_HEX_BYTES+1];ap_encode(value,encoded);
    for(UINT k=0;k<DESK_APPEARANCE_PART_BYTES;k++) {
      uint32_t byte;CHECK(ap_unhex(encoded+2*(part*DESK_APPEARANCE_PART_BYTES+k),2,&byte));
      m.data[at+8+k]=(uint8_t)byte;
    }
  }
  struct desk_packet p;CHECK(desk_parse(&m,0,0,&p));
  struct desk_packet ignored;
  desk_put32(m.data+at+4,DESK_APPEARANCE_PARTS);CHECK(!desk_parse(&m,0,0,&ignored));
  desk_put32(m.data+at+4,part);desk_put32(m.data+at,0);CHECK(!desk_parse(&m,0,0,&ignored));
  desk_put32(m.data+at,serial);m.length--;CHECK(!desk_parse(&m,0,0,&ignored));
  return p;
}
static void appearance_snapshot_ordering(void) {
  struct appearance old,newer;ap_default(&old,0);old.dpi=120;newer=old;newer.dpi=192;
  UINT serial=++appearance_fixture_serial;
  struct desk_packet a=appearance_half(&old,serial,0), b=appearance_half(&old,serial,1);
  u32_appearance_snapshot(&a);                       /* incomplete: keep existing metrics */
  CHECK(GetSystemMetrics(2)==16);
  serial=++appearance_fixture_serial;
  struct desk_packet c=appearance_half(&newer,serial,1), d=appearance_half(&newer,serial,0);
  u32_appearance_snapshot(&c);u32_appearance_snapshot(&b);CHECK(GetSystemMetrics(2)==16);
  u32_appearance_snapshot(&d);CHECK(GetSystemMetrics(2)==16);
  for(UINT part=2;part<DESK_APPEARANCE_PARTS;part++) {
    struct desk_packet tail=appearance_half(&newer,serial,part);u32_appearance_snapshot(&tail);
  }
  CHECK(GetSystemMetrics(2)==32);
  u32_appearance_snapshot(&a);CHECK(GetSystemMetrics(2)==32); /* old revision ignored */
  serial=++appearance_fixture_serial;
  a=appearance_half(&old,serial,0);b=appearance_half(&old,serial,1);a.appearance[0]=0xff;
  u32_appearance_snapshot(&a);u32_appearance_snapshot(&b);
  for(UINT part=2;part<DESK_APPEARANCE_PARTS;part++) {
    struct desk_packet tail=appearance_half(&old,serial,part);u32_appearance_snapshot(&tail);
  }
  CHECK(GetSystemMetrics(2)==32); /* invalid DPI */
  serial=++appearance_fixture_serial;
  a=appearance_half(0,serial,0);b=appearance_half(0,serial,1);
  u32_appearance_snapshot(&a);u32_appearance_snapshot(&b);
  for(UINT part=2;part<DESK_APPEARANCE_PARTS;part++) {
    struct desk_packet tail=appearance_half(0,serial,part);u32_appearance_snapshot(&tail);
  }
  CHECK(GetSystemMetrics(2)==16);
  puts("PASS fx-q3resp appearance snapshots: bounded packets, legacy input, incomplete/newer/old/invalid/default revisions");
}
static void ping_during_drive_hold(void) {
  struct u32_window *w=u32_window(windows[0]); CHECK(w && w->wire);
  discard(); ui_kernel_pause(1100);
  struct appearance value; ap_default(&value,0); value.dpi=144;
  ap_encode(&value,snapshot_appearance); use_appearance_snapshot=1;
  UINT before=outgoing_count, reads=message_file_requests;
  UINT token[]={0x715}; event(w,DESK_PING,token,1);
  DWORD error=0x1234;SetLastError(error);message_drive_held=1;
  u32_pump();
  CHECK(message_drive_held && message_file_requests==reads && GetLastError()==error);
  UINT pongs=0;
  for(UINT i=before;i<outgoing_count;i++) if(outgoing[i].data[1]==DESK_PONG) {
    CHECK(desk_get32(outgoing[i].data+16)==0x715);pongs++;
  }
  CHECK(pongs==1 && !w->ping);
  CHECK(GetSystemMetrics(2)==ap_scale(&value,value.item[AP_SCROLLBAR].size));
  message_drive_held=0;use_appearance_snapshot=0;u32_appearance_load("");
  puts("PASS fx-q3resp ping during drive hold: due settings snapshot, no file calls, owner PONG");
}
static void test_quake_pump(void) {
  struct u32_window *w = u32_window(windows[0]);
  quake_configure_callback_pump();
  settings_allocation_failure();

  for (unsigned delivery=0; delivery<6; delivery++) {
    discard(); u32_clear_input(); SetFocus(w->handle);
    quake_pump(w,"map q3dm17",delivery);
  }
  discard(); u32_clear_input(); SetFocus(w->handle);
  quake_refresh_pump(w,"map q3dm17");
  /* One key drained by the other thread after keys the window's thread
   * drained itself (the QEMU case: "map q3dm17" arrived as "ma 3m7"), then
   * every key, then every other key. */
  for (unsigned v=0; v<3; v++) {
    discard(); u32_clear_input(); SetFocus(w->handle);
    quake_other_thread_pump(w,"map q3dm17",v==0 ? "d" : v==1 ? "map q3d17" : "pq1");
  }
  u32_clear_input();
  puts("PASS Quake III pump: PeekMessage(PM_NOREMOVE)/GetMessage/TranslateMessage per message types every character of \"map q3dm17\" for six arrival points of the next key");
}
static UINT sent_count(UINT opcode);
static const struct ciuki_message *last_sent(UINT opcode);   /* fx-deskfocus */
static UINT trace_with(HWND h, UINT m, WPARAM wp);   /* fx-deskfocus round 3 */
static BOOL traced_since(UINT from, HWND h, UINT m, WPARAM wp) {   /* fx-deskfocus round 3: only the messages since FROM */
  for (UINT i = from; i < traces; i++)
    if (trace[i].h == h && trace[i].m == m && trace[i].wp == wp) return 1;
  return 0;
}
#include "layout_wire_test.inc"
static void thread_input_locales(void) {
  desktop_thread_locales();
  struct u32_window *w=u32_window(windows[0]);
  struct u32_thread *t=u32_existing_thread(w->tid),*other=u32_thread_for(8181);
  CHECK(t && other && t!=other);
  UINT saved[DESK_INPUT_VALUES];for(UINT k=0;k<DESK_INPUT_VALUES;k++)saved[k]=shared_input[k];
  shared_input[0]=shared_input[DESK_INPUT_DEFAULT_LAYOUT-1]=CIUKI_LAYOUT_IT;
  shared_input[DESK_INPUT_INSTALLED-1]=3;u32_input_snapshot(shared_input);
  t->keyboard_layout=other->keyboard_layout=CIUKI_LAYOUT_US+1;
  struct desk_packet p={.opcode=DESK_INPUT_STATE,.window_id=w->wire,.generation=w->generation,
    .count=DESK_INPUT_VALUES,.flags=DESK_INPUT_THREAD_LAYOUT};
  for(UINT k=0;k<DESK_INPUT_VALUES;k++)p.input_settings[k]=shared_input[k];
  u32_event(&p);
  CHECK(u32_thread_layout(t)==CIUKI_LAYOUT_IT && u32_thread_layout(other)==CIUKI_LAYOUT_US);
  CHECK(ActivateKeyboardLayout(0x04090409,0)==0x04100410);
  CHECK(u32_thread_layout(t)==CIUKI_LAYOUT_US && u32_thread_layout(other)==CIUKI_LAYOUT_US);
  CHECK(shared_input[0]==CIUKI_LAYOUT_IT && shared_input[DESK_INPUT_DEFAULT_LAYOUT-1]==CIUKI_LAYOUT_IT);
  p.window_id=p.generation=0;p.flags=0;u32_event(&p);
  CHECK(u32_thread_layout(t)==CIUKI_LAYOUT_US && u32_thread_layout(other)==CIUKI_LAYOUT_US);
  for(UINT k=0;k<DESK_INPUT_VALUES;k++)shared_input[k]=saved[k];
  u32_input_snapshot(shared_input);u32_keyboard_reset();other->id=0;discard();
  puts("PASS fx-kbdlayout USER: thread HKLs survive unrelated snapshots; window activation never changes the saved default");
}
/* fx-inst-engines: LoadKeyboardLayoutA/W (Microsoft Learn: the KLID's input locale identifier, the system default
 * when no matching locale is available, KLF_ACTIVATE activates it). Ghost Installer's GIShell.exe imports it. */
extern uintptr_t W32API LoadKeyboardLayoutA(const char *, UINT);
extern uintptr_t W32API LoadKeyboardLayoutW(const WCHAR *, UINT);
static void load_keyboard_layouts(void) {
  UINT saved[DESK_INPUT_VALUES];for(UINT k=0;k<DESK_INPUT_VALUES;k++)saved[k]=shared_input[k];
  shared_input[0]=shared_input[DESK_INPUT_DEFAULT_LAYOUT-1]=CIUKI_LAYOUT_IT;
  shared_input[DESK_INPUT_INSTALLED-1]=3;u32_input_snapshot(shared_input);u32_layout=CIUKI_LAYOUT_IT;
  struct u32_thread *t=u32_thread();CHECK(t);
  t->keyboard_layout=CIUKI_LAYOUT_IT+1;
  CHECK(LoadKeyboardLayoutA("00000409",0)==0x04090409 && u32_thread_layout(t)==CIUKI_LAYOUT_IT);  /* loaded, not active */
  CHECK(LoadKeyboardLayoutA("00000409",1)==0x04090409 && u32_thread_layout(t)==CIUKI_LAYOUT_US);  /* KLF_ACTIVATE */
  CHECK(LoadKeyboardLayoutA("0000040c",0)==0x04100410);   /* French not installed: the system default */
  CHECK(LoadKeyboardLayoutA("409",0)==0x04100410 && LoadKeyboardLayoutA("000004091",0)==0x04100410);
  const WCHAR wide[]={'0','0','0','0','0','4','1','0',0};
  CHECK(LoadKeyboardLayoutW(wide,1)==0x04100410 && u32_thread_layout(t)==CIUKI_LAYOUT_IT);
  SetLastError(0);CHECK(!LoadKeyboardLayoutA(0,0) && GetLastError()==87);
  t->keyboard_layout=0;
  for(UINT k=0;k<DESK_INPUT_VALUES;k++)shared_input[k]=saved[k];
  u32_input_snapshot(shared_input);u32_keyboard_reset();discard();
  puts("PASS fx-inst-engines USER: LoadKeyboardLayoutA/W by KLID, system default otherwise, KLF_ACTIVATE");
}
/* fx-inst-engines round 3: a shown top-level window whose client area is empty gets no WM_PAINT. Setup Factory 6's
 * engine (MFC) shows its 1x1 WS_OVERLAPPED main frame and then empties its queue with PeekMessage(PM_REMOVE) until
 * it returns FALSE; its frame procedure ignores WM_PAINT (no BeginPaint). Windows clips the update region to the
 * client rectangle (Microsoft Learn, InvalidateRect/WM_PAINT: "the update region ... of the client area"), and
 * Wine 10.0 server/window.c get_update_region (UPDATE_NONCLIENT: the region left after WM_NCPAINT is cropped to the
 * client area, set_update_region(win, NULL) when empty) and win32u/message.c dispatch_message do the same, so the
 * loop ends; CiukiOS generated the same WM_PAINT 2.4 million times. */
static int empty_paints, empty_ncpaints;
static int cancel_modes;
static LRESULT W32API empty_client_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  if (m == 0x001F /* WM_CANCELMODE */) cancel_modes++;
  if (m == WM_PAINT) { empty_paints++; return 0; }   /* the MFC frame's default: no BeginPaint */
  if (m == 0x0085 /* WM_NCPAINT */) empty_ncpaints++;
  return DefWindowProcA(h, m, wp, lp);
}
static void empty_client_paint(void) {
  WNDCLASSA cls = {.lpfnWndProc = empty_client_proc, .lpszClassName = "fx-inst-engines empty client"};
  CHECK(RegisterClassA(&cls));
  /* Setup Factory 6: CreateWindowExA(WS_EX_CLIENTEDGE, ..., WS_POPUP | WS_CAPTION | WS_SYSMENU, 512, 384, 0, 0). */
  static const DWORD styles[] = {WS_POPUP | WS_CAPTION | WS_SYSMENU, WS_POPUP | WS_CAPTION | WS_SYSMENU, WS_POPUP};
  static const DWORD exstyles[] = {WS_EX_CLIENTEDGE, 0, 0};
  static const int sizes[][2] = {{0, 0}, {1, 1}, {0, 0}};
  for (UINT k = 0; k < 3; k++) {
    HWND h = CreateWindowExA(exstyles[k], cls.lpszClassName, "", styles[k], 512, 384, sizes[k][0], sizes[k][1],
                             0, 0, 0, 0);
    CHECK(h);
    RECT client, outer;
    CHECK(GetClientRect(h, &client) && IsRectEmpty(&client));
    CHECK(GetWindowRect(h, &outer) && outer.left == 512 && outer.top == 384 &&
          outer.right - outer.left == sizes[k][0] && outer.bottom - outer.top == sizes[k][1]);
    empty_paints = empty_ncpaints = 0;
    ShowWindow(h, 5 /* SW_SHOW */);
    /* The desktop places the shown window: its surface is at least one pixel (u32_surface_size), at the client
     * origin (DESK_CONFIGURE: width, height, scale, serial, x, y, state, style). */
    struct u32_window *w = u32_window(h);
    CHECK(w && w->wire);
    int bx, by;
    u32_frame(w->style, w->exstyle, &bx, &by);
    UINT placed[] = {1, 1, 1, w->serial + 1, 512u + (UINT)bx, 384u + (UINT)by, 0, 1};
    event(w, DESK_CONFIGURE, placed, 8);
    u32_pump();
    MSG m;
    UINT n = 0;
    while (n < 1000 && PeekMessageA(&m, 0, 0, 0, PM_REMOVE)) {
      TranslateMessage(&m);
      DispatchMessageA(&m);
      n++;
    }
    CHECK(n < 1000);              /* the queue empties */
    /* the desktop's answer (its 1-pixel minimum surface) leaves the window's own size and empty client */
    CHECK(GetWindowRect(h, &outer) && outer.right - outer.left == sizes[k][0] && outer.bottom - outer.top == sizes[k][1]);
    CHECK(GetClientRect(h, &client) && IsRectEmpty(&client));
    CHECK(empty_paints == 0);     /* nothing of the client area to paint */
    CHECK(!GetUpdateRect(h, 0, 0));
    /* An explicit invalidation of an empty client area adds nothing either. */
    CHECK(InvalidateRect(h, 0, 1));
    CHECK(!PeekMessageA(&m, h, WM_PAINT, WM_PAINT, PM_NOREMOVE));
    CHECK(DestroyWindow(h));
  }
  /* fx-inst-engines round 3: a focused window being disabled gets WM_CANCELMODE and loses the keyboard focus
   * (Wine 10.0 win32u/window.c enable_window; Gentee's uninstaller disables its focused "Delete All"). */
  HWND top = CreateWindowExA(0, cls.lpszClassName, "", WS_POPUP | WS_VISIBLE, 10, 10, 80, 60, 0, 0, 0, 0);
  HWND child = CreateWindowExA(0, cls.lpszClassName, "", WS_CHILD | WS_VISIBLE, 5, 5, 20, 20, top, 0, 0, 0);
  CHECK(top && child);
  SetFocus(child);
  CHECK(GetFocus() == child);
  cancel_modes = 0;
  CHECK(!EnableWindow(child, 0) && cancel_modes == 1 && GetFocus() == 0 && !IsWindowEnabled(child));
  CHECK(EnableWindow(child, 0) && cancel_modes == 1);            /* already disabled: nothing sent */
  CHECK(EnableWindow(child, 1) && cancel_modes == 1 && IsWindowEnabled(child));
  SetFocus(top);
  CHECK(!EnableWindow(child, 0) && GetFocus() == top);           /* another window keeps its focus */
  CHECK(DestroyWindow(top));
  CHECK(UnregisterClassA(cls.lpszClassName, 0));
  discard();
  puts("TRACE fx-inst-engines empty client area: shown, invalidated, no WM_PAINT; the PeekMessage loop ends");
  puts("TRACE fx-inst-engines EnableWindow(FALSE): WM_CANCELMODE, the disabled window loses the focus");
}
static void test_input(void) {
  thread_input_locales();
  load_keyboard_layouts();
  empty_client_paint();
  MSG msg;
  struct u32_window *w = u32_window(windows[0]);
  for (UINT layout = 0; layout < 2; layout++) {
    shared_input[0]=layout;u32_layout = layout;
    u32_clear_input();
    for (UINT k = 0; k < sizeof(vk_scans) / sizeof(*vk_scans); k++) {
      UINT expected = layout ? vk_it[k] : vk_us[k];
      CHECK(MapVirtualKeyA(vk_scans[k], 1) == expected);
      CHECK(MapVirtualKeyA(expected, 0) == vk_scans[k]);
    }
    const unsigned (*rows)[6] = layout ? it : us;
    UINT count = layout ? sizeof(it) / sizeof(*it) : sizeof(us) / sizeof(*us);
    for (UINT i = 0; i < count; i++) {
      input_event(w, rows[i][0], rows[i][1], rows[i][2]);
      CHECK(PeekMessageA(&msg, 0, 0, 0, 1));
      CHECK(msg.message == rows[i][3] && msg.wParam == rows[i][4] &&
            (DWORD)msg.lParam == rows[i][5]);
      if (msg.message == WM_KEYDOWN) {
        CHECK(GetKeyState(msg.wParam) & 0x8000);
        CHECK(TranslateMessage(&msg));
      }
    }
    CHECK(GetKeyboardLayout(0) == (layout ? 0x04100410 : 0x04090409));
    CHECK(MapVirtualKeyA(26, 1) == (layout ? 0xba : 0xdb));
    printf("TRACE protocol-v3 layout=%s %u pinned KEY/TEXT messages\n",
           layout ? "it" : "us", count);
  }
  discard();u32_clear_input();SetFocus(w->handle);
  g12_input_event(w,CIUKI_INPUT_KEY,0x2a,1);discard();
  g12_input_event(w,CIUKI_INPUT_KEY,0x0d,1);
  CHECK(PeekMessageA(&msg,0,0,0,1) && msg.message==WM_KEYDOWN);CHECK(TranslateMessage(&msg));
  g12_input_event(w,CIUKI_INPUT_TEXT,'^',0);
  CHECK(PeekMessageA(&msg,0,0,0,1) && msg.message==0x103 && msg.wParam=='^');
  g12_input_event(w,CIUKI_INPUT_KEY,0x0d,0);g12_input_event(w,CIUKI_INPUT_KEY,0x2a,0);discard();
  g12_input_event(w,CIUKI_INPUT_KEY,0x12,1);
  CHECK(PeekMessageA(&msg,0,0,0,1) && msg.message==WM_KEYDOWN);CHECK(TranslateMessage(&msg));
  g12_input_event(w,CIUKI_INPUT_TEXT,'e',0);
  CHECK(PeekMessageA(&msg,0,0,0,1) && msg.message==WM_CHAR && msg.wParam==0xea);
  g12_input_event(w,CIUKI_INPUT_KEY,0x12,0);discard();u32_clear_input();
  puts("PASS G12 WM_DEADCHAR then composed WM_CHAR through TranslateMessage");
  SetFocus(child);discard();
  struct ciuki_input_event committed={.type=CIUKI_INPUT_TEXT,.source=2,.code=0x20ac,.monotonic_ns=123000000};
  u32_input(w,&committed);
  CHECK(PeekMessageA(&msg,0,WM_CHAR,WM_CHAR,PM_REMOVE) && msg.hwnd==child && msg.wParam==0x80);
  committed.code=0xe9;u32_input(w,&committed);
  CHECK(PeekMessageA(&msg,0,WM_CHAR,WM_CHAR,PM_REMOVE) && msg.hwnd==child && msg.wParam==0xe9);
  puts("PASS fx-gaps-a committed numeric Alt Unicode reaches the current USER edit as WM_CHAR with ANSI conversion");
  CHECK(SetCapture(child) == 0 && GetCapture() == child);
  CHECK(ReleaseCapture() && GetCapture() == 0);
  SetFocus(child);
  CHECK(GetFocus() == child);
  UINT lose[2] = {0, 0};
  event(w, DESK_V3_ACTIVATE, lose, 2);
  discard();
  CHECK(!GetFocus() && !GetForegroundWindow() && !GetKeyState(17));
  UINT gain[2] = {1, 1};
  event(w, DESK_V3_ACTIVATE, gain, 2);
  discard();
  CHECK(GetFocus() == windows[0]);
  UINT intra[2] = {0, 1};
  UINT trace_start = traces;
  event(w, DESK_V3_ACTIVATE, intra, 2);
  event(u32_window(windows[1]), DESK_V3_ACTIVATE, gain, 2);
  u32_pump();
  ui_kernel_switch(1);
  MSG switch_message;
  PeekMessageA(&switch_message, 0, 0, 0, QS_SENDMESSAGE << 16);
  CHECK(GetActiveWindow() == windows[1]);
  ui_kernel_switch(0);
  CHECK(GetActiveWindow() == 0 && GetForegroundWindow() == windows[1]);
  event(u32_window(windows[1]), DESK_V3_ACTIVATE, intra, 2);
  event(w, DESK_V3_ACTIVATE, gain, 2);
  u32_pump();
  ui_kernel_switch(1);
  PeekMessageA(&switch_message, 0, 0, 0, QS_SENDMESSAGE << 16);
  ui_kernel_switch(0);
  CHECK(GetActiveWindow() == windows[0] && GetForegroundWindow() == windows[0]);
  for (UINT i = trace_start; i < traces; i++)
    CHECK(!(trace[i].h == windows[0] && trace[i].m == WM_ACTIVATEAPP &&
            !trace[i].wp));
  CHECK(ClipCursor(&(RECT){10, 10, 40, 40}));
  CHECK(ClipCursor(0));
  CHECK(SetCursorPos(50, 60));
  POINT p;
  CHECK(GetCursorPos(&p) && p.x == 50 && p.y == 60);
  mouse_event(1,7,(DWORD)-11,0,0);
  CHECK(GetCursorPos(&p) && p.x==64 && p.y==38);
  mouse_event(0x8001,32768,32768,0,0);
  CHECK(GetCursorPos(&p) && p.x==GetSystemMetrics(0)/2 && p.y==GetSystemMetrics(1)/2);
  /* Exercise the PE32 INPUT packet entry point too, including level 2's
   * second threshold on the original distance (7 stays doubled). */
  DWORD packet[7]={0,7,(DWORD)-11,0,1,0,0};
  static const POINT expected[3]={{57,49},{64,38},{64,16}};
  for(int level=0;level<3;level++) {
    int params[3]={6,10,level};
    CHECK(SystemParametersInfoA(4,0,params,0) && SetCursorPos(50,60));
    CHECK(SendInput(1,packet,sizeof(packet))==1);
    CHECK(GetCursorPos(&p) && p.x==expected[level].x && p.y==expected[level].y);
  }
  packet[1]=packet[2]=32768;packet[4]=0x8001;
  CHECK(SendInput(1,packet,sizeof(packet))==1);
  CHECK(GetCursorPos(&p) && p.x==GetSystemMetrics(0)/2 && p.y==GetSystemMetrics(1)/2);
  int restored_mouse[3]={6,10,1};
  CHECK(SystemParametersInfoA(4,0,restored_mouse,0));
  CHECK(SetCursorPos(50,60));
  puts("PASS fx-mouseaccel mouse_event/SendInput: relative levels 0/1/2, original-distance second threshold, absolute coordinates unchanged");
  HCURSOR cursor = LoadCursorA(0, (char *)(uintptr_t)32512);
  CHECK(cursor);
  SetCursor(cursor);
  CHECK(ShowCursor(0) == -1 && ShowCursor(1) == 0);
  /* fx-hlrun: only a visibility change (display count crossing 0) and a
   * real clip change reach the desktop; Half-Life's launcher repeats
   * ShowCursor(TRUE), ShowCursor(FALSE) and ClipCursor(NULL) on every
   * idle pass (Microsoft ShowCursor, ClipCursor). */
  UINT cursor_sent = sent_count(DESK_SET_CURSOR), pointer_sent = sent_count(DESK_V3_POINTER);
  CHECK(ShowCursor(1) == 1 && ShowCursor(0) == 0 && ClipCursor(0) && ClipCursor(0));
  CHECK(sent_count(DESK_SET_CURSOR) == cursor_sent && sent_count(DESK_V3_POINTER) == pointer_sent);
  CHECK(ShowCursor(0) == -1 && sent_count(DESK_SET_CURSOR) == cursor_sent + 1);
  CHECK(ShowCursor(1) == 0 && sent_count(DESK_SET_CURSOR) == cursor_sent + 2);
  CHECK(ClipCursor(&(RECT){10, 10, 40, 40}) && sent_count(DESK_V3_POINTER) == pointer_sent + 1);
  CHECK(ClipCursor(0) && sent_count(DESK_V3_POINTER) == pointer_sent + 2);
  /* fx-q3perf4: "The cursor is set only if the new cursor is different from
   * the previous cursor" (Microsoft SetCursor): a WM_SETCURSOR answered on
   * every mouse move must not cost the desktop one message per move. */
  {
    UINT before = sent_count(DESK_SET_CURSOR);
    HCURSOR wait = LoadCursorA(0, (char *)(uintptr_t)32514);
    CHECK(wait && wait != cursor);
    for (UINT k = 0; k < 100; k++) SetCursor(cursor);
    CHECK(sent_count(DESK_SET_CURSOR) == before);
    SetCursor(wait); SetCursor(wait); CHECK(sent_count(DESK_SET_CURSOR) == before + 1);
    SetCursor(cursor); CHECK(sent_count(DESK_SET_CURSOR) == before + 2);
    CHECK(ShowCursor(0) == -1 && sent_count(DESK_SET_CURSOR) == before + 3);
    CHECK(ShowCursor(1) == 0 && sent_count(DESK_SET_CURSOR) == before + 4);
    puts("PASS fx-q3perf4 SetCursor: an unchanged cursor sends nothing, a new shape or visibility one message");
  }
  /* fx-dinputdirect: while the program holds the full-screen lease with the
   * pointer taken (SetCapture), the kernel's routed records reach
   * DirectInput and the USER queue with no desktop message at all.
   * fx-q3cin: the exclusive DirectInput case follows this block; it gets
   * the device records and no mouse message. */
  {
    struct u32_window *lw = u32_window(windows[0]);
    HWND saved_exclusive = u32_input_exclusive, saved_capture = u32_capture;
    discard();
    lease_relative = 0;
    u32_capture = windows[0];   /* the game holds the mouse (SetCapture) */
    CHECK(CiukiUserInputSubscribe(lease_sink, 0, 1));
    lw->lease.active = 1; u32_input_exclusive = 0;
    lease_queue[0] = (struct ciuki_input_event){.type = CIUKI_INPUT_MOTION, .code = 1, .value = 3, .source = CIUKI_INPUT_SOURCE_LEASE};
    lease_queue[1] = (struct ciuki_input_event){.type = CIUKI_INPUT_MOTION, .code = 0, .value = 40, .value2 = 50, .source = CIUKI_INPUT_SOURCE_LEASE};
    lease_queue[2] = (struct ciuki_input_event){.type = CIUKI_INPUT_BUTTON, .code = 1, .value = 1, .source = CIUKI_INPUT_SOURCE_LEASE};
    lease_queue[3] = (struct ciuki_input_event){.type = CIUKI_INPUT_BUTTON, .code = 1, .value = 0, .source = CIUKI_INPUT_SOURCE_LEASE};
    lease_queued = 4;
    UINT sent_before = outgoing_count, reads_before = lease_reads;
    u32_pump();
    CHECK(lease_reads > reads_before && !lease_queued && lease_relative == 1);
    /* The client position becomes USER's cursor position (surface origin
     * plus the record), and the move, press and release reach the queue as
     * the desktop's MOTION/BUTTON packets did (client or non-client form,
     * by hit test). */
    POINT so = u32_surface_origin(lw);
    CHECK(u32_pointer.x == so.x + 40 && u32_pointer.y == so.y + 50);
    MSG m; UINT moves = 0, downs = 0, ups = 0;
    while (PeekMessageA(&m, 0, 0, 0, PM_REMOVE)) {
      if (m.message == WM_MOUSEMOVE || m.message == WM_NCMOUSEMOVE) moves++;
      if (m.message == WM_LBUTTONDOWN || m.message == WM_NCLBUTTONDOWN) downs++;
      if (m.message == WM_LBUTTONUP || m.message == WM_NCLBUTTONUP) ups++;
      if (m.message == WM_MOUSEMOVE) CHECK(m.hwnd == windows[0] && (DWORD)m.lParam == (40u | 50u << 16));
    }
    CHECK(moves >= 1 && downs == 1 && ups == 1);
    CHECK(outgoing_count == sent_before);   /* zero desktop messages for four events */
    /* fx-q3cin: the same four records with the DirectInput mouse acquired in
     * exclusive mode. Windows generates no mouse messages then (Microsoft,
     * DirectInput "Cooperative Levels"; Wine 10.0 RIDEV_NOLEGACY):
     * the device gets the raw delta and both button transitions, the queue
     * gets nothing, the cursor position and the key state stay current.
     * Quake III reads both paths and ran every menu click twice. */
    u32_input_exclusive = windows[0];
    lease_relative = lease_buttons = 0;
    lease_queue[0] = (struct ciuki_input_event){.type = CIUKI_INPUT_MOTION, .code = 1, .value = 3, .source = CIUKI_INPUT_SOURCE_LEASE};
    lease_queue[1] = (struct ciuki_input_event){.type = CIUKI_INPUT_MOTION, .code = 0, .value = 44, .value2 = 52, .source = CIUKI_INPUT_SOURCE_LEASE};
    lease_queue[2] = (struct ciuki_input_event){.type = CIUKI_INPUT_BUTTON, .code = 1, .value = 1, .source = CIUKI_INPUT_SOURCE_LEASE};
    lease_queue[3] = (struct ciuki_input_event){.type = CIUKI_INPUT_WHEEL, .value = 1, .source = CIUKI_INPUT_SOURCE_LEASE};
    lease_queued = 4;
    sent_before = outgoing_count;
    u32_pump();
    CHECK(!lease_queued && lease_relative == 1 && lease_buttons == 1);
    CHECK(u32_pointer.x == so.x + 44 && u32_pointer.y == so.y + 52);
    CHECK(GetAsyncKeyState(1) & 0x8000);
    lease_queue[0] = (struct ciuki_input_event){.type = CIUKI_INPUT_BUTTON, .code = 1, .value = 0, .source = CIUKI_INPUT_SOURCE_LEASE};
    lease_queued = 1;
    u32_pump();
    CHECK(!lease_queued && lease_buttons == 2 && !(GetAsyncKeyState(1) & 0x8000));
    UINT mouse_messages = 0;
    while (PeekMessageA(&m, 0, 0, 0, PM_REMOVE))
      if ((m.message >= 0x200u && m.message <= 0x20eu) || (m.message >= 0xa0u && m.message <= 0xa9u) ||
          m.message == 0x84u || m.message == 0x20u)   /* WM_NCHITTEST, WM_SETCURSOR */
        mouse_messages++;
    if (mouse_messages) printf("DBG fx-q3cin mouse messages under exclusive DirectInput: %u\n", mouse_messages);
    CHECK(!mouse_messages && outgoing_count == sent_before);
    u32_input_exclusive = 0;
    puts("PASS fx-q3cin USER: exclusive DirectInput gets the routed records, the queue no mouse message; cursor position and key state stay current");
    /* Without the lease no read is made. */
    lw->lease.active = 0; reads_before = lease_reads; u32_pump(); CHECK(lease_reads == reads_before);
    u32_input_exclusive = saved_exclusive; u32_capture = saved_capture;
    CHECK(CiukiUserInputSubscribe(lease_sink, 0, 0));
    discard();
    puts("PASS fx-dinputdirect USER: routed raw delta to DirectInput, WM_MOUSEMOVE and buttons from the kernel, no desktop message");
  }
  /* fx-phantomclick: order and loss of the routed button transitions. A second
   * press at the same place within the double-click time is a double click. */
#define LEASE_DOWN(msg) ((msg) == WM_LBUTTONDOWN || (msg) == WM_LBUTTONDBLCLK || (msg) == WM_NCLBUTTONDOWN || (msg) == WM_NCLBUTTONDBLCLK)
#define LEASE_UP(msg) ((msg) == WM_LBUTTONUP || (msg) == WM_NCLBUTTONUP)
  {
    struct u32_window *lw = u32_window(windows[0]);
    HWND saved_exclusive = u32_input_exclusive, saved_capture = u32_capture;
    discard();
    u32_capture = windows[0];
    lw->lease.active = 1; u32_input_exclusive = 0;   /* fx-q3cin: SetCapture; exclusive DirectInput queues no message */
    /* 1. Order: the desktop forwarded a press on its channel and armed the
     * route; the release is the kernel's first record. The press reaches the
     * channel while USER is already reading the ring: it must still be
     * dispatched before the release. */
    lease_queue[0] = (struct ciuki_input_event){.type = CIUKI_INPUT_BUTTON, .code = 1, .value = 0, .source = CIUKI_INPUT_SOURCE_LEASE};
    lease_queued = 1;
    lease_read_hook = lease_race_press;
    u32_pump();
    CHECK(!lease_queued && !lease_read_hook);
    MSG m; UINT order[4], seen = 0;
    while (PeekMessageA(&m, 0, 0, 0, PM_REMOVE))
      if (LEASE_DOWN(m.message)) order[seen < 4 ? seen++ : 3] = 1;
      else if (LEASE_UP(m.message)) order[seen < 4 ? seen++ : 3] = 0;
    if (!(seen == 2 && order[0] == 1 && order[1] == 0)) printf("DBG fx-phantomclick order seen=%u first=%u second=%u\n", seen, order[0], order[1]);
    CHECK(seen == 2 && order[0] == 1 && order[1] == 0);
    /* 2. Loss: the target window has no wire yet (creation, desktop
     * reconnection). The records the kernel handed over wait, in order. */
    DWORD wire = lw->wire;
    lease_queue[0] = (struct ciuki_input_event){.type = CIUKI_INPUT_BUTTON, .code = 1, .value = 1, .source = CIUKI_INPUT_SOURCE_LEASE};
    lease_queue[1] = (struct ciuki_input_event){.type = CIUKI_INPUT_BUTTON, .code = 1, .value = 0, .source = CIUKI_INPUT_SOURCE_LEASE};
    lease_queued = 2;
    lw->wire = 0;
    u32_pump(); u32_pump();
    CHECK(!lease_queued);   /* read once; the stash keeps it */
    seen = 0;
    while (PeekMessageA(&m, 0, 0, 0, PM_REMOVE))
      if (LEASE_DOWN(m.message) || LEASE_UP(m.message)) seen++;
    CHECK(seen == 0);
    lw->wire = wire;
    u32_pump();
    seen = 0;
    while (PeekMessageA(&m, 0, 0, 0, PM_REMOVE)) {
      if (LEASE_DOWN(m.message)) { CHECK(seen == 0); seen++; }
      else if (LEASE_UP(m.message)) { CHECK(seen == 1); seen++; }
    }
    CHECK(seen == 2);
    u32_pump(); CHECK(!PeekMessageA(&m, 0, 0, 0, PM_REMOVE) || (!LEASE_DOWN(m.message) && !LEASE_UP(m.message)));   /* never twice */
    /* 3. The pointer is released while the records wait: they are not
     * delivered to whatever window comes next. */
    lease_queue[0] = (struct ciuki_input_event){.type = CIUKI_INPUT_BUTTON, .code = 1, .value = 1, .source = CIUKI_INPUT_SOURCE_LEASE};
    lease_queued = 1; lw->wire = 0;
    u32_pump();
    u32_input_exclusive = 0; u32_capture = 0; lw->wire = wire;
    u32_pump();
    seen = 0;
    while (PeekMessageA(&m, 0, 0, 0, PM_REMOVE)) if (LEASE_DOWN(m.message)) seen++;
    CHECK(!seen);
    lw->lease.active = 0;
    u32_input_exclusive = saved_exclusive; u32_capture = saved_capture;
    discard();
    puts("PASS fx-phantomclick USER: a channel message older than a routed record goes first, records wait for a window without a wire, none is repeated or delivered after the pointer was released");
  }
  /* fx-scperf round 3: a COVER route, the full-screen window that covers the
   * leased screen without a capture (StarCraft). USER reads the ring only
   * while the kernel says the route is a COVER route, through the cover-only
   * descriptor, and delivers each record to the window it names (the
   * desktop's target), as the desktop's DESK_MOTION/DESK_BUTTON did. */
  {
    struct u32_window *lw = u32_window(windows[0]);
    HWND saved_exclusive = u32_input_exclusive, saved_capture = u32_capture, saved_foreground = u32_foreground;
    discard();
    u32_input_exclusive = 0; u32_capture = 0; u32_foreground = windows[0];
    lw->lease.active = 1;
    DWORD wire = lw->wire;
    CHECK(wire);
    /* Without a capture USER hit-tests the position, as Windows does: a point
     * left of windows[1] (x 40..120), which overlaps windows[0] (x 10..90). */
    lease_queue[0] = (struct ciuki_input_event){.type = CIUKI_INPUT_MOTION, .code = 0, .value = 20, .value2 = 50,
                                                .source = CIUKI_INPUT_SOURCE_LEASE, .generation = wire};
    lease_queue[1] = (struct ciuki_input_event){.type = CIUKI_INPUT_BUTTON, .code = 1, .value = 1, .source = CIUKI_INPUT_SOURCE_LEASE,
                                                .generation = wire};
    lease_queue[2] = (struct ciuki_input_event){.type = CIUKI_INPUT_BUTTON, .code = 1, .value = 0, .source = CIUKI_INPUT_SOURCE_LEASE,
                                                .generation = wire};
    lease_queued = 3;
    /* A captured route's records (no COVER flag) wait for the capture. */
    lease_cover = 0;
    UINT reads_before = lease_reads, sent_before = outgoing_count;
    u32_pump(); u32_pump();
    CHECK(lease_reads == reads_before && lease_queued == 3);
    /* COVER: read once through the cover-only descriptor, no desktop message. */
    lease_cover = 1; lease_cover_reads = 0;
    u32_pump();
    CHECK(!lease_queued && lease_cover_reads == 1);
    POINT so = u32_surface_origin(lw);
    CHECK(u32_pointer.x == so.x + 20 && u32_pointer.y == so.y + 50);
    MSG m; UINT moves = 0, downs = 0, ups = 0;
    while (PeekMessageA(&m, 0, 0, 0, PM_REMOVE)) {
      if (m.message == WM_MOUSEMOVE) { moves++; CHECK(m.hwnd == windows[0] && (DWORD)m.lParam == (20u | 50u << 16)); }
      if (LEASE_DOWN(m.message)) downs++;
      if (LEASE_UP(m.message)) ups++;
    }
    CHECK(moves >= 1 && downs == 1 && ups == 1);
    CHECK(outgoing_count == sent_before);
    /* The record names its window: another foreground window does not take it. */
    u32_foreground = windows[1];
    lease_queue[0] = (struct ciuki_input_event){.type = CIUKI_INPUT_MOTION, .code = 0, .value = 21, .value2 = 52,
                                                .source = CIUKI_INPUT_SOURCE_LEASE, .generation = wire};
    lease_queued = 1;
    u32_pump();
    CHECK(!lease_queued);
    moves = 0;
    while (PeekMessageA(&m, 0, 0, 0, PM_REMOVE))
      if (m.message == WM_MOUSEMOVE) { moves++; CHECK(m.hwnd == windows[0] && (DWORD)m.lParam == (21u | 52u << 16)); }
    CHECK(moves == 1);
    u32_foreground = windows[0];
    /* A cover stash survives a released capture (it was read without one). */
    lease_queue[0] = (struct ciuki_input_event){.type = CIUKI_INPUT_BUTTON, .code = 1, .value = 1, .source = CIUKI_INPUT_SOURCE_LEASE,
                                                .generation = wire};
    lease_queue[1] = (struct ciuki_input_event){.type = CIUKI_INPUT_BUTTON, .code = 1, .value = 0, .source = CIUKI_INPUT_SOURCE_LEASE,
                                                .generation = wire};
    lease_queued = 2; lw->wire = 0;
    u32_pump();
    CHECK(!lease_queued);   /* read; the window has no wire yet: kept */
    lw->wire = wire;   /* no capture now: a captured route's stash would be dropped here, this one is the program's */
    u32_pump();
    downs = ups = 0;
    while (PeekMessageA(&m, 0, 0, 0, PM_REMOVE)) { if (LEASE_DOWN(m.message)) downs++; if (LEASE_UP(m.message)) ups++; }
    CHECK(downs == 1 && ups == 1);
    /* The kernel refuses the cover-only read once the route is no COVER route. */
    lease_queue[0] = lease_queue[1]; lease_queued = 1; lease_cover = 0;
    reads_before = lease_reads;
    u32_pump();
    CHECK(lease_reads == reads_before && lease_queued == 1);
    lease_queued = 0;
    lw->lease.active = 0;
    u32_input_exclusive = saved_exclusive; u32_capture = saved_capture; u32_foreground = saved_foreground;
    discard();
    puts("PASS fx-scperf round 3 USER: COVER route read without a capture through the cover-only descriptor, each record to the window it names, the stash kept over a released capture");
  }
  /* fx-hlperf (trial upd12t, Half-Life in game: 120-310 WARP/POINTER
   * requests to the desktop every 2 s, each a synchronous round trip; the
   * WARPs are fx-wormsmouse's, answered on the kernel route): a ClipCursor
   * that repeats the state the desktop confirmed is not sent again. */
  {
    struct u32_window *lw = u32_window(windows[0]);
    HWND saved_exclusive = u32_input_exclusive, saved_capture = u32_capture, saved_foreground = u32_foreground;
    discard();
    u32_input_exclusive = 0; u32_capture = 0; u32_foreground = windows[0];
    POINT so = u32_surface_origin(lw);
    /* ClipCursor: the desktop answers a POINTER request with its state
     * before the RESULT (client.c: desk_v3_pointer_release then the new
     * flags); that echo does not forget the confirmation. */
    desk_reply_hook = pointer_state_echo;
    UINT pointer = sent_count(DESK_V3_POINTER);
    RECT r = {so.x, so.y, so.x + 60, so.y + 50}, r2 = {so.x + 1, so.y, so.x + 60, so.y + 50};
    CHECK(ClipCursor(&r) && sent_count(DESK_V3_POINTER) == pointer + 1);
    for (UINT k = 0; k < 5; k++) CHECK(ClipCursor(&r));   /* once a frame */
    CHECK(sent_count(DESK_V3_POINTER) == pointer + 1);
    RECT got; CHECK(GetClipCursor(&got) && EqualRect(&got, &r));
    CHECK(ClipCursor(&r2) && sent_count(DESK_V3_POINTER) == pointer + 2);
    CHECK(ClipCursor(&r) && sent_count(DESK_V3_POINTER) == pointer + 3);
    /* The desktop released the pointer itself (focus, Alt+Tab, a revoke):
     * the next identical request goes to the desktop again. */
    static const UINT released[1] = {0};
    event(lw, DESK_V3_POINTER_STATE, released, 1);
    u32_pump();
    CHECK(ClipCursor(&r) && sent_count(DESK_V3_POINTER) == pointer + 4);
    CHECK(ClipCursor(&r) && sent_count(DESK_V3_POINTER) == pointer + 4);
    /* A release read by the same drain right after the RESULT: unconfirmed. */
    pointer_release_after = 1;
    CHECK(ClipCursor(&r2) && sent_count(DESK_V3_POINTER) == pointer + 5);
    pointer_release_after = 0;
    CHECK(ClipCursor(&r2) && sent_count(DESK_V3_POINTER) == pointer + 6);
    CHECK(ClipCursor(&r2) && sent_count(DESK_V3_POINTER) == pointer + 6);
    /* A refused request confirms nothing. */
    reject_opcode = DESK_V3_POINTER;
    CHECK(!ClipCursor(&r) && sent_count(DESK_V3_POINTER) == pointer + 7);
    CHECK(ClipCursor(&r2) && sent_count(DESK_V3_POINTER) == pointer + 8);
    CHECK(ClipCursor(0) && sent_count(DESK_V3_POINTER) == pointer + 9);
    CHECK(ClipCursor(0) && sent_count(DESK_V3_POINTER) == pointer + 9);
    /* Without the desktop's echo nothing is confirmed: every request is sent. */
    desk_reply_hook = 0;
    CHECK(ClipCursor(&r) && sent_count(DESK_V3_POINTER) == pointer + 10);
    CHECK(ClipCursor(&r) && sent_count(DESK_V3_POINTER) == pointer + 11);
    CHECK(ClipCursor(0) && sent_count(DESK_V3_POINTER) == pointer + 12);
    u32_input_exclusive = saved_exclusive; u32_capture = saved_capture; u32_foreground = saved_foreground;
    discard();
    puts("PASS fx-hlperf USER: a repeated ClipCursor is not sent until the desktop changes the pointer state (confirmed by its own POINTER_STATE echo; a release, also one right after the RESULT, a refusal or no echo asks again)");
  }
  /* fx-deskfocus: the desktop resets the cursor clip when activation leaves
   * the program (Wine 10.0 server/queue.c set_foreground_input:
   * set_clip_rectangle(NULL); a display change by the program does the same,
   * win32u/sysparams.c display_mode_changed) and an activation inside the
   * program resets nothing. GetClipCursor then reports the screen and no later
   * request sends the old rectangle again. */
  {
    struct u32_window *lw = u32_window(windows[0]);
    HWND saved_exclusive = u32_input_exclusive, saved_capture = u32_capture, saved_foreground = u32_foreground;
    discard();
    u32_input_exclusive = 0; u32_capture = 0; u32_foreground = windows[0];
    desk_reply_hook = pointer_state_echo;
    POINT so = u32_surface_origin(lw);
    RECT r = {so.x, so.y, so.x + 60, so.y + 50}, got;
    CHECK(ClipCursor(&r) && GetClipCursor(&got) && EqualRect(&got, &r));
    /* The desktop kept the clip and the capture (an activation inside the
     * program) or only the capture (the program's own mode change): the
     * clip follows what remains. */
    static const UINT kept[1] = {DESK_V3_CAPTURE | DESK_V3_CLIP};
    event(lw, DESK_V3_POINTER_STATE, kept, 1);
    u32_pump();
    CHECK(GetClipCursor(&got) && EqualRect(&got, &r));
    CHECK(SetCapture(windows[0]) == 0 && u32_capture == windows[0]);
    static const UINT unclipped[1] = {DESK_V3_CAPTURE};
    event(lw, DESK_V3_POINTER_STATE, unclipped, 1);
    u32_pump();
    CHECK(u32_capture == windows[0]);   /* the capture is kept */
    CHECK(GetClipCursor(&got) && got.left == 0 && got.top == 0 && got.right == (int)u32_screen_w &&
          got.bottom == (int)u32_screen_h);
    /* A later request does not bring the old rectangle back. */
    CHECK(ReleaseCapture() && SetCapture(windows[0]) == 0);
    const struct ciuki_message *ptr = last_sent(DESK_V3_POINTER);
    CHECK(ptr && desk_get32(ptr->data + 16) == DESK_V3_CAPTURE);
    /* Another program takes activation: everything is released, the window
     * is told with WM_CAPTURECHANGED (u32_capture is cleared first). */
    static const UINT released_all[1] = {0};
    event(lw, DESK_V3_POINTER_STATE, released_all, 1);
    u32_pump();
    CHECK(u32_capture == 0 && GetCapture() == 0);
    desk_reply_hook = 0;
    u32_input_exclusive = saved_exclusive; u32_capture = saved_capture; u32_foreground = saved_foreground;
    discard();
    puts("PASS fx-deskfocus USER: a pointer state the desktop reduces or releases resets the cursor clip (GetClipCursor reports the screen, no old rectangle is sent again), keeps a capture the desktop kept and ends one it released");
  }
  /* fx-deskfocus round 2: USER's own deactivation path follows the thread
   * input too. Deactivating the window that has the focus because another
   * window of THIS application is activated cancelled the pointer interaction
   * whatever the window's thread; Windows keeps capture and clip while
   * activation stays in the thread input (this thread, or an attached one:
   * Wine 10.0 server/queue.c thread_input, set_foreground_input) and ends
   * them when another thread input takes the foreground. The desktop names
   * the activated window's thread in DESK_V3_ACTIVATE (index). */
  {
    struct u32_window *lw = u32_window(windows[0]);
    HWND saved_exclusive = u32_input_exclusive, saved_capture = u32_capture, saved_foreground = u32_foreground;
    discard();
    u32_input_exclusive = 0; u32_capture = 0; u32_foreground = windows[0];
    desk_reply_hook = pointer_state_echo;
    DWORD me = u32_tid(), helper = 77001;
    CHECK(u32_thread_for(helper));
    POINT so = u32_surface_origin(lw);
    RECT r = {so.x, so.y, so.x + 60, so.y + 50}, got;
    for (UINT step = 0; step < 4; step++) {
      /* 0: same thread; 1: another thread, not attached; 2: attached; 3: detached again */
      if (step == 2) CHECK(AttachThreadInput(helper, me, 1));
      if (step == 3) CHECK(AttachThreadInput(helper, me, 0));
      u32_foreground = windows[0];
      SetFocus(windows[0]);
      CHECK(GetFocus() == windows[0]);
      CHECK(ClipCursor(&r) && SetCapture(windows[0]) == 0 && u32_capture == windows[0]);
      UINT away[3] = {0, 1, step == 0 ? me : helper};
      event(lw, DESK_V3_ACTIVATE, away, 3);
      u32_pump();
      BOOL kept = step == 0 || step == 2;
      printf("TRACE fx-deskfocus round 2 USER step=%u other=%s capture_kept=%d\n", step,
             step == 0 ? "same thread" : step == 2 ? "attached" : "unattached", u32_capture == windows[0]);
      CHECK(kept ? u32_capture == windows[0] && GetCapture() == windows[0] : u32_capture == 0 && GetCapture() == 0);
      CHECK(GetClipCursor(&got) && (kept ? EqualRect(&got, &r) : got.right == (int)u32_screen_w));
      if (kept) CHECK(ReleaseCapture() && ClipCursor(0));
      else CHECK(ClipCursor(0));
      discard();
    }
    u32_input_detach(helper);
    desk_reply_hook = 0;
    u32_input_exclusive = saved_exclusive; u32_capture = saved_capture; u32_foreground = saved_foreground;
    discard();
    puts("PASS fx-deskfocus round 2 USER: activation of another window keeps capture and clip inside the thread input (same thread, attached threads) and ends them for another thread input");
  }
  /* fx-deskfocus round 3 (lead decisions 1 and 2). SetCapture from a thread
   * whose input is not the foreground one is accepted and stays dormant in
   * its thread input until that input is activated (Wine 10.0
   * server/queue.c set_capture_window: shared->capture of the calling
   * thread's input, refused only for a window of another input;
   * find_hardware_message_window: honoured through the input of the window a
   * message is for), and WM_ACTIVATEAPP is per thread (win32u/input.c
   * set_active_window: old_thread != new_thread). The foreground window is
   * given another thread while the call is made. */
  {
    struct u32_window *lw = u32_window(windows[0]), *fw = u32_window(windows[1]);
    HWND saved_exclusive = u32_input_exclusive, saved_capture = u32_capture, saved_foreground = u32_foreground;
    discard();
    u32_input_exclusive = 0; u32_capture = 0;
    desk_reply_hook = pointer_state_echo;
    DWORD me = u32_tid(), helper = 77003, saved_tid = fw->tid;
    CHECK(u32_thread_for(helper));
    struct u32_thread *self = u32_existing_thread(me);
    CHECK(self);
    /* 1. Dormant: the foreground input is the helper's. */
    fw->tid = helper; u32_foreground = windows[1];
    UINT pointer = sent_count(DESK_V3_POINTER);
    CHECK(SetCapture(windows[0]) == 0);
    fw->tid = saved_tid;
    printf("TRACE fx-deskfocus round 3 USER dormant: slot=%d dormant=%d get=%d\n", u32_capture == windows[0],
           self->dormant_capture == windows[0], GetCapture() == windows[0]);
    CHECK(u32_capture == 0 && self->dormant_capture == windows[0] && GetCapture() == windows[0]);
    const struct ciuki_message *ptr = last_sent(DESK_V3_POINTER);
    CHECK(sent_count(DESK_V3_POINTER) == pointer + 1 && ptr && desk_get32(ptr->data + 16) == DESK_V3_CAPTURE);
    /* The foreground input's own events are not taken by it: a motion for
     * the other window reaches that window. */
    discard();
    ui_fixture_motion(windows[1], 5, 5);
    u32_pump();
    BOOL stolen = 0, own = 0;
    MSG m;
    while (PeekMessageA(&m, 0, 0, 0, PM_REMOVE)) {
      if (m.message == WM_MOUSEMOVE && m.hwnd == windows[0]) stolen = 1;
      if (m.message == WM_MOUSEMOVE && m.hwnd == windows[1]) own = 1;
    }
    CHECK(!stolen);
    (void)own;
    /* 2. Its input becomes the foreground one: the capture takes effect. */
    UINT act[3] = {1, 1, helper};
    event(lw, DESK_V3_ACTIVATE, act, 3);
    u32_pump();
    CHECK(u32_capture == windows[0] && self->dormant_capture == 0 && GetCapture() == windows[0]);
    CHECK(ReleaseCapture() && u32_capture == 0 && GetCapture() == 0);
    /* 3. A dormant capture is released by ReleaseCapture (capture alone on
     * the wire) and a window destroyed with one leaves no record. */
    fw->tid = helper; u32_foreground = windows[1];
    CHECK(SetCapture(windows[0]) == 0);
    fw->tid = saved_tid;
    pointer = sent_count(DESK_V3_POINTER);
    CHECK(ReleaseCapture() && GetCapture() == 0 && self->dormant_capture == 0 && u32_capture == 0);
    ptr = last_sent(DESK_V3_POINTER);
    CHECK(sent_count(DESK_V3_POINTER) == pointer + 1 && ptr && desk_get32(ptr->data + 16) == 0);
    /* 4. The desktop dropped the dormant state (another window of its input
     * replaced it): the record goes and the window hears WM_CAPTURECHANGED. */
    fw->tid = helper; u32_foreground = windows[1];
    CHECK(SetCapture(windows[0]) == 0);
    fw->tid = saved_tid;
    UINT traces_from = traces;
    static const UINT dropped[1] = {0};
    event(lw, DESK_V3_POINTER_STATE, dropped, 1);
    u32_pump();
    CHECK(self->dormant_capture == 0 && GetCapture() == 0);
    {
      BOOL told = 0;
      for (UINT i = traces_from; i < traces; i++)
        if (trace[i].h == windows[0] && trace[i].m == WM_CAPTURECHANGED) told = 1;
      CHECK(told);
    }
    /* 5. WM_ACTIVATEAPP follows the thread: this thread's window is
     * activated while another thread's window is the process's foreground
     * window (a helper-thread window), so the application is activated. */
    self->app_active = 0;
    fw->tid = helper; u32_foreground = windows[1];
    traces_from = traces;
    event(lw, DESK_V3_ACTIVATE, act, 3);
    u32_pump();
    fw->tid = saved_tid;
    printf("TRACE fx-deskfocus round 3 USER activateapp: gained=%d\n", traced_since(traces_from, windows[0], WM_ACTIVATEAPP, 1));
    CHECK(self->app_active && traced_since(traces_from, windows[0], WM_ACTIVATEAPP, 1));
    /* ...a deactivation and a new activation inside the thread do not send it
     * again... */
    traces_from = traces;
    UINT stay[3] = {0, 1, me};
    event(lw, DESK_V3_ACTIVATE, stay, 3);
    event(lw, DESK_V3_ACTIVATE, act, 3);
    u32_pump();
    for (UINT i = traces_from; i < traces; i++)
      CHECK(!(trace[i].m == WM_ACTIVATEAPP));
    /* ...and leaving the application sends WM_ACTIVATEAPP(FALSE). */
    UINT leave[3] = {0, 0, helper};
    traces_from = traces;
    event(lw, DESK_V3_ACTIVATE, leave, 3);
    u32_pump();
    printf("TRACE fx-deskfocus round 3 USER leave: app_active=%d told=%d\n", self->app_active,
           traced_since(traces_from, windows[0], WM_ACTIVATEAPP, 0));
    CHECK(!self->app_active && traced_since(traces_from, windows[0], WM_ACTIVATEAPP, 0));
    desk_reply_hook = 0;
    u32_input_exclusive = saved_exclusive; u32_capture = saved_capture; u32_foreground = saved_foreground;
    discard();
    u32_input_detach(helper);
    puts("PASS fx-deskfocus round 3 USER: SetCapture from a background thread input is accepted and dormant until its input is activated (ReleaseCapture, the desktop's drop and WM_CAPTURECHANGED), and WM_ACTIVATEAPP follows the thread, not the process");
  }
  printf("TRACE capture focus loss/resync cursor clip warp\n");
}
static void test_paint(void) {
  struct u32_window *w = u32_window(windows[0]);
  /* fx-hlrun: UpdateWindow also paints children that still need it; paint
   * what earlier steps left pending before measuring the damage records. */
  CHECK(UpdateWindow(windows[0]));
  ui_kernel_pause(20);
  u32_flush();
  ValidateRect(windows[0], 0);
  /* Creation-time message retrieval can already have painted the whole
   * window. Check preservation outside this update against that baseline. */
  uint32_t untouched=w32_u32(w->surface.pixels);
  outgoing_count = 0;
  ui_kernel_pause(20);
  RECT a = {1, 2, 4, 6}, b = {10, 10, 12, 12};
  CHECK(InvalidateRect(windows[0], &a, 0));
  CHECK(InvalidateRect(windows[0], &b, 0));
  CHECK(UpdateWindow(windows[0]));
  ui_kernel_pause(20);
  u32_flush();
  UINT damages = 0;
  for (UINT i = 0; i < outgoing_count; i++)
    if (outgoing[i].data[1] == DESK_DAMAGE) {
      UINT *expected =
          damages == 0 ? (UINT[4]){1, 2, 3, 4} : (UINT[4]){10, 10, 2, 2};
      UINT got[4];
      for (UINT j = 0; j < 4; j++)
        got[j] = desk_get32(outgoing[i].data + 16 + j * 4);
      if (damages >= 2) {
        /* fx-hlrun: UpdateWindow then repaints the child (5,5 20x20) that
         * the second rectangle invalidated too (no WS_CLIPCHILDREN). */
        CHECK(got[0] >= 5 && got[1] >= 5 && got[0] + got[2] <= 25 && got[1] + got[3] <= 25);
        damages++;
        continue;
      }
      for (UINT j = 0; j < 4; j++)
        CHECK(got[j] == expected[j]);
      damages++;
    }
  CHECK(damages == 2 || damages == 3);
  CHECK(w32_u32((uint8_t *)w->surface.pixels + 2 * w->surface.pitch + 4) ==
        0xaabbcc);
  CHECK(w32_u32(w->surface.pixels) == untouched);
  printf("TRACE paint damage: (1,2,3,4) (10,10,2,2), outside pixel preserved=%08x\n",untouched);
}
/* fx-uiperf: the Wise installer of trial upd13t boot 159 repainted its
 * progress bar (1x20 columns) and file names between two frames: every
 * rectangle of the update left as its own DESK_DAMAGE (1,500-1,750 messages
 * per 2 s, 18 presents a frame on the desktop). One frame's update now
 * leaves as at most U32_WIRE_RECTS (4) rectangles that cover every damaged
 * pixel; a few rectangles still leave exact (test_paint). */
static void test_uiperf_damage_wire(void) {
  CHECK(UpdateWindow(windows[0]));
  ui_kernel_pause(20);
  u32_flush();
  ValidateRect(windows[0], 0);
  ui_kernel_pause(20);
  u32_flush();
  RECT want[15];
  UINT n = 0;
  n = 1;
  want[0] = (RECT){30, 40, 50, 50};
  for (int k = 0; k < 7; k++) want[n++] = (RECT){30 + k * 6, 28, 34 + k * 6, 34}; /* a file name's runs */
  for (int k = 0; k < 7; k++) want[n++] = (RECT){30 + k * 6, 52, 34 + k * 6, 56};
  outgoing_count = 0;
  for (int x = 30; x < 50; x++) { RECT c = {x, 40, x + 1, 50}; CHECK(InvalidateRect(windows[0], &c, 0)); }
  for (UINT i = 1; i < n; i++) CHECK(InvalidateRect(windows[0], &want[i], 0));
  CHECK(UpdateWindow(windows[0]));
  ui_kernel_pause(20);
  u32_flush();
  RECT got[64];
  UINT sent = 0;
  for (UINT i = 0; i < outgoing_count; i++)
    if (outgoing[i].data[1] == DESK_DAMAGE && sent < 64) {
      UINT v[4];
      for (UINT j = 0; j < 4; j++) v[j] = desk_get32(outgoing[i].data + 16 + j * 4);
      got[sent++] = (RECT){(LONG)v[0], (LONG)v[1], (LONG)(v[0] + v[2]), (LONG)(v[1] + v[3])};
    }
  RECT client;
  CHECK(GetClientRect(windows[0], &client));
  printf("TRACE fx-uiperf update of %u rectangles left as %u DESK_DAMAGE (client %ldx%ld)\n", n, sent,
         (long)client.right, (long)client.bottom);
  CHECK(sent >= 1 && sent <= 4);
  for (UINT i = 0; i < n; i++) /* every damaged pixel is in a sent rectangle */
    for (LONG y = want[i].top; y < want[i].bottom && y < client.bottom; y++)
      for (LONG x = want[i].left; x < want[i].right && x < client.right; x++) {
        BOOL in = 0;
        for (UINT k = 0; k < sent && !in; k++) in = x >= got[k].left && x < got[k].right && y >= got[k].top && y < got[k].bottom;
        CHECK(in);
      }
  /* The region kept by u32_region_add is exact (no pixel outside the damage). */
  struct u32_region r = {0};
  for (UINT i = 0; i < n; i++) u32_region_add(&r, want[i]);
  u32_region_add(&r, (RECT){31, 41, 33, 45}); /* inside: no new piece */
  long long area = 0;
  for (UINT i = 0; i < r.n; i++) area += (long long)(r.r[i].right - r.r[i].left) * (r.r[i].bottom - r.r[i].top);
  CHECK(r.n == 15 && area == 20 * 10 + 14 * 4 * 6 - 7 * 4 * 2);
  u32_region_add(&r, (RECT){20, 30, 60, 60}); /* across the bar and the runs: only the pieces outside */
  area = 0;
  for (UINT i = 0; i < r.n; i++) area += (long long)(r.r[i].right - r.r[i].left) * (r.r[i].bottom - r.r[i].top);
  long long expect = 40 * 30;
  for (UINT i = 0; i < n; i++) {
    RECT x, cut = {20, 30, 60, 60};
    if (!IntersectRect(&x, &want[i], &cut)) expect += (long long)(want[i].right - want[i].left) * (want[i].bottom - want[i].top);
    else expect += (long long)(want[i].right - want[i].left) * (want[i].bottom - want[i].top) - (long long)(x.right - x.left) * (x.bottom - x.top);
  }
  CHECK(area == expect);
  puts("PASS fx-uiperf one frame's update leaves as at most 4 rectangles covering it; the kept region stays exact");
}
/* fx-explorerperf round 5 (lead: follow Windows). GetClipboardData waits for the owner's render: (1) a native owner that
 * answers RENDERING (a shell data object extracting files) is waited for without a limit once the desktop says WAIT,
 * here 40 s of the harness clock, past Windows' 30 s and every reply limit; (2) an owner that never answers is waited
 * for as long as Windows waits (DESK_CLIP_RENDER_NS, 30 s) and the call then gives up; (3) a WM_RENDERFORMAT handler
 * that returns without SetClipboardData declines the format at once (the reader does not wait 30 s), as Windows'
 * GetClipboardData returns NULL then; round 6: the format stays listed and is asked for again. */
static unsigned r5_polls; static int r5_answered, r5_rendered, r5_silent;
static void r5_native_owner(void) {
  if (!delayed_client || r5_silent) return;
  if (!r5_answered) {
    struct desk_clip_wire w={.op=DESK_CLIP_PUT,.format=delayed_get.format,.flags=DESK_CLIP_RENDERING},r; void *out=NULL;
    CHECK(!clip_request(&fixture_clip_store,FIXTURE_NATIVE_OWNER,&w,NULL,&r,&out)); free(out);
    struct desk_clip_wire wait={.kind=DESK_CLIP_WAIT,.op=DESK_CLIP_GET,.serial=delayed_get.serial,.format=delayed_get.format};
    fixture_clip_reply(&wait,NULL); r5_answered=1; return;
  }
  if (++r5_polls<40000 || r5_rendered) return;
  struct desk_clip_wire w={.op=DESK_CLIP_PUT,.format=delayed_get.format,.flags=DESK_CLIP_RENDERED,.bytes=6},r; void *out=NULL;
  CHECK(!clip_request(&fixture_clip_store,FIXTURE_NATIVE_OWNER,&w,"files",&r,&out)); free(out); out=NULL;
  CHECK(!clip_request(&fixture_clip_store,delayed_client,&delayed_get,NULL,&r,&out));
  fixture_clip_reply(&r,out); free(out); delayed_client=0; r5_rendered=1;
}
static void r5_native_promise(UINT format) {
  struct desk_clip_wire w={.op=DESK_CLIP_OPEN},r; void *out=NULL;
  CHECK(!clip_request(&fixture_clip_store,FIXTURE_NATIVE_OWNER,&w,NULL,&r,&out));
  w.op=DESK_CLIP_EMPTY; CHECK(!clip_request(&fixture_clip_store,FIXTURE_NATIVE_OWNER,&w,NULL,&r,&out));
  w=(struct desk_clip_wire){.op=DESK_CLIP_PUT,.format=format,.flags=DESK_CLIP_DELAYED};
  CHECK(!clip_request(&fixture_clip_store,FIXTURE_NATIVE_OWNER,&w,NULL,&r,&out));
  w=(struct desk_clip_wire){.op=DESK_CLIP_CLOSE}; CHECK(!clip_request(&fixture_clip_store,FIXTURE_NATIVE_OWNER,&w,NULL,&r,&out));
}
static void test_clip_render_waits(void) {
  UINT hdrop=15;   /* CF_HDROP: what Files promises while it extracts */
  /* 1. WAIT: no limit while the owner renders */
  r5_native_promise(hdrop); r5_polls=0; r5_answered=r5_rendered=r5_silent=0;
  ui_kernel_schedule(r5_native_owner);
  CHECK(OpenClipboard(windows[0]));
  DWORD start=u32_ticks();
  HANDLE files=GetClipboardData(hdrop);
  DWORD waited=u32_ticks()-start;
  CHECK(files && !memcmp(GlobalLock(files),"files",6) && r5_answered && r5_rendered);
  CHECK(waited>=40000);   /* past DESK_CLIP_GET_REPLY_NS: the WAIT lifted the reply limit */
  CHECK(CloseClipboard());
  printf("PASS fx-explorerperf round 5 USER: GetClipboardData waits for an owner that renders (WAIT) %u ms of the clock, then gets the files\n",(unsigned)waited);
  /* 2. an owner that never answers: waited for as long as Windows (30 s), then given up */
  r5_native_promise(hdrop); r5_silent=1;
  CHECK(OpenClipboard(windows[0]));
  start=u32_ticks();
  SetLastError(0); HANDLE none=GetClipboardData(hdrop);
  waited=u32_ticks()-start;
  CHECK(!none && waited>=(DWORD)(DESK_CLIP_RENDER_NS/1000000u) && waited<=(DWORD)(DESK_CLIP_GET_REPLY_NS/1000000u)+2);
  CHECK(CloseClipboard());
  ui_kernel_schedule(0); delayed_client=0; r5_silent=0;
  printf("PASS fx-explorerperf round 5 USER: an owner that never renders is waited for %u ms (Windows' 30 s), then GetClipboardData fails\n",(unsigned)waited);
  /* 3. WM_RENDERFORMAT returns without SetClipboardData: declined at once */
  CHECK(OpenClipboard(windows[0]) && EmptyClipboard());
  g5_silent_format=RegisterClipboardFormatA("Round 5 silent"); CHECK(g5_silent_format>=0xc000);
  SetLastError(0); CHECK(!SetClipboardData(g5_silent_format,0) && !GetLastError()); CHECK(CloseClipboard());
  CHECK(IsClipboardFormatAvailable(g5_silent_format));
  peer=1; ui_kernel_schedule(schedule_peer); ui_kernel_switch(1);
  CHECK(OpenClipboard(windows[1]));
  start=u32_ticks(); unsigned renders=g5_silent_renders;
  HANDLE silent=GetClipboardData(g5_silent_format);
  waited=u32_ticks()-start;
  CHECK(!silent && g5_silent_renders==renders+1 && waited<(DWORD)(DESK_CLIP_REPLY_NS/1000000u));
  /* fx-explorerperf round 6 (lead decision 3, follow Windows): the declined format stays listed and the next
   * GetClipboardData sends WM_RENDERFORMAT again */
  CHECK(IsClipboardFormatAvailable(g5_silent_format));
  CHECK(!GetClipboardData(g5_silent_format) && g5_silent_renders==renders+2);
  CHECK(CloseClipboard());
  ui_kernel_switch(0); ui_kernel_schedule(0); peer=1;
  CHECK(OpenClipboard(windows[0]) && EmptyClipboard() && CloseClipboard());
  g5_silent_format=0;
  printf("PASS fx-explorerperf round 5 USER: a WM_RENDERFORMAT that renders nothing declines the format at once (%u ms)\n",(unsigned)waited);
  puts("PASS fx-explorerperf round 6 USER: the declined format stays listed and the next GetClipboardData asks the owner again");
}
static void test_clipboard(void) {
  CHECK(OpenClipboard(windows[0]));
  CHECK(!OpenClipboard(windows[0]));
  CHECK(EmptyClipboard());
  HANDLE text = GlobalAlloc(2, 4);
  memcpy(GlobalLock(text), "hi\xe8", 4);
  CHECK(SetClipboardData(CF_TEXT, text) == text);
  CHECK(IsClipboardFormatAvailable(CF_UNICODETEXT));
  HANDLE wide = GetClipboardData(CF_UNICODETEXT);
  CHECK(wide);
  WCHAR *chars = GlobalLock(wide);
  CHECK(chars[0] == 'h' && chars[1] == 'i' && chars[2] == 0xe8 &&
        chars[3] == 0);
  CHECK(CloseClipboard());
  ui_kernel_switch(2);
  CHECK(OpenClipboard(windows[2]));
  HANDLE other = GetClipboardData(CF_TEXT);
  CHECK(other && !strcmp(GlobalLock(other), "hi\xe8"));
  CHECK(CloseClipboard());
  ui_kernel_switch(0);
  CHECK(OpenClipboard(windows[0]));
  CHECK(EmptyClipboard());
  CHECK(CloseClipboard());
  /* A native producer uses the very same store as USER. */
  DWORD sequence=GetClipboardSequenceNumber();
  struct desk_clip_wire request={.op=DESK_CLIP_OPEN},reply; void *data=NULL;
  CHECK(!clip_request(&fixture_clip_store,999,&request,NULL,&reply,&data));
  request.op=DESK_CLIP_EMPTY; CHECK(!clip_request(&fixture_clip_store,999,&request,NULL,&reply,&data));
  static const uint8_t native_text[]={'n',0,'a',0,'t',0,'i',0,'v',0,'e',0,0xe8,0,0,0};
  request=(struct desk_clip_wire){.op=DESK_CLIP_PUT,.format=13,.bytes=sizeof(native_text)};
  CHECK(!clip_request(&fixture_clip_store,999,&request,native_text,&reply,&data));
  request=(struct desk_clip_wire){.op=DESK_CLIP_CLOSE}; CHECK(!clip_request(&fixture_clip_store,999,&request,NULL,&reply,&data));
  CHECK(GetClipboardSequenceNumber()>sequence && OpenClipboard(windows[0]));
  HANDLE native=GetClipboardData(CF_TEXT); CHECK(native && !strcmp(GlobalLock(native),"native\xe8")); CHECK(CloseClipboard());
  /* Registered formats are mapped by name across independent ID tables. */
  UINT registered=RegisterClipboardFormatA("G5 format"); CHECK(registered>=0xc000);
  CHECK(OpenClipboard(windows[0]) && EmptyClipboard());
  HANDLE bytes=GlobalAlloc(2,4); memcpy(GlobalLock(bytes),"g5!",4);
  CHECK(SetClipboardData(registered,bytes)==bytes && IsClipboardFormatAvailable(registered));
  CHECK(CloseClipboard() && OpenClipboard(windows[0]));
  HANDLE got=GetClipboardData(registered); CHECK(got && !strcmp(GlobalLock(got),"g5!"));
  CHECK(CloseClipboard());
  CHECK(OpenClipboard(windows[0]) && EmptyClipboard());
  SetLastError(0); CHECK(!SetClipboardData(CF_TEXT,0) && !GetLastError()); CHECK(CloseClipboard());
  peer=2; ui_kernel_schedule(schedule_peer);
  ui_kernel_switch(2); CHECK(OpenClipboard(windows[2]));
  HANDLE delayed=GetClipboardData(CF_TEXT); CHECK(delayed && !strcmp(GlobalLock(delayed),"later") && g5_render_count==1);
  CHECK(CloseClipboard()); ui_kernel_switch(0); ui_kernel_schedule(0); peer=1;
  CHECK(OpenClipboard(windows[0]) && EmptyClipboard() && CloseClipboard());
  UINT promised=RegisterClipboardFormatA("G5 delayed"); CHECK(promised>=0xc000);
  CHECK(OpenClipboard(windows[0]) && EmptyClipboard());
  SetLastError(0); CHECK(!SetClipboardData(promised,0) && !GetLastError());
  CHECK(!SetClipboardData(CF_TEXT,0) && !GetLastError()); CHECK(CloseClipboard());
  CHECK(OpenClipboard(windows[0]));
  CHECK(GetClipboardData(promised) && GetClipboardData(CF_TEXT) && !u32_clip_has_delayed());
  CHECK(g5_render_count==3 && EmptyClipboard() && CloseClipboard());
  g5_all_window=CreateWindowExA(0,"USER fixture","Clipboard owner",WS_VISIBLE,50,50,100,100,0,0,0,0);
  CHECK(g5_all_window && OpenClipboard(g5_all_window) && EmptyClipboard());
  SetLastError(0); CHECK(!SetClipboardData(CF_TEXT,0) && !GetLastError()); CHECK(CloseClipboard());
  CHECK(DestroyWindow(g5_all_window) && g5_all_count==1 && !GetClipboardOwner());
  g5_all_window=0;
  CHECK(OpenClipboard(windows[0])); HANDLE all=GetClipboardData(CF_TEXT);
  CHECK(all && !strcmp(GlobalLock(all),"all!")); CHECK(EmptyClipboard() && CloseClipboard());
  printf("TRACE G5 WM_RENDERALLFORMATS owner destruction preserves rendered bytes and releases original blocks\n");
  struct w32r_reply retired;
  CHECK(!u32_directory(W32R_CLIP_GET,0,u32_tid(),CF_TEXT,0,"",0,0,&retired,0,0) && GetLastError()==120);
  printf("TRACE G5 native to Win32 text, shared sequence, registered formats, cross-thread delayed WM_RENDERFORMAT, retired second store refused\n");
  printf("TRACE clipboard ownership copied UTF-16 and cross-process text\n");
}
static UINT hook_order[8], hook_calls, timer_calls, enum_count;
static LRESULT W32API hook_old(int code, WPARAM wp, LPARAM lp) {
  hook_order[hook_calls++] = 1;
  return CallNextHookEx(0, code, wp, lp);
}
static LRESULT W32API hook_new(int code, WPARAM wp, LPARAM lp) {
  hook_order[hook_calls++] = 2;
  return CallNextHookEx(0, code, wp, lp);
}
static void W32API timer_callback(HWND hwnd, UINT message, uintptr_t id,
                                  DWORD time) {
  (void)hwnd;
  (void)id;
  CHECK(message == WM_TIMER && time == u32_ticks());
  timer_calls++;
}
static BOOL W32API enumerate(HWND h, LPARAM unused) {
  (void)unused;
  CHECK(IsWindow(h));
  enum_count++;
  return 1;
}
extern BOOL W32API WinHelpA(HWND,const char *,UINT,uintptr_t);
extern int W32API GetDlgCtrlID(HWND);
extern BOOL W32API WinHelpW(HWND,const WCHAR *,UINT,uintptr_t);
extern HWND W32API CiukiHtmlHelpA(HWND,const char *,UINT,uintptr_t);
extern HWND W32API CiukiHtmlHelpW(HWND,const WCHAR *,UINT,uintptr_t);
#ifndef U32_TEST_EXTERNAL_MODULES
static unsigned char help_wire_copy[1024];
static size_t help_wire_size;
static LRESULT W32API help_wine_receiver(HWND h,UINT message,WPARAM wp,LPARAM lp)
{
    (void)wp;
    if(message==WM_COPYDATA) {
        const COPYDATASTRUCT *copy=(const void *)lp;
        CHECK(copy && copy->dwData==CIUKI_WINHELP_MAGIC && copy->cbData<=sizeof(help_wire_copy));
        help_wire_size=copy->cbData;memcpy(help_wire_copy,copy->lpData,copy->cbData);return 1;
    }
    return DefWindowProcA(h,message,wp,lp);
}
static void test_help_requests(void)
{
    host_help=1;
    UINT before=outgoing_count;
    CHECK(WinHelpA(0,"guide.hlp",1,42));
    struct desk_packet broker; struct desk_help_request broker_request;
    CHECK(desk_parse(&outgoing[outgoing_count-1],1,0,&broker) && !broker.window_id && !broker.generation &&
          desk_help_decode(broker.argument,&broker_request) && broker_request.context==42);
    for (UINT k=before;k<outgoing_count;k++) CHECK(outgoing[k].data[1]!=DESK_CREATE_WINDOW);
    CHECK(WinHelpA(0,0,2,0));
    CHECK(!WinHelpA((HWND)(uintptr_t)0x123,"guide.hlp",1,42) && GetLastError()==1400);
    CHECK(WinHelpA(windows[0],"guide.hlp",1,42));
    struct desk_packet p; struct desk_help_request r;
    CHECK(desk_parse(&outgoing[outgoing_count-1],1,0,&p) && p.opcode==DESK_LAUNCH && desk_help_decode(p.argument,&r));
    CHECK(r.format==1 && r.command==1 && r.context==42 && !strcmp(r.path,"/Help/guide.hlp"));
    /* fx-bc-acc1 HP-5: the winuser.h command numbers (Wine include/winuser.rh). HELP_WM_HELP is 0xc;
     * 0xd is HELP_SETPOPUP_POS, whose dwData is a position, never a control map. */
    DWORD controls[]={ (DWORD)GetDlgCtrlID(child),42,0,0 };
    CHECK(WinHelpA(child,"guide.hlp",0xc,(uintptr_t)controls));
    CHECK(desk_parse(&outgoing[outgoing_count-1],1,0,&p) && desk_help_decode(p.argument,&r) && r.command==8 && r.context==42);
    before=outgoing_count;
    CHECK(WinHelpA(child,"guide.hlp",0xd,0x00200010u) && outgoing_count==before);   /* Y03: position stored for the next popup */
    controls[1]=UINT32_MAX;
    CHECK(!WinHelpA(child,"guide.hlp",0xc,(uintptr_t)controls) && GetLastError()==2);
    CHECK(!WinHelpA(child,"guide.hlp",0xa,(uintptr_t)controls) && GetLastError()==2);
    controls[1]=43;
    PostMessageA(child,WM_KEYDOWN,VK_DOWN,0); PostMessageA(child,WM_KEYDOWN,VK_RETURN,0);
    CHECK(WinHelpA(child,"guide.hlp",0xa,(uintptr_t)controls));   /* HELP_CONTEXTMENU: "What's This?" chosen */
    CHECK(desk_parse(&outgoing[outgoing_count-1],1,0,&p) && desk_help_decode(p.argument,&r) && r.command==8 && r.context==43);
    const WCHAR widefile[]={'D',':','\\','G','u','i','d','e','.','h','l','p',0};
    const WCHAR widekey[]={'O','v','e','r','v','i','e','w',0};
    CHECK(WinHelpW(windows[0],widefile,0x101,(uintptr_t)widekey));   /* HELP_KEY */
    CHECK(desk_parse(&outgoing[outgoing_count-1],1,0,&p) && desk_help_decode(p.argument,&r));
    CHECK(r.command==0x101 && !strcmp(r.path,"/mnt/D/Guide.hlp") && !strcmp(r.query,"Overview"));
    CHECK(!WinHelpA(windows[0],"missing.hlp",1,42) && GetLastError()==2);
    CHECK(!WinHelpA(windows[0],"guide.hlp",0xffff,0) && GetLastError()==120);
    CHECK(!WinHelpA(windows[0],"guide.hlp",0x101,0) && GetLastError()==87);
    /* HELP_CONTENTS/HELP_INDEX ignore dwData ("set to 0") and show the contents topic. */
    CHECK(WinHelpA(windows[0],"guide.hlp",3,0));
    CHECK(desk_parse(&outgoing[outgoing_count-1],1,0,&p) && desk_help_decode(p.argument,&r) && r.command==3 && !r.query[0]);
    /* HELP_SETCONTENTS chooses that topic for the file; nothing is shown until HELP_CONTENTS. */
    before=outgoing_count;
    CHECK(WinHelpA(windows[0],"guide.hlp",5,77) && outgoing_count==before);
    CHECK(WinHelpA(windows[0],"guide.hlp",3,0));
    CHECK(desk_parse(&outgoing[outgoing_count-1],1,0,&p) && desk_help_decode(p.argument,&r) && r.command==1 && r.context==77);
    CHECK(WinHelpA(windows[0],"guide.hlp",0xb,0));   /* HELP_FINDER */
    CHECK(desk_parse(&outgoing[outgoing_count-1],1,0,&p) && desk_help_decode(p.argument,&r) && r.command==0xb);
    CHECK(WinHelpA(windows[0],"guide.hlp",0x8000|1,42));   /* HELP_TCARD | HELP_CONTEXT */
    CHECK(desk_parse(&outgoing[outgoing_count-1],1,0,&p) && desk_help_decode(p.argument,&r) && r.command==1 && r.context==42);
    CHECK(WinHelpA(windows[0],"guide.hlp",4,0));   /* HELP_HELPONHELP: the built-in "Using Help" topic */
    CHECK(desk_parse(&outgoing[outgoing_count-1],1,0,&p) && p.opcode==DESK_LAUNCH && !strcmp(p.argument,"topic:help"));
    struct { DWORD size; char table; char phrase[8]; } multikey={14,'V',"Volume"};
    CHECK(WinHelpA(windows[0],"guide.hlp",0x201,(uintptr_t)&multikey));   /* HELP_MULTIKEY */
    CHECK(desk_parse(&outgoing[outgoing_count-1],1,0,&p) && desk_help_decode(p.argument,&r) && r.command==0x201 && !strcmp(r.query,"VVolume"));
    struct { DWORD size; WCHAR table; WCHAR phrase[4]; } multiwide={14,'V',{'R','u','n',0}};
    CHECK(WinHelpW(windows[0],widefile,0x201,(uintptr_t)&multiwide));
    CHECK(desk_parse(&outgoing[outgoing_count-1],1,0,&p) && desk_help_decode(p.argument,&r) && !strcmp(r.query,"VRun"));
    multikey.table='1';
    CHECK(!WinHelpA(windows[0],"guide.hlp",0x201,(uintptr_t)&multikey) && GetLastError()==87);
    int wininfo[7]={(int)sizeof(wininfo),0,0,512,512,1,0};
    before=outgoing_count;
    CHECK(!WinHelpA(windows[0],"guide.hlp",0x203,(uintptr_t)wininfo) && GetLastError()==120 && outgoing_count==before);
    CHECK(WinHelpA(windows[0],0,2,0));
    HWND proxy=CiukiHtmlHelpA(windows[0],"guide.chm::/first.htm",0,0);
    CHECK(proxy && IsWindow(proxy));
    CHECK(desk_parse(&outgoing[outgoing_count-1],1,0,&p) && desk_help_decode(p.argument,&r));
    CHECK(r.format==2 && !strcmp(r.query,"/first.htm"));
    CHECK(CiukiHtmlHelpA(windows[0],"guide.chm",15,42)==proxy);
    const WCHAR widechm[]={'g','u','i','d','e','.','c','h','m',0};
    CHECK(CiukiHtmlHelpW(windows[0],widechm,2,(uintptr_t)widekey)==proxy);
    /* fx-bc-acc1 HP-5: HH_KEYWORD_LOOKUP / HH_ALINK_LOOKUP (HH_AKLINK), HH_SAFE_DISPLAY_TOPIC, HH_GET_WIN_HANDLE,
     * HH_INITIALIZE and HH_PRETRANSLATEMESSAGE as htmlhelp.h defines them. */
    struct { int cbStruct, fReserved; const char *keywords,*url,*message,*title,*window; int index_on_fail; } link=
        {(int)sizeof(link),0,"Overview;Setup",0,0,0,0,1};
    CHECK(CiukiHtmlHelpA(windows[0],"guide.chm",0xd,(uintptr_t)&link)==proxy);
    CHECK(desk_parse(&outgoing[outgoing_count-1],1,0,&p) && desk_help_decode(p.argument,&r) && r.format==2 && r.command==0xd &&
          !strcmp(r.query,"Overview;Setup"));
    struct { int cbStruct, fReserved; const WCHAR *keywords,*url,*message,*title,*window; int index_on_fail; } wlink=
        {(int)sizeof(wlink),0,widekey,0,0,0,0,1};
    CHECK(CiukiHtmlHelpW(windows[0],widechm,0x13,(uintptr_t)&wlink)==proxy);
    CHECK(desk_parse(&outgoing[outgoing_count-1],1,0,&p) && desk_help_decode(p.argument,&r) && r.command==0x13 && !strcmp(r.query,"Overview"));
    link.cbStruct=4;
    CHECK(!CiukiHtmlHelpA(windows[0],"guide.chm",0xd,(uintptr_t)&link) && GetLastError()==87);
    CHECK(CiukiHtmlHelpA(windows[0],"guide.chm",0x20,(uintptr_t)"/second.htm")==proxy);
    CHECK(desk_parse(&outgoing[outgoing_count-1],1,0,&p) && desk_help_decode(p.argument,&r) && r.command==0 && !strcmp(r.query,"/second.htm"));
    CHECK(CiukiHtmlHelpA(0,0,6,(uintptr_t)"main")==proxy);
    DWORD cookie=0; before=outgoing_count;
    CHECK(!CiukiHtmlHelpA(0,0,0x1c,(uintptr_t)&cookie) && cookie && !CiukiHtmlHelpA(0,0,0xfd,0) && outgoing_count==before);
    CHECK(!CiukiHtmlHelpA(0,0,0x1d,cookie));
    CHECK(!CiukiHtmlHelpA(windows[0],0,18,0) && !IsWindow(proxy));
    CHECK(UnregisterClassA("CiukiHtmlHelpProxy",0));
    /* The installed Wine receiver uses copied argument bytes, including the
     * ANSI conversion of pointer-bearing Unicode structures. */
    WNDCLASSA help_class={.lpfnWndProc=help_wine_receiver,.lpszClassName="MS_WINHELP"};
    CHECK(RegisterClassA(&help_class));
    HWND wine=CreateWindowExA(0,"MS_WINHELP","Help",WS_POPUP,0,0,400,300,0,0,0,0);
    CHECK(wine);host_wine_help=1;
    struct ciuki_winhelp_request received;
    CHECK(WinHelpA(windows[0],"guide.hlp",0x102,(uintptr_t)"Contents();Back()"));
    CHECK(ciuki_wh_decode(help_wire_copy,help_wire_size,&received) && received.command==0x102 &&
          !received.value && !strcmp(received.filename,"C:\\Help\\guide.hlp") &&
          !strcmp((const char *)received.data,"Contents();Back()"));
    struct { int size,x,y,dx,dy,show;WCHAR member[8]; } position={sizeof(position),256,128,512,256,1,{'s','i','d','e',0}};
    CHECK(WinHelpW(windows[0],widefile,0x203,(uintptr_t)&position));
    CHECK(ciuki_wh_decode(help_wire_copy,help_wire_size,&received) && received.command==0x203 && received.data_bytes==29 &&
          ciuki_wh_u32(received.data)==29 && ciuki_wh_u32(received.data+4)==256 &&
          !strcmp((const char *)received.data+24,"side"));
    CHECK(WinHelpW(windows[0],widefile,0x201,(uintptr_t)&multiwide));
    CHECK(ciuki_wh_decode(help_wire_copy,help_wire_size,&received) && received.data[4]=='V' &&
          !strcmp((const char *)received.data+5,"Run"));
    controls[1]=42;
    CHECK(WinHelpA(child,"guide.hlp",0xc,(uintptr_t)controls));
    CHECK(ciuki_wh_decode(help_wire_copy,help_wire_size,&received) && received.command==8 && received.value==42 && !received.data_bytes);
    CHECK(WinHelpA(child,0,0xd,0x00200010));
    CHECK(ciuki_wh_decode(help_wire_copy,help_wire_size,&received) && received.command==0xd && received.value==0x00200010);
    CHECK(WinHelpA(windows[0],0,2,0));
    CHECK(DestroyWindow(wine) && UnregisterClassA("MS_WINHELP",0));host_wine_help=0;
    puts("PASS fx-winhelp USER Wine COPYDATA routing, macros, control maps and structured Unicode arguments");
    host_help=0;
    puts("TRACE WinHelp A/W and HtmlHelp A/W native topic, context, keyword, missing file, reuse and close bridge");
}
#endif
static void test_extras(void) {
  /* fx-bc-w32q: out-of-range positions and sizes are clamped, not refused,
   * as Windows does (Wine 10.0 win32u/window.c calc_winpos/create_window);
   * USER keeps its +-8192 position and 2048-pixel surface bounds. */
  RECT before_extreme;
  CHECK(GetWindowRect(windows[0], &before_extreme));
  CHECK(SetWindowPos(windows[0], 0, 0x7fffffff, -32000, 0, 0,
                     SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE));
  RECT extreme;
  CHECK(GetWindowRect(windows[0], &extreme) && extreme.left == 8192 && extreme.top == -8192);
  CHECK(SetWindowPos(windows[0], 0, before_extreme.left, before_extreme.top, 0, 0,
                     SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE));
  HWND negative = CreateWindowExA(0, "USER fixture", "negative", WS_CHILD, 4, 4, -8, -3,
                                  windows[0], 0, 0, 0);
  RECT empty;
  CHECK(negative && GetWindowRect(negative, &empty) && empty.right == empty.left &&
        empty.bottom == empty.top);
  CHECK(SetWindowPos(negative, 0, 0, 0, -5, 3000, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE) &&
        GetWindowRect(negative, &empty) && empty.right == empty.left &&
        empty.bottom - empty.top == 2048);
  CHECK(DestroyWindow(negative));
  HWND outside = CreateWindowExA(0, "USER fixture", "outside", WS_CHILD, 300,
                                 300, 20, 20, windows[0], 0, 0, 0);
  CHECK(outside);
  CHECK(ScrollWindow(outside, 1, 1, 0, 0));
  CHECK(ScrollWindow(windows[0], 0x7fffffff, (int)0x80000000, 0, 0));
  ValidateRect(windows[0], 0);
  CHECK(DestroyWindow(outside));

  MSG msg;
  HANDLE old = SetWindowsHookExA(3, hook_old, 0, u32_tid()),
         new = SetWindowsHookExA(3, hook_new, 0, u32_tid());
  CHECK(old && new);
  CHECK(PostMessageA(windows[0], WM_USER + 50, 0, 0));
  CHECK(PeekMessageA(&msg, windows[0], WM_USER + 50, WM_USER + 50, 1));
  CHECK(hook_calls == 2 && hook_order[0] == 2 && hook_order[1] == 1);
  CHECK(UnhookWindowsHookEx(old) && UnhookWindowsHookEx(new));
  CHECK(!SetWindowsHookExA(13, hook_new, 0, 0) && GetLastError() == 120);
  uintptr_t timer = SetTimer(0, 0, 1, timer_callback);
  CHECK(timer);
  ui_kernel_pause(100);
  CHECK(PeekMessageA(&msg, (HWND)(intptr_t)-1, WM_TIMER, WM_TIMER, 0));
  CHECK(PeekMessageA(&msg, (HWND)(intptr_t)-1, WM_TIMER, WM_TIMER, 1));
  DispatchMessageA(&msg);
  CHECK(timer_calls == 1);
  CHECK(!PeekMessageA(&msg, (HWND)(intptr_t)-1, WM_TIMER, WM_TIMER, 1));
  CHECK(KillTimer(0, timer));
  CHECK(EnumWindows(enumerate, 0) && enum_count == 3);
  enum_count = 0;
  CHECK(EnumChildWindows(windows[0], enumerate, 0) && enum_count == 1);
  CHECK(FindWindowA("USER fixture", "relay title") == windows[1]);
  reject_opcode = DESK_CREATE_WINDOW;
  UINT before = traces;
  CHECK(!CreateWindowExA(0, "USER fixture", "refused", WS_VISIBLE | WS_CAPTION,
                         0, 0, 50, 50, 0, 0, 0, 0) &&
        GetLastError() == 8);
  CHECK(traces == before);
  HICON ciuki = LoadIconA(0, (char *)(uintptr_t)32512),
        warning = LoadIconA(0, (char *)(uintptr_t)32515);
  CHECK(ciuki && warning && ciuki != warning);
  CHECK(LoadIconA(0, (char *)(uintptr_t)32512) == ciuki);
  CHECK(DestroyIcon(ciuki) && DestroyIcon(warning));
  uint8_t nonclient[340] = {0};
  w32_put32(nonclient, 340);
  /* fx-syscolor round 2: iCaptionHeight 20 = SM_CYCAPTION 21 - SM_CYBORDER. */
  CHECK(SystemParametersInfoA(41, 340, nonclient, 0) &&
        w32_u32(nonclient + 20) == 20 && GetSystemMetrics(4) == 21 &&
        !strcmp((char *)nonclient + 52, "MS Sans Serif"));
  UINT lose[2] = {0, 1};
  struct u32_window *other = u32_window(windows[1]);
  event(other, DESK_V3_ACTIVATE, lose, 2);
  u32_pump();
  ui_kernel_switch(1);
  PeekMessageA(&msg, 0, 0, 0, QS_SENDMESSAGE << 16);
  ui_kernel_switch(0);
  printf("TRACE hooks LIFO timer callback global enumeration desktop rejection "
         "standard icons metrics thread routing\n");
}

/* fx-hlrun: WH_CBT as MFC uses it (AfxHookWindowCreate subclasses each new
 * window in HCBT_CREATEWND, before its first message) and the other CBT
 * codes with their refusals. */
struct cbt_call { int code; WPARAM wp; LPARAM lp; };
static struct cbt_call cbt_seen[64];
static UINT cbt_count, cbt_refuse, cbt_nccreate_subclassed, cbt_oversize;
static WNDPROC cbt_original;
static HWND cbt_subclassed;
static char cbt_class[32];
static WCHAR cbt_wide_class[32];
static LRESULT W32API cbt_subclass(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  if (m == WM_NCCREATE && h == cbt_subclassed)
    cbt_nccreate_subclassed++;
  return CallWindowProcA(cbt_original, h, m, wp, lp);
}
static LRESULT W32API cbt_hook(int code, WPARAM wp, LPARAM lp) {
  if (cbt_count < 64)
    cbt_seen[cbt_count++] = (struct cbt_call){code, wp, lp};
  if (code == 3 /* HCBT_CREATEWND */) {
    CREATESTRUCTA *cs = *(CREATESTRUCTA **)lp;
    snprintf(cbt_class, sizeof(cbt_class), "%s", cs->lpszClass);
    if (cbt_oversize)
      cs->cx = 5000; /* a size USER refuses: creation fails after the hook */
    if (!cbt_subclassed) {
      cbt_subclassed = (HWND)wp;
      /* The fixture is not position independent: code addresses fit in a LONG. */
      cbt_original = (WNDPROC)(uintptr_t)(DWORD)SetWindowLongA((HWND)wp, GWL_WNDPROC, (LONG)(uintptr_t)cbt_subclass);
    }
  }
  if (cbt_refuse == (UINT)code + 1)
    return 1;
  return CallNextHookEx(0, code, wp, lp);
}
static LRESULT W32API cbt_hook_wide(int code, WPARAM wp, LPARAM lp) {
  if (code == 3) {
    /* CREATESTRUCTW: the class name pointer follows the window name. */
    const struct { void *params; HINSTANCE i; HANDLE menu; HWND parent; int cy, cx, y, x; LONG style;
                   const WCHAR *name, *klass; DWORD ex; } *cs = *(void **)lp;
    for (UINT i = 0; i < 31 && cs->klass[i]; i++)
      cbt_wide_class[i] = cs->klass[i];
  }
  return CallNextHookEx(0, code, wp, lp);
}
static UINT trace_index(HWND h, UINT m);
static UINT cbt_find(int code, WPARAM wp) {
  for (UINT i = 0; i < cbt_count; i++)
    if (cbt_seen[i].code == code && cbt_seen[i].wp == wp)
      return i + 1;
  return 0;
}
static void test_cbt(void) {
  extern HANDLE W32API SetWindowsHookExW(int, HOOKPROC, HINSTANCE, DWORD);
  HANDLE hook = SetWindowsHookExA(5, cbt_hook, 0, u32_tid());
  CHECK(hook);
  traces = 0;
  HWND w = CreateWindowExA(0, "USER fixture", "cbt", WS_CAPTION, 40, 40, 60, 60, 0, 0, 0, 0);
  CHECK(w && w == cbt_subclassed && cbt_nccreate_subclassed == 1 && !strcmp(cbt_class, "USER fixture"));
  UINT created = cbt_find(3, (WPARAM)w);
  CHECK(created && trace_index(w, WM_NCCREATE) < 9999);
  /* A refused creation: no window, no message. */
  cbt_refuse = 3 + 1;
  cbt_count = 0;
  traces = 0;
  CHECK(!CreateWindowExA(0, "USER fixture", "refused", WS_CAPTION, 0, 0, 30, 30, 0, 0, 0, 0));
  CHECK(cbt_count >= 1 && cbt_seen[0].code == 3);
  HWND refused = (HWND)cbt_seen[0].wp;
  for (UINT i = 0; i < traces; i++)
    CHECK(trace[i].h != refused);
  CHECK(!IsWindow(refused));
  cbt_refuse = 0;
  /* fx-hlrun: a creation that fails after the hook saw the window ends it
   * with WM_NCDESTROY (MFC detaches the CWnd it attached in the hook). */
  cbt_oversize = 1;
  cbt_count = 0;
  traces = 0;
  CHECK(!CreateWindowExA(0, "USER fixture", "oversize", WS_CAPTION, 0, 0, 30, 30, 0, 0, 0, 0));
  HWND failed = (HWND)cbt_seen[0].wp;
  CHECK(cbt_count >= 1 && cbt_seen[0].code == 3 && trace_index(failed, WM_NCDESTROY) < 9999 &&
        trace_index(failed, WM_NCCREATE) == 9999 && !IsWindow(failed));
  cbt_oversize = 0;
  /* HCBT_MINMAX (lParam: the show command) and its refusal. */
  cbt_count = 0;
  ShowWindow(w, 3 /* SW_MAXIMIZE */);
  CHECK(cbt_find(1, (WPARAM)w) && cbt_seen[cbt_find(1, (WPARAM)w) - 1].lp == 3 && IsZoomed(w));
  cbt_refuse = 1 + 1;
  ShowWindow(w, 6 /* SW_MINIMIZE */);
  CHECK(!IsIconic(w) && IsZoomed(w));
  cbt_refuse = 0;
  ShowWindow(w, 9 /* SW_RESTORE */);
  CHECK(!IsZoomed(w));
  /* HCBT_SYSCOMMAND from DefWindowProc; a refusal skips the command. */
  cbt_count = 0;
  keep_on_close = 0;
  cbt_refuse = 8 + 1;
  traces = 0;
  CHECK(!DefWindowProcA(w, WM_SYSCOMMAND, SC_CLOSE, 0));
  CHECK(cbt_find(8, SC_CLOSE) && trace_index(w, WM_CLOSE) == 9999 && IsWindow(w));
  cbt_refuse = 0;
  /* HCBT_SETFOCUS: refused focus stays where it was. */
  HWND focus = GetFocus();
  cbt_count = 0;
  cbt_refuse = 9 + 1;
  if (focus != w)
    CHECK(!SetFocus(w) && GetFocus() == focus && cbt_find(9, (WPARAM)w));
  cbt_refuse = 0;
  /* A Unicode hook sees the class name in Unicode. */
  HANDLE wide = SetWindowsHookExW(5, cbt_hook_wide, 0, u32_tid());
  CHECK(wide);
  HWND w2 = CreateWindowExA(0, "USER fixture", "wide", WS_CAPTION, 0, 0, 30, 30, 0, 0, 0, 0);
  CHECK(w2 && cbt_wide_class[0] == 'U' && cbt_wide_class[4] == ' ' && cbt_wide_class[5] == 'f');
  CHECK(UnhookWindowsHookEx(wide));
  /* HCBT_DESTROYWND: a refusal keeps the window. */
  cbt_count = 0;
  cbt_refuse = 4 + 1;
  CHECK(!DestroyWindow(w2) && IsWindow(w2) && cbt_find(4, (WPARAM)w2));
  cbt_refuse = 0;
  CHECK(DestroyWindow(w2) && !IsWindow(w2));
  SetWindowLongA(w, GWL_WNDPROC, (LONG)(uintptr_t)cbt_original);
  /* fx-hlrun: WindowFromDC names the window of a DC until ReleaseDC; the
   * screen DC belongs to the desktop window; other DCs have none. */
  extern HWND W32API WindowFromDC(HDC);
  extern HWND W32API GetDesktopWindow(void);
  HDC dc = GetDC(w), screen = GetDC(0);
  CHECK(dc && WindowFromDC(dc) == w);
  if (screen) /* the screen DC needs the GDI engine (real_gdi fixtures) */
    CHECK(WindowFromDC(screen) == GetDesktopWindow() && ReleaseDC(0, screen) == 1 && !WindowFromDC(screen));
  CHECK(ReleaseDC(w, dc) == 1 && !WindowFromDC(dc) && !WindowFromDC(0));
  CHECK(DestroyWindow(w));
  CHECK(UnhookWindowsHookEx(hook));
  cbt_subclassed = 0;
  printf("TRACE WH_CBT: HCBT_CREATEWND subclass before WM_NCCREATE, refused creation without messages, "
         "MINMAX, SYSCOMMAND, SETFOCUS and DESTROYWND refusals, Unicode CREATESTRUCT\n");
}

/* fx-hlrun: a child that begins painting takes its update region out of the
 * ancestors without WS_CLIPCHILDREN (Wine server/window.c validate_parents):
 * a parent painting after its child no longer paints over it. */
static BOOL region_meets(const struct u32_region *r, RECT box) {
  for (UINT i = 0; i < r->n; i++) {
    RECT hit;
    if (IntersectRect(&hit, &r->r[i], &box))
      return 1;
  }
  return 0;
}
static void test_child_paint_validates_parent(void) {
  for (int clip = 0; clip < 2; clip++) {
    HWND parent = CreateWindowExA(0, "USER fixture", "paint order", WS_VISIBLE | WS_POPUP | (clip ? WS_CLIPCHILDREN : 0),
                                  20, 20, 120, 90, 0, 0, 0, 0);
    HWND child = CreateWindowExA(0, "USER fixture", 0, WS_VISIBLE | WS_CHILD, 10, 10, 40, 30, parent, 0, 0, 0);
    CHECK(parent && child);
    MSG m;
    while (PeekMessageA(&m, 0, WM_PAINT, WM_PAINT, PM_REMOVE))
      DispatchMessageA(&m);
    CHECK(InvalidateRect(parent, 0, 1) && (clip || InvalidateRect(child, 0, 1)));
    if (clip)
      CHECK(InvalidateRect(child, 0, 1));
    struct u32_window *pw = u32_window(parent);
    RECT area = {10, 10, 50, 40};
    CHECK(pw->update.n && region_meets(&pw->update, area));
    CHECK(UpdateWindow(child));
    /* Without WS_CLIPCHILDREN the child's area left the parent's region;
     * with it the parent's region never covered the child to begin with
     * (InvalidateRect does not reach children), and stays unchanged. */
    CHECK(region_meets(&pw->update, area) == (clip ? 1 : 0));
    CHECK(region_meets(&pw->update, (RECT){60, 50, 100, 80}));
    CHECK(DestroyWindow(parent) && !IsWindow(child));
  }
  /* UpdateWindow paints the window, then its children that still need it,
   * within the call (RDW_UPDATENOW | RDW_ALLCHILDREN). */
  HWND parent = CreateWindowExA(0, "USER fixture", "update now", WS_VISIBLE | WS_POPUP, 20, 20, 120, 90, 0, 0, 0, 0);
  HWND child = CreateWindowExA(0, "USER fixture", 0, WS_VISIBLE | WS_CHILD, 10, 10, 40, 30, parent, 0, 0, 0);
  CHECK(parent && child && InvalidateRect(parent, 0, 1));
  traces = 0;
  CHECK(UpdateWindow(parent));
  UINT first = trace_index(parent, WM_PAINT), second = trace_index(child, WM_PAINT);
  CHECK(first < second && second < 9999 && !u32_window(parent)->update.n && !u32_window(child)->update.n);
  /* RDW_NOCHILDREN keeps the children waiting. */
  CHECK(InvalidateRect(parent, 0, 1));
  traces = 0;
  CHECK(RedrawWindow(parent, 0, 0, 0x100 /* RDW_UPDATENOW */ | 0x40 /* RDW_NOCHILDREN */));
  CHECK(trace_index(parent, WM_PAINT) < 9999 && trace_index(child, WM_PAINT) == 9999 && u32_window(child)->update.n);
  CHECK(DestroyWindow(parent));
  printf("TRACE child BeginPaint validates the update region of ancestors without WS_CLIPCHILDREN; "
         "UpdateWindow paints parent then children\n");
}

/* fx-hlrun: erasing outside WM_PAINT. SetWindowPos/ShowWindow erase a
 * window that becomes visible (and a parent that a hidden child uncovers)
 * at once, RDW_ERASENOW erases without painting, GetUpdateRect(TRUE) erases
 * through the update region; the update region stays pending through the
 * erase, so a WM_ERASEBKGND handler calling BeginPaint (MFC programs:
 * Half-Life's launcher and CD menu) paints and validates it; an unhandled
 * erase is reported as fErase without a second WM_ERASEBKGND (Wine 10.0
 * win32u/dce.c erase_now/send_erase, window.c set_window_pos). */
struct erase_entry { HWND h; UINT m; BOOL erase; RECT paint; };
static struct erase_entry erase_log[64];
static UINT erase_count;
static int erase_nested;
static LRESULT erase_answer = 1;
static LRESULT W32API erase_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  if (m == WM_ERASEBKGND) {
    UINT k = erase_count < 64 ? erase_count++ : 63;
    erase_log[k] = (struct erase_entry){h, m, 0, {0, 0, 0, 0}};
    CHECK(wp);
    if (erase_nested) {
      PAINTSTRUCT ps;
      CHECK(BeginPaint(h, &ps));
      erase_log[k].paint = ps.rcPaint;
      erase_log[k].erase = ps.fErase;
      CHECK(EndPaint(h, &ps));
    }
    return erase_answer;
  }
  if (m == WM_PAINT) {
    PAINTSTRUCT ps;
    UINT k = erase_count < 64 ? erase_count++ : 63;
    CHECK(BeginPaint(h, &ps));
    erase_log[k] = (struct erase_entry){h, m, ps.fErase, ps.rcPaint};
    CHECK(EndPaint(h, &ps));
    return 0;
  }
  return DefWindowProcA(h, m, wp, lp);
}
static UINT erase_find(HWND h, UINT m) {
  for (UINT i = 0; i < erase_count; i++)
    if (erase_log[i].h == h && erase_log[i].m == m)
      return i + 1;
  return 0;
}
static void test_erase_now(void) {
  WNDCLASSA c = {.lpfnWndProc = erase_proc, .lpszClassName = "fx-hlrun erase"};
  CHECK(RegisterClassA(&c));
  /* Shown: erased at once, the update region still pending for WM_PAINT,
   * which then reports no erase left to do. */
  HWND h = CreateWindowExA(0, "fx-hlrun erase", "erase", WS_POPUP, 30, 30, 90, 60, 0, 0, 0, 0);
  CHECK(h);
  erase_count = 0;
  ShowWindow(h, 5);
  CHECK(erase_find(h, WM_ERASEBKGND) == 1 && !erase_find(h, WM_PAINT) && u32_window(h)->update.n);
  CHECK(UpdateWindow(h) && erase_find(h, WM_PAINT) == 2 && !erase_log[1].erase);
  CHECK(erase_count == 2 && !u32_window(h)->update.n);
  /* An unhandled erase is left to the painter: fErase, no second message. */
  ShowWindow(h, 0);
  erase_answer = 0;
  erase_count = 0;
  ShowWindow(h, 5);
  CHECK(UpdateWindow(h) && erase_count == 2 && erase_log[0].m == WM_ERASEBKGND && erase_log[1].m == WM_PAINT &&
        erase_log[1].erase);
  erase_answer = 1;
  /* The MFC pattern: BeginPaint inside WM_ERASEBKGND gets the whole pending
   * region and validates it, so no WM_PAINT follows. */
  ShowWindow(h, 0);
  erase_nested = 1;
  erase_count = 0;
  ShowWindow(h, 5);
  CHECK(erase_count == 1 && erase_log[0].paint.right == 90 && erase_log[0].paint.bottom == 60 &&
        !u32_window(h)->update.n);
  CHECK(UpdateWindow(h) && erase_count == 1);
  erase_nested = 0;
  /* RDW_ERASENOW erases and leaves WM_PAINT queued; RDW_UPDATENOW paints. */
  erase_count = 0;
  CHECK(RedrawWindow(h, 0, 0, 1 /* RDW_INVALIDATE */ | 4 /* RDW_ERASE */ | 0x200 /* RDW_ERASENOW */));
  CHECK(erase_count == 1 && erase_log[0].m == WM_ERASEBKGND && u32_window(h)->update.n);
  CHECK(RedrawWindow(h, 0, 0, 0x100 /* RDW_UPDATENOW */) && erase_count == 2 && erase_log[1].m == WM_PAINT);
  /* GetUpdateRect(TRUE) erases through the update region. */
  CHECK(InvalidateRect(h, &(RECT){5, 5, 20, 20}, 1));
  erase_count = 0;
  erase_nested = 1;
  RECT r;
  CHECK(GetUpdateRect(h, &r, 1) && erase_count == 1 && erase_log[0].paint.left == 5 && erase_log[0].paint.right == 20);
  erase_nested = 0;
  /* A desktop placement that only confirms or moves the window keeps its
   * pixels; a new size repaints (DESK_CONFIGURE: width, height, scale,
   * serial, x, y, state, style). */
  struct u32_window *w = u32_window(h);
  ValidateRect(h, 0);
  UINT same[] = {90, 60, 1, 41, 70, 80, 0, 1};
  event(w, DESK_CONFIGURE, same, 8);
  u32_pump();
  CHECK(!u32_window(h)->update.n);
  UINT bigger[] = {100, 70, 1, 42, 70, 80, 0, 1};
  event(w, DESK_CONFIGURE, bigger, 8);
  u32_pump();
  CHECK(u32_window(h)->update.n);
  discard();
  /* Children are erased with a parent that clips them; otherwise they wait
   * for the parent's WM_PAINT. Hiding a child erases its parent now. */
  for (int clip = 0; clip < 2; clip++) {
    HWND parent = CreateWindowExA(0, "fx-hlrun erase", "parent", WS_POPUP | (clip ? WS_CLIPCHILDREN : 0), 20, 20,
                                  120, 90, 0, 0, 0, 0);
    HWND child = CreateWindowExA(0, "fx-hlrun erase", 0, WS_CHILD | WS_VISIBLE, 10, 10, 40, 30, parent, 0, 0, 0);
    CHECK(parent && child);
    erase_count = 0;
    ShowWindow(parent, 5);
    CHECK(erase_find(parent, WM_ERASEBKGND) == 1 && !!erase_find(child, WM_ERASEBKGND) == clip);
    discard();
    erase_count = 0;
    ShowWindow(child, 0);
    CHECK(erase_find(parent, WM_ERASEBKGND) && !erase_find(parent, WM_PAINT));
    CHECK(DestroyWindow(parent));
  }
  CHECK(DestroyWindow(h));
  puts("TRACE erase now: show/SetWindowPos/RDW_ERASENOW/GetUpdateRect erase outside WM_PAINT, region pending, "
       "nested BeginPaint validates, unhandled erase as fErase, CONFIGURE repaints only a new size");
}

/* fx-wormsauto: the InstallShield 5 restart page. Its dialog template has
 * three auto radios (601 hidden by the program, 602, 603); the program
 * clears them all, hides 601 and checks 602 itself. USER used to check the
 * radio that took the initial focus (603), so 602 and 603 ended up both
 * checked. Windows and Wine 10.0 (dlls/user32/button.c WM_SETFOCUS,
 * dialog.c IsDialogMessageW) check an auto radio only for a click or the
 * arrow key that reaches it; focus alone sends BN_CLICKED to the parent. */
static UINT radio_clicked[8];
static intptr_t W32API radio_dialog_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  (void)h; (void)lp;
  if (m == WM_COMMAND && (wp >> 16) == BN_CLICKED && (wp & 0xffff) >= 601 && (wp & 0xffff) <= 603)
    radio_clicked[(wp & 0xffff) - 600]++;
  return 0;
}
static UINT radio_checked(HWND dlg) {
  UINT n = 0;
  for (int id = 601; id <= 603; id++)
    n += (UINT)SendMessageA(GetDlgItem(dlg, id), BM_GETCHECK, 0, 0) == BST_CHECKED;
  return n;
}
static void test_radio_focus_does_not_check(void) {
  static const struct { DLGTEMPLATE t; uint16_t menu, klass, title; } radio_template = {
      .t = {.style = WS_POPUP | WS_CAPTION | DS_MODALFRAME, .cdit = 0, .x = 0, .y = 0, .cx = 200, .cy = 140}};
  memset(radio_clicked, 0, sizeof radio_clicked);
  HWND dlg = CreateDialogIndirectParamA(0, &radio_template.t, 0, radio_dialog_proc, 0);
  CHECK(dlg);
  HWND r[3];
  for (int i = 0; i < 3; i++)
    r[i] = CreateWindowExA(0, "Button", "Radio", WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON |
                           (i == 0 ? WS_GROUP | WS_TABSTOP : 0), 10, 10 + 20 * i, 120, 16, dlg,
                           (HANDLE)(uintptr_t)(601 + i), 0, 0);
  HWND ok = CreateWindowExA(0, "Button", "OK", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON, 10, 90,
                            50, 14, dlg, (HANDLE)1, 0, 0);
  CHECK(r[0] && r[1] && r[2] && ok);
  ShowWindow(dlg, 5);
  /* The program's own initial state, as the engine does it. */
  for (int i = 2; i >= 0; i--)
    SendMessageA(r[i], BM_SETCHECK, BST_UNCHECKED, 0);
  ShowWindow(r[0], 0);
  /* The dialog manager's own focus (WM_NEXTDLGCTL, as the initial focus
   * after WM_INITDIALOG) must not check anything. */
  SendMessageA(dlg, WM_NEXTDLGCTL, 0, 0);
  CHECK(radio_checked(dlg) == 0);
  SendMessageA(r[1], BM_SETCHECK, BST_CHECKED, 0);
  CHECK(radio_checked(dlg) == 1);
  CHECK(SendMessageA(r[1], BM_GETCHECK, 0, 0) == BST_CHECKED && SendMessageA(r[2], BM_GETCHECK, 0, 0) == 0);
  /* A focus change to an unchecked radio notifies the parent, nothing more. */
  SetFocus(r[2]);
  CHECK(radio_clicked[3] >= 1 && radio_checked(dlg) == 1 &&
        SendMessageA(r[2], BM_GETCHECK, 0, 0) == BST_UNCHECKED);
  /* The arrow key that reaches an auto radio checks it and clears the group. */
  SetFocus(r[1]);
  MSG key = {.hwnd = r[1], .message = WM_KEYDOWN, .wParam = VK_DOWN};
  CHECK(IsDialogMessageA(dlg, &key));
  CHECK(GetFocus() == r[2] && SendMessageA(r[2], BM_GETCHECK, 0, 0) == BST_CHECKED &&
        SendMessageA(r[1], BM_GETCHECK, 0, 0) == BST_UNCHECKED && radio_checked(dlg) == 1);
  /* A click checks it as before. */
  SendMessageA(r[1], BM_CLICK, 0, 0);
  CHECK(radio_checked(dlg) == 1 && SendMessageA(r[1], BM_GETCHECK, 0, 0) == BST_CHECKED);
  CHECK(DestroyWindow(dlg));
  puts("TRACE fx-wormsauto radio focus: initial and programmatic focus check no auto radio (one checked "
       "radio after the program's own check), the arrow key checks, a click checks");
}

/* fx-t31-ddraw: no synchronous painting of a window that is not visible.
 * Half-Life's video options dialog (MFC, IDD 149) moves itself to 640x480
 * with MoveWindow(..., TRUE) in WM_INITDIALOG, before it creates the slider
 * object its WM_PAINT handler reads: UpdateWindow there painted the hidden
 * dialog and hl.exe faulted on the NULL slider (img31c, hl.exe+00036900,
 * ecx=0). Windows paints only visible windows: Wine 10.0 server/window.c
 * get_window_update_flags and redraw_window return early unless
 * is_visible(); Microsoft UpdateWindow sends WM_PAINT only for a non-empty
 * update region. bRepaint FALSE is SWP_NOREDRAW (Microsoft MoveWindow; Wine
 * 10.0 win32u/window.c NtUserMoveWindow). */
static UINT hidden_early, hidden_paints, hidden_erases;
static int hidden_ready;
static intptr_t W32API hidden_dialog_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  (void)wp; (void)lp;
  if (m == WM_PAINT || m == WM_ERASEBKGND) {
    if (!hidden_ready)
      hidden_early++;
    if (m == WM_PAINT) {
      hidden_paints++;
      PAINTSTRUCT ps;
      CHECK(BeginPaint(h, &ps));
      CHECK(EndPaint(h, &ps));
      return 1;
    }
    hidden_erases++;
    return 0;
  }
  if (m == WM_INITDIALOG) {
    CHECK(!IsWindowVisible(h));
    CHECK(MoveWindow(h, 20, 20, 640, 480, 1));
    CHECK(UpdateWindow(h));
    CHECK(RedrawWindow(h, 0, 0, 1 /* RDW_INVALIDATE */ | 4 /* RDW_ERASE */ | 0x80 /* RDW_ALLCHILDREN */ |
                                    0x100 /* RDW_UPDATENOW */));
    CHECK(RedrawWindow(h, 0, 0, 1 | 4 | 0x200 /* RDW_ERASENOW */));
    RECT r;
    GetUpdateRect(h, &r, 1);
    /* A program pumping its queue here (a modal loop, PeekMessage) gets no
     * WM_PAINT for the hidden dialog either (lead decision on q3exec4). */
    MSG msg;
    for (UINT i = 0; i < 64 && PeekMessageA(&msg, 0, 0, 0, 1); i++)
      DispatchMessageA(&msg);
    hidden_ready = 1; /* the slider exists from here on */
    return 1;
  }
  return 0;
}
static void test_hidden_no_sync_paint(void) {
  static const struct { DLGTEMPLATE t; uint16_t menu, klass, title; } hidden_template = {
      .t = {.style = WS_POPUP | WS_CAPTION | DS_MODALFRAME, .cdit = 0, .x = 0, .y = 0, .cx = 200, .cy = 140}};
  hidden_early = hidden_paints = hidden_erases = 0;
  hidden_ready = 0;
  HWND dlg = CreateDialogIndirectParamA(0, &hidden_template.t, 0, hidden_dialog_proc, 0);
  CHECK(dlg && hidden_ready && !IsWindowVisible(dlg));
  CHECK(!hidden_early && !hidden_paints && !hidden_erases);
  /* Still hidden: the queue holds no WM_PAINT for it. */
  MSG msg;
  CHECK(!PeekMessageA(&msg, dlg, WM_PAINT, WM_PAINT, 0));
  /* Shown, it is erased at once and its first WM_PAINT comes from the queue. */
  ShowWindow(dlg, 5);
  CHECK(hidden_erases >= 1 && !hidden_paints);
  CHECK(PeekMessageA(&msg, dlg, WM_PAINT, WM_PAINT, 0));
  discard();
  CHECK(hidden_paints == 1 && !hidden_early);
  CHECK(DestroyWindow(dlg));
  /* A plain hidden top-level window and a hidden child of a visible parent. */
  HWND top = CreateWindowExA(0, "fx-hlrun erase", "hidden", WS_POPUP, 30, 30, 90, 60, 0, 0, 0, 0);
  HWND parent = CreateWindowExA(0, "fx-hlrun erase", "parent", WS_POPUP | WS_VISIBLE | WS_CLIPCHILDREN, 40, 40,
                                120, 90, 0, 0, 0, 0);
  HWND child = CreateWindowExA(0, "fx-hlrun erase", 0, WS_CHILD, 10, 10, 40, 30, parent, 0, 0, 0);
  CHECK(top && parent && child);
  discard();
  erase_count = 0;
  CHECK(InvalidateRect(top, 0, 1) && UpdateWindow(top) && MoveWindow(top, 32, 32, 100, 70, 1));
  CHECK(RedrawWindow(top, 0, 0, 1 | 4 | 0x100 | 0x200));
  CHECK(InvalidateRect(child, 0, 1) && UpdateWindow(child) && MoveWindow(child, 12, 12, 44, 32, 1));
  CHECK(RedrawWindow(parent, 0, 0, 1 | 4 | 0x80 | 0x100));
  discard();
  CHECK(!erase_find(top, WM_PAINT) && !erase_find(top, WM_ERASEBKGND));
  CHECK(!erase_find(child, WM_PAINT) && !erase_find(child, WM_ERASEBKGND));
  CHECK(erase_find(parent, WM_PAINT));
  /* The hidden top-level window keeps its update region and paints once
   * shown, from the queue (its first frame). */
  CHECK(u32_window(top)->update.n);
  ShowWindow(top, 5);
  discard();
  CHECK(erase_find(top, WM_PAINT) && !u32_window(top)->update.n);
  /* MoveWindow(FALSE) on a visible window: no repainting of any kind. */
  discard();
  ValidateRect(parent, 0);
  erase_count = 0;
  CHECK(MoveWindow(parent, 44, 44, 130, 96, 0));
  CHECK(!erase_count && !u32_window(parent)->update.n);
  /* MoveWindow(TRUE) on a visible window paints it now (UpdateWindow).
   * fx-w32resize: what the size exposed; the class has no CS_HREDRAW or
   * CS_VREDRAW, so a smaller window keeps its bits and has nothing to paint
   * (Microsoft Learn, Window Class Styles and WM_NCCALCSIZE): it grows here. */
  CHECK(MoveWindow(parent, 46, 46, 140, 100, 1));
  CHECK(erase_find(parent, WM_PAINT));
  CHECK(DestroyWindow(child) && DestroyWindow(parent) && DestroyWindow(top));
  discard();
  puts("TRACE fx-t31-ddraw hidden windows: no WM_PAINT/WM_ERASEBKGND from UpdateWindow, MoveWindow, "
       "RedrawWindow, GetUpdateRect or the queue before the show, first WM_PAINT after it; "
       "MoveWindow(FALSE) repaints nothing");
}

/* fx-t31-ddraw review 1: a window becoming visible invalidates all its
 * children whatever WS_CLIPCHILDREN says (Wine 10.0 server/window.c
 * set_window_pos, RDW_ALLCHILDREN). Review 2: a WS_VISIBLE window is
 * created hidden and shown after WM_CREATE (Wine create_window): no
 * WS_VISIBLE in GWL_STYLE during WM_NCCREATE/WM_CREATE, no WM_PAINT from a
 * WM_CREATE that moves it with repaint, a hidden CREATE packet. */
static DWORD create_styles[2], create_cs_style;
static UINT create_paints;
static int create_inside;
static LRESULT W32API create_style_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  if (m == WM_NCCREATE || m == WM_CREATE) {
    create_styles[m == WM_CREATE] = (DWORD)GetWindowLongA(h, GWL_STYLE);
    create_cs_style = (DWORD)((CREATESTRUCTA *)lp)->style;
    if (m == WM_CREATE) {
      create_inside = 1;
      CHECK(MoveWindow(h, 30, 30, 120, 90, 1));
      CHECK(UpdateWindow(h));
      create_inside = 0;
      return 0;
    }
  }
  if (m == WM_PAINT && create_inside)
    create_paints++;
  return erase_proc(h, m, wp, lp);
}
static void test_show_children_and_create_hidden(void) {
  /* 1: a WS_CLIPCHILDREN window shown after a child was shown inside it. */
  HWND top = CreateWindowExA(0, "fx-hlrun erase", "clip", WS_POPUP | WS_CLIPCHILDREN, 20, 20, 120, 90, 0, 0, 0, 0);
  HWND child = CreateWindowExA(0, "fx-hlrun erase", 0, WS_CHILD | WS_VISIBLE, 10, 10, 40, 30, top, 0, 0, 0);
  CHECK(top && child && !IsWindowVisible(child));
  for (int round = 0; round < 2; round++) {
    discard();
    erase_count = 0;
    ShowWindow(top, 5);
    discard();
    CHECK(erase_find(top, WM_PAINT) && erase_find(child, WM_PAINT));
    ShowWindow(top, 0);
  }
  CHECK(DestroyWindow(top));
  /* 2: created hidden, shown after WM_CREATE. */
  WNDCLASSA c = {.lpfnWndProc = create_style_proc, .lpszClassName = "fx-t31 create"};
  CHECK(RegisterClassA(&c));
  UINT from = outgoing_count, style = 0, owner = 0;
  create_paints = 0;
  HWND h = CreateWindowExA(0, "fx-t31 create", "create", WS_POPUP | WS_CAPTION | WS_VISIBLE, 10, 10, 100, 80,
                           0, 0, 0, 0);
  CHECK(h && IsWindowVisible(h));
  CHECK(!(create_styles[0] & WS_VISIBLE) && !(create_styles[1] & WS_VISIBLE) && (create_cs_style & WS_VISIBLE));
  CHECK(!create_paints);
  CHECK(create_style_after(from, &style, &owner) && !(style & WS_VISIBLE));
  discard();
  CHECK(erase_find(h, WM_PAINT));
  CHECK(DestroyWindow(h));
  HWND parent = CreateWindowExA(0, "fx-hlrun erase", "parent", WS_POPUP | WS_VISIBLE, 40, 40, 160, 120, 0, 0, 0, 0);
  create_paints = 0;
  HWND kid = CreateWindowExA(0, "fx-t31 create", 0, WS_CHILD | WS_VISIBLE, 5, 5, 50, 40, parent, 0, 0, 0);
  CHECK(kid && IsWindowVisible(kid) && !(create_styles[1] & WS_VISIBLE) && !create_paints);
  CHECK(DestroyWindow(parent));
  CHECK(UnregisterClassA("fx-t31 create", 0));
  discard();
  puts("TRACE fx-t31-ddraw review: shown window repaints its children under WS_CLIPCHILDREN; "
       "WS_VISIBLE window hidden through WM_CREATE, shown after it");
}

/* Last WINDOW_ORDER request sent for W, as {flags, after, gen, owner, gen}. */
static BOOL last_order(struct u32_window *w, UINT out[5]) {
  for (UINT i = outgoing_count; i--;)
    if (outgoing[i].data[1] == DESK_V3_WINDOW_ORDER &&
        desk_get32(outgoing[i].data + 8) == w->wire &&
        desk_get32(outgoing[i].data + 12) == w->generation) {
      CHECK(outgoing[i].length == 36 && !outgoing[i].fd_count);
      for (UINT k = 0; k < 5; k++)
        out[k] = desk_get32(outgoing[i].data + 16 + k * 4);
      return 1;
    }
  return 0;
}
static UINT trace_index(HWND h, UINT m) {
  for (UINT i = 0; i < traces; i++)
    if (trace[i].h == h && trace[i].m == m)
      return i;
  return 9999;
}
static void failed_destroy_ping(void);
static void review_round2(void);
static void test_order(void) {
  const UINT quiet = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE;
  HWND a = CreateWindowExA(0, "USER fixture", "a", WS_VISIBLE | WS_CAPTION,
                           200, 10, 40, 40, 0, 0, 0, 0),
       b = CreateWindowExA(0, "USER fixture", "b", WS_VISIBLE | WS_CAPTION,
                           210, 20, 40, 40, 0, 0, 0, 0);
  CHECK(a && b);
  struct u32_window *wa = u32_window(a), *wb = u32_window(b);
  CHECK(GetWindow(b, 2) == a);
  UINT o[5];
  outgoing_count = 0;
  /* hWndInsertAfter names the window that precedes: b goes directly below a. */
  CHECK(SetWindowPos(b, a, 0, 0, 0, 0, quiet));
  CHECK(last_order(wb, o) && o[0] == DESK_V3_ORDER_Z && o[1] == wa->wire &&
        o[2] == wa->generation && !o[3] && !o[4]);
  CHECK(GetWindow(a, 2) == b && wb->z < wa->z);
  CHECK(SetWindowPos(a, HWND_BOTTOM, 0, 0, 0, 0, quiet));
  CHECK(last_order(wa, o) && o[1] == DESK_V3_ORDER_BOTTOM && !o[2]);
  CHECK(GetWindow(a, 1) == a);
  CHECK(SetWindowPos(a, HWND_TOPMOST, 0, 0, 0, 0, quiet));
  CHECK(last_order(wa, o) && o[1] == DESK_V3_ORDER_TOPMOST &&
        (GetWindowLongA(a, GWL_EXSTYLE) & WS_EX_TOPMOST) &&
        GetWindow(b, 0) == a);
  /* Behind a topmost window: the topmost band is joined. */
  CHECK(SetWindowPos(b, a, 0, 0, 0, 0, quiet));
  CHECK((GetWindowLongA(b, GWL_EXSTYLE) & WS_EX_TOPMOST) &&
        GetWindow(a, 2) == b);
  CHECK(SetWindowPos(a, HWND_NOTOPMOST, 0, 0, 0, 0, quiet));
  CHECK(last_order(wa, o) && o[1] == DESK_V3_ORDER_NOTOPMOST &&
        !(GetWindowLongA(a, GWL_EXSTYLE) & WS_EX_TOPMOST) &&
        (GetWindowLongA(b, GWL_EXSTYLE) & WS_EX_TOPMOST));
  CHECK(!SetWindowPos(a, child, 0, 0, 0, 0, quiet) && GetLastError() == 1400);
  CHECK(!SetWindowPos(a, a, 0, 0, 0, 0, quiet) && GetLastError() == 1400);
  /* A refused desktop transaction leaves the local order untouched. */
  UINT before = wa->z;
  reject_opcode = DESK_V3_WINDOW_ORDER;
  CHECK(!SetWindowPos(a, HWND_TOP, 0, 0, 0, 0, quiet) && wa->z == before);
  reject_opcode = 0;
  /* GWL_HWNDPARENT changes the owner of a top-level window. */
  outgoing_count = 0;
  CHECK(SetWindowLongA(a, GWL_HWNDPARENT, (LONG)(uintptr_t)b) == 0);
  CHECK(GetWindow(a, 4) == b && last_order(wa, o) &&
        o[0] == DESK_V3_ORDER_OWNER && !o[1] && !o[2] && o[3] == wb->wire &&
        o[4] == wb->generation);
  /* The owner is topmost, so the owned window joins its band above it. */
  CHECK((GetWindowLongA(a, GWL_EXSTYLE) & WS_EX_TOPMOST) && GetWindow(a, 2) == b);
  CHECK(!SetWindowLongA(b, GWL_HWNDPARENT, (LONG)(uintptr_t)a) &&
        GetLastError() == 87 && !GetWindow(b, 4));
  CHECK(!SetWindowLongA(a, GWL_HWNDPARENT, (LONG)(uintptr_t)child) &&
        GetLastError() == 87);
  /* Leaving the topmost band takes owned windows along. */
  CHECK(SetWindowPos(b, HWND_NOTOPMOST, 0, 0, 0, 0, quiet));
  CHECK(!(GetWindowLongA(a, GWL_EXSTYLE) & WS_EX_TOPMOST));
  CHECK(SetWindowLongA(a, GWL_HWNDPARENT, 0) == (LONG)(uintptr_t)b &&
        !GetWindow(a, 4) && last_order(wa, o) && o[0] == DESK_V3_ORDER_OWNER &&
        !o[3] && !o[4]);
  /* Cross-thread dependent destruction: thread 1's window owned by b is
   * destroyed on thread 1 (WM_DESTROY there) before b itself. */
  ui_kernel_switch(1);
  HWND owned = CreateWindowExA(0, "USER fixture", "owned",
                               WS_VISIBLE | WS_CAPTION, 230, 30, 40, 40, b, 0,
                               0, 0);
  CHECK(owned && GetWindow(owned, 4) == b);
  ValidateRect(owned, 0);
  /* The private destroy request cannot be forged by an application. */
  CHECK(!SendMessageA(owned, U32_DESTROY, 0, 0) && IsWindow(owned));
  ui_kernel_switch(0);
  traces = 0;
  ui_kernel_schedule(schedule_peer);
  CHECK(DestroyWindow(b));
  ui_kernel_schedule(0);
  CHECK(!IsWindow(owned) && !IsWindow(b));
  CHECK(trace_index(owned, WM_DESTROY) < trace_index(b, WM_DESTROY) &&
        trace_index(owned, WM_NCDESTROY) < trace_index(b, WM_DESTROY));
  failed_destroy_ping();
  review_round2();
  CHECK(DestroyWindow(a));
  printf("TRACE window order: insert-after bottom topmost notopmost owner "
         "cycle refusal cross-thread owned destruction\n");
}

/* q3exec3 review: DestroyWindow destroys dependents first and fails when a
 * dependent on another thread cannot be reached; the window then lives on.
 * A PING the desktop sent it while a same-thread dependent was being closed
 * must still be answered, or the desktop (which pings again only after an
 * answer) marks a live, pumping window "not responding". */
static DWORD review_mine_wire, review_mine_generation;
static HWND review_parent;
static void review_close_hook(const struct ciuki_message *sent, BOOL after_result) {
  if (sent->data[0] != DESK_V3_VERSION || sent->data[1] != DESK_CLOSE ||
      desk_get32(sent->data + 8) != review_mine_wire ||
      desk_get32(sent->data + 12) != review_mine_generation)
    return;
  CHECK(in_tail - in_head < 256);
  struct ciuki_message *m = &incoming[in_tail++ % 256];
  if (!after_result) {
    struct u32_window *p = u32_window(review_parent);
    CHECK(p && p->wire && p->destroying && !p->closing);
    desk_v3_message(m, DESK_PING, 4, 0, p->wire, p->generation);
    desk_put32(m->data + 16, 0x61);
  } else
    desk_v3_message(m, DESK_CLOSED, 0, 0, review_mine_wire, review_mine_generation);
}
static void failed_destroy_ping(void) {
  review_parent = CreateWindowExA(0, "USER fixture", "parent", WS_VISIBLE | WS_CAPTION,
                                  300, 30, 60, 60, 0, 0, 0, 0);
  HWND mine = CreateWindowExA(0, "USER fixture", "mine", WS_VISIBLE | WS_CAPTION,
                              310, 40, 40, 40, review_parent, 0, 0, 0);
  ui_kernel_switch(1);
  HWND theirs = CreateWindowExA(0, "USER fixture", "theirs", WS_VISIBLE | WS_CAPTION,
                                320, 50, 40, 40, review_parent, 0, 0, 0);
  ValidateRect(theirs, 0);
  ui_kernel_switch(0);
  CHECK(review_parent && mine && theirs);
  ValidateRect(review_parent, 0);
  ValidateRect(mine, 0);
  struct u32_window *p = u32_window(review_parent), *w = u32_window(mine);
  CHECK(w < u32_window(theirs)); /* the same-thread dependent goes first */
  review_mine_wire = w->wire, review_mine_generation = w->generation;
  UINT from = outgoing_count;
  desk_reply_hook = review_close_hook;
  ui_kernel_refuse_send(U32_DESTROY);
  CHECK(!DestroyWindow(review_parent));
  desk_reply_hook = 0;
  CHECK(IsWindow(review_parent) && !IsWindow(mine) && IsWindow(theirs) &&
        !p->destroying && !p->closing && p->wire);
  MSG m;
  while (PeekMessageA(&m, 0, 0, 0, 1))
    DispatchMessageA(&m);
  UINT pongs = 0;
  for (UINT i = from; i < outgoing_count; i++) {
    const struct ciuki_message *o = &outgoing[i];
    if (o->data[0] != DESK_V3_VERSION)
      continue;
    CHECK(desk_get32(o->data + 8) && desk_get32(o->data + 12));
    if (o->data[1] == DESK_PONG) {
      CHECK(desk_get32(o->data + 8) == p->wire && desk_get32(o->data + 12) == p->generation &&
            desk_get32(o->data + 16) == 0x61);
      pongs++;
    }
  }
  CHECK(pongs == 1 && !p->ping);
  ui_kernel_schedule(schedule_peer);
  CHECK(DestroyWindow(review_parent));
  ui_kernel_schedule(0);
  CHECK(!IsWindow(review_parent) && !IsWindow(theirs));
}
/* q3exec4 review regressions (Codex P2 findings 1-5). */
static HWND late_popup, late_owner;
static LRESULT W32API late_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  /* A child's WM_DESTROY creates a popup owned by the window being
   * destroyed. */
  if (m == WM_DESTROY && late_owner)
    late_popup = CreateWindowExA(0, "USER fixture", "late", WS_POPUP | WS_CAPTION | WS_VISIBLE,
                                 400, 40, 40, 40, late_owner, 0, 0, 0);
  return DefWindowProcA(h, m, wp, lp);
}
static UINT selfhide_touched;
static BOOL selfhide_ran;
static LRESULT W32API selfhide_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  /* WM_PAINT hides its own window, lets the parent repaint, then keeps
   * drawing through the DC BeginPaint gave it. */
  if (m == WM_PAINT) {
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(h, &ps);
    CHECK(dc);
    ShowWindow(h, 0);
    UpdateWindow(GetParent(h));
    RECT r;
    GetClientRect(h, &r);
    fill(dc, &r, (HBRUSH)1);
    selfhide_touched = ((struct test_dc *)dc)->count;
    selfhide_ran = 1;
    EndPaint(h, &ps);
    return 0;
  }
  return DefWindowProcA(h, m, wp, lp);
}
static BOOL update_at(HWND h, int x, int y) {
  struct u32_window *w = u32_window(h);
  for (UINT i = 0; w && i < w->update.n; i++)
    if (PtInRect(&w->update.r[i], (POINT){x, y}))
      return 1;
  return 0;
}
static void paint_all(void) {
  MSG m;
  for (UINT i = 0; i < 1000 && PeekMessageA(&m, 0, 0, 0, 1); i++)
    DispatchMessageA(&m);
}
static void review_round2(void) {
  WNDCLASSA late = {.lpfnWndProc = late_proc, .lpszClassName = "q3exec4 late"};
  WNDCLASSA self = {.lpfnWndProc = selfhide_proc, .lpszClassName = "q3exec4 selfhide"};
  CHECK(RegisterClassA(&late) && RegisterClassA(&self));
  /* 1: the late popup goes with its owner. */
  late_owner = CreateWindowExA(0, "USER fixture", "owner", WS_VISIBLE | WS_CAPTION,
                               300, 30, 80, 80, 0, 0, 0, 0);
  HWND kid = CreateWindowExA(0, "q3exec4 late", "kid", WS_CHILD | WS_VISIBLE, 0, 0, 20, 20,
                             late_owner, (HANDLE)(uintptr_t)1, 0, 0);
  CHECK(late_owner && kid && DestroyWindow(late_owner));
  CHECK(late_popup && !IsWindow(late_popup) && !IsWindow(kid));
  late_owner = 0;
  /* 2: under WS_CLIPCHILDREN, hiding the upper of two overlapping
   * controls repaints the lower one where they overlapped. */
  HWND p = CreateWindowExA(0, "USER fixture", "clip", WS_VISIBLE | WS_CAPTION | WS_CLIPCHILDREN,
                           300, 30, 140, 140, 0, 0, 0, 0);
  HWND lower = CreateWindowExA(0, "USER fixture", "lower", WS_CHILD | WS_VISIBLE, 10, 10, 60, 60,
                               p, (HANDLE)(uintptr_t)1, 0, 0);
  HWND upper = CreateWindowExA(0, "USER fixture", "upper", WS_CHILD | WS_VISIBLE, 40, 40, 60, 60,
                               p, (HANDLE)(uintptr_t)2, 0, 0);
  CHECK(p && lower && upper);
  /* CreateWindowEx puts a new child at the bottom. Establish the upper/
   * lower arrangement this exposure test intends, rather than relying on
   * the old over-invalidation of a child hidden behind its older sibling. */
  CHECK(SetWindowPos(upper,HWND_TOP,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE));
  CHECK(u32_window(upper)->z>u32_window(lower)->z);
  paint_all();
  CHECK(!u32_window(lower)->update.n);
  ShowWindow(upper, 0);
  CHECK(update_at(lower, 35, 35));
  /* 3: moving and hiding in one SetWindowPos exposes the old rectangle. */
  ShowWindow(upper, 5);
  paint_all();
  ValidateRect(p, 0);
  CHECK(SetWindowPos(upper, 0, 110, 110, 10, 10, SWP_HIDEWINDOW | SWP_NOZORDER | SWP_NOACTIVATE));
  CHECK(!IsWindowVisible(upper) && update_at(p, 45, 45) && update_at(p, 95, 95));
  /* 4: SWP_SHOWWINDOW without a move or size paints a control that was
   * painted, hidden and left without an update region. */
  paint_all();
  ShowWindow(lower, 0);
  paint_all();
  CHECK(!IsWindowVisible(lower) && !u32_window(lower)->update.n);
  CHECK(SetWindowPos(lower, 0, 0, 0, 0, 0,
                     SWP_SHOWWINDOW | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE));
  CHECK(IsWindowVisible(lower) && update_at(lower, 30, 30));
  /* 5: a WM_PAINT handler that hides its window draws nothing more. */
  HWND hider = CreateWindowExA(0, "q3exec4 selfhide", "hider", WS_CHILD | WS_VISIBLE, 5, 5, 20, 20,
                               p, (HANDLE)(uintptr_t)3, 0, 0);
  CHECK(hider);
  paint_all();
  CHECK(selfhide_ran && !selfhide_touched && !IsWindowVisible(hider));
  CHECK(DestroyWindow(p));
  CHECK(UnregisterClassA("q3exec4 late", 0) && UnregisterClassA("q3exec4 selfhide", 0));
  printf("TRACE q3exec4 review: late owned popup destroyed, clipped sibling exposed, old "
         "rectangle exposed, SWP_SHOWWINDOW repaints, busy DC emptied on hide\n");
}
static RECT local_rect(HWND h) { return u32_window(h)->rect; }
/* G4: CascadeWindows, TileWindows and ArrangeIconicWindows (Microsoft Learn,
 * winuser.h): explicit lists keep their order, MDITILE_ZORDER follows the
 * stacking, disabled/minimised/tool windows are left alone, a maximised
 * window is restored, minimised children line up along the bottom. */
static void test_arrange(void) {
  HWND p = CreateWindowExA(0, "USER fixture", "arrange", WS_VISIBLE | WS_CAPTION,
                           0, 0, 400, 300, 0, 0, 0, 0);
  CHECK(p);
  HWND k[3];
  for (UINT i = 0; i < 3; i++) {
    k[i] = CreateWindowExA(0, "USER fixture", "kid", WS_CHILD | WS_VISIBLE | WS_THICKFRAME, 0,
                           0, 50, 50, p, (HANDLE)(uintptr_t)(20 + i), 0, 0);
    CHECK(k[i]);
  }
  RECT area = {0, 0, 400, 200}, r0, r1, r2;
  CHECK(CascadeWindows(p, 0, &area, 3, k) == 3);
  r0 = local_rect(k[0]); r1 = local_rect(k[1]); r2 = local_rect(k[2]);
  CHECK(r0.left == 0 && r0.top == 0 && r0.right == 300 && r0.bottom == 150);
  CHECK(r1.left == 24 && r1.top == 24 && r2.left == 48 && r2.top == 48);
  CHECK(r2.right - r2.left == 300 && r2.bottom - r2.top == 150);
  /* side by side, stacked, and the stacking decides with MDITILE_ZORDER */
  CHECK(TileWindows(p, MDITILE_VERTICAL, &area, 3, k) == 3);
  r0 = local_rect(k[0]); r1 = local_rect(k[1]); r2 = local_rect(k[2]);
  CHECK(r0.left == 0 && r0.right == 133 && r1.left == 133 && r1.right == 266 &&
        r2.left == 266 && r2.right == 400 && r0.top == 0 && r0.bottom == 200);
  CHECK(TileWindows(p, MDITILE_HORIZONTAL, &area, 3, k) == 3);
  r0 = local_rect(k[0]); r1 = local_rect(k[1]); r2 = local_rect(k[2]);
  CHECK(r0.top == 0 && r0.bottom == 66 && r1.top == 66 && r1.bottom == 133 &&
        r2.top == 133 && r2.bottom == 200 && r0.left == 0 && r0.right == 400);
  CHECK(SetWindowPos(k[2], HWND_TOP, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE));
  CHECK(TileWindows(p, MDITILE_VERTICAL | MDITILE_ZORDER, &area, 3, 0) == 3);
  CHECK(local_rect(k[2]).left == 0);   /* the window in front takes the first cell */
  /* four and five windows fill a grid; the short last line shares its width */
  HWND more[2];
  for (UINT i = 0; i < 2; i++)
    more[i] = CreateWindowExA(0, "USER fixture", "more", WS_CHILD | WS_VISIBLE | WS_THICKFRAME,
                              0, 0, 50, 50, p, (HANDLE)(uintptr_t)(30 + i), 0, 0);
  HWND five[5] = {k[0], k[1], k[2], more[0], more[1]};
  CHECK(TileWindows(p, MDITILE_VERTICAL, &area, 5, five) == 5);
  r0 = local_rect(five[0]); r2 = local_rect(five[2]);
  RECT r3 = local_rect(five[3]), r4 = local_rect(five[4]);
  CHECK(r0.right == 133 && r2.right == 400 && r0.bottom == 100 &&
        r3.top == 100 && r3.left == 0 && r3.right == 200 && r4.left == 200 &&
        r4.right == 400 && r4.bottom == 200);
  /* disabled, minimised and a maximised window */
  EnableWindow(k[1], 0);
  CHECK(CascadeWindows(p, MDITILE_SKIPDISABLED, &area, 3, k) == 2);
  EnableWindow(k[1], 1);
  ShowWindow(k[0], 3);
  CHECK(IsZoomed(k[0]));
  CHECK(TileWindows(p, 0, &area, 3, k) == 3 && !IsZoomed(k[0]));
  ShowWindow(k[2], 6);
  CHECK(IsIconic(k[2]) && TileWindows(p, 0, &area, 3, k) == 2);
  /* minimised children line up along the bottom of the parent */
  ShowWindow(k[1], 6);
  RECT client;
  CHECK(GetClientRect(p, &client) && ArrangeIconicWindows(p) == 24);
  r1 = local_rect(k[1]); r2 = local_rect(k[2]);
  CHECK(r2.left == 0 && r2.top == client.bottom - 24 && r1.left == 160 &&
        r1.top == client.bottom - 24);
  CHECK(ArrangeIconicWindows(U32_DESKTOP) == 24);
  CHECK(!CascadeWindows((HWND)(uintptr_t)0x7777, 0, 0, 0, 0) &&
        GetLastError() == 1400);
  /* top-level windows: the tool window and the topmost one are not arranged */
  HWND top[3];
  for (UINT i = 0; i < 3; i++)
    top[i] = CreateWindowExA(i == 1 ? WS_EX_TOOLWINDOW : 0, "USER fixture", "top",
                             WS_VISIBLE | WS_CAPTION | WS_THICKFRAME, 5, 40, 60, 60, 0, 0, 0, 0);
  CHECK(SetWindowPos(top[2], HWND_TOPMOST, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE));
  RECT work = {0, 32, 800, 600};
  CHECK(TileWindows(0, 0, &work, 3, top) == 1);
  CHECK(local_rect(top[0]).left == 0 && local_rect(top[0]).top == 32 &&
        local_rect(top[0]).right == 800 && local_rect(top[1]).left == 5);
  /* A fixed-size property dialog moves but never takes the cell's size. */
  HWND fixed=CreateWindowExA(0,"USER fixture","Display Properties",WS_VISIBLE | WS_CAPTION,
                              27,61,260,180,0,0,0,0);
  RECT fixed_before=local_rect(fixed); HWND mixed[2]={top[0],fixed};
  CHECK(CascadeWindows(0,0,&work,2,mixed)==2);
  RECT fr=local_rect(fixed);
  CHECK(fr.right-fr.left==fixed_before.right-fixed_before.left && fr.bottom-fr.top==fixed_before.bottom-fixed_before.top);
  CHECK(TileWindows(0,MDITILE_HORIZONTAL,&work,2,mixed)==2);
  fr=local_rect(fixed);
  CHECK(fr.right-fr.left==fixed_before.right-fixed_before.left && fr.bottom-fr.top==fixed_before.bottom-fixed_before.top);
  CHECK(TileWindows(0,MDITILE_VERTICAL,&work,2,mixed)==2);
  fr=local_rect(fixed);
  CHECK(fr.right-fr.left==fixed_before.right-fixed_before.left && fr.bottom-fr.top==fixed_before.bottom-fixed_before.top);
  CHECK(DestroyWindow(fixed));
  for (UINT i = 0; i < 3; i++) CHECK(DestroyWindow(top[i]));
  CHECK(DestroyWindow(p));
  printf("TRACE arrange: cascade tile zorder grid skip restore iconic "
         "toplevel\n");
}
/* G4 (WM-7, WM-8): the maximised state travels with the placement (state 3),
 * the desktop's zoom reaches the program as WM_SIZE SIZE_MAXIMIZED, and the
 * track sizes of WM_GETMINMAXINFO go to the desktop once and when they change. */
static UINT sent_count(UINT opcode);
static const struct ciuki_message *last_sent(UINT opcode) {
  for (UINT i = outgoing_count; i-- > 0;)
    if (outgoing[i].data[1] == opcode)
      return &outgoing[i];
  return 0;
}
/* fx-winpos: the desktop's zoom of zoom_window answers its PLACE state 3 */
static struct u32_window *zoom_window;
static void zoom_answer(const struct ciuki_message *sent, BOOL after_result) {
  if (after_result || sent->data[1] != DESK_V3_PLACE || desk_get32(sent->data + 16 + 20) != 3)
    return;
  UINT zoomed[] = {700, 500, 1, 9, 0, 32, 3, 0};
  event(zoom_window, DESK_CONFIGURE, zoomed, 8);
}
static void test_zoom_limits(void) {
  HWND h = CreateWindowExA(0, "USER fixture", "zoom", WS_VISIBLE | WS_CAPTION,
                           30, 40, 220, 160, 0, 0, 0, 0);
  CHECK(h);
  struct u32_window *w = u32_window(h);
  ValidateRect(h, 0);
  outgoing_count = 0;
  minmax_set = 0;
  CHECK(SetWindowPos(h, 0, 31, 41, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE));
  CHECK(last_sent(DESK_V3_PLACE) && !sent_count(DESK_V3_LIMITS));   /* defaults are not sent */
  minmax_set = 1;
  CHECK(SetWindowPos(h, 0, 32, 41, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE));
  CHECK(!sent_count(DESK_V3_LIMITS)); /* moving reuses the last answer */
  CHECK(SetWindowPos(h, 0, 32, 41, 220, 160, SWP_NOZORDER | SWP_NOACTIVATE));
  const struct ciuki_message *l = last_sent(DESK_V3_LIMITS);
  CHECK(l && sent_count(DESK_V3_LIMITS) == 1 && l->length == 32 &&
        desk_get32(l->data + 16) == 194 && desk_get32(l->data + 20) == 73 &&
        desk_get32(l->data + 24) == 494 && desk_get32(l->data + 28) == 373);
  CHECK(SetWindowPos(h, 0, 33, 41, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE));
  CHECK(sent_count(DESK_V3_LIMITS) == 1);   /* unchanged */
  minmax_set = 0;
  /* ShowWindow(SW_MAXIMIZE): the placement asks for state 3. The desktop
   * answers it with its zoom before the RESULT (apps/desktop v3_place), and
   * fx-winpos makes that answer part of the same ShowWindow: one
   * WM_WINDOWPOSCHANGED, one WM_SIZE SIZE_MAXIMIZED with the desktop's size. */
  traces = 0;
  zoom_window = w;
  desk_reply_hook = zoom_answer;
  ShowWindow(h, 3);
  desk_reply_hook = 0;
  const struct ciuki_message *pl = last_sent(DESK_V3_PLACE);
  CHECK(IsZoomed(h) && pl && desk_get32(pl->data + 16 + 20) == 3);
  UINT size_zoom = 0, changed = 0;
  for (UINT i = 0; i < traces; i++) {
    if (trace[i].h == h && trace[i].m == WM_SIZE && trace[i].wp == SIZE_MAXIMIZED &&
        trace[i].lp == (700 | (500 << 16)))
      size_zoom++;
    changed += trace[i].h == h && trace[i].m == WM_WINDOWPOSCHANGED;
  }
  CHECK(size_zoom == 1 && changed == 1 && IsZoomed(h) && !IsIconic(h));
  /* the same geometry again later (a fresh serial): no message */
  traces = 0;
  UINT zoomed[] = {700, 500, 1, 9, 0, 32, 3, 0};
  event(w, DESK_CONFIGURE, zoomed, 8);
  u32_pump();
  for (UINT i = 0; i < traces; i++)
    CHECK(trace[i].h != h || (trace[i].m != WM_SIZE && trace[i].m != WM_WINDOWPOSCHANGED));
  /* fx-is5boot: GetWindowPlacement reports the state USER holds. */
  extern BOOL W32API GetWindowPlacement(HWND, void *);
  struct { UINT length, flags, show; POINT minimum, maximum; RECT normal; } place;
  memset(&place, 0x5a, sizeof(place));
  CHECK(GetWindowPlacement(h, &place) && place.length == 44 && !place.flags && place.show == 3 &&
        place.minimum.x == -1 && place.maximum.y == -1);
  CHECK(!GetWindowPlacement((HWND)(uintptr_t)0x7ff0, &place) && GetLastError() == 1400);
  /* the desktop restores it (title button): state 0 clears the maximised state */
  traces = 0;
  UINT normal[] = {220, 160, 1, 10, 30, 40, 0, 0};
  event(w, DESK_CONFIGURE, normal, 8);
  u32_pump();
  UINT size_restore = 0;
  for (UINT i = 0; i < traces; i++)
    if (trace[i].h == h && trace[i].m == WM_SIZE && trace[i].wp == SIZE_RESTORED)
      size_restore++;
  CHECK(size_restore == 1 && !IsZoomed(h));
  RECT frame_rect, area;
  CHECK(GetWindowPlacement(h, &place) && place.show == 1 && GetWindowRect(h, &frame_rect) &&
        SystemParametersInfoA(48, 0, &area, 0) && place.normal.left == frame_rect.left - area.left &&
        place.normal.bottom == frame_rect.bottom - area.top);
  CHECK(DestroyWindow(h));
  printf("TRACE zoom: placement state 3, SIZE_MAXIMIZED, SIZE_RESTORED, "
         "WM_GETMINMAXINFO track sizes sent once\n");
}
#define SEAM_INVALID ((int32_t)0x80070057u)
#define SEAM_NOCLIP ((int32_t)0x887602cdu)
#define SEAM_MORE ((int32_t)0x887602b2u)
static UINT sent_count(UINT opcode) {
  UINT n = 0;
  for (UINT i = 0; i < outgoing_count; i++)
    n += outgoing[i].data[1] == opcode;
  return n;
}
static struct {
  uintptr_t hwnd;
  volatile int done;
  struct dd_lease lease;
  DWORD count;
  int32_t clip;
} worker;
/* The DirectDraw pacing worker: no USER lock, no desktop I/O. */
static void *poll_worker(void *unused) {
  (void)unused;
  for (UINT i = 0; i < 1000; i++) {
    w32_user_display_poll(worker.hwnd, &worker.lease);
    worker.count = 0;
    worker.clip = w32_user_display_clip(worker.hwnd, 0, &worker.count);
  }
  __atomic_store_n(&worker.done, 1, __ATOMIC_RELEASE);
  return 0;
}
/* f7 (Quake III Arena): ChangeDisplaySettingsA/EnumDisplaySettingsA over
 * the fixture display (800x600x32, hardware modes 640x480x32, 800x600x32),
 * CloseWindow and the gdi32 seams. */
static void q3_devmode(uint8_t *dm, UINT size, DWORD fields, DWORD w, DWORD h, DWORD bpp) {
  memset(dm, 0, 156);
  w32_put16(dm + 36, (uint16_t)size);
  w32_put32(dm + 40, fields);
  w32_put32(dm + 104, bpp);
  w32_put32(dm + 108, w);
  w32_put32(dm + 112, h);
}
/* fx-alttab: the production desktop's Alt+Tab out of a full-screen lease
 * and the taskbar button that returns, message for message (desktop host
 * test v3_test.c alttab_minimises_full_screen): the active window's
 * deactivation (ACTIVATE 0, another application), the revoke of the lease
 * window (LEASE_EVENT 3), then CONFIGURE state 1 of the program's
 * full-screen window unless its DirectDraw level kept the window
 * (DDSCL_NOWINDOWCHANGES). Back: the regrant to the lease window
 * (LEASE_EVENT 1), the activation (ACTIVATE 1), CONFIGURE state 0. */
static void alttab_configure(HWND h, RECT client, UINT state) {
  struct u32_window *w = u32_window(h);
  CHECK(w);
  UINT v[8] = {(UINT)(client.right - client.left), (UINT)(client.bottom - client.top), 1, w->serial + 1,
               (UINT)client.left, (UINT)client.top, state, u32_style(w)};
  event(w, DESK_CONFIGURE, v, 8);
}
static void alttab_leave(HWND active, HWND lease_window, RECT client, DWORD w, DWORD h, DWORD bpp, BOOL keep) {
  UINT off[2] = {0, 0};
  event(u32_window(active), DESK_V3_ACTIVATE, off, 2);
  lease_event(u32_window(lease_window)->wire, u32_window(lease_window)->generation, 3, w, h, bpp);
  if (!keep)
    alttab_configure(active, client, 1);
  u32_pump();
  discard();
}
static void alttab_back(HWND active, HWND lease_window, RECT client, DWORD w, DWORD h, DWORD bpp, BOOL keep) {
  UINT on[2] = {1, 1};
  lease_event(u32_window(lease_window)->wire, u32_window(lease_window)->generation, 1, w, h, bpp);
  event(u32_window(active), DESK_V3_ACTIVATE, on, 2);
  if (!keep)
    alttab_configure(active, client, 0);
  u32_pump();
  discard();
}
/* The desktop's own activation of the program's window (the fixture's
 * SetForegroundWindow gets no compositor focus event). */
static void alttab_active(HWND h) {
  UINT on[2] = {1, 1};
  event(u32_window(h), DESK_V3_ACTIVATE, on, 2);
  u32_pump();
  discard();
  CHECK(GetActiveWindow() == h && GetForegroundWindow() == h);
}
static UINT trace_with(HWND h, UINT m, WPARAM wp) {
  for (UINT i = 0; i < traces; i++)
    if (trace[i].h == h && trace[i].m == m && trace[i].wp == wp)
      return i;
  return 9999;
}
/* What the program's window procedure saw: WM_ACTIVATE(WA_INACTIVE), then
 * WM_ACTIVATEAPP(FALSE), then (unless kept) WM_SIZE(SIZE_MINIMIZED); on the
 * return WM_ACTIVATEAPP(TRUE) and WM_SIZE(SIZE_RESTORED). */
static void alttab_check_leave(HWND h, BOOL keep) {
  UINT inactive = trace_with(h, WM_ACTIVATE, 0), app = trace_with(h, WM_ACTIVATEAPP, 0),
       iconic = trace_with(h, WM_SIZE, 1 /* SIZE_MINIMIZED */);
  CHECK(inactive < 9999 && app < 9999 && inactive < app);
  CHECK(keep ? iconic == 9999 : (iconic < 9999 && iconic > app));
  CHECK(!!IsIconic(h) == !keep && GetForegroundWindow() != h);
}
static void alttab_check_back(HWND h, BOOL keep) {
  UINT app = trace_with(h, WM_ACTIVATEAPP, 1), restored = trace_with(h, WM_SIZE, 0 /* SIZE_RESTORED */);
  CHECK(app < 9999 && (keep ? restored == 9999 : restored < 9999));
  CHECK(!IsIconic(h) && GetForegroundWindow() == h);
}
static HWND mode_retiring,mode_replacement;
static void mode_destroy_during_wait(void) {
  ui_kernel_schedule(0);
  /* Deliver the original answer while destruction pumps, then reuse its
   * slot before the suspended lease caller regains USER. */
  lease_hold_until=GetTickCount();
  CHECK(DestroyWindow(mode_retiring));
  mode_replacement=CreateWindowExA(0,"USER fixture","replacement during mode wait",
      WS_POPUP|WS_VISIBLE,0,0,32,32,0,0,0,0);
  CHECK(mode_replacement);
}
static DWORD child_idle_at;
static void child_becomes_idle(void) {
  /* This callback runs on the caller's sleep. Another GUI thread must be
   * able to take USER's lock while the installer waits for the child. */
  unsigned previous = ui_kernel_current();
  ui_kernel_switch(1);
  (void)GetQueueStatus(QS_ALLINPUT);
  ui_kernel_switch(previous);
  if ((int32_t)(GetTickCount() - child_idle_at) >= 0) {
    ui_kernel_schedule(0);
    ui_kernel_child_wait(0, 1);
  }
}
static DWORD child_exit_at;
static void child_exits(void) {
  if ((int32_t)(GetTickCount() - child_exit_at) >= 0) {
    ui_kernel_schedule(0);
    ui_kernel_child_alive(0);
  }
}
static void test_input_idle(void) {
  extern uint32_t ui_kernel_child_feedback(uint32_t);
  HANDLE h = (HANDLE)(uintptr_t)ui_kernel_child_handle(1);
  DWORD start = GetTickCount();
  /* fx-inst-acceptance (Windows 95/98 WinExec semantics): a GUI-subsystem
   * child that has not created its message queue yet is not idle, so the
   * caller waits; only the timeout, the child's idle point or its exit end
   * the wait. (The previous rule answered ERROR_NOT_GUI_PROCESS at once.) */
  CHECK(WaitForInputIdle(h, 0) == W32_WAIT_TIMEOUT);
  CHECK(WaitForInputIdle(h, 25) == W32_WAIT_TIMEOUT && GetTickCount() - start == 25);
  /* The child creates its queue and reaches its first GetMessage while the
   * parent waits without a limit. */
  start = GetTickCount();
  child_idle_at = start + 40;
  ui_kernel_schedule(child_becomes_idle);
  CHECK(WaitForInputIdle(h, W32_INFINITE) == 0);
  CHECK(GetTickCount() - start >= 40 && GetTickCount() - start < 100);
  ui_kernel_schedule(0);
  CHECK(WaitForInputIdle(h, 0) == 0); /* the latch is a process fact */
  ui_kernel_close_handle(U32_PTR(h));
  /* A child that exits before its first idle point ends the wait with a
   * failure instead of the whole timeout; closing the handle does the same. */
  h = (HANDLE)(uintptr_t)ui_kernel_child_handle(1);
  ui_kernel_child_wait(0, 0);
  start = GetTickCount();
  ui_kernel_schedule(child_exits);
  child_exit_at = start + 30;
  CHECK(WaitForInputIdle(h, 5000) == W32_WAIT_FAILED && GetLastError() == 6);
  CHECK(GetTickCount() - start >= 30 && GetTickCount() - start < 100);
  ui_kernel_schedule(0);
  ui_kernel_child_alive(1);
  ui_kernel_close_handle(U32_PTR(h));
  h = (HANDLE)(uintptr_t)ui_kernel_child_handle(1);
  start = GetTickCount();
  ui_kernel_child_wait(0, 0); /* create a runtime queue without becoming idle */
  CHECK(WaitForInputIdle(h, 0) == W32_WAIT_TIMEOUT);
  CHECK(WaitForInputIdle(h, 25) == W32_WAIT_TIMEOUT && GetTickCount() - start == 25);
  ui_kernel_child_wait(1, 1); /* pending input is not idle */
  CHECK(WaitForInputIdle(h, 0) == W32_WAIT_TIMEOUT);
  ui_kernel_child_wait(0, 0); /* nonblocking poll is not a wait for input */
  CHECK(WaitForInputIdle(h, 0) == W32_WAIT_TIMEOUT);
  CHECK(ui_kernel_child_feedback(1));
  child_idle_at = GetTickCount() + 20;
  ui_kernel_schedule(child_becomes_idle);
  CHECK(WaitForInputIdle(h, 100) == 0);
  CHECK(!ui_kernel_child_feedback(0));
  ui_kernel_child_wait(1, 1); /* a satisfied latch survives later work */
  CHECK(WaitForInputIdle(h, 0) == 0);
  ui_kernel_close_handle(U32_PTR(h));
  CHECK(WaitForInputIdle(h, 0) == W32_WAIT_FAILED && GetLastError() == 6);
  h = (HANDLE)(uintptr_t)ui_kernel_child_handle(1);
  ui_kernel_child_wait(0, 0);
  ui_kernel_switch(2);
  MSG msg;
  CHECK(ui_kernel_child_feedback(1));
  CHECK(!PeekMessageA(&msg,0,0,0,2 /* PM_NOYIELD */));
  CHECK(ui_kernel_child_feedback(0));
  ui_kernel_switch(0);
  CHECK(WaitForInputIdle(h,0)==W32_WAIT_TIMEOUT);
  ui_kernel_switch(2);
  CHECK(!PeekMessageA(&msg,0,0,0,0));
  CHECK(!ui_kernel_child_feedback(0));
  ui_kernel_switch(0);
  CHECK(WaitForInputIdle(h,0)==0);
  ui_kernel_close_handle(U32_PTR(h));
  h = (HANDLE)(uintptr_t)ui_kernel_child_handle(0);
  start = GetTickCount();
  CHECK(WaitForInputIdle(h, W32_INFINITE) == W32_WAIT_FAILED && GetLastError() == 1471);
  CHECK(GetTickCount() == start);
  ui_kernel_close_handle(U32_PTR(h));
  ui_kernel_child_wait(0, 0);
  puts("TRACE fx-q3hang input idle: no-queue GUI child makes the caller wait (timeout, idle, exit), busy timeout, pending input, first idle latch, invalid/console, USER lock released");
}
/* fx-q3msg: an empty PeekMessage loop (Quake III Sys_PumpEvents: PeekMessage
 * PM_NOREMOVE about 500 times a second) reads the production kernel's queue
 * status page and makes no W32_MESSAGE or W32_SESSION call; anything queued
 * by another thread or process, a session latch, a WM_QUIT and Wine's 3 s
 * guard each bring the calls back exactly when they are needed. */
static unsigned queue_call_total(void) {
  unsigned n = 0;
  for (unsigned i = 0; i < 16; i++) n += ui_kernel_message_calls(i);
  return n;
}
static void test_queue_status(void) {
  MSG msg;
  ui_kernel_switch(0);
  DWORD me = GetCurrentThreadId();
  while (PeekMessageA(&msg, 0, 0, 0, 1)) {
  }
  CHECK(!PeekMessageA(&msg, 0, 0, 0, 0)); /* warm: queue, record, idle latch */
  const volatile struct ciuki_w32_queue_status *page = ui_kernel_queue_status();
  CHECK(page && page->version == CIUKI_W32_QUEUE_VERSION);
  const volatile struct ciuki_w32_queue_cursor *cursor =
      (const volatile void *)((uintptr_t)page + CIUKI_W32_QUEUE_CURSOR);
  CHECK(cursor->sequence && !(cursor->sequence & 1) && !cursor->armed);
  const volatile struct ciuki_w32_queue_thread *r = 0;
  for (unsigned i = 0; i < CIUKI_W32_QUEUE_THREADS; i++)
    if (page->threads[i].tid == me) r = &page->threads[i];
  CHECK(r && !r->queued && !(r->changed & (QS_POSTMESSAGE | QS_SENDMESSAGE | QS_INPUT)));
  unsigned idle_calls = (page->flags & CIUKI_W32_QUEUE_IDLE) ? 0 : 200;
  unsigned before = queue_call_total(), idle_before = ui_kernel_message_calls(W32_MSG_INPUT_IDLE);
  for (unsigned i = 0; i < 100; i++) {
    CHECK(!PeekMessageA(&msg, 0, 0, 0, 0));
    CHECK(!PeekMessageA(&msg, 0, 0, 0, 1));
  }
  /* Only INPUT_IDLE stays while the kernel has not latched this process. */
  CHECK(queue_call_total() - before == ui_kernel_message_calls(W32_MSG_INPUT_IDLE) - idle_before);
  CHECK(ui_kernel_message_calls(W32_MSG_INPUT_IDLE) - idle_before == idle_calls);
  /* Another thread of the process posts: the next peek selects it. */
  ui_kernel_switch(1);
  CHECK(PostThreadMessageA(me, WM_USER + 7, 1, 2));
  ui_kernel_switch(0);
  CHECK(r->queued & QS_POSTMESSAGE);
  before = ui_kernel_message_calls(W32_MSG_SELECT);
  CHECK(PeekMessageA(&msg, 0, 0, 0, 1) && msg.message == WM_USER + 7 && msg.wParam == 1 && msg.lParam == 2);
  CHECK(ui_kernel_message_calls(W32_MSG_SELECT) == before + 1);
  CHECK(!PeekMessageA(&msg, 0, 0, 0, 1));
  before = queue_call_total() - ui_kernel_message_calls(W32_MSG_INPUT_IDLE);
  CHECK(!PeekMessageA(&msg, 0, 0, 0, 1));
  CHECK(queue_call_total() - ui_kernel_message_calls(W32_MSG_INPUT_IDLE) == before);
  /* A thread of the other process posts (same credentials). */
  ui_kernel_switch(2);
  CHECK(PostThreadMessageA(me, WM_USER + 8, 3, 4));
  ui_kernel_switch(0);
  CHECK(PeekMessageA(&msg, 0, 0, 0, 1) && msg.message == WM_USER + 8 && msg.wParam == 3);
  /* A filtered peek for another range leaves a queued message there. */
  CHECK(PostThreadMessageA(me, WM_USER + 9, 0, 0));
  CHECK(!PeekMessageA(&msg, 0, WM_USER + 10, WM_USER + 20, 1));
  CHECK(PeekMessageA(&msg, 0, WM_USER + 9, WM_USER + 9, 1) && msg.message == WM_USER + 9);
  /* A session latch: the next peek makes the SESSION call, then none. */
  before = ui_kernel_message_calls(15);
  CHECK(!PeekMessageA(&msg, 0, 0, 0, 1));
  CHECK(ui_kernel_message_calls(15) == before);
  ui_kernel_session_notify(GetCurrentProcessId(), me);
  CHECK(r->services & CIUKI_W32_QUEUE_SESSION);
  CHECK(!PeekMessageA(&msg, 0, 0, 0, 1));
  CHECK(ui_kernel_message_calls(15) == before + 1 && !(r->services & CIUKI_W32_QUEUE_SESSION));
  CHECK(!PeekMessageA(&msg, 0, 0, 0, 1));
  CHECK(ui_kernel_message_calls(15) == before + 1);
  /* WM_QUIT is published as QS_POSTMESSAGE and retrieved once. */
  PostQuitMessage(5);
  CHECK(r->queued & QS_POSTMESSAGE);
  CHECK(PeekMessageA(&msg, 0, 0, 0, 1) && msg.message == WM_QUIT && msg.wParam == 5);
  CHECK(!(r->queued & QS_POSTMESSAGE));
  CHECK(!PeekMessageA(&msg, 0, 0, 0, 1));
  /* A due timer: the changed MARK is made and the wait does not block. */
  uintptr_t timer = SetTimer(0, 0, 10, 0);
  CHECK(timer);
  CHECK(!PeekMessageA(&msg, 0, 0, 0, 1));
  before = ui_kernel_message_calls(W32_MSG_MARK);
  ui_kernel_pause(10);
  uint64_t deadline;
  ui_kernel_idle_begin(UINT32_MAX);
  CHECK(MsgWaitForMultipleObjectsEx(0, 0, W32_INFINITE, QS_ALLINPUT, MWMO_INPUTAVAILABLE) == 0);
  CHECK(ui_kernel_idle_end(&deadline) == 0);
  CHECK(ui_kernel_message_calls(W32_MSG_MARK) > before && (r->synthetic & QS_TIMER));
  CHECK(PeekMessageA(&msg, 0, 0, 0, 1) && msg.message == WM_TIMER && msg.wParam == timer);
  CHECK(KillTimer(0, timer));
  CHECK(!PeekMessageA(&msg, 0, 0, 0, 1) && !(r->synthetic & QS_TIMER));
  /* Wine's guard: after 3 s one peek makes every call again. */
  before = ui_kernel_message_calls(W32_MSG_SELECT);
  unsigned session = ui_kernel_message_calls(15);
  ui_kernel_pause(3000);
  CHECK(!PeekMessageA(&msg, 0, 0, 0, 1));
  CHECK(ui_kernel_message_calls(W32_MSG_SELECT) == before + 1 && ui_kernel_message_calls(15) == session + 1);
  CHECK(!PeekMessageA(&msg, 0, 0, 0, 1));
  CHECK(ui_kernel_message_calls(W32_MSG_SELECT) == before + 1 && ui_kernel_message_calls(15) == session + 1);
  /* A GUI process whose input-idle latch is set (Quake III after its first
   * empty peek): 200 empty peeks make no queue call at all. */
  HANDLE child = (HANDLE)(uintptr_t)ui_kernel_child_handle(1);
  ui_kernel_switch(2);
  while (PeekMessageA(&msg, 0, 0, 0, 1)) {
  }
  CHECK(!PeekMessageA(&msg, 0, 0, 0, 0));
  CHECK(ui_kernel_queue_status()->flags & CIUKI_W32_QUEUE_IDLE);
  before = queue_call_total();
  for (unsigned i = 0; i < 100; i++) {
    CHECK(!PeekMessageA(&msg, 0, 0, 0, 0));
    CHECK(!PeekMessageA(&msg, 0, 0, 0, 1));
  }
  unsigned gui_calls = queue_call_total() - before;
  CHECK(!gui_calls);
  ui_kernel_switch(0);
  ui_kernel_close_handle(U32_PTR(child));
  /* A fixture without the page (backend hook NULL) makes every call. */
  struct u32_backend saved = u32_backend, plain = u32_backend;
  plain.queue_status = 0;
  u32_set_backend(&plain);
  before = ui_kernel_message_calls(W32_MSG_SELECT);
  CHECK(!PeekMessageA(&msg, 0, 0, 0, 1));
  CHECK(ui_kernel_message_calls(W32_MSG_SELECT) == before + 1);
  u32_set_backend(&saved);
  printf("TRACE fx-q3msg queue status: 200 empty peeks, %u message calls (idle latch %s), GUI process with latch %u calls; post (thread, process), filter, session, quit, due timer, 3 s guard, no page\n",
         idle_calls, idle_calls ? "unset" : "set", gui_calls);
}
extern BOOL W32API EnumDisplayMonitors(HDC, const RECT *,
                                      BOOL (W32API *)(HANDLE, HDC, RECT *, LPARAM), LPARAM);
extern HANDLE W32API MonitorFromPoint(POINT, DWORD);
static UINT monitor_calls;
static HDC monitor_dc;
static RECT monitor_rect;
static BOOL W32API monitor_callback(HANDLE monitor, HDC dc, RECT *r, LPARAM keep) {
  CHECK(monitor == MonitorFromPoint((POINT){0, 0}, 1) && dc == monitor_dc &&
        EqualRect(r, &monitor_rect));
  monitor_calls++;
  return (BOOL)keep;
}
static void test_demoshield_screen_dc(void) {
  if (!host_gdi_proc) return;
  BOOL saved_modules = host_modules, saved_real = real_gdi;
  host_modules = real_gdi = 1;
  u32_set_gdi(0);
  DWORD(W32API *type)(DWORD) = host_gdi_proc("GetObjectType");
  int(W32API *clip)(DWORD, RECT *) = host_gdi_proc("GetClipBox");
  DWORD(W32API *bitmap)(DWORD, int, int) = host_gdi_proc("CreateCompatibleBitmap");
  DWORD(W32API *memory)(DWORD) = host_gdi_proc("CreateCompatibleDC");
  DWORD(W32API *select)(DWORD, DWORD) = host_gdi_proc("SelectObject");
  BOOL(W32API *delete_object)(DWORD) = host_gdi_proc("DeleteObject");
  BOOL(W32API *delete_dc)(DWORD) = host_gdi_proc("DeleteDC");
  LONG(W32API *get_bits)(DWORD, LONG, void *) = host_gdi_proc("GetBitmapBits");
  /* Drive the actual USER format query through GDI, including a layout
   * switch inside its capabilities cache interval. */
  for (unsigned mode = 0; mode < 4; mode++) {
    display_override[0] = 800; display_override[1] = 600;
    display_override[2] = mode < 2 ? 16 : mode == 2 ? 8 : 32;
    display_rgb555 = mode == 1;
    DWORD format[6], caps[4] = {0, 0, 0, 0xabcdef};
    CHECK(w32_user_display_caps(caps) && caps[3] == 0xabcdef);
    CHECK(w32_user_display_format(format));
    CHECK(format[0] == 800 && format[1] == 600 && format[2] == display_override[2]);
    CHECK(format[3] == (mode == 0 ? 0xf800u : mode == 1 ? 0x7c00u : mode == 2 ? 0 : 0xff0000u));
    CHECK(format[4] == (mode == 0 ? 0x7e0u : mode == 1 ? 0x3e0u : mode == 2 ? 0 : 0xff00u));
    CHECK(format[5] == (mode < 2 ? 0x1fu : mode == 2 ? 0 : 0xffu));
    HDC screen = GetDC(0);
    DWORD dc = U32_PTR(screen);
    RECT box;
    CHECK(screen && type(dc) == 3 && clip(dc, &box) == 2);
    CHECK(box.left == 0 && box.top == 0 && box.right == 800 && box.bottom == 600);
    DWORD canvas = bitmap(dc, 4, 2), mem = memory(dc);
    CHECK(canvas && mem && !select(dc, canvas));
    DWORD old = select(mem, canvas);
    CHECK(old && type(mem) == 10);
    if (mode < 2) {
      const struct u32_graphics *g = u32_graphics();
      uint16_t pixels[8] = {0};
      CHECK(g && g->patblt);
      DWORD(W32API *brush)(DWORD) = host_gdi_proc("CreateSolidBrush");
      DWORD green = brush(0x008000); /* COLORREF RGB(0,128,0) */
      DWORD old_brush = select(mem, green);
      CHECK(green && old_brush && g->patblt(mem, 0, 0, 4, 2, 0xf00021)); /* PATCOPY */
      CHECK(get_bits(canvas, sizeof(pixels), pixels) == sizeof(pixels));
      CHECK(pixels[0] == (mode == 0 ? 0x400 : 0x200));
      CHECK(select(mem, old_brush) == green && delete_object(green));
    }
    CHECK(select(mem, old) == canvas && delete_object(canvas) && delete_dc(mem));
    CHECK(ReleaseDC(0, screen) == 1);
  }
  memset(display_override, 0, sizeof(display_override));
  display_rgb555 = 0;
  CHECK(!w32_user_display_format(0));
  /* Restore cached display data before unrelated cases. */
  HDC screen = GetDC(0);
  RECT box;
  CHECK(screen && clip(U32_PTR(screen), &box) == 2 && ReleaseDC(0, screen) == 1);
  host_modules = saved_modules; real_gdi = saved_real;
  u32_set_gdi(&test_gdi);
  puts("PASS fx-u13demoshield USER GetDC(NULL): device type, logical bounds, bitmap rejection, RGB555/RGB565 format");
}
static void test_startup_console_cost(void) {
  struct timespec begin,end;
  UINT before=outgoing_count,leases=sent_count(DESK_V3_LEASE),updates=sent_count(DESK_DAMAGE);
  HWND console=CreateWindowExA(0,"USER fixture","startup console model",WS_CAPTION,
                                 0,0,320,200,0,0,0,0);
  CHECK(console && !IsWindowVisible(console));
  HWND output=CreateWindowExA(0,"Static","",WS_CHILD|WS_VISIBLE,4,4,300,160,console,0,0,0);
  CHECK(output);
  for (unsigned i=0;i<64;i++) CHECK(SetWindowTextA(output,"Loading archive / binding module"));
  u32_flush_now();
  CHECK(!IsWindowVisible(console) && sent_count(DESK_DAMAGE)==updates);
  BOOL saved_modules=host_modules;host_modules=1;
  CHECK(!clock_gettime(CLOCK_MONOTONIC,&begin));
  ShowWindow(console,5); CHECK(IsWindowVisible(console));
  CHECK(UpdateWindow(console));
  /* The dedicated acceptance runner prebuilds this worker. Its real PE
   * binder/file reads and desktop composition execute inside the visible
   * console interval; no compiler or fixture preparation is timed. */
  const char *worker=getenv("CIUKI_FSLIFE_STARTUP_WORKER");
  if(worker) {
    pid_t child=fork();CHECK(child>=0);
    if(!child){execl("/usr/bin/python3","python3","-B",worker,(char *)0);_exit(127);}
    int status=0;CHECK(waitpid(child,&status,0)==child && status==0);
  }
  uint8_t dm[156];q3_devmode(dm,148,0x80000|0x100000,640,480,0);
  CHECK(ChangeDisplaySettingsA(dm,4)==0);
  DWORD mode[3];CHECK(w32_user_display_mode(mode) && mode[0]==640 && mode[1]==480);
  CHECK(!clock_gettime(CLOCK_MONOTONIC,&end));
  uint64_t ns=(uint64_t)(end.tv_sec-begin.tv_sec)*1000000000u+end.tv_nsec-begin.tv_nsec;
  CHECK(ns<=3000000000ull); /* asserted show request -> successful game mode budget */
  CHECK(outgoing_count-before<=32 && sent_count(DESK_V3_LEASE)==leases+1);
  CHECK(ChangeDisplaySettingsA(0,0)==0);
  ShowWindow(console,0);CHECK(!IsWindowVisible(console));
  CHECK(DestroyWindow(console));host_modules=saved_modules;
  printf("PASS fx-fslife console startup bounded: workload=%u show_to_mode_us=%llu budget_us=3000000 packets=%u packet_bound=32 hidden_frames=0\n",
         !!worker,(unsigned long long)(ns/1000),outgoing_count-before);
}

/* fx-d3d89 round 3: EnumDisplayDevicesW/A DeviceString names the adapter as
 * opengl32's gl_adapter_query does for Direct3D: every row of the shared
 * generated table by the PCI vendor:device of a display-class function, then
 * the firmware's product string, then "CiukiOS display adapter".
 * Round 4 (lead decision 5): the product string is given whole, every byte
 * outside printable ASCII mapped to '?' (the boot loader's rule), never cut. */
#include "../../../../sdk/win32/opengl32/adapter_names.inc"
static BOOL display_wide_is(const uint8_t *dd, UINT offset, const char *text) {
  for (UINT i = 0; i < 128; i++) {
    if (w32_u16(dd + offset + i * 2) != (uint8_t)text[i]) return 0;
    if (!text[i]) return 1;
  }
  return 0;
}
static void display_identity_set(uint16_t vendor, uint16_t device, uint16_t cls, const char *product) {
  memset(&display_identity, 0, sizeof(display_identity));
  display_identity.vendor = vendor;
  display_identity.device = device;
  display_identity.cls = cls;
  memcpy(display_identity.product, product, strnlen(product, sizeof(display_identity.product)));
}
static void test_display_device_string(uint8_t *dd, const WCHAR *monitor) {
  extern BOOL W32API EnumDisplayDevicesW(const WCHAR *, DWORD, void *, DWORD);
  extern BOOL W32API EnumDisplayDevicesA(const char *, DWORD, void *, DWORD);
  w32_put32(dd, 840);
  display_identity_set(0, 0, 0, "");
  CHECK(EnumDisplayDevicesW(0, 0, dd, 0) && display_wide_is(dd, 68, "CiukiOS display adapter") &&
        display_wide_is(dd, 328, "CIUKIOS\\DISPLAY1"));
  display_identity_set(0x102b, 0x0525, 3, "Matrox firmware");
  CHECK(EnumDisplayDevicesW(0, 0, dd, 0) &&
        display_wide_is(dd, 68, "Matrox Electronics Systems MGA G400/G450") &&
        display_wide_is(dd, 328, "PCI\\VEN_102B&DEV_0525") && dd[840] == 0x55);
  CHECK(EnumDisplayDevicesW(monitor, 0, dd, 0) && display_wide_is(dd, 68, "CiukiOS display monitor"));
  uint8_t narrow[424] = {0};
  w32_put32(narrow, sizeof(narrow));
  CHECK(EnumDisplayDevicesA(0, 0, narrow, 0) &&
        !strcmp((char *)narrow + 36, "Matrox Electronics Systems MGA G400/G450") &&
        !strcmp((char *)narrow + 168, "PCI\\VEN_102B&DEV_0525"));
  UINT rows = 0;
  for (UINT i = 0; i < sizeof(gl_adapter_names) / sizeof(*gl_adapter_names); i++) {
    display_identity_set(gl_adapter_names[i].vendor, gl_adapter_names[i].device, 3, "Firmware product");
    rows += EnumDisplayDevicesW(0, 0, dd, 0) && display_wide_is(dd, 68, gl_adapter_names[i].name);
  }
  CHECK(rows == sizeof(gl_adapter_names) / sizeof(*gl_adapter_names) && rows > 500);
  display_identity_set(0x102b, 0xfffe, 3, "VBE product\001tail"); /* not in the table */
  CHECK(EnumDisplayDevicesW(0, 0, dd, 0) && display_wide_is(dd, 68, "VBE product?tail") &&
        display_wide_is(dd, 328, "PCI\\VEN_102B&DEV_FFFE"));
  /* Round 4: a Latin-1/CP437 byte, DEL and CR LF are each one '?'; the A form narrows the same text. */
  display_identity_set(0x102b, 0xfffe, 3, "Caf\351 \177VGA\r\n");
  CHECK(EnumDisplayDevicesW(0, 0, dd, 0) && display_wide_is(dd, 68, "Caf? ?VGA??"));
  memset(narrow, 0, sizeof(narrow));
  w32_put32(narrow, sizeof(narrow));
  CHECK(EnumDisplayDevicesA(0, 0, narrow, 0) && !strcmp((char *)narrow + 36, "Caf? ?VGA??"));
  display_identity_set(0x102b, 0x0525, 4, "Multimedia function"); /* not display class */
  CHECK(EnumDisplayDevicesW(0, 0, dd, 0) && display_wide_is(dd, 68, "Multimedia function"));
  display_identity_set(0xffff, 0x0525, 3, "No PCI function");
  CHECK(EnumDisplayDevicesW(0, 0, dd, 0) && display_wide_is(dd, 68, "No PCI function") &&
        display_wide_is(dd, 328, "CIUKIOS\\DISPLAY1"));
  char full[65];
  memset(full, 'A', 64); full[64] = 0;
  display_identity_set(0, 0, 0, full); /* 64 bytes, unterminated in the record */
  CHECK(EnumDisplayDevicesW(0, 0, dd, 0) && display_wide_is(dd, 68, full));
  full[0] = (char)0xff; /* 64 bytes, the first not ASCII: all kept */
  display_identity_set(0, 0, 0, full);
  full[0] = '?';
  CHECK(EnumDisplayDevicesW(0, 0, dd, 0) && display_wide_is(dd, 68, full));
  display_identity_set(0, 0, 0, "\001control"); /* round 3 gave the generic name here */
  CHECK(EnumDisplayDevicesW(0, 0, dd, 0) && display_wide_is(dd, 68, "?control"));
  memset(&display_identity, 0, sizeof(display_identity));
  puts("TRACE fx-d3d89 round 3 EnumDisplayDevices DeviceString uses the adapter_names.inc table");
  puts("TRACE fx-d3d89 round 4 DeviceString gives the whole product string, ASCII-safe");
}
static void test_quake3(void) {
  BOOL saved = host_modules;
  host_modules = 1;
  uint8_t dm[156];
  DWORD mode[3], caps[3];
  CHECK(w32_user_display_caps(caps) && caps[0] == 800 && caps[1] == 600 && caps[2] == 32);
  CHECK(ChangeDisplaySettingsA(0, 0) == 0 && !w32_user_display_mode(mode));
  monitor_calls = 0; monitor_dc = 0; monitor_rect = (RECT){0, 0, 800, 600};
  CHECK(EnumDisplayMonitors(0, 0, monitor_callback, 1) && monitor_calls == 1);
  CHECK(!EnumDisplayMonitors(0, 0, monitor_callback, 0) && monitor_calls == 2);
  monitor_rect = (RECT){4, 7, 19, 23};
  CHECK(EnumDisplayMonitors(0, &monitor_rect, monitor_callback, 1) && monitor_calls == 3);
  RECT outside = {900, 0, 950, 40};
  CHECK(EnumDisplayMonitors(0, &outside, monitor_callback, 1) && monitor_calls == 3);
  CHECK(!EnumDisplayMonitors(0, 0, 0, 1) && GetLastError() == 87);
  {
    extern BOOL W32API EnumDisplayDevicesW(const WCHAR *, DWORD, void *, DWORD);
    extern BOOL W32API EnumDisplaySettingsExW(const WCHAR *, DWORD, void *, DWORD);
    extern LONG W32API ChangeDisplaySettingsExW(const WCHAR *, void *, HWND, DWORD, void *);
    WCHAR name[32] = {'\\','\\','.','\\','D','I','S','P','L','A','Y','1',0};
    uint8_t dd[844], wide[224];
    memset(dd, 0x55, sizeof(dd)); w32_put32(dd, 840);
    CHECK(EnumDisplayDevicesW(0, 0, dd, 0) && w32_u32(dd + 324) == 5 && dd[840] == 0x55);
    CHECK(w32_u16(dd + 4) == '\\' && !w32_u16(dd + 28));
    CHECK(!EnumDisplayDevicesW(0, 1, dd, 0));
    CHECK(EnumDisplayDevicesW(name, 0, dd, 0) && w32_u32(dd + 324) == 3);
    w32_put32(dd, 839); CHECK(!EnumDisplayDevicesW(0, 0, dd, 0) && GetLastError() == 87);
    w32_put32(dd, 840); CHECK(!EnumDisplayDevicesW(0, 0, dd, 2) && GetLastError() == 87);
    CHECK(!EnumDisplayDevicesW(0, 0, dd, 1) && GetLastError() == 50);
    test_display_device_string(dd, name);
    memset(wide, 0x55, sizeof(wide)); w32_put16(wide + 68, 220);
    CHECK(EnumDisplaySettingsExW(name, 0xffffffffu, wide, 0));
    CHECK(w32_u32(wide + 168) == 32 && w32_u32(wide + 172) == 800 &&
          w32_u32(wide + 176) == 600 && w32_u32(wide + 184) == 60 && wide[188] == 0x55);
    CHECK(w32_u16(wide) == 'D' && !w32_u32(wide + 76) && !w32_u32(wide + 80) &&
          !w32_u32(wide + 84) && (w32_u32(wide + 72) & 0x20));
    for (DWORD i = 0; i < 21; i++) {
      CHECK(EnumDisplaySettingsExW(name, i, wide, 0));
      CHECK(ChangeDisplaySettingsExW(name, wide, 0, 2, 0) == 0);
    }
    CHECK(!EnumDisplaySettingsExW(name, 21, wide, 0));
    w32_put32(wide + 172, 640); w32_put32(wide + 176, 480);
    CHECK(ChangeDisplaySettingsExW(name, wide, 0, 4, 0) == 0);
    CHECK(w32_user_display_mode(mode) && mode[0] == 640 && mode[1] == 480);
    CHECK(EnumDisplaySettingsExW(name, 0xffffffffu, wide, 0) && w32_u32(wide + 172) == 640);
    CHECK(EnumDisplaySettingsExW(name, 0xfffffffeu, wide, 0) && w32_u32(wide + 172) == 800);
    CHECK(ChangeDisplaySettingsExW(name, 0, 0, 0, 0) == 0 && !w32_user_display_mode(mode));
    name[11] = '2';
    CHECK(!EnumDisplaySettingsExW(name, 0, wide, 0) && GetLastError() == 87);
    CHECK(ChangeDisplaySettingsExW(name, 0, 0, 0, 0) == -5);
    CHECK(ChangeDisplaySettingsExW(0, wide, (HWND)1, 0, 0) == -5);
    CHECK(ChangeDisplaySettingsExW(0, wide, 0, 0, wide) == -5);
    w32_put32(wide + 76, 1);
    CHECK(ChangeDisplaySettingsExW(0, wide, 0, 2, 0) == -2);
    w32_put32(wide + 76, 0); w32_put32(wide + 72, w32_u32(wide + 72) | 0x80u);
    w32_put32(wide + 84, 1);
    CHECK(ChangeDisplaySettingsExW(0, wide, 0, 2, 0) == -2);
    w32_put16(wide + 68, 72);
    CHECK(ChangeDisplaySettingsExW(0, wide, 0, 4, 0) == -5);
    puts("TRACE D3D Unicode display enumeration and mode leases");
  }
  /* Quake III GLW_SetMode: dmSize = sizeof(DEVMODE) (148), width and height. */
  q3_devmode(dm, 148, 0x80000 | 0x100000, 640, 480, 0);
  CHECK(ChangeDisplaySettingsA(dm, 2 /* CDS_TEST */) == 0 && !w32_user_display_mode(mode));
  CHECK(ChangeDisplaySettingsA(dm, 4 /* CDS_FULLSCREEN */) == 0);
  CHECK(w32_user_display_mode(mode) && mode[0] == 640 && mode[1] == 480 && mode[2] == 32);
  DWORD unpainted_frames=frames_seen;
  u32_flush_now(); ui_kernel_pause(400); u32_flush_now();
  CHECK(frames_seen==unpainted_frames && u32_display_gdi_due()==UINT32_MAX);
  puts("PASS fx-fslife CDS preflight: an offscreen carrier and expired grace timer are not a rendered frame");
  UINT leases = sent_count(DESK_V3_LEASE);
  CHECK(ChangeDisplaySettingsA(dm, 4) == 0 && sent_count(DESK_V3_LEASE) == leases);
  /* A mode RPC remains in flight past both the ordinary 2 s UI timeout and
   * the kernel's 5 s prepare bound. Consume one answer, never duplicate it. */
  DWORD wait_start=GetTickCount();lease_hold_ms=6200;
  DWORD pending_refused=frames_refused;
  CHECK(ChangeDisplaySettingsA(dm,4|0x40000000u)==0);
  CHECK(GetTickCount()-wait_start>=6200 && sent_count(DESK_V3_LEASE)==leases+1);
  CHECK(frames_refused==pending_refused); /* no old-token GDI frames during the unlocked mode wait */
  /* Definitive prepare/busy/interrupted replies are safe to retry; waits
   * release USER. Permanent I/O failures below retain their typed failure. */
  const int transient_errors[]={-110,-11,-4,-16};
  for(UINT i=0;i<4;i++) {
    leases=sent_count(DESK_V3_LEASE);lease_retry_count=2;lease_retry_error=transient_errors[i];
    CHECK(ChangeDisplaySettingsA(dm,4|0x40000000u)==0 && !lease_retry_count);
    CHECK(sent_count(DESK_V3_LEASE)==leases+3);
  }
  lease_release_retries=2;leases=sent_count(DESK_V3_LEASE);
  CHECK(ChangeDisplaySettingsA(0,0)==0 && !lease_release_retries);
  CHECK(sent_count(DESK_V3_LEASE)==leases+3);
  CHECK(ChangeDisplaySettingsA(dm,4)==0);
  puts("PASS fx-hlmode CDS: 6200 ms pending grant, no replay, answered transient retries and restore retries");
  /* An explicit reset must consult the driver even for the current mode. */
  lease_eio = 1;
  CHECK(ChangeDisplaySettingsA(dm, 4 | 0x40000000u /* CDS_RESET */) == -1);
  CHECK(w32_user_display_mode(mode) && mode[0]==640 && mode[1]==480 && mode[2]==32);
  lease_eio = 0;
  CHECK(ChangeDisplaySettingsA(dm, 4) == 0);
  HWND borrower=CreateWindowExA(0,"USER fixture","borrower",WS_POPUP|WS_VISIBLE,
                                  0,0,640,480,0,0,0,0);
  HWND alias=CreateWindowExA(0,"USER fixture","alias",WS_POPUP|WS_VISIBLE,
                               0,0,640,480,0,0,0,0);
  struct dd_lease borrowed, shared;
  CHECK(borrower && alias && !w32_user_display_lease((uintptr_t)borrower,640,480,32,&borrowed));
  CHECK(!w32_user_display_lease((uintptr_t)alias,640,480,32,&shared));
  HWND carrier=u32_window(borrower)->lease_carrier;
  CHECK(carrier && borrowed.active && shared.token==borrowed.token);
  leases=sent_count(DESK_V3_LEASE);
  w32_user_display_release((uintptr_t)borrower);
  CHECK(sent_count(DESK_V3_LEASE)==leases+1 && IsWindow(carrier));
  CHECK(!u32_window(carrier)->lease.active && !u32_window(carrier)->lease_wanted);
  w32_user_display_poll((uintptr_t)alias,&shared);
  CHECK(!shared.active && !u32_window(alias)->lease_carrier);
  w32_user_display_release((uintptr_t)borrower);
  w32_user_display_release((uintptr_t)alias);
  CHECK(sent_count(DESK_V3_LEASE)==leases+1);
  CHECK(DestroyWindow(borrower) && DestroyWindow(alias));
  CHECK(ChangeDisplaySettingsA(dm,4)==0);
  /* Keep the original active-carrier destruction regression as well. */
  borrower=CreateWindowExA(0,"USER fixture","carrier lifetime",WS_POPUP|WS_VISIBLE,
                            0,0,640,480,0,0,0,0);
  CHECK(borrower && !w32_user_display_lease((uintptr_t)borrower,640,480,32,&borrowed));
  carrier=u32_window(borrower)->lease_carrier;
  CHECK(borrowed.active && carrier && DestroyWindow(carrier) && !w32_user_display_mode(mode));
  w32_user_display_poll((uintptr_t)borrower,&shared);
  CHECK(!shared.active && !u32_window(borrower)->lease_carrier);
  CHECK(DestroyWindow(borrower) && ChangeDisplaySettingsA(dm,4)==0);
  HWND scaled=CreateWindowExA(0,"USER fixture","scaled drawable",WS_POPUP|WS_VISIBLE,
                               0,0,640,480,0,0,0,0);
  struct dd_lease scaled_lease;
  CHECK(scaled && !w32_user_display_lease((uintptr_t)scaled,320,240,16,&scaled_lease));
  CHECK(scaled_lease.active && scaled_lease.width==320 && scaled_lease.height==240 && scaled_lease.bpp==16);
  memset(dm, 0x55, sizeof(dm));
  w32_put16(dm + 36, 148);
  CHECK(EnumDisplaySettingsA(0, 0xffffffffu, dm));
  CHECK(w32_u32(dm + 40) == 0x7c0000u && w32_u32(dm + 104) == 32 && w32_u32(dm + 108) == 640 &&
        w32_u32(dm + 112) == 480 && w32_u32(dm + 116) == 0 && w32_u32(dm + 120) == 60);
  CHECK(w32_u16(dm + 36) == 148 && dm[0] == 0x55 && dm[124] == 0x55);
  CHECK(EnumDisplaySettingsA("DISPLAY", 0xfffffffeu, dm) && w32_u32(dm + 108) == 800 &&
        w32_u32(dm + 112) == 600);
  CHECK(ChangeDisplaySettingsA(0, 0) == 0 && !w32_user_display_mode(mode));
  CHECK(EnumDisplaySettingsA(0, 0xffffffffu, dm) && w32_u32(dm + 108) == 800);
  CHECK(DestroyWindow(scaled));
  /* Refusals: unknown size, 24 bpp, persistence, bad flags, short DEVMODE. */
  q3_devmode(dm, 148, 0x80000 | 0x100000, 641, 480, 0);
  CHECK(ChangeDisplaySettingsA(dm, 4) == -2);
  q3_devmode(dm, 148, 0x40000 | 0x80000 | 0x100000, 640, 480, 24);
  CHECK(ChangeDisplaySettingsA(dm, 4) == -2);
  q3_devmode(dm, 148, 0x80000 | 0x100000, 1024, 768, 0);
  CHECK(ChangeDisplaySettingsA(dm, 4) == -2); /* larger than every hardware mode */
  q3_devmode(dm, 148, 0x40000 | 0x80000 | 0x100000, 640, 480, 16);
  CHECK(ChangeDisplaySettingsA(dm, 1 /* CDS_UPDATEREGISTRY */) == -3);
  CHECK(ChangeDisplaySettingsA(dm, 4 | 1) == -4 && ChangeDisplaySettingsA(dm, 0x80) == -4);
  q3_devmode(dm, 68, 0x80000 | 0x100000, 640, 480, 0);
  CHECK(ChangeDisplaySettingsA(dm, 4) == -5);
  CHECK(!w32_user_display_mode(mode));
  q3_devmode(dm, 156, 0x40000 | 0x80000 | 0x100000 | 0x400000, 320, 200, 15);
  w32_put32(dm + 120, 75); /* a refresh rate is accepted and ignored */
  CHECK(ChangeDisplaySettingsA(dm, 0) == 0 && w32_user_display_mode(mode) && mode[2] == 16);
  CHECK(ChangeDisplaySettingsA(0, 0) == 0);
  /* The T23's quarantined BIOS returns EIO on every grant. CDS must report
   * the driver failure now, before GLW_SetMode commits to a popup drawable. */
  lease_eio = 1;
  q3_devmode(dm, 148, 0x80000 | 0x100000, 640, 480, 0);
  for (UINT attempt = 0; attempt < 3; attempt++) {
    CHECK(ChangeDisplaySettingsA(dm, 4) == -1);
    CHECK(!w32_user_display_mode(mode));
    CHECK(ChangeDisplaySettingsA(0, 0) == 0);
  }
  lease_eio = 0;
  /* Enumeration: 7 sizes up to 800x600 at 8, 16 and 32 bits, each accepted. */
  UINT n = 0, last_bpp = 0;
  BOOL saw = 0;
  for (; n < 64; n++) {
    q3_devmode(dm, 148, 0, 0, 0, 0);
    if (!EnumDisplaySettingsA(0, n, dm))
      break;
    DWORD bpp = w32_u32(dm + 104), w = w32_u32(dm + 108), h = w32_u32(dm + 112);
    CHECK(bpp >= last_bpp && w <= 800 && h <= 600 && w32_u32(dm + 120) == 60);
    last_bpp = bpp;
    saw |= w == 640 && h == 480 && bpp == 32;
    w32_put32(dm + 40, 0x40000 | 0x80000 | 0x100000);
    CHECK(ChangeDisplaySettingsA(dm, 2) == 0);
    CHECK(ChangeDisplaySettingsA(dm, 4) == 0);
    CHECK(ChangeDisplaySettingsA(0, 0) == 0);
  }
  CHECK(n == 21 && saw);
  edid_display_inventory=1;
  unsigned current_seen=0;
  for (unsigned i=0;i<128;i++) {
    q3_devmode(dm,148,0,0,0,0);
    if (!EnumDisplaySettingsA(0,i,dm)) break;
    w32_put32(dm+40,0x40000|0x80000|0x100000);
    CHECK(ChangeDisplaySettingsA(dm,2)==0);
    current_seen+=w32_u32(dm+108)==1366 && w32_u32(dm+112)==768 && w32_u32(dm+104)==32;
  }
  CHECK(current_seen==1);
  edid_display_inventory=2;current_seen=0;
  for (unsigned i=0;i<128;i++) {
    q3_devmode(dm,148,0,0,0,0);
    if (!EnumDisplaySettingsA(0,i,dm)) break;
    w32_put32(dm+40,0x40000|0x80000|0x100000);
    CHECK(ChangeDisplaySettingsA(dm,2)==0);
    if (w32_u32(dm+108)==1366 && w32_u32(dm+112)==768)
      current_seen|=w32_u32(dm+104)==8 ? 1u : w32_u32(dm+104)==16 ? 2u : 4u;
  }
  CHECK(current_seen==7);
  edid_display_inventory=0;
  puts("TRACE fx-edid Win32: >32 physical records, arbitrary native/current size enumerated once and accepted by CDS_TEST");
  q3_devmode(dm, 120, 0, 0, 0, 0);
  CHECK(!EnumDisplaySettingsA(0, 0, dm) && GetLastError() == 87);
  q3_devmode(dm, 148, 0, 0, 0, 0);
  CHECK(!EnumDisplaySettingsA("\\\\.\\DISPLAY2", 0, dm) && GetLastError() == 87);
  /* CloseWindow minimizes a top-level window; a child is refused. */
  HWND top = CreateWindowExA(0, "USER fixture", "close", WS_VISIBLE | WS_CAPTION, 0, 0, 60, 40, 0, 0, 0, 0);
  CHECK(top && !IsIconic(top));
  CHECK(CloseWindow(top) && IsIconic(top) && IsWindow(top));
  HWND inner = CreateWindowExA(0, "USER fixture", "inner", WS_CHILD | WS_VISIBLE, 0, 0, 10, 10, top, 0, 0, 0);
  CHECK(inner && !CloseWindow(inner) && !IsIconic(inner));
  CHECK(DestroyWindow(top) && !IsWindow(inner));
  SetLastError(0);
  CHECK(!CloseWindow(top) && GetLastError() == 1400);
  /* fx-q3lease: Q3 already has windows when CDS creates its STATIC carrier.
   * Retry after restoring, then let the main RGB565 drawable borrow it. */
  HWND game=CreateWindowExA(0,"USER fixture","Q3 main",WS_POPUP|WS_VISIBLE,
                           0,0,640,480,0,0,0,0);
  CHECK(game);
  for (UINT attempt=0;attempt<2;attempt++) {
    CHECK(SetForegroundWindow(game));
    q3_devmode(dm,148,0x1c0000,640,480,16);
    UINT requests=sent_count(DESK_V3_LEASE);
    CHECK(ChangeDisplaySettingsA(dm,2)==0 && sent_count(DESK_V3_LEASE)==requests);
    CHECK(ChangeDisplaySettingsA(dm,4)==0 && sent_count(DESK_V3_LEASE)==requests+1);
    HWND carrier=0;
    for (UINT i=0;i<U32_WINDOWS;i++)
      if (u32_windows[i].handle && u32_windows[i].lease_wanted && u32_windows[i].lease.active)
        carrier=u32_windows[i].handle;
    struct u32_window *cw=u32_window(carrier);
    CHECK(cw && carrier!=game && !u32_wire_owner(cw));
    CHECK((u32_style(cw)&(3u|DESK_V3_NOTASK))==(DESK_V3_POPUP|DESK_V3_NOTASK));
    struct dd_lease granted=cw->lease,drawn={0};
    CHECK(granted.active && granted.width==640 && granted.height==480 && granted.bpp==16 && granted.pitch==1280);
    CHECK(SetForegroundWindow(game));
    CHECK(!w32_user_display_lease((uintptr_t)game,640,480,16,&drawn));
    CHECK(drawn.active && drawn.token==granted.token && drawn.generation==granted.generation &&
        sent_count(DESK_V3_LEASE)==requests+2); /* carrier grant plus borrower association */
    CHECK(ChangeDisplaySettingsA(0,0)==0 && !IsWindow(carrier));
    w32_user_display_poll((uintptr_t)game,&drawn);
    CHECK(!drawn.active && !w32_user_display_mode(0));
  }
  CHECK(DestroyWindow(game));
  mode_retiring=CreateWindowExA(0,"USER fixture","retired during mode wait",WS_POPUP|WS_VISIBLE,
      0,0,32,32,0,0,0,0);
  CHECK(mode_retiring);
  struct u32_window *retired_slot=u32_window(mode_retiring);
  lease_hold_ms=20;ui_kernel_schedule(mode_destroy_during_wait);
  struct dd_lease retired_lease={0};
  CHECK(w32_user_display_lease((uintptr_t)mode_retiring,640,480,16,&retired_lease)!=0);
  CHECK(!IsWindow(mode_retiring) && !retired_lease.active && u32_window(mode_replacement)==retired_slot);
  CHECK(!retired_slot->lease_wanted && !retired_slot->lease.active && !retired_slot->lease_failed);
  CHECK(DestroyWindow(mode_replacement));
  puts("PASS fx-hlmode mode teardown: answer pumped during destruction, reused window slot untouched, no stale tuple");
  puts("TRACE fx-q3lease USER: existing Q3 window, STATIC popup tool carrier, 640x480x16 CDS test/retry, shared drawable token, restore");
  host_modules = saved;
  puts("TRACE quake3: ChangeDisplaySettingsA full-screen record, EnumDisplaySettingsA, CloseWindow");
}
#ifdef U32_TEST_GL
extern BOOL ui_gl_frame(DWORD);
extern void ui_gl_open_565_d24(DWORD);
extern void ui_gl_close(void);
static void test_gl_failure(void) {
  host_modules=real_gdi=1;
  u32_gdi=0;
  u32_gdi_ensure();
  uint8_t dm[156];
  HWND q3=CreateWindowExA(0,"USER fixture","Q3 RGB565 D24S8",WS_POPUP|WS_VISIBLE,
                          0,0,640,480,0,0,0,0);
  CHECK(q3);
  HDC q3dc=GetDC(q3);CHECK(q3dc);
  ui_gl_open_565_d24(U32_PTR(q3dc)); /* WGL current before the observed CDS */
  q3_devmode(dm,148,0x1c0000,640,480,16);
  UINT q3requests=sent_count(DESK_V3_LEASE);
  CHECK(ChangeDisplaySettingsA(dm,4)==0);
  CHECK(SetForegroundWindow(q3) && ui_gl_frame(U32_PTR(q3dc)));
  CHECK(sent_count(DESK_V3_LEASE)==q3requests+2); /* one grant, one association */
  struct dd_lease q3lease={0};w32_user_display_poll((uintptr_t)q3,&q3lease);
  CHECK(q3lease.active && q3lease.bpp==16 && q3lease.pitch==1280);
  ui_gl_close();
  CHECK(ChangeDisplaySettingsA(0,0)==0 && ReleaseDC(q3,q3dc) && DestroyWindow(q3));
  puts("TRACE fx-q3lease GL: current RGB565/D24S8 context, 640x480x16 CDS, borrowed lease and first swap, restore");
  /* fx-hlfix: Half-Life's OpenGL renderer: CDS_FULLSCREEN to the chosen
   * mode, its window, a context of the mode's depth, then SwapBuffers per
   * frame. Every frame is a whole FRAME the kernel's validator admits. */
  {
    extern void ui_gl_open_hl(DWORD, DWORD);
    static const DWORD hl_modes[3][3] = {{640, 480, 16}, {800, 600, 16}, {800, 600, 32}};
    for (UINT i = 0; i < 3; i++) {
      q3_devmode(dm, 148, 0x1c0000, hl_modes[i][0], hl_modes[i][1], hl_modes[i][2]);
      CHECK(ChangeDisplaySettingsA(dm, 4) == 0);
      HWND hl = CreateWindowExA(0, "USER fixture", "Half-Life", WS_POPUP | WS_VISIBLE, 0, 0,
                                hl_modes[i][0], hl_modes[i][1], 0, 0, 0, 0);
      CHECK(hl);
      HDC hldc = GetDC(hl);
      CHECK(hldc);
      ui_gl_open_hl(U32_PTR(hldc), hl_modes[i][2]);
      DWORD seen = frames_seen, invalid = frames_invalid, refused = frames_refused;
      for (UINT f = 0; f < 5; f++)
        CHECK(SetForegroundWindow(hl) && ui_gl_frame(U32_PTR(hldc)));
      CHECK(frames_seen == seen + 5 && !frame_count && frames_invalid == invalid &&
            frames_refused == refused);
      struct dd_lease hlease = {0};
      w32_user_display_poll((uintptr_t)hl, &hlease);
      CHECK(hlease.active && hlease.width == hl_modes[i][0] && hlease.bpp == hl_modes[i][2] &&
            frame_token == hlease.token);
      ui_gl_close();
      CHECK(ChangeDisplaySettingsA(0, 0) == 0 && ReleaseDC(hl, hldc) && DestroyWindow(hl));
      printf("TRACE fx-hlfix OpenGL renderer %ux%ux%u: CDS, context, 5 whole frames with the lease token\n",
             (unsigned)hl_modes[i][0], (unsigned)hl_modes[i][1], (unsigned)hl_modes[i][2]);
    }
  }
  q3_devmode(dm,148,0x80000|0x100000,640,480,0);
  UINT before=sent_count(DESK_V3_LEASE);
  CHECK(ChangeDisplaySettingsA(dm,4)==0);
  CHECK(sent_count(DESK_V3_LEASE)==before+1);
  HWND good=CreateWindowExA(0,"USER fixture","GL lease",WS_POPUP|WS_VISIBLE,
                              0,0,640,480,0,0,0,0);
  CHECK(good);
  HDC good_dc=GetDC(good);
  CHECK(good_dc && ui_gl_frame(U32_PTR(good_dc)) && ui_gl_frame(U32_PTR(good_dc)));
  CHECK(sent_count(DESK_V3_LEASE)==before+2); /* repeated swaps do not repeat association */
  HWND carrier=0;
  for (UINT i=0;i<U32_WINDOWS;i++)
    if (u32_windows[i].handle && u32_windows[i].lease_wanted && u32_windows[i].lease.active)
      carrier=u32_windows[i].handle;
  CHECK(carrier && carrier!=good);
  CHECK(u32_window(good)->lease_carrier==carrier);
  /* GL teardown must revoke the real grant without destroying its carrier. */
  before=sent_count(DESK_V3_LEASE);
  ui_gl_close();
  CHECK(sent_count(DESK_V3_LEASE)==before+1 && IsWindow(carrier));
  CHECK(!u32_window(carrier)->lease.active && !u32_window(carrier)->lease_wanted);
  struct dd_lease expired;
  w32_user_display_poll((uintptr_t)good,&expired);
  CHECK(!expired.active && !u32_window(good)->lease_carrier);
  /* Borrow again, then switch a live GL context to composed presentation. */
  CHECK(ChangeDisplaySettingsA(dm,4)==0);
  CHECK(ui_gl_frame(U32_PTR(good_dc)));
  carrier=u32_window(good)->lease_carrier;
  CHECK(carrier && IsWindow(carrier));
  before=sent_count(DESK_V3_LEASE);
  CHECK(SetWindowLongA(good,GWL_STYLE,WS_CAPTION|WS_VISIBLE));
  CHECK(ui_gl_frame(U32_PTR(good_dc)));
  CHECK(sent_count(DESK_V3_LEASE)==before+1 && IsWindow(carrier));
  CHECK(!u32_window(carrier)->lease.active && !u32_window(carrier)->lease_wanted);
  w32_user_display_poll((uintptr_t)good,&expired);
  CHECK(!expired.active && !u32_window(good)->lease_carrier);
  ui_gl_close();
  CHECK(DestroyWindow(carrier) && !w32_user_display_mode(0));
  CHECK(ChangeDisplaySettingsA(0,0)==0);
  CHECK(ReleaseDC(good,good_dc) && DestroyWindow(good));
  for (UINT painted=0;painted<2;painted++) {
  HWND w = CreateWindowExA(0,"USER fixture","GL failure",WS_POPUP|WS_VISIBLE,
                           0,0,640,480,0,0,0,0);
  CHECK(w);
  HDC dc=GetDC(w);
  CHECK(dc);
  /* Keep the original unpainted startup, then a completed GDI snapshot. */
  if(painted) {
  DWORD(W32API *gl_brush)(DWORD)=host_gdi_proc("CreateSolidBrush");
  BOOL(W32API *gl_delete)(DWORD)=host_gdi_proc("DeleteObject");
  DWORD background=gl_brush(0x00ff00);RECT full={0,0,640,480};
  CHECK(background && FillRect(dc,&full,(HBRUSH)(uintptr_t)background) && gl_delete(background));
  CHECK(ValidateRect(w,0));u32_flush_now();
  CHECK((w32_u32(u32_window(w)->surface.pixels)&0xffffff)==0x00ff00);
  }
  before=sent_count(DESK_V3_LEASE);
  lease_eio=1;
  CHECK(!ui_gl_frame(U32_PTR(dc)));
  CHECK(sent_count(DESK_V3_LEASE)==before+1);
  if(painted) {
    CHECK((w32_u32(u32_window(w)->surface.pixels)&0xffffff)==0x00ff00);
    /* A completed GL client does not complete an open GDI paint. */
    CHECK(InvalidateRect(w,0,0));PAINTSTRUCT pending={0};
    CHECK(BeginPaint(w,&pending) && ui_gl_frame(U32_PTR(dc)));
    CHECK((w32_u32(u32_window(w)->surface.pixels)&0xffffff)==0x00ff00);
    CHECK(EndPaint(w,&pending));u32_flush_now();
    CHECK((w32_u32(u32_window(w)->surface.pixels)&0xffffff)==0xff0000);
  }
  for (UINT i=0;i<3;i++) {
    CHECK(ui_gl_frame(U32_PTR(dc)));
    CHECK((w32_u32(u32_window(w)->surface.pixels)&0xffffff)==0xff0000);
  }
  CHECK(sent_count(DESK_V3_LEASE)==before+1);
  struct u32_window *window=u32_window(w);
  CHECK(window->lease_failed && !window->lease.active);
  CHECK((w32_u32(window->surface.pixels)&0xffffff)==0xff0000);
  if(!painted)CHECK(GetUpdateRect(w,0,0)); /* SwapBuffers did not validate WM_PAINT. */
  /* A sibling program still receives input while this drawable composes. */
  CHECK(PostMessageA(windows[0],WM_USER+83,42,0));
  MSG m;
  CHECK(PeekMessageA(&m,windows[0],WM_USER+83,WM_USER+83,PM_REMOVE) && m.wParam==42);
  ui_gl_close();
  lease_eio=0;
  CHECK(ReleaseDC(w,dc) && DestroyWindow(w));
  }
  host_modules=real_gdi=0;
  u32_set_gdi(&test_gdi);
  puts("TRACE fx-q3hang production GL: EIO once, three composed red frames, sibling queue responsive");
}
/* fx-alttab (owner, T23 upd12q): Quake III Arena's shape through the
 * production USER, opengl32 and its lease seam: ChangeDisplaySettings
 * (CDS_FULLSCREEN, 640x480), the WS_POPUP|WS_SYSMENU WS_EX_TOPMOST window
 * (id Software, code/win32/win_glimp.c GLW_CreateWindow), a GL context and
 * frames with the carrier's lease token. Alt+Tab as the desktop sends it:
 * the window sees its deactivation and then SIZE_MINIMIZED, is iconic and
 * its drawable's lease is gone; the taskbar button restores and activates it
 * and the next SwapBuffers presents with the token regranted to the carrier
 * (trial upd12q: Quake III made no lease request while it was away). */
static void alttab_q3(void) {
  uint8_t dm[156];
  q3_devmode(dm, 148, 0x80000 | 0x100000, 640, 480, 0);
  CHECK(ChangeDisplaySettingsA(dm, 4) == 0);
  const struct ciuki_message *request = last_sent(DESK_V3_LEASE);
  CHECK(request && desk_get32(request->data + 16) == DESK_V3_LEASE_CARRIER); /* never KEEP_WINDOW */
  HWND q3 = CreateWindowExA(WS_EX_TOPMOST, "USER fixture", "Quake 3: Arena", WS_POPUP | WS_VISIBLE | WS_SYSMENU,
                            0, 0, 640, 480, 0, 0, 0, 0);
  CHECK(q3 && SetForegroundWindow(q3));
  HDC dc = GetDC(q3);
  CHECK(dc && ui_gl_frame(U32_PTR(dc)) && ui_gl_frame(U32_PTR(dc)));
  HWND carrier = u32_window(q3)->lease_carrier;
  struct dd_lease l = {0};
  w32_user_display_poll((uintptr_t)q3, &l);
  CHECK(carrier && l.active && frame_token == l.token);
  DWORD first = l.token, bpp = l.bpp;
  RECT client = {0, 0, 640, 480};
  alttab_active(q3);
  traces = 0;
  alttab_leave(q3, carrier, client, 640, 480, bpp, 0);
  alttab_check_leave(q3, 0);
  w32_user_display_poll((uintptr_t)q3, &l);
  CHECK(!l.active);
  traces = 0;
  alttab_back(q3, carrier, client, 640, 480, bpp, 0);
  alttab_check_back(q3, 0);
  CHECK(ui_gl_frame(U32_PTR(dc)));
  w32_user_display_poll((uintptr_t)q3, &l);
  CHECK(l.active && l.token == lease_token && l.token != first && frame_token == l.token);
  ui_gl_close();
  CHECK(ChangeDisplaySettingsA(0, 0) == 0 && ReleaseDC(q3, dc) && DestroyWindow(q3));
}
static void test_alttab_gl(void) {
  host_modules = real_gdi = 1;
  u32_gdi = 0;
  u32_gdi_ensure();
  alttab_q3();
  host_modules = real_gdi = 0;
  u32_set_gdi(&test_gdi);
  puts("PASS fx-alttab GL (Quake III): CDS carrier request without KEEP_WINDOW; Alt+Tab gives WM_ACTIVATE(WA_INACTIVE), WM_ACTIVATEAPP(FALSE), then SIZE_MINIMIZED; the taskbar button restores, activates and the next SwapBuffers presents with the regranted token");
}
#endif
/* fx-hlaccel: a public empty poll does not yield or advance the clock.
 * PM_NOYIELD still controls input-idle publication (test_input_idle). */
static unsigned peek_yields, peek_sessions;
static int32_t (*peek_forward)(void *, DWORD);
static void peek_yield(void) { peek_yields++; }
static unsigned peek_calls, peek_launch_idle;
static int32_t peek_call(void *record, DWORD bytes) {
  const struct ciuki_w32_header *h = record;
  peek_calls++;
  if (h->operation == W32_SYSTEM && ((const struct ciuki_w32_system_args *)record)->action == W32_S_LAUNCH_IDLE)
    peek_launch_idle++;
  if (h->operation == W32_SERVICE &&
      ((const struct ciuki_w32_service_args *)record)->action == W32_SVC_SESSION)
    peek_sessions++;
  return peek_forward(record, bytes);
}
static void test_peek_yield(void) {
  discard();
  MSG m;
  while (PeekMessageA(&m, 0, 0, 0, PM_REMOVE)) {
  }
  peek_forward = u32_backend.call;
  u32_backend.call = peek_call;
  u32_backend.yield = peek_yield;
  peek_yields = peek_sessions = 0;
  /* fx-q3msg: with the queue status page showing no session latch the
   * empty peek makes no session call at all; without the page, one. */
  CHECK(!PeekMessageA(&m, 0, 0, 0, PM_NOREMOVE));
  CHECK(peek_yields == 0 && peek_sessions == 0);
  CHECK(!PeekMessageA(&m, 0, 0, 0, PM_REMOVE | 2 /* PM_NOYIELD */));
  CHECK(peek_yields == 0 && peek_sessions == 0);
  const volatile struct ciuki_w32_queue_status *(*page)(void) = u32_backend.queue_status;
  u32_backend.queue_status = 0;
  CHECK(!PeekMessageA(&m, 0, 0, 0, PM_NOREMOVE));
  CHECK(peek_yields == 0 && peek_sessions == 1);
  CHECK(!PeekMessageA(&m, 0, 0, 0, PM_REMOVE | 2 /* PM_NOYIELD */));
  CHECK(peek_yields == 0 && peek_sessions == 2);
  u32_backend.queue_status = page;
  peek_yields = 0;
  extern BOOL W32API PeekMessageW(MSG *, HWND, UINT, UINT, UINT);
  CHECK(!PeekMessageW(&m, 0, 0, 0, PM_REMOVE));
  CHECK(peek_yields == 0);
  /* A message is found: no yield. */
  CHECK(PostMessageA(windows[0], WM_USER + 77, 0, 0));
  CHECK(PeekMessageA(&m, 0, 0, 0, PM_REMOVE) && m.message == WM_USER + 77);
  CHECK(peek_yields == 0);
  /* GetMessage's own peek does not yield before it blocks. */
  CHECK(PostMessageA(windows[0], WM_USER + 78, 0, 0));
  CHECK(GetMessageA(&m, 0, 0, 0) && m.message == WM_USER + 78 && peek_yields == 0);
  /* Launch feedback is process-wide and ends once. Repeated retrievals
   * must not issue another W32_S_LAUNCH_IDLE call. */
  unsigned launch_idle_before = peek_launch_idle;
  CHECK(PostMessageA(windows[0], WM_USER + 79, 0, 0));
  CHECK(GetMessageA(&m, 0, 0, 0) && m.message == WM_USER + 79);
  CHECK(peek_launch_idle == launch_idle_before);
  puts("PASS fx-hlaccel GetMessage: launch feedback published once; queued retrieval never yields");
  {
    struct timespec begin, end;
    DWORD ticks = GetTickCount(), tid = GetCurrentThreadId();
    timespec_get(&begin, TIME_UTC);
    for (unsigned i = 0; i < 2000; i++) {
      CHECK(PostThreadMessageA(tid, WM_USER + 80, i, 0));
      CHECK(GetMessageA(&m, 0, 0, 0) && m.message == WM_USER + 80 && m.wParam == i);
    }
    timespec_get(&end, TIME_UTC);
    double ns = ((end.tv_sec - begin.tv_sec) * 1e9 + end.tv_nsec - begin.tv_nsec) / 2000;
    CHECK(peek_launch_idle == launch_idle_before && !peek_yields && GetTickCount() == ticks);
    printf("COST fx-hlaccel PostThreadMessage/GetMessage round trip: host_ns=%.0f yields=0 sleeps=0\n", ns);
  }
  /* fx-gamesquit round 2 item 4: Half-Life's launcher menu is an MFC idle
   * loop (CWinThread::Run: PeekMessage(PM_NOREMOVE) and OnIdle), about 2,400
   * empty peeks a second on the trial machine (W32_S_YIELD, upd12n boot 57).
   * The kernel calls and host time of one empty peek with this fixture's
   * windows (the launcher has 27). */
  {
    HWND launcher = CreateWindowExA(0, "Button", "Half-Life", WS_POPUP | WS_VISIBLE, 0, 0, 640, 480, 0, 0, 0, 0);
    CHECK(launcher);
    for (unsigned i = 0; i < 26; i++)
      CHECK(CreateWindowExA(0, i < 13 ? "Button" : "Static", "x", WS_CHILD | WS_VISIBLE, 50, (int)(20 * i), 196, 20,
                            launcher, (HMENU)(uintptr_t)(1000 + i), 0, 0));
    for (unsigned i = 0; i < 1000 && PeekMessageA(&m, 0, 0, 0, PM_REMOVE); i++)
      DispatchMessageA(&m);
    unsigned mine = 0;
    for (UINT i = 0; i < U32_WINDOWS; i++)
      mine += u32_windows[i].handle && u32_windows[i].tid == GetCurrentThreadId();
    unsigned calls = peek_calls, yields = peek_yields, n = 2000;
    DWORD poll_start = GetTickCount();
    struct timespec t0, t1;
    timespec_get(&t0, TIME_UTC);
    for (unsigned i = 0; i < n; i++)
      CHECK(!PeekMessageA(&m, 0, 0, 0, PM_NOREMOVE));
    timespec_get(&t1, TIME_UTC);
    CHECK(GetTickCount() == poll_start); /* neither a sleep nor a timed wait */
    double ns = ((t1.tv_sec - t0.tv_sec) * 1e9 + (t1.tv_nsec - t0.tv_nsec)) / n;
    printf("COST fx-gamesquit empty PeekMessage: windows=%u kernel_calls_per_peek=%.2f yields_per_peek=%.2f host_ns=%.0f\n",
           mine, (double)(peek_calls - calls) / n, (double)(peek_yields - yields) / n, ns);
    /* fx-scperf round 2: the empty peek's window loops stop at the highest
     * slot ever used, not at U32_WINDOWS (512 records of 4.4 KB). */
    unsigned used = 0;
    for (UINT i = 0; i < U32_WINDOWS; i++)
      if (u32_windows[i].handle) used = i + 1;
    CHECK(u32_window_end >= used && u32_window_end < U32_WINDOWS);
    CHECK(peek_yields - yields == 0);
    /* The same peeks with the loops run over all 512 slots (before). */
    UINT bounded = u32_window_end;
    u32_window_end = U32_WINDOWS;
    timespec_get(&t0, TIME_UTC);
    for (unsigned i = 0; i < n; i++)
      CHECK(!PeekMessageA(&m, 0, 0, 0, PM_NOREMOVE));
    timespec_get(&t1, TIME_UTC);
    double whole = ((t1.tv_sec - t0.tv_sec) * 1e9 + (t1.tv_nsec - t0.tv_nsec)) / n;
    u32_window_end = bounded;
    printf("COST fx-scperf empty PeekMessage: window slots scanned per loop %u of %u, host_ns=%.0f (all %u: %.0f)\n",
           bounded, (unsigned)U32_WINDOWS, ns, (unsigned)U32_WINDOWS, whole);
    /* fx-turncost: an empty peek's window scans: u32_mark's one pass (two
     * before), no second paint or timer selection when u32_mark's answer
     * stands, the flush skipping windows with nothing to send. The yields
     * and calls are unchanged; the paint and timer messages still come
     * (test_queue_status, test_peek_yield). */
    {
      unsigned before_calls = peek_calls, before_yields = peek_yields;
      HWND child = GetDlgItem(launcher, 1000);
      CHECK(child && InvalidateRect(child, 0, 0));
      CHECK(PeekMessageA(&m, 0, 0, 0, PM_REMOVE) && m.message == WM_PAINT && m.hwnd == child);
      DispatchMessageA(&m);
      uintptr_t timer = SetTimer(launcher, 77, 10, 0);
      CHECK(timer && !PeekMessageA(&m, 0, 0, 0, PM_NOREMOVE));
      ui_kernel_pause(10);
      CHECK(PeekMessageA(&m, 0, 0, 0, PM_REMOVE) && m.message == WM_TIMER && m.wParam == 77);
      CHECK(KillTimer(launcher, 77));
      while (PeekMessageA(&m, 0, 0, 0, PM_REMOVE))
        DispatchMessageA(&m);
      before_calls = peek_calls; before_yields = peek_yields;
      timespec_get(&t0, TIME_UTC);
      for (unsigned i = 0; i < n; i++)
        CHECK(!PeekMessageA(&m, 0, 0, 0, PM_NOREMOVE));
      timespec_get(&t1, TIME_UTC);
      double now_ns = ((t1.tv_sec - t0.tv_sec) * 1e9 + (t1.tv_nsec - t0.tv_nsec)) / n;
      CHECK(peek_yields - before_yields == 0);
      printf("COST fx-turncost empty PeekMessage: windows=%u kernel_calls_per_peek=%.2f yields_per_peek=%.2f host_ns=%.0f\n",
             mine, (double)(peek_calls - before_calls) / n, (double)(peek_yields - before_yields) / n, now_ns);
      /* The per-process record: a 2 s window of 300 empty PeekMessage calls
       * and one that closes it (the fixture's clock: ticks are virtual, the
       * microseconds are not meaningful here). */
      ui_kernel_pause(2000);
      CHECK(!PeekMessageA(&m, 0, 0, 0, PM_NOREMOVE));   /* closes the current window */
      for (unsigned i = 0; i < 300; i++)
        CHECK(!PeekMessageA(&m, 0, 0, 0, i & 1 ? PM_REMOVE : PM_NOREMOVE));
      ui_kernel_pause(2000);
      CHECK(!PeekMessageA(&m, 0, 0, 0, PM_NOREMOVE | 2 /* PM_NOYIELD */));
      printf("TRACE fx-turncost empty-peek record written above (301 empty PeekMessage calls, no yield)\n");
    }
    /* fx-hlperf3 item 3: window lookups. On the T23 (boot 197) Half-Life's
     * level transitions spent 16.7% of their samples in USER32, led by
     * u32_root and u32_window (a slot-by-slot handle search from the first
     * of 512 records) and by u32_display_cache's pass over all 512 slots.
     * Windows finds a window from its handle in O(1) (Wine 10.0
     * get_user_handle_ptr). Index entries examined per lookup and per
     * u32_display_cache (runtime.c's handle index, fx-hlfps, the one lookup
     * since fx-hlfpsmerge), and slots compared with the scans of before
     * (every slot from the first, the cache pass over all 512). */
    {
      extern UINT u32_window_probes;
      extern BOOL u32_window_hint_off;
      struct u32_window *last = 0;
      for (UINT i = 0; i < U32_WINDOWS; i++)
        if (u32_windows[i].handle && u32_windows[i].tid == GetCurrentThreadId() && u32_windows[i].parent == launcher)
          last = &u32_windows[i];
      struct u32_window *top = u32_window(launcher);
      CHECK(last && top);
      HWND child = last->handle, foreign = (HWND)(uintptr_t)0x7ffef;
      CHECK(!u32_window(foreign));
      struct { double hit, miss, root, cache, cache_ns, visible_ns; } cost[2];
      UINT bounded = u32_window_end;
      for (unsigned before = 0; before < 2; before++) {
        u32_window_hint_off = before != 0;
        if (before)
          u32_window_end = U32_WINDOWS;
        CHECK(u32_window(child) == last && !u32_window(foreign));
        unsigned k = 1000;
        UINT p = u32_window_probes;
        for (unsigned i = 0; i < k; i++)
          CHECK(u32_window(child) == last);
        cost[before].hit = (double)(u32_window_probes - p) / k;
        p = u32_window_probes;
        for (unsigned i = 0; i < k; i++)
          CHECK(!u32_window(foreign));
        cost[before].miss = (double)(u32_window_probes - p) / k;
        p = u32_window_probes;
        for (unsigned i = 0; i < k; i++)
          CHECK(u32_root(last) == top);
        cost[before].root = (double)(u32_window_probes - p) / k;
        p = u32_window_probes;
        u32_display_cache();
        cost[before].cache = (double)(u32_window_probes - p);
        timespec_get(&t0, TIME_UTC);
        for (unsigned i = 0; i < 200; i++)
          u32_display_cache();
        timespec_get(&t1, TIME_UTC);
        cost[before].cache_ns = ((t1.tv_sec - t0.tv_sec) * 1e9 + (t1.tv_nsec - t0.tv_nsec)) / 200;
        timespec_get(&t0, TIME_UTC);
        for (unsigned i = 0; i < k; i++)
          CHECK(IsWindowVisible(child));
        timespec_get(&t1, TIME_UTC);
        cost[before].visible_ns = ((t1.tv_sec - t0.tv_sec) * 1e9 + (t1.tv_nsec - t0.tv_nsec)) / k;
      }
      u32_window_hint_off = 0;
      u32_window_end = bounded;
      UINT slot = (UINT)(last - u32_windows);
      printf("COST fx-hlperf3 window lookups (%u windows, highest slot %u, end %u): slots compared per lookup of the "
             "child in the highest slot %.0f (before %.0f), of a handle not in the process %.0f (before %.0f), "
             "per u32_root of the child %.0f (before %.0f); per u32_display_cache %.0f (before %.0f), "
             "host_ns=%.0f (before %.0f); IsWindowVisible host_ns=%.0f (before %.0f)\n",
             mine, slot, bounded, cost[0].hit, cost[1].hit, cost[0].miss, cost[1].miss, cost[0].root, cost[1].root,
             cost[0].cache, cost[1].cache, cost[0].cache_ns, cost[1].cache_ns, cost[0].visible_ns, cost[1].visible_ns);
      /* Before: the slot index plus one, all 512 for a miss. Now: one index
       * entry for a window's handle, at most the used slots for a miss (one
       * when its home entry is empty), one lookup (the parent) per u32_root
       * of a child. */
      CHECK(cost[1].hit == slot + 1 && cost[1].miss == U32_WINDOWS);
      CHECK(cost[0].hit == 1 && cost[0].miss <= bounded + 1 && cost[0].root == 1);
      CHECK(cost[0].cache * 4 < cost[1].cache);
    }
    /* fx-hlperf3 review r1 item 4: a window destroyed, and its slot then
     * reused by another window. u32_destroy removes the handle from the
     * index before it clears the slot (fx-hlfps), so the old handle misses
     * at the first empty probe; the probe's handle compare would reject a
     * stale entry too. A new window takes the first free slot (windows.c),
     * so B lands in A's; handles are never reused (apps/w32srv/directory.c
     * wr_new_id), so B's handle differs. The marker keeps fx-hlperf3's
     * wording ("window hints"). */
    {
      extern UINT u32_window_probes;
      HWND a = CreateWindowExA(0, "Static", "a", WS_CHILD, 0, 0, 8, 8, launcher, 0, 0, 0);
      CHECK(a);
      struct u32_window *slot = u32_window(a);
      CHECK(slot);
      UINT p = u32_window_probes;
      CHECK(u32_window(a) == slot && u32_window_probes == p + 1); /* found at its index entry */
      CHECK(DestroyWindow(a));
      CHECK(!slot->handle);
      p = u32_window_probes;
      CHECK(!u32_window(a) && !IsWindow(a));
      UINT destroyed = u32_window_probes - p;
      p = u32_window_probes;
      CHECK(!u32_window(a));
      UINT destroyed_miss = u32_window_probes - p;
      CHECK(destroyed_miss <= u32_window_end + 1);
      HWND b = CreateWindowExA(0, "Static", "b", WS_CHILD, 0, 0, 8, 8, launcher, 0, 0, 0);
      CHECK(b && b != a && u32_window(b) == slot && slot->handle == b);
      p = u32_window_probes;
      CHECK(!u32_window(a));
      UINT reused_miss = u32_window_probes - p;
      CHECK(reused_miss <= u32_window_end + 1);
      p = u32_window_probes;
      CHECK(u32_window(b) == slot && u32_window_probes == p + 1);
      CHECK(!IsWindow(a) && IsWindow(b) && GetParent(b) == launcher);
      CHECK(DestroyWindow(b));
      CHECK(!slot->handle && !u32_window(b) && !u32_window(a) && !IsWindow(b));
      printf("PASS fx-hlperf3 review r1 USER window hints: a destroyed window's hint misses (%u slots compared, end %u; "
             "%u with IsWindow), and after another window reused its slot (slot %u) the old handle misses (%u) while "
             "the new one is found in 1\n", destroyed_miss, u32_window_end, destroyed, (UINT)(slot - u32_windows),
             reused_miss);
    }
    /* fx-hlfpsmerge: a window destroyed in the highest slot in use. The end
     * stays (runtime.c: fx-scperf round 2's mark), so the destroy's
     * u32_display_cache, bounded by it (fx-hlperf3), clears the slot's
     * published tuple: the poll of a pacing worker and the GL provider's
     * clip find nothing for the destroyed handle. fx-hlfps lowered the end
     * after a destroy, and the tuple (lease words included) outlived its
     * window; placement_check, bounded the same way, kept its placed[]
     * record and never exposed its area under a lease. */
    {
      static HWND below[U32_WINDOWS];
      const int32_t no_clip = (int32_t)0x887602cdu; /* display.c DD_NOCLIP */
      UINT end0 = u32_window_end, filled = 0;
      HWND top = 0;
      while (!top && filled < U32_WINDOWS) {
        HWND h = CreateWindowExA(0, "Static", "top", WS_CHILD | WS_VISIBLE, 0, 0, 8, 8, launcher, 0, 0, 0);
        CHECK(h && u32_window(h));
        if ((UINT)(u32_window(h) - u32_windows) >= end0) top = h; /* the free slots below were taken first */
        else below[filled++] = h;
      }
      CHECK(top && (UINT)(u32_window(top) - u32_windows) == end0 && u32_window_end == end0 + 1);
      u32_display_cache();
      DWORD n = 0;
      struct dd_lease polled;
      CHECK(w32_user_display_clip(U32_PTR(top), 0, &n) != no_clip); /* published */
      CHECK(DestroyWindow(top));
      CHECK(!u32_window(top));
      n = 7;
      memset(&polled, 0xa5, sizeof(polled));
      w32_user_display_poll(U32_PTR(top), &polled);
      CHECK(w32_user_display_clip(U32_PTR(top), 0, &n) == no_clip && !n && !polled.active && !polled.token);
      CHECK(u32_window_end == end0 + 1); /* the cause: the end was not lowered */
      for (UINT i = filled; i-- > 0;)
        CHECK(DestroyWindow(below[i]));
      printf("PASS fx-hlfpsmerge USER highest slot destroyed: slot %u (end %u, %u free slots below filled first), the end "
             "stays, the destroyed handle's display tuple is cleared (no clip, empty poll)\n", end0, u32_window_end, filled);
    }
    CHECK(DestroyWindow(launcher));
    while (PeekMessageA(&m, 0, 0, 0, PM_REMOVE)) {
    }
  }
  u32_backend.yield = 0;
  u32_backend.call = peek_forward;
  printf("TRACE fx-hlaccel: empty PeekMessage never yields or sleeps; PM_NOYIELD preserves input-idle semantics\n");
}
/* What GDI draws on W lands where W's DCs draw: its XRGB8888 window
 * surface, or (fx-hlplay round 2) the RGB565 screen copy of a 16-bit lease
 * while W is the primary window. */
static void lease_fill(struct u32_window *w, RECT r, uint32_t rgb) {
  const struct u32_surface *s = u32_display_target(w);
  for (LONG y = r.top; y < r.bottom; y++)
    for (LONG x = r.left; x < r.right; x++)
      if (s->format == U32_SURFACE_RGB565)
        w32_put16((uint8_t *)s->pixels + y * s->pitch + x * 2,
                  (uint16_t)(((rgb >> 8) & 0xf800u) | ((rgb >> 5) & 0x7e0u) | ((rgb >> 3) & 0x1fu)));
      else if (s->format == U32_SURFACE_XRGB1555)
        w32_put16((uint8_t *)s->pixels + y * s->pitch + x * 2,
                  (uint16_t)(((rgb >> 9) & 0x7c00u) | ((rgb >> 6) & 0x3e0u) | ((rgb >> 3) & 0x1fu)));
      else
        w32_put32((uint8_t *)s->pixels + y * s->pitch + x * 4, rgb);
  u32_damage(w, r);
}
/* fx-hlvideo: Half-Life's launcher sets 640x480x16 through DirectDraw and
 * draws its menu with GDI; it never presents a DirectDraw frame. On the
 * trial machine the leased screen stayed uncomposed for 10 s, until the
 * kernel's first-frame watchdog revoked the mode. USER now puts the
 * process's GDI output on the leased screen, as GDI draws on a Windows 98
 * primary surface: one complete composition after the grace period while
 * no program frame has arrived, then only the rectangles GDI paints. */
static void test_gdi_lease_presenter(void) {
  BOOL saved_modules = host_modules;
  host_modules = 1;
  HWND g = CreateWindowExA(0, "USER fixture", "HalfLifeLauncher", WS_VISIBLE | WS_POPUP, 0, 0,
                           640, 480, 0, 0, 0, 0);
  CHECK(g);
  ValidateRect(g, 0);
  u32_pump();
  struct u32_window *w = u32_window(g);
  CHECK(w && w->surface.pixels && w->surface.width >= 640 && w->surface.height >= 480);
  w->redraw = 1;
  struct dd_lease l;
  CHECK(w32_user_display_lease((uintptr_t)g, 640, 480, 16, &l) == 0 && l.active && l.bpp == 16 &&
        l.pitch == 1280);
  /* The selected pixel-format slot is the one GDI SetPixelFormat shares
   * with USER. A slow ICD has not swapped yet: timers and a held window
   * surface must not invent a GDI game frame or redirect its DC. */
  w->pixel_format=1;
  DWORD startup_frames=frames_seen;
  u32_flush_now(); ui_kernel_pause(600); u32_flush_now();
  CHECK(frames_seen==startup_frames && !u32_display_primary(w));
  CHECK(u32_display_gdi_due()==UINT32_MAX);
  /* A real popup must not expose the GL window's patterned, unrendered
   * backing allocation. Check every screen pixel, including outside damage. */
  memset(w->surface.pixels,0x5a,w->surface.pitch*w->surface.height);
  HWND warning=CreateWindowExA(0,"USER fixture","GL warning",WS_VISIBLE|WS_POPUP,
                                80,70,60,40,g,0,0,0);
  CHECK(warning);
  struct u32_window *popup=u32_window(warning);
  lease_fill(popup,(RECT){0,0,60,40},0xff0000);
  u32_flush_now(); ui_kernel_pause(600); u32_flush_now();
  CHECK(frames_seen>startup_frames && !u32_display_primary(w));
  const uint8_t *startup=(const uint8_t *)(uintptr_t)frame_address;
  for (unsigned y=0;y<480;y++) for (unsigned x=0;x<640;x++)
    CHECK(w32_u16(startup+y*l.pitch+x*2)==(x>=80 && x<140 && y>=70 && y<110 ? 0xf800 : 0));
  CHECK(DestroyWindow(warning)); u32_flush_now();
  startup=(const uint8_t *)(uintptr_t)frame_address;
  for (unsigned y=0;y<480;y++) for (unsigned x=0;x<640;x++) CHECK(!w32_u16(startup+y*l.pitch+x*2));
  puts("PASS fx-fslife GL dialog: patterned GL backing excluded, painted popup over black, black after dismiss");
  memset(w->surface.pixels,0,w->surface.pitch*w->surface.height);
  w->pixel_format=0;
  w32_user_display_release((uintptr_t)g); u32_flush_now();
  CHECK(w32_user_display_lease((uintptr_t)g,640,480,16,&l)==0 && l.active);
  puts("PASS fx-fslife GL startup: no timed GDI backing frame or primary DC redirection before the first app frame");
  lease_fill(w, (RECT){20, 30, 30, 40}, 0x00ff0000u);
  DWORD before = frames_seen;
  u32_flush_now(); /* fx-hlmenu5: completed GDI output has no 250 ms grace. */
  CHECK(frames_seen == before + 1);
  ui_kernel_pause(300);
  u32_flush_now();
  CHECK(frames_seen == before + 1 && frame_token == l.token && frame_generation == l.generation);
  CHECK(!frame_count); /* the complete composition */
  const uint8_t *shadow = (const uint8_t *)(uintptr_t)frame_address;
  CHECK(w32_u16(shadow + 35 * 1280 + 25 * 2) == 0xf800 && w32_u16(shadow + 300 * 1280 + 300 * 2) == 0);
  /* Nothing new drawn, nothing sent. */
  u32_flush_now();
  CHECK(frames_seen == before + 1);
  /* After a program frame only what GDI paints is sent, as a partial frame. */
  w32_user_display_presented(l.token, l.generation);
  lease_fill(w, (RECT){100, 100, 110, 104}, 0x000000ffu);
  u32_flush_now();
  CHECK(frames_seen == before + 2 && frame_first == (100u | 100u << 16) && frame_count == (10u | 4u << 16));
  shadow = (const uint8_t *)(uintptr_t)frame_address;
  CHECK(w32_u16(shadow + 101 * 1280 + 105 * 2) == 0x001f);
  w32_user_display_release((uintptr_t)g);
  /* No lease, no frame. */
  u32_damage(w, (RECT){0, 0, 8, 8});
  u32_flush_now();
  CHECK(frames_seen == before + 2);
  CHECK(DestroyWindow(g));
  discard();
  host_modules = saved_modules;
  puts("TRACE fx-hlvideo: GDI output of a full-screen program reaches its leased screen (complete, then partial)");
}
/* fx-hlfix: Half-Life's launcher on the trial machine (upd9, upd11). The
 * first complete GDI composition reached the screen; every later GDI paint
 * (the animated logo, the buttons, the dialogs) went as a damaged FRAME the
 * kernel's record validator refused, and USER recomposed and resubmitted
 * it on every flush: ~110 refusals a second, 92 % CPU in gdi_compose, a
 * frozen picture with invisible dialogs. These sequences run each mode the
 * launcher and the engine use through the kernel's own validator and FRAME
 * bounds, and pin the refusal policy: no refusal may become a loop. */
static uint32_t hl_pack(DWORD bpp, uint32_t rgb) {
  return bpp == 16 ? ((rgb >> 8) & 0xf800u) | ((rgb >> 5) & 0x7e0u) | ((rgb >> 3) & 0x1fu)
                   : rgb & 0xffffffu;
}
static uint32_t hl_shadow(DWORD bpp, DWORD pitch, LONG x, LONG y) {
  const uint8_t *p = (const uint8_t *)(uintptr_t)frame_address + y * pitch + x * (bpp / 8);
  return bpp == 16 ? w32_u16(p) : w32_u32(p) & 0xffffffu;
}
static void hl_fill(struct u32_window *w, RECT r, uint32_t rgb) { lease_fill(w, r, rgb); }
static void hl_flushes(UINT n, UINT pause) {
  for (UINT i = 0; i < n; i++) {
    u32_flush_now();
    if (pause)
      ui_kernel_pause(pause);
  }
}
static void test_hl_presenter(DWORD width, DWORD height, DWORD bpp) {
  BOOL saved_modules = host_modules;
  host_modules = 1;
  HWND g = CreateWindowExA(0, "USER fixture", "HalfLifeLauncher", WS_VISIBLE | WS_POPUP, 0, 0,
                           width, height, 0, 0, 0, 0);
  CHECK(g);
  ValidateRect(g, 0);
  u32_pump();
  struct u32_window *w = u32_window(g);
  CHECK(w && w->surface.pixels && w->surface.width >= width && w->surface.height >= height);
  w->redraw = 1;
  DWORD invalid = frames_invalid, refused_at_start = frames_refused;
  struct dd_lease l;
  CHECK(w32_user_display_lease((uintptr_t)g, width, height, bpp, &l) == 0 && l.active &&
        l.bpp == bpp && l.width == width && l.height == height);
  DWORD pitch = l.pitch, before = frames_seen;
  hl_fill(w, (RECT){0, 0, (LONG)width, (LONG)height}, 0x203040);
  u32_flush_now(); /* fx-hlmenu5: the completed GDI update is shown at once. */
  CHECK(frames_seen == before + 1);
  /* 1. The launcher can block with its completed first frame already shown. */
  CHECK(MsgWaitForMultipleObjects(0, 0, 0, 1000, QS_ALLINPUT) == W32_WAIT_TIMEOUT);
  CHECK(frames_seen == before + 1 && frame_token == l.token);
  /* A retained picture can publish during the grant's pump. The explicit
   * whole-window paint is then a whole-screen rectangle, rather than the
   * first-frame marker; both carry all the pixels in this update. */
  CHECK(!frame_count || (!frame_first && frame_count==(width | height<<16)));
  CHECK(hl_shadow(bpp, pitch, 5, 5) == hl_pack(bpp, 0x203040));
  /* 2. The animated logo: 30 partial frames, each exactly its rectangle,
   * all admitted by the kernel's validator. */
  RECT logo = {(LONG)width - 96, 16, (LONG)width - 32, 80};
  for (UINT i = 0; i < 30; i++) {
    DWORD seen = frames_seen;
    uint32_t colour = 0x101010u * (i % 15) + 0x0f0000u;
    hl_fill(w, logo, colour);
    u32_flush_now();
    CHECK(frames_seen == seen + 1);
    CHECK(frame_first == ((DWORD)logo.left | (DWORD)logo.top << 16) && frame_count == (64u | 64u << 16));
    CHECK(hl_shadow(bpp, pitch, logo.left + 10, logo.top + 10) == hl_pack(bpp, colour));
  }
  /* 3. A launcher dialog: its own top-level window over the menu. Two
   * separate paints without program frames go as one bounding frame. */
  HWND dlg = CreateWindowExA(0, "USER fixture", "#32770", WS_VISIBLE | WS_POPUP,
                             (int)width / 2 - 150, (int)height / 2 - 100, 300, 200, 0, 0, 0, 0);
  CHECK(dlg);
  ValidateRect(dlg, 0);
  u32_pump();
  struct u32_window *dw = u32_window(dlg);
  CHECK(dw && dw->surface.pixels);
  dw->redraw = 1;
  hl_flushes(1, 0);
  DWORD seen = frames_seen;
  hl_fill(dw, (RECT){0, 0, 300, 200}, 0xc0c0c0);
  hl_fill(w, logo, 0x00ff00);
  u32_flush_now();
  CHECK(frames_seen == seen + 1 && frame_count);
  CHECK(hl_shadow(bpp, pitch, (LONG)width / 2, (LONG)height / 2) == hl_pack(bpp, 0xc0c0c0));
  CHECK(hl_shadow(bpp, pitch, logo.left + 1, logo.top + 1) == hl_pack(bpp, 0x00ff00));
  CHECK(frames_invalid == invalid);
  /* 4a. A frame in flight (EBUSY): retried one frame interval later, never
   * on the very next flush, and the presenter keeps going. */
  DWORD calls = frame_calls;
  seen = frames_seen;
  frame_inject_error = 16;
  frame_inject_count = 3;
  hl_fill(w, logo, 0x0000ff);
  hl_flushes(5, 0); /* same tick: one attempt */
  CHECK(frame_calls == calls + 1);
  hl_flushes(10, 20);
  CHECK(frame_calls == calls + 4 && frames_seen == seen + 1 && !frame_inject_count);
  CHECK(hl_shadow(bpp, pitch, logo.left + 1, logo.top + 1) == hl_pack(bpp, 0x0000ff));
  /* 4b. A permanent refusal: at most GDI_FAIL_LIMIT attempts, then nothing
   * until the next grant. The old presenter retried on every flush. */
  calls = frame_calls;
  frame_inject_error = 22;
  frame_inject_count = 1000;
  hl_fill(w, logo, 0xffffff);
  hl_flushes(200, 20);
  CHECK(frame_calls - calls <= 8 && frame_calls > calls);
  frame_inject_count = 0;
  calls = frame_calls;
  hl_fill(w, logo, 0xffffff);
  hl_flushes(20, 20);
  CHECK(frame_calls == calls); /* halted for this generation */
  /* 4c. The next grant starts over with a complete composition. */
  w32_user_display_release((uintptr_t)g);
  u32_flush_now();
  seen = frames_seen; /* fx-hlmenu5: the new GDI frame may publish during the grant's pump. */
  CHECK(w32_user_display_lease((uintptr_t)g, width, height, bpp, &l) == 0 && l.active);
  CHECK(MsgWaitForMultipleObjects(0, 0, 0, 1000, QS_ALLINPUT) == W32_WAIT_TIMEOUT);
  CHECK(frames_seen == seen + 1 && !frame_count && frame_token == l.token);
  CHECK(hl_shadow(bpp, pitch, (LONG)width / 2, (LONG)height / 2) == hl_pack(bpp, 0xc0c0c0));
  /* 4d. A revoked token (EACCES): dropped at once, nothing retried. */
  calls = frame_calls;
  frame_inject_error = 13;
  frame_inject_count = 1;
  hl_fill(w, logo, 0x123456);
  hl_flushes(10, 20);
  CHECK(frame_calls == calls + 1);
  /* 5. The engine presents its own frames (DirectDraw/OpenGL): GDI paints
   * over it go as separate partial frames, never as a black whole screen,
   * and a refused partial frame is dropped, not replaced by one. */
  w32_user_display_presented(l.token, l.generation);
  u32_flush_now();
  seen = frames_seen;
  hl_fill(w, logo, 0x445566);
  hl_fill(dw, (RECT){10, 10, 30, 30}, 0x778899);
  u32_flush_now();
  CHECK(frames_seen == seen + 2 && frame_count);
  calls = frame_calls;
  frame_inject_error = 22;
  frame_inject_count = 1;
  hl_fill(w, logo, 0x445566);
  hl_flushes(10, 20);
  CHECK(frame_calls == calls + 1);
  CHECK(frames_invalid == invalid);
  w32_user_display_release((uintptr_t)g);
  CHECK(DestroyWindow(dlg) && DestroyWindow(g));
  discard();
  host_modules = saved_modules;
  /* The refusals above were injected; later scenarios count their own. */
  __atomic_store_n(&frames_refused, refused_at_start, __ATOMIC_SEQ_CST);
  printf("TRACE fx-hlfix GDI presenter %ux%ux%u: first frame before a message wait, 30 logo frames, "
         "dialog, EBUSY retry, EINVAL bounded, regrant, EACCES drop, over program frames\n",
         (unsigned)width, (unsigned)height, (unsigned)bpp);
}
/* fx-hlplay round 2-3: Half-Life's software renderer on a 640x480x16 lease
 * draws each frame with one SRCCOPY BitBlt from an RGB565 DIB section into
 * the window DC it holds (SciTech MGL's windowed DC). On a Windows 98
 * 16-bit mode that DC writes the primary surface in the mode's format. Here
 * the window that covers the leased screen draws into a buffer in the
 * lease's own layout: the frame is copied once (565 to 565), never expanded
 * into the XRGB8888 window surface and composed back. Round 3: that buffer
 * is a back buffer; the presenter copies what it submits into the screen
 * copy under the GDI lock, so FRAME never reads a half-drawn frame, and the
 * same holds for a 32-bit lease. A window above, the end of the lease or a
 * resize move the drawing back to the window surface, pixels included. */
static uint32_t expand565(uint16_t v) {
  uint32_t r = (v >> 11) & 31, g = (v >> 5) & 63, b = v & 31;
  return ((r << 3 | r >> 2) << 16) | ((g << 2 | g >> 4) << 8) | (b << 3 | b >> 2);
}
/* fx-hlplay round 4: x1r5g5b5 (bit 15 is not part of the colour). */
static uint32_t expand555(uint16_t v) {
  uint32_t r = (v >> 10) & 31, g = (v >> 5) & 31, b = v & 31;
  return ((r << 3 | r >> 2) << 16) | ((g << 3 | g >> 2) << 8) | (b << 3 | b >> 2);
}
struct hl_tear_state {
  BOOL (W32API *blit)(DWORD, int, int, int, int, DWORD, int, int, DWORD);
  DWORD held, memory, bpp, pitch;
  void *bits;
  const uint8_t *front, *back;
  UINT torn, checked;
};
static struct hl_tear_state hl_tear;
static uint32_t hl_pixel(const void *bits, DWORD bpp, UINT k) {
  return bpp == 16 ? ((const uint16_t *)bits)[k] : ((const uint32_t *)bits)[k] & 0xffffffu;
}
static uint32_t hl_at(const uint8_t *surface, DWORD bpp, DWORD pitch, UINT x, UINT y) {
  return bpp == 16 ? w32_u16(surface + y * pitch + x * 2) : w32_u32(surface + y * pitch + x * 4) & 0xffffffu;
}
static BOOL hl_x555; /* fx-hlplay round 4: bit 15 is not a colour bit */
static void hl_pattern(void *bits, DWORD bpp, uint32_t seed) {
  for (UINT k = 0; k < 640 * 480; k++) {
    uint32_t v = (k + seed) * 2654435761u;
    if (bpp == 16)
      ((uint16_t *)bits)[k] = (uint16_t)(v >> 16) & (hl_x555 ? 0x7fffu : 0xffffu);
    else
      ((uint32_t *)bits)[k] = v >> 8;
  }
}
/* Inside FRAME: the screen copy holds one whole game frame; the game's next
 * frame, drawn now, goes to the back buffer and leaves it alone. */
static void hl_draw_during_frame(void) {
  static uint32_t shown[29 * 29];
  UINT n = 0;
  for (UINT y = 0; y < 480; y += 17)
    for (UINT x = 0; x < 640; x += 23, n++) {
      hl_tear.checked++;
      shown[n] = hl_at(hl_tear.front, hl_tear.bpp, hl_tear.pitch, x, y);
      if (shown[n] != hl_pixel(hl_tear.bits, hl_tear.bpp, y * 640 + x))
        hl_tear.torn++; /* the screen copy is not the whole last frame */
    }
  hl_pattern(hl_tear.bits, hl_tear.bpp, 77);
  CHECK(hl_tear.blit(hl_tear.held, 0, 0, 640, 480, hl_tear.memory, 0, 0, 0x00cc0020));
  CHECK(hl_at(hl_tear.back, hl_tear.bpp, hl_tear.pitch, 320, 240) == hl_pixel(hl_tear.bits, hl_tear.bpp, 240 * 640 + 320));
  n = 0;
  for (UINT y = 0; y < 480; y += 17)
    for (UINT x = 0; x < 640; x += 23, n++)
      if (hl_at(hl_tear.front, hl_tear.bpp, hl_tear.pitch, x, y) != shown[n])
        hl_tear.torn++; /* the new frame reached the screen copy mid-FRAME */
}
static void hl_primary_run(DWORD bpp, BOOL x555) {
  lease_555 = hl_x555 = x555;
  uint32_t (*expand16)(uint16_t) = x555 ? expand555 : expand565;
  DWORD(W32API *compatible)(DWORD) = host_gdi_proc("CreateCompatibleDC");
  DWORD(W32API *section)(DWORD, const void *, UINT, void **, HANDLE, DWORD) =
      host_gdi_proc("CreateDIBSection");
  DWORD(W32API *select)(DWORD, DWORD) = host_gdi_proc("SelectObject");
  BOOL(W32API *blit)(DWORD, int, int, int, int, DWORD, int, int, DWORD) = host_gdi_proc("BitBlt");
  BOOL(W32API *delete_object)(DWORD) = host_gdi_proc("DeleteObject");
  BOOL(W32API *delete_dc)(DWORD) = host_gdi_proc("DeleteDC");
  CHECK(compatible && section && select && blit && delete_object && delete_dc);
  HWND g = CreateWindowExA(0, "USER fixture", "Half-Life", WS_VISIBLE | WS_POPUP, 0, 0, 640, 480,
                           0, 0, 0, 0);
  CHECK(g);
  ValidateRect(g, 0);
  u32_pump();
  struct u32_window *w = u32_window(g);
  CHECK(w && w->surface.pixels && w->surface.width == 640 && w->surface.height == 480);
  w->redraw = 1;
  /* The engine takes its DC before the mode is set and keeps it. */
  HDC held = GetDC(g);
  CHECK(held);
  DWORD memory = compatible(U32_PTR(held));
  CHECK(memory);
  struct { DWORD size; LONG width, height; uint16_t planes, bpp; DWORD compression, bytes;
           LONG xppm, yppm; DWORD used, important, masks[3]; } info = {
      40, 640, -480, 1, (uint16_t)bpp, 3 /* BI_BITFIELDS */, 0, 0, 0, 0, 0,
      {bpp == 16 ? (x555 ? 0x7c00 : 0xf800) : 0xff0000, bpp == 16 ? (x555 ? 0x3e0 : 0x7e0) : 0xff00,
       bpp == 16 ? 0x1f : 0xff}};
  void *bits = 0;
  DWORD frame = section(memory, &info, 0, &bits, 0, 0);
  CHECK(frame && bits);
  hl_pattern(bits, bpp, 0);
  DWORD old_bitmap = select(memory, frame);
  CHECK(old_bitmap);
  struct dd_lease l;
  CHECK(w32_user_display_lease((uintptr_t)g, 640, 480, bpp, &l) == 0 && l.active && l.bpp == bpp);
  CHECK(l.format == (bpp == 16 ? (x555 ? 3u : 2u) : 1u) && dd_lease_555(&l) == (bpp == 16 && x555));
  /* The grace composition: the window becomes the primary window. */
  CHECK(MsgWaitForMultipleObjects(0, 0, 0, 1000, QS_ALLINPUT) == W32_WAIT_TIMEOUT);
  CHECK(u32_display_primary(w));
  const struct u32_surface *back = u32_display_target(w);
  CHECK(back != &w->surface &&
        back->format == (bpp == 32 ? U32_SURFACE_XRGB8888 : x555 ? U32_SURFACE_XRGB1555 : U32_SURFACE_RGB565) &&
        back->pitch == l.pitch && back->width == 640 && back->height == 480);
  /* FRAME reads the screen copy, never the buffer the game draws into. */
  CHECK(frame_address && frame_address != U32_PTR(back->pixels));
  const uint8_t *front = (const uint8_t *)(uintptr_t)frame_address;
  /* A game frame: one copy into the back buffer; the presenter copies it
   * into the screen copy and FRAMEs that. */
  ui_kernel_pause(20);
  DWORD seen = frames_seen;
  UINT damages = sent_count(DESK_DAMAGE);
  CHECK(blit(U32_PTR(held), 0, 0, 640, 480, memory, 0, 0, 0x00cc0020 /* SRCCOPY */));
  CHECK(hl_at(back->pixels, bpp, l.pitch, 100, 100) == hl_pixel(bits, bpp, 100 * 640 + 100));
  u32_flush_now();
  CHECK(frames_seen > seen && frame_address == U32_PTR(front));
  for (UINT y = 0; y < 480; y += 37)
    for (UINT x = 0; x < 640; x += 41)
      CHECK(hl_at(front, bpp, l.pitch, x, y) == hl_pixel(bits, bpp, y * 640 + x));
  /* A complete frame refreshes the retained desktop snapshot, without
   * sending desktop damage while the leased presenter owns the screen. */
  uint32_t snapshot=bpp==16 ? expand16((uint16_t)hl_pixel(bits,bpp,100*640+100)) : hl_pixel(bits,bpp,100*640+100);
  CHECK((w32_u32((uint8_t *)w->surface.pixels+100*w->surface.pitch+100*4)&0xffffff)==snapshot);
  CHECK(sent_count(DESK_DAMAGE) == damages);
  /* No tearing: the game blits its next frame while FRAME reads this one.
   * The screen copy keeps one whole frame through the FRAME; the next frame
   * reaches it at the next presentation. */
  hl_tear = (struct hl_tear_state){blit, U32_PTR(held), memory, bpp, l.pitch, bits, front, back->pixels, 0, 0};
  for (UINT round = 0; round < 3; round++) {
    hl_pattern(bits, bpp, 1000 + round);
    ui_kernel_pause(20);
    /* The blit presents from its own unlock hook (the end of the game's
     * frame); the next frame is drawn while that FRAME runs. */
    frame_during = hl_draw_during_frame;
    seen = frames_seen;
    CHECK(blit(U32_PTR(held), 0, 0, 640, 480, memory, 0, 0, 0x00cc0020));
    u32_flush_now();
    CHECK(frames_seen > seen && !frame_during);
    ui_kernel_pause(20);
    u32_flush_now();
    CHECK(hl_at(front, bpp, l.pitch, 320, 240) == hl_pixel(bits, bpp, 240 * 640 + 320));
  }
  CHECK(hl_tear.checked >= 3 * 28 * 29 && !hl_tear.torn);
  /* A dialog above: the window surface takes the back buffer's pixels and
   * the held DC draws there again; the dialog is composed as before. */
  HWND dlg = CreateWindowExA(0, "USER fixture", "#32770", WS_VISIBLE | WS_POPUP, 170, 140, 300, 200,
                             0, 0, 0, 0);
  CHECK(dlg);
  ValidateRect(dlg, 0);
  u32_pump();
  u32_flush_now();
  CHECK(!u32_display_primary(w) && u32_display_target(w) == (w->paint_buffered ? &w->paint_surface : &w->surface));
  uint32_t want = bpp == 16 ? expand16((uint16_t)hl_pixel(bits, bpp, 100 * 640 + 100)) : hl_pixel(bits, bpp, 100 * 640 + 100);
  CHECK((w32_u32((uint8_t *)w->surface.pixels + 100 * w->surface.pitch + 100 * 4) & 0xffffff) == want);
  for (UINT k = 0; k < 640 * 480; k++) {
    if (bpp == 16)
      ((uint16_t *)bits)[k] = x555 ? 0x03e0 : 0x07e0;
    else
      ((uint32_t *)bits)[k] = 0x00ff00;
  }
  ui_kernel_pause(20);
  CHECK(blit(U32_PTR(held), 5, 5, 10, 10, memory, 0, 0, 0x00cc0020));
  u32_flush_now();
  CHECK((w32_u32((uint8_t *)w->surface.pixels + 7 * w->surface.pitch + 7 * 4) & 0xffffff) == 0x00ff00);
  /* The dialog closes: the window covers the screen again. */
  CHECK(DestroyWindow(dlg));
  u32_flush_now();
  CHECK(u32_display_primary(w));
  back = u32_display_target(w);
  CHECK(hl_at(back->pixels, bpp, l.pitch, 7, 7) == (bpp == 16 ? (x555 ? 0x03e0u : 0x07e0u) : 0x00ff00u));
  /* The lease ends: the window surface takes the last frame back. */
  for (UINT k = 0; k < 640 * 480; k++) {
    if (bpp == 16)
      ((uint16_t *)bits)[k] = 0xf81f;
    else
      ((uint32_t *)bits)[k] = 0xff00ff;
  }
  ui_kernel_pause(20);
  CHECK(blit(U32_PTR(held), 0, 0, 640, 480, memory, 0, 0, 0x00cc0020));
  w32_user_display_release((uintptr_t)g);
  u32_flush_now();
  CHECK(!u32_display_primary(w) && u32_display_target(w) == (w->paint_buffered ? &w->paint_surface : &w->surface));
  CHECK((w32_u32((uint8_t *)w->surface.pixels + 300 * w->surface.pitch + 600 * 4) & 0xffffff) ==
        (bpp == 16 ? expand16(0xf81f) : 0xff00ffu));
  if (bpp == 16)
    ((uint16_t *)bits)[0] = 0x001f;
  else
    ((uint32_t *)bits)[0] = 0x0000ff;
  CHECK(blit(U32_PTR(held), 0, 0, 1, 1, memory, 0, 0, 0x00cc0020));
  u32_flush_now(); /* desktop snapshot follows the completed retained draw */
  CHECK((w32_u32((uint8_t *)w->surface.pixels) & 0xffffff) == 0x0000ff);
  select(memory, old_bitmap);
  CHECK(delete_object(frame) && delete_dc(memory) && ReleaseDC(g, held));
  CHECK(DestroyWindow(g));
  discard();
  lease_555 = hl_x555 = 0;
}
/* fx-hlmenu: Half-Life's launcher menu (hl.exe 1.0, 640x480x16 lease, the
 * HalfLifeLauncher window with child Button, Static and SysAnimate32
 * windows). Its window covers the leased screen, so it is the primary
 * window and its children draw into the 16-bit back buffer through their
 * own DCs. On the trial machine (build 5aa45cc4) the owner-drawn buttons on
 * the left never appeared and the animated title band showed misplaced
 * rows. Each child here draws as the launcher does: the button with a
 * SRCCOPY BitBlt from an 8-bit bitmap selected in a memory DC, the title
 * animation with SetDIBitsToDevice of bottom-up 8-bit frames, both from the
 * child's own DC at its own offset in the screen. */
static uint16_t hl_menu_pack(BOOL x555, uint32_t rgb) {
  return (uint16_t)(x555 ? ((rgb >> 9) & 0x7c00u) | ((rgb >> 6) & 0x3e0u) | ((rgb >> 3) & 0x1fu)
                         : ((rgb >> 8) & 0xf800u) | ((rgb >> 5) & 0x7e0u) | ((rgb >> 3) & 0x1fu));
}
static void hl_menu_run(BOOL x555) {
  lease_555 = hl_x555 = x555;
  DWORD(W32API *compatible)(DWORD) = host_gdi_proc("CreateCompatibleDC");
  DWORD(W32API *section)(DWORD, const void *, UINT, void **, HANDLE, DWORD) =
      host_gdi_proc("CreateDIBSection");
  DWORD(W32API *select)(DWORD, DWORD) = host_gdi_proc("SelectObject");
  BOOL(W32API *blit)(DWORD, int, int, int, int, DWORD, int, int, DWORD) = host_gdi_proc("BitBlt");
  int(W32API *to_device)(DWORD, int, int, DWORD, DWORD, int, int, UINT, UINT, const void *,
                         const void *, UINT) = host_gdi_proc("SetDIBitsToDevice");
  BOOL(W32API *delete_object)(DWORD) = host_gdi_proc("DeleteObject");
  BOOL(W32API *delete_dc)(DWORD) = host_gdi_proc("DeleteDC");
  CHECK(compatible && section && select && blit && to_device && delete_object && delete_dc);
  HWND g = CreateWindowExA(0, "USER fixture", "Half-Life", WS_VISIBLE | WS_POPUP | WS_CLIPCHILDREN,
                           0, 0, 640, 480, 0, 0, 0, 0);
  CHECK(g);
  ValidateRect(g, 0);
  u32_pump();
  struct u32_window *w = u32_window(g);
  CHECK(w && w->surface.pixels);
  w->redraw = 1;
  struct dd_lease l;
  CHECK(w32_user_display_lease((uintptr_t)g, 640, 480, 16, &l) == 0 && l.active && l.bpp == 16);
  CHECK(MsgWaitForMultipleObjects(0, 0, 0, 1000, QS_ALLINPUT) == W32_WAIT_TIMEOUT);
  CHECK(u32_display_primary(w));
  const uint8_t *front = (const uint8_t *)(uintptr_t)frame_address;
  CHECK(front);
  /* The menu background, as the launcher's WM_ERASEBKGND paints it. */
  HDC root = GetDC(g);
  CHECK(root);
  CHECK(FillRect(root, &(RECT){0, 0, 640, 480}, (HBRUSH)(uintptr_t)(1 + 1) /* COLOR_ACTIVECAPTION */));
  CHECK(ReleaseDC(g, root));
  ui_kernel_pause(20);
  u32_flush_now();
  /* An 8-bit bottom-up bitmap: index 1 yellow on index 0 dark grey; the
   * top row (y 0) is index 2 red so orientation and offsets are visible. */
  struct { DWORD size; LONG width, height; uint16_t planes, bpp; DWORD compression, bytes;
           LONG xppm, yppm; DWORD used, important; uint32_t colors[256]; } info = {
      40, 200, 30, 1, 8, 0, 0, 0, 0, 3, 3, {0x202020, 0xffcc00, 0xff0000}};
  DWORD memory = compatible(0);
  CHECK(memory);
  void *bits = 0;
  DWORD bitmap = section(memory, &info, 0, &bits, 0, 0);
  CHECK(bitmap && bits);
  for (UINT y = 0; y < 30; y++)
    memset((uint8_t *)bits + (29 - y) * 200, y == 0 ? 2 : y < 15 ? 1 : 0, 200);
  DWORD old = select(memory, bitmap);
  CHECK(old);
  /* The owner-drawn button, as WM_DRAWITEM paints it in its own DC. */
  HWND button = CreateWindowExA(0, "USER fixture", "&New Game", WS_CHILD | WS_VISIBLE, 40, 150, 200, 30, g,
                                0, 0, 0);
  CHECK(button);
  ValidateRect(button, 0);
  u32_pump();
  HDC dc = GetDC(button);
  CHECK(dc);
  CHECK(blit(U32_PTR(dc), 0, 0, 200, 30, memory, 0, 0, 0x00cc0020 /* SRCCOPY */));
  CHECK(ReleaseDC(button, dc));
  const struct u32_surface *back = u32_display_target(w);
  CHECK(u32_display_primary(w) && back != &w->surface);
  CHECK(w32_u16((const uint8_t *)back->pixels + 150 * back->pitch + 50 * 2) == hl_menu_pack(x555, 0xff0000));
  CHECK(w32_u16((const uint8_t *)back->pixels + 160 * back->pitch + 50 * 2) == hl_menu_pack(x555, 0xffcc00));
  ui_kernel_pause(20);
  u32_flush_now();
  CHECK(w32_u16(front + 150 * l.pitch + 50 * 2) == hl_menu_pack(x555, 0xff0000));
  CHECK(w32_u16(front + 160 * l.pitch + 50 * 2) == hl_menu_pack(x555, 0xffcc00));
  CHECK(w32_u16(front + 175 * l.pitch + 230 * 2) == hl_menu_pack(x555, 0x202020));
  /* The title animation: 640x100 frames at (0, 60), bottom-up rows. */
  HWND title = CreateWindowExA(0, "USER fixture", "", WS_CHILD | WS_VISIBLE, 0, 60, 640, 100, g, 0, 0, 0);
  CHECK(title);
  ValidateRect(title, 0);
  u32_pump();
  static uint8_t frame_rows[640 * 100];
  info.width = 640;
  info.height = 100;
  for (UINT y = 0; y < 100; y++)
    memset(frame_rows + (99 - y) * 640, y < 10 ? 2 : 1, 640);
  for (UINT k = 0; k < 3; k++) {
    dc = GetDC(title);
    CHECK(dc);
    CHECK(to_device(U32_PTR(dc), 0, 0, 640, 100, 0, 0, 0, 100, frame_rows, &info, 0) == 100);
    CHECK(ReleaseDC(title, dc));
    ui_kernel_pause(20);
    u32_flush_now();
  }
  CHECK(w32_u16(front + 60 * l.pitch + 320 * 2) == hl_menu_pack(x555, 0xff0000));
  CHECK(w32_u16(front + 69 * l.pitch + 320 * 2) == hl_menu_pack(x555, 0xff0000));
  CHECK(w32_u16(front + 70 * l.pitch + 320 * 2) == hl_menu_pack(x555, 0xffcc00));
  CHECK(w32_u16(front + 159 * l.pitch + 320 * 2) == hl_menu_pack(x555, 0xffcc00));
  /* The button survived the animation. */
  CHECK(w32_u16(front + 160 * l.pitch + 50 * 2) == hl_menu_pack(x555, 0xffcc00));
  select(memory, old);
  CHECK(delete_object(bitmap) && delete_dc(memory));
  w32_user_display_release((uintptr_t)g);
  u32_flush_now();
  CHECK(DestroyWindow(g));
  discard();
  lease_555 = hl_x555 = 0;
}
#include "ownerdraw_menu_test.inc"
#include "redraw_order_test.inc"
#include "gamemenus_test.inc"
#include "glerror_test.inc"
#include "q3load_test.inc"
#include "resident_test.inc"
#include "hlblack_test.inc"
#include "hlblack2_test.inc"
#include "hlblack3_test.inc"
#include "hltrain_test.inc"
#include "hlshell_test.inc" /* fx-hlshell round 2 */
#include "hlmenu3_test.inc" /* fx-hlmenu3 */
#include "hlmenu5_test.inc"
#include "hlmenu6_bench.inc"
#include "hlmenu6_test.inc"
#include "hlmenu7_test.inc"
#ifdef HLMENU9_REPLAY
#include "hlmenu9_test.inc"
#include "hlmenu9_r2_test.inc"
#include "hlmenu9_r3_test.inc"
#include "hlmenu9_r4_test.inc"
#endif
#include "hlmenu4_test.inc" /* fx-hlmenu4 */
static void test_hl_primary_surface(void) {
  if (!host_gdi_proc)
    return; /* tests/host/win32/input reuses this harness without gdi32 */
  BOOL saved_modules = host_modules, saved_real = real_gdi;
  host_modules = real_gdi = 1;
  u32_gdi = 0; /* the production gdi32 adapter (v7), as test_production_gdi */
  u32_gdi_ensure();
  CHECK(u32_gdi && u32_gdi != &test_gdi && u32_gdi->version == 7 && u32_gdi->move && u32_gdi->copy);
  hl_primary_run(16, 0);
  hl_primary_run(32, 0);
  hl_primary_run(16, 1); /* fx-hlplay round 4: a 5:5:5 mode leases XRGB1555 */
  hl_menu_run(0); /* fx-hlmenu: child windows of the primary window */
  hl_menu_run(1);
  test_ownerdraw_menu(); /* area3d round 2 */
  test_redraw_order(); /* hlmenu2 */
  test_gamemenus_exposure(); /* fx-gamemenus */
  puts("TRACE fx-hlmenu: the launcher's child windows (an owner-drawn button blitted from an 8-bit "
       "bitmap, a SetDIBitsToDevice title animation) reach the leased screen at their own offsets");
  /* The fx-hlfix presenter sequence (grace frame, logo frames, dialog,
   * EBUSY retry, bounded EINVAL, regrant, EACCES, program frames) on the
   * production adapter, where its window is the primary window whenever
   * nothing is above it. */
  DWORD primary_records = frames_seen;
  test_hl_presenter(640, 480, 16);
  test_hl_presenter(640, 480, 32);
  CHECK(frames_seen > primary_records);
  u32_set_gdi(&test_gdi);
  host_modules = saved_modules;
  real_gdi = saved_real;
  puts("TRACE fx-hlplay round 3: a full-screen window on a 16- or 32-bit lease draws into a back buffer "
       "in the lease layout (one same-format copy, no window-surface expansion, no DESK_DAMAGE); the "
       "presenter copies it into the screen copy under the GDI lock before FRAME, and a frame drawn during "
       "FRAME never reaches the screen copy until the next presentation (3 rounds, 0 torn samples); a dialog "
       "above, its close and the lease end move the held DC and the pixels between the surfaces");
  puts("TRACE fx-hlplay round 4: a 16-bit lease of a 5:5:5 mode (lease event format XRGB1555) gives the "
       "primary window an XRGB1555 back buffer: a 555 DIB section copies row by row, no tearing, pixels move "
       "back as x1r5g5b5");
}
static void test_display(void) {
  HWND g = CreateWindowExA(0, "USER fixture", "game", WS_VISIBLE | WS_POPUP, 0,
                           0, 320, 200, 0, 0, 0, 0);
  CHECK(g);
  ValidateRect(g, 0);
  struct u32_window *w = u32_window(g);
  struct dd_lease l, p;
  outgoing_count = 0;
  CHECK(w32_user_display_lease((uintptr_t)g, 320, 200, 8, &l) == 0);
  CHECK(sent_count(DESK_V3_LEASE) == 1 && l.active && l.token == lease_token &&
        l.generation == lease_generation && l.width == 320 && l.height == 200 &&
        l.bpp == 8 && l.pitch == 320);
  w32_user_display_poll((uintptr_t)g, &p);
  CHECK(!memcmp(&p, &l, sizeof(p)));
  /* Same logical mode: the cached grant, no second desktop transaction. */
  CHECK(w32_user_display_lease((uintptr_t)g, 320, 200, 8, &p) == 0 &&
        !memcmp(&p, &l, sizeof(p)) && sent_count(DESK_V3_LEASE) == 1);
  CHECK(w32_user_display_lease((uintptr_t)g, 320, 200, 12, &p) == SEAM_INVALID &&
        !p.active);
  /* Only the owner thread sends lease requests. */
  ui_kernel_switch(1);
  CHECK(w32_user_display_lease((uintptr_t)g, 320, 200, 8, &p) == SEAM_INVALID);
  ui_kernel_switch(0);
  /* fx-hlhang: the desktop reports lease loss as soon as restore starts,
   * including a failed restore. No subsequent frame may reuse its token. */
  lease_event(w->wire,w->generation,3,320,200,8);
  u32_pump();w32_user_display_poll((uintptr_t)g,&p);
  CHECK(!p.active && !p.token && !p.generation);
  /* Deactivation clears the cached lease before any procedure runs. */
  UINT off[2] = {0, 0}, on[2] = {1, 1};
  event(w, DESK_V3_ACTIVATE, off, 2);
  u32_pump();
  w32_user_display_poll((uintptr_t)g, &p);
  CHECK(!p.active && !p.token);
  /* Same-mode regrant after reactivation: new token and generation. */
  event(w, DESK_V3_ACTIVATE, on, 2);
  lease_event(w->wire, w->generation, 1, 320, 200, 8);
  u32_pump();
  discard();
  w32_user_display_poll((uintptr_t)g, &p);
  CHECK(p.active && p.token == lease_token && p.token != l.token &&
        p.generation == lease_generation && p.width == 320);
  /* A grant for another logical mode is not this window's lease. */
  lease_event(w->wire, w->generation, 1, 640, 480, 16);
  u32_pump();
  w32_user_display_poll((uintptr_t)g, &p);
  CHECK(!p.active);
  lease_event(w->wire, w->generation, 1, 320, 200, 8);
  u32_pump();
  /* Visible clip: half-open screen rectangles minus windows above. */
  RECT r[8];
  DWORD n = 0;
  CHECK(w32_user_display_clip((uintptr_t)g, 0, &n) == 0 && n == 1);
  n = 8;
  CHECK(w32_user_display_clip((uintptr_t)g, r, &n) == 0 && n == 1 &&
        r[0].left == 0 && r[0].top == 0 && r[0].right == 320 &&
        r[0].bottom == 200);
  HWND cover = CreateWindowExA(0, "USER fixture", "cover",
                               WS_VISIBLE | WS_POPUP, 100, 50, 50, 50, 0, 0, 0,
                               0);
  CHECK(cover);
  ValidateRect(cover, 0);
  n = 2;
  CHECK(w32_user_display_clip((uintptr_t)g, r, &n) == SEAM_MORE && n == 4);
  n = 8;
  CHECK(w32_user_display_clip((uintptr_t)g, r, &n) == 0 && n == 4);
  long area = 0;
  for (UINT i = 0; i < n; i++) {
    RECT hole;
    CHECK(!IntersectRect(&hole, &r[i], &(RECT){100, 50, 150, 100}));
    area += (r[i].right - r[i].left) * (r[i].bottom - r[i].top);
  }
  CHECK(area == 320 * 200 - 50 * 50);
  {
    /* fx-q3fps4: an unchanged USER state republishes no display-cache slot
     * (Quake III's frames refreshed all 512 every call); a change still
     * republishes the slots it alters, and readers see the new tuple. */
    extern UINT u32_display_cache_writes;
    u32_display_cache();
    UINT before = u32_display_cache_writes;
    u32_display_cache();
    u32_display_cache();
    CHECK(u32_display_cache_writes == before);
    n = 8;
    CHECK(w32_user_display_clip((uintptr_t)g, r, &n) == 0 && n == 4);
    w32_user_display_poll((uintptr_t)g, &p);
    CHECK(p.active && p.width == 320);
    CHECK(SetWindowPos(cover, 0, 400, 300, 50, 50, SWP_NOZORDER | SWP_NOACTIVATE));
    CHECK(u32_display_cache_writes > before);
    n = 8;
    CHECK(w32_user_display_clip((uintptr_t)g, r, &n) == 0 && n == 1 && r[0].right == 320 && r[0].bottom == 200);
    before = u32_display_cache_writes;
    CHECK(SetWindowPos(cover, 0, 100, 50, 50, 50, SWP_NOZORDER | SWP_NOACTIVATE));
    CHECK(u32_display_cache_writes > before);
    n = 8;
    CHECK(w32_user_display_clip((uintptr_t)g, r, &n) == 0 && n == 4);
  }
  CHECK(w32_user_display_clip((uintptr_t)g, r, 0) == SEAM_INVALID);
  CHECK(w32_user_display_clip(0x7777, r, &n) == SEAM_NOCLIP && !n);
  /* A child window's list is clipped by its parent's client area. */
  HWND inner = CreateWindowExA(0, "USER fixture", "inner",
                               WS_CHILD | WS_VISIBLE, 300, 10, 40, 30, g, 0, 0,
                               0);
  CHECK(inner);
  ValidateRect(inner, 0);
  n = 8;
  CHECK(w32_user_display_clip((uintptr_t)inner, r, &n) == 0 && n == 1 &&
        r[0].left == 300 && r[0].right == 320 && r[0].top == 10 &&
        r[0].bottom == 40);
  w32_user_display_poll((uintptr_t)inner, &p);
  CHECK(!p.active);
  /* Worker reads complete while the GUI side holds the USER lock. */
  worker.hwnd = (uintptr_t)g;
  worker.done = 0;
  u32_lock();
  pthread_t thread;
  CHECK(!pthread_create(&thread, 0, poll_worker, 0));
  for (UINT i = 0; i < 5000 && !__atomic_load_n(&worker.done, __ATOMIC_ACQUIRE); i++)
    usleep(1000);
  CHECK(__atomic_load_n(&worker.done, __ATOMIC_ACQUIRE));
  u32_unlock(0);
  CHECK(!pthread_join(thread, 0));
  CHECK(worker.lease.active && worker.lease.token == lease_token &&
        worker.clip == 0 && worker.count == 4);
  /* Release: one LEASE(0) transaction, cached state cleared at once. */
  outgoing_count = 0;
  w32_user_display_release((uintptr_t)g);
  w32_user_display_poll((uintptr_t)g, &p);
  CHECK(!p.active && sent_count(DESK_V3_LEASE) == 1 &&
        !desk_get32(outgoing[0].data + 16));
  u32_pump();
  CHECK(DestroyWindow(cover) && DestroyWindow(g));
  CHECK(w32_user_display_clip((uintptr_t)g, r, &n) == SEAM_NOCLIP);
  printf("TRACE display seam: lease poll same-mode regrant deactivation clip "
         "lists child clip lock-free worker release\n");
}

/* fx-exitq3b: a thread terminated while its window procedure handles a
 * sent message. The worker runs on its own stack (a ucontext), receives the
 * sent message and is never resumed: the frame u32_sent published in its
 * thread record stays live while the kernel reclaims the stack (here the
 * pages become inaccessible). The old u32_sent kept that frame on the
 * worker's stack and both cleanups walked it there (SIGSEGV). */
static ucontext_t park_main_ctx, park_worker_ctx;
static unsigned park_thread, park_sender, park_state;
enum { PARK_STACK = 256 * 1024 };
static void park_dispatch(void) {
  if (park_state != 1)
    return;
  park_state = 2;
  CHECK(!swapcontext(&park_main_ctx, &park_worker_ctx));
}
static void park_worker(void) {
  ui_kernel_switch(park_thread);
  MSG m;
  PeekMessageA(&m, 0, 0, 0, QS_SENDMESSAGE << 16);
  CHECK(0); /* never resumed: terminated inside its window procedure */
}
static LRESULT W32API park_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  if (m == WM_USER + 70) {
    CHECK(InSendMessage());
    park_state = 3;
    ui_kernel_switch(park_sender);
    swapcontext(&park_worker_ctx, &park_main_ctx);
    CHECK(0);
  }
  return DefWindowProcA(h, m, wp, lp);
}
/* Returns the parked worker's stack; the caller revokes it. */
static void *park_in_send(unsigned thread, unsigned sender) {
  static int registered;
  if (!registered) {
    WNDCLASSA c = {.lpfnWndProc = park_proc, .lpszClassName = "fx-exitq3b park"};
    CHECK(RegisterClassA(&c));
    registered = 1;
  }
  ui_kernel_switch(thread);
  HWND w = CreateWindowExA(0, "fx-exitq3b park", "parked", 0, 0, 0, 10, 10, 0,
                           0, 0, 0);
  CHECK(w);
  ui_kernel_switch(sender);
  void *stack = mmap(0, PARK_STACK, PROT_READ | PROT_WRITE,
                     MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT, -1, 0);
  CHECK(stack != MAP_FAILED);
  CHECK(!getcontext(&park_worker_ctx));
  park_worker_ctx.uc_stack.ss_sp = stack;
  park_worker_ctx.uc_stack.ss_size = PARK_STACK;
  park_worker_ctx.uc_link = 0;
  makecontext(&park_worker_ctx, park_worker, 0);
  park_thread = thread;
  park_sender = sender;
  park_state = 1;
  ui_kernel_schedule(park_dispatch);
  uintptr_t result = 0;
  CHECK(!SendMessageTimeoutA(w, WM_USER + 70, 0, 0, 0, 3, &result));
  ui_kernel_schedule(0);
  CHECK(park_state == 3 && ui_kernel_current() == sender);
  return stack;
}
/* TerminateThread of a thread inside a sent message: the caller's USER
 * cleanup releases the victim's send frames without reading its stack. */
static void test_victim_send_frame(void) {
  ui_kernel_switch(1);
  DWORD victim = u32_tid();
  ui_kernel_switch(0);
  void *stack = park_in_send(1, 0);
  unsigned parked = allocations;
  CHECK(!mprotect(stack, PARK_STACK, PROT_NONE)); /* the kernel reclaimed it */
  w32_user_thread_cleanup(victim);
  CHECK(allocations < parked); /* the frame and the window were released */
  CHECK(!munmap(stack, PARK_STACK));
  printf("TRACE fx-exitq3b victim cleanup: send frame of a thread terminated in its "
         "window procedure released without touching its reclaimed stack\n");
}
#include "clip_wait_test.inc"
#include "frame_wait_test.inc"
BOOL W32API UserDllMain(void *, DWORD, void *);
/* fx-exitproc: ExitProcess has terminated the other threads (Microsoft,
 * ExitProcess remarks, steps 1-2) while modelled thread 2 held USER (a CD
 * Player worker inside ShowWindow) and a host thread, parked for good, held
 * the GDI, DirectDraw and OpenGL locks (a game's render thread inside a GL
 * call). DLL_PROCESS_DETACH on the exit thread, lpReserved non-NULL, runs
 * with no other thread able to run and must finish without waiting for
 * either: Windows XP lets the detaching thread into orphaned locks. The old
 * code spun on USER and futex-waited on GDI forever (the watchdog fails). */
extern void gdi_lock(void) __attribute__((weak));
extern void dd_lock(void) __attribute__((weak));
extern void dd_native_start(void) __attribute__((weak));
extern BOOL W32API GdiDllMain(void *, DWORD, void *) __attribute__((weak));
extern BOOL W32API DDrawDllMain(void *, DWORD, void *) __attribute__((weak));
#ifdef U32_TEST_GL
extern void gl_lock(void);
extern BOOL W32API GlDllMain(void *, DWORD, void *);
#endif
static volatile int dead_ready;
static void *dead_render_thread(void *unused) {
  (void)unused;
  gdi_lock();
  dd_lock();
#ifdef U32_TEST_GL
  gl_lock();
#endif
  __atomic_store_n(&dead_ready, 1, __ATOMIC_RELEASE);
  for (;;)
    pause(); /* terminated: never runs user code again */
  return 0;
}
static volatile int detach_done;
static void exit_watchdog(int sig) {
  (void)sig;
  static const char m[] = "FAIL DLL_PROCESS_DETACH waited for a lock held by a thread ExitProcess terminated\n";
  (void)!write(1, m, sizeof(m) - 1);
  _exit(1);
}
static void *exit_watchdog_thread(void *unused) {
  (void)unused;
  for (unsigned i = 0; i < 200 && !__atomic_load_n(&detach_done, __ATOMIC_ACQUIRE); i++)
    usleep(100000);
  if (!__atomic_load_n(&detach_done, __ATOMIC_ACQUIRE))
    exit_watchdog(0);
  return 0;
}
static UINT exit_spins;
static void exit_spin_guard(void) {
  if (++exit_spins > 64)
    exit_watchdog(0);
}
static void test_process_exit_detach(void) {
  if (!&host_exit_tid || !dd_native_start || !DDrawDllMain || !GdiDllMain) {
    CHECK(UserDllMain(0, 0, 0)); /* a build without the GDI/DirectDraw engine */
    return;
  }
  UINT current = ui_kernel_current();
  /* fx-exitq3b: thread 1 was terminated inside a sent message; its stack is
   * gone. The process-termination detach must not walk its send frames. */
  void *parked = park_in_send(1, current);
  CHECK(!mprotect(parked, PARK_STACK, PROT_NONE));
  /* A game's DirectDraw device runs the pacing worker until the exit. */
  UINT starts = pacing_starts;
  dd_native_start();
  CHECK(pacing_starts == starts + 1);
  ui_kernel_switch(2);
  u32_lock(); /* dies inside a USER call */
  ui_kernel_switch(current);
  pthread_t dead;
  CHECK(!pthread_create(&dead, 0, dead_render_thread, 0));
  while (!__atomic_load_n(&dead_ready, __ATOMIC_ACQUIRE))
    sched_yield();
  host_exit_tid = (uint32_t)syscall(SYS_gettid);
  pthread_t watchdog;
  CHECK(!pthread_create(&watchdog, 0, exit_watchdog_thread, 0));
  ui_kernel_schedule(exit_spin_guard);
  /* Reverse initialization order: the late-loaded DLLs first. */
  unsigned before = allocations;
#ifdef U32_TEST_GL
  CHECK(GlDllMain(0, 0, (void *)1));
#endif
  CHECK(DDrawDllMain(0, 0, (void *)1));
  CHECK(UserDllMain(0, 0, (void *)1));
  CHECK(GdiDllMain(0, 0, (void *)1));
  ui_kernel_schedule(0);
  __atomic_store_n(&detach_done, 1, __ATOMIC_RELEASE);
  CHECK(!pthread_join(watchdog, 0));
  CHECK(!exit_spins);
  /* fx-exitq3b: the termination detach freed nothing (Microsoft, DllMain:
   * the operating system reclaims the memory) and took no lock: thread 2
   * still owns USER. */
  CHECK(allocations == before);
  ui_kernel_switch(2);
  int unused = 0;
  u32_unlock(&unused);
  ui_kernel_switch(1);
  ui_kernel_schedule(exit_spin_guard);
  u32_lock();
  u32_unlock(&unused);
  ui_kernel_schedule(0);
  ui_kernel_switch(current);
  /* Only this fixture continues: FreeLibrary's detach (lpReserved NULL)
   * stands for the address space going away and reclaims USER. */
  CHECK(UserDllMain(0, 0, 0));
  CHECK(!munmap(parked, PARK_STACK));
  printf("TRACE fx-exitproc process detach: USER, GDI, DirectDraw%s locks of terminated threads "
         "never waited for, no state freed, no dead stack read, pacing worker not joined (starts=%u)\n",
#ifdef U32_TEST_GL
         " and OpenGL",
#else
         "",
#endif
         pacing_starts);
}
static UINT hook_hits;
/* fx-cdclose: a USER wait inside DLL_THREAD_DETACH (under the loader lock)
 * would spin here forever; fail the test after a bounded number of pauses. */
static UINT detach_spins;
static void detach_spin_guard(void) {
  if (++detach_spins > 64) {
    puts("FAIL DLL_THREAD_DETACH waited for USER held by another thread (loader-lock order inversion)");
    abort();
  }
}
static LRESULT W32API hook_count(int code, WPARAM wp, LPARAM lp) {
  hook_hits++;
  return CallNextHookEx(0, code, wp, lp);
}
extern HANDLE W32API SetWinEventHook(DWORD,DWORD,HINSTANCE,void (W32API *)(HANDLE,DWORD,HWND,LONG,LONG,DWORD,DWORD),DWORD,DWORD,DWORD);
extern BOOL W32API UnhookWinEvent(HANDLE);
extern BOOL W32API IsWinEventHookInstalled(DWORD);
extern void W32API NotifyWinEvent(DWORD,HWND,LONG,LONG);
static void W32API terminated_event(HANDLE hook,DWORD event,HWND window,LONG object,LONG child,DWORD tid,DWORD time) {
  (void)hook;(void)event;(void)window;(void)object;(void)child;(void)tid;(void)time;
  CHECK(0); /* The victim never pumped its queued event before termination. */
}
static void test_lifecycle(void) {
  MSG msg;
  /* Forced termination: the victim's windows, timers, hooks and clipboard
   * lock are released without running its procedures; a dependent owned by
   * the terminating thread is destroyed there with WM_DESTROY. */
  ui_kernel_switch(1);
  DWORD victim = u32_tid();
  HWND v = CreateWindowExA(0, "USER fixture", "victim",
                           WS_VISIBLE | WS_CAPTION, 10, 10, 50, 50, 0, 0, 0, 0);
  CHECK(v);
  ValidateRect(v, 0);
  CHECK(SetTimer(v, 9, 10, 0) == 9);
  CHECK(SetWindowsHookExA(3, hook_count, 0, victim));
  HANDLE event_hook=SetWinEventHook(0x8005,0x8005,0,terminated_event,4567,9876,0);
  CHECK(event_hook);
  uint32_t event[]={0x8005,0x1234,(DWORD)-4,7,9876,123,4567};
  u32_winevent_receive(event);
  CHECK(OpenClipboard(v));
  ui_kernel_switch(0);
  HWND dependent = CreateWindowExA(0, "USER fixture", "dependent",
                                   WS_VISIBLE | WS_CAPTION, 20, 20, 50, 50, v,
                                   0, 0, 0);
  CHECK(dependent && GetWindow(dependent, 4) == v);
  ValidateRect(dependent, 0);
  CHECK(!OpenClipboard(dependent));
  traces = 0;
  w32_user_thread_cleanup(victim);
  CHECK(!IsWindow(v) && !IsWindow(dependent));
  CHECK(trace_index(v, WM_DESTROY) == 9999 &&
        trace_index(v, WM_NCDESTROY) == 9999 &&
        trace_index(dependent, WM_DESTROY) <
            trace_index(dependent, WM_NCDESTROY));
  CHECK(OpenClipboard(0) && CloseClipboard());
  ui_kernel_switch(1);
  CHECK(!UnhookWinEvent(event_hook) && GetLastError()==6);
  ui_kernel_pause(20);
  CHECK(!PeekMessageA(&msg, 0, WM_TIMER, WM_TIMER, 1));
  HWND w1 = CreateWindowExA(0, "USER fixture", "exiting",
                            WS_VISIBLE | WS_CAPTION, 30, 30, 50, 50, 0, 0, 0,
                            0);
  CHECK(w1);
  ValidateRect(w1, 0);
  hook_hits = 0;
  CHECK(PostMessageA(w1, WM_USER + 60, 0, 0) &&
        PeekMessageA(&msg, w1, WM_USER + 60, WM_USER + 60, 1) && !hook_hits);
  /* fx-cdclose: DLL_THREAD_DETACH runs under the loader lock, and USER
   * callers take the loader lock (FastPebLock carries every w32srv
   * transaction). It must not wait for USER: here another thread holds USER
   * (as CD Player's window thread did inside ShowWindow's W32R_WINDOW_SET)
   * and the detach returns at once without touching the exiting thread. */
  ui_kernel_switch(2);
  u32_lock();
  ui_kernel_switch(1); /* the exiting thread, owner of w1 */
  detach_spins = 0;
  ui_kernel_schedule(detach_spin_guard);
  CHECK(UserDllMain(0, 3, 0));
  ui_kernel_schedule(0);
  CHECK(!detach_spins);
  ui_kernel_switch(2);
  int unused = 0;
  u32_unlock(&unused);
  ui_kernel_switch(1);
  CHECK(IsWindow(w1));
  /* Ordinary ExitThread: kernel32 releases the exiting thread's USER state
   * before the DLL detach notifications, outside the loader lock, and its
   * windows are destroyed on that thread, procedures included. */
  traces = 0;
  w32_user_thread_exit();
  CHECK(!IsWindow(w1) &&
        trace_index(w1, WM_DESTROY) < trace_index(w1, WM_NCDESTROY) &&
        trace_index(w1, WM_NCDESTROY) < 9999);
  /* A thread without USER state (here: already released) costs no service
   * transaction at thread exit, and DLL_THREAD_DETACH costs nothing. */
  ui_kernel_switch(2);
  w32_user_thread_exit();
  UINT before = exchanges;
  w32_user_thread_exit();
  CHECK(UserDllMain(0, 3, 0) && exchanges == before);
  ui_kernel_switch(0);
  /* Service identity teardown: the per-thread request removes a record the
   * process left behind; malformed requests are refused. */
  struct w32r_reply r;
  CHECK(u32_directory(W32R_WINDOW_ALLOC, 0, victim, 1, 0, "orphan", 0, 0, &r,
                      0, 0));
  HWND orphan = (HWND)(uintptr_t)r.key;
  struct w32r_window value;
  char title[1024];
  CHECK(u32_directory_window(orphan, &value, title) && value.tid == victim);
  CHECK(!u32_directory(W32R_USER_CLEANUP, (HWND)1, victim, 0, 0, "", 0, 0, &r,
                       0, 0) &&
        GetLastError() == 87);
  CHECK(u32_directory(W32R_USER_CLEANUP, 0, victim, 0, 0, "", 0, 0, &r, 0, 0));
  CHECK(!u32_directory_window(orphan, &value, title));
  enum_count = 0;
  CHECK(EnumWindows(enumerate, 0) && enum_count == 0);
  printf("TRACE lifecycle: forced thread cleanup without callbacks, live "
         "dependent WM_DESTROY, timers hooks clipboard released, thread detach "
         "destruction, service identity teardown\n");
}
static void contrast_notices(BOOL expected)
{
  MSG msg;
  for(unsigned thread=0;thread<3;thread++) {
    ui_kernel_switch(thread);
    unsigned colour=0,setting=0;
    for(unsigned n=0;n<128 && PeekMessageA(&msg,0,0,0,1);n++) {
      if(msg.message==21) { CHECK(msg.hwnd==windows[thread] && !msg.wParam && !msg.lParam); colour++; }
      if(msg.message==0x1a && msg.wParam==67) { CHECK(msg.hwnd==windows[thread] && !msg.lParam); setting++; }
      DispatchMessageA(&msg);
    }
    CHECK(colour==(unsigned)expected && setting==(unsigned)expected);
  }
  ui_kernel_switch(0);
}
static void test_high_contrast_file(void)
{
#ifndef U32_TEST_EXTERNAL_MODULES
  /* The desktop parses the committed profile and publishes its resident
   * snapshot. USER must never poll a settings file while retrieving it. */
  g23_files_enabled=1;
  strcpy(g23_config,"access_contrast=7f,High Contrast White\naccess_contrast=garbage\n");
  uint32_t flags=0x7e;unsigned scheme=0;
  CHECK(hc_settings(g23_config,(unsigned)strlen(g23_config),&flags,&scheme));
  struct ciuki_message wire;struct desk_packet packet;
  desk_v3_message(&wire,DESK_V3_CONTRAST,8,0,0,0);
  desk_put32(wire.data+16,flags);desk_put32(wire.data+20,scheme);
  CHECK(desk_parse(&wire,0,0,&packet));u32_event(&packet);
  UINT reads=message_file_requests;
  ui_kernel_pause(1000);
  struct { UINT cb; DWORD flags; char *scheme; } hc={sizeof(hc),0,0};
  CHECK(SystemParametersInfoA(66,sizeof(hc),&hc,0) && hc.flags==0x7f && !strcmp(hc.scheme,"High Contrast White"));
  CHECK(GetSysColor(5)==0xffffff && !GetSysColor(8));
  strcpy(g23_config,"access_contrast=7e,High Contrast White\n");
  CHECK(hc_settings(g23_config,(unsigned)strlen(g23_config),&flags,&scheme));
  desk_put32(wire.data+16,flags);desk_put32(wire.data+20,scheme);
  CHECK(desk_parse(&wire,0,0,&packet));u32_event(&packet);ui_kernel_pause(1000);
  CHECK(SystemParametersInfoA(66,sizeof(hc),&hc,0) && hc.flags==0x7e);
  CHECK(message_file_requests==reads);
  g23_files_enabled=0;
  /* Reset the scheme for the existing default-value assertions. */
  u32_contrast_load(0x7e,0,1);
  for(unsigned thread=0;thread<3;thread++) { ui_kernel_switch(thread); discard(); }
  ui_kernel_switch(0);
#endif
}
static void test_high_contrast(void)
{
  struct appearance saved; ap_default(&saved,0); saved.dpi=120;
  saved.item[AP_SCROLLBAR].size=19; /* restored after leaving High Contrast */
  char encoded[AP_HEX_BYTES+1]; ap_encode(&saved,encoded); u32_appearance_load(encoded);
  /* This server snapshot also wakes a program blocked on its desktop
   * channel; it does not depend on input or a file-polling timer. */
  for(unsigned thread=0;thread<3;thread++) { ui_kernel_switch(thread); discard(); }
  ui_kernel_switch(0);
  struct { UINT cb; DWORD flags; char *scheme; } hc={sizeof(hc),0,0};
  struct { UINT cb; DWORD flags; WCHAR *scheme; } wide={sizeof(wide),0,0};
  for(unsigned scheme=0;scheme<HC_COUNT;scheme++) {
    /* Source equality is checked separately by test_classic_schemes. */
    const uint32_t *expected=classic_schemes[hc_palettes[scheme].classic].colour;
    struct ciuki_message wire; struct desk_packet packet;
    desk_v3_message(&wire,DESK_V3_CONTRAST,8,0,0,0);
    desk_put32(wire.data+16,0x7f); desk_put32(wire.data+20,scheme);
    CHECK(desk_parse(&wire,0,0,&packet)); u32_event(&packet);
    contrast_notices(1);
    CHECK(SystemParametersInfoA(66,sizeof(hc),&hc,0) && hc.flags==0x7f && !strcmp(hc.scheme,hc_palettes[scheme].name));
    CHECK(SystemParametersInfoW(66,sizeof(wide),&wide,0) && wide.flags==0x7f && wide.scheme);
    for(unsigned j=0;j<=strlen(hc.scheme);j++) CHECK(wide.scheme[j]==(unsigned char)hc.scheme[j]);
    for(int c=0;c<29;c++) {
      uint32_t rgb=expected[c];
      CHECK(GetSysColor(c)==(((rgb&255)<<16)|(rgb&0xff00)|(rgb>>16)));
    }
    const struct classic_scheme *source=&classic_schemes[hc_palettes[scheme].classic];
    CHECK(GetSystemMetrics(2)==ap_scale(&saved,source->size[1]));
    CHECK(GetSystemMetrics(3)==ap_scale(&saved,source->size[7]));
    /* fx-syscolor round 2: SM_CYCAPTION = iCaptionHeight + SM_CYBORDER (Wine 10.0 sysparams.c). */
    CHECK(GetSystemMetrics(4)==ap_scale(&saved,source->size[2])+1);
    /* fx-syscolor round 4: SM_CXSIZE = iCaptionWidth, SM_CYSIZE = iCaptionHeight (Wine get_system_metrics). */
    CHECK(GetSystemMetrics(30)==ap_scale(&saved,source->size[8]) && GetSystemMetrics(31)==ap_scale(&saved,source->size[2]));
    CHECK(GetSystemMetrics(54)==ap_scale(&saved,source->size[10]));
    /* fx-syscolor round 3 (lead decision 3), Wine 10.0 sysparams.c: SM_CYMENU = iMenuHeight + 1,
     * SM_CYSMCAPTION = iSmCaptionHeight + 1, SM_CXSMSIZE = iSmCaptionWidth, SM_CYSMSIZE = iSmCaptionHeight. */
    CHECK(GetSystemMetrics(15)==ap_scale(&saved,source->size[4])+1 && GetSystemMetrics(55)==ap_scale(&saved,source->size[4]));
    CHECK(GetSystemMetrics(51)==ap_scale(&saved,source->size[3])+1);
    CHECK(GetSystemMetrics(52)==ap_scale(&saved,source->size[9]) && GetSystemMetrics(53)==ap_scale(&saved,source->size[3]));
    uint8_t metrics[340]={0}; w32_put32(metrics,sizeof(metrics));
    CHECK(SystemParametersInfoA(41,sizeof(metrics),metrics,0));
    CHECK(w32_u32(metrics+16)==(unsigned)ap_scale(&saved,source->size[8]));
    CHECK(w32_u32(metrics+84)==(unsigned)ap_scale(&saved,source->size[9]));
    CHECK(w32_u32(metrics+156)==(unsigned)ap_scale(&saved,source->size[4]));
    CHECK((int32_t)w32_u32(metrics+24)==-(int)((source->font[0].points*120+36)/72));
    CHECK(w32_u32(metrics+40)==(source->font[0].style&1 ? 700u : 400u));
    CHECK(!GetSysColor(-1) && !GetSysColor(29));
    CHECK(SystemParametersInfoW(67,sizeof(wide),&wide,0));
    struct { UINT cb; DWORD flags; char *scheme; } bad={sizeof(bad),0x7f,"Missing scheme"};
    CHECK(!SystemParametersInfoA(67,sizeof(bad),&bad,0) && GetLastError()==87);
    /* An unchanged snapshot and stale file cannot toggle it or notify twice. */
    u32_event(&packet); u32_contrast_load(0x7e,0,0); contrast_notices(0);
    CHECK(SystemParametersInfoA(66,sizeof(hc),&hc,0) && hc.flags==0x7f);
    packet.flags=0x7e; u32_event(&packet); contrast_notices(1);
    CHECK(SystemParametersInfoA(66,sizeof(hc),&hc,0) && hc.flags==0x7e);
    CHECK(GetSystemMetrics(2)==24); /* saved 19 px at 120 DPI */
  }
  u32_appearance_load("");
  /* Source metrics also apply without any saved G23 appearance record. */
  u32_contrast_load(0x7f,5,1);
  uint8_t icons[76]={0}; w32_put32(icons,sizeof(icons));
  CHECK(SystemParametersInfoA(45,sizeof(icons),icons,0));
  CHECK(w32_u32(icons+4)==75 && w32_u32(icons+8)==75);
  CHECK(GetSystemMetrics(2)==32 && GetSystemMetrics(4)==39);
  CHECK((int32_t)w32_u32(icons+16)==-23);
  u32_contrast_load(0x7e,0,1);
  puts("TRACE fx-hicontrast: 12 complete COLOR tables, ANSI/Unicode flag and name, top-level notifications, stale-file suppression");
}
static void test_g23_appearance(void) {
  ping_during_drive_hold();
  appearance_snapshot_ordering();
  struct appearance value; ap_default(&value,0); value.dpi=144;
  value.item[AP_SELECTED].colour=0x112233;
  char encoded[AP_HEX_BYTES+1]; ap_encode(&value,encoded); u32_appearance_load(encoded);
  BOOL colour_notice=0,metric_notice=0; MSG notice;
  for(unsigned i=0;i<64 && PeekMessageA(&notice,0,0,0,1);i++) {
    colour_notice|=notice.message==21; metric_notice|=notice.message==0x1a;
    DispatchMessageA(&notice);
  }
  CHECK(colour_notice && metric_notice);
  CHECK(GetSysColor(13)==0x332211);
  CHECK(GetSystemMetrics(2)==24 && GetSystemMetrics(4)==31 && GetSystemMetrics(38)==144);   /* iCaptionHeight 30 + 1 (fx-xprocwin round 6: ap_default's 20 at 144 DPI) */
  uint8_t ncm[340]={0}; w32_put32(ncm,340);
  CHECK(SystemParametersInfoA(41,340,ncm,0));
  CHECK(w32_u32(ncm+8)==24 && w32_u32(ncm+20)==30 && !strcmp((char *)ncm+52,"Inter"));
  CHECK((int32_t)w32_u32(ncm+280)==-18);
  BOOL enabled=0;
  CHECK(SystemParametersInfoA(38,0,&enabled,0) && enabled);
  CHECK(SystemParametersInfoA(74,0,&enabled,0) && enabled);
  CHECK(SystemParametersInfoA(0x1002,0,&enabled,0) && enabled);
  /* fx-deskmotion: SPI_GETANIMATION reads Effects' window animation (on by
   * default, AP_NO_WINDOW_ANIMATION off); cbSize must be 8. */
  uint8_t anim[8]={0}; w32_put32(anim,8);
  CHECK(SystemParametersInfoA(72,8,anim,0) && w32_u32(anim+4)==1);
  w32_put32(anim,12); CHECK(!SystemParametersInfoA(72,12,anim,0) && GetLastError()==87);
  /* fx-xprocwin round 5 (lead decision 1): the Effects and NONCLIENTMETRICS are the desktop's: a write goes to it
   * (DESK_APPEARANCE_SPI) and a refused one keeps the value. */
  spi_fixture_error=-1;
  CHECK(!SystemParametersInfoA(37,0,0,1) && GetLastError()==5);
  CHECK(SystemParametersInfoA(38,0,&enabled,0) && enabled);
  w32_put32(anim,8); w32_put32(anim+4,0); CHECK(!SystemParametersInfoA(73,8,anim,1));
  CHECK(SystemParametersInfoA(72,8,anim,0) && w32_u32(anim+4)==1);
  spi_fixture_error=0;
  w32_put32(ncm,339); CHECK(!SystemParametersInfoA(42,339,ncm,0) && GetLastError()==87);
#ifndef U32_TEST_EXTERNAL_MODULES
  /* The defect this round fixes: USER32 wrote its Win32 view of the record (the skin's 24-pixel band as Windows'
   * iCaptionHeight 20, its menus as 18, the faces folded) to desktop.cfg as the desktop's own record, for every
   * effect setter and for a SPI_SETNONCLIENTMETRICS that only wrote back what it had read. It writes no file now,
   * in the machine settings or a profile's own (fx-settings-save-2): the desktop saves its record itself. */
  g23_files_enabled=1; strcpy(g23_config,"keyboard=it\nfuture_key=kept\n");
  ap_encode(&value,snapshot_appearance); use_appearance_snapshot=1;
  UINT writes=spi_fixture_requests;
  CHECK(SystemParametersInfoA(37,0,0,1));
  CHECK(spi_fixture_requests==writes+1 && w32_u32(spi_fixture_last)==1 && w32_u32(spi_fixture_last+4)==37 &&
        w32_u32(spi_fixture_last+8)==AP_FULL_DRAG && !w32_u32(spi_fixture_last+12) && !w32_u32(spi_fixture_last+16));
  CHECK(SystemParametersInfoA(38,0,&enabled,0) && !enabled);   /* the desktop's record, in force when the call returns */
  /* fx-deskmotion: SPI_SETANIMATION is the inverted window-animation bit of the same record. */
  w32_put32(anim,8); w32_put32(anim+4,0); CHECK(SystemParametersInfoA(73,8,anim,1));
  CHECK(w32_u32(spi_fixture_last+4)==73 && w32_u32(spi_fixture_last+8)==AP_NO_WINDOW_ANIMATION &&
        w32_u32(spi_fixture_last+12)==AP_NO_WINDOW_ANIMATION);
  CHECK(SystemParametersInfoA(72,8,anim,0) && w32_u32(anim+4)==0);
  CHECK(SystemParametersInfoA(0x1002,0,&enabled,0) && enabled);   /* menus keep their own bit */
  w32_put32(anim+4,1); CHECK(SystemParametersInfoA(73,8,anim,1));
  CHECK(SystemParametersInfoA(72,8,anim,0) && w32_u32(anim+4)==1);
  CHECK(SystemParametersInfoA(75,0,0,0) && w32_u32(spi_fixture_last)==0 && w32_u32(spi_fixture_last+8)==AP_SMOOTH);
  CHECK(SystemParametersInfoA(74,0,&enabled,0) && !enabled);
  CHECK(SystemParametersInfoA(0x1003,0,(void *)0,3) && w32_u32(spi_fixture_last)==3 &&
        w32_u32(spi_fixture_last+8)==AP_MENU_ANIMATION && !w32_u32(spi_fixture_last+12));
  CHECK(SystemParametersInfoA(0x1002,0,&enabled,0) && !enabled);
  /* GetNonClientMetrics written back unchanged: nothing travels but the action and its flags. */
  w32_put32(ncm,340); CHECK(SystemParametersInfoA(41,340,ncm,0));
  CHECK(SystemParametersInfoA(42,340,ncm,1));
  CHECK(w32_u32(spi_fixture_last+4)==42 && !w32_u32(spi_fixture_last+8) && !w32_u32(spi_fixture_last+16) &&
        !w32_u32(spi_fixture_last+20));
  CHECK(GetSystemMetrics(2)==24 && GetSystemMetrics(4)==31);
  g23_profile="C:\\Windows\\Profiles\\Ciuki User";
  CHECK(SystemParametersInfoA(37,1,0,1) && SystemParametersInfoA(75,1,0,1) && SystemParametersInfoA(0x1003,0,(void *)1,1));
  g23_profile=0;
  CHECK(!strcmp(g23_config,"keyboard=it\nfuture_key=kept\n") && !g23_temporary);
  use_appearance_snapshot=0; g23_files_enabled=0;
#endif
  u32_appearance_load("");
  colour_notice=metric_notice=0;
  for(unsigned i=0;i<64 && PeekMessageA(&notice,0,0,0,1);i++) {
    colour_notice|=notice.message==21; metric_notice|=notice.message==0x1a;
    DispatchMessageA(&notice);
  }
  CHECK(colour_notice && metric_notice);
  w32_put32(ncm,340); CHECK(SystemParametersInfoA(41,340,ncm,0));
  CHECK(w32_u32(ncm+8)!=24); /* Rollback also drops cached scaled metrics. */
  puts("TRACE G23 shared palette, DPI metrics, NONCLIENTMETRICS fonts, Effects and failed-write rollback");
}
/* fx-syscolor: a scheme from the desktop answers all 29 COLOR_* indices of Windows 98
 * (COLOR_HOTLIGHT and the two caption gradients included), and GetSysColorBrush gives one
 * system-owned handle per index that follows every scheme change and survives DeleteObject
 * (Microsoft Learn, GetSysColorBrush). Top-level windows hear WM_SYSCOLORCHANGE and
 * WM_SETTINGCHANGE(SPI_SETNONCLIENTMETRICS). */
/* GDI's LOGBRUSH (w32/gdi32.h), which USER's headers do not declare. */
struct syscolor_brush { DWORD lbStyle, lbColor; uintptr_t lbHatch; };
static void syscolor_drain(BOOL *colour, BOOL *setting, WPARAM *action) {
  MSG notice; *colour=*setting=0;
  for(unsigned i=0;i<64 && PeekMessageA(&notice,0,0,0,1);i++) {
    if(notice.message==21) *colour=1;
    if(notice.message==0x1a) { *setting=1; *action=notice.wParam; CHECK(!notice.lParam); }
    DispatchMessageA(&notice);
  }
}
static void test_syscolor_scheme(void) {
  int(W32API *get_object)(DWORD,int,void *)=host_gdi_proc("GetObjectA");
  BOOL(W32API *delete_object)(DWORD)=host_gdi_proc("DeleteObject");
  CHECK(get_object && delete_object);
  BOOL colour=0,setting=0; WPARAM action=0;
  syscolor_drain(&colour,&setting,&action);
  static struct appearance first,second; char encoded[AP_HEX_BYTES+1];
  ap_default(&first,0); second=first;
  for(int k=0;k<29;k++) { ap_set_colour(&first,k,0x102030u+(uint32_t)k*0x010305u); ap_set_colour(&second,k,0xf0e0d0u-(uint32_t)k*0x030201u); }
  ap_encode(&first,encoded); u32_appearance_load(encoded);
  syscolor_drain(&colour,&setting,&action);
  CHECK(colour && setting && action==42);
  HBRUSH brushes[29];
  for(int k=0;k<29;k++) {
    uint32_t rgb=ap_colour(&first,k); DWORD ref=((rgb&255)<<16)|(rgb&0xff00)|(rgb>>16);
    CHECK(GetSysColor(k)==ref);
    brushes[k]=GetSysColorBrush(k); CHECK(brushes[k]);
    struct syscolor_brush lb; memset(&lb,0,sizeof(lb));
    CHECK(get_object(U32_PTR(brushes[k]),(int)sizeof(lb),&lb) && !lb.lbStyle && lb.lbColor==ref);
    CHECK(GetSysColorBrush(k)==brushes[k]);
    CHECK(delete_object(U32_PTR(brushes[k])));   /* "no harm occurs by calling DeleteObject" */
  }
  CHECK(!GetSysColorBrush(-1) && !GetSysColorBrush(29) && !GetSysColorBrush(30) && !GetSysColor(29));
  ap_encode(&second,encoded); u32_appearance_load(encoded);
  syscolor_drain(&colour,&setting,&action);
  CHECK(colour && setting);
  for(int k=0;k<29;k++) {
    uint32_t rgb=ap_colour(&second,k); DWORD ref=((rgb&255)<<16)|(rgb&0xff00)|(rgb>>16);
    struct syscolor_brush lb; memset(&lb,0,sizeof(lb));
    /* The kept handle has followed before the program asks for any brush again. */
    CHECK(get_object(U32_PTR(brushes[k]),(int)sizeof(lb),&lb) && lb.lbColor==ref);
    CHECK(GetSysColor(k)==ref && GetSysColorBrush(k)==brushes[k]);
  }
  struct syscolor_brush lb; memset(&lb,0,sizeof(lb));
  u32_appearance_load("");
  syscolor_drain(&colour,&setting,&action);
  CHECK(colour && setting);
  CHECK(GetSysColor(15)==0xc0c0c0 && GetSysColorBrush(15)==brushes[15]);
  CHECK(get_object(U32_PTR(brushes[15]),(int)sizeof(lb),&lb) && lb.lbColor==0xc0c0c0);
  /* fx-syscolor round 2: without a desktop record USER answers Windows 98's published
   * "Windows Standard" (classic_schemes_data.h scheme 0), not a private table:
   * 3D light 192 192 192, hot tracking 0 0 128, gradients 16 132 208 / 181 181 181. */
  CHECK(ap_name_equal(classic_schemes[0].name,"Windows Standard"));
  for(int k=0;k<29;k++) {
    uint32_t rgb=classic_schemes[0].colour[k];
    CHECK(GetSysColor(k)==(((rgb&255)<<16)|(rgb&0xff00)|(rgb>>16)));
  }
  CHECK(GetSysColor(22)==0xc0c0c0 && GetSysColor(26)==0x800000 && GetSysColor(27)==0xd08410 && GetSysColor(28)==0xb5b5b5);
  CHECK(get_object(U32_PTR(brushes[27]),(int)sizeof(lb),&lb) && lb.lbColor==0xd08410);
  /* fx-syscolor round 2 (lead decision 2): the record's title item is iCaptionHeight and SM_CYCAPTION
   * adds SM_CYBORDER, as Windows does (Wine 10.0 sysparams.c: ncm.iCaptionHeight + 1). Without a desktop:
   * SM_CYCAPTION 21, iCaptionHeight 20. The skin default (theme.c) sends 20, so it answers 21 as well;
   * a title size the user saved (24 or 30 here) answers that size + 1. */
  uint8_t ncm[340]={0}; w32_put32(ncm,340);
  CHECK(GetSystemMetrics(4)==21 && SystemParametersInfoA(41,340,ncm,0) && w32_u32(ncm+20)==20);
  /* fx-syscolor round 4 (lead decision 1): SM_CYSIZE is iCaptionHeight, SM_CXSIZE iCaptionWidth. */
  CHECK(GetSystemMetrics(31)==20 && GetSystemMetrics(30)==18 && w32_u32(ncm+16)==18);
  /* fx-syscolor round 3 (lead decision 3): without a desktop the menu and small-caption metrics are
   * Windows Standard's (iMenuHeight 18, iSmCaptionWidth/Height 15) with Wine's relations: SM_CYMENU 19,
   * SM_CYSMCAPTION 16, SM_CXSMSIZE 15, SM_CYSMSIZE 15; SPI_GETNONCLIENTMETRICS reports the same items. */
  CHECK(GetSystemMetrics(15)==19 && GetSystemMetrics(54)==18 && GetSystemMetrics(55)==18);
  CHECK(GetSystemMetrics(51)==16 && GetSystemMetrics(52)==15 && GetSystemMetrics(53)==15);
  CHECK(w32_u32(ncm+84)==15 && w32_u32(ncm+88)==15 && w32_u32(ncm+152)==18 && w32_u32(ncm+156)==18);
  static const uint8_t titles[]={20,24,30};
  for(unsigned i=0;i<sizeof(titles);i++) {
    struct appearance custom; ap_default(&custom,0);
    custom.item[AP_ACTIVE_TITLE].size=custom.item[AP_INACTIVE_TITLE].size=titles[i];
    ap_encode(&custom,encoded); u32_appearance_load(encoded); syscolor_drain(&colour,&setting,&action);
    w32_put32(ncm,340);
    CHECK(GetSystemMetrics(4)==titles[i]+1 && SystemParametersInfoA(41,340,ncm,0) && w32_u32(ncm+20)==titles[i]);
    CHECK(GetSystemMetrics(31)==titles[i] && GetSystemMetrics(30)==(int)w32_u32(ncm+16));
    /* ap_default: menu 18, small caption 18 x 18. */
    CHECK(GetSystemMetrics(15)==19 && GetSystemMetrics(55)==18 && w32_u32(ncm+156)==18);
    CHECK(GetSystemMetrics(51)==19 && GetSystemMetrics(52)==18 && GetSystemMetrics(53)==18);
    CHECK(w32_u32(ncm+84)==18 && w32_u32(ncm+88)==18);
  }
  u32_appearance_load(""); syscolor_drain(&colour,&setting,&action);
  CHECK(GetSystemMetrics(4)==21 && GetSystemMetrics(31)==20);
  puts("PASS fx-syscolor 29 COLOR_* indices from the scheme, Windows Standard without a desktop, SM_CYCAPTION = iCaptionHeight + 1, SM_CYSIZE = iCaptionHeight, SM_CYMENU/SM_CYSMCAPTION/SM_C?SMSIZE as Wine, one system brush per index follows every change and survives DeleteObject, notifications");
}
static void test_spi(void) {
  UINT timeout=0; BOOL active=1;
  CHECK(SystemParametersInfoA(14,0,&timeout,0) && timeout==600);
  CHECK(SystemParametersInfoA(15,120,0,1) && saver_policy.flags==1);
  CHECK(SystemParametersInfoA(14,0,&timeout,0) && timeout==120);
  CHECK(SystemParametersInfoA(16,0,&active,0) && !active);
  CHECK(SystemParametersInfoA(17,1,0,0) && SystemParametersInfoA(16,0,&active,0) && active);
  CHECK(!SystemParametersInfoA(14,0,0,0) && GetLastError()==87);
  CHECK(!SystemParametersInfoA(15,0x80000000u,0,0) && GetLastError()==87);
  CHECK(!SystemParametersInfoA(119,1,0,0) && GetLastError()==120);
  CHECK(SystemParametersInfoA(118,0,&active,0) && !active);
  DefWindowProcA(windows[0],WM_SYSCOMMAND,0xf141,0);
  CHECK(saver_policy.command==0xf140 && saver_policy.argument==-1);
  DefWindowProcA(windows[0],WM_SYSCOMMAND,0xf170,2);
  CHECK(saver_policy.command==0xf170 && saver_policy.argument==2);

  int mouse[3] = {0}, value = 0;
  CHECK(SystemParametersInfoA(3, 0, mouse, 0) && mouse[0] == 6 &&
        mouse[1] == 10 && mouse[2] == 1);
  int faster[3] = {4, 12, 2};
  CHECK(SystemParametersInfoA(4, 0, faster, 0) &&
        SystemParametersInfoA(3, 0, mouse, 0) && mouse[1] == 12);
  CHECK(shared_input[DESK_INPUT_MOUSE_THRESHOLD1-1]==4 && shared_input[DESK_INPUT_MOUSE_THRESHOLD2-1]==12 && shared_input[DESK_INPUT_MOUSE_ACCELERATION-1]==2);
  CHECK(saved_input[DESK_INPUT_MOUSE_THRESHOLD1-1]==6); /* no SPIF_UPDATEINIFILE */
  int invalid_mouse[3]={2,3,3};
  CHECK(!SystemParametersInfoA(4,0,invalid_mouse,1) && GetLastError()==87);
  CHECK(shared_input[DESK_INPUT_MOUSE_THRESHOLD2-1]==12);
  int defaults_mouse[3]={6,10,1};
  CHECK(SystemParametersInfoW(4,0,defaults_mouse,3) && SystemParametersInfoW(3,0,mouse,0));
  CHECK(!memcmp(mouse,defaults_mouse,sizeof(mouse)) && saved_input[DESK_INPUT_MOUSE_THRESHOLD2-1]==10);
  CHECK(SystemParametersInfoA(113,0,(void *)11,1) && SystemParametersInfoA(112,0,&value,0) && value==11);
  CHECK(saved_input[DESK_INPUT_MOUSE_SPEED-1]==11);
  CHECK(SystemParametersInfoA(113,0,(void *)10,1));
  puts("PASS fx-mouseaccel SPI shared atomic roundtrip, A/W, invalid input, persistence flags, independent speed");
  BOOL beep = 0;
  CHECK(SystemParametersInfoA(1, 0, &beep, 0) && beep);
  {
    /* G16 MessageBeep: the icon picks the desktop's system sound, queued without a reply. */
    static const struct { UINT type, event; } beeps[] = {
        {0x10, SOUND_ERROR},       {0x30, SOUND_ERROR},         {0x20, SOUND_QUESTION},
        {0x40, SOUND_INFORMATION}, {0, SOUND_INFORMATION},      {0xffffffffu, SOUND_INFORMATION}};
    UINT from = outgoing_count, seen = 0;
    for (UINT i = 0; i < sizeof(beeps) / sizeof(*beeps); i++)
      CHECK(MessageBeep(beeps[i].type));
    for (UINT i = from; i < outgoing_count; i++)
      if (outgoing[i].data[1] == DESK_V3_SOUND) {
        CHECK(desk_get32(outgoing[i].data + 16) == beeps[seen].event);
        seen++;
      }
    CHECK(seen == sizeof(beeps) / sizeof(*beeps));
  }
  CHECK(SystemParametersInfoA(2, 0, 0, 0) &&
        SystemParametersInfoA(1, 0, &beep, 0) && !beep);
  {
    UINT from = outgoing_count;
    CHECK(MessageBeep(0x10));   /* SPI_SETBEEP off: nothing is played, the call still succeeds */
    for (UINT i = from; i < outgoing_count; i++)
      CHECK(outgoing[i].data[1] != DESK_V3_SOUND);
  }
  CHECK(SystemParametersInfoA(13, 0, &value, 0) && value == 75);
  CHECK(SystemParametersInfoA(13, 90, 0, 0) &&
        SystemParametersInfoA(13, 0, &value, 0) && value == 90 &&
        GetSystemMetrics(38) == 90);
  CHECK(SystemParametersInfoA(29, 8, 0, 0) && GetSystemMetrics(36) == 8);
  CHECK(SystemParametersInfoA(33, 1, 0, 0) && GetSystemMetrics(23) == 1);
  CHECK(SystemParametersInfoA(33, 0, 0, 0) && !GetSystemMetrics(23));
  CHECK(SystemParametersInfoA(23,3,0,1));
  CHECK(SystemParametersInfoA(22,0,&value,0) && value==3 && saved_input[1]==3);
  CHECK(SystemParametersInfoA(11,0,0,0));
  CHECK(SystemParametersInfoA(10,0,&value,0) && value==0 && saved_input[2]==31);
  CHECK(SystemParametersInfoA(93,7,0,1));
  CHECK(SystemParametersInfoA(94,0,&value,0) && value==7 && saved_input[5]==7);
  CHECK(SystemParametersInfoA(105,0xffffffffu,0,1));
  CHECK(SystemParametersInfoA(104,0,&value,0) && (UINT)value==0xffffffffu && saved_input[6]==101);
  CHECK(SystemParametersInfoA(23,1,0,0));
  CHECK(SystemParametersInfoA(11,31,0,0));
  CHECK(SystemParametersInfoA(105,3,0,0));
  CHECK(SystemParametersInfoA(93,0,0,0));
  uint8_t dead_keys[256]={0};uint16_t composed;
  dead_keys[16]=128;
  CHECK(ToAsciiEx(0xdd,0x0d,dead_keys,&composed,0,0x04100410u)==-1 && composed=='^');
  dead_keys[16]=0;
  CHECK(ToAsciiEx('A',0x1e,dead_keys,&composed,0,0x04100410u)==1 && composed==0xe2);
  dead_keys[16]=128;CHECK(ToAsciiEx(0xdd,0x0d,dead_keys,&composed,0,0x04100410u)==-1);
  dead_keys[16]=0;CHECK(ToAsciiEx('X',0x2d,dead_keys,&composed,0,0x04100410u)==2 && composed==('^'|('x'<<8)));
  RECT work = {0, 0, 0, 0}, set = {0, 0, 640, 400};
  CHECK(SystemParametersInfoA(48, 0, &work, 0) && work.top == 24);   /* fx-startbar: below the 24 px top bar */
  CHECK(SystemParametersInfoA(47, 0, &set, 0) &&
        SystemParametersInfoA(48, 0, &work, 0) && work.bottom == 400);
  set.right = 5000;
  CHECK(!SystemParametersInfoA(47, 0, &set, 0) && GetLastError() == 87);
  CHECK(SystemParametersInfoA(113, 0, (void *)(uintptr_t)15, 0) &&
        SystemParametersInfoA(112, 0, &value, 0) && value == 15);
  CHECK(!SystemParametersInfoA(113, 0, (void *)(uintptr_t)21, 0));
  BOOL old = 1;
  CHECK(SystemParametersInfoA(97, 1, &old, 0) && !old);
  CHECK(SystemParametersInfoA(97, 0, &old, 0) && old);
  uint8_t ncm[340] = {0};
  w32_put32(ncm, 340);
  CHECK(SystemParametersInfoA(41, 340, ncm, 0));
  w32_put32(ncm + 20, 25);
  CHECK(SystemParametersInfoA(42, 340, ncm, 0));
  w32_fill(ncm + 4, 0, 336);
  CHECK(SystemParametersInfoA(41, 340, ncm, 0) && w32_u32(ncm + 20) == 25);
  UINT window = traces;
  CHECK(SystemParametersInfoA(105, 5, 0, 2));
  CHECK(SystemParametersInfoA(104, 0, &value, 0) && value == 5);
  MSG msg;
  for (UINT i = 0; i < 16 && PeekMessageA(&msg, 0, 0, 0, 1); i++)
    DispatchMessageA(&msg);
  BOOL notified = 0;
  for (UINT i = window; i < traces; i++)
    notified |= trace[i].h == windows[0] && trace[i].m == 0x1a &&
                trace[i].wp == 105;
  CHECK(notified);
  /* G25: the accessibility records and SM_SHOWSOUNDS. */
  uint8_t rec[48];
  w32_fill(rec, 0, sizeof(rec));
  w32_put32(rec, 8);
  CHECK(SystemParametersInfoA(58, 8, rec, 0) && w32_u32(rec + 4) == 0x1fe);   /* StickyKeys defaults: Flags 510 */
  w32_put32(rec + 4, 0x1ff | 0x01000000u);                                   /* the latched bit is state: ignored */
  CHECK(SystemParametersInfoA(59, 8, rec, 0));
  w32_put32(rec + 4, 0);
  CHECK(SystemParametersInfoA(58, 8, rec, 0) && w32_u32(rec + 4) == 0x1ff);
  CHECK(!SystemParametersInfoA(58, 12, rec, 0) && GetLastError() == 87);    /* uiParam must be the size */
  w32_put32(rec, 4);
  CHECK(!SystemParametersInfoA(58, 8, rec, 0) && GetLastError() == 87);     /* and so must cbSize */
  w32_put32(rec, 24);
  CHECK(SystemParametersInfoA(50, 24, rec, 0) && w32_u32(rec + 4) == 0x7e &&
        w32_u32(rec + 8) == 1000 && w32_u32(rec + 12) == 1000 &&
        w32_u32(rec + 16) == 500 && w32_u32(rec + 20) == 0);
  w32_put32(rec + 20, 700);                                                  /* BounceKeys needs the others zero */
  CHECK(!SystemParametersInfoA(51, 24, rec, 0) && GetLastError() == 87);
  w32_put32(rec + 8, 0); w32_put32(rec + 12, 0); w32_put32(rec + 16, 0);
  CHECK(SystemParametersInfoA(51, 24, rec, 0) && SystemParametersInfoA(50, 24, rec, 0) && w32_u32(rec + 20) == 700);
  w32_put32(rec + 20, 0);                                                    /* and zero bounce needs them all */
  CHECK(!SystemParametersInfoA(51, 24, rec, 0));
  w32_put32(rec + 8, 20001); w32_put32(rec + 12, 1); w32_put32(rec + 16, 1);
  CHECK(!SystemParametersInfoA(51, 24, rec, 0) && GetLastError() == 87);
  w32_put32(rec + 8, 2000); w32_put32(rec + 12, 300); w32_put32(rec + 16, 1400);
  CHECK(SystemParametersInfoA(51, 24, rec, 0));
  w32_put32(rec, 8);
  CHECK(SystemParametersInfoA(52, 8, rec, 0) && w32_u32(rec + 4) == 0x3e);
  w32_put32(rec + 4, 0x3f);
  CHECK(SystemParametersInfoA(53, 8, rec, 0) && SystemParametersInfoA(52, 8, rec, 0) && w32_u32(rec + 4) == 0x3f);
  w32_fill(rec, 0, sizeof(rec)); w32_put32(rec, 28);
  CHECK(SystemParametersInfoA(54, 28, rec, 0) && w32_u32(rec + 4) == 0x7e && w32_u32(rec + 8) == 80 &&
        w32_u32(rec + 12) == 3000 && w32_u32(rec + 16) == 8);
  w32_put32(rec + 8, 9);                                                     /* iMaxSpeed 10..360 */
  CHECK(!SystemParametersInfoA(55, 28, rec, 0) && GetLastError() == 87);
  w32_put32(rec + 8, 360); w32_put32(rec + 12, 999);
  CHECK(!SystemParametersInfoA(55, 28, rec, 0));                              /* iTimeToMaxSpeed 1000..5000 */
  w32_put32(rec + 12, 5000); w32_put32(rec + 4, 0xff | 0x80000000u);          /* MKF_MOUSEMODE is state */
  CHECK(SystemParametersInfoA(55, 28, rec, 0) && SystemParametersInfoA(54, 28, rec, 0) &&
        w32_u32(rec + 4) == 0xff && w32_u32(rec + 8) == 360 && w32_u32(rec + 12) == 5000);
  w32_put32(rec + 24, 1);                                                    /* reserved */
  CHECK(!SystemParametersInfoA(55, 28, rec, 0));
  w32_fill(rec, 0, sizeof(rec)); w32_put32(rec, 48);
  /* fx-bc-acc1 AC-3: SOUNDSENTRY is the desktop's record; full-screen text uses the border by default and
   * graphics the display (SSTF_BORDER 2, SSGF_DISPLAY 3). */
  CHECK(SystemParametersInfoA(64, 48, rec, 0) && w32_u32(rec + 4) == 2 && w32_u32(rec + 32) == 0 &&
        w32_u32(rec + 8) == 2 && w32_u32(rec + 20) == 3);
  w32_put32(rec + 4, 1); w32_put32(rec + 32, 4);                              /* a custom effect is not available */
  CHECK(!SystemParametersInfoA(65, 48, rec, 0) && GetLastError() == 87);
  w32_put32(rec + 32, 3); w32_put32(rec + 8, 1);                              /* SSTF_CHARS is not provided */
  CHECK(!SystemParametersInfoA(65, 48, rec, 0) && GetLastError() == 87);
  w32_put32(rec + 8, 2); w32_put32(rec + 40, 1);                              /* lpszWindowsEffectDLL is reserved */
  CHECK(!SystemParametersInfoA(65, 48, rec, 0) && GetLastError() == 87);
  w32_put32(rec + 40, 0); w32_put32(rec + 8, 3);
  CHECK(SystemParametersInfoA(65, 48, rec, 1) && SystemParametersInfoA(64, 48, rec, 0) &&
        w32_u32(rec + 4) == 3 && w32_u32(rec + 32) == 3 && w32_u32(rec + 8) == 3);
  CHECK(shared_input[DESK_INPUT_SENTRY-1] == 3 && saved_input[DESK_INPUT_SENTRY-1] == 3 &&
        saved_input[DESK_INPUT_SENTRY_EFFECT-1] == 3 && saved_input[DESK_INPUT_SENTRY_DOS-1] == 3);
  w32_put32(rec + 4, 0); w32_put32(rec + 32, 0); w32_put32(rec + 8, 2);        /* without SPIF_UPDATEINIFILE: not saved */
  CHECK(SystemParametersInfoA(65, 48, rec, 0) && shared_input[DESK_INPUT_SENTRY-1] == 2 &&
        saved_input[DESK_INPUT_SENTRY-1] == 3);
  char scheme[64] = "";
  struct { UINT cb; DWORD flags; char *scheme; } hc = {sizeof(hc), 0, scheme};   /* HIGHCONTRASTA */
  CHECK(SystemParametersInfoA(66, sizeof(hc), &hc, 0) && hc.flags == 0x7e &&
        !strcmp(hc.scheme, "High Contrast Black"));
  strcpy(scheme, "High Contrast White"); hc.scheme=scheme; hc.flags = 0x7f;
  CHECK(SystemParametersInfoA(67, sizeof(hc), &hc, 0));
  scheme[0] = 0; hc.flags = 0;
  CHECK(SystemParametersInfoA(66, sizeof(hc), &hc, 0) && hc.flags == 0x7f && !strcmp(hc.scheme, "High Contrast White"));
  hc.flags=0x7e; CHECK(SystemParametersInfoA(67,sizeof(hc),&hc,0));
  w32_fill(rec, 0, sizeof(rec)); w32_put32(rec, 12);
  CHECK(SystemParametersInfoA(60, 12, rec, 0) && w32_u32(rec + 4) == 0 && w32_u32(rec + 8) == 300000);
  w32_put32(rec + 4, 3); w32_put32(rec + 8, 600000);
  CHECK(SystemParametersInfoA(61, 12, rec, 0) && SystemParametersInfoA(60, 12, rec, 0) &&
        w32_u32(rec + 4) == 3 && w32_u32(rec + 8) == 600000);
  /* fx-bc-acc1 AC-6: SERIALKEYS (was ERROR_CALL_NOT_IMPLEMENTED). */
  struct { UINT cb; DWORD flags; char *active, *port; UINT baud, state, reserved; } sk = {.cb = sizeof(sk)};
  CHECK(!SystemParametersInfoA(62, 16, rec, 0) && GetLastError() == 87);
  CHECK(SystemParametersInfoA(62, sizeof(sk), &sk, 0) && sk.flags == 2 && !sk.active && !sk.port && sk.baud == 300 && !sk.state);
  char com2[] = "com2"; sk.active = com2; sk.flags = 1; sk.state = 2; sk.baud = 9600;
  CHECK(SystemParametersInfoA(63, sizeof(sk), &sk, 1));
  CHECK(saved_input[DESK_INPUT_SERIAL-1] == 3 && saved_input[DESK_INPUT_SERIAL_PORT-1] == 2 && saved_input[DESK_INPUT_SERIAL_BAUD-1] == 9600);
  sk.active = 0; sk.flags = 0; sk.baud = 0;
  CHECK(SystemParametersInfoA(62, sizeof(sk), &sk, 0) && sk.flags == 3 && sk.active && !strcmp(sk.active, "COM2") &&
        sk.baud == 9600 && sk.state == 2);
  { struct { UINT cb; DWORD flags; WCHAR *active, *port; UINT baud, state, reserved; } wide = {.cb = sizeof(wide)};
    CHECK(SystemParametersInfoW(62, sizeof(wide), &wide, 0) && wide.active && wide.active[0] == 'C' && wide.active[3] == '2' && !wide.active[4]); }
  char com5[] = "COM5"; sk.active = com5; sk.flags = 1;
  CHECK(!SystemParametersInfoA(63, sizeof(sk), &sk, 0) && GetLastError() == 87);
  sk.active = 0; sk.baud = 9601;
  CHECK(!SystemParametersInfoA(63, sizeof(sk), &sk, 0) && GetLastError() == 87);
  sk.baud = 300; sk.port = com2;                                               /* lpszPort is reserved */
  CHECK(!SystemParametersInfoA(63, sizeof(sk), &sk, 0) && GetLastError() == 87);
  sk.port = 0; sk.flags = 0; sk.state = 0;
  CHECK(SystemParametersInfoA(63, sizeof(sk), &sk, 1) && saved_input[DESK_INPUT_SERIAL-1] == 2);
  /* fx-bc-acc1 AC-3: ShowSounds is one system-wide flag (SM_SHOWSOUNDS for every program). */
  CHECK(!GetSystemMetrics(70));
  CHECK(SystemParametersInfoA(57, 1, 0, 0) && GetSystemMetrics(70) == 1 &&
        SystemParametersInfoA(56, 0, &old, 0) && old);
  CHECK(shared_input[DESK_INPUT_SHOW_SOUNDS-1] == 1 && !saved_input[DESK_INPUT_SHOW_SOUNDS-1]);
  shared_input[DESK_INPUT_SHOW_SOUNDS-1] = 0; u32_input_snapshot(shared_input);   /* another program switched it off */
  CHECK(!GetSystemMetrics(70) && SystemParametersInfoA(56, 0, &old, 0) && !old);
  CHECK(SystemParametersInfoA(57, 1, 0, 1) && saved_input[DESK_INPUT_SHOW_SOUNDS-1] == 1);
  CHECK(SystemParametersInfoA(57, 0, 0, 1) && !GetSystemMetrics(70) && !saved_input[DESK_INPUT_SHOW_SOUNDS-1]);
  CHECK(!SystemParametersInfoA(9999, 0, 0, 0) && GetLastError() == 120);
  printf("TRACE SystemParametersInfo setters: uiParam pvParam-value and "
         "structure conventions, metrics, SPIF_SENDCHANGE\n");
}

#define HOST_WEAK __attribute__((weak))
HOST_WEAK DWORD host_canvas(int, int, DWORD, DWORD *, uint32_t **);
HOST_WEAK void host_canvas_free(DWORD, DWORD);
HOST_WEAK DWORD host_mono(int, int, const uint8_t *);
HOST_WEAK DWORD host_color(int, int, const uint32_t *);
HOST_WEAK void host_gdi_delete(DWORD);
HOST_WEAK int host_bitmap(DWORD, int *, int *, int *, uint32_t *, int);
HOST_WEAK DWORD host_palette(DWORD, unsigned *);
HOST_WEAK BOOL host_animate(DWORD);
HOST_WEAK void host_gdi_exit(void);
struct seam_hooks {
  void (*deactivate)(void);
  void (*regrant)(void);
  void (*hold_user)(int);
  DWORD (*frames)(DWORD *, DWORD *, DWORD *);
  DWORD (*lease_token)(void);
  uintptr_t (*cover)(void);
  uint32_t (*pixel)(uintptr_t, int, int);
  void (*mode_prepare)(void);
  void (*alttab_leave)(int keep); /* fx-alttab: Alt+Tab, then its taskbar button */
  void (*alttab_back)(int keep);
};
static void seam_mode_prepare(void) {lease_retry_count=2;lease_retry_error=-110;lease_hold_ms=6200;}
HOST_WEAK void host_ddraw_seam(uintptr_t, const struct seam_hooks *);
HOST_WEAK void host_ddraw_hl(uintptr_t, const struct seam_hooks *, DWORD, DWORD, DWORD);
HOST_WEAK void host_ddraw_hl555(uintptr_t, const struct seam_hooks *);
HOST_WEAK void host_ddraw_native555(uintptr_t, const struct seam_hooks *, DWORD (*)(void));
HOST_WEAK void *host_ddraw_keep_exclusive(uintptr_t);
HOST_WEAK void host_ddraw_replace_destroyed(void *,uintptr_t);
HOST_WEAK void host_ddraw_alttab(uintptr_t, const struct seam_hooks *, int);
HOST_WEAK void host_ddraw_installer(uintptr_t,const struct seam_hooks *,DWORD (*)(void));
HOST_WEAK void host_ddraw_alttab_worms(uintptr_t, const struct seam_hooks *, RECT[3]);
#include "wormsplay_test.inc" /* fx-wormsplay */
#include "wormsmatch_test.inc" /* fx-wormsmatch */
#include "wormsmouse_test.inc" /* fx-wormsmouse */
static HWND dd_window, dd_cover;
/* fx-alttab: StarCraft's and Worms Armageddon's shape: the exclusive
 * window is a full-screen WS_POPUP that leases the mode itself. */
static HWND alttab_dd;
/* The lease window's content rectangle and mode; round 2 (Worms) also the
 * kernel's display mode while away (the desktop's) and back (the lease's). */
static RECT alttab_client = {0, 0, 320, 200};
static DWORD alttab_mode[3] = {320, 200, 8}, alttab_desktop[3];
#include "ddrawtop_test.inc" /* fx-ddrawtop */
static void seam_alttab_leave(int keep) {
  const struct ciuki_message *request = last_sent(DESK_V3_LEASE);
  CHECK(request && desk_get32(request->data + 16) == (1u | (keep ? DESK_V3_LEASE_KEEP_WINDOW : 0u)));
  alttab_active(alttab_dd);
  traces = 0;
  if (alttab_desktop[0])
    memcpy(display_override, alttab_desktop, sizeof(display_override));
  alttab_leave(alttab_dd, alttab_dd, alttab_client, alttab_mode[0], alttab_mode[1], alttab_mode[2], keep);
  alttab_check_leave(alttab_dd, keep);
}
static void seam_alttab_back(int keep) {
  traces = 0;
  if (alttab_desktop[0])
    memcpy(display_override, alttab_mode, sizeof(display_override));
  alttab_back(alttab_dd, alttab_dd, alttab_client, alttab_mode[0], alttab_mode[1], alttab_mode[2], keep);
  alttab_check_back(alttab_dd, keep);
}
static void seam_deactivate(void) {
  UINT off[2] = {0, 0};
  struct u32_window *w = u32_window(dd_window);
  event(w, DESK_V3_ACTIVATE, off, 2);
  lease_event(w->wire, w->generation, 3, 320, 200, 8);
  u32_pump();
  discard();
}
static void seam_regrant(void) {
  UINT on[2] = {1, 1};
  struct u32_window *w = u32_window(dd_window);
  traces = 0;
  event(w, DESK_V3_ACTIVATE, on, 2);
  lease_event(w->wire, w->generation, 1, 320, 200, 8);
  u32_pump();
  discard();
  /* Activation offers the foreground palette before the focus arrives. */
  CHECK(trace_index(dd_window, WM_QUERYNEWPALETTE) <
        trace_index(dd_window, WM_SETFOCUS));
}
static void seam_hold(int on) {
  if (on)
    u32_lock();
  else
    u32_unlock(0);
}
static DWORD seam_frames(DWORD *token, DWORD *generation, DWORD *refused) {
  *token = frame_token;
  *generation = frame_generation;
  *refused = __atomic_load_n(&frames_refused, __ATOMIC_SEQ_CST);
  return __atomic_load_n(&frames_seen, __ATOMIC_SEQ_CST);
}
static DWORD seam_token(void) { return lease_token; }
static DWORD seam_frame_address(void) { return frame_address; }
static uintptr_t seam_cover(void) {
  dd_cover = CreateWindowExA(0, "USER fixture", "cover", WS_VISIBLE | WS_POPUP,
                             100, 50, 50, 50, 0, 0, 0, 0);
  ValidateRect(dd_cover, 0);
  return (uintptr_t)dd_cover;
}
static uint32_t seam_pixel(uintptr_t h, int x, int y) {
  struct u32_window *w = u32_window((HWND)h);
  /* The DirectDraw seam uses a hidden window. Inspect its actual GDI
   * target; exposing that live image through desktop backing is forbidden. */
  const struct u32_surface *image=u32_display_target(w);
  CHECK(image && image->format==U32_SURFACE_XRGB8888);
  return w32_u32((uint8_t *)image->pixels + y * image->pitch + x * 4) &
         0xffffff;
}
/* 3x2 test image, top row first: red green blue / white black yellow. */
static const uint32_t rgb6[6] = {0xff0000, 0x00ff00, 0x0000ff,
                                 0xffffff, 0x000000, 0xffff00};
static void dib_header(uint8_t *b, int height, UINT bpp, UINT compression,
                       UINT colors) {
  memset(b, 0, 40);
  w32_put32(b, 40);
  w32_put32(b + 4, 3);
  w32_put32(b + 8, (DWORD)height);
  w32_put16(b + 12, 1);
  w32_put16(b + 14, bpp);
  w32_put32(b + 16, compression);
  w32_put32(b + 32, colors);
}
static void clipboard_bitmap(const uint8_t *dib, DWORD n,
                             const uint32_t *expected) {
  CHECK(OpenClipboard(windows[0]) && EmptyClipboard());
  HANDLE block = GlobalAlloc(2, n);
  memcpy(GlobalLock(block), dib, n);
  CHECK(SetClipboardData(CF_DIB, block) == block);
  HANDLE bitmap = GetClipboardData(CF_BITMAP);
  if (!expected) {
    CHECK(!bitmap && GetLastError() == 120);
  } else {
    int w = 0, h = 0, bpp = 0;
    uint32_t pixels[6];
    CHECK(bitmap && host_bitmap(U32_PTR(bitmap), &w, &h, &bpp, pixels, 6));
    CHECK(w == 3 && h == 2 && bpp == 32);
    for (UINT i = 0; i < 6; i++)
      if ((pixels[i] & 0xffffff) != expected[i]) {
        fprintf(stderr, "CF_BITMAP bpp=%u height=%d pixel %u: %06x != %06x\n",
                w32_u16(dib + 14), (int)w32_u32(dib + 8), i,
                pixels[i] & 0xffffff, expected[i]);
        CHECK(0);
      }
  }
  CHECK(CloseClipboard());
}
static void test_legacy_clipboard(void) {
  for (unsigned kind=0;kind<8;kind++) {
    struct legacy_fixture f=legacy_fixture(kind);
    if (kind>=6) fixture32(f.data+20,0); /* packed block supplies the bound */
    CHECK(OpenClipboard(windows[0]) && EmptyClipboard());
    HANDLE block=GlobalAlloc(2,f.bytes); CHECK(block);
    memcpy(GlobalLock(block),f.data,f.bytes); GlobalUnlock(block);
    CHECK(SetClipboardData(CF_DIB,block)==block && CloseClipboard());
    /* Win32 producer -> actual shared store -> native decoder -> canonical
     * native DIB encoder -> GDI through USER's CF_BITMAP reconstruction. */
    struct desk_clip_wire q={.op=DESK_CLIP_OPEN},r; void *packed=NULL;
    CHECK(!clip_request(&fixture_clip_store,999,&q,NULL,&r,&packed));
    q=(struct desk_clip_wire){.op=DESK_CLIP_GET,.format=8};
    CHECK(!clip_request(&fixture_clip_store,999,&q,NULL,&r,&packed));
    uint32_t *native=NULL; unsigned w,h;
    CHECK(r.bytes==f.bytes && !clip_dib_decode(packed,r.bytes,&native,&w,&h)); free(packed); packed=NULL;
    CHECK(w==f.width && h==f.height && !memcmp(native,f.rgb,w*h*4));
    void *encoded=NULL; uint32_t bytes;
    CHECK(!clip_dib_encode(native,w,w,h,&encoded,&bytes)); free(native);
    q=(struct desk_clip_wire){.op=DESK_CLIP_CLOSE};
    CHECK(!clip_request(&fixture_clip_store,999,&q,NULL,&r,&packed));
    CHECK(OpenClipboard(windows[0]));
    HANDLE bitmap=GetClipboardData(CF_BITMAP); int bw,bh,bpp; uint32_t pixels[21]={0};
    CHECK(bitmap && host_bitmap(U32_PTR(bitmap),&bw,&bh,&bpp,pixels,21));
    CHECK(bw==(int)w && bh==(int)h && bpp==32 && !memcmp(pixels,f.rgb,w*h*4));
    CHECK(EmptyClipboard());
    block=GlobalAlloc(2,bytes); CHECK(block); memcpy(GlobalLock(block),encoded,bytes); GlobalUnlock(block); free(encoded);
    CHECK(SetClipboardData(CF_DIB,block)==block);
    bitmap=GetClipboardData(CF_BITMAP);
    CHECK(bitmap && host_bitmap(U32_PTR(bitmap),&bw,&bh,&bpp,pixels,21) && !memcmp(pixels,f.rgb,w*h*4));
    CHECK(EmptyClipboard() && CloseClipboard());
    if (kind==1 || kind==2) {
      CHECK(OpenClipboard(windows[0]) && EmptyClipboard());
      block=GlobalAlloc(2,f.bytes-1); CHECK(block);
      memcpy(GlobalLock(block),f.data,f.bytes-1); GlobalUnlock(block);
      CHECK(SetClipboardData(CF_DIB,block)==block && !GetClipboardData(CF_BITMAP));
      CHECK(GetClipboardData(CF_DIB) && EmptyClipboard() && CloseClipboard());
    }
  }
  puts("TRACE fx-os-dib Win32 CORE/RLE4/RLE8 -> shared store -> native decoder/encoder -> GDI independent pixels");
}
#include "stwin32_test.inc"
static void test_cf_bitmap(void) {
  test_stwin32_bitmaps();
  uint8_t b[256];
  /* 32 bpp top-down BI_RGB. */
  dib_header(b, -2, 32, 0, 0);
  memcpy(b + 40, rgb6, 24);
  clipboard_bitmap(b, 64, rgb6);
  /* 24 bpp bottom-up, 12-byte padded rows (B, G, R). */
  dib_header(b, 2, 24, 0, 0);
  for (UINT row = 0; row < 2; row++)
    for (UINT x = 0; x < 3; x++) {
      uint32_t c = rgb6[(1 - row) * 3 + x];
      uint8_t *p = b + 40 + row * 12 + x * 3;
      p[0] = c & 255, p[1] = c >> 8 & 255, p[2] = c >> 16;
    }
  clipboard_bitmap(b, 64, rgb6);
  /* 16 bpp BI_RGB (5-5-5) bottom-up. */
  const uint16_t x555[6] = {0x7c00, 0x03e0, 0x001f, 0x7fff, 0, 0x7fe0};
  dib_header(b, 2, 16, 0, 0);
  for (UINT row = 0; row < 2; row++)
    for (UINT x = 0; x < 3; x++)
      w32_put16(b + 40 + row * 8 + x * 2, x555[(1 - row) * 3 + x]);
  clipboard_bitmap(b, 56, rgb6);
  /* 16 bpp BI_BITFIELDS (5-6-5) top-down, masks after the 40-byte header. */
  const uint16_t x565[6] = {0xf800, 0x07e0, 0x001f, 0xffff, 0, 0xffe0};
  dib_header(b, -2, 16, 3, 0);
  w32_put32(b + 40, 0xf800);
  w32_put32(b + 44, 0x07e0);
  w32_put32(b + 48, 0x001f);
  for (UINT i = 0; i < 6; i++)
    w32_put16(b + 52 + (i / 3) * 8 + (i % 3) * 2, x565[i]);
  clipboard_bitmap(b, 68, rgb6);
  /* 8 bpp bottom-up with a six-entry colour table (B, G, R, 0). */
  dib_header(b, 2, 8, 0, 6);
  for (UINT i = 0; i < 6; i++)
    w32_put32(b + 40 + i * 4, rgb6[i]);
  for (UINT row = 0; row < 2; row++)
    for (UINT x = 0; x < 3; x++)
      b[64 + row * 4 + x] = (uint8_t)((1 - row) * 3 + x);
  clipboard_bitmap(b, 72, rgb6);
  /* 4 bpp top-down, packed high nibble first. */
  dib_header(b, -2, 4, 0, 6);
  for (UINT i = 0; i < 6; i++)
    w32_put32(b + 40 + i * 4, rgb6[i]);
  memset(b + 64, 0, 8);
  b[64] = 0x01, b[65] = 0x20, b[68] = 0x34, b[69] = 0x50;
  clipboard_bitmap(b, 72, rgb6);
  /* 1 bpp bottom-up with a black/white table. */
  const uint32_t mono[6] = {0xffffff, 0, 0xffffff, 0, 0xffffff, 0};
  dib_header(b, 2, 1, 0, 2);
  w32_put32(b + 40, 0);
  w32_put32(b + 44, 0xffffff);
  memset(b + 48, 0, 8);
  b[48] = 0x40; /* bottom row: 0 1 0 */
  b[52] = 0xa0; /* top row: 1 0 1 */
  clipboard_bitmap(b, 56, mono);
  /* Truncated pixel data is refused, never read past the block. */
  dib_header(b, -2, 32, 0, 0);
  clipboard_bitmap(b, 60, 0);
  CHECK(OpenClipboard(windows[0]) && EmptyClipboard() && CloseClipboard());
  printf("TRACE CF_BITMAP from CF_DIB through gdi32: 32 24 16(555) "
         "16(565 bitfields) 8 4 1 bpp, both orientations, truncation\n");
}
static void icon_case(HICON icon, HBRUSH brush, UINT flags, DWORD background,
                      const uint32_t expected[4]) {
  DWORD dc = 0;
  uint32_t *bits = 0;
  DWORD canvas = host_canvas(32, 32, background, &dc, &bits);
  CHECK(canvas);
  CHECK(DrawIconEx((HDC)(uintptr_t)dc, 0, 0, icon, 0, 0, 0, brush, flags));
  /* Quadrants: top-left, top-right (mask 1), bottom-left, bottom-right. */
  const UINT at[4] = {2 * 32 + 2, 2 * 32 + 20, 20 * 32 + 2, 20 * 32 + 20};
  for (UINT i = 0; i < 4; i++)
    CHECK((bits[at[i]] & 0xffffff) == expected[i]);
  host_canvas_free(dc, canvas);
}
static void test_legacy_icon(void) {
  struct legacy_fixture f=legacy_fixture(0); fixture16(f.data+6,4);
  f.data[f.bytes+4]=0x40;
  HICON icon=u32_icon_from_resource(f.data,f.bytes+8,1,0); CHECK(icon);
  icon_case(icon,0,3,0x0000ff,(const uint32_t[]){0xff0000,0x00ffff,0x0000ff,0x00ff00});
  icon_case(icon,0,2,0x0000ff,(const uint32_t[]){0xff0000,0x00ff00,0x0000ff,0x00ff00});
  CHECK(DestroyIcon(icon));
  uint8_t cursor[100]={0}; fixture16(cursor,2); fixture16(cursor+2,1);
  memcpy(cursor+4,f.data,f.bytes+8);
  HCURSOR c=(HCURSOR)u32_icon_from_resource(cursor,f.bytes+12,0,0);
  CHECK(c && DestroyCursor(c));
  puts("TRACE fx-os-dib rectangular CORE icon DrawIconEx AND/XOR and cursor resource creation");
}
static void test_draw_icon(void) {
  uint32_t color[32 * 32];
  uint8_t mask[32 * 4];
  for (UINT i = 0; i < 32 * 32; i++)
    color[i] = i % 32 < 16 ? 0xff0000 : 0x00ff00;
  memset(mask, 0xff, 16 * 4);
  memset(mask + 16 * 4, 0, 16 * 4);
  DWORD cb = host_color(32, 32, color), mb = host_mono(32, 32, mask);
  CHECK(cb && mb);
  ICONINFO info = {1, 0, 0, (HANDLE)(uintptr_t)mb, (HANDLE)(uintptr_t)cb};
  HICON icon = CreateIconIndirect(&info);
  CHECK(icon);
  /* DI_NORMAL: destination AND mask, then XOR image (Microsoft DrawIconEx). */
  icon_case(icon, 0, 3, 0x0000ff,
            (const uint32_t[4]){0xff00ff, 0x00ffff, 0xff0000, 0x00ff00});
  /* DI_IMAGE alone copies the image; DI_MASK alone copies the mask
   * (1 = background colour white, 0 = text colour black). */
  icon_case(icon, 0, 2, 0x0000ff,
            (const uint32_t[4]){0xff0000, 0x00ff00, 0xff0000, 0x00ff00});
  icon_case(icon, 0, 1, 0x0000ff,
            (const uint32_t[4]){0xffffff, 0xffffff, 0, 0});
  /* hbrFlickerFreeDraw: background brush first (COLOR_WINDOW, white). */
  icon_case(icon, (HBRUSH)(uintptr_t)6, 3 | 8, 0x0000ff,
            (const uint32_t[4]){0x00ffff, 0xff00ff, 0xff0000, 0x00ff00});
  CHECK(!DrawIconEx(0, 0, 0, icon, 0, 0, 0, 0, 0) && GetLastError() == 87);
  CHECK(!DrawIconEx(0, 0, 0, icon, 0, 0, 0, 0, 0x13) && GetLastError() == 87);
  CHECK(!DrawIconEx(0, 0, 0, icon, -1, 0, 0, 0, 3) && GetLastError() == 87);
  CHECK(DestroyIcon(icon));
  host_gdi_delete(cb);
  host_gdi_delete(mb);
  printf("TRACE DrawIconEx DI_NORMAL DI_IMAGE DI_MASK flicker-free brush, "
         "flag validation\n");
}
/* g61w32r3 gate: CreateIconIndirect/CreateIcon accept a colour bitmap of any
 * size (Wine comctl32 tab.c test_removeimage and every ImageList make 16x16
 * icons); USER resamples to its 32x32 store. A 16x16 icon whose left half is
 * red/opaque and right half green/transparent must draw as the 32x32 one
 * of test_draw_icon does. It failed with ERROR_CALL_NOT_IMPLEMENTED (120)
 * for every size other than 32x32. */
static void test_draw_icon_small(void) {
  uint32_t color[16 * 16];
  uint8_t mask[16 * 2];
  for (UINT i = 0; i < 16 * 16; i++)
    color[i] = i % 16 < 8 ? 0xff0000 : 0x00ff00;
  memset(mask, 0, sizeof(mask));
  for (UINT y = 0; y < 8; y++)
    mask[y * 2] = mask[y * 2 + 1] = 0xff;
  DWORD cb = host_color(16, 16, color), mb = host_mono(16, 16, mask);
  CHECK(cb && mb);
  ICONINFO info = {1, 0, 0, (HANDLE)(uintptr_t)mb, (HANDLE)(uintptr_t)cb};
  SetLastError(0);
  HICON icon = CreateIconIndirect(&info);
  CHECK(icon && GetLastError() == 0);
  icon_case(icon, 0, 3, 0x0000ff,
            (const uint32_t[4]){0xff00ff, 0x00ffff, 0xff0000, 0x00ff00});
  CHECK(DestroyIcon(icon));
  /* A mask of another width is still refused, as is a missing colour image. */
  DWORD wide = host_mono(32, 16, (const uint8_t[16 * 4]){0});
  ICONINFO bad = {1, 0, 0, (HANDLE)(uintptr_t)wide, (HANDLE)(uintptr_t)cb};
  SetLastError(0);
  CHECK(!CreateIconIndirect(&bad) && GetLastError() == 120);
  /* A cursor hot spot must lie inside the colour bitmap's own size. */
  ICONINFO far_hot = {0, 16, 0, (HANDLE)(uintptr_t)mb, (HANDLE)(uintptr_t)cb};
  SetLastError(0);
  CHECK(!CreateIconIndirect(&far_hot) && GetLastError() == 120);
  host_gdi_delete(wide);
  host_gdi_delete(cb);
  host_gdi_delete(mb);
  printf("TRACE CreateIconIndirect 16x16 colour bitmap resampled to the 32x32 icon\n");
}
static BOOL take(UINT message, HWND source) {
  MSG m;
  BOOL found = 0;
  while (PeekMessageA(&m, 0, message, message, 1))
    found |= m.wParam == (WPARAM)source;
  return found;
}
static void test_palette(void) {
  HDC dc = GetDC(windows[0]);
  CHECK(dc);
  unsigned changed = 0;
  DWORD palette = host_palette(U32_PTR(dc), &changed);
  CHECK(palette);
  /* Delivered at the next USER entry, never from inside gdi32's lock. */
  CHECK(take(WM_PALETTEISCHANGING, windows[0]) &&
        take(WM_PALETTECHANGED, windows[0]));
  ui_kernel_switch(1);
  CHECK(take(WM_PALETTECHANGED, windows[0]));
  ui_kernel_switch(0);
  CHECK(host_animate(palette));
  MSG m;
  CHECK(PeekMessageA(&m, 0, WM_PALETTECHANGED, WM_PALETTECHANGED, 1));
  CHECK(ReleaseDC(windows[0], dc));
  host_gdi_delete(palette);
  discard();
  ui_kernel_switch(1);
  discard();
  ui_kernel_switch(0);
  printf("TRACE palette callbacks: WM_PALETTEISCHANGING WM_PALETTECHANGED to "
         "every top-level window, AnimatePalette\n");
}
extern int host_pixel_format(DWORD,int);
extern BOOL W32API w32_user_gl_target(DWORD,DWORD *);
extern BOOL W32API w32_user_gl_damage(DWORD);
#include "g5b_clipboard_test.h"
#ifndef U32_TEST_EXTERNAL_MODULES
/* fx-claude-w32ui: the WordPad/metafile bridge links only in the user32
 * fixture; the dialogs harness (external modules) has no WordPad objects. */
#include "metaview_test.h"
#endif
#ifdef U32_TEST_GL
/* fx-alttab round 2 (lead decision 2026-11-23): both kinds of full-screen
 * game in one case, through the production USER, gdi32, DirectDraw and
 * opengl32 of the integration line (fx-alttab with fx-wormsplay).
 * 1. Worms Armageddon: the WAGame WS_POPUP of the 1024x768x32 desktop, the
 *    exclusive level and SetDisplayMode(640, 480, 8), which sizes it to the
 *    mode at 0,0 (fx-wormsplay). Alt+Tab as the desktop sends it: the
 *    deactivation, the revoke (the kernel back at the desktop's mode), then
 *    CONFIGURE state 1: the window is iconic, its rectangle kept (no window
 *    of the desktop's size, no grey square: the desktop composes no iconic
 *    window, desktop v3_test.c alttab_minimises_full_screen). The taskbar
 *    button: the regrant, the activation and CONFIGURE state 0 at the
 *    rectangle the desktop kept: 0,0 640x480, the mode's, as Wine 10.0
 *    wined3d_swapchain_activate restores it. Restore and Flip present with
 *    the regranted token.
 * 2. Quake III: ChangeDisplaySettings(CDS_FULLSCREEN) 640x480 and its
 *    WS_POPUP GL window, Alt+Tab out (SIZE_MINIMIZED, the drawable's lease
 *    gone) and back (the next SwapBuffers presents with the new token). */
static void test_alttab_worms_q3(const struct seam_hooks *hooks) {
  CHECK(host_ddraw_alttab_worms);
  static const DWORD desktop[3] = {1024, 768, 32}, worms[3] = {640, 480, 8};
  memcpy(display_override, desktop, sizeof(display_override));
  alttab_dd = CreateWindowExA(WS_EX_TOPMOST, "USER fixture", "WAGame", WS_POPUP | WS_VISIBLE, 0, 0, 1024, 768, 0,
                              0, 0, 0);
  CHECK(alttab_dd);
  ValidateRect(alttab_dd, 0);
  alttab_client = (RECT){0, 0, 640, 480};
  memcpy(alttab_mode, worms, sizeof(alttab_mode));
  memcpy(alttab_desktop, desktop, sizeof(alttab_desktop));
  RECT r[3];
  host_ddraw_alttab_worms((uintptr_t)alttab_dd, hooks, r);
  printf("TRACE fx-alttab round 2 Worms window: after SetDisplayMode %ld,%ld-%ld,%ld, minimised %ld,%ld-%ld,%ld, "
         "restored %ld,%ld-%ld,%ld\n",
         (long)r[0].left, (long)r[0].top, (long)r[0].right, (long)r[0].bottom, (long)r[1].left, (long)r[1].top,
         (long)r[1].right, (long)r[1].bottom, (long)r[2].left, (long)r[2].top, (long)r[2].right, (long)r[2].bottom);
  for (UINT i = 0; i < 3; i++)
    CHECK(r[i].left == 0 && r[i].top == 0 && r[i].right == 640 && r[i].bottom == 480);
  CHECK(DestroyWindow(alttab_dd));
  discard();
  alttab_dd = 0;
  alttab_client = (RECT){0, 0, 320, 200};
  alttab_mode[0] = 320, alttab_mode[1] = 200, alttab_mode[2] = 8;
  memset(alttab_desktop, 0, sizeof(alttab_desktop));
  memset(display_override, 0, sizeof(display_override));
  alttab_q3();
  puts("PASS fx-alttab round 2 Worms + Quake III: the 1024x768 exclusive window sized 0,0 640x480 by SetDisplayMode, "
       "minimised by Alt+Tab with its rectangle kept, restored by its taskbar button at 0,0 640x480 with the lease "
       "regranted (Restore, Flip with the new token); the CDS_FULLSCREEN GL window minimised and restored, "
       "SwapBuffers with the regranted token");
}
#endif
static void test_production_gdi(void) {
  CHECK(host_gdi_proc && host_ddraw_seam);
  /* An old v1 table ends before the v2 tail. ASan guards its exact size. */
  _Alignas(struct u32_gdi) unsigned char v1[__builtin_offsetof(struct u32_gdi,window_pixel_format)];
  memcpy(v1,&test_gdi,sizeof(v1));
  const DWORD v1_version=1; /* test_gdi is v3 (q3exec4); this copy is a v1 table */
  memcpy(v1,&v1_version,sizeof(v1_version));
  u32_set_gdi((const struct u32_gdi *)v1);
  HDC v1_dc=GetDC(windows[0]);
  CHECK(v1_dc && ReleaseDC(windows[0],v1_dc));
  u32_set_gdi(&test_gdi);
  host_modules = 1;
  real_gdi = 1;
  u32_gdi = 0; /* resolve the production gdi32 through GetProcAddress */
  u32_gdi_ensure();
  CHECK(u32_gdi && u32_gdi != &test_gdi);
  /* The window procedure paints through the production engine. */
  struct u32_window *w = u32_window(windows[0]);
  CHECK(InvalidateRect(windows[0], 0, 1) && UpdateWindow(windows[0]));
  CHECK(w32_u32((uint8_t *)w->surface.pixels + 5 * w->surface.pitch + 5 * 4) ==
        0xc0c0c0);
  HDC first_dc=GetDC(windows[0]), simultaneous_dc=GetDC(windows[0]);
  CHECK(first_dc && simultaneous_dc);
  monitor_calls = 0; monitor_dc = first_dc; monitor_rect = (RECT){1, 1, 2, 2};
  CHECK(EnumDisplayMonitors(first_dc, &monitor_rect, monitor_callback, 1) && monitor_calls == 1);
  monitor_dc = 0;
  CHECK(!host_pixel_format(U32_PTR(first_dc),0));
  CHECK(host_pixel_format(U32_PTR(first_dc),1));
  CHECK(host_pixel_format(U32_PTR(simultaneous_dc),0)==1);
  CHECK(!host_pixel_format(U32_PTR(simultaneous_dc),2));
  CHECK(ReleaseDC(windows[0],first_dc) && ReleaseDC(windows[0],simultaneous_dc));
  first_dc=GetDC(windows[0]);
  CHECK(first_dc && host_pixel_format(U32_PTR(first_dc),0)==1);
  CHECK(!host_pixel_format(U32_PTR(first_dc),1));
  DWORD target[4]={0};
  CHECK(w32_user_gl_target(U32_PTR(first_dc),target)==1 && target[2]==U32_PTR(windows[0]));
  ui_kernel_switch(1);
  CHECK(w32_user_gl_target(U32_PTR(first_dc),target)==-1 && target[2]==U32_PTR(windows[0]));
  ui_kernel_switch(0);
  unsigned presents=sent_count(DESK_V3_PRESENT);
  CHECK(w32_user_gl_damage(U32_PTR(first_dc)) && sent_count(DESK_V3_PRESENT)==presents+1);
  reject_opcode=DESK_V3_PRESENT;
  CHECK(!w32_user_gl_damage(U32_PTR(first_dc)));
  CHECK(ReleaseDC(windows[0],first_dc));
  puts("TRACE window pixel format survives simultaneous and reacquired DCs");
  {
    /* fx-hlrun: ExcludeUpdateRgn keeps a DC from drawing where WM_PAINT
     * will repaint (the pending update region), on the production engine. */
    extern int W32API ExcludeUpdateRgn(HDC, HWND);
    ValidateRect(windows[0], 0);
    CHECK(InvalidateRect(windows[0], &(RECT){0, 0, 10, 10}, 0));
    HDC excluded = GetDC(windows[0]);
    CHECK(excluded && ExcludeUpdateRgn(excluded, windows[0]) > 1);
    RECT all;
    GetClientRect(windows[0], &all);
    CHECK(FillRect(excluded, &all, (HBRUSH)9 /* COLOR_WINDOWTEXT + 1 */));
    CHECK(ReleaseDC(windows[0], excluded));
    /* This window survived earlier leases. Its pending WM_PAINT keeps
     * shared pixels complete; clipping is observed in the live target. */
    const struct u32_surface *image=u32_display_target(w);
    CHECK(image && image->format==U32_SURFACE_XRGB8888);
    uint8_t *pixels = image->pixels;
    POINT origin = u32_origin(w), surface = u32_surface_origin(w);
    UINT x = (UINT)(origin.x - surface.x), y = (UINT)(origin.y - surface.y);
    CHECK(w32_u32(pixels + (y + 5) * image->pitch + (x + 5) * 4) == 0xc0c0c0);
    CHECK(w32_u32(pixels + (y + 15) * image->pitch + (x + 15) * 4) != 0xc0c0c0);
    CHECK(!ExcludeUpdateRgn(excluded, (HWND)(uintptr_t)0x7ff0) && GetLastError() == 1400);
    ValidateRect(windows[0], 0);
    puts("TRACE ExcludeUpdateRgn leaves the pending update region to WM_PAINT");
  }
  /* q3exec4 review: the production v3 tail empties a busy DC's visible
   * region (what USER does to the DCs of a window it hides). */
  CHECK(u32_gdi->version == 7 && u32_gdi->visible && u32_gdi->retarget && u32_gdi->touched &&
        u32_gdi->move && u32_gdi->copy);
  {
    /* fx-hlplay: Half-Life's software renderer (SciTech MGL's windowed DC,
     * Quake's vid_win.c windc) keeps its window DC for the whole session and
     * blits each frame from a DIB section. upd12a: the frames stayed in the
     * window surface (flush skipped every window with a DC held) and only
     * unrelated repaints reached the screen, ~2 frames a second. Now the
     * drawing thread publishes them after GDI releases its lock (Wine 10.0
     * windrv unlock_surface), the DC still held. */
    DWORD(W32API *compatible)(DWORD) = host_gdi_proc("CreateCompatibleDC");
    DWORD(W32API *section)(DWORD, const void *, UINT, void **, HANDLE, DWORD) =
        host_gdi_proc("CreateDIBSection");
    DWORD(W32API *select)(DWORD, DWORD) = host_gdi_proc("SelectObject");
    BOOL(W32API *blit)(DWORD, int, int, int, int, DWORD, int, int, DWORD) = host_gdi_proc("BitBlt");
    BOOL(W32API *delete_object)(DWORD) = host_gdi_proc("DeleteObject");
    BOOL(W32API *delete_dc)(DWORD) = host_gdi_proc("DeleteDC");
    CHECK(compatible && section && select && blit && delete_object && delete_dc);
    ValidateRect(windows[0], 0);
    u32_flush_now();
    HDC held = GetDC(windows[0]);
    DWORD memory = held ? compatible(U32_PTR(held)) : 0;
    CHECK(held && memory);
    struct { DWORD size; LONG width, height; uint16_t planes, bpp; DWORD compression, bytes;
             LONG xppm, yppm; DWORD used, important, masks[3]; } info = {
        40, 16, -12, 1, 16, 3 /* BI_BITFIELDS */, 0, 0, 0, 0, 0, {0xf800, 0x7e0, 0x1f}};
    void *bits = 0;
    DWORD frame = section(memory, &info, 0, &bits, 0, 0);
    CHECK(frame && bits);
    for (UINT k = 0; k < 16 * 12; k++)
      ((uint16_t *)bits)[k] = 0x07e0; /* green */
    DWORD old_bitmap = select(memory, frame);
    CHECK(old_bitmap);
    UINT damages = sent_count(DESK_DAMAGE), held_dcs = w->dcs;
    CHECK(held_dcs >= 1);
    ui_kernel_pause(20); /* one frame interval since the last publication */
    CHECK(blit(U32_PTR(held), 3, 4, 16, 12, memory, 0, 0, 0x00cc0020 /* SRCCOPY */));
    /* Published by the drawing thread, the DC still held. */
    CHECK(w->dcs == held_dcs && sent_count(DESK_DAMAGE) > damages);
    /* Paced like every other USER frame: a blit within 17 ms waits for the
     * next GDI call after the interval (or the thread's next idle point). */
    UINT paced = sent_count(DESK_DAMAGE);
    CHECK(blit(U32_PTR(held), 30, 4, 16, 12, memory, 0, 0, 0x00cc0020));
    CHECK(sent_count(DESK_DAMAGE) == paced);
    ui_kernel_pause(20);
    CHECK(blit(U32_PTR(held), 3, 4, 16, 12, memory, 0, 0, 0x00cc0020));
    CHECK(sent_count(DESK_DAMAGE) > paced);
    const struct ciuki_message *m = last_sent(DESK_DAMAGE);
    POINT origin = u32_origin(w), surface = u32_surface_origin(w);
    LONG ox = origin.x - surface.x, oy = origin.y - surface.y;
    CHECK(m && (LONG)desk_get32(m->data + 16) <= ox + 3 && (LONG)desk_get32(m->data + 20) <= oy + 4 &&
          (LONG)(desk_get32(m->data + 16) + desk_get32(m->data + 24)) >= ox + 19 &&
          (LONG)(desk_get32(m->data + 20) + desk_get32(m->data + 28)) >= oy + 16);
    CHECK((w32_u32((uint8_t *)w->surface.pixels + (oy + 5) * w->surface.pitch + (ox + 4) * 4) & 0xffffff) ==
          0x00ff00);
    /* Nothing drawn since: nothing more is published. */
    damages = sent_count(DESK_DAMAGE);
    u32_flush_now();
    CHECK(sent_count(DESK_DAMAGE) == damages);
    select(memory, old_bitmap);
    CHECK(delete_object(frame) && delete_dc(memory) && ReleaseDC(windows[0], held));
    CHECK(InvalidateRect(windows[0], 0, 1) && UpdateWindow(windows[0])); /* the window's own paint again */
    u32_flush_now(); /* observe the completed desktop snapshot after pacing */
    puts("TRACE fx-hlplay: a held window DC's blits reach the desktop without ReleaseDC");
  }
  HDC busy = GetDC(windows[0]);
  CHECK(busy && u32_gdi->visible(busy, 0, 0));
  /* fx-wormsauto: the production v4 tail binds a busy DC to a surface
   * (w32_gdi_bind_surface), as a resize of its window does. */
  CHECK(u32_gdi->retarget(busy, &u32_window(windows[0])->surface));
  CHECK(!u32_gdi->retarget((HDC)(uintptr_t)0x7ff0, &u32_window(windows[0])->surface));
  RECT corner = {0, 0, 40, 40};
  FillRect(busy, &corner, (HBRUSH)9 /* COLOR_WINDOWTEXT + 1 */);
  CHECK(ReleaseDC(windows[0], busy));
  CHECK(w32_u32((uint8_t *)w->surface.pixels + 5 * w->surface.pitch + 5 * 4) == 0xc0c0c0);
  /* G30: GetFreeSystemResources from the window table and the production gdi32 object table. */
  {
    UINT windows_used = 0;
    for (UINT i = 0; i < U32_WINDOWS; i++)
      if (u32_windows[i].handle)
        windows_used++;
    UINT user_free = (U32_WINDOWS - windows_used) * 100 / U32_WINDOWS;
    CHECK(GetFreeSystemResources(2) == user_free && user_free < 100);
    UINT gdi_before = GetFreeSystemResources(1);
    DWORD many_dc[40], many_bitmap[40];
    uint32_t *many_bits;
    for (UINT i = 0; i < 40; i++) {
      many_bitmap[i] = host_canvas(8, 8, 0, &many_dc[i], &many_bits);
      CHECK(many_bitmap[i]);
    }
    CHECK(GetFreeSystemResources(1) < gdi_before && GetFreeSystemResources(1) >= 97);
    for (UINT i = 0; i < 40; i++)
      host_canvas_free(many_dc[i], many_bitmap[i]);
    CHECK(GetFreeSystemResources(1) >= gdi_before - 1);
    UINT system = GetFreeSystemResources(0);
    CHECK(system == (GetFreeSystemResources(1) < GetFreeSystemResources(2) ? GetFreeSystemResources(1) : GetFreeSystemResources(2)));
    SetLastError(0);
    CHECK(GetFreeSystemResources(3) == 0 && GetLastError() == 87);
    puts("TRACE GetFreeSystemResources: USER and GDI table shares, system is the lower, selector 3 fails");
  }
  test_cf_bitmap();
  test_legacy_clipboard();
  test_g5b_handles();
#ifndef U32_TEST_EXTERNAL_MODULES
  test_metaview_bridge();
#endif
  test_draw_icon();
  test_draw_icon_small();
  test_legacy_icon();
  test_palette();
  dd_window = CreateWindowExA(0, "USER fixture", "dd", WS_POPUP,
                              0, 0, 320, 200, 0, 0, 0, 0);
  CHECK(dd_window);
  ValidateRect(dd_window, 0);
  const struct seam_hooks hooks = {seam_deactivate, seam_regrant,
                                   seam_hold,       seam_frames,
                                   seam_token,      seam_cover,
                                   seam_pixel, seam_mode_prepare,
                                   seam_alttab_leave, seam_alttab_back};
  host_ddraw_seam((uintptr_t)dd_window, &hooks);
  CHECK(!lease_retry_count && !lease_hold_ms);
  alttab_dd=CreateWindowExA(0,"USER fixture","DirectDraw installer model",WS_POPUP|WS_VISIBLE,0,0,640,480,0,0,0,0);
  CHECK(alttab_dd && host_ddraw_installer);
  ValidateRect(alttab_dd,0);
  alttab_client=(RECT){0,0,640,480};
  alttab_mode[0]=640; alttab_mode[1]=480; alttab_mode[2]=16;
  alttab_active(alttab_dd); /* the fixture desktop's activation notification */
  host_ddraw_installer((uintptr_t)alttab_dd,&hooks,seam_frame_address);
  CHECK(DestroyWindow(alttab_dd)); discard();
  alttab_active(dd_window);
  CHECK(ClipCursor(0));
  alttab_client=(RECT){0,0,320,200};
  alttab_mode[0]=320; alttab_mode[1]=200; alttab_mode[2]=8;
  {
    static const DWORD hl_modes[3][3] = {{640, 480, 16}, {800, 600, 16}, {800, 600, 32}};
    for (UINT i = 0; i < 3; i++) {
      HWND hl = CreateWindowExA(0, "USER fixture", "Half-Life", WS_POPUP, 0, 0,
                                hl_modes[i][0], hl_modes[i][1], 0, 0, 0, 0);
      CHECK(hl);
      ValidateRect(hl, 0);
      DWORD invalid = frames_invalid;
      host_ddraw_hl((uintptr_t)hl, &hooks, hl_modes[i][0], hl_modes[i][1], hl_modes[i][2]);
      CHECK(frames_invalid == invalid);
      CHECK(DestroyWindow(hl));
      discard();
    }
    if (host_ddraw_hl555) {
      HWND hl = CreateWindowExA(0, "USER fixture", "Half-Life", WS_POPUP, 0, 0, 640, 480, 0, 0, 0, 0);
      CHECK(hl);
      ValidateRect(hl, 0);
      host_ddraw_hl555((uintptr_t)hl, &hooks);
      CHECK(DestroyWindow(hl));
      discard();
    }
    if (host_ddraw_native555) {
      HWND hl = CreateWindowExA(0, "USER fixture", "Half-Life", WS_POPUP, 0, 0, 640, 480, 0, 0, 0, 0);
      CHECK(hl);
      ValidateRect(hl, 0);
      lease_555 = 1;
      host_ddraw_native555((uintptr_t)hl, &hooks, seam_frame_address);
      lease_555 = 0;
      CHECK(DestroyWindow(hl));
      discard();
    }
  }
  CHECK(IsWindowVisible(dd_window));
  CHECK(SetForegroundWindow(dd_window));
  extern BOOL W32API CiukiUserInputPointer(HWND,UINT);
  RECT clipped_cursor={0,0,32,32};CHECK(ClipCursor(&clipped_cursor));
  CHECK(CiukiUserInputPointer(dd_window,3) && u32_input_exclusive==dd_window);
  void *held_ddraw=host_ddraw_keep_exclusive((uintptr_t)dd_window);
  CHECK(DestroyWindow(dd_cover) && DestroyWindow(dd_window));
  CHECK(!u32_input_exclusive && !GetCapture());
  RECT released_clip;
  CHECK(GetClipCursor(&released_clip) && released_clip.left==0 && released_clip.top==0 &&
        released_clip.right==(LONG)u32_screen_w && released_clip.bottom==(LONG)u32_screen_h);
  HWND successor=CreateWindowExA(0,"USER fixture","next exclusive owner",WS_POPUP,
                                  0,0,640,480,0,0,0,0);
  CHECK(successor);host_ddraw_replace_destroyed(held_ddraw,(uintptr_t)successor);
  CHECK(DestroyWindow(successor));
  discard();
  if (host_ddraw_alttab) {
    for (int keep = 0; keep < 2; keep++) {
      alttab_dd = CreateWindowExA(WS_EX_TOPMOST, "USER fixture", "Starcraft", WS_POPUP | (keep ? WS_VISIBLE : 0),
                                  0, 0, 320, 200, 0, 0, 0, 0);
      CHECK(alttab_dd);
      ValidateRect(alttab_dd, 0);
      if (keep) CHECK(SetForegroundWindow(alttab_dd)); /* NOWINDOWCHANGES: the program shows it */
      host_ddraw_alttab((uintptr_t)alttab_dd, &hooks, keep);
      CHECK(DestroyWindow(alttab_dd));
      discard();
    }
    puts("PASS fx-alttab DirectDraw (StarCraft, Worms): exclusive lease without KEEP_WINDOW, Alt+Tab gives WM_ACTIVATE(WA_INACTIVE), WM_ACTIVATEAPP(FALSE), lost surfaces, then SIZE_MINIMIZED; the taskbar button restores and activates, Restore and Flip present with the regranted token; DDSCL_NOWINDOWCHANGES sends KEEP_WINDOW and the window stays");
  }
  test_wormsplay(); /* fx-wormsplay */
  test_wormsmatch(); /* fx-wormsmatch */
  test_wormsmouse(); /* fx-wormsmouse */
  test_ddrawtop(&hooks); /* fx-ddrawtop */
  test_ddrawtop_box(); /* fx-ddrawtop round 2 */
  test_ddrawtop_glfront(); /* fx-ddrawtop round 3 */
  test_ddrawtop_page(); /* fx-ddrawtop round 4 (review F1) */
  test_ddrawtop_round4(); /* fx-ddrawtop round 4 (review F4, F5, F6) */
  test_ddrawtop_popups(); /* fx-ddrawtop round 5 (review 2, N1) */
#ifdef U32_TEST_GL
  test_alttab_worms_q3(&hooks); /* fx-alttab round 2 */
#endif
  u32_set_gdi(&test_gdi);
  real_gdi = 0;
  host_modules = 0;
  host_gdi_exit();
}
#include "idle_test.inc"
#include "orbz_test.inc"
#include "imm_test.inc"
#ifndef U32_TEST_EXTERNAL_MODULES
#include "../shell/clients.inc"
#include "g18_test.inc"
#endif
#include "mdi_test.inc"
#include "winpos_test.inc"
#include "w98func2_test.inc"
#include "w32r4_test.inc"
#include "deactivate_test.inc"
#include "instfocus_test.inc"
#include "b4inst_test.inc" /* fx-b4inst */
#include "hlfinish_test.inc" /* fx-hlfinish */
#include "helppopup_test.inc" /* fx-hostred2c */
#include "msgboxindirect_test.inc" /* fx-pointprint c33 */
#include "bksp_test.inc" /* fx-bksp */
#include "modkeys_test.inc"
#include "xprocwin_test.inc" /* fx-xprocwin */
#include "wormsmouse_foreign_test.inc" /* fx-wormsmouse round 3 */
#include "hlnew_test.inc" /* fx-hlnew */
#include "w32resize_test.inc" /* fx-w32resize */
/* fx-exeicons: a captioned top-level window tells the desktop its icon
 * (DESK_V3_WINDOW_ICON, 32 then 16 px, one surface each): WM_SETICON, else
 * the class icon; WM_GETICON answers the WM_SETICON icons, ICON_SMALL2 the
 * small one or else the big one. A window without a caption sends none. */
static UINT window_icon_sends(UINT from, UINT size) {
  UINT n = 0;
  for (UINT i = from; i < outgoing_count; i++)
    if (outgoing[i].data[0] == DESK_V3_VERSION && outgoing[i].data[1] == DESK_V3_WINDOW_ICON &&
        outgoing[i].fd_count == 1 && desk_get32(outgoing[i].data + 16) == size)
      n++;
  return n;
}
static BOOL W32API message_window_enum(HWND h, LPARAM l) {
  CHECK(h != (HWND)l);
  return 1;
}
static void test_hidden_create(void) {
  HWND active = GetActiveWindow(), focus = GetFocus(), foreground = GetForegroundWindow();
  UINT before = outgoing_count;
  HWND hidden = CreateWindowExA(0, "USER fixture", "hidden create", WS_CAPTION | WS_THICKFRAME,
                                30, 30, 160, 120, 0, 0, 0, 0);
  CHECK(hidden && !IsWindowVisible(hidden));
  struct u32_window *w = u32_window(hidden);
  BOOL created = 0;
  for (UINT i = before; i < outgoing_count; i++) {
    const struct ciuki_message *m = &outgoing[i];
    if (desk_get32(m->data + 8) != w->wire) continue;
    CHECK(m->data[1] != DESK_V3_PLACE && m->data[1] != DESK_V3_ACTIVATE);
    if (m->data[1] == DESK_CREATE_WINDOW) {
      UINT n = desk_get32(m->data + 48);
      CHECK(m->length == 16 + 44 + n);
      CHECK(desk_get32(m->data + 52 + n) == DESK_V3_CREATE_STATE_VERSION);
      CHECK(desk_get32(m->data + 56 + n) == 2);
      created = 1;
    }
  }
  CHECK(created);
  ui_kernel_pause(100); u32_pump();
  CHECK(GetActiveWindow() == active && GetFocus() == focus && GetForegroundWindow() == foreground);
  UINT gain[2] = {1, 1};
  event(w, DESK_V3_ACTIVATE, gain, 2); discard();
  CHECK(GetActiveWindow() == active && GetFocus() == focus);
  before = outgoing_count;
  CHECK(!SetActiveWindow(hidden) && !SetForegroundWindow(hidden));
  CHECK(outgoing_count == before && !IsWindowVisible(hidden));
  CHECK(!ShowWindow(hidden, 5) && IsWindowVisible(hidden));
  event(w, DESK_V3_ACTIVATE, gain, 2); discard();
  CHECK(GetActiveWindow() == hidden && GetFocus() == hidden);
  CHECK(ShowWindow(hidden, 0) && !IsWindowVisible(hidden));
  CHECK(SetWindowPos(hidden, 0, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW));
  CHECK(IsWindowVisible(hidden));
  CHECK(DestroyWindow(hidden));

  before = outgoing_count;
  HWND message = CreateWindowExA(0, "USER fixture", "message only", WS_VISIBLE,
                                 0, 0, 10, 10, HWND_MESSAGE, 0, 0, 0);
  CHECK(message && GetParent(message) == HWND_MESSAGE && !IsWindowVisible(message));
  CHECK(!u32_window(message)->wire && outgoing_count == before);
  CHECK(EnumWindows(message_window_enum, (LPARAM)message));
  CHECK(FindWindowExA(HWND_MESSAGE, 0, "USER fixture", "message only") == message);
  traces = 0;
  CHECK(!SendMessageA(message, WM_USER + 100, 0, 0));
  CHECK(traces && trace[traces-1].h == message && trace[traces-1].m == WM_USER + 100);
  ShowWindow(message, 5);
  CHECK(SetWindowPos(message, 0, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_SHOWWINDOW));
  CHECK(!IsWindowVisible(message) && !u32_window(message)->wire);
  HWND nested = CreateWindowExA(0, "USER fixture", "nested message", WS_VISIBLE,
                                0, 0, 10, 10, message, 0, 0, 0);
  CHECK(nested && GetParent(nested) == message && !IsWindowVisible(nested));
  CHECK(!u32_window(nested)->wire && EnumWindows(message_window_enum, (LPARAM)nested));
  CHECK(!SetFocus(message) && !SetForegroundWindow(message));
  CHECK(PostMessageA(message, WM_USER + 22, 123, 0));
  MSG posted;
  CHECK(PeekMessageA(&posted, message, WM_USER + 22, WM_USER + 22, 1) && posted.wParam == 123);
  CHECK(PostMessageA((HWND)(uintptr_t)0xffff, WM_USER + 23, 0, 0));
  CHECK(!PeekMessageA(&posted, message, WM_USER + 23, WM_USER + 23, 1));
  discard();
  CHECK(DestroyWindow(message) && !IsWindow(nested));
  HWND reparent = CreateWindowExA(0, "USER fixture", "reparent message", 0,
                                  0, 0, 40, 40, 0, 0, 0, 0);
  CHECK(reparent && u32_window(reparent)->wire);
  SetParent(reparent, HWND_MESSAGE);
  CHECK(GetParent(reparent) == HWND_MESSAGE && !u32_window(reparent)->wire);
  CHECK(EnumWindows(message_window_enum, (LPARAM)reparent));
  CHECK(SetParent(reparent, 0) == HWND_MESSAGE && u32_window(reparent)->wire);
  CHECK(!IsWindowVisible(reparent) && DestroyWindow(reparent));
  puts("PASS fx-hiddencreate: atomic hidden create, delayed ShowWindow, SWP_SHOWWINDOW, message-only identity/enumeration/broadcast/dispatch");
}
/* fx-followups1: a comctl32 tooltip (tooltips_class32) fades in and out unless it has TTS_NOFADE (0x20,
 * Microsoft Learn "Tooltip Control Styles"): its v3 style carries DESK_V3_TIP, which the desktop fades
 * under the Effects setting; other pop-ups, windows with a caption and TTS_NOFADE tooltips do not. */
static void test_tooltip_fade_style(void) {
  WNDCLASSA tip = {.lpfnWndProc = DefWindowProcA, .lpszClassName = "tooltips_class32"};
  (void)RegisterClassA(&tip);   /* comctl32 registers it in a real process */
  HWND fading = CreateWindowExA(WS_EX_TOPMOST, "tooltips_class32", "", WS_POPUP | 0x02 /* TTS_NOPREFIX */, 0, 0, 80, 20, 0, 0, 0, 0);
  HWND nofade = CreateWindowExA(WS_EX_TOPMOST, "tooltips_class32", "", WS_POPUP | 0x02 | 0x20, 0, 0, 80, 20, 0, 0, 0, 0);
  HWND bordered = CreateWindowExA(WS_EX_TOPMOST, "tooltips_class32", "", WS_POPUP | WS_BORDER, 0, 0, 80, 20, 0, 0, 0, 0);
  HWND ordinary = CreateWindowExA(0, "USER fixture", "", WS_POPUP, 0, 0, 80, 20, 0, 0, 0, 0);
  HWND captioned = CreateWindowExA(0, "tooltips_class32", "", WS_CAPTION, 0, 0, 80, 20, 0, 0, 0, 0);
  CHECK(fading && nofade && bordered && ordinary && captioned);
  CHECK((u32_style(u32_window(fading)) & DESK_V3_TIP) && (u32_style(u32_window(fading)) & 3u) == DESK_V3_POPUP);
  CHECK((u32_style(u32_window(bordered)) & DESK_V3_TIP) && (u32_style(u32_window(bordered)) & DESK_V3_TOPMOST));
  CHECK(!(u32_style(u32_window(nofade)) & DESK_V3_TIP) && (u32_style(u32_window(nofade)) & 3u) == DESK_V3_POPUP);
  CHECK(!(u32_style(u32_window(ordinary)) & DESK_V3_TIP));
  /* The desktop must distinguish a serious system-modal error from an
   * ordinary topmost notification when an exclusive drawable is live. */
  struct u32_window *system_error=u32_window(ordinary);
  system_error->style|=DS_SYSMODAL;
  CHECK(!(u32_style(system_error)&DESK_V3_SYSTEM_MODAL));
  system_error->modal_prompt=1;
  CHECK(u32_style(system_error)&DESK_V3_SYSTEM_MODAL);
  system_error->style&=~DS_SYSMODAL;
  CHECK(!(u32_style(system_error)&DESK_V3_SYSTEM_MODAL));
  system_error->modal_prompt=0;
  puts("PASS fx-fglock USER: only DS_SYSMODAL dialogs carry the retained-lease error style");
  CHECK(!(u32_style(u32_window(captioned)) & DESK_V3_TIP) && (u32_style(u32_window(captioned)) & 3u) == DESK_V3_OVERLAPPED);
  CHECK(DestroyWindow(fading) && DestroyWindow(nofade) && DestroyWindow(bordered) && DestroyWindow(ordinary) && DestroyWindow(captioned));
  puts("PASS fx-followups1 tooltips_class32 carries DESK_V3_TIP (the desktop's fade) unless TTS_NOFADE; plain pop-ups and captioned windows do not");
}
static unsigned orbz_icon_ink;
static const char *orbz_icon_frame;
static void orbz_icon_capture(const struct ciuki_message *sent, BOOL after) {
  if (after || sent->data[1]!=DESK_V3_WINDOW_ICON || desk_get32(sent->data+16)!=16) return;
  orbz_icon_ink=0;
  for (unsigned i=0;i<HARNESS_SURFACES;i++) if (surfaces[i].fd==sent->fds[0]) {
    const uint32_t *pixels=surfaces[i].s.pixels;
    for (unsigned p=0;p<256;p++) if ((pixels[p]>>24) && (pixels[p]&0xffffffu)) orbz_icon_ink++;
    if (orbz_icon_frame) {
      char path[256];snprintf(path,sizeof(path),"build/host/win32/user32/orbz-%s-icon16.xrgb",orbz_icon_frame);
      FILE *f=fopen(path,"wb");CHECK(f && fwrite(pixels,4,256,f)==256 && !fclose(f));
    }
  }
}
static void test_window_icons(void) {
  desk_reply_hook=orbz_icon_capture;
  WNDCLASSA c = {.lpfnWndProc = DefWindowProcA, .lpszClassName = "fx-exeicons",
                 .hIcon = LoadIconA(0, (const char *)(uintptr_t)32515)};
  CHECK(c.hIcon && RegisterClassA(&c));
  orbz_icon_frame="class";
  UINT begin = outgoing_count;
  HWND h = CreateWindowExA(0, "fx-exeicons", "Icon", WS_CAPTION, 10, 10, 120, 80, 0, 0, 0, 0);
  CHECK(h && window_icon_sends(begin, 32) == 1 && window_icon_sends(begin, 16) == 1);
  CHECK(orbz_icon_ink>20); /* no small class icon: resample the large icon, never a black square */
  orbz_icon_frame=0;
  CHECK(!SendMessageA(h, 0x7f, 1, 0) && !SendMessageA(h, 0x7f, 0, 0));
  HICON other = LoadIconA(0, (const char *)(uintptr_t)32513);
  begin = outgoing_count;
  CHECK(!SendMessageA(h, 0x80, 1, (LPARAM)other));
  CHECK((HICON)SendMessageA(h, 0x7f, 1, 0) == other && (HICON)SendMessageA(h, 0x7f, 2, 0) == other);
  CHECK(window_icon_sends(begin, 32) == 1 && window_icon_sends(begin, 16) == 1);
  CHECK((HICON)SendMessageA(h, 0x80, 1, 0) == other);
  begin = outgoing_count;
  HWND bare = CreateWindowExA(0, "fx-exeicons", "Popup", WS_POPUP, 10, 10, 50, 50, 0, 0, 0, 0);
  CHECK(bare && !window_icon_sends(begin, 32) && !window_icon_sends(begin, 16));
  CHECK(DestroyWindow(bare) && DestroyWindow(h));
  WNDCLASSA empty={.lpfnWndProc=DefWindowProcA,.lpszClassName="orbz-no-icons"};
  CHECK(RegisterClassA(&empty));orbz_icon_ink=0;
  orbz_icon_frame="default";
  h=CreateWindowExA(0,empty.lpszClassName,"Default application icon",WS_CAPTION|WS_SYSMENU,
                    10,10,120,80,0,0,0,0);
  CHECK(h && orbz_icon_ink>20);CHECK(DestroyWindow(h));
  orbz_icon_frame=0;
  desk_reply_hook=0;
  discard();
}

#ifndef U32_TEST_EXTERNAL_MODULES
/* fx-ddraw8: Worms Armageddon (T23 upd12f, wa.exe+1F31 C0000094). DXMfc.dll
 * CSpriteList::Create -> 100246F0 loads the sprite sheet with
 * LoadImageA(0, path, IMAGE_BITMAP, 0, 0, LR_LOADFROMFILE|LR_CREATEDIBSECTION),
 * GetObjectA(h, 0x54 = sizeof(DIBSECTION), &ds), refuses bmBitsPixel != 8 and
 * copies bmHeight rows of bmWidth bytes from bmBits with stride bmWidthBytes
 * (bottom-up when bmHeight >= 0). A failure leaves the list empty and wa.exe
 * computes rand() % count. This replicates that acceptance on a 13x6 8-bpp
 * file whose palette repeats black (indices 0 and 5): the indices must stay
 * as stored (Wine 10.0 BITMAP_Load + matching_color_info). */
/* <w32/gdi32.h> DIBSECTION (the fixture's gdi32 objects use that layout). */
typedef struct {
  struct { int32_t bmType, bmWidth, bmHeight, bmWidthBytes; uint16_t bmPlanes, bmBitsPixel; void *bmBits; } dsBm;
  struct { uint32_t biSize; int32_t biWidth, biHeight; uint16_t biPlanes, biBitCount;
           uint32_t biCompression, biSizeImage; int32_t biXPelsPerMeter, biYPelsPerMeter;
           uint32_t biClrUsed, biClrImportant; } dsBmih;
  uint32_t dsBitfields[3];
  void *dshSection;
  uint32_t dsOffset;
} DIBSECTION;
static UINT dxmfc_sheet(HANDLE h, uint8_t *out, UINT cap) {
  int(W32API *object)(DWORD, int, void *) = host_gdi_proc("GetObjectA");
  DIBSECTION ds;
  memset(&ds, 0, sizeof(ds));
  if (!h || !object || object((DWORD)(uintptr_t)h, (int)sizeof(ds), &ds) != (int)sizeof(ds) ||
      ds.dsBm.bmBitsPixel != 8 || !ds.dsBm.bmBits)
    return 0;
  int32_t rows = ds.dsBm.bmHeight < 0 ? -ds.dsBm.bmHeight : ds.dsBm.bmHeight;
  int32_t stride = ds.dsBm.bmWidthBytes;
  const uint8_t *src = ds.dsBm.bmBits;
  if (ds.dsBm.bmHeight >= 0) { src += (rows - 1) * stride; stride = -stride; }
  if ((UINT)(ds.dsBm.bmWidth * rows) > cap) return 0;
  for (int32_t y = 0; y < rows; y++, src += stride)
    memcpy(out + y * ds.dsBm.bmWidth, src, (size_t)ds.dsBm.bmWidth);
  return (UINT)(ds.dsBm.bmWidth * rows);
}
extern HANDLE W32API CopyImage(HANDLE, UINT, int, int, UINT);
/* fx-ddraw8b: a pixel of a 24-bpp DIB section, RGB (bottom-up rows when
 * the height is positive). */
static DWORD section_rgb(const DIBSECTION *ds, int x, int y) {
  int32_t rows = ds->dsBm.bmHeight;
  const uint8_t *row = (const uint8_t *)ds->dsBm.bmBits +
      (size_t)(ds->dsBmih.biHeight < 0 ? y : rows - 1 - y) * (size_t)ds->dsBm.bmWidthBytes;
  const uint8_t *p = row + x * 3;
  return (DWORD)p[2] << 16 | (DWORD)p[1] << 8 | p[0];
}
/* fx-ddraw8b: LoadImage(IMAGE_BITMAP) with a requested size and
 * CopyImage(LR_CREATEDIBSECTION), against Wine 10.0 cursoricon.c
 * BITMAP_Load and CopyImage. */
static void test_bitmap_resample(const char *path, const uint8_t *expect8, int w8, int h8, UINT colors) {
  int(W32API *object)(DWORD, int, void *) = host_gdi_proc("GetObjectA");
  BOOL(W32API *delete_object)(DWORD) = host_gdi_proc("DeleteObject");
  CHECK(object && delete_object);
  DIBSECTION ds;
  uint8_t got[64 * 64];
  /* 1. CopyImage(LR_CREATEDIBSECTION) of the 8-bpp section: an exact DIB
   * section copy (same depth, colour table and indices). */
  HANDLE section = LoadImageA(0, path, 0, 0, 0, 0x2010);
  HANDLE copy = CopyImage(section, 0, 0, 0, 0x2000);
  CHECK(copy && copy != section && object((DWORD)(uintptr_t)copy, (int)sizeof(ds), &ds) == (int)sizeof(ds));
  CHECK(ds.dsBm.bmWidth == w8 && ds.dsBm.bmHeight == h8 && ds.dsBm.bmBitsPixel == 8 && ds.dsBm.bmBits &&
        ds.dsBmih.biClrUsed == colors);
  CHECK(dxmfc_sheet(copy, got, sizeof(got)) == (UINT)(w8 * h8) && !memcmp(got, expect8, (size_t)(w8 * h8)));
  /* 2. The same with a size: a 2x-stretched 8-bpp section (HALFTONE). */
  HANDLE big = CopyImage(section, 0, w8 * 2, h8 * 2, 0x2000);
  CHECK(big && object((DWORD)(uintptr_t)big, (int)sizeof(ds), &ds) == (int)sizeof(ds) &&
        ds.dsBm.bmWidth == w8 * 2 && ds.dsBm.bmHeight == h8 * 2 && ds.dsBm.bmBitsPixel == 8 &&
        ds.dsBmih.biClrUsed == colors);
  /* 3. A compatible bitmap source becomes a DIB section of its depth. */
  HANDLE compatible = LoadImageA(0, path, 0, 0, 0, 0x10);
  struct { int32_t type, width, height, pitch; uint16_t planes, bpp; void *bits; } bm;
  CHECK(compatible && object((DWORD)(uintptr_t)compatible, (int)sizeof(bm), &bm) == (int)sizeof(bm) && !bm.bits);
  HANDLE from_ddb = CopyImage(compatible, 0, 0, 0, 0x2000);
  CHECK(from_ddb && object((DWORD)(uintptr_t)from_ddb, (int)sizeof(ds), &ds) == (int)sizeof(ds) &&
        ds.dsBm.bmBits && ds.dsBm.bmBitsPixel == bm.bpp && ds.dsBm.bmWidth == w8 && ds.dsBm.bmHeight == h8);
  /* Without the flag the copy stays a compatible bitmap (unchanged path). */
  HANDLE plain = CopyImage(section, 0, 0, 0, 0);
  CHECK(plain && object((DWORD)(uintptr_t)plain, (int)sizeof(ds), &ds) == (int)sizeof(bm));
  /* 4. LR_COPYDELETEORG with LR_CREATEDIBSECTION deletes the source. */
  HANDLE moved = CopyImage(from_ddb, 0, 0, 0, 0x2008);
  CHECK(moved && object((DWORD)(uintptr_t)moved, (int)sizeof(ds), &ds) == (int)sizeof(ds));
  CHECK(!object((DWORD)(uintptr_t)from_ddb, (int)sizeof(ds), &ds));
  CHECK(!CopyImage(section, 0, -1, 0, 0x2000));
  CHECK(delete_object((DWORD)(uintptr_t)copy) && delete_object((DWORD)(uintptr_t)big) &&
        delete_object((DWORD)(uintptr_t)compatible) && delete_object((DWORD)(uintptr_t)plain) &&
        delete_object((DWORD)(uintptr_t)moved));
  /* 5. LoadImage with a size: an 8-bpp section of the requested size, the
   * file's colour table; a zero keeps the file's dimension. */
  HANDLE sized = LoadImageA(0, path, 0, w8 * 2, h8 * 3, 0x2010);
  CHECK(sized && object((DWORD)(uintptr_t)sized, (int)sizeof(ds), &ds) == (int)sizeof(ds) &&
        ds.dsBm.bmWidth == w8 * 2 && ds.dsBm.bmHeight == h8 * 3 && ds.dsBm.bmBitsPixel == 8 &&
        ds.dsBmih.biClrUsed == colors && ds.dsBmih.biHeight == h8 * 3);
  HANDLE wide = LoadImageA(0, path, 0, w8 * 2, 0, 0x2010);
  CHECK(wide && object((DWORD)(uintptr_t)wide, (int)sizeof(ds), &ds) == (int)sizeof(ds) &&
        ds.dsBm.bmWidth == w8 * 2 && ds.dsBm.bmHeight == h8);
  /* The file's own size is the unresampled path (indices as stored). */
  HANDLE same = LoadImageA(0, path, 0, w8, h8, 0x2010);
  CHECK(same && dxmfc_sheet(same, got, sizeof(got)) == (UINT)(w8 * h8) && !memcmp(got, expect8, (size_t)(w8 * h8)));
  CHECK(delete_object((DWORD)(uintptr_t)sized) && delete_object((DWORD)(uintptr_t)wide) &&
        delete_object((DWORD)(uintptr_t)same) && delete_object((DWORD)(uintptr_t)section));
  /* 6. A 24-bpp 4x2 file, left half red, right half blue, stretched to 8x4:
   * the corners keep their colours; without LR_CREATEDIBSECTION the result
   * is a compatible bitmap of the requested size. */
  static uint8_t rgb[14 + 40 + 12 * 2];
  memset(rgb, 0, sizeof(rgb));
  rgb[0] = 'B'; rgb[1] = 'M'; w32_put32(rgb + 2, sizeof(rgb)); w32_put32(rgb + 10, 54);
  w32_put32(rgb + 14, 40); w32_put32(rgb + 18, 4); w32_put32(rgb + 22, 2); rgb[26] = 1; rgb[28] = 24;
  for (int y = 0; y < 2; y++)
    for (int x = 0; x < 4; x++) {
      uint8_t *px = rgb + 54 + y * 12 + x * 3;
      px[0] = x < 2 ? 0 : 0xff; px[1] = 0; px[2] = x < 2 ? 0xff : 0; /* B,G,R */
    }
  bmp_fixture = rgb; bmp_fixture_bytes = sizeof(rgb);
  HANDLE stretched = LoadImageA(0, path, 0, 8, 4, 0x2010);
  CHECK(stretched && object((DWORD)(uintptr_t)stretched, (int)sizeof(ds), &ds) == (int)sizeof(ds) &&
        ds.dsBm.bmWidth == 8 && ds.dsBm.bmHeight == 4 && ds.dsBm.bmBitsPixel == 24);
  CHECK(section_rgb(&ds, 0, 0) == 0xff0000 && section_rgb(&ds, 0, 3) == 0xff0000 &&
        section_rgb(&ds, 7, 0) == 0x0000ff && section_rgb(&ds, 7, 3) == 0x0000ff);
  HANDLE ddb = LoadImageA(0, path, 0, 8, 4, 0x10);
  CHECK(ddb && object((DWORD)(uintptr_t)ddb, (int)sizeof(bm), &bm) == (int)sizeof(bm) &&
        bm.width == 8 && bm.height == 4 && !bm.bits);
  /* CopyImage of the 24-bpp section to 4x2 again (shrink, HALFTONE). */
  HANDLE shrunk = CopyImage(stretched, 0, 4, 2, 0x2000);
  CHECK(shrunk && object((DWORD)(uintptr_t)shrunk, (int)sizeof(ds), &ds) == (int)sizeof(ds) &&
        ds.dsBm.bmWidth == 4 && ds.dsBm.bmHeight == 2 && ds.dsBm.bmBitsPixel == 24 &&
        section_rgb(&ds, 0, 0) == 0xff0000 && section_rgb(&ds, 3, 1) == 0x0000ff);
  CHECK(delete_object((DWORD)(uintptr_t)stretched) && delete_object((DWORD)(uintptr_t)ddb) &&
        delete_object((DWORD)(uintptr_t)shrunk));
  printf("PASS fx-ddraw8b CopyImage(LR_CREATEDIBSECTION) DIB section copies (exact 8-bpp indices, stretched, from a "
         "compatible bitmap, LR_COPYDELETEORG) and LoadImage cx/cy resampling (section and compatible) as Wine 10.0\n");
}
static void test_bitmap_sections(void) {
  BOOL saved = host_modules;
  host_modules = 1;
  enum { W = 13, H = 6, PITCH = 16, COLORS = 8 };
  static uint8_t file[14 + 40 + COLORS * 4 + PITCH * H];
  memset(file, 0, sizeof(file));
  file[0] = 'B'; file[1] = 'M';
  w32_put32(file + 2, sizeof(file));
  w32_put32(file + 10, 14 + 40 + COLORS * 4);
  uint8_t *bi = file + 14;
  w32_put32(bi, 40); w32_put32(bi + 4, W); w32_put32(bi + 8, H);
  bi[12] = 1; bi[14] = 8; w32_put32(bi + 32, COLORS);
  static const DWORD table[COLORS] = {0x000000, 0xff0000, 0x00ff00, 0x0000ff,
                                      0xffffff, 0x000000, 0x808080, 0x102030};
  for (UINT i = 0; i < COLORS; i++) w32_put32(bi + 40 + i * 4, table[i]);
  uint8_t *pixels = bi + 40 + COLORS * 4, expect[W * H];
  for (UINT y = 0; y < H; y++)
    for (UINT x = 0; x < W; x++) {
      uint8_t v = (uint8_t)((x + 3 * y) % COLORS);
      pixels[(H - 1 - y) * PITCH + x] = v; /* bottom-up rows */
      expect[y * W + x] = v;
    }
  bmp_fixture = file; bmp_fixture_bytes = sizeof(file);
  const char *path = "Graphics\\Background Stuff\\stars.bmp";
  HANDLE section = LoadImageA(0, path, 0, 0, 0, 0x2010);
  uint8_t got[W * H];
  CHECK(section && dxmfc_sheet(section, got, sizeof(got)) == W * H && !memcmp(got, expect, sizeof(got)));
  int(W32API *object)(DWORD, int, void *) = host_gdi_proc("GetObjectA");
  DIBSECTION ds;
  CHECK(object && object((DWORD)(uintptr_t)section, (int)sizeof(ds), &ds) == (int)sizeof(ds) &&
        ds.dsBm.bmWidth == W && ds.dsBm.bmHeight == H && ds.dsBm.bmWidthBytes == PITCH &&
        ds.dsBmih.biHeight == H && ds.dsBmih.biBitCount == 8 && ds.dsBmih.biClrUsed == COLORS);
  /* The same request without LR_CREATEDIBSECTION is the compatible bitmap
   * (no bits pointer, the screen's format), which DXMfc refuses. */
  HANDLE compatible = LoadImageA(0, path, 0, 0, 0, 0x10);
  CHECK(compatible && !dxmfc_sheet(compatible, got, sizeof(got)));
  /* SetDIBits between DIBs with the same colour table keeps index 5 (a
   * second black); a nearest-colour encoder would rewrite it to 0. */
  int(W32API *set_bits)(DWORD, DWORD, UINT, UINT, const void *, const void *, UINT) =
      host_gdi_proc("SetDIBits");
  memset(ds.dsBm.bmBits, 0, PITCH * H);
  CHECK(set_bits && set_bits(0, (DWORD)(uintptr_t)section, 0, H, pixels, bi, 0) == H);
  CHECK(dxmfc_sheet(section, got, sizeof(got)) == W * H && !memcmp(got, expect, sizeof(got)));
  BOOL(W32API *delete_object)(DWORD) = host_gdi_proc("DeleteObject");
  CHECK(delete_object && delete_object((DWORD)(uintptr_t)section) &&
        delete_object((DWORD)(uintptr_t)compatible));
  /* Private payload (never committed): the game's own sheet, extracted from
   * the owner's CD (data1.cab, "Program Executable Files\\graphics\\
   * Background Stuff\\stars.bmp"), when CIUKI_WORMS_STARS_BMP names it. */
  const char *real = getenv("CIUKI_WORMS_STARS_BMP");
  FILE *f = real ? fopen(real, "rb") : 0;
  if (f) {
    static uint8_t data[1u << 20];
    size_t n = fread(data, 1, sizeof(data), f);
    fclose(f);
    bmp_fixture = data; bmp_fixture_bytes = (DWORD)n;
    static uint8_t sheet[1u << 20];
    HANDLE stars = LoadImageA(0, path, 0, 0, 0, 0x2010);
    UINT pixels_read = dxmfc_sheet(stars, sheet, sizeof(sheet));
    CHECK(stars && pixels_read && object((DWORD)(uintptr_t)stars, (int)sizeof(ds), &ds) == (int)sizeof(ds));
    printf("TRACE fx-ddraw8 real stars.bmp: %ux%u bpp=%u pixels=%u (DXMfc sheet accepted)\n",
           (unsigned)ds.dsBm.bmWidth, (unsigned)ds.dsBm.bmHeight, (unsigned)ds.dsBm.bmBitsPixel, pixels_read);
    CHECK(delete_object((DWORD)(uintptr_t)stars));
  }
  bmp_fixture = file; bmp_fixture_bytes = sizeof(file);
  test_bitmap_resample(path, expect, W, H, COLORS);
  bmp_fixture = 0;
  host_modules = saved;
  printf("PASS fx-ddraw8 LoadImage(LR_LOADFROMFILE|LR_CREATEDIBSECTION): 8-bpp DIB section, DXMfc sprite-sheet acceptance, indices kept\n");
}
/* fx-followups1: LoadImage(LR_LOADTRANSPARENT | LR_LOADMAP3DCOLORS) against
 * Wine 10.0 dlls/user32/cursoricon.c DIB_FixColorsToLoadflags/BITMAP_Load.
 * The colour table of the resulting 8/4/1-bpp DIB section is read back. */
static UINT bmp_paletted(uint8_t *file, UINT cap, UINT bpp, UINT colors, UINT used,
                         const DWORD *table, uint8_t first, UINT core) {
  UINT head = core ? 12 : 40, entry = core ? 3 : 4;
  UINT w = 8, h = 2, pitch = ((w * bpp + 31) / 32) * 4;
  UINT off = 14 + head + colors * entry, total = off + pitch * h;
  CHECK(total <= cap);
  memset(file, 0, total);
  file[0] = 'B'; file[1] = 'M';
  w32_put32(file + 2, total); w32_put32(file + 10, off);
  uint8_t *bi = file + 14;
  w32_put32(bi, head);
  if (core) {
    w32_put16(bi + 4, w); w32_put16(bi + 6, h); w32_put16(bi + 8, 1); w32_put16(bi + 10, bpp);
  } else {
    w32_put32(bi + 4, w); w32_put32(bi + 8, h); bi[12] = 1; bi[14] = (uint8_t)bpp;
    w32_put32(bi + 32, used);
  }
  for (UINT i = 0; i < colors; i++) {
    uint8_t *e = bi + head + i * entry;
    e[0] = (uint8_t)table[i]; e[1] = (uint8_t)(table[i] >> 8); e[2] = (uint8_t)(table[i] >> 16);
  }
  file[off] = first; /* the "first pixel" Wine reads at the end of the table */
  return total;
}
/* Table entries as 0xRRGGBB, read from the section selected into a DC. */
static void section_table(HANDLE section, DWORD *out, UINT count) {
  DWORD(W32API *compatible)(DWORD) = host_gdi_proc("CreateCompatibleDC");
  DWORD(W32API *select)(DWORD, DWORD) = host_gdi_proc("SelectObject");
  BOOL(W32API *delete_dc)(DWORD) = host_gdi_proc("DeleteDC");
  unsigned(W32API *get_table)(DWORD, unsigned, unsigned, uint8_t *) = host_gdi_proc("GetDIBColorTable");
  CHECK(compatible && select && delete_dc);
  CHECK(get_table);
  CHECK(section);
  DWORD dc = compatible(0);
  CHECK(dc && select(dc, (DWORD)(uintptr_t)section));
  uint8_t q[256 * 4];
  CHECK(get_table(dc, 0, count, q) == count);
  for (UINT i = 0; i < count; i++)
    out[i] = (DWORD)q[i * 4 + 2] << 16 | (DWORD)q[i * 4 + 1] << 8 | q[i * 4];
  delete_dc(dc);
}
static void test_loadimage_colors(void) {
  BOOL saved = host_modules;
  host_modules = 1;
  BOOL(W32API *delete_object)(DWORD) = host_gdi_proc("DeleteObject");
  CHECK(delete_object);
  /* COLORREFs are 0x00BBGGRR: window RGB(0xa0,0xb0,0xc0), face RGB(0x40,0x50,0x60),
   * shadow RGB(0x10,0x20,0x30), light RGB(0x70,0x80,0x90). */
  int idx[4] = {5, 15, 16, 22};
  DWORD set[4] = {0xc0b0a0, 0x605040, 0x302010, 0x908070}, old[4];
  for (int i = 0; i < 4; i++) old[i] = GetSysColor(idx[i]);
  CHECK(SetSysColors(4, idx, set));
  const char *path = "Graphics\\Background Stuff\\stars.bmp";
  static uint8_t file[14 + 40 + 256 * 4 + 64];
  DWORD t8[4] = {0x808080, 0xc0c0c0, 0xdfdfdf, 0x112233}, got[256];
  const DWORD window = 0xa0b0c0, face = 0x405060, shadow = 0x102030, light = 0x708090;
  /* 8-bpp, first pixel index 1: no flag keeps the file's table. */
  UINT n = bmp_paletted(file, sizeof(file), 8, 4, 4, t8, 1, 0);
  bmp_fixture = file; bmp_fixture_bytes = n;
  HANDLE h = LoadImageA(0, path, 0, 0, 0, 0x2010);
  section_table(h, got, 4);
  CHECK(got[0] == 0x808080 && got[1] == 0xc0c0c0 && got[2] == 0xdfdfdf && got[3] == 0x112233);
  CHECK(delete_object((DWORD)(uintptr_t)h));
  /* LR_LOADMAP3DCOLORS: the three grays follow COLOR_3DSHADOW/3DFACE/3DLIGHT. */
  h = LoadImageA(0, path, 0, 0, 0, 0x3010);
  section_table(h, got, 4);
  CHECK(got[0] == shadow && got[1] == face && got[2] == light && got[3] == 0x112233);
  CHECK(delete_object((DWORD)(uintptr_t)h));
  /* LR_LOADTRANSPARENT: the first pixel's entry becomes COLOR_WINDOW, the
   * other grays stay (no 3-D mapping). */
  h = LoadImageA(0, path, 0, 0, 0, 0x2030);
  section_table(h, got, 4);
  CHECK(got[0] == 0x808080 && got[1] == window && got[2] == 0xdfdfdf && got[3] == 0x112233);
  CHECK(delete_object((DWORD)(uintptr_t)h));
  /* Both: the transparent entry takes COLOR_3DFACE, the grays are mapped. */
  h = LoadImageA(0, path, 0, 0, 0, 0x3030);
  section_table(h, got, 4);
  CHECK(got[0] == shadow && got[1] == face && got[2] == light && got[3] == 0x112233);
  CHECK(delete_object((DWORD)(uintptr_t)h));
  /* The flags without LR_CREATEDIBSECTION and with a size still succeed
   * (compatible bitmap; the sized path uses the same fixed table). */
  h = LoadImageA(0, path, 0, 0, 0, 0x1030);
  CHECK(h && delete_object((DWORD)(uintptr_t)h));
  h = LoadImageA(0, path, 0, 16, 4, 0x3030);
  CHECK(h && delete_object((DWORD)(uintptr_t)h));
  h = LoadImageA(0, path, 0, 16, 4, 0x3010 | 0x0020);
  section_table(h, got, 4);
  CHECK(got[0] == shadow && got[1] == face && got[2] == light && got[3] == 0x112233);
  CHECK(delete_object((DWORD)(uintptr_t)h));
  /* A non-gray first pixel: only that entry is replaced. */
  n = bmp_paletted(file, sizeof(file), 8, 4, 4, t8, 3, 0);
  bmp_fixture = file; bmp_fixture_bytes = n;
  h = LoadImageA(0, path, 0, 0, 0, 0x2030);
  section_table(h, got, 4);
  CHECK(got[0] == 0x808080 && got[1] == 0xc0c0c0 && got[2] == 0xdfdfdf && got[3] == window);
  CHECK(delete_object((DWORD)(uintptr_t)h));
  /* A first pixel beyond biClrUsed leaves the table alone, 3-D mapping included. */
  DWORD t2[2] = {0x808080, 0xc0c0c0};
  n = bmp_paletted(file, sizeof(file), 8, 2, 2, t2, 5, 0);
  bmp_fixture = file; bmp_fixture_bytes = n;
  h = LoadImageA(0, path, 0, 0, 0, 0x3030);
  section_table(h, got, 2);
  CHECK(got[0] == 0x808080 && got[1] == 0xc0c0c0);
  CHECK(delete_object((DWORD)(uintptr_t)h));
  /* 4 bpp: the first pixel is the high nibble of the first byte. */
  DWORD t16[16];
  for (UINT i = 0; i < 16; i++) t16[i] = 0x010101u * (i * 8 + 0x10);
  t16[1] = 0x808080; t16[2] = 0xc0c0c0; t16[3] = 0xdfdfdf;
  n = bmp_paletted(file, sizeof(file), 4, 16, 16, t16, 0x2f, 0);
  bmp_fixture = file; bmp_fixture_bytes = n;
  h = LoadImageA(0, path, 0, 0, 0, 0x2030);
  section_table(h, got, 16);
  CHECK(got[2] == window && got[1] == 0x808080 && got[3] == 0xdfdfdf && got[0] == t16[0]);
  CHECK(delete_object((DWORD)(uintptr_t)h));
  h = LoadImageA(0, path, 0, 0, 0, 0x3030);
  section_table(h, got, 16);
  CHECK(got[2] == face && got[1] == shadow && got[3] == light && got[15] == t16[15]);
  CHECK(delete_object((DWORD)(uintptr_t)h));
  /* 1 bpp: the first pixel is the top bit; colour 1 is the "transparent" one. */
  DWORD t1[2] = {0x000000, 0xc0c0c0};
  n = bmp_paletted(file, sizeof(file), 1, 2, 2, t1, 0x80, 0);
  bmp_fixture = file; bmp_fixture_bytes = n;
  h = LoadImageA(0, path, 0, 0, 0, 0x2030);
  section_table(h, got, 2);
  CHECK(got[0] == 0 && got[1] == window);
  CHECK(delete_object((DWORD)(uintptr_t)h));
  n = bmp_paletted(file, sizeof(file), 1, 2, 2, t1, 0x7f, 0);
  bmp_fixture = file; bmp_fixture_bytes = n;
  h = LoadImageA(0, path, 0, 0, 0, 0x2030);
  section_table(h, got, 2);
  CHECK(got[0] == window && got[1] == 0xc0c0c0);
  CHECK(delete_object((DWORD)(uintptr_t)h));
  /* BITMAPCOREHEADER (3-byte entries) is mapped the same way. */
  DWORD tc[2] = {0x808080, 0x445566};
  n = bmp_paletted(file, sizeof(file), 1, 2, 2, tc, 0x00, 1);
  bmp_fixture = file; bmp_fixture_bytes = n;
  h = LoadImageA(0, path, 0, 0, 0, 0x3030);
  section_table(h, got, 2);
  CHECK(got[0] == face && got[1] == 0x445566);
  CHECK(delete_object((DWORD)(uintptr_t)h));
  /* Above 8 bpp there is no colour table: the load is unchanged. */
  static uint8_t rgb[14 + 40 + 12 * 2];
  memset(rgb, 0, sizeof(rgb));
  rgb[0] = 'B'; rgb[1] = 'M'; w32_put32(rgb + 2, sizeof(rgb)); w32_put32(rgb + 10, 54);
  w32_put32(rgb + 14, 40); w32_put32(rgb + 18, 4); w32_put32(rgb + 22, 2); rgb[26] = 1; rgb[28] = 24;
  bmp_fixture = rgb; bmp_fixture_bytes = sizeof(rgb);
  h = LoadImageA(0, path, 0, 0, 0, 0x3030);
  CHECK(h && delete_object((DWORD)(uintptr_t)h));
  bmp_fixture = 0;
  CHECK(SetSysColors(4, idx, old));
  host_modules = saved;
  printf("PASS fx-followups1 LoadImage(LR_LOADTRANSPARENT|LR_LOADMAP3DCOLORS): Wine DIB_FixColorsToLoadflags on 8/4/1-bpp and core-header tables, COLOR_WINDOW/3DFACE/3DSHADOW/3DLIGHT, out-of-range first pixel, >8 bpp untouched\n");
}
/* fx-rtfm round 3: LoadImage(IMAGE_ICON/IMAGE_CURSOR, LR_LOADFROMFILE) of a stand-alone .ico (Wine 10.0
 * cursoricon.c CURSORICON_LoadFromFile, CURSORICON_FindBestIcon/FindBestCursor, CURSORICON_GetFileEntry): first
 * entry without LR_DEFAULTSIZE, SM_CXICON with it, closest size, depth closest to the display (LR_MONOCHROME: 1),
 * PNG entries sized from IHDR, an .ico loaded as a cursor with the entry's wPlanes/wBitCount hot spot, an .ani as an
 * icon, and malformed directories refused. Each entry is one solid colour, read back through GetIconInfo. */
extern BOOL W32API GetIconInfo(HICON, ICONINFO *);
extern HANDLE W32API LoadImageW(HINSTANCE, const WCHAR *, UINT, int, int, UINT);
static const unsigned char rtfm_png24[] = {
  0x89,0x50,0x4e,0x47,0x0d,0x0a,0x1a,0x0a,0x00,0x00,0x00,0x0d,0x49,0x48,0x44,0x52,0x00,0x00,0x00,0x18,0x00,0x00,0x00,
  0x18,0x08,0x06,0x00,0x00,0x00,0xe0,0x77,0x3d,0xf8,0x00,0x00,0x00,0x25,0x49,0x44,0x41,0x54,0x78,0xda,0x63,0x38,0xa0,
  0xb0,0xe1,0x3f,0x2d,0x31,0xc3,0xa8,0x05,0xa3,0x16,0x8c,0x5a,0x30,0x6a,0xc1,0xa8,0x05,0xa3,0x16,0x8c,0x5a,0x30,0x6a,
  0xc1,0xd0,0xb0,0x00,0x00,0x10,0x1b,0xc2,0x0c,0x59,0xa7,0x89,0x78,0x00,0x00,0x00,0x00,0x49,0x45,0x4e,0x44,0xae,0x42,
  0x60,0x82};   /* 24x24 RGBA, every pixel 0xc020b0 opaque */
struct rtfm_entry { unsigned w, h, bpp, rgb, planes, bitcount; };
/* One solid-colour DIB image (XOR then an all-opaque AND mask) at the end of out. */
static unsigned rtfm_dib(unsigned char *out, const struct rtfm_entry *e) {
  unsigned pitch = ((e->w * e->bpp + 31) / 32) * 4, mask = ((e->w + 31) / 32) * 4, colours = e->bpp <= 8 ? 1u << e->bpp : 0;
  unsigned char *p = out; memset(p, 0, 40);
  w32_put32(p, 40); w32_put32(p + 4, e->w); w32_put32(p + 8, e->h * 2); p[12] = 1; p[14] = (unsigned char)e->bpp;
  p += 40;
  for (unsigned k = 0; k < colours; k++, p += 4) {
    unsigned rgb = k == 1 ? e->rgb : 0; p[0] = (unsigned char)rgb; p[1] = (unsigned char)(rgb >> 8); p[2] = (unsigned char)(rgb >> 16); p[3] = 0;
  }
  for (unsigned y = 0; y < e->h; y++, p += pitch) {
    memset(p, 0, pitch);
    for (unsigned x = 0; x < e->w; x++)
      if (e->bpp == 32 || e->bpp == 24) { unsigned char *q = p + x * (e->bpp / 8); q[0] = (unsigned char)e->rgb; q[1] = (unsigned char)(e->rgb >> 8); q[2] = (unsigned char)(e->rgb >> 16); }
      else if (e->bpp == 8) p[x] = 1;
      else if (e->bpp == 4) p[x / 2] |= (unsigned char)(x & 1 ? 0x01 : 0x10);
  }
  memset(p, 0, mask * e->h); p += mask * e->h;
  return (unsigned)(p - out);
}
static unsigned rtfm_ico(unsigned char *out, unsigned type, const struct rtfm_entry *e, unsigned n, int png_last) {
  memset(out, 0, 6); out[2] = (unsigned char)type; out[4] = (unsigned char)n;
  unsigned at = 6 + 16 * n;
  for (unsigned k = 0; k < n; k++) {
    unsigned char *d = out + 6 + 16 * k;
    unsigned size = png_last && k == n - 1 ? (memcpy(out + at, rtfm_png24, sizeof(rtfm_png24)), (unsigned)sizeof(rtfm_png24)) : rtfm_dib(out + at, &e[k]);
    d[0] = (unsigned char)(e[k].w & 255); d[1] = (unsigned char)(e[k].h & 255); d[2] = 0; d[3] = 0;
    d[4] = (unsigned char)e[k].planes; d[5] = 0; d[6] = (unsigned char)e[k].bitcount; d[7] = 0;
    w32_put32(d + 8, size); w32_put32(d + 12, at); at += size;
  }
  return at;
}
/* The colour at the centre of the icon's 32x32 colour bitmap, and its kind and hot spot. */
static unsigned rtfm_icon_rgb(HICON h, BOOL *icon, unsigned *hx, unsigned *hy) {
  BOOL(W32API *delete_object)(DWORD) = host_gdi_proc("DeleteObject");
  ICONINFO info; uint32_t pixels[64 * 64]; int w = 0, ht = 0, bpp = 0;
  CHECK(h && delete_object && GetIconInfo(h, &info));
  CHECK(host_bitmap(U32_PTR(info.hbmColor), &w, &ht, &bpp, pixels, 64 * 64) && w == 32 && ht == 32);
  *icon = info.fIcon; *hx = info.xHotspot; *hy = info.yHotspot;
  CHECK(delete_object(U32_PTR(info.hbmColor)) && delete_object(U32_PTR(info.hbmMask)));
  return pixels[16 * 32 + 16] & 0xffffffu;
}
static void test_icon_files(void) {
  static unsigned char file[40000];
  enum { RED = 0xe01010, GREEN = 0x10c020, BLUE = 0x1020e0, YELLOW = 0xe0d010, CYAN = 0x10d0d0, MAGENTA = 0xc020b0 };
  const struct rtfm_entry entries[] = {
    {48, 48, 32, RED, 1, 32}, {16, 16, 8, GREEN, 1, 8}, {32, 32, 4, BLUE, 1, 4},
    {32, 32, 32, YELLOW, 3, 5 /* the hot spot when loaded as a cursor */}, {32, 32, 8, CYAN, 1, 8}, {24, 24, 32, MAGENTA, 1, 32}};
  unsigned bytes = rtfm_ico(file, 1, entries, 6, 1);
  CHECK(bytes < sizeof(file));
  cursor_fixture = file; cursor_fixture_bytes = bytes;
  HDC dc = GetDC(0); const struct u32_graphics *g = u32_graphics();
  int depth = dc && g && g->device_caps ? (int)g->device_caps(U32_PTR(dc), 12) : 32; if (dc) ReleaseDC(0, dc);
  /* the 32x32 entries are 4, 32 and 8 bpp: the one closest to the display depth */
  unsigned by_depth = abs(depth - 32) < abs(depth - 8) ? (abs(depth - 32) < abs(depth - 4) ? YELLOW : BLUE)
                                                     : (abs(depth - 8) < abs(depth - 4) ? CYAN : BLUE);
  BOOL icon; unsigned hx, hy; HANDLE h;
  struct { int cx, cy; UINT flags; unsigned rgb; const char *what; } cases[] = {
    {0, 0, 0x10, RED, "cx=cy=0 without LR_DEFAULTSIZE: the first entry"},
    {16, 16, 0x10, GREEN, "16x16"},
    {18, 18, 0x10, GREEN, "18x18: the closest size"},
    {24, 24, 0x10, MAGENTA, "24x24: the PNG entry, sized from IHDR"},
    {32, 32, 0x10, by_depth, "32x32: depth closest to the display"},
    {32, 32, 0x11, BLUE, "32x32 LR_MONOCHROME: depth closest to 1"},
    {48, 0, 0x10, RED, "48x0"},
    {64, 64, 0x10, RED, "64x64: the closest is the largest"}};
  for (unsigned k = 0; k < sizeof(cases) / sizeof(cases[0]); k++) {
    h = LoadImageA(0, "a.ani", 1, cases[k].cx, cases[k].cy, cases[k].flags);
    unsigned rgb = rtfm_icon_rgb(h, &icon, &hx, &hy);
    if (rgb != cases[k].rgb) fprintf(stderr, "LoadImage icon %s: %06x, wanted %06x\n", cases[k].what, rgb, cases[k].rgb);
    CHECK(rgb == cases[k].rgb && icon && hx == 16 && hy == 16);
    CHECK(DestroyIcon(h) && !DestroyIcon(h));   /* LR_LOADFROMFILE: an owned handle, never shared */
  }
  /* LR_DEFAULTSIZE: SM_CXICON x SM_CYICON (32 or 48 with large icons), LR_SHARED ignored */
  h = LoadImageA(0, "a.ani", 1, 0, 0, 0x8050);
  CHECK(rtfm_icon_rgb(h, &icon, &hx, &hy) == (GetSystemMetrics(11) == 48 ? (unsigned)RED : by_depth) && DestroyIcon(h));
  /* an .ico as a cursor: the largest entry not above the size, the deepest of those; hot spot wPlanes/wBitCount */
  h = LoadImageA(0, "a.ani", 2, 32, 32, 0x10);
  CHECK(rtfm_icon_rgb(h, &icon, &hx, &hy) == YELLOW && !icon && hx == 3 && hy == 5 && DestroyCursor(h));
  h = LoadImageA(0, "a.ani", 2, 20, 20, 0x10);   /* nothing at or below 20 but 16x16 */
  CHECK(rtfm_icon_rgb(h, &icon, &hx, &hy) == GREEN && !icon && DestroyCursor(h));
  h = LoadImageA(0, "a.ani", 2, 0, 0, 0x10);     /* the first entry (48x48), hot spot (1,32) shown at 32x32 */
  CHECK(rtfm_icon_rgb(h, &icon, &hx, &hy) == RED && !icon && hx == 1 * 32 / 48 && hy == 32 * 32 / 48 && DestroyCursor(h));
  h = LoadImageA(0, "a.ani", 2, 0, 0, 0x50);     /* LR_DEFAULTSIZE: SM_CXCURSOR */
  CHECK(rtfm_icon_rgb(h, &icon, &hx, &hy) == (GetSystemMetrics(13) >= 32 ? (unsigned)YELLOW : GREEN) && DestroyCursor(h));
  /* a .cur (idType 2) of two images loads as an icon too (idType is not checked) */
  const struct rtfm_entry cur[] = {{16, 16, 4, GREEN, 40 /* outside: clamped to 15 */, 3}, {32, 32, 32, CYAN, 7, 9}};
  cursor_fixture_bytes = rtfm_ico(file, 2, cur, 2, 0);
  h = LoadImageA(0, "a.ani", 1, 32, 32, 0x10);
  CHECK(rtfm_icon_rgb(h, &icon, &hx, &hy) == CYAN && icon && DestroyIcon(h));
  h = LoadImageA(0, "a.ani", 2, 32, 32, 0x10);
  CHECK(rtfm_icon_rgb(h, &icon, &hx, &hy) == CYAN && !icon && hx == 7 && hy == 9 && DestroyCursor(h));
  h = LoadImageA(0, "a.ani", 2, 16, 16, 0x10);
  CHECK(rtfm_icon_rgb(h, &icon, &hx, &hy) == GREEN && !icon && hx == 15 * 32 / 16 && hy == 3 * 32 / 16 && DestroyCursor(h));
  /* malformed: a directory longer than the file, an entry past the end, a nonzero idReserved, no entries */
  cursor_fixture_bytes = 6 + 16 * 2 - 1; CHECK(!LoadImageA(0, "a.ani", 1, 0, 0, 0x10) && GetLastError() == 13);
  cursor_fixture_bytes = rtfm_ico(file, 1, entries, 2, 0);
  w32_put32(file + 6 + 12, cursor_fixture_bytes); CHECK(!LoadImageA(0, "a.ani", 1, 0, 0, 0x10));
  cursor_fixture_bytes = rtfm_ico(file, 1, entries, 2, 0);
  w32_put32(file + 6 + 8, cursor_fixture_bytes); CHECK(!LoadImageA(0, "a.ani", 1, 0, 0, 0x10));
  cursor_fixture_bytes = rtfm_ico(file, 1, entries, 2, 0); file[0] = 1; CHECK(!LoadImageA(0, "a.ani", 1, 0, 0, 0x10));
  cursor_fixture_bytes = rtfm_ico(file, 1, entries, 2, 0); file[4] = 0; CHECK(!LoadImageA(0, "a.ani", 1, 0, 0, 0x10));
  SetLastError(0); CHECK(!LoadImageA(0, "absent.ico", 1, 0, 0, 0x10) && GetLastError() == 2);
  CHECK(!LoadImageA(0, (const char *)(uintptr_t)5, 1, 0, 0, 0x10) && GetLastError() == 87);
  /* an .ani as an icon: its first frame, a static icon */
  cursor_fixture = desk_hourglass_ani; cursor_fixture_bytes = sizeof(desk_hourglass_ani);
  h = LoadImageA(0, "a.ani", 1, 0, 0, 0x50);
  (void)rtfm_icon_rgb(h, &icon, &hx, &hy); CHECK(icon && hx == 16 && hy == 16 && DestroyIcon(h));
  /* the wide entry point */
  WCHAR wide[] = {'a', '.', 'a', 'n', 'i', 0};
  h = LoadImageW(0, wide, 1, 32, 32, 0x10); CHECK(h && DestroyIcon(h));
  cursor_fixture = 0; cursor_fixture_bytes = 0;
  printf("PASS fx-rtfm round 3 LoadImage(LR_LOADFROMFILE) icons: .ico/.cur directories, first entry, LR_DEFAULTSIZE, closest size, display depth, LR_MONOCHROME, PNG entry, .ico as cursor with its hot spot, .ani as icon, malformed files refused\n");
}
extern HICON W32API CopyIcon(HICON);
static void test_cursor_files(void) {
  cursor_fixture=desk_hourglass_ani; cursor_fixture_bytes=sizeof(desk_hourglass_ani);
  HCURSOR h=LoadCursorFromFileA("a.ani"); CHECK(h);
  WCHAR wide[]={'a','.','a','n','i',0};
  CHECK(LoadCursorFromFileW(wide));
  HCURSOR owned=LoadImageA(0,"a.ani",2,64,64,0x10); CHECK(owned);
  CHECK(!LoadImageA(0,"a.ani",2,65,65,0x10));
  cursor_fixture_bytes--; CHECK(!LoadImageA(0,"a.ani",2,32,32,0x10)); cursor_fixture_bytes++;
  CHECK(!LoadCursorFromFileA("absent.ani"));
  CHECK(SetForegroundWindow(windows[0]));
  /* The mock desktop must grant the request: hidden/message-only window
   * tests can leave no foreground window, so no prior grant is assumed. */
  UINT gain[2]={1,1};event(u32_window(windows[0]),DESK_V3_ACTIVATE,gain,2);discard();
  CHECK(GetForegroundWindow()==windows[0]);
  UINT begin=outgoing_count;
  SetCursor(owned);
  UINT installed=0;
  for(UINT k=begin;k<outgoing_count;k++) if(outgoing[k].data[1]==DESK_V3_CURSOR_FILE) {
    CHECK(outgoing[k].fd_count==1 && desk_get32(outgoing[k].data+20)==cursor_fixture_bytes && desk_get32(outgoing[k].data+24)==64);
    installed++;
  }
  CHECK(installed==1);
  begin=outgoing_count; SetCursor(owned);
  for(UINT k=begin;k<outgoing_count;k++) CHECK(outgoing[k].data[1]!=DESK_V3_CURSOR_FILE);
  HCURSOR copy=(HCURSOR)CopyIcon((HICON)owned); CHECK(copy && copy!=owned);
  CHECK(DestroyCursor(owned)); SetCursor(copy); CHECK(DestroyCursor(copy));
  CHECK(DestroyCursor(h) && !DestroyCursor(h)); /* FromFile handles are owned, as in Wine */
  cursor_fixture=desk_hourglass_ani+76; cursor_fixture_bytes=desk_get32(desk_hourglass_ani+72);
  HCURSOR cur=LoadImageA(0,"a.ani",2,64,64,0x10); CHECK(cur && DestroyCursor(cur));
  /* fx-t31-ui: LoadCursor of an RT_ANICURSOR resource (Wine CURSORICON_Load):
   * a shared animated cursor whose ANI reaches the desktop whole. */
  cursor_fixture=desk_hourglass_ani; cursor_fixture_bytes=sizeof(desk_hourglass_ani); ani_resource=1;
  HCURSOR animated=LoadCursorA((HINSTANCE)0x400000,(const char *)(uintptr_t)5); CHECK(animated);
  /* fx-t31-ui review: the shared handle is found again, not copied per call */
  CHECK(LoadCursorA((HINSTANCE)0x400000,(const char *)(uintptr_t)5)==animated);
  CHECK(!DestroyCursor(animated) || LoadCursorA((HINSTANCE)0x400000,(const char *)(uintptr_t)5)==animated);
  CHECK(!LoadCursorA((HINSTANCE)0x400000,(const char *)(uintptr_t)6));
  begin=outgoing_count; SetCursor(animated); installed=0;
  for(UINT k=begin;k<outgoing_count;k++) if(outgoing[k].data[1]==DESK_V3_CURSOR_FILE) {
    CHECK(outgoing[k].fd_count==1 && desk_get32(outgoing[k].data+20)==cursor_fixture_bytes);
    installed++;
  }
  CHECK(installed==1);
  ani_resource=0;
  cursor_fixture=0;
  discard();
  puts("TRACE WM-21 LoadCursorFromFile A/W, LoadImage CUR/ANI 64px transport, truncation rejection, cached install, owned copies and owned FromFile handles; fx-t31-ui LoadCursor RT_ANICURSOR");
}
#endif
static unsigned font_changes[5];
static LRESULT W32API font_change_proc(HWND h,UINT m,WPARAM wp,LPARAM lp)
{
    if(m==0x1d) { CHECK(!wp && !lp);font_changes[ui_kernel_current()]++;return 0; }
    return DefWindowProcA(h,m,wp,lp);
}
static void test_machine_font_change(void)
{
    WNDCLASSA c={.lpfnWndProc=font_change_proc,.lpszClassName="MachineFonts"};
    CHECK(RegisterClassA(&c));
    HWND top[3];
    for(unsigned i=0;i<3;i++) {
        ui_kernel_switch(i);
        top[i]=CreateWindowExA(0,"MachineFonts","Fonts",WS_CAPTION,0,0,60,60,0,0,0,0);CHECK(top[i]);
    }
    ui_kernel_switch(0);
    HWND child=CreateWindowExA(0,"MachineFonts","child",WS_CHILD,0,0,20,20,top[0],0,0,0);CHECK(child);
    ui_kernel_fonts_changed();ui_kernel_fonts_changed(); /* coalesced, no session RPC */
    for(unsigned i=0;i<3;i++) {
        ui_kernel_switch(i);u32_session_pump();MSG m;
        while(PeekMessageA(&m,0,0x1d,0x1d,PM_REMOVE))DispatchMessageA(&m);
        CHECK(font_changes[i]==1);
        u32_session_pump();CHECK(font_changes[i]==1);
    }
    ui_kernel_switch(0);DestroyWindow(child);
    for(unsigned i=0;i<3;i++) { ui_kernel_switch(i);DestroyWindow(top[i]); }
    ui_kernel_switch(0);CHECK(UnregisterClassA("MachineFonts",0));
    puts("TRACE Fonts machine notification: two processes, three owning UI threads, top-level only, zero parameters, coalesced");
}
/* fx-deskaccel round 2: DESK_SCROLL from ScrollWindowEx and ScrollDC. */
BOOL W32API ScrollDC(HDC, int, int, const RECT *, const RECT *, HRGN, RECT *);
static unsigned scroll_packets(unsigned from,struct u32_window *w,struct desk_packet *last,unsigned *damage_rows)
{
  struct ciuki_surface_info info={sizeof(info),w->surface.width,w->surface.height,w->surface.width*4,
    CIUKI_SURFACE_XRGB8888,(w->surface.width*4*w->surface.height+4095u)&~4095u};
  unsigned n=0;*damage_rows=0;
  for (unsigned i=from;i<outgoing_count;i++) {
    if (outgoing[i].data[1]==DESK_SCROLL) { CHECK(desk_parse(&outgoing[i],1,&info,last)); n++; }
    if (outgoing[i].data[1]==DESK_DAMAGE) *damage_rows+=desk_get32(outgoing[i].data+28);
  }
  return n;
}
/* win16fix: no WM_NCHITTEST inside a desktop request's wait. A mouse event
 * the desktop delivered while a thread waits in a USER call (here the wait of
 * DESK_SET_CURSOR) is not hit-tested there: the window procedure is not
 * entered from inside the call, and motion held meanwhile is coalesced. The
 * event becomes WM_MOUSEMOVE (with its hit test) at the next retrieval, as
 * Windows and Wine 10.0 win32u/message.c process_mouse_message do. Before,
 * u32_input hit-tested at arrival: the procedure ran nested in the request,
 * one level per queued event (upd12f worms-2214.log, 20 levels, Win16 group
 * ended). */
static UINT hold_hits, hold_hits_inside, hold_moves, hold_inside;
static LRESULT W32API hold_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  if (m == WM_NCHITTEST) { hold_hits++; if (hold_inside) hold_hits_inside++; }
  if (m == WM_MOUSEMOVE) hold_moves++;
  return DefWindowProcA(h, m, wp, lp);
}
static void test_request_wait_holds_mouse(void) {
  WNDCLASSA c = {0};
  c.lpfnWndProc = hold_proc;
  c.lpszClassName = "win16fix hold";
  CHECK(RegisterClassA(&c));
  HWND top = CreateWindowExA(0, "win16fix hold", "hold", WS_VISIBLE | WS_CAPTION, 40, 60, 300, 200, 0, 0, 0, 0);
  CHECK(top);
  MSG m;
  while (PeekMessageA(&m, 0, 0, 0, 1)) DispatchMessageA(&m);
  struct u32_window *w = u32_window(top);
  CHECK(w && w->wire);
  POINT co = u32_origin(w), so = u32_surface_origin(w);
  struct u32_thread *t = u32_existing_thread(u32_tid());
  CHECK(t && !t->events && !t->request_wait);
  for (UINT k = 0; k < 3; k++) {
    UINT data[10] = {0, 0, 0, CIUKI_INPUT_MOTION, 0, 0, 0, (UINT)(co.x - so.x + 20 + (int)k), (UINT)(co.y - so.y + 20), 0};
    event(w, DESK_MOTION, data, 10);
  }
  hold_hits = hold_hits_inside = hold_moves = 0;
  uint8_t b[12] = {0};
  desk_put32(b, 7);
  hold_inside = 1;
  CHECK(u32_wire(w, DESK_SET_CURSOR, b, 12, -1));
  hold_inside = 0;
  CHECK(!hold_hits_inside && !hold_hits && !t->request_wait);
  CHECK(t->event_count == 1 && t->events && t->events->packet.opcode == DESK_MOTION);
  CHECK(t->events->packet.event.value == (int)(co.x - so.x + 22));
  for (UINT n = 0; n < 8 && PeekMessageA(&m, 0, 0, 0, 1); n++) DispatchMessageA(&m);
  CHECK(!t->events && hold_hits >= 1 && hold_moves == 1);
  DestroyWindow(top);
  while (PeekMessageA(&m, 0, 0, 0, 1)) DispatchMessageA(&m);
  UnregisterClassA("win16fix hold", 0);
  printf("PASS request wait holds mouse input: 0 hit tests inside, 1 coalesced WM_MOUSEMOVE after\n");
}
static void test_scroll_hint(void)
{
  /* The production gdi32 (ScrollDC's GetClipBox, BitBlt, LPtoDP, GetDCOrgEx). */
  host_modules=real_gdi=1;u32_gdi=0;u32_gdi_ensure();
  HWND top=CreateWindowExA(0,"USER fixture","scroll hint",WS_VISIBLE|WS_CAPTION,40,60,300,200,0,0,0,0);
  CHECK(top);u32_pump();ui_kernel_pause(20);u32_flush_now();
  /* fx-hlmenu7: establish the first complete windowed frame before this
   * test writes authored rows directly into the shared desktop mapping. */
  discard();mdi_repaint(top);ui_kernel_pause(20);u32_flush_now();
  struct u32_window *w=u32_window(top);
  POINT co=u32_origin(w),so=u32_surface_origin(w);
  RECT client;GetClientRect(top,&client);
  int cx=co.x-so.x,cy=co.y-so.y,cw=client.right,ch=client.bottom;
  uint8_t *px=w->surface.pixels;UINT pitch=w->surface.pitch;
  for (int y=0;y<ch;y++) w32_put32(px+(size_t)(cy+y)*pitch+(size_t)cx*4,0x10000u+(DWORD)y);
  ui_kernel_pause(20);u32_flush_now();
  /* 1. ScrollWindowEx: one SCROLL for the moved rows, no DAMAGE for them. */
  struct desk_packet p;unsigned rows,from=outgoing_count;
  CHECK(ScrollWindowEx(top,0,-10,0,0,0,0,0));
  CHECK(w->scroll_pending);
  ui_kernel_pause(20);u32_flush_now();
  CHECK(scroll_packets(from,w,&p,&rows)==1 && !w->scroll_pending);
  CHECK(p.x==cx && p.y==cy && (int)p.width==cw && (int)p.height==ch-10 && p.scroll_dx==0 && p.scroll_dy==-10);
  CHECK(p.window_id==w->wire && rows==0);
  CHECK(w32_u32(px+(size_t)cy*pitch+(size_t)cx*4)==0x10000u+10u);
  /* 2. Two scrolls of the same rectangle before a flush: one SCROLL, summed. */
  from=outgoing_count;
  CHECK(ScrollWindowEx(top,0,-4,0,0,0,0,0));CHECK(ScrollWindowEx(top,0,-4,0,0,0,0,0));
  ui_kernel_pause(20);u32_flush_now();
  CHECK(scroll_packets(from,w,&p,&rows)==1 && p.scroll_dy==-8 && (int)p.height==ch-8 && p.y==cy && rows>=4);
  /* 3. ScrollDC on the window's DC: a SCROLL in surface pixels when released. */
  from=outgoing_count;
  HDC dc=GetDC(top);CHECK(dc);RECT update;
  CHECK(ScrollDC(dc,0,6,0,0,0,&update));
  CHECK(update.top==0 && update.bottom==6);
  /* fx-hlmenu: since fx-hlplay a held DC's drawing is published while the
   * DC stays out (Wine 10.0 win32u/dce.c flush_window_surfaces), its scroll
   * with it; fx-deskaccel's test predates that and expected nothing before
   * ReleaseDC. Either way the desktop gets exactly one SCROLL. */
  u32_flush_now();CHECK(scroll_packets(from,w,&p,&rows)<=1);
  CHECK(ReleaseDC(top,dc));ui_kernel_pause(20);u32_flush_now();
  CHECK(scroll_packets(from,w,&p,&rows)==1 && p.scroll_dy==6 && p.scroll_dx==0 &&
        p.x==cx && p.y==cy+6 && (int)p.height==ch-6 && (int)p.width==cw);
  /* 4. A horizontal and a vertical scroll do not combine: the first becomes damage. */
  from=outgoing_count;
  CHECK(ScrollWindowEx(top,3,0,0,0,0,0,0));CHECK(ScrollWindowEx(top,0,2,0,0,0,0,0));
  ui_kernel_pause(20);u32_flush_now();
  CHECK(scroll_packets(from,w,&p,&rows)==1 && p.scroll_dy==2 && p.scroll_dx==0 && rows>=(unsigned)ch);
  /* 5. fx-deskaccel round 3, Microsoft ScrollDC units under a 2x mapping
   * (MM_ANISOTROPIC, window extent 1, viewport extent 2): dx and dy are
   * device units, lprcScroll/lprcClip logical, lprcUpdate client (device)
   * coordinates. The logical-unit reading scrolled 12 device rows here. */
  for (int y=0;y<ch;y++) w32_put32(px+(size_t)(cy+y)*pitch+(size_t)cx*4,0x20000u+(DWORD)y);
  ui_kernel_pause(20);u32_flush_now();
  /* block-scope prototypes: the dialogs harness includes this file before it declares them */
  extern HANDLE W32API GetModuleHandleA(const char *);
  extern void *W32API GetProcAddress(HANDLE, const char *);
  HANDLE gdi=GetModuleHandleA("gdi32.dll");
  int (W32API *map_mode)(HDC,int)=gdi ? (void *)GetProcAddress(gdi,"SetMapMode") : 0;
  BOOL (W32API *window_ext)(HDC,int,int,void *)=gdi ? (void *)GetProcAddress(gdi,"SetWindowExtEx") : 0;
  BOOL (W32API *viewport_ext)(HDC,int,int,void *)=gdi ? (void *)GetProcAddress(gdi,"SetViewportExtEx") : 0;
  CHECK(map_mode && window_ext && viewport_ext);
  from=outgoing_count;
  dc=GetDC(top);CHECK(dc);
  CHECK(map_mode(dc,8 /* MM_ANISOTROPIC */) && window_ext(dc,1,1,0) && viewport_ext(dc,2,2,0));
  RECT logical={0,0,50,40};   /* device 0,0 - 100,80 */
  CHECK(ScrollDC(dc,0,6,&logical,&logical,0,&update));
  CHECK(update.left==0 && update.top==0 && update.right==100 && update.bottom==6);
  CHECK(w32_u32(px+(size_t)(cy+6)*pitch+(size_t)cx*4)==0x20000u);        /* device row 6 = old row 0 */
  CHECK(w32_u32(px+(size_t)(cy+79)*pitch+(size_t)cx*4)==0x20000u+73u);
  CHECK(w32_u32(px+(size_t)(cy+80)*pitch+(size_t)cx*4)==0x20000u+80u);    /* outside the clip */
  CHECK(w32_u32(px+(size_t)(cy+12)*pitch+(size_t)cx*4)==0x20000u+6u);
  CHECK(ReleaseDC(top,dc));ui_kernel_pause(20);u32_flush_now();
  CHECK(scroll_packets(from,w,&p,&rows)==1 && p.scroll_dy==6 && p.scroll_dx==0 &&
        p.x==cx && p.y==cy+6 && (int)p.width==100 && (int)p.height==74);
  CHECK(DestroyWindow(top));
  host_modules=real_gdi=0;u32_set_gdi(&test_gdi);
  puts("TRACE fx-deskaccel scroll hint: ScrollWindowEx and ScrollDC send DESK_SCROLL instead of damage; same-rectangle scrolls add up, others fall back to damage; ScrollDC dx/dy in device units under a scaling mapping mode");
}
static unsigned caret_packets(unsigned from,struct desk_packet *last)
{
  unsigned n=0;
  for (unsigned i=from;i<outgoing_count;i++) if (outgoing[i].data[1]==DESK_TEXT_CARET) {
    CHECK(desk_parse(&outgoing[i],1,NULL,last)); n++;
  }
  return n;
}
static void test_caret_channel(void)
{
  HWND top=CreateWindowExA(0,"USER fixture","caret channel",WS_VISIBLE|WS_CAPTION,70,90,360,240,0,0,0,0);
  CHECK(top);CHECK(SetForegroundWindow(top));u32_activate(u32_window(top),1,1);
  HWND edit=CreateWindowExA(0,"EDIT","",WS_VISIBLE|WS_CHILD|0x4 /* ES_MULTILINE */|WS_VSCROLL,
                          20,30,280,120,top,0,0,0);
  CHECK(edit);SetFocus(edit);u32_pump();
  struct desk_packet first,last;unsigned from=outgoing_count;
  SendMessageA(edit,WM_CHAR,'W',0);u32_caret_sync();
  CHECK(caret_packets(from,&first));
  CHECK(first.width && first.height && first.window_id==u32_window(top)->wire);
  POINT p;CHECK(GetCaretPos(&p));
  POINT child_origin=u32_origin(u32_window(edit)),surface_origin=u32_surface_origin(u32_window(top));
  CHECK(first.x==p.x+child_origin.x-surface_origin.x && first.y==p.y+child_origin.y-surface_origin.y);
  from=outgoing_count;
  for (unsigned i=0;i<100;i++) SendMessageA(edit,WM_CHAR,i%20==19 ? '\r' : 'i',0);
  SendMessageA(edit,WM_CHAR,'x',0);
  u32_pump();CHECK(caret_packets(from,&last));
  CHECK(last.width && (last.x!=first.x || last.y!=first.y));
  RECT fixed;GetWindowRect(top,&fixed);
  from=outgoing_count;SendMessageA(edit,WM_KEYDOWN,0x24 /* VK_HOME */,0);u32_pump();
  CHECK(caret_packets(from,&last));RECT after;GetWindowRect(top,&after);CHECK(EqualRect(&fixed,&after));
  from=outgoing_count;for (unsigned i=0;i<10;i++)u32_caret_sync();
  CHECK(!caret_packets(from,&last));
  CHECK(HideCaret(edit));u32_caret_sync();CHECK(caret_packets(from,&last) && !last.width);
  from=outgoing_count;CHECK(ShowCaret(edit));CHECK(caret_packets(from,&last) && last.width);
  /* An authored control uses CreateCaret/SetCaretPos, with the same channel. */
  HWND authored=CreateWindowExA(0,"USER fixture","authored",WS_VISIBLE|WS_CHILD,35,45,200,100,top,0,0,0);
  CHECK(authored);SetFocus(authored);CHECK(CreateCaret(authored,0,2,16));CHECK(SetCaretPos(40,25));
  from=outgoing_count;CHECK(ShowCaret(authored));CHECK(caret_packets(from,&last) && last.width==2);
  child_origin=u32_origin(u32_window(authored));
  CHECK(last.x==40+child_origin.x-surface_origin.x && last.y==25+child_origin.y-surface_origin.y);
  from=outgoing_count;CHECK(SetCaretPos(90,40));CHECK(caret_packets(from,&last) && last.x==90+child_origin.x-surface_origin.x);
  from=outgoing_count;CHECK(SetCaretPos(90,40));u32_caret_sync();CHECK(!caret_packets(from,&last));
  CHECK(DestroyCaret());CHECK(caret_packets(from,&last) && !last.width);
  CHECK(CreateCaret(authored,0,2,16) && SetCaretPos(20,20) && ShowCaret(authored));
  from=outgoing_count;CHECK(DestroyWindow(authored));
  CHECK(caret_packets(from,&last) && !last.width); /* live parent, dead child */
  /* Nested controls: owner clipping alone cannot describe the visible caret. */
  HWND parent=CreateWindowExA(0,"USER fixture","small parent",WS_VISIBLE|WS_CHILD,
                             25,35,80,50,top,0,0,0);
  HWND nested=CreateWindowExA(0,"USER fixture","oversized child",WS_VISIBLE|WS_CHILD,
                             60,30,120,90,parent,0,0,0);
  CHECK(parent && nested);SetFocus(nested);
  CHECK(CreateCaret(nested,0,4,16) && SetCaretPos(5,5) && ShowCaret(nested));
  child_origin=u32_origin(u32_window(nested));
  from=outgoing_count;CHECK(SetCaretPos(50,5));u32_caret_sync();
  CHECK(caret_packets(from,&last) && !last.width && !last.height);
  from=outgoing_count;CHECK(SetCaretPos(18,15));u32_caret_sync();
  CHECK(caret_packets(from,&last) && last.width==2 && last.height==5);
  CHECK(last.x==18+child_origin.x-surface_origin.x && last.y==15+child_origin.y-surface_origin.y);
  from=outgoing_count;for(unsigned i=0;i<10;i++)u32_caret_sync();
  CHECK(!caret_packets(from,&last));
  CHECK(ShowWindow(parent,0 /* SW_HIDE */));u32_caret_sync();
  CHECK(caret_packets(from,&last) && !last.width);
  ShowWindow(parent,5 /* SW_SHOW */);SetFocus(nested);u32_caret_sync();
  CHECK(caret_packets(from,&last) && last.width==2 && last.height==5);
  CHECK(DestroyWindow(parent));
  puts("TRACE text caret ancestor clipping: hidden, fully clipped, partial 2x5 and idle silence");
  CHECK(DestroyWindow(top));
  puts("TRACE text caret: EDIT typing, navigation, scroll, authored controls, translation, hide/destroy and idle silence");
}

typedef void *(W32API *fm2_dde_callback)(UINT,UINT,void *,uintptr_t,uintptr_t,void *,uintptr_t,uintptr_t);
extern UINT W32API DdeInitializeA(DWORD *,fm2_dde_callback,DWORD,DWORD);
extern UINT W32API DdeInitializeW(DWORD *,fm2_dde_callback,DWORD,DWORD);
extern uintptr_t W32API DdeCreateStringHandleA(DWORD,const char *,int);
extern BOOL W32API DdeFreeStringHandle(DWORD,uintptr_t);
extern uintptr_t W32API DdeNameService(DWORD,uintptr_t,uintptr_t,UINT);
extern uintptr_t W32API DdeConnect(DWORD,uintptr_t,uintptr_t,void *);
extern uintptr_t W32API DdeClientTransaction(void *,DWORD,uintptr_t,uintptr_t,UINT,UINT,DWORD,DWORD *);
extern BOOL W32API DdeDisconnect(uintptr_t);
extern BOOL W32API DdeUninitialize(DWORD);
extern DWORD W32API DdeGetData(uintptr_t,void *,DWORD,DWORD);
static unsigned fm2_dde_executes,fm2_dde_confirms,fm2_dde_closes;
static BOOL fm2_dde_wide,fm2_dde_refuse;
static void *W32API fm2_dde_server(UINT type,UINT format,void *conversation,uintptr_t topic,uintptr_t service,void *data,uintptr_t x,uintptr_t y) {
  (void)format;(void)conversation;(void)topic;(void)service;(void)x;(void)y;
  if(type==0x1062u)return (void *)1;
  if(type==0x8072u){fm2_dde_confirms++;return 0;}
  if(type==0x80c2u){fm2_dde_closes++;return 0;}
  CHECK(type==0x4050u);fm2_dde_executes++;
  uint8_t buffer[128];DWORD bytes=DdeGetData((uintptr_t)data,buffer,sizeof(buffer),0);
  if(fm2_dde_wide) {
    WCHAR expected[]={'[','O','p','e','n','(',0xe9,')',']',0};
    CHECK(bytes==sizeof(expected) && !memcmp(buffer,expected,sizeof(expected)));
  } else CHECK(bytes==10 && !memcmp(buffer,"[Open(\xe9)]",10));
  return (void *)(uintptr_t)(fm2_dde_refuse?0:0x8000u);
}
static void *W32API fm2_dde_client(UINT t,UINT f,void *c,uintptr_t a,uintptr_t b,void *d,uintptr_t x,uintptr_t y) {
  (void)t;(void)f;(void)c;(void)a;(void)b;(void)d;(void)x;(void)y;return 0;
}
static void test_association_dde(void) {
  for(unsigned wide=0;wide<2;wide++) {
    ui_kernel_switch(2);DWORD server_instance=0;fm2_dde_wide=wide;
    CHECK(!(wide?DdeInitializeW(&server_instance,fm2_dde_server,0,0):DdeInitializeA(&server_instance,fm2_dde_server,0,0)));
    uintptr_t name=DdeCreateStringHandleA(server_instance,"FM2SERVER",1004);
    CHECK(name && DdeNameService(server_instance,name,0,1));
    CHECK(DdeFreeStringHandle(server_instance,name)); /* registration retains HSZ */
    ui_kernel_switch(0);DWORD client=0;CHECK(!DdeInitializeA(&client,fm2_dde_client,0x10,0));
    uintptr_t app=DdeCreateStringHandleA(client,"fm2server",1004),topic=DdeCreateStringHandleA(client,"System",1004);
    peer=2;ui_kernel_schedule(schedule_peer);
    uintptr_t conversation=DdeConnect(client,app,topic,0);CHECK(conversation);
    DWORD result=0;char command[]="[Open(\xe9)]";
    CHECK(DdeClientTransaction(command,sizeof(command),conversation,0,0,0x4050u,100,&result) && result==0x8000u);
    fm2_dde_refuse=1;CHECK(!DdeClientTransaction(command,sizeof(command),conversation,0,0,0x4050u,100,&result));fm2_dde_refuse=0;
    CHECK(DdeDisconnect(conversation) && DdeFreeStringHandle(client,app) && DdeFreeStringHandle(client,topic) && DdeUninitialize(client));
    ui_kernel_schedule(0);ui_kernel_switch(2);CHECK(DdeUninitialize(server_instance));ui_kernel_switch(0);
  }
  peer=1;
  CHECK(fm2_dde_executes==4 && fm2_dde_confirms==2 && fm2_dde_closes==2);
  puts("PASS FM-25 association DDE: real copied cross-process connect/execute/ACK/refusal/disconnect, ANSI/Unicode callbacks and registration string lifetime");
}
extern ATOM W32API RegisterClassW(const WNDCLASSW *);
extern LPARAM W32API PackDDElParam(UINT,uintptr_t,uintptr_t);
/* fx-w32gaps round 2 (raw WM_DDE in w32gaps_round2_test.inc) also unpacks and frees; declared here because
 * ../shell/clients.inc, which declares them too, is left out of U32_TEST_EXTERNAL_MODULES builds (dialogs). */
extern BOOL W32API UnpackDDElParam(UINT,LPARAM,uintptr_t *,uintptr_t *),FreeDDElParam(UINT,LPARAM);
extern DWORD W32API GlobalSize(HANDLE);
#include "w32gaps_test.inc"
extern UINT W32API DdeGetLastError(DWORD);
static unsigned fm2_raw_executes,fm2_raw_closes;
static BOOL fm2_raw_refuse,fm2_raw_drop;
static int fm2_atom_name(ATOM atom,const char *expected) {
  struct w32r_reply r;char text[256];
  return u32_directory(W32R_ATOM_NAME,(HWND)(uintptr_t)atom,0,0,0,"",0,0,&r,text,sizeof(text)) &&
      r.data_bytes && !strcmp(text,expected);
}
static ATOM fm2_atom_add(const char *text) {
  struct w32r_reply r;CHECK(u32_directory(W32R_ATOM_ADD,0,0,0,0,text,0,0,&r,0,0));return (ATOM)r.key;
}
static LRESULT W32API fm2_raw_server(HWND h,UINT m,WPARAM wp,LPARAM lp) {
  if(m==0x3e0u) {
    if(!fm2_atom_name((ATOM)((uintptr_t)lp&65535u),"FM2RAW") ||
       !fm2_atom_name((ATOM)(((uintptr_t)lp>>16)&65535u),"System"))return 0;
    ATOM service=fm2_atom_add("FM2RAW"),topic=fm2_atom_add("System");
    SendMessageA((HWND)wp,0x3e4u,(WPARAM)h,(LPARAM)((DWORD)service|((DWORD)topic<<16)));return 0;
  }
  if(m==0x3e8u) {
    DWORD target_pid=0,client_pid=0;GetWindowThreadProcessId(h,&target_pid);GetWindowThreadProcessId((HWND)wp,&client_pid);
    DWORD origin_pid=0;GetWindowThreadProcessId(windows[0],&origin_pid);
    CHECK(target_pid!=client_pid && client_pid==origin_pid); /* actual raw client identity; copied server-local HGLOBAL */
    fm2_raw_executes++;fm2_raw_block=(HANDLE)lp;
    const void *text=GlobalLock((HANDLE)lp);CHECK(text);
    if(IsWindowUnicode(h)) {
      WCHAR expected[]={'[','O','p','e','n','(',0xe9,')',']',0};
      CHECK(!IsWindowUnicode((HWND)wp) && GlobalSize((HANDLE)lp)==sizeof(expected) && !memcmp(text,expected,sizeof(expected)));
    } else CHECK(!IsWindowUnicode((HWND)wp) && GlobalSize((HANDLE)lp)==10 && !memcmp(text,"[Open(\xe9)]",10));
    GlobalUnlock((HANDLE)lp);
    if(!fm2_raw_drop) {
      LPARAM ack=PackDDElParam(0x3e4u,fm2_raw_refuse?0:0x8000u,(uintptr_t)lp);
      CHECK(PostMessageA((HWND)wp,0x3e4u,(WPARAM)h,ack));
    }
    return 0;
  }
  if(m==0x3e1u) {fm2_raw_closes++;CHECK(PostMessageA((HWND)wp,m,(WPARAM)h,0));return 0;}
  return DefWindowProcA(h,m,wp,lp);
}
static void test_raw_association_dde(void) {
  for(unsigned wide=0;wide<2;wide++) {
    ui_kernel_switch(2);HWND target;
    if(wide) {
      static const WCHAR name[]={'F','M','2','R','a','w','W',0},title[]={0};
      WNDCLASSW cls={.lpfnWndProc=fm2_raw_server,.lpszClassName=name};CHECK(RegisterClassW(&cls));
      target=CreateWindowExW(0,name,title,0x80000000u,0,0,1,1,0,0,0,0);
    } else {
      WNDCLASSA cls={.lpfnWndProc=fm2_raw_server,.lpszClassName="FM2RawA"};CHECK(RegisterClassA(&cls));
      target=CreateWindowExA(0,cls.lpszClassName,"",0x80000000u,0,0,1,1,0,0,0,0);
    }
    CHECK(target);ui_kernel_switch(0);DWORD client=0;CHECK(!DdeInitializeA(&client,fm2_dde_client,0x10,0));
    uintptr_t app=DdeCreateStringHandleA(client,"FM2RAW",1004),topic=DdeCreateStringHandleA(client,"System",1004);
    peer=2;ui_kernel_schedule(wg2_schedule);uintptr_t conversation=DdeConnect(client,app,topic,0);CHECK(conversation);
    char command[]="[Open(\xe9)]";DWORD result=0;
    CHECK(DdeClientTransaction(command,sizeof(command),conversation,0,0,0x4050u,100,&result) && result==0x8000u);
    fm2_raw_refuse=1;CHECK(!DdeClientTransaction(command,sizeof(command),conversation,0,0,0x4050u,100,&result));fm2_raw_refuse=0;
    unsigned free_before=fm2_raw_block_frees;
    fm2_raw_drop=1;CHECK(!DdeClientTransaction(command,sizeof(command),conversation,0,0,0x4050u,10,&result));fm2_raw_drop=0;
    CHECK(DdeGetLastError(client)==0x4005u && fm2_raw_block_frees==free_before);
    CHECK(DdeDisconnect(conversation) && DdeFreeStringHandle(client,app) && DdeFreeStringHandle(client,topic) && DdeUninitialize(client));
    CHECK(fm2_raw_block_frees==free_before+1);fm2_raw_block=0;
    ui_kernel_schedule(0);ui_kernel_switch(2);CHECK(DestroyWindow(target));ui_kernel_switch(0);
  }
  peer=1;
  CHECK(fm2_raw_executes==6 && fm2_raw_closes==2);
  puts("PASS FM-25 raw DDE: original WNDPROC INITIATE/EXECUTE/ACK/TERMINATE, copied cross-process payloads, server-local ANSI/Unicode HGLOBAL, refusal and timeout cleanup");
}
/* fx-w32user (win16beta review r1 F7): DDE lParam pairs. Wine 10.0
 * dlls/user32/dde_misc.c packs only ACK/ADVISE/DATA/POKE (a GMEM_DDESHARE
 * block whose every access the global heap serializes), EXECUTE as its
 * HGLOBAL and every other message as two words; ReuseDDElParam keeps a pair
 * reused for a pair message. A freed pair fails to unpack (Wine: GlobalLock
 * of a freed block) and its lParam never names a later pair. Then four real
 * host threads, each with its own USER thread id, pack, unpack, hand pairs
 * to the next thread as a posted message's receiver would (it unpacks and
 * frees) and check every value they read. */
extern LPARAM W32API ReuseDDElParam(LPARAM,UINT,UINT,uintptr_t,uintptr_t);
#define DDEP_THREADS 4u
#define DDEP_ROUNDS 20000u
static _Thread_local DWORD ddep_host_tid;
static DWORD ddep_tid(void) { return ddep_host_tid ? ddep_host_tid : ui_kernel_tid(); }
static void ddep_pause(DWORD n) { (void)n; sched_yield(); }
static LPARAM ddep_box[DDEP_THREADS];      /* thread k's outbox, read by thread k+1; 0: empty */
/* Per thread: [0] a live pair unpacked wrong or not at all, [1] a freed ACK
 * pair unpacked (read as two atoms), [2] a freed ADVISE/DATA/POKE pair
 * unpacked (its lParam names a later pair: ABA), [3] a failed unpack left its
 * outputs. */
#define DDEP_KINDS 4u
static unsigned ddep_bad[DDEP_THREADS][DDEP_KINDS],ddep_handed[DDEP_THREADS];
static void ddep_freed(UINT m,LPARAM lp,unsigned bad[DDEP_KINDS]) {
  uintptr_t lo=1,hi=1;
  if(UnpackDDElParam(m,lp,&lo,&hi))bad[m==0x3e4u?1:2]++;
  else if(lo || hi)bad[3]++;   /* Wine: both outputs 0 */
}
static void ddep_take(LPARAM lp,unsigned sender,unsigned bad[DDEP_KINDS]) {
  uintptr_t lo=1,hi=1;
  if(!UnpackDDElParam(0x3e5u,lp,&lo,&hi) || lo>>24!=sender || hi!=(~lo&0xffffffffu)){bad[0]++;return;}
  CHECK(FreeDDElParam(0x3e5u,lp));ddep_freed(0x3e5u,lp,bad);
}
static void *ddep_worker(void *arg) {
  unsigned k=(unsigned)(uintptr_t)arg,from=(k+DDEP_THREADS-1)%DDEP_THREADS,bad[DDEP_KINDS]={0,0,0,0},handed=0;
  static const UINT kinds[4]={0x3e2u,0x3e4u,0x3e5u,0x3e7u};
  ddep_host_tid=0x7fff0100u+k;
  for(unsigned i=0;i<DDEP_ROUNDS;i++) {
    UINT m=kinds[i&3];uintptr_t value=((uintptr_t)k<<24)|i,lo=0,hi=0;
    LPARAM lp=PackDDElParam(m,value,~value&0xffffffffu);
    if(!lp || !UnpackDDElParam(m,lp,&lo,&hi) || lo!=value || hi!=(~value&0xffffffffu)){bad[0]++;if(lp)FreeDDElParam(m,lp);continue;}
    LPARAM empty=0;
    if((i&1) && __atomic_compare_exchange_n(&ddep_box[k],&empty,lp,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))handed++;
    else {CHECK(FreeDDElParam(m,lp));ddep_freed(m,lp,bad);}
    LPARAM got=__atomic_exchange_n(&ddep_box[from],0,__ATOMIC_ACQ_REL);
    if(got)ddep_take(got,from,bad);
  }
  for(unsigned j=0;j<DDEP_KINDS;j++)ddep_bad[k][j]=bad[j];
  ddep_handed[k]=handed;
  return 0;
}
static void test_dde_pairs(void) {
  /* Four threads with their own USER thread ids, first. */
  DWORD (*saved_tid)(void)=u32_backend.tid;void (*saved_pause)(DWORD)=u32_backend.pause;
  u32_backend.tid=ddep_tid;u32_backend.pause=ddep_pause;
  pthread_t threads[DDEP_THREADS];
  for(unsigned k=0;k<DDEP_THREADS;k++){ddep_box[k]=0;CHECK(!pthread_create(&threads[k],0,ddep_worker,(void *)(uintptr_t)k));}
  for(unsigned k=0;k<DDEP_THREADS;k++)CHECK(!pthread_join(threads[k],0));
  u32_backend.tid=saved_tid;u32_backend.pause=saved_pause;
  unsigned bad[DDEP_KINDS]={0,0,0,0},handed=0;
  for(unsigned k=0;k<DDEP_THREADS;k++) {
    for(unsigned j=0;j<DDEP_KINDS;j++)bad[j]+=ddep_bad[k][j];
    handed+=ddep_handed[k];
    if(ddep_box[k]){ddep_take(ddep_box[k],k,bad);ddep_box[k]=0;}
  }
  printf("TRACE fx-w32user DDE pairs threads=%u rounds=%u handed=%u live_wrong=%u freed_ack_unpacked=%u freed_pair_unpacked=%u outputs_left=%u\n",
         DDEP_THREADS,DDEP_ROUNDS,handed,bad[0],bad[1],bad[2],bad[3]);
  CHECK(!bad[0] && !bad[1] && !bad[2] && !bad[3] && handed);
  uintptr_t lo=0,hi=0;
  /* Packing per message (Wine PackDDElParam/UnpackDDElParam). */
  CHECK(PackDDElParam(0x3e8u,5,0x1234)==0x1234 && UnpackDDElParam(0x3e8u,0x1234,&lo,&hi) && !lo && hi==0x1234);
  static const UINT words[]={0x3e0u,0x3e1u,0x3e3u,0x3e6u};
  for(unsigned i=0;i<sizeof(words)/sizeof(words[0]);i++) {
    LPARAM lp=PackDDElParam(words[i],1,0xc123);lo=hi=0;
    CHECK(lp==(LPARAM)0xc1230001u && UnpackDDElParam(words[i],(LPARAM)0xc1230001u,&lo,&hi) && lo==1 && hi==0xc123);
    CHECK(FreeDDElParam(words[i],lp) && UnpackDDElParam(words[i],lp,&lo,&hi) && lo==1 && hi==0xc123);
  }
  CHECK(!PackDDElParam(0x3e3u,0,0));   /* UNADVISE (0,0): every link of the conversation */
  /* The ACK answering WM_DDE_INITIATE carries two atoms, never packed. */
  CHECK(UnpackDDElParam(0x3e4u,(LPARAM)0xc002c001u,&lo,&hi) && lo==0xc001 && hi==0xc002);
  /* A pair: full-width values, optional outputs, reuse in place. */
  LPARAM pair=PackDDElParam(0x3e5u,0x89abcdefu,0x40000000u);
  CHECK(pair && UnpackDDElParam(0x3e5u,pair,&lo,&hi) && lo==0x89abcdefu && hi==0x40000000u && UnpackDDElParam(0x3e5u,pair,0,0));
  CHECK(ReuseDDElParam(pair,0x3e5u,0x3e4u,0x8000u,0xc777u)==pair && UnpackDDElParam(0x3e4u,pair,&lo,&hi) && lo==0x8000u && hi==0xc777u);
  CHECK(ReuseDDElParam(pair,0x3e4u,0x3e8u,0,0x5555u)==0x5555);
  lo=hi=1;CHECK(!UnpackDDElParam(0x3e4u,pair,&lo,&hi) && !lo && !hi && GetLastError()==87);
  /* A freed ACK pair fails as Wine's GlobalLock of a freed block does; its
   * words are no atoms to read. */
  LPARAM ack=PackDDElParam(0x3e4u,0x8000u,0xc010u);CHECK(ack && FreeDDElParam(0x3e4u,ack));
  lo=hi=1;CHECK(!UnpackDDElParam(0x3e4u,ack,&lo,&hi) && !lo && !hi);
  /* No ABA: the slot of a freed pair is reused, its lParam never again. */
  LPARAM stale=PackDDElParam(0x3e5u,1,2);CHECK(stale && FreeDDElParam(0x3e5u,stale));
  for(unsigned i=0;i<4096;i++) {
    LPARAM lp=PackDDElParam(0x3e5u,i,i);CHECK(lp && lp!=stale);
    CHECK(!UnpackDDElParam(0x3e5u,stale,&lo,&hi));CHECK(FreeDDElParam(0x3e5u,lp));
  }
  /* Every slot came back: 64 pairs fit, the 65th fails with error 8. */
  LPARAM all[64];
  for(unsigned i=0;i<64;i++){all[i]=PackDDElParam(0x3e7u,i,i);CHECK(all[i]);}
  CHECK(!PackDDElParam(0x3e7u,64,64) && GetLastError()==8);
  for(unsigned i=0;i<64;i++)CHECK(FreeDDElParam(0x3e7u,all[i]));
  puts("PASS fx-w32user DDE pairs: Wine packing per message, reuse in place, freed pairs fail without ABA, four threads pack/hand off/unpack/free under the USER lock");
}

#ifndef U32_TEST_EXTERNAL_MODULES
extern void app16_shell_fs(struct ws_fs *) __attribute__((weak));
void host_app_shell_init(const char *root) {
  static char programs[1024],windows[1024];struct ws_fs fs;if(app16_shell_fs)app16_shell_fs(&fs);else ws_posix_fs(&fs);
  snprintf(programs,sizeof(programs),"%s/C/WINDOWS/Start Menu/Programs",root);
  snprintf(windows,sizeof(windows),"%s/C/WINDOWS",root);
  struct ws_config config={programs,windows};server.shell=ws_create(&fs,&config,&server);CHECK(server.shell);
  server.shell_call=ws_call;server.shell_exit=ws_exit;
}
void host_app_shell_done(void) {ws_destroy(server.shell);server.shell=0;server.shell_call=0;server.shell_exit=0;}
#endif
static unsigned gaps_events;
static _Thread_local DWORD gaps_host_tid;
static unsigned gaps_helper_done;
static DWORD gaps_tid(void) { return gaps_host_tid ? gaps_host_tid : ui_kernel_tid(); }
static void *gaps_helper(void *unused)
{
  (void)unused; gaps_host_tid=0x7ffffffe;
  CHECK(!IsWindow(0)); /* acquires USER on a different real host thread */
  __atomic_store_n(&gaps_helper_done,1,__ATOMIC_RELEASE);
  return 0;
}
static void gaps_callback_helper(void)
{
  pthread_t helper; __atomic_store_n(&gaps_helper_done,0,__ATOMIC_RELEASE);
  CHECK(!pthread_create(&helper,0,gaps_helper,0));
  for(unsigned ms=0;ms<2000 && !__atomic_load_n(&gaps_helper_done,__ATOMIC_ACQUIRE);ms++) usleep(1000);
  CHECK(__atomic_load_n(&gaps_helper_done,__ATOMIC_ACQUIRE));
  CHECK(!pthread_join(helper,0));
}
static DWORD gaps_event_tid;
static void W32API gaps_callback(HANDLE hook,DWORD event,HWND window,LONG object,LONG child,DWORD tid,DWORD time)
{
  CHECK(hook && event==0x8005 && window==(HWND)(uintptr_t)0x1234 && object==-4 && child==7);
  CHECK(tid==9876 && time==123 && u32_tid()==gaps_event_tid);gaps_events++;
  gaps_callback_helper();
}
static void W32API gaps_incontext(HANDLE h,DWORD event,HWND w,LONG object,LONG child,DWORD tid,DWORD time)
{
  (void)h;(void)event;(void)w;(void)object;(void)child;(void)tid;(void)time;
  gaps_callback_helper();
}
static void test_gaps_events(void)
{
  DWORD (*saved_tid)(void)=u32_backend.tid; u32_backend.tid=gaps_tid;
  gaps_event_tid=u32_tid();gaps_events=0;
  HANDLE hook=SetWinEventHook(0x8005,0x8005,0,gaps_callback,4567,9876,2);
  CHECK(hook);
  /* An emitter in another host process has no local hooks. Its documented
   * IsWinEventHookInstalled guard must still let NotifyWinEvent publish. */
  int pipefd[2]; CHECK(!pipe(pipefd)); pid_t emitter=fork(); CHECK(emitter>=0);
  if (!emitter) {
    close(pipefd[0]); u32_winevent_cleanup(0);
    unsigned before=gaps_publications;
    if (IsWinEventHookInstalled(0x8005)) NotifyWinEvent(0x8005,0,-4,0);
    char published=gaps_publications>before;
    CHECK(write(pipefd[1],&published,1)==1); close(pipefd[1]); _exit(0);
  }
  close(pipefd[1]); char published=0; CHECK(read(pipefd[0],&published,1)==1);close(pipefd[0]);
  int status;CHECK(waitpid(emitter,&status,0)==emitter && status==0 && published);
  uint32_t event[]={0x8005,0x1234,(DWORD)-4,7,9876,123,4567};
  u32_winevent_receive(event);u32_winevent_receive(event);CHECK(!gaps_events);
  MSG message;PeekMessageA(&message,0,0,0,PM_REMOVE);CHECK(gaps_events==2);
  event[6]=u32_pid();u32_winevent_receive(event);PeekMessageA(&message,0,0,0,PM_REMOVE);CHECK(gaps_events==2);
  event[6]=4567;u32_winevent_receive(event);CHECK(UnhookWinEvent(hook));
  PeekMessageA(&message,0,0,0,PM_REMOVE);CHECK(gaps_events==2);
  HANDLE immediate=SetWinEventHook(0x8006,0x8006,(HINSTANCE)(uintptr_t)1,gaps_incontext,0,0,4);
  CHECK(immediate);u32_lock();u32_lock();NotifyWinEvent(0x8006,0,-4,0);
  UINT depth=u32_suspend();CHECK(depth==2);u32_resume(depth);u32_unlock(0);u32_unlock(0);
  CHECK(UnhookWinEvent(immediate)); u32_backend.tid=saved_tid;
  puts("PASS fx-rfix-gaps WinEvents: real callback/helper threads, recursive lock restoration, separate-process guarded emitter");
  puts("PASS fx-gaps-a external accessibility callbacks: ordered deferred delivery, emitter identity, filters and unhook cancellation");
}

/* fx-t23logs X1: no WinEvent publication while the desktop says that nobody
 * subscribes. Windows calls no hook when none is installed (Microsoft Learn,
 * IsWinEventHookInstalled: never a false negative; Wine 10.0
 * dlls/win32u/hook.c NtUserNotifyWinEvent returns before the server request
 * when is_hooked(WH_WINEVENT) is false, and is_hooked answers TRUE while the
 * count is unknown). The fixture desktop behaves as apps/desktop/client.c:
 * a subscription change is queued before its SUBSCRIBE's RESULT. */
static BOOL x1_desktop_silent;
static UINT x1_incontext_calls;
static void x1_state(unsigned listening) {
  CHECK(in_tail - in_head < 256);
  struct ciuki_message *m = &incoming[in_tail++ % 256];
  desk_v3_message(m, DESK_ACCESS_LISTENERS, 4, 0, 0, 0);
  desk_put32(m->data + 16, listening);
}
static void x1_reply(const struct ciuki_message *sent, BOOL after_result) {
  if (!after_result && !x1_desktop_silent && sent->data[1] == DESK_ACCESS_SUBSCRIBE)
    x1_state(desk_get32(sent->data + 16));
}
static void W32API x1_incontext(HANDLE h, DWORD event, HWND w, LONG object, LONG child, DWORD tid, DWORD time) {
  (void)h; (void)w; (void)object; (void)child; (void)tid; (void)time;
  CHECK(event == 0x8006); x1_incontext_calls++;
}
static void W32API x1_never(HANDLE h, DWORD event, HWND w, LONG object, LONG child, DWORD tid, DWORD time) {
  (void)h; (void)event; (void)w; (void)object; (void)child; (void)tid; (void)time;
  CHECK(0);
}
static unsigned x1_published(DWORD event) {
  unsigned before = gaps_publications;
  NotifyWinEvent(event, 0, -4, 0);
  return gaps_publications - before;
}
static void test_t23logs_listeners(void) {
  void (*saved_hook)(const struct ciuki_message *, BOOL) = desk_reply_hook;
  desk_reply_hook = x1_reply;
  CHECK(u32_connect());
  u32_pump();
  /* 1. A connection the desktop has not told yet publishes. */
  CHECK(x1_published(0x8005) == 1 && IsWinEventHookInstalled(0x8005));
  /* 2. Nobody subscribes: NotifyWinEvent and USER's own events publish
   * nothing; the shape of boot 58's Configure page (a page, 13 controls,
   * shown, hidden, destroyed) sends no DESK_ACCESS_PUBLISH. */
  x1_state(0); u32_pump();
  CHECK(!x1_published(0x8005) && !IsWinEventHookInstalled(0x8005));
  unsigned before = gaps_publications;
  HWND page = CreateWindowExA(0, "USER fixture", "page", WS_VISIBLE | WS_CAPTION, 10, 10, 220, 120, 0, 0, 0, 0);
  CHECK(page);
  for (UINT i = 0; i < 13; i++)
    CHECK(CreateWindowExA(0, "USER fixture", "control", WS_CHILD | WS_VISIBLE, 4 + 16 * (int)i, 4, 14, 14, page,
                          (HMENU)(uintptr_t)(100 + i), 0, 0));
  ShowWindow(page, 0 /* SW_HIDE */); ShowWindow(page, 5 /* SW_SHOW */);
  CHECK(DestroyWindow(page));
  CHECK(gaps_publications == before);
  /* 3. This process subscribes (an in-context hook): the desktop's 1 is read
   * before SetWinEventHook returns, so its next event is published, and the
   * in-context hook runs once. */
  x1_incontext_calls = 0;
  HANDLE hook = SetWinEventHook(0x8006, 0x8006, (HINSTANCE)(uintptr_t)1, x1_incontext, 0, 0, 4);
  CHECK(hook && IsWinEventHookInstalled(0x8006));
  CHECK(x1_published(0x8006) == 1 && x1_incontext_calls == 1);
  u32_pump(); CHECK(x1_incontext_calls == 1);   /* its own echo is not delivered again */
  /* 4. Unhooked: the desktop's 0 is read before UnhookWinEvent returns. */
  CHECK(UnhookWinEvent(hook));
  CHECK(!x1_published(0x8006) && !IsWinEventHookInstalled(0x8006));
  /* 5. Another program subscribes and unsubscribes: the states apply in
   * order at the next retrieval; an unread state is not applied yet. */
  x1_state(1); x1_state(0); u32_pump(); CHECK(!x1_published(0x8005));
  x1_state(0); x1_state(1); u32_pump(); CHECK(x1_published(0x8005) == 1);
  x1_state(0); CHECK(x1_published(0x8005) == 1);
  u32_pump(); CHECK(!x1_published(0x8005));
  /* 6. A hook of this process is never a false negative, even before the
   * desktop's state arrives. */
  x1_desktop_silent = 1;
  hook = SetWinEventHook(0x8007, 0x8007, 0, x1_never, 0, 0, 0);
  CHECK(hook && IsWinEventHookInstalled(0x8007));
  CHECK(UnhookWinEvent(hook));
  x1_desktop_silent = 0;
  CHECK(!IsWinEventHookInstalled(0x8007));
  /* 7. A new desktop (shell restart): the connection publishes until the new
   * desktop has told it (this fixture's HELLO answer carries no state). */
  int32_t (*previous_call)(void *, uint32_t) = u32_backend.call;
  u32_backend.call = shell_backend_call; shell_reconnects = 0;
  u32_desktop.disconnected = 1;
  u32_shell_changed(0x1234ab01); u32_pump();
  CHECK(!u32_desktop.disconnected && shell_reconnects == 1);
  u32_backend.call = previous_call;
  CHECK(x1_published(0x8005) == 1 && IsWinEventHookInstalled(0x8005));
  u32_pump();
  desk_reply_hook = saved_hook;
  puts("PASS fx-t23logs X1 USER: publishes until told, nothing (NotifyWinEvent, a page of 13 controls) while nobody subscribes, "
       "its own subscription read before SetWinEventHook/UnhookWinEvent return, states applied in order, no false negative "
       "for its own hook, a reconnected desktop starts unknown");
}

/* fx-w32first: w32srv round trips of a dialog's creation. Each control's
 * directory record is created complete (parent, owner, style, class) by
 * WINDOW_ALLOC and its creation changes (WM_NCCREATE text, the show) reach
 * w32srv once, before WM_INITDIALOG, in one WINDOW_SET: two exchanges per
 * control (before: ALLOC, the first SET, the text SET and the visibility
 * SET, four, each taking three packet exchanges on the wire). */
extern UINT u32_sync_rpcs;
static DWORD w32first_dialog, w32first_init_visible, w32first_init_titled;
static BOOL directory_record(HWND h, struct w32r_window *v, char *title) {
  struct { struct w32r_request r; char empty[2]; } q = {{.version = 1, .op = W32R_WINDOW_GET,
      .key = U32_PTR(h), .path_bytes = 1, .name_bytes = 1}, {0, 0}};
  static uint8_t out[W32R_MAX]; /* the directory answers into a W32R_MAX reply */
  size_t total = 0;
  if (wr_dispatch(&server, 999, &q, sizeof(q.r) + 2, out, sizeof(out), &total)) return 0;
  struct w32r_reply r; memcpy(&r, out, sizeof(r));
  if (r.error || r.data_bytes < sizeof(*v) + 1) return 0;
  memcpy(v, out + sizeof(r), sizeof(*v));
  snprintf(title, 64, "%s", (const char *)out + sizeof(r) + sizeof(*v));
  return 1;
}
static intptr_t W32API w32first_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  (void)wp; (void)lp;
  if (m == WM_INITDIALOG) {
    /* Another process (here: the directory read directly) already sees every
     * control complete when the dialog procedure first runs. */
    struct w32r_window v; char title[64];
    HWND c = GetDlgItem(h, 105);
    w32first_dialog = U32_PTR(h);
    if (directory_record(c, &v, title)) {
      w32first_init_visible = v.parent == U32_PTR(h) && (v.flags & WS_VISIBLE) && (v.flags & WS_CHILD);
      w32first_init_titled = !strcmp(title, "Item 5");
    }
    return 1;
  }
  return 0;
}
static void test_progress_notifications(void) {
  WNDCLASSA cls={.lpfnWndProc=DefWindowProcA,.lpszClassName="Progress notification fixture"};
  CHECK(RegisterClassA(&cls));
  HWND h=CreateWindowExA(0,cls.lpszClassName,"Progress",WS_CAPTION,10,10,80,80,0,0,0,0);
  CHECK(h);u32_pump();
  struct u32_window *w=u32_window(h);
  unsigned from=outgoing_count;
  uint8_t damage[16]={0};desk_put32(damage+8,1);desk_put32(damage+12,1);
  for(unsigned i=0;i<512;i++) {
    CHECK(u32_wire(w,DESK_DAMAGE,damage,sizeof(damage),-1));
    CHECK(!desk_get32(outgoing[outgoing_count-1].data+4));
  }
  CHECK(outgoing_count==from+512 && in_head==in_tail);
  CHECK(SetWindowTextA(h,"Progress complete"));
  CHECK(DestroyWindow(h));discard();CHECK(UnregisterClassA(cls.lpszClassName,0));
  puts("PASS fx-instmore USER progress: 512 paints without pumping, zero notification tokens, subsequent request works");
}
/* fx-hlperf3 item 3: a resize carries the old bits to the top left of the
 * new surface and lays the paper (here COLOR_BTNFACE: a class without a
 * background brush) everywhere else; desktop.c surface_carry now writes the
 * paper into at most two rows and copies it, instead of one call per pixel.
 * The procedure erases nothing, so the surface shows what was carried. */
static LRESULT W32API hlperf3_paper_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
  if (msg == WM_ERASEBKGND)
    return 1;
  return DefWindowProcA(h, msg, wp, lp);
}
static void test_hlperf3_resize_paper(void) {
  WNDCLASSA cls = {.lpfnWndProc = hlperf3_paper_proc, .lpszClassName = "hlperf3 paper"};
  CHECK(RegisterClassA(&cls));
  static const struct { int w0, h0, w1, h1; } step[] = { { 64, 48, 200, 120 }, { 200, 120, 90, 160 }, { 90, 160, 40, 30 } };
  HWND h = CreateWindowExA(0, "hlperf3 paper", "paper", WS_POPUP | WS_VISIBLE, 10, 10, step[0].w0, step[0].h0, 0, 0, 0, 0);
  CHECK(h);
  DWORD c = GetSysColor(15 /* COLOR_BTNFACE */);
  uint32_t paper = (c & 0xff) << 16 | (c & 0xff00) | (c >> 16 & 0xff);
  unsigned checked = 0;
  wp_desktop_window = u32_window(h);
  desk_reply_hook = wp_desktop; /* the desktop answers each placement (winpos_test.inc) */
  discard();
  for (unsigned k = 0; k < sizeof(step) / sizeof(step[0]); k++) {
    struct u32_window *w = u32_window(h);
    CHECK(w && w->surface.pixels && w->surface.format == U32_SURFACE_XRGB8888 &&
          w->surface.width == (DWORD)step[k].w0 && w->surface.height == (DWORD)step[k].h0);
    for (int y = 0; y < step[k].h0; y++)
      for (int x = 0; x < step[k].w0; x++)
        ((uint32_t *)w->surface.pixels)[y * (w->surface.pitch / 4) + x] = 0x800000u | (uint32_t)(k << 16) | (uint32_t)(y << 8) | (uint32_t)x;
    CHECK(SetWindowPos(h, 0, 0, 0, step[k].w1, step[k].h1, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE));
    w = u32_window(h);
    CHECK(w && w->surface.pixels && w->surface.width == (DWORD)step[k].w1 && w->surface.height == (DWORD)step[k].h1);
    for (int y = 0; y < step[k].h1; y++)
      for (int x = 0; x < step[k].w1; x++) {
        uint32_t px = ((const uint32_t *)w->surface.pixels)[y * (w->surface.pitch / 4) + x] & 0xffffffu;
        BOOL kept = x < step[k].w0 && y < step[k].h0;
        CHECK(px == (kept ? (0x800000u | (uint32_t)(k << 16) | (uint32_t)(y << 8) | (uint32_t)x) : paper));
        checked++;
      }
  }
  desk_reply_hook = 0;
  wp_desktop_window = 0;
  CHECK(DestroyWindow(h));
  discard();
  CHECK(UnregisterClassA("hlperf3 paper", 0));
  printf("PASS fx-hlperf3 USER resize paper: %u pixels after three resizes (larger, taller and narrower, smaller) "
         "hold the carried bits or the class paper\n", checked);
}
static void test_creation_round_trips(void) {
  enum { CONTROLS = 12 };
  static uint16_t words[1024];
  memset(words, 0, sizeof(words));
  unsigned at = 0;
  DLGTEMPLATE header = {.style = WS_POPUP | WS_CAPTION | DS_MODALFRAME, .cdit = CONTROLS, .cx = 200, .cy = 140};
  memcpy(words, &header, 18); at = 9;
  words[at++] = 0; words[at++] = 0; /* no menu, default class */
  const char *caption = "Round trips";
  for (const char *p = caption; *p; p++) words[at++] = (uint16_t)*p;
  words[at++] = 0;
  for (unsigned i = 0; i < CONTROLS; i++) {
    if (at & 1) at++; /* DWORD alignment */
    DLGITEMTEMPLATE item = {.style = WS_CHILD | WS_VISIBLE | (i % 3 == 2 ? WS_BORDER : 0), .x = 4,
                            .y = (int16_t)(4 + 10 * i), .cx = 80, .cy = 9, .id = (uint16_t)(100 + i)};
    memcpy(words + at, &item, 18); at += 9;
    words[at++] = 0xffff; words[at++] = (uint16_t)(0x80 + i % 3); /* BUTTON, EDIT, STATIC */
    char text[16]; snprintf(text, sizeof(text), "Item %u", i);
    for (const char *p = text; *p; p++) words[at++] = (uint16_t)*p;
    words[at++] = 0;
    words[at++] = 0; /* no creation data */
  }
  CHECK(at < sizeof(words) / sizeof(words[0]));
  for (unsigned pass = 0; pass < 2; pass++) {
    /* The first pass registers the predefined classes (one atom each). */
    UINT before = exchanges, sets = u32_sync_rpcs;
    w32first_init_visible = w32first_init_titled = 0;
    HWND dlg = CreateDialogIndirectParamA(0, (const DLGTEMPLATE *)words, 0, w32first_proc, 0);
    CHECK(dlg && w32first_dialog == U32_PTR(dlg));
    CHECK(w32first_init_visible && w32first_init_titled);
    UINT used = exchanges - before, set_rpcs = u32_sync_rpcs - sets;
    printf("TRACE fx-w32first dialog creation pass=%u controls=%u exchanges=%u window_sets=%u\n",
           pass, CONTROLS, used, set_rpcs);
    if (pass) {
      /* One ALLOC and one SET per control; the dialog: ALLOC and its text. */
      CHECK(set_rpcs == CONTROLS + 1);
      CHECK(used == 2 * (CONTROLS + 1));
    }
    struct w32r_window v; char title[64];
    CHECK(directory_record(GetDlgItem(dlg, 111), &v, title));
    CHECK(v.parent == U32_PTR(dlg) && (v.flags & WS_VISIBLE) && !strcmp(title, "Item 11"));
    CHECK(directory_record(dlg, &v, title) && !v.parent && !strcmp(title, "Round trips"));
    /* After creation a change is sent at once again. */
    sets = u32_sync_rpcs;
    CHECK(SetWindowTextA(GetDlgItem(dlg, 100), "Changed"));
    CHECK(u32_sync_rpcs == sets + 1);
    CHECK(directory_record(GetDlgItem(dlg, 100), &v, title) && !strcmp(title, "Changed"));
    CHECK(DestroyWindow(dlg));
  }
  CHECK(!u32_sync_deferred);
  puts("PASS fx-w32first dialog creation: complete ALLOC records, one directory update per control before WM_INITDIALOG");
}
#include "modeseam_test.inc"
#include "hlreturn_test.inc"
#include "hlfps_test.inc" /* fx-hlfps */
#ifdef HLMENU9_REPLAY
extern void host_hm9_ddraw_release(void *);
#include "hlmenu9_r5_test.inc"
#ifdef HLPAINT3_USER
#include "hlpaint3_test.inc"
#endif
#endif
static void run(void) {
  win98_text_surface();
  puts("STEP init");
  ui_kernel_init();
  puts("STEP server");
  struct wr_io io;
  /* Server state directory. CIUKI_USER32_STATE_ROOT gives one invocation a private root, so that a caller
     cleaning up after it cannot remove the live state of another USER fixture running beside it in the
     parallel host sweep (test_fullscreen_startup removed test_hlmenu6_r12's state, 2026-12-24). */
  char dir[200];
  const char *state_root = getenv("CIUKI_USER32_STATE_ROOT");
  CHECK(snprintf(dir, sizeof dir, "%s/state-XXXXXX",
                 state_root && *state_root ? state_root : "build/host/win32/user32") < (int)sizeof dir);
  CHECK(mkdtemp(dir));
  wr_posix_io(&io, dir);
  CHECK(wr_init(&server, &io, 0));
  server.session_notify=ui_kernel_session_notify;
  struct u32_backend backend = {ui_kernel_call, w32r_gate,     w32r_exchange,
                                ui_kernel_tid,  ui_kernel_pid, ui_kernel_ticks,
                                surface,        drop,          ui_kernel_pause,
                                release_descriptor, 0 /* yield: this fixture charges a tick per schedule */,
                                fixture_queue_status /* fx-q3msg */};
  u32_set_backend(&backend);
  extern void test_w16apps(void) __attribute__((weak));
  if(test_w16apps) {
    host_modules=1;u32_set_gdi(0);test_w16apps();wr_destroy(&server);
    for(unsigned i=0;i<2;i++){char path[256];snprintf(path,sizeof(path),"%s/SERVICE.CRS.%u",dir,i);unlink(path);}
    rmdir(dir);ui_kernel_finish();puts("PASS production Win16 application fixture");return;
  }
  if(getenv("CIUKI_HLMENU6_ONLY")){
    test_hlmenu6(getenv("CIUKI_HLMENU6_ONLY"));
    wr_destroy(&server);ui_kernel_finish();return;
  }
#ifdef HLMENU9_REPLAY
  if(getenv("CIUKI_HLMENU9_ONLY")) {
    const char *which=getenv("CIUKI_HLMENU9_ONLY");
#ifdef HLPAINT3_USER
    if(!strcmp(which,"paint3"))test_hlpaint3();
    else
#endif
    if(!strncmp(which,"r5-",3))test_hlmenu9_r5(which);
    else if(!strncmp(which,"r4-",3))test_hlmenu9_r4(which);
    else if(!strncmp(which,"r3-",3))test_hlmenu9_r3(which);
    else if(!strncmp(which,"r2-",3))test_hlmenu9_r2(which);
    else test_hlmenu9(which);
    wr_destroy(&server);ui_kernel_finish();return;
  }
#endif
#ifdef HLMENU7_WORK
  if(getenv("CIUKI_HLMENU7_ONLY")){
    test_hlmenu7(getenv("CIUKI_HLMENU7_ONLY"));
    wr_destroy(&server);ui_kernel_finish();return;
  }
#endif
  if(getenv("CIUKI_HLRETURN_ONLY")){
    test_hlreturn(getenv("CIUKI_HLRETURN_ONLY"));
    wr_destroy(&server);ui_kernel_finish();return;
  }
  if(getenv("CIUKI_HLFPS_ONLY")){ /* fx-hlfps: the GoldSrc frame replay */
    test_hlfps(getenv("CIUKI_HLFPS_ONLY"));
    wr_destroy(&server);ui_kernel_finish();return;
  }
  if(getenv("CIUKI_HLMENU5_ONLY")){
    test_hlmenu5(getenv("CIUKI_HLMENU5_ONLY"));
    wr_destroy(&server);ui_kernel_finish();return;
  }
  if(getenv("CIUKI_MODESEAM_ONLY")){
    /* fx-modeseam round 2: the USER cases alone (the round 1 comparison). */
    const char *only=getenv("CIUKI_MODESEAM_ONLY");
#ifdef MODESEAM_CHAIN
    if(!strcmp(only,"chain"))test_modeseam_chain();
#endif
    if(!strcmp(only,"all") || !strcmp(only,"registry"))test_modeseam_registry();
    if(!strcmp(only,"all") || !strcmp(only,"calls"))test_modeseam_calls();
    if(!strcmp(only,"all") || !strcmp(only,"m3"))test_modeseam_revoked_cds();
    if(!strcmp(only,"all") || !strcmp(only,"h2"))test_modeseam_refused_cds();
    wr_destroy(&server);ui_kernel_finish();puts("PASS fx-modeseam USER only");return;
  }
  test_input_idle();
  test_queue_status();
  /* Keep the small raster fixture, but use the production region engine:
   * shaped WM_NCPAINT cannot be represented by its old null region slots. */
  if (host_gdi_proc) {
    BOOL saved_modules = host_modules;
    host_modules = 1;
    u32_gdi = 0;
    u32_gdi_ensure();
    if (u32_gdi) {
      test_gdi.region_rects = u32_gdi->region_rects;
      test_gdi.region_set = u32_gdi->region_set;
      test_regions = 1;
    }
    host_modules = saved_modules;
  }
  u32_set_gdi(&test_gdi);
#ifndef U32_TEST_EXTERNAL_MODULES
  /* SetSysColors broadcasts to every top-level window: run before the
   * fixture's other UI threads own windows. */
  test_loadimage_colors();
#endif
  WNDCLASSA cls = {.style = 8,
                   .lpfnWndProc = procedure,
                   .cbClsExtra = 8,
                   .cbWndExtra = 8,
                   .lpszClassName = "USER fixture"};
  puts("STEP classes");
  CHECK(RegisterClassA(&cls));
  CHECK(!RegisterClassA(&cls) && GetLastError() == 1410);
  for (UINT i = 0; i < 3; i++) {
    printf("STEP window %u\n", i);
    ui_kernel_switch(i);
    windows[i] =
        CreateWindowExA(0, "USER fixture", "fixture", WS_VISIBLE | WS_CAPTION,
                        10 + i * 30, 10, 80, 80, 0, 0, 0, 0);
    CHECK(windows[i]);
    /* No pending frame/client paint on any UI thread before idle probes. */
    CHECK(RedrawWindow(windows[i], 0, 0, 0x808 /* RDW_VALIDATE | RDW_NOFRAME */));
  }
  ui_kernel_switch(0);
  if(getenv("CIUKI_HLFINISH_ONLY")){   /* fx-hlfinish: the finish-page case alone */
    test_hlfinish();
    test_helppopup(); /* fx-hostred2c: the same fake window manager */
    for(UINT i=0;i<3;i++){ui_kernel_switch(i);CHECK(DestroyWindow(windows[i]));}
    ui_kernel_switch(0);wr_destroy(&server);ui_kernel_finish();return;
  }
  {
    HWND previous=GetFocus();
    HWND message=CreateWindowExA(0,"USER fixture","",WS_VISIBLE,0,0,0,0,U32_MESSAGE,0,0,0);
    CHECK(message && IsWindow(message) && GetParent(message)==U32_MESSAGE);
    CHECK(!u32_window(message)->wire && !IsWindowVisible(message));
    ShowWindow(message,5 /* SW_SHOW */);
    CHECK(SetWindowPos(message,0,0,0,0,0,SWP_SHOWWINDOW|SWP_NOACTIVATE));
    CHECK(!IsWindowVisible(message) && GetFocus()==previous);
    CHECK(!SetFocus(message) && GetFocus()==previous);
    CHECK(FindWindowExA(U32_MESSAGE,0,"USER fixture","")==message);
    CHECK(FindWindowA("USER fixture","")!=message);
    CHECK(SendMessageA(message,WM_NULL,0,0)==0);
    CHECK(DestroyWindow(message));
    puts("PASS fx-q3shortcut message-only HWND dispatch, discovery, invisibility and no focus");
  }
  child = CreateWindowExA(0, "USER fixture", "child", WS_CHILD | WS_VISIBLE, 5,
                          5, 20, 20, windows[0], (HANDLE)5, 0, 0);
  CHECK(child);
  CHECK(RedrawWindow(child, 0, 0, 0x808 /* RDW_VALIDATE | RDW_NOFRAME */));
  CHECK(SetPropA(child, "property", (HANDLE)42));
  CHECK(GetPropA(child, "property") == (HANDLE)42);
  CHECK(SetWindowLongA(child, 0, 123) == 0 && GetWindowLongA(child, 0) == 123);
  CHECK(GetParent(child) == windows[0]);
  CHECK(GetWindow(windows[0], 5) == child);
  CHECK(!UnregisterClassA("USER fixture", 0) && GetLastError() == 1412);
  test_idle_wait();
  test_idle_timer_race();
  test_idle_nested_session();
  test_idle_service_retries();
  test_idle_desktop_ping();
  test_creating_window_ping();
  test_ping_waits();
  puts("STEP send");
  test_send();
  puts("STEP queues");
  test_queues();
  puts("STEP input");
  test_input();
  test_quake_pump();
  test_creation_typeahead();
  puts("STEP paint");
  test_paint();
  test_uiperf_damage_wire();
  test_damage_before_wait();
  test_placement_directory_traffic();
  test_record_collision();
  puts("STEP clipboard");
  test_clipboard();
  test_clip_render_waits();   /* fx-explorerperf round 5 */
  test_extras();
  test_cbt();
  test_child_paint_validates_parent();
  test_erase_now();
  test_hidden_no_sync_paint();
  test_radio_focus_does_not_check();
  test_show_children_and_create_hidden();
  #ifndef U32_TEST_EXTERNAL_MODULES
  test_help_requests();
  #endif
  test_high_contrast_file();
  test_spi();
  test_gaps_events();
  test_t23logs_listeners();
#ifndef U32_TEST_EXTERNAL_MODULES
  test_g18_shell();
  test_shell_folder();
  test_w32gaps();
  test_shell_about();
#else
  (void)test_w32gaps;   /* fx-integfix11: built here for wg2_schedule (raw association DDE), run by test_user32 only */
#endif
  test_association_dde();
  test_raw_association_dde();
  test_dde_pairs();   /* fx-w32user */
  test_hidden_create();
  test_tooltip_fade_style();
  test_window_icons();
  test_orbz_cursor();
#ifndef U32_TEST_EXTERNAL_MODULES
  test_cursor_files();
  test_icon_files();
  test_bitmap_sections();
#endif
  test_order();
  test_arrange();
  test_zoom_limits();
  test_display();
  test_peek_yield();
  test_gdi_lease_presenter();
  test_hl_presenter(640, 480, 16);
  test_hl_presenter(800, 600, 16);
  test_hl_presenter(800, 600, 32);
  test_hl_primary_surface();
  test_resident_overlapping_windows();
  test_hlblack();
  test_hlblack2();
  test_hlblack3();
  test_hltrain_sections();
  test_hlshell_menu();
  test_hlmenu3(); /* fx-hlmenu3 */
  test_hlmenu4(); /* fx-hlmenu4 */
  test_glerror();
  test_startup_console_cost();
  test_q3load_console();
  test_modeseam_calls();
  test_modeseam_revoked_cds();
  test_modeseam_refused_cds();
  test_quake3();
  test_hltrain();
  test_demoshield_screen_dc();
  test_production_gdi();
  /* Optional adapter replay shares the production USER/GDI transports. */
  extern void test_w16ui(void) __attribute__((weak));
  if (test_w16ui) test_w16ui();
#ifdef U32_TEST_GL
  test_gl_failure();
  test_alttab_gl();
#endif
  test_high_contrast();
  test_g23_appearance();
  test_syscolor_scheme();
  if(getenv("CIUKI_REVFIX_CASE"))test_w98func2(); /* isolate review regressions before MDI */
  test_mdi();
  test_winpos();
  test_w32resize(); /* fx-w32resize */
  test_xprocwin(); /* fx-xprocwin */
  test_wormsmouse_foreign(); /* fx-wormsmouse round 3 */
  test_wormsmouse_window_at(); /* fx-wormsmouse round 4 */
  test_wormsmouse_round4(); /* fx-wormsmouse round 4 */
  test_wormsmouse_round5(); /* fx-wormsmouse round 5 */
  test_wormsmouse_round6(); /* fx-wormsmouse round 6 */
  test_wormsmouse_round7(); /* fx-wormsmouse round 7 */
  test_w98func2();
  test_w32r4();
  test_deactivate_bounded();
  test_machine_font_change();
  test_caret_channel();
  test_scroll_hint();
  test_request_wait_holds_mouse();
  test_hlnew_cds_held_input(); /* fx-hlnew item 1 */
  traces = 0;
  CHECK(DestroyWindow(windows[0]));
  UINT child_destroy = 999, parent_destroy = 999, child_nc = 999, parent_nc = 999;
  for (UINT i = 0; i < traces; i++) {
    if (trace[i].m == WM_DESTROY) {
      if (trace[i].h == child)
        child_destroy = i;
      if (trace[i].h == windows[0])
        parent_destroy = i;
    }
    if (trace[i].m == WM_NCDESTROY) {
      if (trace[i].h == child)
        child_nc = i;
      if (trace[i].h == windows[0])
        parent_nc = i;
    }
  }
  /* q3exec4: WM_DESTROY reaches the window first, while its children
   * still exist, then each child (Microsoft Learn, WM_DESTROY). */
  CHECK(parent_destroy < child_destroy && child_destroy < child_nc &&
        child_nc < parent_nc && parent_nc < 999 && !IsWindow(child));
  printf("TRACE destruction: parent WM_DESTROY, child WM_DESTROY/WM_NCDESTROY, "
         "parent WM_NCDESTROY\n");
  for (UINT i = 1; i < 3; i++) {
    ui_kernel_switch(i);
    CHECK(DestroyWindow(windows[i]));
  }
  ui_kernel_switch(0);
  test_desktop_close();
  test_t23logs_modeless_end(); /* fx-t23logs */
  test_shell_restart();
  test_imm();
  test_modal_prompt_wire();
  test_instfocus();
  test_hlfinish(); /* fx-hlfinish */
  test_helppopup(); /* fx-hostred2c */
  test_b4inst_show_after_create(); /* fx-b4inst */
  test_msgboxindirect(); /* fx-pointprint c33 */
  test_bksp(); /* fx-bksp */
  test_modkeys();
  test_lifecycle();
  test_victim_send_frame();
  test_clip_wait_terminated();
  test_frame_wait_terminated();
  test_class_table();
  CHECK(UnregisterClassA("USER fixture", 0));
  #ifndef U32_TEST_EXTERNAL_MODULES
  shell_clients(dir);
  #endif
  HANDLE process_imm = ImmCreateContext();
  CHECK(process_imm);
  test_creation_round_trips();
  test_hlperf3_resize_paper(); /* fx-hlperf3 */
  test_progress_notifications();
  test_process_exit_detach(); /* process teardown precedes broker teardown */
  CHECK(!ImmSetOpenStatus(process_imm,0));
  clip_destroy(&fixture_clip_store);
  wr_destroy(&server);
  for (unsigned i = 0; i < 2; i++) {
    char path[256];
    snprintf(path, sizeof(path), "%s/SERVICE.CRS.%u", dir, i);
    unlink(path);
  }
  rmdir(dir);
  CHECK(!allocations);
  ui_kernel_finish();
  printf("TRACE USER transport history peak=%u records\n", outgoing_peak);
  puts("PASS USER windows messages input paint clipboard");
}
int main(void) {
  setbuf(stdout, 0);
  setbuf(stderr, 0);
  void *stack = mmap(0, 4 * 1024 * 1024, PROT_READ | PROT_WRITE,
                     MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT, -1, 0);
  assert(stack != MAP_FAILED);
  ucontext_t current_context, low;
  getcontext(&low);
  low.uc_stack.ss_sp = stack;
  low.uc_stack.ss_size = 4 * 1024 * 1024;
  low.uc_link = &current_context;
  makecontext(&low, run, 0);
  swapcontext(&current_context, &low);
  munmap(stack, 4 * 1024 * 1024);
  if(fslife_client_finish)fslife_client_finish();
  return 0;
}
