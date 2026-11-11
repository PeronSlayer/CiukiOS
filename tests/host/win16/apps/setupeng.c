/* fx-bc-w16c round 4: the setup engine the setup16 bootstrapper starts
 * (the Microsoft Setup Toolkit _MSSETUP.EXE role). It installs from the
 * source directory given on its command line the way Windows 3.1 setups
 * do: a temporary file name from KERNEL, VerFindFile and VerInstallFile for
 * every file (LZ-compressed media), a version check of a shared system DLL
 * it would replace, an INI entry and a log file. Written for CiukiOS
 * (freely redistributable); exit 0 when every check passes, else 100 plus
 * the number of the first failed check.
 * SPDX-License-Identifier: MIT */
#include <windows.h>
#include <ver.h>
#include <string.h>
#include <stdio.h>
#include <direct.h>
static char source[96], windir[96], sysdir[96], cur[96], dest[96], tmp[96], name[160];
static BYTE info[256];
int PASCAL WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    UINT cl, dl, tl, len;
    DWORD r, handle;
    OFSTRUCT of;
    VS_FIXEDFILEINFO FAR *fixed;
    HFILE h;
    int n;
    (void)inst; (void)prev; (void)show;
    lstrcpy(source, cmd);
    n = strlen(source);
    while (n && source[n - 1] == ' ') source[--n] = 0;
    if (!n) return 101;
    GetWindowsDirectory(windir, sizeof windir);
    GetSystemDirectory(sysdir, sizeof sysdir);
    /* 2: KERNEL.97 with the temporary path, '~' + prefix, a new file. */
    if (!GetTempFileName(0, "STF", 0, name) || strnicmp(name, "C:\\WINDOWS\\TEMP\\~STF", 20) ||
        stricmp(name + strlen(name) - 4, ".TMP") || strlen(name) != 28 ||
        OpenFile(name, &of, OF_EXIST) == HFILE_ERROR || remove(name)) return 102;
    /* 3: TF_FORCEDRIVE with a given number creates nothing. */
    if (GetTempFileName(TF_FORCEDRIVE | 'C', "x", 0x1234, name) != 0x1234 || stricmp(name, "C:\\~x1234.TMP") ||
        OpenFile(name, &of, OF_EXIST) != HFILE_ERROR) return 103;
    if (mkdir("C:\\CIUKIAPP")) return 104;
    /* 5: a private file into the application directory. */
    cl = sizeof cur; dl = sizeof dest;
    r = VerFindFile(0, "APP.EXE", windir, "C:\\CIUKIAPP", cur, &cl, dest, &dl);
    if (r & VFF_FILEINUSE) return 105;
    tl = sizeof tmp; tmp[0] = 0;
    if (VerInstallFile(0, "APP.EX_", "APP.EXE", source, "C:\\CIUKIAPP", cur, tmp, &tl) != 0) return 106;
    /* 7: COMMDLG.DLL is installed with Windows 98 SE: SYSTEM, 4.10.2222. */
    cl = sizeof cur; dl = sizeof dest;
    r = VerFindFile(VFFF_ISSHAREDFILE, "COMMDLG.DLL", windir, "C:\\CIUKIAPP", cur, &cl, dest, &dl);
    if ((r & VFF_CURNEDEST) || stricmp(cur, sysdir)) return 107;
    tl = sizeof tmp; tmp[0] = 0;
    r = VerInstallFile(0, "COMMDLG.DL_", "COMMDLG.DLL", source, cur, cur, tmp, &tl);
    if (!(r & VIF_SRCOLD) || !(r & VIF_TEMPFILE) || !tmp[0]) return 108;
    lstrcpy(name, sysdir); lstrcat(name, "\\"); lstrcat(name, tmp);
    if (remove(name)) return 109;                                   /* the setup keeps the newer file */
    lstrcpy(name, sysdir); lstrcat(name, "\\COMMDLG.DLL");
    if (OpenFile(name, &of, OF_EXIST) != HFILE_ERROR) return 110;   /* no stub on the disk */
    len = (UINT)GetFileVersionInfoSize(name, &handle);
    if (len < 72 || len > sizeof info || !GetFileVersionInfo(name, handle, len, info)) return 111;
    if (!VerQueryValue(info, "\\", (void FAR * FAR *)&fixed, &len) || len < sizeof *fixed ||
        fixed->dwFileVersionMS != 0x0004000AL || fixed->dwFileVersionLS != 0x000008AEL) return 112;
    /* 13: a shared DLL Windows does not have goes to SYSTEM. */
    tl = sizeof tmp; tmp[0] = 0;
    if (VerInstallFile(0, "CIUKIDLL.DL_", "CIUKIDLL.DLL", source, sysdir, "", tmp, &tl) != 0) return 113;
    if (!WritePrivateProfileString("Setup", "Installed", "1", "C:\\CIUKIAPP\\CIUKIAPP.INI")) return 114;
    h = _lcreat("C:\\CIUKIAPP\\SETUP.LOG", 0);
    if (h == HFILE_ERROR || _lwrite(h, "ok\r\n", 4) != 4) return 115;
    _lclose(h);
    return 0;
}
