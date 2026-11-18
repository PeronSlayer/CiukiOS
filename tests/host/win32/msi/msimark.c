/* fx-inst-msi: the authored custom action EXE of the MSI exercise:
 * "msimark.exe PATH TEXT" writes TEXT to PATH (types 2, 18, 34, 50).
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#define W __attribute__((stdcall))
#define IMPORT __declspec(dllimport)
typedef unsigned long DWORD;
typedef void *HANDLE;
/* The compiler's block copies and fills (no C runtime is linked). */
void *memcpy(void *to, const void *from, unsigned n)
{ unsigned char *a = to; const unsigned char *b = from; while (n--) *a++ = *b++; return to; }
void *memset(void *to, int value, unsigned n)
{ unsigned char *a = to; while (n--) *a++ = (unsigned char)value; return to; }
IMPORT HANDLE W CreateFileA(const char *, DWORD, DWORD, void *, DWORD, DWORD, HANDLE);
IMPORT int W WriteFile(HANDLE, const void *, DWORD, DWORD *, void *);
IMPORT int W CloseHandle(HANDLE);
IMPORT char *W GetCommandLineA(void);
IMPORT void W ExitProcess(unsigned);

void W entry(void)
{
    char *p = GetCommandLineA(), path[260];
    /* argv[0], quoted or not */
    if (*p == '"') { p++; while (*p && *p != '"') p++; if (*p) p++; }
    else while (*p && *p != ' ') p++;
    while (*p == ' ') p++;
    unsigned n = 0;
    while (*p && *p != ' ' && n + 1 < sizeof(path)) path[n++] = *p++;
    path[n] = 0;
    while (*p == ' ') p++;
    DWORD length = 0, written;
    while (p[length]) length++;
    HANDLE h = n ? CreateFileA(path, 0x40000000u, 0, 0, 2, 0, 0) : (HANDLE)(long)-1;
    if (h == (HANDLE)(long)-1) ExitProcess(2);
    int ok = WriteFile(h, p, length, &written, 0);
    CloseHandle(h);
    ExitProcess(ok ? 0 : 3);
}
