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
static DWORD spawn_flags, spawn_pid = 11, resumed, live_threads = 2,
                          snapshot_closes;
DWORD W32API GetCurrentProcessId(void) { return pid; }
HANDLE W32API CreateToolhelp32Snapshot(DWORD flags, DWORD target) {
  assert(flags == 2 && !target);
  return (HANDLE)(uintptr_t)0x904;
}
BOOL W32API Process32First(HANDLE h, struct process_entry *e) {
  assert((uintptr_t)h == 0x904 && e->size == sizeof(*e));
  e->pid = pid;
  e->threads = live_threads;
  return 1;
}
BOOL W32API Process32Next(HANDLE h, struct process_entry *e) {
  (void)h;
  (void)e;
  return 0;
}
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

extern int k32_console_poll(void);
extern int k32_console_reap_threads(void);
extern void k32_console_note_thread_exit(DWORD);
extern BOOL k32_console_child(DWORD);
extern BOOL k32_console_close(HANDLE);
extern DWORD W32API console_probe(void);
extern DWORD W32API gui_console_probe(void);
DWORD W32API GetLastError(void) { return error; }
void W32API SetLastError(DWORD e) { error = e; }
void *k32_alloc(DWORD n) { return calloc(1, n ? n : 1); }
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
  (void)entry;
  (void)arg;
  (void)flags;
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
  if ((uintptr_t)h == 0x904)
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
  if (header->operation == W32_PROCESS) {
    struct ciuki_w32_spawn_args *a = args;
    assert(size == sizeof(*a));
    spawn_flags = a->flags;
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
  if (header->operation == W32_SYSTEM)
    return 0;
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
  size_t count = 0;
  uint32_t e = wr_dispatch(&server, pid, input, n, output, cap, &count);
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
         r.key == console_id);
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
int main(int argc, char **argv) {
  setvbuf(stdout, NULL, _IONBF, 0);
  assert(argc == 2);
  struct wr_io io;
  wr_posix_io(&io, argv[1]);
  assert(wr_init(&server, &io, 0));
  server.compat_writer_pid = 1;
  server.console_parent = parent;
  select_process(0);
  fail_thread = 1;
  assert(!AllocConsole() && GetLastError() == 8 &&
         !parameters[0].ConsoleHandle && !GetStdHandle(STD_OUTPUT_HANDLE));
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
  input_tests();
  sharing_security_tests();
  assert(!k32_console_reap_threads());
  k32_console_note_thread_exit(37);
  live_threads = 1;
  if (!setjmp(terminate_return)) {
    k32_console_reap_threads();
    assert(0);
  }
  assert(terminated == 37 && snapshot_closes == 2);
  puts("PASS private console control thread does not keep the process alive "
       "after its last application thread exits");
  wr_destroy(&server);
  puts("PASS interactive CUI production client/server");
  return 0;
}
