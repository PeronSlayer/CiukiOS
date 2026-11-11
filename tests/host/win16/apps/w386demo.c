/* fx-bc-w16c: a Watcom Win386 (32-bit flat) program, bound to the Open
 * Watcom 1.9 win386.ext supervisor by wbind. It reads its command line,
 * calls a KERNEL API with a 32-bit buffer through the supervisor's glue,
 * writes a file through the supervisor's 32-bit INT 21h path and returns an
 * exit code that depends on the command line.
 * SPDX-License-Identifier: MIT */
#include <windows.h>
#include <stdio.h>
#include <string.h>
int PASCAL WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    char dir[144];
    FILE *f;
    unsigned n = GetWindowsDirectory(dir, sizeof dir);
    f = fopen("C:\\W386.TXT", "w");
    if (!f) return 3;
    fprintf(f, "%s|%u|%s", cmd, n, dir);
    fclose(f);
    return 0x2a + (strcmp(cmd, "/w386") == 0);
}
