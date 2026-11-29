/* fx-pointprint c34: a Windows 95-aware Win16 program's MessageBoxIndirect (USER.827) with a MSGBOXCALLBACK.
 * The box's help event (F1 on its default button) reaches the 16-bit callback as Windows 95/98 calls it:
 * void CALLBACK MsgBoxCallback(LPHELPINFO) with the 16-bit HELPINFO (Windows 95 SDK 16-bit WINUSER.H, WINVER 0x0400:
 * DWORD cbSize; int iContextType; int iCtrlId; HANDLE hItemHandle; DWORD dwContextId; POINT MousePos; 18 bytes).
 * The callback checks the item against USER (its control id and the box that owns it) and the pointer position;
 * the results are reported in a final MessageBox. fx-pointprint c35: then a box without a callback, owned by a Win16
 * window, whose F1 reaches the owner's window procedure as WM_HELP with the same 16-bit HELPINFO, and a Win16
 * SendMessage of WM_HELP to a child window that DefWindowProc passes to the parent. Authored for CiukiOS.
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

#define WM_HELP16 0x0053
#define HELPINFO_WINDOW16 1

static HELP16 got;
/* fx-pointprint c35: WM_HELP to a Win16 window, with the same 18-byte HELPINFO in lParam (Windows 95/98). */
static HELP16 owner_got[4];
static int owner_calls, owner_item_id[4], owner_box_ok[4];
static HWND owner_window, child_window;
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

LONG FAR PASCAL _export OwnerProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_HELP16 && lp) {
        HELP16 FAR *hi = (HELP16 FAR *)lp;
        char caption[32];
        HWND parent;
        if (owner_calls < 4) {
            _fmemcpy(&owner_got[owner_calls], hi, sizeof *hi);
            owner_item_id[owner_calls] = hi->hItemHandle ? GetDlgCtrlID((HWND)hi->hItemHandle) : -1;
            parent = hi->hItemHandle ? GetParent((HWND)hi->hItemHandle) : 0;
            caption[0] = 0;
            if (parent) GetWindowText(parent, caption, sizeof caption);
            owner_box_ok[owner_calls] = parent == hwnd || (parent && !strcmp(caption, "HelpBox16"));
        }
        owner_calls++;
        return 1;
    }
    return DefWindowProc(hwnd, msg, wp, lp);
}
/* The child passes WM_HELP to DefWindowProc, which gives it to the parent (Windows: DefWindowProc of WM_HELP). */
LONG FAR PASCAL _export ChildProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    return DefWindowProc(hwnd, msg, wp, lp);
}

static int make_windows(HINSTANCE inst)
{
    WNDCLASS wc;
    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = OwnerProc;
    wc.hInstance = inst;
    wc.lpszClassName = "HelpOwner16";
    if (!RegisterClass(&wc)) return 0;
    wc.lpfnWndProc = ChildProc;
    wc.lpszClassName = "HelpChild16";
    if (!RegisterClass(&wc)) return 0;
    owner_window = CreateWindow("HelpOwner16", "HelpOwner16", WS_OVERLAPPEDWINDOW, 0, 0, 200, 100, 0, 0, inst, 0);
    if (!owner_window) return 0;
    child_window = CreateWindow("HelpChild16", "", WS_CHILD, 0, 0, 10, 10, owner_window, (HMENU)77, inst, 0);
    return child_window != 0;
}

int PASCAL WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    char line[200];
    BOXPARAMS16 p;
    BOXPROC16 box = (BOXPROC16)GetProcAddress(GetModuleHandle("USER"), MAKEINTRESOURCE(827));
    int first, second, third;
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
    if (calls != 2 || first != IDOK || second != IDOK) return 2;

    /* c35: no callback, a Win16 owner: F1 sends WM_HELP to the owner window with the box's context id. */
    if (!make_windows(inst)) return 3;
    p.hwndOwner = owner_window;
    p.lpfnMsgBoxCallback = 0;
    p.dwContextHelpId = 0x0c0ffee5L;
    third = box(&p);
    /* A Win16 SendMessage of WM_HELP to the child: its DefWindowProc gives it to the parent, the same record. */
    {
        HELP16 mine;
        mine.cbSize = sizeof mine;
        mine.iContextType = HELPINFO_WINDOW16;
        mine.iCtrlId = 77;
        mine.hItemHandle = (HANDLE)child_window;
        mine.dwContextId = 0x00abcdefL;
        mine.MousePos.x = -3;
        mine.MousePos.y = 1000;
        SendMessage(child_window, WM_HELP16, 0, (LPARAM)(HELP16 FAR *)&mine);
    }
    wsprintf(line, "r=%d calls=%d box: cb=%ld type=%d ctrl=%d item=%d ok=%d ctx=%08lx "
             "child: cb=%ld ctrl=%d item=%d ok=%d ctx=%08lx pos=%d,%d",
             third, owner_calls, owner_got[0].cbSize, owner_got[0].iContextType, owner_got[0].iCtrlId,
             owner_item_id[0], owner_box_ok[0], owner_got[0].dwContextId, owner_got[1].cbSize, owner_got[1].iCtrlId,
             owner_item_id[1], owner_box_ok[1], owner_got[1].dwContextId, owner_got[1].MousePos.x, owner_got[1].MousePos.y);
    MessageBox(0, line, "HelpOwner16 result", MB_OK);
    DestroyWindow(owner_window);
    return owner_calls == 2 && third == IDOK ? 0 : 4;
}
