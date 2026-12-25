/* Authored installer process-creation probe (fx-inst-acceptance, the four
 * fx-installcompat QEMU proposals in one program). It runs on the installer CD
 * (D:\COMPAT\COMPAT.EXE <mode>) and records one line per check in
 * C:\WINDOWS\TEMP\COMPAT.LOG: "OK <check>\r\n" or "FAIL <check> <detail>\r\n",
 * then "DONE <failures>\r\n". Modes: `relative` (the three relative-* checks: QEMU case
 * acc-installer-relative-child), `shellexec` (shellexec-dir and winexec-gui-child:
 * acc-installer-shellexec-dir), `dos` (the three dos-* checks: acc-installer-dos-from-win32),
 * `dospipe` (the two dos-pipe-* checks: acc-installer-dos-pipe), `win32` (relative and shellexec: the H1 twin) and `all`.
 * A second word `strict` (shellexec mode, QEMU) makes winexec-gui-child judge that WinExec waited for the child's
 * first GetMessage; without it the wait is recorded in COMPAT.INFO and not judged (H1 does not model the
 * cross-process input-idle query).
 *
 *   relative-cwd-search      CreateProcess("CHILD.EXE ...") of a bare name found in the
 *                            parent's current directory (an installer that enters its
 *                            install folder first); the child sees a fully qualified
 *                            module name (Microsoft Learn CreateProcess: search order)
 *   relative-app-dir-search  a bare name found in the directory of the parent's image,
 *                            started with lpCurrentDirectory elsewhere (the Worms
 *                            SETUP.EXE case): module name qualified, directory as given
 *   relative-no-extension    "CHILD" gets ".exe" appended (CreateProcess Remarks)
 *   shellexec-dir            ShellExecute(0,"open","SETUP.EXE",args,<CD>\SUB,SW_SHOWNORMAL)
 *                            resolves the relative file in lpDirectory
 *   winexec-gui-child        WinExec of a GUI child returns > 31 and the child runs; whether
 *                            WinExec waited for its first GetMessage is recorded in
 *                            C:\WINDOWS\TEMP\COMPAT.INFO. Judged with `strict`: the child
 *                            (compatchild.exe `idle`) writes its file, waits 3 s in GetMessage and
 *                            writes CC-five.END; WinExec must return after the first file and
 *                            before the second (input idle reached, child still running)
 *   dos-exe-exit-code        (all) CreateProcess of a DOS .EXE, wait, GetExitCodeProcess = 3
 *   dos-batch                (all) CreateProcess of a .BAT with an argument, wait, exit 0,
 *                            the batch's redirection wrote its file in the current directory
 *   dos-command-com          (all) "command.com /c echo hi> CMD.TXT"
 *   dos-pipe-stdout          (dospipe) PIPE.EXE, a DOS .EXE, with STARTF_USESTDHANDLES on two anonymous
 *                            pipes: "ciuki\r\n" written to its standard input comes back as
 *                            "got:ciuki..." on its standard output (fx-dosfromwin part 6 (d))
 *   dos-pipe-exit-code       (dospipe) the same process exits with code 5
 *
 * The DOS checks need the desktop's DOS Box (the QEMU case only; docs/validation/
 * fx-dosfromwin.md). No commercial bytes. SPDX-License-Identifier: MIT */
#include <w32/kernel32.h>
#include <w32/shell.h>
extern void W32API ExitProcess(DWORD);
extern char *W32API GetCommandLineA(void);
extern BOOL W32API SetCurrentDirectoryA(const char *);
extern BOOL W32API GetExitCodeProcess(HANDLE, DWORD *);
extern DWORD W32API WinExec(const char *, DWORD);
extern HANDLE W32API GetDesktopWindow(void);
extern HANDLE W32API ShellExecuteA(HANDLE, const char *, const char *, const char *, const char *, int);
extern BOOL W32API CreatePipe(HANDLE *, HANDLE *, SECURITY_ATTRIBUTES *, DWORD);
static HANDLE report;
static unsigned failures;
static unsigned length(const char *s) { unsigned n = 0; while (s[n]) n++; return n; }
static char lower(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }
static int starts(const char *s, const char *prefix) {
  for (; *prefix; s++, prefix++) if (lower(*s) != lower(*prefix)) return 0;
  return 1;
}
static unsigned put(char *to, unsigned at, const char *s) { while (*s) to[at++] = *s++; to[at] = 0; return at; }
static void write_line(const char *a, const char *b, const char *c) {
  char line[400]; unsigned n = put(line, 0, a);
  if (b) n = put(line, n, b);
  if (c) n = put(line, n, c);
  n = put(line, n, "\r\n"); DWORD done; WriteFile(report, line, n, &done, 0);
}
static void verdict(const char *check, int ok, const char *detail) {
  if (ok) write_line("OK ", check, 0);
  else {
    char text[460]; unsigned n = put(text, 0, check); n = put(text, n, " "); put(text, n, detail ? detail : "");
    failures++; write_line("FAIL ", text, 0);
  }
}
/* "<tag> <module suffix> <cwd suffix>" for a child at <dir>\<name> started in <cwd suffix>. */
static void arguments(char *to, const char *tag, const char *directory_suffix, const char *name, const char *cwd_suffix, const char *mode) {
  unsigned n = put(to, 0, tag); n = put(to, n, " "); n = put(to, n, directory_suffix); n = put(to, n, "\\");
  n = put(to, n, name); n = put(to, n, " \""); n = put(to, n, cwd_suffix); n = put(to, n, "\"");
  if (mode) { n = put(to, n, " "); put(to, n, mode); }
}
/* The bytes of a file another process wrote: -1 no such file, -2 its writer never closed it.
 * fx-b4inst: the children write with dwShareMode 0 (compatchild.c), so from their CreateFile to their CloseHandle
 * the file exists (GetFileAttributes answers, which is what the waits below poll) and nobody else can open it:
 * Microsoft Learn, CreateFileA, dwShareMode, "If this parameter is zero and CreateFile succeeds, the file or device
 * cannot be shared and cannot be opened again until the handle to the file or device is closed"; the refused open
 * is ERROR_SHARING_VIOLATION (32). That is Windows' answer as much as ours: a reader that looks between the
 * writer's two calls is refused. Acceptance run 7c9dd39a (image f0ef0899) read CC-four.TXT in that interval
 * (error 32, "FAIL shellexec-dir exit=0 file=absent") while the child had judged itself right and ended with
 * code 0. A program that reads what another one writes waits for the writer: the open is asked again while it is
 * refused for sharing, for as long as the waits for the file itself (60 s). The verdict on the bytes is unchanged,
 * and a file whose writer never lets go is still a failure ("file=locked"). */
#define ERROR_SHARING_VIOLATION 32u
static int read_file(const char *path, char *out, unsigned cap) {
  HANDLE h; DWORD n = 0, begin = GetTickCount();
  for (;;) {
    h = CreateFileA(path, 0x80000000u, 7, 0, 3, 0, 0);
    if (h != K32_INVALID) break;
    if (GetLastError() != ERROR_SHARING_VIOLATION) return -1;
    if (GetTickCount() - begin >= 60000) return -2;
    Sleep(50);
  }
  if (!ReadFile(h, out, cap - 1, &n, 0)) n = 0;
  CloseHandle(h); out[n] = 0; return (int)n;
}
static void forget(const char *path) { DeleteFileA(path); }
/* Run a command line (lpApplicationName NULL); returns the exit code or -1. */
static int run(const char *command, const char *directory, DWORD wait_ms) {
  static struct shell_startup si; static struct shell_process pi; char line[500]; DWORD code = 0;
  unsigned i; for (i = 0; i < sizeof(si); i++) ((char *)&si)[i] = 0;
  for (i = 0; i < sizeof(pi); i++) ((char *)&pi)[i] = 0;
  si.size = sizeof(si); put(line, 0, command);
  if (!CreateProcessA(0, line, 0, 0, 0, 0, 0, directory, &si, &pi)) return -1;
  if (WaitForSingleObject(pi.process, wait_ms) != 0) { CloseHandle(pi.process); CloseHandle(pi.thread); return -2; }
  GetExitCodeProcess(pi.process, &code); CloseHandle(pi.process); CloseHandle(pi.thread);
  return (int)code;
}
static void child_verdict(const char *check, const char *tag, int code) {
  char path[120], text[400], want[80]; unsigned n = put(path, 0, "C:\\WINDOWS\\TEMP\\CC-");
  n = put(path, n, tag); put(path, n, ".TXT");
  n = put(want, 0, "OK "); n = put(want, n, tag); put(want, n, "\r\n");
  int got = read_file(path, text, sizeof(text));
  if (code != 0 || got < 0 || !starts(text, want) || (unsigned)got != length(want)) {
    char detail[500]; unsigned k = put(detail, 0, "exit="); k = put(detail, k, code == 0 ? "0" : code == -1 ? "-1" : code == -2 ? "-2" : "n");
    k = put(detail, k, " file="); put(detail, k, got == -2 ? "locked" : got < 0 ? "absent" : text);
    verdict(check, 0, detail);
  } else verdict(check, 1, 0);
  forget(path);
}
static void run_child(const char *check, const char *tag, const char *command_prefix, const char *name,
                      const char *directory_suffix, const char *directory, const char *cwd_suffix) {
  char command[420], args[300]; unsigned n;
  arguments(args, tag, directory_suffix, name, cwd_suffix, 0);
  n = put(command, 0, command_prefix); put(command, n, args);
  { char path[120]; unsigned k = put(path, 0, "C:\\WINDOWS\\TEMP\\CC-"); k = put(path, k, tag); put(path, k, ".TXT"); forget(path); }
  child_verdict(check, tag, run(command, directory, 60000));
}
static int word_is(const char *s, const char *word) {
  unsigned i = 0;
  while (word[i] && lower(s[i]) == word[i]) i++;
  return !word[i] && (!s[i] || s[i] == ' ' || s[i] == '"');
}
static int file_starts(const char *path, const char *want, char *seen, unsigned cap) {
  int got = read_file(path, seen, cap);
  return got >= 0 && starts(seen, want);
}
int W32API entry(void) {
  static char module[260], base[260], sub[300], sub_suffix[300], dos[400], text[400];
  int do_relative = 0, do_shell = 0, do_dos = 0, do_pipe = 0, strict = 0, i;
  const char *cmd = GetCommandLineA(), *mode = cmd, *before = cmd;
  for (i = 0; cmd[i]; i++) if (cmd[i] == ' ') { before = mode; mode = cmd + i + 1; }
  if (word_is(mode, "strict")) { strict = 1; mode = before; }
  if (word_is(mode, "relative")) do_relative = 1;
  else if (word_is(mode, "shellexec")) do_shell = 1;
  else if (word_is(mode, "dos")) do_dos = 1;
  else if (word_is(mode, "dospipe")) do_pipe = 1;
  else if (word_is(mode, "win32")) do_relative = do_shell = 1;
  else if (word_is(mode, "all")) do_relative = do_shell = do_dos = 1;
  else ExitProcess(4);
  DWORD n = GetModuleFileNameA(0, module, sizeof(module));
  if (!n || n >= sizeof(module) || module[1] != ':') ExitProcess(2);
  for (i = (int)n; i > 0 && module[i] != '\\'; i--) {}
  for (int k = 0; k < i; k++) base[k] = module[k];
  base[i] = 0;
  put(sub, put(sub, 0, base), "\\SUB");
  put(sub_suffix, 0, sub + 2);
  /* A GUI program has user32 loaded: only then does kernel32 WinExec wait for the child's input idle
   * (Wine 10.0 dlls/kernel32/process.c WinExec: "if (GetModuleHandleW(user32))"). */
  (void)GetDesktopWindow();
  report = CreateFileA("C:\\WINDOWS\\TEMP\\COMPAT.LOG", 0x40000000u, 0, 0, 2, 128, 0);
  if (report == K32_INVALID) ExitProcess(3);
  if (do_relative) {
  /* Bare-name lookup with the child's directory entered first (cwd search). */
  SetCurrentDirectoryA(sub);
  run_child("relative-cwd-search", "one", "CHILD.EXE ", "CHILD.EXE", sub_suffix, 0, sub_suffix);
  /* Bare name beside the parent's image, lpCurrentDirectory elsewhere. */
  SetCurrentDirectoryA("C:\\WINDOWS\\TEMP");
  run_child("relative-app-dir-search", "two", "CHILD2.EXE ", "CHILD2.EXE", base + 2, sub, sub_suffix);
  SetCurrentDirectoryA(sub);
  run_child("relative-no-extension", "three", "CHILD ", "CHILD.EXE", sub_suffix, 0, sub_suffix);
  }
  if (do_shell) {
  /* ShellExecute of a relative file in lpDirectory. */
  SetCurrentDirectoryA("C:\\WINDOWS\\TEMP");
  { char args[300]; arguments(args, "four", sub_suffix, "SETUP.EXE", sub_suffix, 0);
    forget("C:\\WINDOWS\\TEMP\\CC-four.TXT");
    uintptr_t r = (uintptr_t)ShellExecuteA(0, "open", "SETUP.EXE", args, sub, 1);
    if (r <= 32) verdict("shellexec-dir", 0, "ShellExecute failed");
    else {
      DWORD begin = GetTickCount();
      while (GetFileAttributesA("C:\\WINDOWS\\TEMP\\CC-four.TXT") == 0xffffffffu && GetTickCount() - begin < 60000) Sleep(100);
      child_verdict("shellexec-dir", "four", 0);
    } }
  /* WinExec of a GUI child (user32 is loaded here, so kernel32 waits for its input idle). */
  { char command[1024], args[700], inherited[260]; unsigned k = put(command, 0, sub); k = put(command, k, "\\GUICHILD.EXE ");
    /* The child inherits the directory selected by SetCurrentDirectory.
     * Native-layout views may resolve its compatibility spelling. */
    DWORD cwd_length = GetCurrentDirectoryA(sizeof(inherited), inherited);
    if (!cwd_length || cwd_length >= sizeof(inherited)) inherited[0] = 0;
    arguments(args, "five", sub_suffix, "GUICHILD.EXE", inherited[0] ? inherited + 2 : "<invalid>", strict ? "idle" : "gui"); put(command, k, args);
    forget("C:\\WINDOWS\\TEMP\\CC-five.TXT"); forget("C:\\WINDOWS\\TEMP\\CC-five.END");
    DWORD r = WinExec(command, 1);
    if (r <= 31) verdict("winexec-gui-child", 0, "WinExec failed");
    else {
      /* Whether WinExec waited (the file is there on return) is recorded in COMPAT.INFO; `strict` judges it:
       * Windows 98's WinExec returns when the child calls GetMessage (Microsoft Learn), and the `idle` child
       * is still waiting for its 3 s timer then. H1 answers the cross-process input-idle query with an error
       * (one GUI queue), so the twin runs without `strict`. */
      int early = GetFileAttributesA("C:\\WINDOWS\\TEMP\\CC-five.TXT") != 0xffffffffu;
      int ended = GetFileAttributesA("C:\\WINDOWS\\TEMP\\CC-five.END") != 0xffffffffu;
      DWORD begin = GetTickCount();
      while (GetFileAttributesA("C:\\WINDOWS\\TEMP\\CC-five.TXT") == 0xffffffffu && GetTickCount() - begin < 60000) Sleep(100);
      if (strict && !early) { verdict("winexec-gui-child", 0, "WinExec returned before the child's file existed (no wait for its first GetMessage)"); forget("C:\\WINDOWS\\TEMP\\CC-five.TXT"); }
      else if (strict && ended) { verdict("winexec-gui-child", 0, "WinExec returned only after the child ended (waited for its exit, not its first GetMessage)"); forget("C:\\WINDOWS\\TEMP\\CC-five.TXT"); }
      else child_verdict("winexec-gui-child", "five", 0);
      { HANDLE info = CreateFileA("C:\\WINDOWS\\TEMP\\COMPAT.INFO", 0x40000000u, 0, 0, 2, 128, 0); DWORD done;
        const char *text = early ? "winexec-waited-for-input-idle=1\r\n" : "winexec-waited-for-input-idle=0\r\n";
        if (info != K32_INVALID) { WriteFile(info, text, length(text), &done, 0); CloseHandle(info); } }
    } }
  }
  if (do_dos) {
    int code;
    SetCurrentDirectoryA("C:\\WINDOWS\\TEMP");   /* the DOS programs write beside the current directory */
    put(dos, put(dos, 0, base), "\\EXIT3.EXE");
    code = run(dos, 0, 120000);
    if (code == 3) verdict("dos-exe-exit-code", 1, 0);
    else { put(text, put(text, 0, "exit="), code == -1 ? "-1 (not started)" : code == -2 ? "-2 (timeout)" : "other"); verdict("dos-exe-exit-code", 0, text); }
    forget("C:\\WINDOWS\\TEMP\\BAT.TXT");
    put(dos, put(dos, 0, base), "\\SETUPB.BAT BAT.TXT");
    code = run(dos, 0, 120000);
    if (code == 0 && file_starts("C:\\WINDOWS\\TEMP\\BAT.TXT", "ok", text, sizeof(text))) verdict("dos-batch", 1, 0);
    else verdict("dos-batch", 0, code ? "batch failed" : "no output file");
    forget("C:\\WINDOWS\\TEMP\\CMD.TXT");
    code = run("command.com /c echo hi> CMD.TXT", 0, 120000);
    if (code == 0 && file_starts("C:\\WINDOWS\\TEMP\\CMD.TXT", "hi", text, sizeof(text))) verdict("dos-command-com", 1, 0);
    else verdict("dos-command-com", 0, code ? "command.com failed" : "no output file");
  }
  if (do_pipe) {
    /* fx-dosfromwin part 6 (d): a DOS .EXE with STARTF_USESTDHANDLES on anonymous pipes. */
    static SECURITY_ATTRIBUTES inheritable = {sizeof(SECURITY_ATTRIBUTES), 0, 1};
    HANDLE in_read = 0, in_write = 0, out_read = 0, out_write = 0;
    static struct shell_startup si; static struct shell_process pi;
    char line[300], output[200]; unsigned got = 0, k, n; DWORD code = 0, done = 0; int started = 0; const char *why = "CreatePipe failed";
    SetCurrentDirectoryA("C:\\WINDOWS\\TEMP");
    for (k = 0; k < sizeof(si); k++) ((char *)&si)[k] = 0;
    for (k = 0; k < sizeof(pi); k++) ((char *)&pi)[k] = 0;
    output[0] = 0;
    if (CreatePipe(&in_read, &in_write, &inheritable, 0) && CreatePipe(&out_read, &out_write, &inheritable, 0)) {
      WriteFile(in_write, "ciuki\r\n", 7, &done, 0);
      CloseHandle(in_write);                       /* end of input after the line */
      si.size = sizeof(si); si.flags = 0x100;      /* STARTF_USESTDHANDLES */
      si.input = in_read; si.output = out_write; si.error = out_write;
      why = "CreateProcess failed";
      put(line, put(line, 0, base), "\\PIPE.EXE");
      if (CreateProcessA(0, line, 0, 0, 1, 0, 0, 0, &si, &pi)) {
        started = 1;
        CloseHandle(in_read); CloseHandle(out_write);   /* the parent keeps no copy of the child's ends */
        if (WaitForSingleObject(pi.process, 120000) == 0) GetExitCodeProcess(pi.process, &code); else code = 0xfffffffeu;
        CloseHandle(pi.process); CloseHandle(pi.thread);
        for (;;) {                                   /* the child ended: what it wrote is in the pipe, then end of file */
          n = 0;
          if (!ReadFile(out_read, output + got, (DWORD)(sizeof(output) - 1 - got), &n, 0) || !n) break;
          got += n; if (got >= sizeof(output) - 1) break;
        }
        output[got] = 0;
      }
    }
    if (started && starts(output, "got:ciuki")) verdict("dos-pipe-stdout", 1, 0);
    else { put(text, put(text, 0, started ? "output=" : why), started ? output : ""); verdict("dos-pipe-stdout", 0, text); }
    if (started && code == 5) verdict("dos-pipe-exit-code", 1, 0);
    else verdict("dos-pipe-exit-code", 0, !started ? why : code == 0xfffffffeu ? "timeout" : code == 9 ? "exit=9 (a DOS call failed)" : "exit code is not 5");
  }
  { char done[16]; unsigned k = put(done, 0, "DONE "); done[k++] = (char)('0' + failures % 10); done[k] = 0;
    write_line(done, 0, 0); }
  CloseHandle(report);
  ExitProcess(failures ? 1 : 0);
  return 0;
}
