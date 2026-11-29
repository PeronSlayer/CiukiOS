/* fx-pointprint c34: a Windows 95-aware Win16 program's MessageBoxIndirect (USER.827) with a MSGBOXCALLBACK.
 * The box's help event (F1 on its default button) reaches the 16-bit callback as Windows 95/98 calls it:
 * void CALLBACK MsgBoxCallback(LPHELPINFO) with the 16-bit HELPINFO (Windows 95 SDK 16-bit WINUSER.H, WINVER 0x0400:
 * DWORD cbSize; int iContextType; int iCtrlId; HANDLE hItemHandle; DWORD dwContextId; POINT MousePos; 18 bytes).
 * The callback checks the item against USER (its control id and the box that owns it) and the pointer position;
 * the results are reported in a final MessageBox. Authored for CiukiOS.
 * SPDX-License-Identifier: MIT */
#include <windows.h>
#include <string.h>

/* The Windows 3.1 headers of Open Watcom 1.9 predate these 4.0 records: the 16-bit SDK layouts, renamed. */
typedef struct {
    DWORD cbSize;
    int iContextType;
    int iCtrlId;
    HANDLE hItemHandle;
    DWORD dwContextId;
    POINT MousePos;
} HELP16;
typedef void (CALLBACK *HELPPROC16)(HELP16 FAR *);
typedef struct {
    DWORD cbSize;
    HWND hwndOwner;
    HINSTANCE hInstance;
    LPCSTR lpszText;
    LPCSTR lpszCaption;
    DWORD dwStyle;
    LPCSTR lpszIcon;
    DWORD dwContextHelpId;
    HELPPROC16 lpfnMsgBoxCallback;
    DWORD dwLanguageId;
} BOXPARAMS16;
typedef int (FAR PASCAL *BOXPROC16)(BOXPARAMS16 FAR *);

static HELP16 got;
static DWORD first_context;
static int calls, item_id, owner_ok, pos_ok;
static char owner_caption[32];

void CALLBACK _export HelpCallback(HELP16 FAR *hi)
{
    POINT pt;
    HWND box;
    _fmemcpy(&got, hi, sizeof got);
    if (!calls) first_context = got.dwContextId;
    calls++;
    item_id = got.hItemHandle ? GetDlgCtrlID((HWND)got.hItemHandle) : -1;
    box = got.hItemHandle ? GetParent((HWND)got.hItemHandle) : 0;
    owner_caption[0] = 0;
    if (box) GetWindowText(box, owner_caption, sizeof owner_caption);
    owner_ok = box && !strcmp(owner_caption, "HelpBox16");
    GetCursorPos(&pt);
    pos_ok = pt.x == got.MousePos.x && pt.y == got.MousePos.y;
}

int PASCAL WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    char line[200];
    BOXPARAMS16 p;
    BOXPROC16 box = (BOXPROC16)GetProcAddress(GetModuleHandle("USER"), MAKEINTRESOURCE(827));
    int first, second;
    (void)prev; (void)cmd; (void)show;
    if (!box) return 1;
    memset(&p, 0, sizeof p);
    p.cbSize = sizeof p;
    p.hInstance = inst;
    p.lpszText = "Printer is offline";
    p.lpszCaption = "HelpBox16";
    p.dwStyle = MB_OKCANCEL | MB_ICONEXCLAMATION;   /* no MB_HELP: F1 is still a help event */
    p.dwContextHelpId = 0x12345678L;
    p.lpfnMsgBoxCallback = (HELPPROC16)MakeProcInstance((FARPROC)HelpCallback, inst);
    first = box(&p);
    p.dwContextHelpId = 0x0badf00dL;                 /* the same callback again: its entry is reused */
    second = box(&p);
    wsprintf(line, "r=%d,%d calls=%d cb=%ld type=%d ctrl=%d item=%d owner=%d pos=%d ctx=%08lx,%08lx",
             first, second, calls, got.cbSize, got.iContextType, got.iCtrlId, item_id, owner_ok, pos_ok,
             first_context, got.dwContextId);
    MessageBox(0, line, "HelpBox16 result", MB_OK);
    return calls == 2 && first == IDOK && second == IDOK ? 0 : 2;
}
