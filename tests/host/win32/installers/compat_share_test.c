/* fx-b4inst: compat.exe `shellexec` against a file its child still holds.
 *
 * The fixture's own code (tests/win32/fixtures/installers/compat.c) runs here over a model of
 * what the acceptance run 7c9dd39a (image f0ef0899) recorded: ShellExecute started
 * D:\COMPAT\SUB\SETUP.EXE, the child created C:\WINDOWS\TEMP\CC-four.TXT with dwShareMode 0 and
 * had not closed it yet when the parent's 100 ms poll saw the name; the parent's CreateFile for
 * reading and its DeleteFile both answered ERROR_SHARING_VIOLATION (32), as Windows answers, and
 * the fixture reported "FAIL shellexec-dir exit=0 file=absent" although the child had verified its
 * module name and directory and exited 0.
 *
 * Virtual time (only Sleep and a waiting WinExec advance it). A child's file exists from
 * `visible` and is exclusively open until `closed`. Build with -DCOMPAT_SOURCE='"<file>"' to run
 * the same model over another version of the fixture (the committed one fails case 1).
 * SPDX-License-Identifier: MIT */
#include <assert.h>
#include <setjmp.h>
#include <stdio.h>
#include <string.h>
#ifndef COMPAT_SOURCE
#define COMPAT_SOURCE "../../../win32/fixtures/installers/compat.c"
#endif
#define entry compat_entry
#include COMPAT_SOURCE
#undef entry

#define NEVER 0xffffffffu
struct child_file { const char *path; DWORD visible, closed; const char *bytes; int deleted, reads; DWORD read_at; };
static struct child_file four = {"C:\\WINDOWS\\TEMP\\CC-four.TXT", NEVER, NEVER, "", 0, 0, 0};
static struct child_file five = {"C:\\WINDOWS\\TEMP\\CC-five.TXT", NEVER, NEVER, "", 0, 0, 0};
static struct child_file end5 = {"C:\\WINDOWS\\TEMP\\CC-five.END", NEVER, NEVER, "", 0, 0, 0};
static struct child_file *const children[] = {&four, &five, &end5};
static DWORD now, last_error, exit_code, refused_opens, refused_deletes;
static const char *command_line;
static char log_bytes[512], info_bytes[128], cwd[260];
static unsigned log_used, info_used, shell_calls, winexec_calls;
static jmp_buf finished;
/* The scenario: when the first child's file appears and is closed after ShellExecute, and what it holds. */
static struct { DWORD visible, closed; const char *bytes; } plan;

static struct child_file *child(const char *path) {
  for (unsigned i = 0; i < sizeof(children) / sizeof(*children); i++)
    if (!strcmp(children[i]->path, path)) return children[i];
  return 0;
}
static int exists(const struct child_file *f) { return !f->deleted && f->visible != NEVER && now >= f->visible; }
static int held(const struct child_file *f) { return f->closed == NEVER || now < f->closed; }

DWORD W32API GetLastError(void) { return last_error; }
DWORD W32API GetTickCount(void) { return now; }
void W32API Sleep(DWORD ms) { now += ms; }
char *W32API GetCommandLineA(void) { return (char *)command_line; }
void W32API ExitProcess(DWORD code) { exit_code = code; longjmp(finished, 1); }
HANDLE W32API GetDesktopWindow(void) { return (HANDLE)1; }
DWORD W32API GetModuleFileNameA(HANDLE module, char *out, DWORD cap) {
  static const char name[] = "D:\\COMPAT\\COMPAT.EXE";
  assert(!module && cap > sizeof(name)); memcpy(out, name, sizeof(name)); return sizeof(name) - 1;
}
BOOL W32API SetCurrentDirectoryA(const char *path) { snprintf(cwd, sizeof(cwd), "%s", path); return 1; }
DWORD W32API GetCurrentDirectoryA(DWORD cap, char *out) { assert(cap > strlen(cwd)); strcpy(out, cwd); return (DWORD)strlen(cwd); }
DWORD W32API GetFileAttributesA(const char *path) {
  struct child_file *f = child(path);
  if (f && exists(f)) return 0x20;
  last_error = 2; return 0xffffffffu;
}
HANDLE W32API CreateFileA(const char *path, DWORD access, DWORD share, SECURITY_ATTRIBUTES *sa, DWORD disposition, DWORD flags, HANDLE t) {
  (void)sa; (void)flags; (void)t;
  if (access & 0x40000000u) {   /* the parent's own reports */
    assert(disposition == 2 && !share);
    if (!strcmp(path, "C:\\WINDOWS\\TEMP\\COMPAT.LOG")) return (HANDLE)100;
    assert(!strcmp(path, "C:\\WINDOWS\\TEMP\\COMPAT.INFO")); return (HANDLE)101;
  }
  struct child_file *f = child(path);
  assert(f && access == 0x80000000u && share == 7 && disposition == 3);
  if (!exists(f)) { last_error = 2; return K32_INVALID; }
  /* Windows: the writer opened with dwShareMode 0, so every other open fails until it closes. */
  if (held(f)) { last_error = 32; refused_opens++; return K32_INVALID; }
  f->read_at = now;
  return (HANDLE)(uintptr_t)(f == &four ? 200 : f == &five ? 201 : 202);
}
BOOL W32API ReadFile(HANDLE h, void *out, DWORD cap, DWORD *done, OVERLAPPED *ov) {
  (void)ov;
  struct child_file *f = h == (HANDLE)200 ? &four : h == (HANDLE)201 ? &five : 0;
  assert(f && !held(f));
  DWORD n = f->reads++ ? 0 : (DWORD)strlen(f->bytes);
  assert(n <= cap); memcpy(out, f->bytes, n); *done = n; return 1;
}
BOOL W32API WriteFile(HANDLE h, const void *data, DWORD n, DWORD *done, OVERLAPPED *ov) {
  (void)ov;
  if (h == (HANDLE)100) { assert(log_used + n < sizeof(log_bytes)); memcpy(log_bytes + log_used, data, n); log_used += n; }
  else { assert(h == (HANDLE)101 && info_used + n < sizeof(info_bytes)); memcpy(info_bytes + info_used, data, n); info_used += n; }
  *done = n; return 1;
}
BOOL W32API CloseHandle(HANDLE h) { assert((uintptr_t)h >= 100); return 1; }
BOOL W32API DeleteFileA(const char *path) {
  struct child_file *f = child(path);
  if (!f || !exists(f)) { last_error = 2; return 0; }
  if (held(f)) { last_error = 32; refused_deletes++; return 0; }
  f->deleted = 1; return 1;
}
HANDLE W32API ShellExecuteA(HANDLE owner, const char *verb, const char *file, const char *args, const char *directory, int show) {
  assert(!owner && !strcmp(verb, "open") && !strcmp(file, "SETUP.EXE") && !strcmp(directory, "D:\\COMPAT\\SUB") && show == 1);
  /* "<tag> <module suffix> <cwd suffix>": what the child verifies before it writes OK. */
  assert(!strcmp(args, "four \\COMPAT\\SUB\\SETUP.EXE \"\\COMPAT\\SUB\""));
  assert(!strcmp(cwd, "C:\\WINDOWS\\TEMP"));
  shell_calls++;
  four.deleted = 0; four.reads = 0; four.bytes = plan.bytes;
  four.visible = plan.visible == NEVER ? NEVER : now + plan.visible;
  four.closed = plan.closed == NEVER ? NEVER : now + plan.closed;
  return (HANDLE)33;
}
/* The `idle` child writes its file, closes it and waits in GetMessage; WinExec returns at that point
 * (the strict check judges exactly this). Its .END file follows 3 s later. */
DWORD W32API WinExec(const char *command, DWORD show) {
  assert(show == 1 && strstr(command, "\\GUICHILD.EXE five ") && strstr(command, " idle"));
  winexec_calls++;
  five.deleted = 0; five.reads = 0; five.bytes = "OK five\r\n"; five.visible = now + 40; five.closed = now + 60;
  end5.deleted = 0; end5.visible = now + 3060; end5.closed = now + 3070;
  now += 60;
  return 33;
}
BOOL W32API CreateProcessA(const char *a, char *b, SECURITY_ATTRIBUTES *c, SECURITY_ATTRIBUTES *d, BOOL e, DWORD f, void *g,
                           const char *h, struct shell_startup *i, struct shell_process *j) {
  (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; (void)g; (void)h; (void)i; (void)j; assert(!"shellexec starts no process itself"); return 0;
}
DWORD W32API WaitForSingleObject(HANDLE h, DWORD ms) { (void)h; (void)ms; assert(!"no process handle in shellexec mode"); return 0xffffffffu; }
BOOL W32API GetExitCodeProcess(HANDLE h, DWORD *code) { (void)h; (void)code; assert(!"no process handle in shellexec mode"); return 0; }
BOOL W32API CreatePipe(HANDLE *r, HANDLE *w, SECURITY_ATTRIBUTES *sa, DWORD n) { (void)r; (void)w; (void)sa; (void)n; return 0; }

struct outcome { DWORD code, elapsed, read_at, refused_opens, refused_deletes; };
static struct outcome run_case(DWORD visible, DWORD closed, const char *bytes) {
  now = 1000; last_error = 0; exit_code = 99; refused_opens = refused_deletes = 0;
  log_used = info_used = shell_calls = winexec_calls = 0; cwd[0] = 0;
  memset(log_bytes, 0, sizeof(log_bytes)); memset(info_bytes, 0, sizeof(info_bytes));
  for (unsigned i = 0; i < sizeof(children) / sizeof(*children); i++) {
    children[i]->visible = children[i]->closed = NEVER; children[i]->deleted = 0; children[i]->reads = 0; children[i]->read_at = 0;
  }
  plan.visible = visible; plan.closed = closed; plan.bytes = bytes;
  command_line = "D:\\COMPAT\\COMPAT.EXE shellexec strict";
  failures = 0; report = 0;
  if (!setjmp(finished)) { compat_entry(); assert(!"the fixture ends with ExitProcess"); }
  assert(shell_calls == 1);
  return (struct outcome){exit_code, now - 1000, four.read_at ? four.read_at - 1000 : 0, refused_opens, refused_deletes};
}
#define PASSED "OK shellexec-dir\r\nOK winexec-gui-child\r\nDONE 0\r\n"

int main(void) {
  struct outcome o;
  /* 1. Run 7c9dd39a: the name appears 350 ms after ShellExecute, the child closes the file at 520 ms. The parent's
   * poll (0, 100, ... ms) sees the name at 400 ms, while the file is still exclusively the child's. */
  o = run_case(350, 520, "OK four\r\n");
  if (strcmp(log_bytes, PASSED) || o.code) {
    printf("FAIL child still writing when the name appears: exit=%u refused_opens=%u refused_deletes=%u log=%s", (unsigned)o.code,
           (unsigned)o.refused_opens, (unsigned)o.refused_deletes, log_bytes);
    fflush(stdout);
  }
  assert(!strcmp(log_bytes, PASSED) && !o.code);
  assert(o.refused_opens >= 1 && !o.refused_deletes);   /* the open was refused, asked again, and the file removed afterwards */
  assert(o.read_at >= 520 && o.read_at < 620);          /* read once the writer had closed it, not a poll interval later */
  assert(four.deleted && five.deleted && winexec_calls == 1);
  assert(!strcmp(info_bytes, "winexec-waited-for-input-idle=1\r\n"));
  puts("PASS a child still holding its file when its name appears: the reader waits for the close (ERROR_SHARING_VIOLATION asked again)");

  /* 2. The runs that passed (f302f10f, f51c5028): written and closed between two polls. Nothing changes. */
  o = run_case(10, 20, "OK four\r\n");
  assert(!strcmp(log_bytes, PASSED) && !o.code && !o.refused_opens && o.read_at == 100);
  puts("PASS a child that closed its file before the next poll: read at once, as before");

  /* 3. The verdict is the same: other bytes are a failure, with the child's own diagnosis in the report. */
  o = run_case(350, 520, "FAIL four module=D:\\COMPAT\\SETUP.EXE cwd=C:\\WINDOWS\\TEMP\r\n");
  assert(o.code == 1 && strstr(log_bytes, "FAIL shellexec-dir exit=0 file=FAIL four module=D:\\COMPAT\\SETUP.EXE cwd=C:\\WINDOWS\\TEMP") &&
         strstr(log_bytes, "OK winexec-gui-child\r\nDONE 1\r\n"));
  o = run_case(10, 20, "OK four\r\nextra");
  assert(o.code == 1 && strstr(log_bytes, "FAIL shellexec-dir ") && strstr(log_bytes, "DONE 1\r\n"));
  puts("PASS a child that reports a wrong module or directory, or other bytes: still FAIL shellexec-dir");

  /* 4. A child that never starts (ShellExecute resolved nothing in lpDirectory): no file after 60 s. */
  o = run_case(NEVER, NEVER, "");
  assert(o.code == 1 && strstr(log_bytes, "FAIL shellexec-dir exit=0 file=absent\r\n") && o.elapsed >= 60000 && o.elapsed < 62000);
  puts("PASS no file after 60 s: FAIL shellexec-dir file=absent, as before");

  /* 5. A writer that never closes its file is not waited for indefinitely and is a failure by name. */
  o = run_case(350, NEVER, "OK four\r\n");
  assert(o.code == 1 && strstr(log_bytes, "FAIL shellexec-dir exit=0 file=locked\r\n") && strstr(log_bytes, "DONE 1\r\n"));
  assert(o.elapsed >= 60000 && o.elapsed < 63000 && o.refused_opens > 100 && o.refused_deletes == 1 && !four.deleted);
  puts("PASS a writer that never closes its file: FAIL shellexec-dir file=locked after 60 s");
  return 0;
}
