/* Windows 98 installer/application UI contracts, without external media.
 * Uses the full production COMCTL32/COMDLG32/RICHED20 providers. Not a
 * proprietary installer emulator. Header layouts come from pinned Wine.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#define WIN32_LEAN_AND_MEAN
#define _WIN32_WINNT 0x0400
#define _WIN32_IE 0x0500
#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <richedit.h>
#include <dlgs.h>
#include <stddef.h>
/* Equivalent to the SDK's historical macro, without evaluated null-pointer
 * subtraction. The source remains warning-clean under current clang. */
#undef CCSIZEOF_STRUCT
#define CCSIZEOF_STRUCT(type, member) (offsetof(type, member) + sizeof(((type *)0)->member))
#define ID_WIZNEXT 0x3024

/* No CRT, second allocator, or test-only successful API stubs. */
void * __cdecl memset(void *dst, int c, size_t n) {
    unsigned char *p = dst;
    while (n--) *p++ = (unsigned char)c;
    return dst;
}
void * __cdecl memcpy(void *dst, const void *src, size_t n) {
    unsigned char *p = dst;
    const unsigned char *q = src;
    while (n--) *p++ = *q++;
    return dst;
}
static unsigned length(const char *s) { unsigned n = 0; while (s[n]) n++; return n; }
static int equal(const char *a, const char *b) {
    while (*a && *a == *b) a++, b++;
    return *a == *b;
}
static unsigned errors, checks, notices, findmsg, findflags, hooks;
static HWND owner;
static HICON icon;
static const char *part;
static void emit(const char *s) {
    DWORD done;
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, length(s), &done, NULL);
}
static void number(unsigned n) {
    char b[16]; unsigned at = sizeof(b);
    b[--at] = 0;
    do { b[--at] = (char)('0' + n % 10); n /= 10; } while (n);
    emit(b + at);
}
#define CHECK(x) do { checks++; if (!(x)) { errors++; emit("UIFIX failure part="); \
    emit(part); emit(" line="); number(__LINE__); emit(" error="); \
    number(GetLastError()); emit("\r\n"); } } while (0)
static void result(unsigned before) {
    emit("UIFIX case="); emit(part); emit(errors == before ? " result=PASS\r\n" : " result=FAIL\r\n");
}
static LRESULT CALLBACK parent(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_NOTIFY) {
        NMHDR *notice = (void *)l;
        notices++;
        if (notice->code == LVN_GETDISPINFOA) {
            NMLVDISPINFOA *info = (void *)l;
            if (info->item.mask & LVIF_TEXT)
                info->item.pszText = "On-demand component";
        }
    }
    if (findmsg && m == findmsg) {
        FINDREPLACEA *fr = (void *)l;
        CHECK(fr->hwndOwner == h);
        findflags |= fr->Flags;
        return 0;
    }
    return DefWindowProcA(h, m, w, l);
}
static HWND control(const char *name, DWORD style, unsigned id) {
    HWND h = CreateWindowExA(0, name, "", WS_CHILD | WS_VISIBLE | style,
                             8, 8, 300, 140, owner, (HMENU)(UINT_PTR)id,
                             GetModuleHandleA(NULL), NULL);
    CHECK(h != NULL);
    return h;
}
static void pump(HWND dialog) {
    MSG msg; unsigned guard = 0;
    while (guard++ < 10000 && PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
        if (!dialog || !IsDialogMessageA(dialog, &msg)) {
            TranslateMessage(&msg); DispatchMessageA(&msg);
        }
    }
    CHECK(guard < 10000);
}
static void controls(void) {
    unsigned before = errors;
    part = "common-controls";
    INITCOMMONCONTROLSEX init = {sizeof(init), ICC_WIN95_CLASSES | ICC_DATE_CLASSES |
        ICC_USEREX_CLASSES | ICC_COOL_CLASSES | ICC_INTERNET_CLASSES | ICC_PAGESCROLLER_CLASS};
    CHECK(InitCommonControlsEx(&init));
    HWND h = control("Button", BS_AUTOCHECKBOX, 10);
    SendMessageA(h, BM_CLICK, 0, 0); CHECK(SendMessageA(h, BM_GETCHECK, 0, 0) == BST_CHECKED);
    DestroyWindow(h);
    h = control("Button", BS_AUTORADIOBUTTON | WS_GROUP, 11);
    SendMessageA(h, BM_CLICK, 0, 0); CHECK(SendMessageA(h, BM_GETCHECK, 0, 0) == BST_CHECKED);
    DestroyWindow(h);
    h = control("Edit", ES_AUTOHSCROLL, 12);
    CHECK(SetWindowTextA(h, "C:\\Games\\Fixture"));
    SendMessageA(h, EM_SETSEL, 3, 8);
    SendMessageA(h, EM_REPLACESEL, TRUE, (LPARAM)"Tools");
    char text[256]; GetWindowTextA(h, text, sizeof(text)); CHECK(equal(text, "C:\\Tools\\Fixture"));
    DestroyWindow(h);
    h = control("ListBox", LBS_NOTIFY, 13);
    CHECK(SendMessageA(h, LB_ADDSTRING, 0, (LPARAM)"Typical") == 0);
    CHECK(SendMessageA(h, LB_ADDSTRING, 0, (LPARAM)"Custom") == 1);
    CHECK(SendMessageA(h, LB_SETCURSEL, 1, 0) == 1);
    SendMessageA(h, LB_GETTEXT, 1, (LPARAM)text); CHECK(equal(text, "Custom")); DestroyWindow(h);
    h = control("ComboBox", CBS_DROPDOWNLIST, 14);
    SendMessageA(h, CB_ADDSTRING, 0, (LPARAM)"English");
    SendMessageA(h, CB_ADDSTRING, 0, (LPARAM)"Italian");
    CHECK(SendMessageA(h, CB_SETCURSEL, 1, 0) == 1);
    SendMessageA(h, CB_GETLBTEXT, 1, (LPARAM)text); CHECK(equal(text, "Italian")); DestroyWindow(h);
    h = control("ScrollBar", SBS_HORZ, 15);
    SCROLLINFO si = {sizeof(si), SIF_RANGE | SIF_PAGE | SIF_POS, 0, 100, 10, 25, 0};
    SetScrollInfo(h, SB_CTL, &si, TRUE); si.nPos = 0;
    CHECK(GetScrollInfo(h, SB_CTL, &si) && si.nPos == 25); DestroyWindow(h);
    h = control(WC_TREEVIEWA, TVS_HASBUTTONS | TVS_HASLINES | TVS_CHECKBOXES, 16);
    TVINSERTSTRUCTA tree = {0};
    tree.hParent = TVI_ROOT; tree.hInsertAfter = TVI_LAST;
    tree.item.mask = TVIF_TEXT | TVIF_PARAM; tree.item.pszText = "Components"; tree.item.lParam = 42;
    HTREEITEM root = (HTREEITEM)SendMessageA(h, TVM_INSERTITEMA, 0, (LPARAM)&tree); CHECK(root != NULL);
    tree.hParent = root; tree.item.pszText = "Documentation"; tree.item.lParam = 43;
    HTREEITEM leaf = (HTREEITEM)SendMessageA(h, TVM_INSERTITEMA, 0, (LPARAM)&tree); CHECK(leaf != NULL);
    CHECK(SendMessageA(h, TVM_EXPAND, TVE_EXPAND, (LPARAM)root));
    unsigned notify_before = notices;
    CHECK(SendMessageA(h, TVM_SELECTITEM, TVGN_CARET, (LPARAM)leaf));
    CHECK(notices > notify_before);
    /* Set only the state: TVIF_PARAM here would store this record's zero
     * lParam (TVM_SETITEM applies every masked member). */
    TVITEMA item = {0}; item.mask = TVIF_STATE; item.hItem = leaf;
    item.stateMask = TVIS_STATEIMAGEMASK; item.state = INDEXTOSTATEIMAGEMASK(2);
    CHECK(SendMessageA(h, TVM_SETITEMA, 0, (LPARAM)&item));
    item.mask = TVIF_PARAM | TVIF_STATE; item.lParam = 0;
    CHECK(SendMessageA(h, TVM_GETITEMA, 0, (LPARAM)&item));
    CHECK(item.lParam == 43 && (item.state & TVIS_STATEIMAGEMASK) == INDEXTOSTATEIMAGEMASK(2));
    DestroyWindow(h);
    h = control(WC_LISTVIEWA, LVS_REPORT | LVS_SINGLESEL, 17);
    LVCOLUMNA column = {0}; column.mask = LVCF_TEXT | LVCF_WIDTH; column.cx = 180; column.pszText = "Component";
    CHECK(SendMessageA(h, LVM_INSERTCOLUMNA, 0, (LPARAM)&column) == 0);
    LVITEMA row = {0}; row.mask = LVIF_TEXT | LVIF_PARAM; row.pszText = "Program files"; row.lParam = 73;
    CHECK(SendMessageA(h, LVM_INSERTITEMA, 0, (LPARAM)&row) == 0);
    row.stateMask = LVIS_SELECTED; row.state = LVIS_SELECTED;
    CHECK(SendMessageA(h, LVM_SETITEMSTATE, 0, (LPARAM)&row));
    row.mask = LVIF_TEXT | LVIF_PARAM; row.pszText = text; row.cchTextMax = sizeof(text); row.lParam = 0;
    CHECK(SendMessageA(h, LVM_GETITEMA, 0, (LPARAM)&row) && row.lParam == 73 && equal(text, "Program files"));
    CHECK(SendMessageA(h, LVM_GETSELECTEDCOUNT, 0, 0) == 1);
    row = (LVITEMA){0}; row.mask = LVIF_TEXT; row.iItem = 1; row.pszText = LPSTR_TEXTCALLBACKA;
    CHECK(SendMessageA(h, LVM_INSERTITEMA, 0, (LPARAM)&row) == 1);
    row.pszText = text; row.cchTextMax = sizeof(text);
    SendMessageA(h, LVM_GETITEMTEXTA, 1, (LPARAM)&row); CHECK(equal(text, "On-demand component"));
    DestroyWindow(h);
    h = control(WC_LISTVIEWA, LVS_REPORT | LVS_OWNERDATA, 34);
    CHECK(SendMessageA(h, LVM_SETITEMCOUNT, 3, 0));
    row = (LVITEMA){0}; row.pszText = text; row.cchTextMax = sizeof(text);
    SendMessageA(h, LVM_GETITEMTEXTA, 2, (LPARAM)&row); CHECK(equal(text, "On-demand component"));
    DestroyWindow(h);
    h = control(WC_TABCONTROLA, 0, 18);
    TCITEMA tab = {0}; tab.mask = TCIF_TEXT; tab.pszText = "General";
    CHECK(SendMessageA(h, TCM_INSERTITEMA, 0, (LPARAM)&tab) == 0); tab.pszText = "Advanced";
    CHECK(SendMessageA(h, TCM_INSERTITEMA, 1, (LPARAM)&tab) == 1);
    SendMessageA(h, TCM_SETCURSEL, 1, 0); CHECK(SendMessageA(h, TCM_GETCURSEL, 0, 0) == 1); DestroyWindow(h);
    h = control(PROGRESS_CLASSA, PBS_SMOOTH, 19);
    SendMessageA(h, PBM_SETRANGE32, 0, 1000); SendMessageA(h, PBM_SETPOS, 734, 0);
    CHECK(SendMessageA(h, PBM_GETPOS, 0, 0) == 734); DestroyWindow(h);
    h = control(TRACKBAR_CLASSA, TBS_AUTOTICKS, 20);
    SendMessageA(h, TBM_SETRANGE, TRUE, MAKELPARAM(0, 100)); SendMessageA(h, TBM_SETPOS, TRUE, 37);
    CHECK(SendMessageA(h, TBM_GETPOS, 0, 0) == 37); DestroyWindow(h);
    HWND buddy = control("Edit", ES_NUMBER, 21);
    h = control(UPDOWN_CLASSA, UDS_SETBUDDYINT, 22); SendMessageA(h, UDM_SETBUDDY, (WPARAM)buddy, 0);
    SendMessageA(h, UDM_SETRANGE32, 1, 99); SendMessageA(h, UDM_SETPOS32, 0, 7);
    CHECK(SendMessageA(h, UDM_GETPOS32, 0, 0) == 7); GetWindowTextA(buddy, text, sizeof(text)); CHECK(equal(text, "7"));
    DestroyWindow(h); DestroyWindow(buddy);
    h = CreateWindowExA(WS_EX_TOPMOST, TOOLTIPS_CLASSA, NULL, WS_POPUP | TTS_ALWAYSTIP,
                       0, 0, 0, 0, owner, NULL, GetModuleHandleA(NULL), NULL);
    CHECK(h != NULL);
    TOOLINFOA tool = {0}; tool.cbSize = TTTOOLINFOA_V1_SIZE; tool.hwnd = owner;
    tool.uId = 101; tool.rect = (RECT){0, 0, 100, 100}; tool.lpszText = "Install selected components";
    CHECK(SendMessageA(h, TTM_ADDTOOLA, 0, (LPARAM)&tool));
    CHECK(SendMessageA(h, TTM_GETTOOLCOUNT, 0, 0) == 1); DestroyWindow(h);
    h = control(STATUSCLASSNAMEA, 0, 24);
    int edges[] = {120, -1}; CHECK(SendMessageA(h, SB_SETPARTS, 2, (LPARAM)edges));
    CHECK(SendMessageA(h, SB_SETTEXTA, 1, (LPARAM)"Copying files"));
    SendMessageA(h, SB_GETTEXTA, 1, (LPARAM)text); CHECK(equal(text, "Copying files")); DestroyWindow(h);
    h = control(TOOLBARCLASSNAMEA, 0, 25); SendMessageA(h, TB_BUTTONSTRUCTSIZE, sizeof(TBBUTTON), 0);
    TBBUTTON button = {0}; button.iBitmap = I_IMAGENONE; button.idCommand = 501;
    button.fsState = TBSTATE_ENABLED; button.fsStyle = BTNS_BUTTON; button.iString = (INT_PTR)"Options";
    CHECK(SendMessageA(h, TB_ADDBUTTONSA, 1, (LPARAM)&button));
    CHECK(SendMessageA(h, TB_BUTTONCOUNT, 0, 0) == 1);
    CHECK(SendMessageA(h, TB_ENABLEBUTTON, 501, FALSE)); CHECK(!SendMessageA(h, TB_ISBUTTONENABLED, 501, 0));
    /* fx-bc-w32q: the standard toolbar images are COMCTL32's own 32-bit
     * BITMAPV4HEADER bitfield resources, loaded through USER LoadImage. */
    TBADDBITMAP standard = {HINST_COMMCTRL, IDB_STD_SMALL_COLOR};
    CHECK(SendMessageA(h, TB_ADDBITMAP, 0, (LPARAM)&standard) == 0);
    HIMAGELIST strip = (HIMAGELIST)SendMessageA(h, TB_GETIMAGELIST, 0, 0);
    CHECK(strip != NULL && ImageList_GetImageCount(strip) == 15);
    DestroyWindow(h);
    h = control(WC_HEADERA, HDS_BUTTONS, 26);
    HDITEMA header = {0}; header.mask = HDI_TEXT | HDI_WIDTH; header.pszText = "Size"; header.cxy = 80;
    CHECK(SendMessageA(h, HDM_INSERTITEMA, 0, (LPARAM)&header) == 0);
    CHECK(SendMessageA(h, HDM_GETITEMCOUNT, 0, 0) == 1); DestroyWindow(h);
    h = control(REBARCLASSNAMEA, 0, 27); buddy = control("Static", 0, 28); SetParent(buddy, h);
    REBARBANDINFOA band = {0}; band.cbSize = REBARBANDINFOA_V3_SIZE;
    band.fMask = RBBIM_CHILD | RBBIM_CHILDSIZE | RBBIM_SIZE | RBBIM_ID;
    band.hwndChild = buddy; band.cxMinChild = 80; band.cyMinChild = 22; band.cx = 100; band.wID = 89;
    CHECK(SendMessageA(h, RB_INSERTBANDA, (WPARAM)-1, (LPARAM)&band));
    CHECK(SendMessageA(h, RB_GETBANDCOUNT, 0, 0) == 1); DestroyWindow(h);
    h = control(DATETIMEPICK_CLASSA, DTS_SHORTDATEFORMAT, 29);
    SYSTEMTIME date = {1998, 6, 0, 25, 12, 0, 0, 0}, got = {0};
    CHECK(SendMessageA(h, DTM_SETSYSTEMTIME, GDT_VALID, (LPARAM)&date));
    CHECK(SendMessageA(h, DTM_GETSYSTEMTIME, 0, (LPARAM)&got) == GDT_VALID && got.wYear == 1998 && got.wDay == 25);
    DestroyWindow(h);
    h = control(MONTHCAL_CLASSA, 0, 30); CHECK(SendMessageA(h, MCM_SETCURSEL, 0, (LPARAM)&date));
    CHECK(SendMessageA(h, MCM_GETCURSEL, 0, (LPARAM)&got) && got.wMonth == 6); DestroyWindow(h);
    h = control(WC_IPADDRESSA, 0, 31); SendMessageA(h, IPM_SETADDRESS, 0, MAKEIPADDRESS(192, 168, 1, 2));
    DWORD address = 0; CHECK(SendMessageA(h, IPM_GETADDRESS, 0, (LPARAM)&address) == 4 && address == (DWORD)MAKEIPADDRESS(192, 168, 1, 2));
    DestroyWindow(h);
    h = control(WC_PAGESCROLLERA, 0, 32); SendMessageA(h, PGM_SETBUTTONSIZE, 0, 18);
    CHECK(SendMessageA(h, PGM_GETBUTTONSIZE, 0, 0) == 18); DestroyWindow(h);
    h = control(ANIMATE_CLASSA, ACS_CENTER, 33);
    /* A nonexistent AVI must fail without fabricating playback. */
    CHECK(!SendMessageA(h, ACM_OPENA, 0, (LPARAM)"C:\\TEST\\absent.avi")); DestroyWindow(h);
    h = control(WC_COMBOBOXEXA, CBS_DROPDOWNLIST, 35);
    COMBOBOXEXITEMA combo = {0}; combo.mask = CBEIF_TEXT; combo.pszText = "Local installation";
    CHECK(SendMessageA(h, CBEM_INSERTITEMA, 0, (LPARAM)&combo) == 0);
    combo.pszText = text; combo.cchTextMax = sizeof(text);
    CHECK(SendMessageA(h, CBEM_GETITEMA, 0, (LPARAM)&combo) && equal(text, "Local installation"));
    DestroyWindow(h);
    h = control(HOTKEY_CLASSA, 0, 36);
    SendMessageA(h, HKM_SETHOTKEY, MAKEWORD('K', HOTKEYF_CONTROL | HOTKEYF_ALT), 0);
    CHECK(SendMessageA(h, HKM_GETHOTKEY, 0, 0) == MAKEWORD('K', HOTKEYF_CONTROL | HOTKEYF_ALT));
    DestroyWindow(h);
    HIMAGELIST images = ImageList_Create(16, 16, ILC_COLOR32 | ILC_MASK, 1, 1);
    CHECK(images != NULL && ImageList_SetImageCount(images, 3));
    CHECK(ImageList_GetImageCount(images) == 3 && ImageList_Destroy(images));
    /* fx-bc-w32q: every DIB depth an image list creates (CreateDIBSection
     * with a NULL bits pointer, as Wine COMCTL32 does), filled from an icon. */
    static const UINT depths[] = {ILC_COLOR, ILC_COLOR4, ILC_COLOR8, ILC_COLOR16,
                                  ILC_COLOR24, ILC_COLOR32, ILC_COLORDDB};
    for (unsigned i = 0; i < sizeof(depths) / sizeof(depths[0]); i++) {
        images = ImageList_Create(32, 32, depths[i] | ILC_MASK, 0, 3);
        CHECK(images != NULL);
        if (!images) continue;
        CHECK(ImageList_ReplaceIcon(images, -1, icon) == 0);
        IMAGEINFO info = {0};
        CHECK(ImageList_GetImageInfo(images, 0, &info) && info.hbmImage && info.hbmMask);
        CHECK(ImageList_Destroy(images));
    }
    result(before);
}

static UINT_PTR CALLBACK accept_hook(HWND h, UINT m, WPARAM w, LPARAM l) {
    (void)w; (void)l;
    if (m == WM_INITDIALOG) { hooks++; PostMessageA(h, WM_COMMAND, IDOK, 0); }
    return 0;
}
static UINT_PTR CALLBACK cancel_hook(HWND h, UINT m, WPARAM w, LPARAM l) {
    (void)w; (void)l;
    if (m == WM_INITDIALOG) PostMessageA(h, WM_COMMAND, IDCANCEL, 0);
    return 0;
}
static unsigned renders;
static LRESULT CALLBACK render_owner(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_RENDERFORMAT && w == CF_TEXT) {
        /* The block is larger than the string and its tail is not zero:
         * the text ends at its terminator, as Windows readers take it. */
        HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, 8);
        char *p = g ? GlobalLock(g) : NULL;
        if (p) { memcpy(p, "Later\0xx", 8); GlobalUnlock(g); }
        renders++;
        if (g) SetClipboardData(CF_TEXT, g);
        return 0;
    }
    return DefWindowProcA(h, m, w, l);
}
static void dialogs(void) {
    unsigned before = errors;
    part = "common-dialogs";
    PRINTDLGA print = {0}; print.lStructSize = sizeof(print); print.hwndOwner = owner;
    print.Flags = PD_RETURNDEFAULT | PD_RETURNDC;
    CHECK(PrintDlgA(&print));
    CHECK(print.hDevMode && print.hDevNames && print.hDC);
    if (print.hDevMode) {
        DEVMODEA *mode = GlobalLock(print.hDevMode);
        CHECK(mode && mode->dmSize >= 124 && mode->dmCopies >= 1);
        GlobalUnlock(print.hDevMode);
    }
    if (print.hDevNames) {
        DEVNAMES *names = GlobalLock(print.hDevNames);
        CHECK(names && names->wDeviceOffset < GlobalSize(print.hDevNames));
        if (names) CHECK(equal((char *)names + names->wDeviceOffset, "PostScript"));
        GlobalUnlock(print.hDevNames);
    }
    if (print.hDC) DeleteDC(print.hDC);
    print.hDC = NULL;
    print.Flags = PD_RETURNDC | PD_ENABLEPRINTHOOK | PD_NOPAGENUMS | PD_NOSELECTION;
    print.nMinPage = print.nMaxPage = print.nCopies = 1; print.lpfnPrintHook = cancel_hook;
    CHECK(!PrintDlgA(&print) && CommDlgExtendedError() == 0 && !print.hDC);
    if (print.hDevMode) GlobalFree(print.hDevMode);
    if (print.hDevNames) GlobalFree(print.hDevNames);
    PRINTDLGW wide = {0}; wide.lStructSize = sizeof(wide); wide.hwndOwner = owner;
    wide.Flags = PD_RETURNDEFAULT | PD_RETURNDC;
    CHECK(PrintDlgW(&wide) && wide.hDC && wide.hDevMode && wide.hDevNames);
    if (wide.hDevMode) {
        DEVMODEW *mode = GlobalLock(wide.hDevMode);
        CHECK(mode && mode->dmSize >= 188 && mode->dmDeviceName[0] == 'P');
        GlobalUnlock(wide.hDevMode); GlobalFree(wide.hDevMode);
    }
    if (wide.hDevNames) GlobalFree(wide.hDevNames);
    if (wide.hDC) DeleteDC(wide.hDC);
    print = (PRINTDLGA){0}; print.lStructSize = sizeof(print); print.hwndOwner = owner;
    print.Flags = PD_RETURNDC | PD_ENABLEPRINTHOOK | PD_NOPAGENUMS | PD_NOSELECTION;
    print.nMinPage = print.nMaxPage = print.nCopies = 1; print.lpfnPrintHook = accept_hook;
    CHECK(PrintDlgA(&print) && print.hDC && print.nCopies == 1);
    if (print.hDC) DeleteDC(print.hDC);
    if (print.hDevMode) GlobalFree(print.hDevMode);
    if (print.hDevNames) GlobalFree(print.hDevNames);
    PAGESETUPDLGA page = {0}; page.lStructSize = sizeof(page); page.hwndOwner = owner;
    page.Flags = PSD_MARGINS | PSD_INTHOUSANDTHSOFINCHES | PSD_ENABLEPAGESETUPHOOK;
    page.rtMargin = (RECT){500, 500, 500, 500}; page.lpfnPageSetupHook = accept_hook;
    CHECK(PageSetupDlgA(&page)); CHECK(page.ptPaperSize.x > 0 && page.ptPaperSize.y > 0);
    CHECK(page.rtMargin.left == 500 && page.rtMargin.top == 500);
    if (page.hDevMode) GlobalFree(page.hDevMode);
    if (page.hDevNames) GlobalFree(page.hDevNames);
    LOGFONTA font = {0}; font.lfHeight = -16; memcpy(font.lfFaceName, "Arial", 6);
    CHOOSEFONTA choose = {0}; choose.lStructSize = sizeof(choose); choose.hwndOwner = owner;
    choose.lpLogFont = &font; choose.iPointSize = 120;
    choose.Flags = CF_SCREENFONTS | CF_INITTOLOGFONTSTRUCT | CF_ENABLEHOOK;
    choose.lpfnHook = accept_hook;
    CHECK(ChooseFontA(&choose) && choose.iPointSize > 0 && font.lfFaceName[0]);
    COLORREF custom[16] = {0};
    CHOOSECOLORA color = {0}; color.lStructSize = sizeof(color); color.hwndOwner = owner;
    color.Flags = CC_RGBINIT | CC_ENABLEHOOK; color.rgbResult = RGB(255, 0, 0);
    color.lpCustColors = custom; color.lpfnHook = accept_hook;
    CHECK(ChooseColorA(&color) && color.rgbResult == RGB(255, 0, 0));
    CHECK(hooks == 4 && IsWindowEnabled(owner));
    findmsg = RegisterWindowMessageA(FINDMSGSTRINGA);
    char search[64] = "license", replacement[64] = "agreement";
    FINDREPLACEA find = {0}; find.lStructSize = sizeof(find); find.hwndOwner = owner;
    find.lpstrFindWhat = search; find.wFindWhatLen = sizeof(search);
    find.lpstrReplaceWith = replacement; find.wReplaceWithLen = sizeof(replacement); find.Flags = FR_DOWN;
    HWND box = FindTextA(&find); CHECK(box != NULL);
    if (box) {
        SendMessageA(box, WM_COMMAND, IDOK, 0); pump(box);
        CHECK(findflags & FR_FINDNEXT); SendMessageA(box, WM_COMMAND, IDCANCEL, 0); pump(NULL);
        CHECK(findflags & FR_DIALOGTERM);
    }
    findflags = 0; find.Flags = FR_DOWN;
    box = ReplaceTextA(&find); CHECK(box != NULL);
    if (box) {
        SendMessageA(box, WM_COMMAND, psh1, 0); pump(box); CHECK(findflags & FR_REPLACE);
        SendMessageA(box, WM_COMMAND, IDCANCEL, 0); pump(NULL); CHECK(findflags & FR_DIALOGTERM);
    }
    CHECK(equal(search, "license") && equal(replacement, "agreement"));
    /* fx-bc-w32q round 3: the desktop clipboard (Edit > Copy in a setup page):
     * the owner window's text round-trips through the desktop's store. */
    CHECK(OpenClipboard(owner) && EmptyClipboard());
    HGLOBAL text = GlobalAlloc(GMEM_MOVEABLE, 16);
    char *copy = text ? GlobalLock(text) : NULL;
    if (copy) { memcpy(copy, "C:\\Games", 9); GlobalUnlock(text); }
    CHECK(text && SetClipboardData(CF_TEXT, text) && CloseClipboard());
    CHECK(OpenClipboard(owner));
    HANDLE pasted = GetClipboardData(CF_TEXT);
    const char *got = pasted ? GlobalLock(pasted) : NULL;
    CHECK(got && equal(got, "C:\\Games"));
    if (got) GlobalUnlock(pasted);
    CHECK(CloseClipboard());
    /* Delayed rendering (OLE's clipboard, rich edit Copy): a promised format
     * is rendered by its owner's WM_RENDERFORMAT when it is first read. */
    WNDCLASSA rc = {0};
    rc.lpfnWndProc = render_owner; rc.hInstance = GetModuleHandleA(NULL); rc.lpszClassName = "Ciuki Render Owner";
    HWND render = RegisterClassA(&rc) ? CreateWindowExA(0, rc.lpszClassName, "", WS_POPUP, 0, 0, 10, 10,
                                                        NULL, NULL, rc.hInstance, NULL) : NULL;
    CHECK(render && OpenClipboard(render) && EmptyClipboard());
    SetClipboardData(CF_TEXT, NULL);
    CHECK(CloseClipboard() && OpenClipboard(render));
    pasted = GetClipboardData(CF_TEXT);
    got = pasted ? GlobalLock(pasted) : NULL;
    CHECK(got && equal(got, "Later") && renders == 1);
    if (got) GlobalUnlock(pasted);
    CHECK(CloseClipboard());
    /* fx-bc-w32q round 4: another program pastes a promised format. The
     * desktop sends this owner WM_RENDERFORMAT while the other program's
     * GetClipboardData waits (apps/desktop/clipboard.c clip_tick_locked). */
    CHECK(OpenClipboard(render) && EmptyClipboard());
    SetClipboardData(CF_TEXT, NULL);
    CHECK(CloseClipboard());
    char line[] = "\"C:\\TEST\\ui-contract.exe\" /paste";
    STARTUPINFOA startup = {0}; startup.cb = sizeof(startup);
    PROCESS_INFORMATION child = {0};
    CHECK(CreateProcessA("C:\\TEST\\ui-contract.exe", line, NULL, NULL, FALSE, 0, NULL, NULL, &startup, &child));
    DWORD waited = WAIT_TIMEOUT, code = ~0u;
    for (unsigned spins = 0; child.hProcess && waited == WAIT_TIMEOUT && spins < 3000; spins++) {
        pump(NULL);
        waited = WaitForSingleObject(child.hProcess, 10);
    }
    CHECK(waited == WAIT_OBJECT_0 && GetExitCodeProcess(child.hProcess, &code) && code == 0x5e);
    if (code != 0x5e) { emit("UIFIX paste child waited="); number(waited); emit(" code="); number(code); emit("\r\n"); }
    CHECK(renders == 2);
    if (child.hProcess) CloseHandle(child.hProcess);
    if (child.hThread) CloseHandle(child.hThread);
    DestroyWindow(render);
    result(before);
}

static const char license[] = "{\\rtf1\\ansi\\b License agreement\\b0\\par Please read.}";
static unsigned agreed, finished;
static INT_PTR CALLBACK wizard_page(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_INITDIALOG) {
        PROPSHEETPAGEA *p = (void *)l;
        SetWindowLongA(h, DWLP_USER, (LONG)p->lParam);
        if (!p->lParam) {
            HWND edit = CreateWindowExA(WS_EX_CLIENTEDGE, "RichEdit20A", "", WS_CHILD | WS_VISIBLE |
                ES_MULTILINE | ES_READONLY | WS_VSCROLL, 8, 8, 300, 130, h, (HMENU)701,
                GetModuleHandleA(NULL), NULL);
            CHECK(edit && SetWindowTextA(edit, license));
            char text[128]; GetWindowTextA(edit, text, sizeof(text));
            CHECK(equal(text, "License agreement\r\nPlease read."));
            CreateWindowExA(0, "Button", "I accept", WS_CHILD | WS_VISIBLE | WS_TABSTOP |
                BS_AUTOCHECKBOX, 8, 145, 250, 24, h, (HMENU)702, GetModuleHandleA(NULL), NULL);
        }
        return TRUE;
    }
    if (m == WM_COMMAND && LOWORD(w) == 702) {
        agreed = IsDlgButtonChecked(h, 702) == BST_CHECKED;
        SendMessageA(GetParent(h), PSM_SETWIZBUTTONS, 0, agreed ? PSWIZB_NEXT : 0);
        return TRUE;
    }
    if (m == WM_NOTIFY) {
        NMHDR *notice = (void *)l;
        LONG page = GetWindowLongA(h, DWLP_USER), answer = 0;
        if (notice->code == PSN_SETACTIVE)
            PostMessageA(GetParent(h), PSM_SETWIZBUTTONS, 0,
                         page ? PSWIZB_BACK | PSWIZB_FINISH : agreed ? PSWIZB_NEXT : 0);
        if (notice->code == PSN_WIZNEXT && !agreed) answer = -1;
        if (notice->code == PSN_WIZFINISH) finished++;
        SetWindowLongA(h, DWLP_MSGRESULT, answer);
        return TRUE;
    }
    return FALSE;
}
static void wizard(void) {
    unsigned before = errors; part = "rich-edit-wizard";
    HMODULE rich = LoadLibraryA("riched20.dll"); CHECK(rich != NULL);
    struct template { DLGTEMPLATE dlg; WORD menu, klass, title; } templates[2] = {0};
    HPROPSHEETPAGE pages[2] = {0};
    for (unsigned i = 0; i < 2; i++) {
        templates[i].dlg.style = WS_CHILD | DS_CONTROL;
        templates[i].dlg.cx = 190; templates[i].dlg.cy = 110;
        PROPSHEETPAGEA_V2 page = {0}; page.dwSize = sizeof(page);
        page.dwFlags = PSP_DLGINDIRECT; page.hInstance = GetModuleHandleA(NULL);
        page.pResource = &templates[i].dlg; page.pfnDlgProc = wizard_page; page.lParam = i;
        pages[i] = CreatePropertySheetPageA((PROPSHEETPAGEA *)&page); CHECK(pages[i] != NULL);
    }
    PROPSHEETHEADERA sheet = {0}; sheet.dwSize = PROPSHEETHEADERA_V1_SIZE;
    sheet.dwFlags = PSH_MODELESS | PSH_WIZARD; sheet.hwndParent = owner;
    sheet.hInstance = GetModuleHandleA(NULL); sheet.pszCaption = "Setup fixture";
    sheet.nPages = 2; sheet.phpage = pages;
    HWND h = (HWND)PropertySheetA(&sheet); CHECK(h && h != (HWND)-1);
    if (h && h != (HWND)-1) {
        pump(h);
        HWND first = (HWND)SendMessageA(h, PSM_GETCURRENTPAGEHWND, 0, 0); CHECK(first != NULL);
        CHECK(!IsWindowEnabled(GetDlgItem(h, ID_WIZNEXT)));
        SendDlgItemMessageA(first, 702, BM_CLICK, 0, 0); CHECK(agreed);
        SendMessageA(h, PSM_PRESSBUTTON, PSBTN_NEXT, 0);
        pump(h);
        CHECK((HWND)SendMessageA(h, PSM_GETCURRENTPAGEHWND, 0, 0) != first);
        SendMessageA(h, PSM_PRESSBUTTON, PSBTN_BACK, 0);
        pump(h);
        CHECK((HWND)SendMessageA(h, PSM_GETCURRENTPAGEHWND, 0, 0) == first);
        SendMessageA(h, PSM_PRESSBUTTON, PSBTN_NEXT, 0);
        pump(h);
        SendMessageA(h, PSM_PRESSBUTTON, PSBTN_FINISH, 0);
        CHECK(finished == 1 && !SendMessageA(h, PSM_GETCURRENTPAGEHWND, 0, 0));
        DestroyWindow(h);
    }
    if (rich) FreeLibrary(rich);
    result(before);
}

/* Windows 98 record versions, independent of the Ciuki public headers. */
_Static_assert(sizeof(PRINTDLGA) == 66, "Win98 PRINTDLG");
_Static_assert(sizeof(PAGESETUPDLGA) == 84, "Win98 PAGESETUPDLG");
_Static_assert(sizeof(CHOOSEFONTA) == 60, "Win98 CHOOSEFONT");
_Static_assert(sizeof(CHOOSECOLORA) == 36, "Win98 CHOOSECOLOR");
_Static_assert(sizeof(FINDREPLACEA) == 40, "Win98 FINDREPLACE");
_Static_assert(sizeof(PROPSHEETPAGEA_V2) == 48, "Win98 property-page V2");
_Static_assert(sizeof(EDITSTREAM) == 12, "Win98 EDITSTREAM");

static const BYTE icon_and[32 * 4], icon_xor[32 * 4];
/* fx-bc-w32q round 4: the other program of the cross-process paste: its
 * exit code says what GetClipboardData(CF_TEXT) returned. */
static void paste_child(void) {
    DWORD code = 1;
    if (OpenClipboard(NULL)) {
        HANDLE pasted = GetClipboardData(CF_TEXT);
        const char *got = pasted ? GlobalLock(pasted) : NULL;
        code = got && equal(got, "Later") ? 0x5e : pasted ? 3 : 4;   /* H1 keeps 8 bits of an exit code */
        if (got) GlobalUnlock(pasted);
        CloseClipboard();
    } else code = 5;
    ExitProcess(code);
}
/* fx-dlgdir: a filesystem SHBrowseForFolder picker is a PIDL/tree-view
 * path, independent of DlgDirList. Historical Win32 layout, private to this
 * fixture; no dependency on generated modern shell SDK headers. */
typedef int (CALLBACK *folder_callback)(HWND, UINT, LPARAM, LPARAM);
typedef struct {
    HWND owner;
    const void *root;
    void *display;
    const void *title;
    UINT flags;
    folder_callback callback;
    LPARAM data;
    int image;
} folder_info;
void *WINAPI SHBrowseForFolderA(folder_info *);
void *WINAPI SHBrowseForFolderW(folder_info *);
BOOL WINAPI SHGetPathFromIDListA(const void *, char *);
HRESULT WINAPI CoInitialize(void *);
void WINAPI CoUninitialize(void);
void WINAPI CoTaskMemFree(void *);
_Static_assert(sizeof(folder_info) == 32, "Win98 BROWSEINFO");
static unsigned folder_events;
static int CALLBACK choose_folder(HWND h, UINT message, LPARAM param, LPARAM data) {
    (void)param;
    if (message == 1 /* BFFM_INITIALIZED */) {
        folder_events++;
        if (data != 2) {
            if (data) SendMessageW(h, WM_USER + 103 /* SETSELECTIONW */, 1, (LPARAM)L"C:\\TEST\\DOCS");
            else SendMessageA(h, WM_USER + 102 /* SETSELECTIONA */, 1, (LPARAM)"C:\\TEST\\DOCS");
        }
        PostMessageW(h, WM_COMMAND, data == 2 ? IDCANCEL : IDOK, 0);
    }
    return 0;
}
static void folders(void) {
    unsigned before = errors;
    part = "folder-browse";
    HRESULT hr = CoInitialize(NULL);
    CHECK(SUCCEEDED(hr));
    for (unsigned i = 0; i < 3; i++) {
        WCHAR display[MAX_PATH];
        folder_info info = {owner, NULL, display, i == 1 ? (const void *)L"Choose Folder" :
            (const void *)"Scelta cartella", 1 /* RETURNONLYFSDIRS */, choose_folder, i, 0};
        unsigned events = folder_events;
        void *pidl = i == 1 ? SHBrowseForFolderW(&info) : SHBrowseForFolderA(&info);
        CHECK(folder_events == events + 1);
        if (i == 2) CHECK(!pidl);
        else {
            char path[MAX_PATH];
            CHECK(pidl != NULL);
            if (pidl) {
                CHECK(SHGetPathFromIDListA(pidl, path));
                CHECK(equal(path, "C:\\TEST\\DOCS"));
                CoTaskMemFree(pidl);
            }
        }
    }
    if (SUCCEEDED(hr)) CoUninitialize();
    result(before);
}
void WINAPI entry(void) {
    const char *command = GetCommandLineA();
    for (const char *c = command; c && *c; c++)
        if (c[0] == '/' && c[1] == 'p' && c[2] == 'a' && c[3] == 's' && c[4] == 't' && c[5] == 'e' && !c[6])
            paste_child();
    part = "startup";
    /* fx-bc-w32q: USER icons before any window or DC (USER's GDI bridge was
     * resolved only by DC calls, so CreateIcon failed with error 120). */
    icon = CreateIcon(GetModuleHandleA(NULL), 32, 32, 1, 1, icon_and, icon_xor);
    CHECK(icon != NULL);
    WNDCLASSA klass = {0}; klass.lpfnWndProc = parent; klass.lpszClassName = "CiukiUIContract";
    klass.hInstance = GetModuleHandleA(NULL);
    CHECK(RegisterClassA(&klass));
    owner = CreateWindowExA(0, klass.lpszClassName, "Ciuki installer contract",
        WS_OVERLAPPEDWINDOW | WS_VISIBLE, 10, 10, 640, 480, NULL, NULL, klass.hInstance, NULL);
    CHECK(owner != NULL);
    if (owner) { controls(); dialogs(); wizard(); folders(); DestroyWindow(owner); pump(NULL); }
    CHECK(!icon || DestroyIcon(icon));
    emit("UIFIX done checks="); number(checks); emit(" errors="); number(errors); emit("\r\n");
    ExitProcess(errors ? 1 : 0);
}
