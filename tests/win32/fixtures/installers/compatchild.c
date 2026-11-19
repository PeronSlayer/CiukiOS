/* Authored child of the installer process-creation checks (fx-inst-acceptance,
 * fx-installcompat). Started by compat.exe, by ShellExecute, by WinExec and by
 * a Win16 program, it verifies what Windows 98 gives a child of any of them
 * and writes the verdict to C:\WINDOWS\TEMP\CC-<tag>.TXT:
 *
 *   command line  <tag> <module-suffix> <cwd-suffix> [gui]
 *   module        GetModuleFileNameA is fully qualified ("X:\...") and ends
 *                 with <module-suffix> (case-insensitive), whatever the child was
 *                 named on the command line (a bare name, no extension);
 *   directory     GetCurrentDirectoryA is "X:" + <cwd-suffix> ("*" accepts any).
 *
 * The file holds "OK <tag>\r\n", or "FAIL <tag> module=... cwd=...\r\n" to
 * diagnose. With "gui" the child writes first and only then PostQuitMessage and
 * GetMessage (a quit message pending: the call returns at once and the child
 * ends). With "idle" it writes first, then arms a 3 s timer and waits in
 * GetMessage with nothing pending, the first input-idle point of a GUI
 * process, and writes C:\WINDOWS\TEMP\CC-<tag>.END when the timer message
 * arrives: a WinExec that waited for the child's first GetMessage returns
 * after the .TXT file and before the .END file (Microsoft Learn, WinExec:
 * "returns when the started process calls the GetMessage function or a
 * time-out limit is reached"). No commercial bytes.
 * SPDX-License-Identifier: MIT */
#include <w32/kernel32.h>
#include <w32/user32.h>
extern char *W32API GetCommandLineA(void);
extern void W32API ExitProcess(DWORD);
static char lower(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }
static int equal(const char *a, const char *b) {
  for (; *a && *b; a++, b++) if (lower(*a) != lower(*b)) return 0;
  return *a == *b;
}
static char *word(char *p, char **start) {
  while (*p == ' ') p++;
  *start = p;
  if (*p == '"') { (*start)++; p++; while (*p && *p != '"') p++; }
  else while (*p && *p != ' ') p++;
  if (*p) *p++ = 0;
  return p;
}
static unsigned append(char *to, unsigned at, const char *s) { while (*s) to[at++] = *s++; return at; }
int W32API entry(void) {
  static char line[600], mod[260], cwd[260], out[700];
  char *p = GetCommandLineA(), *skip, *tag, *want_module, *want_cwd, *mode;
  unsigned n = 0;
  while (p[n] && n < sizeof(line) - 1) { line[n] = p[n]; n++; }
  line[n] = 0;
  p = word(line, &skip);
  p = word(p, &tag); p = word(p, &want_module); p = word(p, &want_cwd); word(p, &mode);
  DWORD m = GetModuleFileNameA(0, mod, sizeof(mod)), c = GetCurrentDirectoryA(sizeof(cwd), cwd);
  int ok = m && m < sizeof(mod) && c && c < sizeof(cwd) && mod[1] == ':' && mod[2] == '\\' && cwd[1] == ':' &&
           equal(mod + 2, want_module) && (equal(want_cwd, "*") || equal(cwd + 2, want_cwd));
  unsigned at = 0;
  if (ok) { at = append(out, at, "OK "); at = append(out, at, tag); at = append(out, at, "\r\n"); }
  else {
    at = append(out, at, "FAIL "); at = append(out, at, tag); at = append(out, at, " module=");
    at = append(out, at, mod); at = append(out, at, " cwd="); at = append(out, at, cwd); at = append(out, at, "\r\n");
  }
  static char path[] = "C:\\WINDOWS\\TEMP\\CC-";
  char name[160]; unsigned k = append(name, 0, path);
  k = append(name, k, tag); k = append(name, k, ".TXT"); name[k] = 0;
  HANDLE h = CreateFileA(name, 0x40000000u, 0, 0, 2, 128, 0); DWORD done;
  if (h != K32_INVALID) { WriteFile(h, out, at, &done, 0); CloseHandle(h); }
  if (mode && equal(mode, "gui")) { MSG msg; PostQuitMessage(0); GetMessageA(&msg, 0, 0, 0); }
  if (mode && equal(mode, "idle")) {
    MSG msg;
    SetTimer(0, 1, 3000, 0);
    GetMessageA(&msg, 0, 0, 0);
    k = append(name, 0, path); k = append(name, k, tag); k = append(name, k, ".END"); name[k] = 0;
    h = CreateFileA(name, 0x40000000u, 0, 0, 2, 128, 0);
    if (h != K32_INVALID) { WriteFile(h, "end\r\n", 5, &done, 0); CloseHandle(h); }
  }
  ExitProcess(ok ? 0 : 1);
  return 0;
}
