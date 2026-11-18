/* fx-inst-ikernel: the Win32 calls InstallShield 6's self-extractor and
 * engine make that the H1 adapter (or USER) did not answer, as one
 * authored PE. Test-only (tests/host/win32/installers/test_ikernel.py).
 *
 * 1. CharNextExA/CharPrevExA (USER32, Windows 98 exports; the
 *    PackageForTheWeb launcher imports CharNextExA): a load refusal before.
 * 2. A PAGE_READWRITE file mapping of an existing file, written through a
 *    FILE_MAP_WRITE view: the bytes reach the file at UnmapViewOfFile
 *    (Microsoft CreateFileMapping/MapViewOfFile/UnmapViewOfFile).
 * 3. After the view, the section and the file handle are closed, the file
 *    opens again without sharing (a section only references its file while
 *    it lives).
 * 4. A read-write section larger than its file extends the file.
 * 5. DuplicateHandle of a file handle in the same process reads the file.
 * 6. Byte-range locks (ole32's compound-file storage, StgCreateDocfile,
 *    locks the file it creates, as InstallShield 6's IKernel.exe does to
 *    extract its support files): LockFileEx exclusive on one handle,
 *    a conflicting fail-immediately request of a second handle answers
 *    ERROR_LOCK_VIOLATION, UnlockFileEx of a range not held answers
 *    ERROR_NOT_LOCKED, the range is free after the unlock, a shared lock
 *    coexists with another shared lock, and closing the handle frees its
 *    locks. Windows 98 LockFile is exclusive.
 * 7. The NT TEB fields past the TLS slots (TlsLinks 0xf10, ReservedForNtRpc
 *    0xf1c, ReservedForOle 0xf80) stay free for the reused Wine DLLs
 *    (rpcrt4, combase) while TLS slots 0..7 are allocated and set: the
 *    core's TLS generation words used to live at 0xf10 and rpcrt4 then
 *    found a generation count where its thread-data pointer is kept.
 * 8. IsBadReadPtr/IsBadWritePtr of an automatic object: a stack page is
 *    committed read-write (a Visual C++ 6 runtime validates a C++
 *    exception's records so; the adapter reported stack pages as free).
 * 9. MsgWaitForMultipleObjectsEx without MWMO_INPUTAVAILABLE ends only for
 *    input that arrived since the queue was last read (COM's single-threaded
 *    apartment waits so for an outgoing call): a posted message ends the
 *    wait once; after a PeekMessage left it in the queue the wait times
 *    out; with MWMO_INPUTAVAILABLE it ends at once.
 * Every step prints "IKFIX <step> <value>" with OutputDebugStringA; the
 * process exits 0 only when all passed.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <stdint.h>
typedef uint32_t DWORD, UINT;
typedef int32_t BOOL;
typedef uint16_t WORD;
typedef void *HANDLE;
#define WINAPI __attribute__((stdcall))
#define INVALID ((HANDLE)(intptr_t)-1)
#define GENERIC_READ 0x80000000u
#define GENERIC_WRITE 0x40000000u
#define CREATE_ALWAYS 2u
#define OPEN_EXISTING 3u
#define PAGE_READWRITE 4u
#define FILE_MAP_WRITE 2u
#define DUPLICATE_SAME_ACCESS 2u
#define LOCKFILE_FAIL_IMMEDIATELY 1u
#define LOCKFILE_EXCLUSIVE_LOCK 2u
typedef struct { DWORD Internal, InternalHigh, Offset, OffsetHigh; HANDLE hEvent; } OVERLAPPED;
typedef struct { void *hwnd; UINT message; uintptr_t wParam; intptr_t lParam; DWORD time; int32_t x, y; } MSG;
#define WM_USER 0x400u
#define PM_NOREMOVE 0u
#define QS_ALLPOSTMESSAGE 0x100u
#define MWMO_INPUTAVAILABLE 4u

__declspec(dllimport) char *WINAPI CharNextExA(WORD, const char *, DWORD);
__declspec(dllimport) char *WINAPI CharPrevExA(WORD, const char *, const char *, DWORD);
__declspec(dllimport) HANDLE WINAPI CreateFileA(const char *, DWORD, DWORD, void *, DWORD, DWORD, HANDLE);
__declspec(dllimport) BOOL WINAPI WriteFile(HANDLE, const void *, DWORD, DWORD *, void *);
__declspec(dllimport) BOOL WINAPI ReadFile(HANDLE, void *, DWORD, DWORD *, void *);
__declspec(dllimport) BOOL WINAPI CloseHandle(HANDLE);
__declspec(dllimport) DWORD WINAPI GetFileSize(HANDLE, DWORD *);
__declspec(dllimport) HANDLE WINAPI CreateFileMappingA(HANDLE, void *, DWORD, DWORD, DWORD, const char *);
__declspec(dllimport) void *WINAPI MapViewOfFile(HANDLE, DWORD, DWORD, DWORD, DWORD);
__declspec(dllimport) BOOL WINAPI UnmapViewOfFile(const void *);
__declspec(dllimport) BOOL WINAPI DuplicateHandle(HANDLE, HANDLE, HANDLE, HANDLE *, DWORD, BOOL, DWORD);
__declspec(dllimport) BOOL WINAPI LockFileEx(HANDLE, DWORD, DWORD, DWORD, DWORD, OVERLAPPED *);
__declspec(dllimport) BOOL WINAPI UnlockFileEx(HANDLE, DWORD, DWORD, DWORD, OVERLAPPED *);
__declspec(dllimport) BOOL WINAPI LockFile(HANDLE, DWORD, DWORD, DWORD, DWORD);
__declspec(dllimport) BOOL WINAPI UnlockFile(HANDLE, DWORD, DWORD, DWORD, DWORD);
__declspec(dllimport) DWORD WINAPI GetLastError(void);
__declspec(dllimport) DWORD WINAPI TlsAlloc(void);
__declspec(dllimport) BOOL WINAPI TlsSetValue(DWORD, void *);
__declspec(dllimport) BOOL WINAPI TlsFree(DWORD);
__declspec(dllimport) BOOL WINAPI IsBadReadPtr(const void *, uintptr_t);
__declspec(dllimport) BOOL WINAPI IsBadWritePtr(void *, uintptr_t);
__declspec(dllimport) DWORD WINAPI GetCurrentThreadId(void);
__declspec(dllimport) HANDLE WINAPI CreateEventA(void *, BOOL, BOOL, const char *);
__declspec(dllimport) BOOL WINAPI PostThreadMessageA(DWORD, UINT, uintptr_t, intptr_t);
__declspec(dllimport) BOOL WINAPI PeekMessageA(MSG *, void *, UINT, UINT, UINT);
__declspec(dllimport) DWORD WINAPI MsgWaitForMultipleObjectsEx(DWORD, const HANDLE *, DWORD, DWORD, DWORD);
__declspec(dllimport) HANDLE WINAPI GetCurrentProcess(void);
__declspec(dllimport) void WINAPI OutputDebugStringA(const char *);
__declspec(dllimport) void WINAPI ExitProcess(UINT);

static const char PATH[] = "C:\\WINDOWS\\TEMP\\ikfix.bin";
static unsigned failures;
static void report(const char *step, DWORD value, int ok) {
    char line[80], *p = line;
    for (const char *s = "IKFIX "; *s;) *p++ = *s++;
    for (const char *s = step; *s;) *p++ = *s++;
    *p++ = ' ';
    for (int shift = 28; shift >= 0; shift -= 4) *p++ = "0123456789abcdef"[(value >> shift) & 15];
    for (const char *s = ok ? " ok\n" : " FAIL\n"; *s;) *p++ = *s++;
    *p = 0;
    OutputDebugStringA(line);
    failures += !ok;
}
static uint8_t buffer[8192];

void WINAPI entry(void) {
    /* 1. code-page character steps (1252: one byte; 932: lead 0x82 + trail) */
    static const char text[] = "ab", dbcs[] = "\x82\xa0z";
    report("charnextex", (DWORD)(CharNextExA(1252, text, 0) - text), CharNextExA(1252, text, 0) == text + 1);
    report("charnextex-dbcs", (DWORD)(CharNextExA(932, dbcs, 0) - dbcs), CharNextExA(932, dbcs, 0) == dbcs + 2);
    report("charprevex", (DWORD)(CharPrevExA(932, dbcs, dbcs + 2, 0) - dbcs), CharPrevExA(932, dbcs, dbcs + 2, 0) == dbcs);
    /* 2. a read-write mapping writes back */
    DWORD n = 0;
    for (unsigned i = 0; i < 5000; i++) buffer[i] = (uint8_t)i;
    HANDLE f = CreateFileA(PATH, GENERIC_READ | GENERIC_WRITE, 0, 0, CREATE_ALWAYS, 0x80, 0);
    report("create", 0, f != INVALID && WriteFile(f, buffer, 5000, &n, 0) && n == 5000);
    CloseHandle(f);
    f = CreateFileA(PATH, GENERIC_READ | GENERIC_WRITE, 1 | 2, 0, OPEN_EXISTING, 0x80, 0);
    HANDLE s = f == INVALID ? 0 : CreateFileMappingA(f, 0, PAGE_READWRITE, 0, 0, 0);
    report("section", (DWORD)(uintptr_t)s, s != 0);
    uint8_t *view = s ? MapViewOfFile(s, FILE_MAP_WRITE, 0, 0, 0) : 0;
    report("view", (DWORD)(uintptr_t)view, view != 0);
    if (view) {
        view[0] = 0xa5; view[4096] = 0x5a; view[4999] = 0x77;
        report("unmap", 0, UnmapViewOfFile(view));
    }
    if (s) CloseHandle(s);
    CloseHandle(f);
    /* 3. nothing holds the file now: an exclusive open succeeds */
    f = CreateFileA(PATH, GENERIC_READ | GENERIC_WRITE, 0, 0, OPEN_EXISTING, 0x80, 0);
    report("exclusive", f == INVALID ? 0xffffffffu : 0, f != INVALID);
    n = 0;
    int read = f != INVALID && ReadFile(f, buffer, sizeof(buffer), &n, 0);
    report("written-back", n, read && n == 5000 && buffer[0] == 0xa5 && buffer[4096] == 0x5a && buffer[4999] == 0x77 &&
                                buffer[1] == 1);
    /* 4. a larger read-write section grows the file */
    s = f == INVALID ? 0 : CreateFileMappingA(f, 0, PAGE_READWRITE, 0, 8192, 0);
    report("grow", GetFileSize(f, 0), s != 0 && GetFileSize(f, 0) == 8192);
    if (s) CloseHandle(s);
    /* 5. a duplicate handle of the file */
    HANDLE copy = 0;
    BOOL dup = f != INVALID && DuplicateHandle(GetCurrentProcess(), f, GetCurrentProcess(), &copy, 0, 0, DUPLICATE_SAME_ACCESS);
    report("duplicate", (DWORD)(uintptr_t)copy, dup && copy && GetFileSize(copy, 0) == 8192);
    if (copy) CloseHandle(copy);
    if (f != INVALID) CloseHandle(f);
    /* 6. byte-range locks of two handles of one file */
    HANDLE a = CreateFileA(PATH, GENERIC_READ | GENERIC_WRITE, 1 | 2, 0, OPEN_EXISTING, 0x80, 0);
    HANDLE b = CreateFileA(PATH, GENERIC_READ | GENERIC_WRITE, 1 | 2, 0, OPEN_EXISTING, 0x80, 0);
    OVERLAPPED at = {0, 0, 0x7fffff00u, 0, 0};
    BOOL held = a != INVALID && LockFileEx(a, LOCKFILE_FAIL_IMMEDIATELY | LOCKFILE_EXCLUSIVE_LOCK, 0, 16, 0, &at);
    report("lock", 0, held);
    OVERLAPPED over = {0, 0, 0x7fffff08u, 0, 0};
    BOOL taken = b != INVALID && LockFileEx(b, LOCKFILE_FAIL_IMMEDIATELY, 0, 8, 0, &over);
    DWORD error = GetLastError();
    report("lock-conflict", error, !taken && error == 33);
    BOOL nothing = a != INVALID && UnlockFileEx(a, 0, 8, 0, &over);
    error = GetLastError();
    report("unlock-unheld", error, !nothing && error == 158);
    report("unlock", 0, a != INVALID && UnlockFileEx(a, 0, 16, 0, &at));
    report("lock-after-unlock", 0, b != INVALID && LockFile(b, 0x7fffff00u, 0, 16, 0));
    report("lock-owner-b", 0, a != INVALID && !LockFileEx(a, LOCKFILE_FAIL_IMMEDIATELY, 0, 1, 0, &at));
    report("unlock-b", 0, b != INVALID && UnlockFile(b, 0x7fffff00u, 0, 16, 0));
    OVERLAPPED shared = {0, 0, 0x7fffff20u, 0, 0};
    report("shared-a", 0, a != INVALID && LockFileEx(a, LOCKFILE_FAIL_IMMEDIATELY, 0, 4, 0, &shared));
    report("shared-b", 0, b != INVALID && LockFileEx(b, LOCKFILE_FAIL_IMMEDIATELY, 0, 4, 0, &shared));
    report("unlock-shared", 0, a != INVALID && b != INVALID && UnlockFileEx(a, 0, 4, 0, &shared) &&
                                  UnlockFileEx(b, 0, 4, 0, &shared));
    OVERLAPPED whole = {0, 0, 0x7fffff40u, 0, 0};
    held = a != INVALID && LockFileEx(a, LOCKFILE_FAIL_IMMEDIATELY | LOCKFILE_EXCLUSIVE_LOCK, 0, 4, 0, &whole);
    report("lock-held-by-a", 0, held && b != INVALID && !LockFileEx(b, LOCKFILE_FAIL_IMMEDIATELY, 0, 4, 0, &whole));
    if (a != INVALID) CloseHandle(a);   /* the handle's locks end with it */
    report("lock-freed-by-close", 0, b != INVALID && LockFileEx(b, LOCKFILE_FAIL_IMMEDIATELY | LOCKFILE_EXCLUSIVE_LOCK, 0, 4, 0, &whole));
    if (b != INVALID) CloseHandle(b);
    /* 7. the NT TEB tail is not the core's */
    DWORD slots[8];
    for (unsigned i = 0; i < 8; i++) { slots[i] = TlsAlloc(); TlsSetValue(slots[i], (void *)(uintptr_t)(0x100 + i)); }
    const volatile DWORD *teb;
    __asm__ volatile("movl %%fs:0x18,%0" : "=r"(teb));
    report("teb-nt-tail", teb[0xf1c / 4], teb[0xf10 / 4] == 0 && teb[0xf14 / 4] == 0 && teb[0xf1c / 4] == 0 &&
                                         teb[0xf80 / 4] == 0 && teb[0xf94 / 4] == 0);
    for (unsigned i = 0; i < 8; i++) TlsFree(slots[i]);
    /* 8. an automatic object is committed memory */
    volatile DWORD local[4] = {1, 2, 3, 4};
    report("stack-readable", 0, !IsBadReadPtr((const void *)local, sizeof(local)));
    report("stack-writable", 0, !IsBadWritePtr((void *)local, sizeof(local)));
    /* 9. new input ends a handle wait once */
    HANDLE never = CreateEventA(0, 1, 0, 0);
    MSG message;
    report("wait-empty", 0, MsgWaitForMultipleObjectsEx(1, &never, 30, QS_ALLPOSTMESSAGE, 0) == 258);
    report("post", 0, PostThreadMessageA(GetCurrentThreadId(), WM_USER, 0, 0));
    report("wait-new-input", 0, MsgWaitForMultipleObjectsEx(1, &never, 2000, QS_ALLPOSTMESSAGE, 0) == 1);
    report("peek-keeps", 0, PeekMessageA(&message, 0, 0, 0, PM_NOREMOVE) && message.message == WM_USER);
    report("wait-after-peek", 0, MsgWaitForMultipleObjectsEx(1, &never, 30, QS_ALLPOSTMESSAGE, 0) == 258);
    report("wait-available", 0, MsgWaitForMultipleObjectsEx(1, &never, 2000, QS_ALLPOSTMESSAGE, MWMO_INPUTAVAILABLE) == 1);
    CloseHandle(never);
    report(failures ? "FAIL" : "PASS", failures, !failures);
    ExitProcess(failures ? 1 : 0);
}
