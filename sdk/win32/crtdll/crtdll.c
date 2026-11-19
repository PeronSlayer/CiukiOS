/* CRTDLL.DLL, the C runtime Windows 98 ships beside MSVCRT.DLL (fx-inst-engines).
 *
 * Wine 10.0 builds dlls/crtdll from the msvcrt sources with -D_CRTDLL; the
 * exports CRTDLL shares with MSVCRT are forwarders to the qualified reused
 * Wine msvcrt.dll here (scripts/win32/crtdll.py, from the pinned Wine
 * crtdll.spec and msvcrt.spec). This unit holds what only CRTDLL has, as
 * Wine 10.0 implements it: __GetMainArgs (dlls/msvcrt/data.c), the
 * _base*_dll, _cpumode_dll and _osmode_dll variables (data.c msvcrt_init_args)
 * and _matherr (math.c), _strdec, _strinc, _strnextc, _strninc and _strspnp
 * (string.c). MinGW programs of the late 1990s link against CRTDLL: the
 * Ghost Installer package unpacker (unpack.dll) imports _fdopen, _open,
 * _open_osfhandle, setbuf and printf from it.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <stddef.h>
#include <stdint.h>

#define CDECL __attribute__((cdecl))
#define WINAPI __attribute__((stdcall))

extern uint32_t WINAPI GetVersion(void);
extern int CDECL __getmainargs(int *argc, char ***argv, char ***envp, int expand_wildcards, int *new_mode);

unsigned int crtdll_basemajor, crtdll_baseminor, crtdll_baseversion;
unsigned int crtdll_cpumode = 1, crtdll_osmode = 1;

/* Wine msvcrt_init_args under _CRTDLL: the version word GetVersion returns
 * in its high half (the Windows 98 build field, bit 31 set). */
int WINAPI crtdll_main(void *instance, uint32_t reason, void *reserved) {
  (void)instance;
  (void)reserved;
  if (reason == 1) {
    crtdll_baseversion = GetVersion() >> 16;
    crtdll_basemajor = crtdll_baseversion >> 8;
    crtdll_baseminor = crtdll_baseversion & 0xff;
  }
  return 1;
}

void CDECL crtdll_GetMainArgs(int *argc, char ***argv, char ***envp, int expand_wildcards) {
  int new_mode = 0;
  __getmainargs(argc, argv, envp, expand_wildcards, &new_mode);
}

int CDECL crtdll_matherr(void *exception) {
  (void)exception;
  return 0;
}

char *CDECL crtdll_strdec(const char *start, const char *current) {
  (void)start;
  return (char *)(current - 1);
}

char *CDECL crtdll_strinc(const char *str) { return (char *)(str + 1); }

unsigned int CDECL crtdll_strnextc(const char *str) { return (unsigned char)str[0]; }

char *CDECL crtdll_strninc(const char *str, size_t count) { return (char *)(str + count); }

char *CDECL crtdll_strspnp(const char *str, const char *set) {
  for (;; str++) {
    const char *s = set;
    while (*s && *s != *str)
      s++;
    if (!*s)
      break;
  }
  return *str ? (char *)str : NULL;
}
