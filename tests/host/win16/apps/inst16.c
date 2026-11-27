/* fx-inst-win16: the Windows 3.1 calls of 16-bit installer engines
 * (InstallShield 3 _INST16, Microsoft Setup Toolkit MS*STF.DLL/_MSTEST,
 * Wise 16-bit, self-extractors) on the production Win16 host, with the
 * results Windows 3.1 and Wine 10.0's 16-bit modules give:
 *   - a local heap that grows with its DS segment past its initial size
 *     (Wine krnl386.exe16/local.c LOCAL_GrowHeap);
 *   - a moveable global handle (the selector minus one) loaded into ES and
 *     passed in DS to INT 21h (Wine global.c: handle = sel - 1);
 *   - WIN87EM _fpMath (win87em.c);
 *   - DDEML client conversation with PROGMAN (ddeml.dll16/ddeml.c):
 *     [CreateGroup] and [AddItem] land in the Start menu;
 *   - USER: SendDlgItemMessage, wvsprintf, PtInRect, AppendMenu,
 *     GetMenuString, SystemParametersInfo(SPI_GETWORKAREA), EnumWindows,
 *     GetWindowTask, GetClassWord, RedrawWindow, DrawFocusRect,
 *     GetLastActivePopup, OpenComm;
 *   - GDI: Set/GetWindowOrg, Set/GetBrushOrg, MoveToEx and
 *     GetCurrentPosition, CreateIC, EnumFontFamilies, UpdateColors;
 *   - KERNEL: GetNumTasks;
 *   - WIN.INI / SYSTEM.INI profile edits and VER.DLL VerInstallFile (compressed source);
 *   - floating point through the emulator forms and WIN87EM;
 *   - SHELL registration database (REG.DAT: file associations);
 *   - Windows hooks (hook.c): WH_CBT HCBT_CREATEWND with the CREATESTRUCT,
 *     WH_GETMESSAGE with a changed MSG, CallNextHookEx, UnhookWindowsHookEx;
 *     WH_CALLWNDPROC with WM_WININICHANGE and its section string (fx-syscolor).
 * Exit code 77 when every check passes, else the number of the first
 * failing check. SPDX-License-Identifier: MIT */
#include <windows.h>
#include <ddeml.h>
#include <shellapi.h>
#include <ver.h>
#include <string.h>
#ifndef SPI_GETWORKAREA
#define SPI_GETWORKAREA 48   /* Windows 95 SDK; installers of 1996 ask it */
#endif

static int step;
static HINSTANCE instance;
#define CHECK(c) do { step++; if (!(c)) return step; } while (0)
static int enumerated, families;
static int cbt_hits, cbt_class, msg_hits, cwp_hits;
static HHOOK cbt_hook, msg_hook, cwp_hook;
typedef struct {LPCREATESTRUCT lpcs; HWND hwndInsertAfter;} CBTCREATE;

LRESULT CALLBACK __export InstProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    return DefWindowProc(hwnd, msg, wp, lp);
}
BOOL CALLBACK __export CountWindows(HWND hwnd, LPARAM lp)
{
    (void)hwnd;
    if (lp == 0x12345678L) enumerated++;
    return TRUE;
}
int CALLBACK __export CountFamilies(const LOGFONT FAR *font, const TEXTMETRIC FAR *metric, int type, LPARAM lp)
{
    (void)metric; (void)type;
    if (lp == 7 && font->lfFaceName[0]) families++;
    return 1;
}
/* WH_CBT: HCBT_CREATEWND with the CREATESTRUCT of the window about to be created. */
LRESULT CALLBACK __export CbtProc(int code, WPARAM wp, LPARAM lp)
{
    if (code == HCBT_CREATEWND) {
        CBTCREATE FAR *cw = (CBTCREATE FAR *)lp;
        cbt_hits++;
        if (wp && cw->lpcs && !lstrcmpi(cw->lpcs->lpszClass, "Inst16Hook") && cw->lpcs->cx == 77 && cw->lpcs->cy == 33)
            cbt_class++;
    }
    return CallNextHookEx(cbt_hook, code, wp, lp);
}
/* WH_GETMESSAGE: sees the MSG16 and a change to it is kept. */
LRESULT CALLBACK __export MsgProc(int code, WPARAM wp, LPARAM lp)
{
    MSG FAR *m = (MSG FAR *)lp;
    if (code == HC_ACTION && m->message == WM_USER + 7 && wp == PM_REMOVE) {
        msg_hits++;
        m->wParam = 99;
    }
    return CallNextHookEx(msg_hook, code, wp, lp);
}
/* WH_CALLWNDPROC (fx-syscolor): a sent WM_WININICHANGE reaches the hook with its section string. */
typedef struct {LPARAM lParam; WPARAM wParam; UINT message; HWND hwnd;} CWP16;   /* Windows 3.1 SDK, WH_CALLWNDPROC */
LRESULT CALLBACK __export CwpProc(int code, WPARAM wp, LPARAM lp)
{
    CWP16 FAR *c = (CWP16 FAR *)lp;
    if (code == HC_ACTION && c->message == WM_WININICHANGE && c->lParam && !lstrcmp((LPCSTR)c->lParam, "intl"))
        cwp_hits++;
    return CallNextHookEx(cwp_hook, code, wp, lp);
}
HDDEDATA CALLBACK __export DdeProc(UINT type, UINT format, HCONV conv, HSZ a, HSZ b, HDDEDATA data, DWORD d1, DWORD d2)
{
    (void)type; (void)format; (void)conv; (void)a; (void)b; (void)data; (void)d1; (void)d2;
    return 0;
}

static int heap_checks(void)
{
    HLOCAL blocks[6];
    int i;
    for (i = 0; i < 6; i++) {
        blocks[i] = LocalAlloc(LMEM_FIXED, 4096);
        CHECK(blocks[i] != 0);
    }
    for (i = 0; i < 6; i++) LocalFree(blocks[i]);
    return 0;
}

static unsigned es_byte(HGLOBAL handle);
#pragma aux es_byte = "push es" "mov es,ax" "mov byte ptr es:[0],'W'" "mov al,es:[1]" "xor ah,ah" "pop es" parm [ax] value [ax];
static unsigned dos_read(HGLOBAL handle, HFILE file, unsigned bytes);
#pragma aux dos_read = "push ds" "mov ds,ax" "xor dx,dx" "mov ah,3fh" "int 21h" "jnc ok" "mov ax,0ffffh" "ok:" "pop ds" \
    parm [ax] [bx] [cx] value [ax] modify [dx];

static int handle_checks(void)
{
    HGLOBAL handle = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, 512);
    LPSTR p;
    HFILE file;
    OFSTRUCT of;
    CHECK(handle != 0 && !((UINT)handle & 1));          /* a moveable handle is the selector minus one */
    p = GlobalLock(handle);
    p[1] = 'X';
    GlobalUnlock(handle);
    CHECK(es_byte(handle) == 'X');
    p = GlobalLock(handle);
    CHECK(p[0] == 'W');
    GlobalUnlock(handle);
    file = OpenFile("C:\\CIUKI.TXT", &of, OF_READ);
    CHECK(file != HFILE_ERROR);
    CHECK(dos_read(handle, file, 4) == 4);
    _lclose(file);
    p = GlobalLock(handle);
    CHECK(p[0] == 'w' && p[3] == 'f');
    GlobalUnlock(handle);
    GlobalFree(handle);
    return 0;
}

typedef unsigned long (FAR *FPMATH)(void);
static FPMATH fp;
static unsigned fp_bx, fp_ax, fp_rax, fp_rdx;
/* WIN87EM.1 is a register entry: BX selects the operation, AX/DX return. */
static unsigned long fp_call(unsigned bx, unsigned ax)
{
    fp_bx = bx; fp_ax = ax;
    _asm {
        mov bx, fp_bx
        mov ax, fp_ax
        xor dx, dx
        call dword ptr fp
        mov fp_rax, ax
        mov fp_rdx, dx
    }
    return ((unsigned long)fp_rdx << 16) | fp_rax;
}

static int fpu_checks(void)
{
    fp = (FPMATH)GetProcAddress(GetModuleHandle("WIN87EM"), MAKEINTRESOURCE(1));
    CHECK(fp != 0);
    CHECK(LOWORD(fp_call(0, 0)) == 0);                /* install: AX 0 */
    CHECK(fp_call(11, 0) == 1);                       /* installed: DX:AX 1 */
    CHECK(LOWORD(fp_call(5, 0)) == 0x1332);           /* control word kept by WIN87_Init */
    CHECK(LOWORD(fp_call(4, 0x137f)) == 0x133c);      /* set: ~(CW_Denormal|CW_Invalid) */
    CHECK(LOWORD(fp_call(5, 0)) == 0x137f);
    CHECK(LOWORD(fp_call(9, 0)) == 0);
    CHECK(LOWORD(fp_call(2, 0)) == 0);                /* deinstall */
    return 0;
}

static int dde_checks(void)
{
    static const char command[] = "[CreateGroup(Ciuki Inst16)][AddItem(C:\\CIUKI\\INST16.EXE,Ciuki Inst16)][ShowGroup(Ciuki Inst16,1)]";
    DWORD id = 0, result = 0;
    HSZ service;
    HCONV conv;
    HDDEDATA done;
    PFNCALLBACK proc;
    proc = (PFNCALLBACK)MakeProcInstance((FARPROC)DdeProc, instance);
    CHECK(DdeInitialize(&id, proc, APPCMD_CLIENTONLY, 0) == DMLERR_NO_ERROR && id);
    service = DdeCreateStringHandle(id, "PROGMAN", CP_WINANSI);
    CHECK(service != 0);
    conv = DdeConnect(id, service, service, NULL);
    CHECK(conv != 0);
    done = DdeClientTransaction((LPBYTE)command, sizeof(command), conv, 0, CF_TEXT, XTYP_EXECUTE, 5000, &result);
    CHECK(done != 0);
    {   /* [DeleteGroup] and [DeleteItem] of a group the same conversation made */
        static const char add[] = "[CreateGroup(Ciuki Inst16 Tmp)][AddItem(C:\\CIUKI\\INST16.EXE,Tmp Item)]";
        static const char del[] = "[DeleteGroup(Ciuki Inst16 Tmp)]";
        CHECK(DdeClientTransaction((LPBYTE)add, sizeof(add), conv, 0, CF_TEXT, XTYP_EXECUTE, 5000, &result) != 0);
        CHECK(DdeClientTransaction((LPBYTE)del, sizeof(del), conv, 0, CF_TEXT, XTYP_EXECUTE, 5000, &result) != 0);
    }
    CHECK(DdeDisconnect(conv));
    CHECK(DdeFreeStringHandle(id, service));
    CHECK(DdeUninitialize(id));
    return 0;
}

static int user_checks(HINSTANCE inst, HWND hwnd)
{
    char text[64];
    RECT r = {0, 0, 10, 10}, area;
    POINT inside = {5, 5}, outside = {10, 5};
    HMENU menu;
    HWND edit = CreateWindow("EDIT", "", WS_CHILD, 0, 0, 80, 20, hwnd, (HMENU)100, inst, 0);
    int args[2];
    FARPROC count;
    CHECK(edit != 0);
    CHECK(SendDlgItemMessage(hwnd, 100, WM_SETTEXT, 0, (LPARAM)(LPSTR)"woof") != 0);
    GetWindowText(edit, text, sizeof text);
    CHECK(!lstrcmp(text, "woof"));
    CHECK(SendDlgItemMessage(hwnd, 999, WM_SETTEXT, 0, (LPARAM)(LPSTR)"x") == 0);
    args[0] = 7; args[1] = -2;
    CHECK(wvsprintf(text, "%d/%d", (LPSTR)args) == 4 && !lstrcmp(text, "7/-2"));
    CHECK(PtInRect(&r, inside) && !PtInRect(&r, outside));
    menu = CreateMenu();
    CHECK(menu && AppendMenu(menu, MF_STRING, 7, "Woof"));
    CHECK(GetMenuString(menu, 7, text, sizeof text, MF_BYCOMMAND) == 4 && !lstrcmp(text, "Woof"));
    DestroyMenu(menu);
    CHECK(SystemParametersInfo(SPI_GETWORKAREA, 0, &area, 0) && area.right > area.left && area.bottom > area.top);
    count = MakeProcInstance((FARPROC)CountWindows, inst);
    CHECK(EnumWindows((WNDENUMPROC)count, 0x12345678L) && enumerated > 0);
    FreeProcInstance(count);
    CHECK(GetWindowTask(hwnd) == GetCurrentTask());
    CHECK(GetClassWord(hwnd, GCW_HBRBACKGROUND) == (WORD)GetStockObject(WHITE_BRUSH));
    CHECK(RedrawWindow(hwnd, &r, 0, RDW_INVALIDATE));
    CHECK(GetLastActivePopup(hwnd) == hwnd);
    CHECK(OpenComm("AUX9", 128, 128) == IE_BADID && OpenComm("CO", 128, 128) == IE_BADID && CloseComm(5) == -1);
    /* InstallShield 3 broadcasts its registered messages to every top-level window. */
    CHECK(RegisterWindowMessage("INST16_BROADCAST") >= 0xc000);
    SendMessage((HWND)0xffff, RegisterWindowMessage("INST16_BROADCAST"), 0, 0L);
    return 0;
}

/* SHELL.DLL registration database (REG.DAT API): file associations of an installer. */
static int reg_checks(void)
{
    HKEY key;
    char text[32];
    LONG size = sizeof text;
    CHECK(RegCreateKey(HKEY_CLASSES_ROOT, ".ci16", &key) == ERROR_SUCCESS);
    CHECK(RegSetValue(key, NULL, REG_SZ, "ci16file", 8) == ERROR_SUCCESS);
    CHECK(RegSetValue(HKEY_CLASSES_ROOT, "ci16file\\shell\\open\\command", REG_SZ, "C:\\CIUKI\\INST16.EXE %1", 24) == ERROR_SUCCESS);
    CHECK(RegQueryValue(HKEY_CLASSES_ROOT, ".ci16", text, &size) == ERROR_SUCCESS && !lstrcmp(text, "ci16file"));
    size = sizeof text;
    CHECK(RegQueryValue(HKEY_CLASSES_ROOT, "ci16file\\shell\\open\\command", text, &size) == ERROR_SUCCESS && text[0] == 'C');
    CHECK(RegEnumKey(HKEY_CLASSES_ROOT, 0, text, sizeof text) == ERROR_SUCCESS && !lstrcmp(text, ".ci16"));
    CHECK(RegCloseKey(key) == ERROR_SUCCESS);
    CHECK(RegDeleteKey(HKEY_CLASSES_ROOT, ".ci16") == ERROR_SUCCESS);
    size = sizeof text;
    CHECK(RegQueryValue(HKEY_CLASSES_ROOT, ".ci16", text, &size) != ERROR_SUCCESS);
    return 0;
}

/* fx-inst-win16 round 3: what the Visual Basic 4.0 runtime, OC25.DLL and the OLE 2 DLLs call (Wine 10.0 krnl386.exe16:
 * IsTask, IsBad*Ptr, LocalInit on a GlobalAlloc block). */
static int kernel_checks(void)
{
    HGLOBAL block = GlobalAlloc(GMEM_MOVEABLE, 4096);
    char FAR *p;
    HTASK task = GetCurrentTask();
    CHECK(block != 0);
    CHECK(IsTask(task) && !IsTask((HTASK)0x7f70));
    p = (char FAR *)GlobalLock(block);
    CHECK(p != 0);
    CHECK(!IsBadReadPtr(p, 4096) && !IsBadWritePtr(p, 4096) && !IsBadReadPtr(p, 0));
    CHECK(IsBadReadPtr(p, 4097) && IsBadWritePtr(p + 4090, 100));          /* beyond the selector limit */
    CHECK(IsBadReadPtr((const void FAR *)MAKELONG(0, 0x7777), 1));         /* no such selector */
    _fmemset(p, 'x', 4096);
    CHECK(!IsBadStringPtr(p, 4096) && IsBadStringPtr(p + 4090, 100));      /* no NUL before the limit */
    p[100] = 0;
    CHECK(!IsBadStringPtr(p, 4096));                                       /* stops at the NUL */
    CHECK(!IsBadCodePtr((FARPROC)InstProc));
    CHECK(!IsBadHugeReadPtr(p, 4096L) && IsBadHugeWritePtr(p, 70000L));
    CHECK(LocalInit(HIWORD((DWORD)p), 0x20, 0xfff) != 0);                  /* a local heap in a global block */
    CHECK(LocalInit(HIWORD((DWORD)p), 0x20, 0xfff) != 0);                  /* and again over the same segment */
    GlobalUnlock(block);
    GlobalFree(block);
    return 0;
}

/* KERNEL.GetVersion on Windows 98: 3.98 and DOS 7.10 (Windows 98 Resource Kit, ch. 25); a module named in WIN.INI
 * [Compatibility] with 0x00200000 sees Windows 3.10, the DOS version kept. The test seeds WIN.INI and passes
 * "compat" in the command tail for the second run. */
static int version_checks(LPCSTR cmd)
{
    DWORD version = GetVersion();
    int compat = cmd && cmd[0] == 'c';
    CHECK(HIBYTE(HIWORD(version)) == 7 && LOBYTE(HIWORD(version)) == 10);
    CHECK(LOBYTE(LOWORD(version)) == 3);
    CHECK(HIBYTE(LOWORD(version)) == (compat ? 10 : 98));
    return 0;
}

/* WIN.INI and SYSTEM.INI edits, and VER.DLL: the file-copy half of every installer. */
static int ini_checks(void)
{
    char text[40];
    OFSTRUCT of;
    char tmp[144];
    UINT tmplen = sizeof tmp;
    CHECK(WriteProfileString("Ciuki16", "Installed", "yes"));
    CHECK(GetProfileString("Ciuki16", "Installed", "no", text, sizeof text) == 3 && !lstrcmp(text, "yes"));
    CHECK(WritePrivateProfileString("boot", "ciuki16", "1", "SYSTEM.INI"));
    CHECK(GetPrivateProfileInt("boot", "ciuki16", 0, "SYSTEM.INI") == 1);
    CHECK(GetPrivateProfileString("Ciuki16", "Missing", "dflt", text, sizeof text, "C:\\CIUKI\\NONE.INI") == 4);
    /* VerInstallFile: A:\CIUKIDLL.DL_ (SZDD) expanded into C:\WINDOWS\SYSTEM\CIUKIDLL.DLL */
    CHECK(VerInstallFile(0, "CIUKIDLL.DL_", "CIUKIDLL.DLL", "A:\\", "C:\\WINDOWS\\SYSTEM", "C:\\WINDOWS\\SYSTEM", tmp, &tmplen) == 0);
    CHECK(OpenFile("C:\\WINDOWS\\SYSTEM\\CIUKIDLL.DLL", &of, OF_EXIST) != HFILE_ERROR);
    return 0;
}

/* Floating point as the Watcom runtime emits it for a Windows 3.x program without a coprocessor
 * assumption: INT 3xh emulator forms with OSFIXUP relocations, patched to x87 on first execution
 * (the host's D-F9 policy), WIN87EM present. The conversions are FILD/FIDIV/FISTP forms. */
static int fp_checks(void)
{
    volatile double a = 22.0, b = 7.0;
    volatile long n = 1234567L;
    double c = a / b, d = (double)n * 2.0, e = c * c;
    CHECK((int)(c * 1000.0) == 3142);
    CHECK((long)d == 2469134L);
    CHECK((int)(e * 100.0) == 987);
    return 0;
}

static int hook_checks(HINSTANCE inst, HWND hwnd)
{
    HOOKPROC proc;
    WNDCLASS wc;
    HWND child;
    MSG m;
    proc = (HOOKPROC)MakeProcInstance((FARPROC)CbtProc, inst);
    cbt_hook = SetWindowsHookEx(WH_CBT, proc, inst, GetCurrentTask());
    CHECK(cbt_hook != 0);
    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = InstProc; wc.hInstance = inst; wc.lpszClassName = "Inst16Hook";
    CHECK(RegisterClass(&wc));
    child = CreateWindow("Inst16Hook", "hooked", WS_OVERLAPPED, 0, 0, 77, 33, 0, 0, inst, 0);
    CHECK(child != 0);
    CHECK(cbt_hits >= 1 && cbt_class == 1);
    DestroyWindow(child);
    CHECK(UnhookWindowsHookEx(cbt_hook));
    cbt_hits = 0;
    child = CreateWindow("Inst16Hook", "unhooked", WS_OVERLAPPED, 0, 0, 77, 33, 0, 0, inst, 0);
    CHECK(child != 0 && cbt_hits == 0);                   /* the unhooked procedure is not called */
    DestroyWindow(child);
    proc = (HOOKPROC)MakeProcInstance((FARPROC)MsgProc, inst);
    msg_hook = SetWindowsHookEx(WH_GETMESSAGE, proc, inst, GetCurrentTask());
    CHECK(msg_hook != 0);
    CHECK(PostMessage(hwnd, WM_USER + 7, 5, 0L));
    CHECK(PeekMessage(&m, hwnd, WM_USER + 7, WM_USER + 7, PM_REMOVE));
    CHECK(msg_hits == 1 && m.wParam == 99);                /* the hook's change is returned to the caller */
    CHECK(UnhookWindowsHookEx(msg_hook));
    CHECK(!UnhookWindowsHookEx(msg_hook));                  /* a second unhook fails */
    proc = (HOOKPROC)MakeProcInstance((FARPROC)CwpProc, inst);
    cwp_hook = SetWindowsHookEx(WH_CALLWNDPROC, proc, inst, GetCurrentTask());
    CHECK(cwp_hook != 0);
    SendMessage(hwnd, WM_WININICHANGE, 0, (LPARAM)(LPCSTR)"intl");
    CHECK(cwp_hits == 1);                                   /* the section string crossed into the 16-bit hook */
    CHECK(UnhookWindowsHookEx(cwp_hook));
    return 0;
}

static int gdi_checks(HWND hwnd)
{
    HDC dc = GetDC(hwnd), ic;
    RECT r = {1, 1, 9, 9};
    POINT old;
    FARPROC count;
    CHECK(dc != 0);
    CHECK(SetWindowOrg(dc, 3, 4) == 0);
    CHECK(GetWindowOrg(dc) == MAKELONG(3, 4));
    CHECK(SetWindowOrg(dc, 0, 0) == MAKELONG(3, 4));
    CHECK(SetBrushOrg(dc, 2, 5) == 0 && GetBrushOrg(dc) == MAKELONG(2, 5));
    CHECK(MoveToEx(dc, 6, 7, &old) && GetCurrentPosition(dc) == MAKELONG(6, 7));
    CHECK(UpdateColors(dc));
    DrawFocusRect(dc, &r);
    count = MakeProcInstance((FARPROC)CountFamilies, instance);
    CHECK(EnumFontFamilies(dc, NULL, (FONTENUMPROC)count, (LPSTR)7L) && families > 0);
    FreeProcInstance(count);
    ReleaseDC(hwnd, dc);
    ic = CreateIC("WINSPOOL", "Fixture printer", NULL, NULL);   /* the fixture disk's printer */
    CHECK(ic != 0);
    DeleteDC(ic);
    return 0;
}

int PASCAL WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    WNDCLASS wc;
    HWND hwnd;
    int failed;
    (void)prev; (void)show;
    instance = inst;
    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = InstProc;
    wc.hInstance = inst;
    wc.hbrBackground = GetStockObject(WHITE_BRUSH);
    wc.lpszClassName = "Inst16Class";
    if (!RegisterClass(&wc)) return 100;
    hwnd = CreateWindow("Inst16Class", "inst16", WS_OVERLAPPEDWINDOW, 0, 0, 240, 120, 0, 0, inst, 0);
    if (!hwnd) return 101;
    if (GetNumTasks() < 1) return 102;
    /* "restart": ExitWindows(EW_REBOOTSYSTEM, 0) of an installer's last step. An accepted request does not return
     * (Windows 3.1 SDK); reaching the next line means the host let the task go on. */
    if (cmd && cmd[0] == 'r') {
        ExitWindows(EW_REBOOTSYSTEM, 0);
        return 120;
    }
    step = 0;  if ((failed = heap_checks()) != 0) return 10 + failed;
    step = 0;  if ((failed = handle_checks()) != 0) return 20 + failed;
    step = 0;  if ((failed = fpu_checks()) != 0) return 30 + failed;
    step = 0;  if ((failed = user_checks(inst, hwnd)) != 0) return 40 + failed;
    step = 0;  if ((failed = gdi_checks(hwnd)) != 0) return 60 + failed;
    step = 0;  if ((failed = fp_checks()) != 0) return 70 + failed;
    step = 0;  if ((failed = version_checks(cmd)) != 0) return 120 + failed;
    step = 0;  if ((failed = kernel_checks()) != 0) return 130 + failed;
    step = 0;  if ((failed = ini_checks()) != 0) return 80 + failed;
    step = 0;  if ((failed = hook_checks(inst, hwnd)) != 0) return 90 + failed;
    step = 0;  if ((failed = reg_checks()) != 0) return 100 + failed;
    step = 0;  if ((failed = dde_checks()) != 0) return 110 + failed;
    DestroyWindow(hwnd);
    return 77;
}
