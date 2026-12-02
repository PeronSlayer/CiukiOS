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
    if (!line) ExitProcess(87);
    while (line[length]) if (++length >= 32767) ExitProcess(206);
    while (*line == ' ' || *line == '\t') line++;
    if (!*line) ExitProcess(87);
    /* argv[0] has the CRT's special image-token grammar: quoted pieces
     * may contain spaces; backslashes are literal. Keep the entire tail
     * verbatim, so native_arguments performs the one argument decode. */
    int quoted = 0;
    while (*line && (quoted || (*line != ' ' && *line != '\t'))) {
        if (*line == '"') quoted = !quoted;
        line++;
    }
    if (quoted) ExitProcess(87);
    while (*line == ' ' || *line == '\t') line++;
    unsigned at = 0;
    if (!append(&at, "\"" STOCK_PROGRAM "\"")) ExitProcess(206);
#if STOCK_MODE != 4
    if (STOCK_ARGUMENTS[0] && (!append(&at, " ") || !append(&at, STOCK_ARGUMENTS))) ExitProcess(206);
#endif
    unsigned argument_error = stock_arguments(&at, line);
    if (argument_error) ExitProcess(argument_error);
    struct shell_startup startup;
    struct shell_process process;
    /* Avoid a CRT dependency (the launchers link with /nodefaultlib). */
    unsigned char *p = (unsigned char *)&startup;
    for (unsigned i = 0; i < sizeof(startup); i++) p[i] = 0;
    startup.size = sizeof(startup);
    startup.flags = 1; startup.show = 1;
    if (!CreateProcessA(STOCK_PROGRAM, command, 0, 0, 0, 0, 0, 0, &startup, &process)) {
        DWORD error = GetLastError();
        ExitProcess(error ? error : 1);
    }
    CloseHandle(process.thread);
    CloseHandle(process.process);
    ExitProcess(0);
}
