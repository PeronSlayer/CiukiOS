/* fx-inst-engines: the CRTDLL-only entries of sdk/win32/crtdll/crtdll.c on the host, against
 * Wine 10.0 (dlls/msvcrt/data.c __GetMainArgs and msvcrt_init_args under _CRTDLL, string.c).
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../../../sdk/win32/crtdll/crtdll.c"

static int seen_argc_wildcards, seen_new_mode = -1;
uint32_t WINAPI GetVersion(void) { return 0xc0000a04u; } /* Windows 98: 4.10, build field 0xc000 */
int CDECL __getmainargs(int *argc, char ***argv, char ***envp, int expand_wildcards, int *new_mode) {
  static char *args[] = {"setup.exe", "/s", 0}, *env[] = {"A=B", 0};
  *argc = 2;
  *argv = args;
  *envp = env;
  seen_argc_wildcards = expand_wildcards;
  seen_new_mode = *new_mode;
  return 0;
}

int main(void) {
  assert(crtdll_main(0, 1, 0) == 1);
  assert(crtdll_baseversion == 0xc000 && crtdll_basemajor == 0xc0 && crtdll_baseminor == 0);
  assert(crtdll_cpumode == 1 && crtdll_osmode == 1);
  int argc = 0;
  char **argv = 0, **envp = 0;
  crtdll_GetMainArgs(&argc, &argv, &envp, 1);
  assert(argc == 2 && !strcmp(argv[1], "/s") && !strcmp(envp[0], "A=B") && seen_argc_wildcards == 1 && seen_new_mode == 0);
  const char text[] = "  \t xyz";
  assert(crtdll_strspnp(text, " \t") == text + 4);
  assert(crtdll_strspnp("   ", " ") == NULL && crtdll_strspnp("", " ") == NULL);
  assert(!strcmp(crtdll_strspnp("abc", ""), "abc"));
  assert(crtdll_strdec(text, text + 3) == text + 2 && crtdll_strinc(text) == text + 1);
  assert(crtdll_strninc(text, 5) == text + 5 && crtdll_strnextc("\xe9x") == 0xe9);
  assert(crtdll_matherr(0) == 0);
  puts("PASS crtdll own entries: __GetMainArgs new_mode 0, base version from GetVersion, _strspnp/_strdec/_strinc/_strninc/_strnextc, _matherr");
  return 0;
}
