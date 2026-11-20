/* SPDX-License-Identifier: MIT
 * fx-areafix-life2: the bundled console programs (apps/desktop/shell.c
 * desk_program_console: Start menu programs without a window of their own)
 * and what their console window does when the program ends.
 *
 * Windows 98 runs a Win32 console program in a console window that goes
 * away with the last process attached to it (Microsoft, "Closing a
 * Console"), and an MS-DOS program by its PIF's "Close on exit" (cwe; on by
 * default, Resource Kit ch. 25, wrkc25_3.htm). Apps.inf gives a known
 * program its PIF settings, cwe included, without the user setting them
 * (same chapter, "Running Games"); this table is that per-program default.
 * A shortcut's Properties > Program "Close on exit" (DESK_LINK_CONSOLE_*,
 * shell_link.h) overrides it. Used by the desktop (task_launch) and Files
 * (the shortcut's Program page). */
#ifndef CIUKI_CONSOLE_PROGRAM_H
#define CIUKI_CONSOLE_PROGRAM_H
#include "shell_link.h"
#include <string.h>
struct desk_console_program { const char *name; unsigned keep_open; };
/* keep_open: lua 0 (an interactive interpreter: its window goes when the
 * user leaves it, os.exit() or Ctrl+Z); tcc 1 (without arguments it prints
 * its usage, with arguments the compiler's messages must stay readable);
 * hello 1 (prints a line and ends at once); libc_smoke 1 (prints its report). */
static const struct desk_console_program desk_console_programs[]={
    {"lua",0},{"tcc",1},{"hello",1},{"libc_smoke",1},
};
static inline const struct desk_console_program *desk_console_program_find(const char *name)
{
    for(size_t k=0;name && k<sizeof(desk_console_programs)/sizeof(desk_console_programs[0]);k++)
        if(!strcmp(desk_console_programs[k].name,name))return &desk_console_programs[k];
    return NULL;
}
/* The bundled console program a native target names ("/Programs/<name>"), or NULL. */
static inline const struct desk_console_program *desk_console_program_target(const char *native)
{
    if(!native || strncmp(native,"/Programs/",10) || strchr(native+10,'/'))return NULL;
    return desk_console_program_find(native+10);
}
/* 1 when the window stays open after NAME ends with the shortcut setting
 * CONSOLE (DESK_LINK_CONSOLE_*); a program the table does not know closes,
 * as Windows 98's default. */
static inline int desk_console_keep_open(const char *name,uint32_t console)
{
    if(console==DESK_LINK_CONSOLE_KEEP)return 1;
    if(console==DESK_LINK_CONSOLE_CLOSE)return 0;
    const struct desk_console_program *p=desk_console_program_find(name);
    return p && p->keep_open;
}
#endif
