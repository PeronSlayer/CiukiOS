/* Windows stock-program names launch their CiukiOS equivalents.
 * SPDX-License-Identifier: MIT */
#include <w32/shell.h>
extern char *W32API GetCommandLineA(void);
extern void W32API ExitProcess(unsigned int) __attribute__((noreturn));

/* Selected by scripts/win32/stockapps.py, never from user input. */
#ifndef STOCK_PROGRAM
#error STOCK_PROGRAM is required
#endif
#ifndef STOCK_ARGUMENTS
#define STOCK_ARGUMENTS ""
#endif

#if STOCK_MODE == 3
extern DWORD W32API GetLogicalDrives(void);
extern DWORD W32API GetDriveTypeA(const char *);
extern BOOL W32API GetExitCodeProcess(HANDLE, DWORD *);
#endif

/* fx-win16beta round 3: SCANDSKW.EXE (mode 3) answers only with the exit codes of the Windows 98 Resource Kit's
 * Table 10.7 (chapter 10, "ScanDisk command syntax"), as Windows 98 SE's own SCANDSKW.EXE does: FFh for an invalid
 * switch or command line, FAh when the checker cannot be found (Windows 98: DSKMAINT.DLL; here the native ScanDisk,
 * errors 2 and 3), FBh for insufficient memory (8, 14), FFh for any other failure. The others keep Win32 errors. */
static void __attribute__((noreturn)) stock_exit(unsigned code)
{
#if STOCK_MODE == 3
    code = code == 2 || code == 3 ? 0xfa : code == 8 || code == 14 ? 0xfb : 0xff;
#endif
    ExitProcess(code);
}

static char command[32767];
static int append(unsigned *at, const char *text)
{
    while (*text) {
        if (*at + 1 >= sizeof(command)) return 0;
        command[(*at)++] = *text++;
    }
    command[*at] = 0;
    return 1;
}


#include "stock_arguments.h"

void W32API entry(void)
{
    const char *line = GetCommandLineA();
    unsigned length = 0;
    if (!line) stock_exit(87);
    while (line[length]) if (++length >= 32767) stock_exit(206);
    while (*line == ' ' || *line == '\t') line++;
    if (!*line) stock_exit(87);
    /* argv[0] has the CRT's special image-token grammar: quoted pieces
     * may contain spaces; backslashes are literal. Keep the entire tail
     * verbatim, so native_arguments performs the one argument decode. */
    int quoted = 0;
    while (*line && (quoted || (*line != ' ' && *line != '\t'))) {
        if (*line == '"') quoted = !quoted;
        line++;
    }
    if (quoted) stock_exit(87);
    while (*line == ' ' || *line == '\t') line++;
    unsigned at = 0;
    if (!append(&at, "\"" STOCK_PROGRAM "\"")) stock_exit(206);
#if STOCK_MODE != 4
    if (STOCK_ARGUMENTS[0] && (!append(&at, " ") || !append(&at, STOCK_ARGUMENTS))) stock_exit(206);
#endif
    unsigned argument_error = stock_arguments(&at, line);
    if (argument_error) stock_exit(argument_error);
    struct shell_startup startup;
    struct shell_process process;
    /* Avoid a CRT dependency (the launchers link with /nodefaultlib). */
    unsigned char *p = (unsigned char *)&startup;
    for (unsigned i = 0; i < sizeof(startup); i++) p[i] = 0;
    startup.size = sizeof(startup);
    startup.flags = 1; startup.show = 1;
    if (!CreateProcessA(STOCK_PROGRAM, command, 0, 0, 0, 0, 0, 0, &startup, &process)) {
        DWORD error = GetLastError();
        stock_exit(error ? error : 1);
    }
    CloseHandle(process.thread);
#if STOCK_MODE == 3
    /* "start /w scandskw ..." waits for this process to read ScanDisk's result (Resource Kit chapter 10, batch
     * sample): wait for ScanDisk and exit with its code; a code outside Table 10.7 becomes FFh, as SHELL.401 maps it. */
    DWORD code = 0xff;
    if (WaitForSingleObject(process.process, 0xffffffffu) || !GetExitCodeProcess(process.process, &code) ||
        (code > 1 && (code < 0xfa || code > 0xff)))
        code = 0xff;
    CloseHandle(process.process);
    ExitProcess(code);
#else
    CloseHandle(process.process);
    ExitProcess(0);
#endif
}
