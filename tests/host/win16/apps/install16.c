/* f5-19b wave 2 fixture, installer class, after the Windows 3.1 setup
 * pattern: find WINDOWS and SYSTEM, compare versions with VER.DLL
 * (GetFileVersionInfo/VerQueryValue, VerFindFile/VerInstallFile),
 * decompress with LZEXPAND (LZOpenFile/LZCopy, files from COMPRESS.EXE are
 * expanded, plain files copied), copy into the application directory and
 * SYSTEM, write WIN.INI and SYSTEM.INI entries, and create a Program
 * Manager group through DDE (WM_DDE_INITIATE "PROGMAN", WM_DDE_EXECUTE
 * "[CreateGroup(...)][AddItem(...)]"). A status window shows progress.
 * The application directory is created first (the C runtime's mkdir, INT
 * 21h AH=39h, as the Microsoft Setup Toolkit engine fixture setupeng.c
 * does); an existing directory is accepted (fx-betacases: on the canonical
 * image C:\CIUKI does not exist before the install).
 * Authored for CiukiOS; exit code 0 when every step succeeded, otherwise
 * the number of the failed step.
 * SPDX-License-Identifier: MIT */
#include <windows.h>
#include <ver.h>
#include <lzexpand.h>
#include <dde.h>
#include <string.h>
#include <direct.h>

static char windir[144], sysdir[144], source[144], target[144];
static char progress[96] = "Starting";
static HWND status;
static HWND progman;
static BOOL acked;

static void show(const char *text)
{
    lstrcpy(progress, text);
    if (status) { InvalidateRect(status, NULL, TRUE); UpdateWindow(status); }
}
static BOOL version_newer(const char *file, DWORD *ms)
{
    static char block[1024];
    DWORD handle, size = GetFileVersionInfoSize((LPSTR)file, &handle);
    VS_FIXEDFILEINFO FAR *fixed;
    UINT n;
    *ms = 0;
    if (!size || size > sizeof block) return TRUE;                 /* no version: install */
    if (!GetFileVersionInfo((LPSTR)file, handle, size, block)) return TRUE;
    if (!VerQueryValue(block, "\\", (void FAR * FAR *)&fixed, &n) || n < sizeof *fixed) return TRUE;
    *ms = fixed->dwFileVersionMS;
    return fixed->dwFileVersionMS < 0x00010002L;                     /* ours is 1.2 */
}
static int expand(const char *from, const char *to)
{
    OFSTRUCT a, b;
    HFILE src = LZOpenFile((LPSTR)from, &a, OF_READ), dst;
    LONG copied;
    if (src < 0) return 0;
    dst = LZOpenFile((LPSTR)to, &b, OF_CREATE);
    if (dst < 0) { LZClose(src); return 0; }
    copied = LZCopy(src, dst);
    LZClose(src); LZClose(dst);
    return copied >= 0;
}
static int install_system_file(void)
{
    char current[144], dest[144], temp[144];
    UINT cur = sizeof current, dst = sizeof dest, tmp = sizeof temp;
    DWORD ms;
    VerFindFile(VFFF_ISSHAREDFILE, "CIUKIDLL.DLL", windir, windir, current, &cur, dest, &dst);
    lstrcpy(target, dest); lstrcat(target, "\\CIUKIDLL.DLL");
    if (!version_newer(target, &ms)) return 1;                     /* a newer one is installed */
    return (VerInstallFile(0, "CIUKIDLL.DL_", "CIUKIDLL.DLL", source, dest, current, temp, &tmp) &
            (VIF_WRITEPROT | VIF_FILEINUSE | VIF_OUTOFSPACE | VIF_ACCESSVIOLATION | VIF_SHARINGVIOLATION |
             VIF_CANNOTCREATE | VIF_CANNOTDELETE | VIF_CANNOTRENAME | VIF_OUTOFMEMORY | VIF_CANNOTREADSRC |
             VIF_CANNOTREADDST | VIF_BUFFTOOSMALL)) == 0;
}
static int copy_plain(const char *name, const char *dir)
{
    static char buffer[2048];
    char from[160], to[160];
    HFILE in, out;
    UINT n;
    lstrcpy(from, source); lstrcat(from, "\\"); lstrcat(from, name);
    lstrcpy(to, dir); lstrcat(to, "\\"); lstrcat(to, name);
    if ((in = _lopen(from, READ)) == HFILE_ERROR) return 0;
    if ((out = _lcreat(to, 0)) == HFILE_ERROR) { _lclose(in); return 0; }
    while ((n = _lread(in, buffer, sizeof buffer)) != 0 && n != (UINT)HFILE_ERROR)
        if (_lwrite(out, buffer, n) != n) { n = (UINT)HFILE_ERROR; break; }
    _lclose(in); _lclose(out);
    return n != (UINT)HFILE_ERROR;
}
static int dde_progman(HWND owner)
{
    static const char commands[] = "[CreateGroup(CiukiOS Apps)][AddItem(C:\\CIUKI\\NOTEPAD16.EXE,Notepad16)]";
    ATOM app = GlobalAddAtom("PROGMAN"), topic = GlobalAddAtom("PROGMAN");
    HGLOBAL h;
    LPSTR p;
    MSG msg;
    DWORD start;
    progman = 0;
    SendMessage((HWND)-1, WM_DDE_INITIATE, (WPARAM)owner, MAKELPARAM(app, topic));
    GlobalDeleteAtom(app); GlobalDeleteAtom(topic);
    if (!progman) return 0;
    h = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE, sizeof commands);
    if (!h || !(p = GlobalLock(h))) return 0;
    lstrcpy(p, commands);
    GlobalUnlock(h);
    acked = FALSE;
    if (!PostMessage(progman, WM_DDE_EXECUTE, (WPARAM)owner, MAKELPARAM(0, h))) { GlobalFree(h); return 0; }
    start = GetTickCount();
    while (!acked && GetTickCount() - start < 5000 && GetMessage(&msg, NULL, 0, 0)) {
        TranslateMessage(&msg); DispatchMessage(&msg);
    }
    PostMessage(progman, WM_DDE_TERMINATE, (WPARAM)owner, 0);
    return acked;
}

LRESULT CALLBACK _export StatusProc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    PAINTSTRUCT ps;
    switch (m) {
    case WM_PAINT:
        BeginPaint(w, &ps);
        TextOut(ps.hdc, 8, 8, progress, lstrlen(progress));
        EndPaint(w, &ps);
        return 0;
    case WM_DDE_ACK:
        if (!progman) { progman = (HWND)wp; GlobalDeleteAtom(LOWORD(lp)); GlobalDeleteAtom(HIWORD(lp)); }
        else { acked = (LOWORD(lp) & 0x8000) != 0; if (HIWORD(lp)) GlobalFree((HGLOBAL)HIWORD(lp)); }
        return 0;
    }
    return DefWindowProc(w, m, wp, lp);
}

int PASCAL WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show_cmd)
{
    WNDCLASS c;
    char app[144], ini[160];
    (void)prev;
    memset(&c, 0, sizeof c);
    c.lpfnWndProc = StatusProc; c.hInstance = inst; c.lpszClassName = "Install16";
    c.hbrBackground = GetStockObject(WHITE_BRUSH); c.hCursor = LoadCursor(NULL, IDC_WAIT);
    if (!RegisterClass(&c)) return 1;
    status = CreateWindow("Install16", "CiukiOS Setup", WS_OVERLAPPED | WS_CAPTION, 100, 100, 320, 80, NULL, NULL, inst, NULL);
    if (!status) return 2;
    ShowWindow(status, show_cmd);
    lstrcpy(source, cmd && *cmd ? cmd : "A:");
    if (!GetWindowsDirectory(windir, sizeof windir) || !GetSystemDirectory(sysdir, sizeof sysdir)) return 3;
    lstrcpy(app, "C:\\CIUKI");
    show("Copying files");
    mkdir(app);                                                     /* EEXIST: a reinstall */
    {
        char from[160], to[160];
        lstrcpy(from, source); lstrcat(from, "\\NOTEPAD.EX_");
        lstrcpy(to, app); lstrcat(to, "\\NOTEPAD16.EXE");
        if (!expand(from, to)) return 4;
    }
    if (!copy_plain("README.TXT", app)) return 5;
    show("Updating system files");
    if (!install_system_file()) return 6;
    show("Updating WIN.INI and SYSTEM.INI");
    if (!WriteProfileString("CiukiOS", "Installed", "1")) return 7;
    lstrcpy(ini, "SYSTEM.INI");
    if (!WritePrivateProfileString("386Enh", "CiukiDevice", "CIUKI.386", ini)) return 8;
    if (GetProfileInt("CiukiOS", "Installed", 0) != 1) return 9;
    show("Creating the Program Manager group");
    if (!dde_progman(status)) return 10;
    show("Done");
    DestroyWindow(status);
    return 0;
}
