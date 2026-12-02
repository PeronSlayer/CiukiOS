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
static unsigned status, forced, started, closed;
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
int main(int argc, char **argv)
{
    assert(argc == 5);
    input = argv[1]; expected = argv[2]; forced = (unsigned)strtoul(argv[4], 0, 10);
    unsigned want = (unsigned)strtoul(argv[3], 0, 10);
    if (!setjmp(exited)) entry();
    assert(status == want);
    assert(closed == (want ? 0u : 2u));
    assert(started == (want == 87 || want == 206 ? 0u : 1u));
    puts("PASS stock launcher image, raw arguments, handles, inheritance and exit status");
    return 0;
}
