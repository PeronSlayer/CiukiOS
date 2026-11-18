/* fx-inst-msi: the authored custom action DLL of the MSI exercise.
 * CiukiAction (type 1, immediate, from the Binary table) runs in the custom
 * action server (MSIEXEC.EXE -Embedding) and reads and sets properties of the
 * installing package through MSI.DLL's remote handle; CiukiMark (type 17,
 * deferred, the installed copy) writes its CustomActionData marker.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#define W __attribute__((stdcall))
#define IMPORT __declspec(dllimport)
typedef unsigned long DWORD;
typedef unsigned MSIHANDLE;
typedef void *HANDLE;
/* The compiler's block copies and fills (no C runtime is linked). */
void *memcpy(void *to, const void *from, unsigned n)
{ unsigned char *a = to; const unsigned char *b = from; while (n--) *a++ = *b++; return to; }
void *memset(void *to, int value, unsigned n)
{ unsigned char *a = to; while (n--) *a++ = (unsigned char)value; return to; }
IMPORT unsigned W MsiGetPropertyA(MSIHANDLE, const char *, char *, DWORD *);
IMPORT unsigned W MsiSetPropertyA(MSIHANDLE, const char *, const char *);
IMPORT HANDLE W CreateFileA(const char *, DWORD, DWORD, void *, DWORD, DWORD, HANDLE);
IMPORT int W WriteFile(HANDLE, const void *, DWORD, DWORD *, void *);
IMPORT int W CloseHandle(HANDLE);

unsigned W CiukiAction(MSIHANDLE package)
{
    char value[128] = "dll-ran:";
    DWORD n = sizeof(value) - 8;
    unsigned e = MsiGetPropertyA(package, "FIXTURE_VALUE", value + 8, &n);
    if (e) return 1603;
    return MsiSetPropertyA(package, "CIUKI_DLL_CA", value) ? 1603 : 0;
}
unsigned W CiukiMark(MSIHANDLE package)
{
    char path[260]; DWORD n = sizeof(path), written;
    if (MsiGetPropertyA(package, "CustomActionData", path, &n) || !n) return 1603;
    HANDLE h = CreateFileA(path, 0x40000000u, 0, 0, 2, 0, 0);
    if (h == (HANDLE)(long)-1) return 1603;
    int ok = WriteFile(h, "deferred-dll", 12, &written, 0);
    CloseHandle(h);
    return ok ? 0 : 1603;
}
int W DllMain(HANDLE module, DWORD reason, void *reserved) { (void)module; (void)reason; (void)reserved; return 1; }
