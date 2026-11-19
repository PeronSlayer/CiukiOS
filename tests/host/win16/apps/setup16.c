/* fx-bc-w16c round 4: a Windows 3.x setup bootstrapper in the form of the
 * Microsoft Setup Toolkit SETUP.EXE (MSSETUP.EXE flow): read SETUP.LST
 * from the source directory ([Params] TmpDirName and CmdLine, [Files]
 * "compressed = expanded" pairs), create the temporary directory on the
 * GetTempDrive drive, expand the listed files with LZEXPAND, start the
 * setup engine with WinExec and wait for it (GetModuleUsage polling with
 * Yield), then delete the expanded files and the directory.
 * Written for CiukiOS (freely redistributable); exit 42 when every step
 * passes, else the low six bits of the set of passed steps.
 * SPDX-License-Identifier: MIT */
#include <windows.h>
#include <lzexpand.h>
#include <string.h>
#include <stdio.h>
#include <direct.h>
#include <stdlib.h>
typedef DWORD (FAR PASCAL *TEMPDRIVE)(char);
static char list[2048], tmpdir[80], cmdline[160], names[8][2][16];
static int files;
static char *value(char *line)
{
    char *p = strchr(line, '=');
    char *end;
    if (!p) return 0;
    *p++ = 0;
    while (*p == ' ' || *p == '\t') p++;
    end = p + strlen(p);
    while (end > p && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r')) *--end = 0;
    end = line + strlen(line);
    while (end > line && (end[-1] == ' ' || end[-1] == '\t')) *--end = 0;
    return p;
}
static int parse(void)
{
    char *line = list, *next, *v, *key;
    int section = 0;
    while (line && *line) {
        next = strchr(line, '\n');
        if (next) *next++ = 0;
        key = line;
        while (*key == ' ' || *key == '\t') key++;
        if (!strnicmp(key, "[Params]", 8)) section = 1;
        else if (!strnicmp(key, "[Files]", 7)) section = 2;
        else if ((v = value(key)) != 0) {
            if (section == 1 && !stricmp(key, "TmpDirName")) strcpy(tmpdir + 3, v);
            else if (section == 1 && !stricmp(key, "CmdLine")) strcpy(cmdline, v);
            else if (section == 2 && files < 8 && strlen(key) < 16 && strlen(v) < 16) {
                strcpy(names[files][0], key); strcpy(names[files][1], v); files++;
            }
        }
        line = next;
    }
    return tmpdir[3] && cmdline[0] && files;
}
static void path(char *out, const char *dir, const char *name)
{
    strcpy(out, dir);
    if (out[strlen(out) - 1] != '\\') strcat(out, "\\");
    strcat(out, name);
}
int PASCAL WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    TEMPDRIVE tempdrive = (TEMPDRIVE)GetProcAddress(GetModuleHandle("KERNEL"), MAKEINTRESOURCE(92));
    char source[80], from[96], to[96], run[256];
    OFSTRUCT of, of2;
    HFILE h;
    HINSTANCE engine;
    DWORD drive;
    unsigned passed = 0, polls = 0, i;
    int n;
    (void)prev; (void)cmd; (void)show;
    GetModuleFileName(inst, source, sizeof source);
    *strrchr(source, '\\') = 0;
    path(from, source, "SETUP.LST");
    h = _lopen(from, OF_READ);
    if (h == HFILE_ERROR) return 1;
    n = _lread(h, list, sizeof list - 1);
    _lclose(h);
    if (n <= 0) return 2;
    list[n] = 0;
    if (!parse()) return 3;
    passed |= 1;
    /* Windows 3.1 KERNEL: AL drive letter, AH ':', DX 1 (Wine file.c). */
    drive = tempdrive ? tempdrive(0) : 0;
    if ((BYTE)drive == GetTempDrive(0) && (BYTE)drive >= 'A' && (BYTE)drive <= 'Z' &&
        (BYTE)(drive >> 8) == ':' && HIWORD(drive) == 1) passed |= 2;
    tmpdir[0] = (char)drive; tmpdir[1] = ':'; tmpdir[2] = '\\';
    if (mkdir(tmpdir) == 0) passed |= 4;
    for (i = 0; i < (unsigned)files; i++) {
        HFILE in, out;
        path(from, source, names[i][0]);
        path(to, tmpdir, names[i][1]);
        in = LZOpenFile(from, &of, OF_READ);
        out = LZOpenFile(to, &of2, OF_CREATE);
        if (in < 0 || out < 0 || LZCopy(in, out) <= 0) passed &= ~4u;
        if (in >= 0) LZClose(in);
        if (out >= 0) LZClose(out);
    }
    path(run, tmpdir, cmdline);
    strcat(run, " ");
    strcat(run, source);
    engine = (HINSTANCE)WinExec(run, SW_SHOWNORMAL);
    if ((UINT)engine > 32) passed |= 8;
    /* fx-inst-win16: WinExec yields to the new task (Wine 10.0 ne_module.c NE_CreateThread) and a task that never
     * yields itself may have ended before the parent runs again, so the wait yields once before it tests the
     * module usage (the Windows 3.1 setup idiom: Yield, then GetModuleUsage). */
    while ((UINT)engine > 32 && polls < 1000) { polls++; Yield(); if (!GetModuleUsage(engine)) break; }
    if (polls && polls < 1000 && OpenFile("C:\\CIUKIAPP\\SETUP.LOG", &of, OF_EXIST) != HFILE_ERROR) passed |= 16;
    for (i = 0; i < (unsigned)files; i++) {
        path(to, tmpdir, names[i][1]);
        if (remove(to) != 0) passed &= ~32u;
        else passed |= 32;
    }
    if (rmdir(tmpdir) != 0) passed &= ~32u;
    path(to, tmpdir, names[0][1]);
    if (OpenFile(to, &of, OF_EXIST) != HFILE_ERROR) passed &= ~32u;
    return passed == 63 ? 42 : (int)(passed & 0x3f);
}
