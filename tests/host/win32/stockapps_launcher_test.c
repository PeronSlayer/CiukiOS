/* SPDX-License-Identifier: MIT -- the real launcher, Win32 API seams only. */
#include <w32/shell.h>
#include <assert.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
extern void W32API entry(void);
static jmp_buf exited;
static const char *input, *expected;
static unsigned status, forced, started, closed, waited, child, wait_result;
char *W32API GetCommandLineA(void) { return (char *)input; }
DWORD W32API GetLastError(void) { return forced; }
void W32API ExitProcess(unsigned code) { status = code; longjmp(exited, 1); }
BOOL W32API CreateProcessA(const char *image, char *line, SECURITY_ATTRIBUTES *pa,
                         SECURITY_ATTRIBUTES *ta, BOOL inherit, DWORD flags,
                         void *environment, const char *directory,
                         struct shell_startup *startup, struct shell_process *process)
{
    assert(!strcmp(image, STOCK_PROGRAM) && !strcmp(line, expected));
    assert(!pa && !ta && !inherit && !flags && !environment && !directory);
    assert(startup->size == sizeof(*startup) && startup->flags == 1 && startup->show == 1);
    started++;
    if (forced) return 0;
    *process = (struct shell_process){(HANDLE)101, (HANDLE)102, 101, 102};
    return 1;
}
BOOL W32API CloseHandle(HANDLE h)
{
    assert(h == (closed ? (HANDLE)101 : (HANDLE)102)); closed++; return 1;
}
/* fx-win16beta round 3: SCANDSKW /A reads the drive types; A: removable, C: and D: fixed, E: CD-ROM, F: remote. */
DWORD W32API GetLogicalDrives(void) { return 0x3du; }
DWORD W32API GetDriveTypeA(const char *root)
{
    assert(root[1] == ':' && root[2] == '\\' && !root[3]);
    switch (root[0]) {
    case 'A': return 2;
    case 'C': case 'D': return 3;
    case 'E': return 5;
    case 'F': return 4;
    }
    assert(!"drive outside GetLogicalDrives");
    return 1;
}
/* SCANDSKW waits for ScanDisk with its thread handle already closed, then reads the exit code. */
DWORD W32API WaitForSingleObject(HANDLE h, DWORD ms)
{
    assert(h == (HANDLE)101 && ms == 0xffffffffu && closed == 1 && !waited);
    waited++; return wait_result;
}
BOOL W32API GetExitCodeProcess(HANDLE h, DWORD *code)
{
    assert(h == (HANDLE)101 && waited == 1 && closed == 1);
    if (child == 0xdeadu) return 0;
    *code = child; return 1;
}
int main(int argc, char **argv)
{
    /* binary, command line, expected native command ("" = never started), exit status, forced CreateProcess error,
     * then optionally the child's exit code (0xdead: GetExitCodeProcess fails) and the wait result. */
    assert(argc >= 5 && argc <= 7);
    input = argv[1]; expected = argv[2]; forced = (unsigned)strtoul(argv[4], 0, 10);
    child = argc > 5 ? (unsigned)strtoul(argv[5], 0, 0) : 0;
    wait_result = argc > 6 ? (unsigned)strtoul(argv[6], 0, 0) : 0;
    unsigned want = (unsigned)strtoul(argv[3], 0, 10);
    if (!setjmp(exited)) entry();
    assert(status == want);
    assert(started == (expected[0] ? 1u : 0u));
    assert(closed == (started && !forced ? 2u : 0u));
    assert(waited == (STOCK_MODE == 3 && started && !forced ? 1u : 0u));
    puts("PASS stock launcher image, raw arguments, handles, inheritance and exit status");
    return 0;
}
