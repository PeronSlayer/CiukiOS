/* Exact client + service replay, no kernel/GUI substitutes for console logic.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#define _POSIX_C_SOURCE 200809L
#include "../../../apps/w32srv/console_protocol.h"
#include "../../../apps/w32srv/registry.h"
#include "../../../sdk/win32/kernel32/toolhelp_types.h"
#include <assert.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <w32/kernel32.h>
static struct wr_server server;
static struct w32_process_parameters parameters[4];
static struct w32_peb peb;
static struct w32_teb teb;
_Thread_local struct w32_teb *w32_model_teb = &teb;
static uint32_t pid = 10, error, console_id, terminated, redirect_writes;
static jmp_buf terminate_return;
static int control_on_sleep, fail_thread;
static unsigned fail_enroll, fail_resume, cancelled_workers;
static DWORD spawn_handle_flags;
static DWORD spawn_flags, spawn_pid = 11, resumed, live_threads = 2,
                          snapshot_closes;
static DWORD(W32API *worker_entry)(void *);
static uint32_t latch[4], notices, requests, waits, simulated_ms, event_mode,
                worker_scenario, snapshot_cursor;
static unsigned fail_open_once, app_tid=8, watched_tid;
static struct {int signalled, used;} events[64];
static void inject(uint16_t, uint16_t, uint32_t);
extern DWORD k32_console_wait_control(HANDLE);
extern void k32_console_thread_cleanup(DWORD);
DWORD W32API GetCurrentThreadId(void) {return 8;}
static void notify(uint32_t target, uint32_t tid) {
  assert(tid == 7);
  notices++;
  if (target >= 10 && target < 14) latch[target-10] = 1;
}
HANDLE W32API CreateEventA(SECURITY_ATTRIBUTES *sa, BOOL manual, BOOL set,
                           const char *name) {
  assert(!sa && !manual && !set && !name);
  for (unsigned i=0;i<64;i++) if (!events[i].used) {
    events[i].used=1; events[i].signalled=0; return &events[i];
  }
  abort();
}
BOOL W32API SetEvent(HANDLE h) {
  for (unsigned i=0;i<64;i++) if (h==&events[i]) {
    assert(events[i].used); events[i].signalled=1; return 1;
  }
  abort();
}
DWORD W32API ResumeThread(HANDLE h) {
  assert((uintptr_t)h==0x900);
  if(fail_resume){fail_resume=0;SetLastError(8);return W32_WAIT_FAILED;}
  return 1;
}
DWORD W32API WaitForSingleObject(HANDLE h,DWORD timeout) {
  if(h==(HANDLE)(uintptr_t)0x90c && !timeout)
    return live_threads==1 ? 0 : W32_WAIT_TIMEOUT;
  assert(timeout==W32_INFINITE);
  if(event_mode==3){event_mode=0;k32_console_thread_cleanup(8);SetLastError(995);return W32_WAIT_FAILED;}
  if (event_mode==1) {
    unsigned n=notices,r=requests,w=waits;
    for (unsigned ms=0;ms<60000;ms++) assert(!wr_tick(&server,ms));
    assert(notices==n && requests==r && waits==w);
    simulated_ms+=60000;
    event_mode=0;
    inject('I','I',0);
    assert(k32_console_wait_control(0)==W32_WAIT_SERVICE);
  } else if (control_on_sleep==2) {
    control_on_sleep=0; inject(3,'C',8);
    assert(k32_console_wait_control(0)==W32_WAIT_SERVICE);
  }
  for (unsigned i=0;i<64;i++) if (h==&events[i]) {
    assert(events[i].used && events[i].signalled);
    events[i].signalled=0; return 0;
  }
  abort();
}
DWORD W32API GetCurrentProcessId(void) { return pid; }
struct startup_a {
  DWORD size;
  char *reserved, *desktop, *title;
  DWORD x, y, width, height, chars_x, chars_y, fill, flags;
  uint16_t show, reserved_bytes;
  uint8_t *reserved2;
  HANDLE input, output, error;
};
struct process_info {
  HANDLE process, thread;
  DWORD pid, tid;
};
extern BOOL W32API CreateProcessA(const char *, char *, SECURITY_ATTRIBUTES *,
                                  SECURITY_ATTRIBUTES *, BOOL, DWORD, void *,
                                  const char *, struct startup_a *,
                                  struct process_info *);
char *W32API GetEnvironmentStringsA(void) {
  char *p = calloc(1, 2);
  return p;
}
BOOL W32API FreeEnvironmentStringsA(char *p) {
  free(p);
  return 1;
}

/* fx-installcompat: WinExec/LoadModule wait for the child's input idle
 * through USER (loaded here), and LoadModule starts the searched file. */
#if defined(__has_feature)
#if __has_feature(address_sanitizer)
#define CONSOLE_ASAN 1
#endif
#endif
#ifndef CONSOLE_ASAN
#define CONSOLE_ASAN 0
#endif
static int record_spawn, split_spawn, split_misses;
static DWORD spawn_command_address;
static char spawn_image[300], spawn_command[600];
static unsigned spawn_show, idle_waits;
static DWORD spawn_startup_flags;   /* fx-followups8: the startup record's flags of the last W32_PROCESS call */
static uintptr_t idle_process;
static DWORD idle_timeout;
static DWORD W32API fake_wait_input_idle(HANDLE process, DWORD ms) {
  idle_waits++; idle_process = (uintptr_t)process; idle_timeout = ms;
  SetLastError(1471); return W32_WAIT_FAILED;
}
HANDLE W32API GetModuleHandleA(const char *name) {
  return name && !strcmp(name, "user32.dll") ? (HANDLE)(uintptr_t)0x7e000000u : NULL;
}
void *W32API GetProcAddress(HANDLE module, const char *name) {
  return (uintptr_t)module == 0x7e000000u && !strcmp(name, "WaitForInputIdle") ? (void *)fake_wait_input_idle : NULL;
}
DWORD W32API SearchPathA(const char *path, const char *file, const char *ext, DWORD cap, char *out, char **part) {
  static const char found[] = "C:\\Game Setup\\SETUP.EXE";
  (void)part;
  if (!path && !strcmp(file, "setup") && ext && !strcmp(ext, ".exe") && cap > sizeof(found)) {
    memcpy(out, found, sizeof(found)); return sizeof(found) - 1;
  }
  SetLastError(2); return 0;
}
extern DWORD W32API WinExec(const char *, unsigned);
extern DWORD W32API LoadModule(const char *, void *);
static void launch_tests(void) {
  record_spawn = 1;
  char command[] = "setup.exe /s";
  assert(WinExec(command, 3) == 33);
  assert(spawn_command_address == (DWORD)(uintptr_t)command && spawn_show == 3);
  assert(idle_waits == 1 && idle_process == 0x800 && idle_timeout == 30000);
  uint8_t tail[] = "\x05 -sms";
  uint16_t show[2] = {2, 7};
  struct { void *environment; const uint8_t *tail; const uint16_t *show; DWORD reserved; } block = {NULL, tail, show, 0};
  assert(LoadModule("setup", &block) == 33);
  assert(!strcmp(spawn_image, "C:\\Game Setup\\SETUP.EXE"));
  assert((CONSOLE_ASAN || !strcmp(spawn_command, "\"C:\\Game Setup\\SETUP.EXE\"  -sms")) && spawn_show == 7);
  assert(idle_waits == 2 && idle_timeout == 30000);
  assert(LoadModule("missing", &block) == 2 && idle_waits == 2);
  /* fx-inst-engines: WinExec of an unquoted line with spaces (Gentee's UninstallString) runs through CreateProcess's
   * split search (Microsoft Learn, CreateProcessA lpApplicationName NULL): "C:\Program", "C:\Program Files\Setup"
   * (the kernel appends .exe) are missing, the full name is found and reaches the child quoted with the rest of the
   * line unchanged (Wine 10.0 dlls/kernelbase/process.c get_file_name). */
  char spaced[] = "C:\\Program Files\\Setup Generator\\uninstall.exe /log  x.log";
  split_spawn = 1;
  assert(WinExec(spaced, 1) == 33 && split_misses == 2 && idle_waits == 3);
  assert(!strcmp(spawn_image, "C:\\Program Files\\Setup Generator\\uninstall.exe") && spawn_show == 1);
  assert(spawn_command_address != (DWORD)(uintptr_t)spaced);
  assert(!strcmp(spawn_command, "\"C:\\Program Files\\Setup Generator\\uninstall.exe\" /log  x.log"));
  assert(!strcmp(spaced, "C:\\Program Files\\Setup Generator\\uninstall.exe /log  x.log"));
  split_spawn = 0;
  record_spawn = 0;
  puts("PASS fx-installcompat WinExec/LoadModule: searched module, Pascal tail, show block, 30 s input-idle wait");
  puts("PASS fx-inst-engines WinExec: unquoted spaced command line, split search, found image quoted for the child");
}
extern int k32_console_poll(void);
extern void k32_console_note_thread_exit(DWORD);
extern BOOL k32_console_child(DWORD);
extern BOOL k32_console_close(HANDLE);
extern DWORD W32API console_probe(void);
extern DWORD W32API gui_console_probe(void);
DWORD W32API GetLastError(void) { return error; }
void W32API SetLastError(DWORD e) { error = e; }
static void *last_alloc;   /* fx-inst-engines: CreateProcessA's quoted command line is a k32_alloc block */
void *k32_alloc(DWORD n) { return last_alloc = calloc(1, n ? n : 1); }
void k32_free(void *p, DWORD n) {
  (void)n;
  free(p);
}
int k32_status(int32_t status) {
  if (status)
    error = 87;
  return !status;
}
int w32_copy_string(char *out, uint32_t n, const char *text) {
  if (strlen(text) >= n)
    return 0;
  strcpy(out, text);
  return 1;
}
void w32_diag(const char *event, const char *module, const char *detail) {
  (void)event;
  (void)module;
  (void)detail;
}
DWORD W32API GetModuleFileNameA(HANDLE h, char *out, DWORD n) {
  (void)h;
  const char *title = "C:\\Tools\\console.exe";
  assert(n > strlen(title));
  strcpy(out, title);
  return (DWORD)strlen(title);
}
HANDLE W32API CreateThread(SECURITY_ATTRIBUTES *sa, DWORD stack,
                           DWORD(W32API *entry)(void *), void *arg, DWORD flags,
                           DWORD *tid) {
  (void)sa;
  (void)stack;
  worker_entry=entry;
  (void)arg;
  assert(flags==4);
  if (fail_thread) {
    fail_thread = 0;
    SetLastError(8);
    return NULL;
  }
  if (tid)
    *tid = 7;
  return (HANDLE)(uintptr_t)0x900;
}
BOOL W32API CloseHandle(HANDLE h) {
  for (unsigned i=0;i<64;i++) if (h==&events[i]) {
    assert(events[i].used);events[i].used=0;return 1;
  }
  if ((uintptr_t)h == 0x908)
    snapshot_closes++;
  if ((uintptr_t)h == W32C_INPUT_HANDLE || (uintptr_t)h == W32C_OUTPUT_HANDLE)
    return k32_console_close(h);
  return 1;
}
void w32_terminate(uint32_t code) {
  terminated = code;
  longjmp(terminate_return, 1);
}
void W32API ExitProcess(DWORD code) { w32_terminate(code); }
int32_t w32_ciuki_call(void *args, uint32_t size) {
  struct ciuki_w32_header *header = args;
  if (header->operation==W32_SERVICE) {
    struct ciuki_w32_service_args *a=args;
    assert(a->action==W32_SVC_SESSION);
    a->result=latch[pid-10];latch[pid-10]=0;return 0;
  }
  if (header->operation==W32_SNAPSHOT) {
    struct ciuki_w32_snapshot_args *a=args;
    if (a->action==1) {assert(a->flags==4);snapshot_cursor=0;a->result=0x908;return 0;}
    assert(a->handle==0x908 && a->flags==1);
    if (a->action==2)snapshot_cursor=0;
    if (snapshot_cursor++>=live_threads) {a->error=18;return 0;}
    /* Copied records use 32-bit addresses. These two locals are in the
     * same production helper's stack frame in the 64-bit host replay. */
    struct ciuki_w32_snapshot_entry *row=(void *)
        (((uintptr_t)args & ~(uintptr_t)UINT32_MAX) | a->buffer);
    *row=(struct ciuki_w32_snapshot_entry){.owner=pid,.id=snapshot_cursor==1?7:app_tid};
    return 0;
  }
  if (header->operation==W32_OBJECT) {
    struct ciuki_w32_object_args *a=args;
    assert(a->action==W32_OBJ_OPEN && a->type==W32_OBJ_THREAD && a->value==app_tid);
    if(fail_open_once){fail_open_once=0;app_tid=9;a->error=6;return 0;}
    watched_tid=a->value;
    a->result=0x90c;return 0;
  }
  if (header->operation==W32_WAIT) {
    struct ciuki_w32_wait_args *a=args;
    assert(a->timeout==W32_INFINITE && a->reserved==W32_WAIT_SESSION);
    waits++;
    if (!latch[pid-10] && worker_scenario==1) {
      unsigned n=notices,r=requests;
      for (unsigned ms=0;ms<60000;ms++) assert(!wr_tick(&server,ms));
      assert(notices==n && requests==r);
      simulated_ms+=60000;
      inject('W','W',0);worker_scenario=2;
    }
    if (latch[pid-10]) a->result=W32_WAIT_SERVICE;
    else { assert(worker_scenario==2 && a->count==1);live_threads=1;a->result=0; }
    return 0;
  }
  if (header->operation == W32_PROCESS) {
    struct ciuki_w32_spawn_args *a = args;
    assert(size == sizeof(*a));
    if (record_spawn) {
      /* 32-bit record addresses: the image and startup buffers are locals of
       * CreateProcessA's frame, like the record. The command belongs to the
       * caller's frame; AddressSanitizer's fake stack may place that frame
       * elsewhere, so its text is read in the UBSan replay only. */
      uintptr_t high = (uintptr_t)args & ~(uintptr_t)UINT32_MAX;
      snprintf(spawn_image, sizeof(spawn_image), "%s", (const char *)(high | a->image));
      spawn_show = ((const struct ciuki_w32_startup *)(high | a->startup))->show;
      spawn_command_address = a->command;
      if (last_alloc && (DWORD)(uintptr_t)last_alloc == a->command)   /* heap, not the caller's frame */
        snprintf(spawn_command, sizeof(spawn_command), "%s", (const char *)last_alloc);
#if !CONSOLE_ASAN
      else
        snprintf(spawn_command, sizeof(spawn_command), "%s", (const char *)(high | a->command));
#endif
      /* fx-inst-engines: only the full name exists; shorter splits are ERROR_FILE_NOT_FOUND. */
      if (split_spawn && strcmp(spawn_image, "C:\\Program Files\\Setup Generator\\uninstall.exe")) {
        split_misses++;
        a->error = 2;
        return 0;
      }
    }
    spawn_flags = a->flags;
    spawn_handle_flags = a->handle_flags;
    spawn_startup_flags = ((const struct ciuki_w32_startup *)(((uintptr_t)args & ~(uintptr_t)UINT32_MAX) | a->startup))->flags;
    a->pid = spawn_pid;
    a->tid = 100 + spawn_pid;
    a->process_handle = 0x800;
    a->thread_handle = 0x804;
    return 0;
  }
  if (header->operation == W32_CONTEXT) {
    struct ciuki_w32_context_args *a = args;
    assert(a->action == W32_CTX_RESUME && a->thread == 0x804);
    resumed++;
    return 0;
  }
  if (header->operation == W32_SYSTEM) {
    if(((struct ciuki_w32_system_args *)args)->action==W32_S_TERMINATE_THREAD)cancelled_workers++;
    return 0;
  }
  struct ciuki_w32_file_args *a = args;
  assert(size == sizeof(*a));
  assert(a->handle == 0xabc);
  if (a->action == W32_F_WRITE) {
    redirect_writes++;
    a->result = a->bytes;
  } else
    a->result = 0;
  return 0;
}
static uint32_t parent(uint32_t child) {
  return child == 11 || child == 12 ? 10 : 0;
}
static void select_process(unsigned n) {
  pid = 10 + n;
  peb.ProcessParameters = &parameters[n];
  teb.ProcessEnvironmentBlock = &peb;
}
uint32_t w32_server_exchange(const void *input, uint32_t n, void *output,
                             uint32_t cap, uint32_t *used) {
  requests++;
  const struct w32r_request *a=input;
  if(fail_enroll && a->op==W32C_OP && a->index==W32C_CONTROL && a->flags==1){
    fail_enroll=0;*used=0;return 8;
  }
  size_t count = 0;
  uint32_t e = wr_dispatch(&server, pid, input, n, output, cap, &count);
  if(event_mode==2 && ((struct w32r_reply *)output)->error==232){
    event_mode=0;inject('B','B',0);
    assert(k32_console_wait_control(0)==W32_WAIT_SERVICE);
  }
  *used = (uint32_t)count;
  return e;
}
static uint32_t rpc(uint32_t caller, unsigned action, uint32_t key,
                    uint32_t type, uint32_t flags, const void *data,
                    unsigned bytes, void *out, unsigned cap,
                    struct w32r_reply *r) {
  uint8_t *request = calloc(1, sizeof(struct w32r_request) + 2 + bytes),
          *reply = calloc(1, sizeof(*r) + cap);
  assert(request && reply);
  struct w32r_request a = {.version = 1,
                           .op = W32C_OP,
                           .index = action,
                           .key = key,
                           .type = type,
                           .flags = flags,
                           .path_bytes = 1,
                           .name_bytes = 1,
                           .data_bytes = bytes};
  memcpy(request, &a, sizeof(a));
  if (bytes)
    memcpy(request + sizeof(a) + 2, data, bytes);
  size_t used = 0;
  assert(!wr_dispatch(&server, caller, request, sizeof(a) + 2 + bytes, reply,
                      sizeof(*r) + cap, &used));
  memcpy(r, reply, sizeof(*r));
  assert(used == sizeof(*r) + r->data_bytes);
  if (r->data_bytes) {
    assert(r->data_bytes <= cap);
    memcpy(out, reply + sizeof(*r), r->data_bytes);
  }
  free(request);
  free(reply);
  return r->error;
}
static void inject(uint16_t ch, uint16_t vk, uint32_t ctrl) {
  INPUT_RECORD key = {.EventType = KEY_EVENT,
                      .Event.KeyEvent = {.bKeyDown = 1,
                                         .wRepeatCount = 1,
                                         .wVirtualKeyCode = vk,
                                         .uChar.UnicodeChar = ch,
                                         .dwControlKeyState = ctrl}};
  struct w32r_reply r;
  assert(
      !rpc(1, W32C_INJECT, console_id, 0, 0, &key, sizeof(key), NULL, 0, &r));
}
void W32API Sleep(DWORD ms) {
  if ((control_on_sleep == 1 && ms == 100) ||
      (control_on_sleep == 2 && ms == 10)) {
    control_on_sleep = 0;
    inject(3, 'C', 8);
    assert(k32_console_poll());
  }
}
static unsigned calls[4], call_count;
static BOOL W32API first(DWORD event) {
  calls[call_count++] = 10 + event;
  return 0;
}
static BOOL W32API second(DWORD event) {
  calls[call_count++] = 20 + event;
  return 1;
}
static void screen_tests(void) {
  struct {
    struct w32c_state state;
    CHAR_INFO cells[80 * 25];
  } snapshot;
  struct w32r_reply r;
  assert(!rpc(1, W32C_SNAPSHOT, console_id, 0, ~0u, NULL, 0, &snapshot,
              sizeof(snapshot), &r));
  assert(snapshot.state.info.dwSize.X == 80 &&
         snapshot.state.info.dwSize.Y == 300 &&
         snapshot.state.info.srWindow.Bottom == 24);
  assert(!strcmp(snapshot.state.title, "C:\\Tools\\console.exe"));
  assert(snapshot.cells[0].Char.UnicodeChar == 'C' &&
         snapshot.cells[0].Attributes == 0x1e);
  assert(snapshot.cells[4 * 80].Char.UnicodeChar == 'X' &&
         snapshot.cells[4 * 80].Attributes == 0x4f);
  HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
  DWORD n;
  CONSOLE_SCREEN_BUFFER_INFO before, after;
  assert(GetConsoleScreenBufferInfo(out, &before));
  WCHAR title[] = {0x43, 0x69, 0x75, 0x6b, 0x69, 0x20, 0xe9, 0};
  WCHAR got_title[32];
  char ansi_title[32];
  assert(SetConsoleTitleW(title) && GetConsoleTitleW(got_title, 32) == 7 &&
         !memcmp(title, got_title, sizeof(title)));
  assert(GetConsoleTitleA(ansi_title, 32) == 7 &&
         (uint8_t)ansi_title[6] == 0xe9);
  assert(WriteConsoleOutputCharacterW(out, title, 7, (COORD){0, 6}, &n) &&
         n == 7);
  assert(WriteConsoleOutputCharacterA(out, "OEM", 3, (COORD){0, 7}, &n) &&
         n == 3);
  uint16_t attrs[] = {1, 2, 3};
  assert(WriteConsoleOutputAttribute(out, attrs, 3, (COORD){0, 7}, &n) &&
         n == 3);

  CHAR_INFO cells[4] = {{{'a'}, 1}, {{'b'}, 2}, {{'c'}, 3}, {{'d'}, 4}};
  SMALL_RECT region = {-1, 0, 0, 1};
  assert(
      WriteConsoleOutputW(out, cells, (COORD){2, 2}, (COORD){0, 0}, &region));
  assert(region.Left == 0 && region.Right == 0 && region.Bottom == 1);
  assert(GetConsoleScreenBufferInfo(out, &after) &&
         !memcmp(&before.dwCursorPosition, &after.dwCursorPosition,
                 sizeof(COORD)));
  assert(FillConsoleOutputCharacterW(out, 'Z', 100000, (COORD){79, 299}, &n) &&
         n == 1);
  assert(FillConsoleOutputAttribute(out, 0x2f, 2, (COORD){0, 0}, &n) && n == 2);
  assert(!SetConsoleCursorPosition(out, (COORD){-1, 0}) &&
         GetLastError() == 87);
  assert(!SetConsoleMode(out, 8) && GetLastError() == 87);
  assert(SetConsoleMode(out, 3));
  for (unsigned i = 0; i < 350; i++)
    assert(WriteConsoleA(out, "scroll\r\n", 8, &n, 0));
  assert(GetConsoleScreenBufferInfo(out, &after) &&
         after.dwCursorPosition.Y == 299 && after.srWindow.Top == 275);
  assert(SetConsoleScreenBufferSize(out, (COORD){120, 1000}));
  assert(!SetConsoleScreenBufferSize(out, (COORD){160, 2001}) &&
         GetLastError() == 87);
  assert(GetConsoleScreenBufferInfo(out, &after) && after.dwSize.X == 120 &&
         after.dwSize.Y == 1000);
  assert(SetConsoleCursorPosition(out, (COORD){119, 999}));
  assert(SetConsoleScreenBufferSize(out, (COORD){80, 300}));
  assert(GetConsoleScreenBufferInfo(out, &after) && after.srWindow.Left == 0 &&
         after.srWindow.Right == 79 && after.dwCursorPosition.X == 79);
  puts("PASS console colours cursor clipping fill scrollback buffer bounds");
}
/* fx-gap61 G1: ReadConsoleOutput*, ScrollConsoleScreenBuffer* and screen
 * buffers, checked against Wine 10.0 conhost read_output/scroll_output and the
 * kernel32 console tests' expectations (dlls/kernel32/tests/console.c). */
BOOL k32_console_close(HANDLE);
int k32_console_handle(HANDLE);
static void output_reader_tests(void) {
  HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
  DWORD n;
  assert(SetConsoleScreenBufferSize(out, (COORD){80, 300}));
  assert(FillConsoleOutputCharacterW(out, ' ', 80 * 300, (COORD){0, 0}, &n) && n == 80 * 300);
  assert(FillConsoleOutputAttribute(out, 7, 80 * 300, (COORD){0, 0}, &n) && n == 80 * 300);
  /* Characters and attributes, linear across a row end. */
  WCHAR text[6] = {'W', 'o', 'o', 'f', '!', 0x00e9};
  uint16_t colours[6] = {0x1e, 0x2f, 0x3a, 0x4c, 0x5d, 0x6e};
  assert(WriteConsoleOutputCharacterW(out, text, 6, (COORD){77, 3}, &n) && n == 6);
  assert(WriteConsoleOutputAttribute(out, colours, 6, (COORD){77, 3}, &n) && n == 6);
  WCHAR got[8] = {0};
  uint16_t got_attr[8] = {0};
  assert(ReadConsoleOutputCharacterW(out, got, 6, (COORD){77, 3}, &n) && n == 6 &&
         !memcmp(got, text, sizeof(text)));
  assert(ReadConsoleOutputAttribute(out, got_attr, 6, (COORD){77, 3}, &n) && n == 6 &&
         !memcmp(got_attr, colours, sizeof(colours)));
  char ansi[8] = {0};
  assert(ReadConsoleOutputCharacterA(out, ansi, 5, (COORD){77, 3}, &n) && n == 5 &&
         !memcmp(ansi, "Woof!", 5));
  /* Wine read_output: a start outside the buffer reads nothing and succeeds;
   * a read is clamped at the end of the buffer; a NULL count is refused. */
  assert(ReadConsoleOutputCharacterW(out, got, 4, (COORD){80, 0}, &n) && n == 0);
  assert(ReadConsoleOutputCharacterW(out, got, 8, (COORD){78, 299}, &n) && n == 2);
  assert(!ReadConsoleOutputCharacterW(out, got, 4, (COORD){0, 0}, NULL) && GetLastError() == 12);
  /* A read longer than one reply: the whole 160x2000 buffer, linearly. */
  assert(SetConsoleScreenBufferSize(out, (COORD){160, 2000}));
  assert(FillConsoleOutputCharacterW(out, 'q', 160 * 2000, (COORD){0, 0}, &n) && n == 160 * 2000);
  assert(WriteConsoleOutputCharacterW(out, text, 4, (COORD){0, 1999}, &n) && n == 4);
  WCHAR *all = calloc(160 * 2000, sizeof(WCHAR));
  assert(all && ReadConsoleOutputCharacterW(out, all, 160 * 2000, (COORD){0, 0}, &n) &&
         n == 160 * 2000 && all[0] == 'q' && all[160 * 1999 - 1] == 'q' &&
         !memcmp(all + 160 * 1999, text, 4 * sizeof(WCHAR)));
  free(all);
  /* Rectangles wider than one reply (160 x 200 cells = 128000 bytes). */
  CHAR_INFO *block = calloc(160 * 200, sizeof(CHAR_INFO));
  SMALL_RECT region = {0, 1800, 159, 1999};
  assert(block && ReadConsoleOutputW(out, block, (COORD){160, 200}, (COORD){0, 0}, &region) &&
         region.Left == 0 && region.Top == 1800 && region.Right == 159 && region.Bottom == 1999 &&
         block[0].Char.UnicodeChar == 'q' && block[160 * 199].Char.UnicodeChar == 'W' &&
         block[160 * 199 + 3].Char.UnicodeChar == 'f');
  free(block);
  assert(SetConsoleScreenBufferSize(out, (COORD){80, 300}));
  assert(FillConsoleOutputCharacterW(out, ' ', 80 * 300, (COORD){0, 0}, &n) && n == 80 * 300);
  assert(WriteConsoleOutputCharacterW(out, text, 6, (COORD){77, 3}, &n) && n == 6);
  CHAR_INFO cells[4 * 3];
  memset(cells, 0, sizeof(cells));
  /* Wine ReadConsoleOutputW: the region is clipped to the buffer and to the
   * destination size beyond the origin; the read region is returned. */
  region = (SMALL_RECT){76, 2, 79, 4};
  assert(ReadConsoleOutputW(out, cells, (COORD){4, 3}, (COORD){1, 1}, &region) &&
         region.Left == 76 && region.Top == 2 && region.Right == 78 && region.Bottom == 3);
  assert(cells[1 * 4 + 1 + 1].Char.UnicodeChar == ' ' &&
         cells[2 * 4 + 1 + 1].Char.UnicodeChar == 'W' &&
         cells[2 * 4 + 1 + 1].Attributes == 0x1e &&
         cells[2 * 4 + 1 + 2].Char.UnicodeChar == 'o');
  region = (SMALL_RECT){77, 3, 79, 3};
  assert(ReadConsoleOutputA(out, cells, (COORD){4, 3}, (COORD){0, 0}, &region) &&
         region.Right == 79 && cells[0].Char.AsciiChar == 'W' && cells[2].Char.AsciiChar == 'o');
  region = (SMALL_RECT){5, 5, 4, 5};
  assert(!ReadConsoleOutputW(out, cells, (COORD){4, 3}, (COORD){0, 0}, &region) &&
         GetLastError() == 8);
  region = (SMALL_RECT){0, 0, 3, 2};
  assert(!ReadConsoleOutputW(out, cells, (COORD){4, 3}, (COORD){4, 0}, &region) &&
         GetLastError() == 1 && region.Right == -1 && region.Bottom == -1);
  /* Scrolling: a 3x3 pattern moved one row up inside a clip rectangle; the
   * uncovered source cells take the fill (Wine scroll_output). */
  for (unsigned y = 0; y < 3; y++) {
    WCHAR row[3] = {(WCHAR)('a' + y * 3), (WCHAR)('b' + y * 3), (WCHAR)('c' + y * 3)};
    assert(WriteConsoleOutputCharacterW(out, row, 3, (COORD){10, (int16_t)(20 + y)}, &n) && n == 3);
  }
  SMALL_RECT scroll = {10, 20, 12, 22};
  CHAR_INFO fill = {{'.'}, 0x17};
  assert(ScrollConsoleScreenBufferW(out, &scroll, NULL, (COORD){10, 19}, &fill));
  assert(ReadConsoleOutputCharacterW(out, got, 3, (COORD){10, 19}, &n) && n == 3 &&
         got[0] == 'a' && got[2] == 'c');
  assert(ReadConsoleOutputCharacterW(out, got, 3, (COORD){10, 21}, &n) && got[0] == 'g' &&
         got[2] == 'i');
  assert(ReadConsoleOutputCharacterW(out, got, 3, (COORD){10, 22}, &n) && got[0] == '.' &&
         got[2] == '.');
  assert(ReadConsoleOutputAttribute(out, got_attr, 1, (COORD){11, 22}, &n) && got_attr[0] == 0x17);
  /* The clip rectangle protects everything outside it; source cells outside
   * it still move in (row 21 -> 20), and no source cell inside it is left
   * uncovered, so no fill appears. */
  SMALL_RECT clip = {10, 19, 12, 20};
  scroll = (SMALL_RECT){10, 19, 12, 21};
  CHAR_INFO ansi_fill = {.Attributes = 0x20};
  ansi_fill.Char.AsciiChar = '#';
  assert(ScrollConsoleScreenBufferA(out, &scroll, &clip, (COORD){10, 18}, &ansi_fill));
  assert(ReadConsoleOutputCharacterW(out, got, 3, (COORD){10, 18}, &n) && got[0] == ' ');
  assert(ReadConsoleOutputCharacterW(out, got, 3, (COORD){10, 19}, &n) && got[0] == 'd');
  assert(ReadConsoleOutputCharacterW(out, got, 3, (COORD){10, 20}, &n) && got[0] == 'g' &&
         got[2] == 'i');
  assert(ReadConsoleOutputCharacterW(out, got, 3, (COORD){10, 21}, &n) && got[0] == 'g');
  scroll = (SMALL_RECT){-1, 0, 3, 3};
  assert(!ScrollConsoleScreenBufferW(out, &scroll, NULL, (COORD){0, 0}, &fill) &&
         GetLastError() == 87);
  puts("PASS ReadConsoleOutput/Character/Attribute and ScrollConsoleScreenBuffer (Wine conhost semantics)");

  /* Screen buffers: CreateConsoleScreenBuffer, writes to an inactive buffer,
   * SetConsoleActiveScreenBuffer, the desktop snapshot and handle closing. */
  assert(CreateConsoleScreenBuffer(0xc0000000u, 3, NULL, 2, NULL) == (HANDLE)(intptr_t)-1 &&
         GetLastError() == 87);
  HANDLE second = CreateConsoleScreenBuffer(0xc0000000u, 3, NULL, 1, NULL);
  assert(second != (HANDLE)(intptr_t)-1 && second != out && k32_console_handle(second));
  CONSOLE_SCREEN_BUFFER_INFO info;
  assert(GetConsoleScreenBufferInfo(second, &info) && info.dwSize.X == 80 &&
         info.dwSize.Y == 300 && info.dwCursorPosition.X == 0 && info.dwCursorPosition.Y == 0);
  DWORD mode = 0;
  assert(GetConsoleMode(second, &mode) && mode == 3);
  assert(WriteConsoleA(second, "second\r\n", 8, &n, 0) && n == 8);
  assert(ReadConsoleOutputCharacterW(out, got, 6, (COORD){0, 0}, &n) && got[0] != 's');
  assert(ReadConsoleOutputCharacterW(second, got, 6, (COORD){0, 0}, &n) && n == 6 &&
         got[0] == 's' && got[5] == 'd');
  struct {
    struct w32c_state state;
    CHAR_INFO cells[80 * 25];
  } shot;
  struct w32r_reply r;
  assert(SetConsoleActiveScreenBuffer(second));
  assert(!rpc(1, W32C_SNAPSHOT, console_id, 0, ~0u, NULL, 0, &shot, sizeof(shot), &r) &&
         shot.cells[0].Char.UnicodeChar == 's' && shot.state.info.dwCursorPosition.Y == 1);
  /* The original buffer stays addressable through its handle while hidden. */
  assert(WriteConsoleOutputCharacterW(out, text, 4, (COORD){0, 0}, &n) && n == 4);
  assert(ReadConsoleOutputCharacterW(second, got, 1, (COORD){0, 0}, &n) && got[0] == 's');
  assert(SetConsoleActiveScreenBuffer(out));
  assert(!rpc(1, W32C_SNAPSHOT, console_id, 0, ~0u, NULL, 0, &shot, sizeof(shot), &r) &&
         shot.cells[0].Char.UnicodeChar == 'W');
  /* Closing an inactive buffer destroys it. */
  assert(k32_console_close(second));
  assert(!GetConsoleScreenBufferInfo(second, &info) && GetLastError() == 6);
  /* Closing the active buffer defers its destruction to the next activation. */
  HANDLE third = CreateConsoleScreenBuffer(0xc0000000u, 3, NULL, 1, NULL);
  assert(third != (HANDLE)(intptr_t)-1 && SetConsoleActiveScreenBuffer(third));
  assert(k32_console_close(third));
  assert(!GetConsoleScreenBufferInfo(third, &info) && GetLastError() == 6);
  assert(SetConsoleActiveScreenBuffer(out));
  assert(!rpc(1, W32C_SNAPSHOT, console_id, 0, ~0u, NULL, 0, &shot, sizeof(shot), &r) &&
         shot.cells[0].Char.UnicodeChar == 'W');
  /* Fifteen extra buffers at most; a slot is reused after a close. */
  HANDLE many[15];
  for (unsigned i = 0; i < 15; i++) {
    many[i] = CreateConsoleScreenBuffer(0xc0000000u, 3, NULL, 1, NULL);
    assert(many[i] != (HANDLE)(intptr_t)-1);
  }
  assert(CreateConsoleScreenBuffer(0xc0000000u, 3, NULL, 1, NULL) == (HANDLE)(intptr_t)-1 &&
         GetLastError() == 8);
  for (unsigned i = 0; i < 15; i++)
    assert(k32_console_close(many[i]));
  puts("PASS CreateConsoleScreenBuffer/SetConsoleActiveScreenBuffer: inactive writes, snapshot, close rules");
}
static void input_tests(void) {
  HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
  DWORD n;
  assert(FlushConsoleInputBuffer(input) &&
         SetConsoleMode(input, 7 | ENABLE_INSERT_MODE));
  inject('a', 'A', 0);
  inject('b', 'B', 0);
  inject(0, 0x25, 0);
  inject('x', 'X', 0);
  inject('\b', 8, 0);
  inject('\r', 13, 0);
  WCHAR line[8];
  assert(ReadConsoleW(input, line, 1, &n, 0) && n == 1 && line[0] == 'a');
  assert(ReadConsoleW(input, line, 8, &n, 0) && n == 3 && line[0] == 'b' &&
         line[1] == '\r' && line[2] == '\n');
  assert(SetConsoleMode(input, 0));
  inject(0x00e9, 'E', 0);
  INPUT_RECORD key;
  assert(PeekConsoleInputW(input, &key, 1, &n) && n == 1 &&
         key.Event.KeyEvent.uChar.UnicodeChar == 0xe9);
  assert(PeekConsoleInputA(input, &key, 1, &n) && n == 1 &&
         (uint8_t)key.Event.KeyEvent.uChar.AsciiChar == 0x82);
  assert(GetNumberOfConsoleInputEvents(input, &n) && n == 1);
  assert(ReadConsoleInputW(input, &key, 1, &n) && n == 1);
  assert(GetNumberOfConsoleInputEvents(input, &n) && !n);
  inject(3, 'C', 8);
  char byte;
  assert(ReadFile(input, &byte, 1, &n, 0) && n == 1 && byte == 3);
  assert(!GetConsoleMode((HANDLE)(uintptr_t)0xabc, &n) && GetLastError() == 6);
  assert(!ReadConsoleInputA(input, &key, 0, &n) && GetLastError() == 87);
  assert(!ReadConsoleA(input, &byte, 1, NULL, 0) && GetLastError() == 87);
  assert(SetConsoleMode(input, 1));
  assert(SetConsoleCtrlHandler((void *)first, 1) &&
         SetConsoleCtrlHandler((void *)second, 1));
  INPUT_RECORD full[W32C_QUEUE];
  for (unsigned i = 0; i < W32C_QUEUE; i++)
    full[i] = (INPUT_RECORD){.EventType = KEY_EVENT,
                             .Event.KeyEvent = {.bKeyDown = 1,
                                                .wRepeatCount = 1,
                                                .wVirtualKeyCode = 'A',
                                                .uChar.UnicodeChar = 'a'}};
  struct w32r_reply reply;
  assert(!rpc(1, W32C_INJECT, console_id, 0, 0, full, sizeof(full), NULL, 0,
              &reply));
  assert(rpc(1, W32C_INJECT, console_id, 0, 0, full, sizeof(full[0]), NULL, 0,
             &reply) == 8);
  inject(3, 'C', 8);
  assert(k32_console_poll());
  assert(call_count == 1 && calls[0] == 20);
  assert(GetNumberOfConsoleInputEvents(input, &n) && n == W32C_QUEUE);
  assert(FlushConsoleInputBuffer(input));
  assert(SetConsoleCtrlHandler((void *)second, 0));
  assert(SetConsoleCtrlHandler(NULL, 1));
  inject(3, 'C', 8);
  assert(!k32_console_poll());
  assert(SetConsoleCtrlHandler(NULL, 0));
  inject(0, 3, 8);
  if (!setjmp(terminate_return)) {
    k32_console_poll();
    assert(0);
  }
  assert(terminated == 0xc000013au && calls[1] == 11);
  assert(SetConsoleCtrlHandler((void *)first, 0));
  assert(SetConsoleCtrlHandler((void *)second, 1));
  control_on_sleep = 2;
  assert(!ReadConsoleA(input, &byte, 1, &n, 0) && GetLastError() == 995 &&
         n == 0);
  assert(SetConsoleCtrlHandler((void *)second, 0));
  puts("PASS console cooked editing partial reads raw peek OEM Ctrl+C "
       "Ctrl+Break handlers default; full queue preserves control delivery");
}
static void sharing_security_tests(void) {
  struct w32r_reply r;
  assert(!rpc(1, W32C_ENUM, 0, 0, 0, NULL, 0, NULL, 0, &r) &&
         r.key == console_id && r.disposition==10);
  assert(rpc(99, W32C_ENUM, 0, 0, 0, NULL, 0, NULL, 0, &r) == 5);
  assert(rpc(99, W32C_INJECT, console_id, 0, 0, NULL, 0, NULL, 0, &r) == 5);
  assert(rpc(99, W32C_SNAPSHOT, console_id, 0, 0, NULL, 0, NULL, 0, &r) == 5);
  assert(rpc(99, W32C_WRITE, W32C_OUTPUT_HANDLE, 0, 0, NULL, 0, NULL, 0, &r) ==
         6);
  assert(SetStdHandle(STD_OUTPUT_HANDLE, (HANDLE)(uintptr_t)0xabc) &&
         GetStdHandle(STD_OUTPUT_HANDLE) == (HANDLE)(uintptr_t)0xabc);
  DWORD n;
  assert(WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), "file", 4, &n, 0) &&
         n == 4 && redirect_writes == 1);
  struct startup_a startup = {.size = sizeof(startup)};
  struct process_info child;
  char env[2] = {0};
  assert(CreateProcessA("C:\\Tools\\child.exe", NULL, NULL, NULL, 0, 0, env,
                        NULL, &startup, &child));
  assert(child.pid == 11 && (spawn_flags & 4) && resumed == 1);
  spawn_pid = 12;
  assert(CreateProcessA("C:\\Tools\\child.exe", NULL, NULL, NULL, 0, 4, env,
                        NULL, &startup, &child));
  assert(child.pid == 12 && (spawn_flags & 4) && resumed == 1);
  assert(!wr_exit(&server, 12));
  assert(!k32_console_child(99) && GetLastError() == 5);
  select_process(1);
  assert(AttachConsole(0));
  assert((uintptr_t)parameters[1].ConsoleHandle == console_id);
  assert(!AllocConsole() && GetLastError() == 5);
  assert(!AttachConsole(10) && GetLastError() == 5);
  assert(FreeConsole());
  assert(AttachConsole(ATTACH_PARENT_PROCESS));
  select_process(0);
  assert(FreeConsole());
  assert(!rpc(1, W32C_ENUM, 0, 0, 0, NULL, 0, NULL, 0, &r));
  assert(r.disposition==11); /* the first member left; the child owns the view */
  select_process(1);
  assert(WriteConsoleA(GetStdHandle(STD_OUTPUT_HANDLE), "child", 5, &n, 0));
  assert(!wr_exit(&server, 11));
  assert(rpc(1, W32C_ENUM, 0, 0, 0, NULL, 0, NULL, 0, &r) == 259);
  select_process(2);
  assert(gui_console_probe() == 0);
  assert(FreeConsole());
  assert(AllocConsole());
  console_id = (uint32_t)(uintptr_t)parameters[2].ConsoleHandle;
  assert(console_id > 1);
  assert(SetConsoleCtrlHandler((void *)second, 1));
  assert(!rpc(1, W32C_CLOSE, console_id, 0, 0, NULL, 0, NULL, 0, &r));
  if (!setjmp(terminate_return)) {
    k32_console_poll();
    assert(0);
  }
  assert(terminated == 0xc000013au);
  assert(FreeConsole());
  puts("PASS console parent child sharing GUI allocation session ACL last exit "
       "window close");
}
/* fx-bc-ax8: the production native standard-stream routing of files.c over
 * real host descriptors (native_std_gate.c maps descriptors 0-2 of the PE). */
extern int ns_fds[3];
extern unsigned ns_calls, ns_short_writes;
void ns_ignore_sigpipe(void);
int ns_pipe(int fds[2]);
int ns_file(const char *path);
long ns_read(int fd, void *p, unsigned n);
long ns_write(int fd, const void *p, unsigned n);
int ns_close(int fd);
int ns_cloexec(int fd);
extern BOOL W32API CreatePipe(HANDLE *, HANDLE *, SECURITY_ATTRIBUTES *, DWORD);
extern int k32_native_inheritable(HANDLE);
extern BOOL k32_native_set_inherit(HANDLE, BOOL);
extern BOOL k32_native_duplicate(HANDLE, HANDLE *, BOOL, DWORD);
int ns_rewind(int fd);
extern int k32_native_std(HANDLE);
extern BOOL k32_native_close(HANDLE);
DWORD W32API GetFileType(HANDLE);
BOOL W32API FlushFileBuffers(HANDLE);

/* fx-bc-ax8 round 2: CreatePipe over the kernel byte pipe, inheritance as
 * FD_CLOEXEC, DuplicateHandle, and CreateProcess passing pipe ends and the
 * parent's native standard handles to the child's descriptors 0-2. */
static void anonymous_pipes(void) {
  HANDLE r, w, w2; DWORD done; char buffer[32];
  SECURITY_ATTRIBUTES sa = {.length = sizeof(sa), .inherit = 1};
  assert(CreatePipe(&r, &w, NULL, 0) && k32_native_std(r) > 2 && k32_native_std(w) > 2);
  assert(!k32_native_inheritable(r) && ns_cloexec(k32_native_std(w)) == 1);
  assert(k32_native_set_inherit(w, 1) && k32_native_inheritable(w) == 1 && !ns_cloexec(k32_native_std(w)));
  assert(GetFileType(r) == 3 && WriteFile(w, "pipe data", 9, &done, NULL) && done == 9);
  assert(ReadFile(r, buffer, sizeof(buffer), &done, NULL) && done == 9 && !memcmp(buffer, "pipe data", 9));
  assert(k32_native_duplicate(w, &w2, 0, 0) && w2 != w && !k32_native_inheritable(w2));
  assert(WriteFile(w2, "dup", 3, &done, NULL) && ReadFile(r, buffer, sizeof(buffer), &done, NULL) && done == 3);
  assert(k32_native_duplicate(w2, &w2, 1, 1) && k32_native_inheritable(w2) == 1);   /* DUPLICATE_CLOSE_SOURCE */
  assert(k32_native_close(w) && k32_native_close(w2));
  SetLastError(0); assert(!ReadFile(r, buffer, 1, &done, NULL) && GetLastError() == 109);
  assert(k32_native_close(r));
  HANDLE ir, iw; assert(CreatePipe(&ir, &iw, &sa, 4096) && k32_native_inheritable(ir) == 1 && k32_native_inheritable(iw) == 1);
  /* STARTF_USESTDHANDLES with a pipe end: the child's descriptor 1 is it. */
  struct startup_a startup = {.size = sizeof(startup), .flags = 0x100, .input = NULL, .output = iw, .error = iw};
  struct process_info child; char env[2] = {0};
  assert(CreateProcessA("C:\\Tools\\child.exe", NULL, NULL, NULL, 1, 0, env, NULL, &startup, &child));
  assert((spawn_handle_flags & 0x10) && ((spawn_handle_flags >> 8) & 0xff) == 0xff &&
         ((spawn_handle_flags >> 16) & 0xff) == (DWORD)k32_native_std(iw) && ((spawn_handle_flags >> 24) & 0xff) == (DWORD)k32_native_std(iw));
  assert(CreateProcessA("C:\\Tools\\child.exe", NULL, NULL, NULL, 0, 0, env, NULL, &startup, &child));
  assert(!(spawn_handle_flags & 0x10));   /* bInheritHandles FALSE: no handles pass */
  /* A child of a process on the native command line shares it, as a
   * console child shares the console; a new console or a detached child does not. */
  struct startup_a plain = {.size = sizeof(plain)};
  assert(CreateProcessA("C:\\Tools\\child.exe", NULL, NULL, NULL, 0, 0, env, NULL, &plain, &child));
  assert((spawn_handle_flags & 0x10) && ((spawn_handle_flags >> 8) & 0xff) == 0 && ((spawn_handle_flags >> 16) & 0xff) == 1 && ((spawn_handle_flags >> 24) & 0xff) == 2);
  assert(CreateProcessA("C:\\Tools\\child.exe", NULL, NULL, NULL, 0, 0x10, env, NULL, &plain, &child) && !(spawn_handle_flags & 0x10));
  assert(CreateProcessA("C:\\Tools\\child.exe", NULL, NULL, NULL, 0, 0x8, env, NULL, &plain, &child) && !(spawn_handle_flags & 0x10));
  /* fx-followups8 (fx-oopcom finding 2): DETACHED_PROCESS asks for no console, CREATE_NO_WINDOW for a console no
   * window shows, CREATE_NEW_CONSOLE wins over both and DETACHED over NO_WINDOW (Wine create_process_params); a
   * caller's own 0x60000000 startup bits are private to this hand-over and never reach the child. */
  assert((spawn_startup_flags & W32_STARTF_CONSOLE_PRIVATE) == W32_STARTF_NO_CONSOLE);
  assert(CreateProcessA("C:\\Tools\\child.exe", NULL, NULL, NULL, 0, 0x08000000, env, NULL, &plain, &child) &&
         (spawn_startup_flags & W32_STARTF_CONSOLE_PRIVATE) == W32_STARTF_NO_WINDOW);
  assert(CreateProcessA("C:\\Tools\\child.exe", NULL, NULL, NULL, 0, 0x08000008, env, NULL, &plain, &child) &&
         (spawn_startup_flags & W32_STARTF_CONSOLE_PRIVATE) == W32_STARTF_NO_CONSOLE);
  assert(CreateProcessA("C:\\Tools\\child.exe", NULL, NULL, NULL, 0, 0x10, env, NULL, &plain, &child) && !(spawn_startup_flags & W32_STARTF_CONSOLE_PRIVATE));
  assert(CreateProcessA("C:\\Tools\\child.exe", NULL, NULL, NULL, 0, 0x08000010, env, NULL, &plain, &child) && !(spawn_startup_flags & W32_STARTF_CONSOLE_PRIVATE));
  assert(CreateProcessA("C:\\Tools\\child.exe", NULL, NULL, NULL, 0, 0x18, env, NULL, &plain, &child) && !(spawn_startup_flags & W32_STARTF_CONSOLE_PRIVATE));
  assert(CreateProcessA("C:\\Tools\\child.exe", NULL, NULL, NULL, 0, 0, env, NULL, &plain, &child) && !(spawn_startup_flags & W32_STARTF_CONSOLE_PRIVATE));
  struct startup_a forged = {.size = sizeof(forged), .flags = 0x60000000u | 0x1};
  assert(CreateProcessA("C:\\Tools\\child.exe", NULL, NULL, NULL, 0, 0, env, NULL, &forged, &child) && (spawn_startup_flags & ~0x100u) == 0x1);
  assert(k32_native_close(ir) && k32_native_close(iw));
  puts("PASS anonymous pipes: CreatePipe, inheritance, DuplicateHandle, broken pipe, STARTF pipe ends and bridged children map to descriptors 0-2");
}
static void native_standard_streams(const char *scratch) {
  ns_ignore_sigpipe();   /* the Terminal starts a PE with SIGPIPE ignored */
  int in[2], out[2]; assert(!ns_pipe(in) && !ns_pipe(out));
  ns_fds[0] = in[0]; ns_fds[1] = out[1];
  char path[512]; snprintf(path, sizeof(path), "%s/native-error.txt", scratch);
  ns_fds[2] = ns_file(path); assert(ns_fds[2] >= 0);
  struct w32_process_parameters saved = parameters[0];
  parameters[0].StandardInput = (HANDLE)(uintptr_t)W32_NATIVE_STD_HANDLE(0);
  parameters[0].StandardOutput = (HANDLE)(uintptr_t)W32_NATIVE_STD_HANDLE(1);
  parameters[0].StandardError = (HANDLE)(uintptr_t)W32_NATIVE_STD_HANDLE(2);
  HANDLE hin = GetStdHandle(STD_INPUT_HANDLE), hout = GetStdHandle(STD_OUTPUT_HANDLE), herr = GetStdHandle(STD_ERROR_HANDLE);
  assert(k32_native_std(hin) == 0 && k32_native_std(hout) == 1 && k32_native_std(herr) == 2);
  assert(k32_native_std((HANDLE)(uintptr_t)(W32_NATIVE_STD_BASE + 2)) < 0 && k32_native_std((HANDLE)(uintptr_t)W32_NATIVE_STD_HANDLE(W32_NATIVE_FD_MAX)) < 0 && k32_native_std((HANDLE)(uintptr_t)W32_NATIVE_STD_HANDLE(3)) == 3);
  assert(GetFileType(hin) == 3 && GetFileType(hout) == 3 && GetFileType(herr) == 1);
  anonymous_pipes();
  DWORD done = 99; char buffer[64];
  ns_short_writes = 1;
  assert(WriteFile(hout, "hello pipe", 10, &done, NULL) && done == 10); ns_short_writes = 0;
  assert(ns_read(out[0], buffer, sizeof(buffer)) == 10 && !memcmp(buffer, "hello pipe", 10));
  assert(ns_write(in[1], "line\n", 5) == 5);
  assert(ReadFile(hin, buffer, sizeof(buffer), &done, NULL) && done == 5 && !memcmp(buffer, "line\n", 5));
  ns_close(in[1]);
  SetLastError(0); assert(!ReadFile(hin, buffer, sizeof(buffer), &done, NULL) && !done && GetLastError() == 109);   /* ERROR_BROKEN_PIPE */
  assert(WriteFile(herr, "err", 3, &done, NULL) && done == 3 && FlushFileBuffers(herr));
  assert(!ns_rewind(ns_fds[2]));
  assert(ReadFile(herr, buffer, sizeof(buffer), &done, NULL) && done == 3 && !memcmp(buffer, "err", 3));
  assert(ReadFile(herr, buffer, sizeof(buffer), &done, NULL) && !done);   /* a file at its end: success, 0 bytes */
  OVERLAPPED ov = {0}; SetLastError(0);
  assert(!ReadFile(hin, buffer, 1, &done, &ov) && GetLastError() == 87);
  ns_close(out[0]); SetLastError(0);
  assert(!WriteFile(hout, "x", 1, &done, NULL) && GetLastError() == 232);   /* ERROR_NO_DATA: the reader went away */
  assert(k32_native_close(hout) && ns_fds[1] < 0);
  SetLastError(0); assert(!WriteFile(hout, "x", 1, &done, NULL) && GetLastError() == 6);
  SetLastError(0); assert(!GetFileType(hout) && GetLastError() == 6);
  assert(k32_native_close(hin) && k32_native_close(herr) && ns_calls);
  parameters[0] = saved;
  puts("PASS native standard streams: pipes, files, partial writes, EOF/broken pipe, no reader, close");
}

/* fx-followups8 (fx-oopcom finding 2): a console made for a CREATE_NO_WINDOW child (ConsoleFlags bit left by the
 * start-up code) works like any console for its program but the desktop's enumeration never lists it, so no window
 * is made for it; the next console, asked for without the bit, is listed. */
static unsigned visible_consoles(void) {
  unsigned n = 0;
  struct w32r_reply r = {0};
  while (n < 16 && !rpc(1, W32C_ENUM, n, 0, 0, NULL, 0, NULL, 0, &r)) n++;
  return n;
}
static void hidden_console_test(void) {
  select_process(2);
  assert(FreeConsole());
  unsigned before = visible_consoles();
  parameters[2].ConsoleFlags = W32_CONSOLE_FLAG_NO_WINDOW;
  assert(AllocConsole() && parameters[2].ConsoleHandle);
  DWORD n;
  assert(WriteConsoleA(GetStdHandle(STD_OUTPUT_HANDLE), "quiet", 5, &n, 0) && n == 5);
  assert(visible_consoles() == before);
  assert(FreeConsole());
  parameters[2].ConsoleFlags = 0;
  assert(AllocConsole());
  assert(visible_consoles() == before + 1);
  puts("PASS fx-followups8 CREATE_NO_WINDOW console: made, written, never enumerated for the desktop; a plain AllocConsole is");
}
int main(int argc, char **argv) {
  setvbuf(stdout, NULL, _IONBF, 0);
  assert(argc == 2);
  struct wr_io io;
  wr_posix_io(&io, argv[1]);
  assert(wr_init(&server, &io, 0));
  server.compat_writer_pid = 1;
  server.console_parent = parent;
  server.session_notify = notify;
  select_process(0);
  native_standard_streams(argv[1]);
  launch_tests();
  fail_thread = 1;
  assert(!AllocConsole() && GetLastError() == 8 &&
         !parameters[0].ConsoleHandle && !GetStdHandle(STD_OUTPUT_HANDLE));
  fail_enroll=1;
  assert(!AllocConsole() && GetLastError()==8 && !parameters[0].ConsoleHandle &&
         !GetStdHandle(STD_OUTPUT_HANDLE));
  fail_resume=1;
  assert(!AllocConsole() && GetLastError()==8 && !parameters[0].ConsoleHandle &&
         !GetStdHandle(STD_OUTPUT_HANDLE) && cancelled_workers==2);
  if (!AllocConsole()) {
    fprintf(stderr, "AllocConsole error=%u\n", GetLastError());
    abort();
  }
  console_id = (uint32_t)(uintptr_t)parameters[0].ConsoleHandle;
  inject('o', 'O', 0);
  inject('x', 'X', 0);
  inject('\b', 8, 0);
  inject('k', 'K', 0);
  inject('\r', 13, 0);
  inject('R', 'R', 0);
  control_on_sleep = 1;
  assert(console_probe() == 0);
  screen_tests();
  output_reader_tests();
  input_tests();
  sharing_security_tests();
  select_process(0);
  assert(AllocConsole());
  console_id=(uint32_t)(uintptr_t)parameters[0].ConsoleHandle;
  HANDLE input=GetStdHandle(STD_INPUT_HANDLE);
  assert(SetConsoleMode(input,0));
  INPUT_RECORD raw;DWORD count;
  event_mode=1;
  unsigned start=simulated_ms;
  assert(ReadConsoleInputW(input,&raw,1,&count) && count==1 &&
         raw.Event.KeyEvent.uChar.UnicodeChar=='I');
  assert(simulated_ms-start==60000);
  puts("PASS blocked ReadConsoleInput: 60 s idle, zero timer wakes/RPC; key-to-read 0 simulated ms");
  event_mode=2;
  assert(ReadConsoleInputW(input,&raw,1,&count) && count==1 &&
         raw.Event.KeyEvent.uChar.UnicodeChar=='B');
  puts("PASS input arriving between empty RPC and wait retains its signal");
  event_mode=3;
  assert(!ReadConsoleInputW(input,&raw,1,&count) && GetLastError()==995);
  for (unsigned i=0;i<64;i++)assert(!events[i].used);
  puts("PASS terminated reader registration closes its event without retaining a dead stack");
  live_threads=1;latch[pid-10]=1;
  assert(k32_console_wait_control((HANDLE)(uintptr_t)0x90c)==W32_WAIT_OBJECT_0);
  puts("PASS service readiness cannot hide a simultaneously signalled application thread");
  k32_console_note_thread_exit(37);
  worker_scenario=1;live_threads=2;start=simulated_ms;fail_open_once=1;
  if (!setjmp(terminate_return)) {worker_entry(NULL);assert(0);}
  assert(terminated==37 && snapshot_closes==3 && watched_tid==9 && simulated_ms-start==60000);
  puts("PASS production control loop: 60 s idle, zero wakes/RPC; thread-object exit closes last application thread");
  for (unsigned i=0;i<64;i++)assert(!events[i].used);
  hidden_console_test();
  wr_destroy(&server);
  puts("PASS interactive CUI production client/server");
  return 0;
}
