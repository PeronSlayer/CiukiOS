/* fx-inst-win16 (instwin16b): a stand-in for the SETUP1.EXE of a Visual Basic 3.0/4.0 (16-bit) Setup Toolkit
 * installation, the second stage the toolkit's own SETUP.EXE bootstrap starts after it has copied VER.DLL. The real
 * SETUP1.EXE is a Visual Basic program that needs VBRUN300.DLL; this authored program does the calls such a setup
 * makes (documented in the toolkit's SETUP1.BAS, Microsoft Knowledge Base Q89572): the command line carrying the
 * source directory, GetWindowsDirectory/GetSystemDirectory, GetDriveType, VerInstallFile of an LZ-compressed file
 * (VER.DLL as the Setup Toolkit does), a Program Manager group by DDE (CreateGroup, AddItem, ShowGroup) and an INI entry.
 * Exit 55 when every step passes, else 100 plus the number of the first step that failed.
 * Written for CiukiOS (freely redistributable). SPDX-License-Identifier: MIT */
#include <windows.h>
#include <ddeml.h>
#include <ver.h>
#include <string.h>
#include <stdio.h>
#include <direct.h>
static char source[96], windir[96], sysdir[96], cur[96], tmp[96], dest[96], name[160], command[96];
static DWORD instance;
HDDEDATA CALLBACK __export callback(UINT type, UINT fmt, HCONV conv, HSZ a, HSZ b, HDDEDATA data, DWORD c, DWORD d)
{
    (void)type; (void)fmt; (void)conv; (void)a; (void)b; (void)data; (void)c; (void)d;
    return 0;
}
static int dde(HCONV conv, const char *text)
{
    DWORD result = 0;
    return DdeClientTransaction((LPBYTE)text, (DWORD)strlen(text) + 1, conv, 0, CF_TEXT, XTYP_EXECUTE, 5000, &result) != 0;
}
int PASCAL WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    UINT cl = sizeof cur, dl = sizeof dest, tl = sizeof tmp;
    OFSTRUCT of;
    HFILE h;
    HSZ service, topic;
    HCONV conv;
    FARPROC thunk;
    int n;
    (void)inst; (void)prev; (void)show;
    lstrcpy(source, cmd);
    n = (int)strlen(source);
    while (n && source[n - 1] == ' ') source[--n] = 0;
    if (!n) return 101;
    GetWindowsDirectory(windir, sizeof windir);
    GetSystemDirectory(sysdir, sizeof sysdir);
    if (mkdir("C:\\VBAPP")) return 102;
    /* the SETUP.LST of the bootstrap named VER.DL_: the setup installs it into the system directory with version checks */
    if (VerFindFile(VFFF_ISSHAREDFILE, "VER.DLL", windir, "C:\\VBAPP", cur, &cl, dest, &dl) & VFF_BUFFTOOSMALL) return 103;
    if (VerInstallFile(0, "VER.DL_", "VER.DLL", source, "C:\\VBAPP", cur, tmp, &tl) & (VIF_CANNOTREADSRC | VIF_OUTOFMEMORY)) return 104;
    h = _lcreat("C:\\VBAPP\\VBAPP.EXE", 0);       /* the application AddItem resolves, as on Windows */
    if (h == HFILE_ERROR) return 112;
    _lwrite(h, "MZ", 2);
    _lclose(h);
    lstrcpy(name, "C:\\VBAPP\\SETUP1.LOG");
    h = _lcreat(name, 0);
    if (h == HFILE_ERROR) return 105;
    lstrcpy(command, "source=");
    lstrcat(command, source);
    _lwrite(h, command, (UINT)strlen(command));
    _lclose(h);
    if (!WriteProfileString("VBApp", "InstallDir", "C:\\VBAPP")) return 106;
    thunk = MakeProcInstance((FARPROC)callback, inst);
    if (DdeInitialize(&instance, (PFNCALLBACK)thunk, APPCLASS_STANDARD | APPCMD_CLIENTONLY, 0)) return 107;
    service = DdeCreateStringHandle(instance, "PROGMAN", CP_WINANSI);
    topic = DdeCreateStringHandle(instance, "PROGMAN", CP_WINANSI);
    conv = DdeConnect(instance, service, topic, 0);
    if (!conv) return 108;
    if (!dde(conv, "[CreateGroup(VB Sample,)]")) return 109;
    if (!dde(conv, "[AddItem(C:\\VBAPP\\VBAPP.EXE,VB Sample,,)]")) return 110;
    if (!dde(conv, "[ShowGroup(VB Sample,1)]")) return 111;
    DdeDisconnect(conv);
    DdeFreeStringHandle(instance, service);
    DdeFreeStringHandle(instance, topic);
    DdeUninitialize(instance);
    return 55;
}
