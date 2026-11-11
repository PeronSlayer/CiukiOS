/* fx-bc-w16c round 4: the data-bearing DDE protocol, the clipboard, GDI
 * metafiles and drag-drop of a Windows 3.1 program on the production host
 * and USER/GDI. A client and a server window of one task hold a DDE
 * conversation (INITIATE, REQUEST -> DATA, POKE, ADVISE -> DATA hot link,
 * UNADVISE, TERMINATE) with the ownership rules of the Windows 3.1 SDK
 * (the receiver frees hData when fRelease is set and it acknowledges
 * positively; the server frees hOptions of an accepted ADVISE). Then the
 * clipboard carries CF_TEXT, a registered format, CF_METAFILEPICT and
 * CF_BITMAP; a metafile is recorded, traded for its bits and played; a
 * WM_DROPFILES block is read with DragQueryFile/DragQueryPoint.
 * Exit 55 when every check passes, else the low six bits of the passed set.
 * SPDX-License-Identifier: MIT */
#include <windows.h>
#include <dde.h>
#include <shellapi.h>
#include <string.h>
static HWND server, client, partner;
static ATOM item;
static unsigned passed, acks, data_in, advised, terminated, dropped;
static void post_data(HWND to, HWND from, const char *text, BOOL response, BOOL ackreq)
{
    HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE, sizeof(DDEDATA) + 8);
    DDEDATA FAR *d = (DDEDATA FAR *)GlobalLock(h);
    d->fResponse = response; d->fRelease = 1; d->fAckReq = ackreq; d->cfFormat = CF_TEXT;
    lstrcpy((LPSTR)d->Value, text);
    GlobalUnlock(h);
    if (!PostMessage(to, WM_DDE_DATA, (WPARAM)from, MAKELPARAM(h, GlobalAddAtom("Bone")))) GlobalFree(h);
}
LRESULT CALLBACK ServerProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
    case WM_DDE_INITIATE:
        SendMessage((HWND)w, WM_DDE_ACK, (WPARAM)h, MAKELPARAM(GlobalAddAtom("Ciuki"), GlobalAddAtom("Kennel")));
        return 0;
    case WM_DDE_REQUEST:
        if (LOWORD(l) == CF_TEXT && HIWORD(l) == item) post_data((HWND)w, h, "woof", TRUE, TRUE);
        return 0;
    case WM_DDE_POKE: {
        HGLOBAL hp = (HGLOBAL)LOWORD(l);
        DDEPOKE FAR *p = (DDEPOKE FAR *)GlobalLock(hp);
        BOOL ok = p && p->cfFormat == CF_TEXT && !lstrcmp((LPSTR)p->Value, "bark") && HIWORD(l) == item;
        BOOL release = p && p->fRelease;
        GlobalUnlock(hp);
        PostMessage((HWND)w, WM_DDE_ACK, (WPARAM)h, MAKELPARAM(ok ? 0x8000 : 0, HIWORD(l)));
        if (ok && release) GlobalFree(hp);
        if (ok) passed |= 2;
        return 0;
    }
    case WM_DDE_ADVISE: {
        HGLOBAL ho = (HGLOBAL)LOWORD(l);
        DDEADVISE FAR *a = (DDEADVISE FAR *)GlobalLock(ho);
        BOOL ok = a && a->cfFormat == CF_TEXT && a->fAckReq;
        GlobalUnlock(ho);
        PostMessage((HWND)w, WM_DDE_ACK, (WPARAM)h, MAKELPARAM(ok ? 0x8000 : 0, HIWORD(l)));
        if (ok) { GlobalFree(ho); advised = 1; post_data((HWND)w, h, "hot", FALSE, TRUE); }
        return 0;
    }
    case WM_DDE_UNADVISE:
        if (advised) advised = 2;
        PostMessage((HWND)w, WM_DDE_ACK, (WPARAM)h, MAKELPARAM(0x8000, HIWORD(l)));
        return 0;
    case WM_DDE_TERMINATE:
        PostMessage((HWND)w, WM_DDE_TERMINATE, (WPARAM)h, 0);
        return 0;
    }
    return DefWindowProc(h, m, w, l);
}
LRESULT CALLBACK ClientProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    char name[32];
    POINT pt;
    switch (m) {
    case WM_DDE_ACK:
        if (!partner) {
            if (GlobalGetAtomName(LOWORD(l), name, sizeof name) && !lstrcmp(name, "Ciuki")) partner = (HWND)w;
            GlobalDeleteAtom(LOWORD(l)); GlobalDeleteAtom(HIWORD(l));
        } else if ((LOWORD(l) & 0x8000) && HIWORD(l) == item) acks++;
        return 0;
    case WM_DDE_DATA: {
        HGLOBAL hd = (HGLOBAL)LOWORD(l);
        DDEDATA FAR *d = (DDEDATA FAR *)GlobalLock(hd);
        BOOL release = d && d->fRelease, ackreq = d && d->fAckReq;
        if (d && d->cfFormat == CF_TEXT && !lstrcmp((LPSTR)d->Value, data_in ? "hot" : "woof") &&
            (data_in ? !d->fResponse : d->fResponse)) data_in++;
        GlobalUnlock(hd);
        if (ackreq) PostMessage((HWND)w, WM_DDE_ACK, (WPARAM)h, MAKELPARAM(0x8000, HIWORD(l)));
        else GlobalDeleteAtom(HIWORD(l));
        if (release) GlobalFree(hd);
        return 0;
    }
    case WM_DDE_TERMINATE:
        terminated = 1;
        return 0;
    case WM_DROPFILES: {
        HDROP drop = (HDROP)w;
        char file[16];
        if (DragQueryFile(drop, 0xFFFF, NULL, 0) == 2 && DragQueryFile(drop, 1, NULL, 0) == 13 &&
            DragQueryFile(drop, 1, file, sizeof file) == 13 && !lstrcmp(file, "C:\\README.TXT") &&
            DragQueryFile(drop, 0, file, 6) == 5 && !lstrcmp(file, "C:\\CI") &&
            DragQueryPoint(drop, &pt) && pt.x == 5 && pt.y == 7) dropped = 1;
        DragFinish(drop);
        return 0;
    }
    }
    return DefWindowProc(h, m, w, l);
}
static void pump(unsigned rounds)
{
    MSG msg;
    while (rounds--) while (PeekMessage(&msg, 0, 0, 0, PM_REMOVE)) { TranslateMessage(&msg); DispatchMessage(&msg); }
}
static HWND make(HINSTANCE inst, const char *name, WNDPROC proc)
{
    WNDCLASS wc;
    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = proc; wc.hInstance = inst; wc.lpszClassName = name;
    RegisterClass(&wc);
    return CreateWindow(name, name, WS_OVERLAPPEDWINDOW, 0, 0, 100, 100, 0, 0, inst, 0);
}
static void dde(void)
{
    HGLOBAL h;
    DDEPOKE FAR *p;
    DDEADVISE FAR *a;
    SendMessage(server, WM_DDE_INITIATE, (WPARAM)client, MAKELPARAM(GlobalAddAtom("Ciuki"), GlobalAddAtom("Kennel")));
    if (partner != server) return;
    item = GlobalAddAtom("Bone");
    PostMessage(server, WM_DDE_REQUEST, (WPARAM)client, MAKELPARAM(CF_TEXT, item));
    pump(4);
    if (data_in == 1 && acks == 0) passed |= 1;
    h = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE, sizeof(DDEPOKE) + 8);
    p = (DDEPOKE FAR *)GlobalLock(h);
    p->fRelease = 1; p->cfFormat = CF_TEXT; lstrcpy((LPSTR)p->Value, "bark");
    GlobalUnlock(h);
    PostMessage(server, WM_DDE_POKE, (WPARAM)client, MAKELPARAM(h, item));
    pump(4);
    if (acks != 1) passed &= ~2u;                         /* the server freed the accepted poke */
    h = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE, sizeof(DDEADVISE));
    a = (DDEADVISE FAR *)GlobalLock(h);
    a->fAckReq = 1; a->fDeferUpd = 0; a->cfFormat = CF_TEXT;
    GlobalUnlock(h);
    PostMessage(server, WM_DDE_ADVISE, (WPARAM)client, MAKELPARAM(h, item));
    pump(4);
    PostMessage(server, WM_DDE_UNADVISE, (WPARAM)client, MAKELPARAM(CF_TEXT, item));
    PostMessage(server, WM_DDE_TERMINATE, (WPARAM)client, 0);
    pump(6);
    if (advised == 2 && data_in == 2 && acks == 3 && terminated) passed |= 4;
}
static void clipboard(HDC dc)
{
    HGLOBAL text = GlobalAlloc(GHND | GMEM_DDESHARE, 6), mine, pict, got;
    UINT format = RegisterClipboardFormat("CiukiOS Fixture"), list[3];
    HMETAFILE mf;
    HDC meta = CreateMetaFile(NULL);
    METAFILEPICT FAR *mp;
    HBITMAP bitmap = CreateBitmap(8, 8, 1, 1, NULL);
    char name[32];
    unsigned ok = 0, formats = 0, f = 0;
    lstrcpy(GlobalLock(text), "Ciuki"); GlobalUnlock(text);
    mine = GlobalAlloc(GHND | GMEM_DDESHARE, 4); lstrcpy(GlobalLock(mine), "dog"); GlobalUnlock(mine);
    MoveTo(meta, 0, 0); LineTo(meta, 20, 10); Rectangle(meta, 2, 2, 12, 8);
    mf = CloseMetaFile(meta);
    pict = GlobalAlloc(GHND | GMEM_DDESHARE, sizeof(METAFILEPICT));
    mp = (METAFILEPICT FAR *)GlobalLock(pict); mp->mm = MM_ANISOTROPIC; mp->xExt = 100; mp->yExt = 50; mp->hMF = mf; GlobalUnlock(pict);
    if (!OpenClipboard(client) || !EmptyClipboard()) return;
    if (SetClipboardData(CF_TEXT, text) == text && SetClipboardData(format, mine) == mine &&
        SetClipboardData(CF_METAFILEPICT, pict) == pict && SetClipboardData(CF_BITMAP, bitmap) == bitmap) ok |= 1;
    CloseClipboard();
    if (!OpenClipboard(client)) return;
    got = GetClipboardData(CF_TEXT);
    if (got == text && !lstrcmp(GlobalLock(got), "Ciuki")) ok |= 2;
    GlobalUnlock(got);
    got = GetClipboardData(format);
    if (got && !lstrcmp(GlobalLock(got), "dog") && IsClipboardFormatAvailable(format) &&
        GetClipboardFormatName(format, name, sizeof name) == 15 && !lstrcmp(name, "CiukiOS Fixture")) ok |= 4;
    GlobalUnlock(got);
    got = GetClipboardData(CF_METAFILEPICT);
    mp = got ? (METAFILEPICT FAR *)GlobalLock(got) : NULL;
    if (mp && mp->mm == MM_ANISOTROPIC && mp->xExt == 100 && mp->yExt == 50 && PlayMetaFile(dc, mp->hMF)) ok |= 8;
    if (got) GlobalUnlock(got);
    if ((HBITMAP)GetClipboardData(CF_BITMAP) == bitmap) ok |= 16;
    list[0] = 0x0384; list[1] = format; list[2] = CF_TEXT;
    while ((f = EnumClipboardFormats(f)) != 0) formats++;
    if (GetPriorityClipboardFormat(list, 3) == (int)format && formats >= 4 && CountClipboardFormats() >= 4) ok |= 32;
    EmptyClipboard();
    CloseClipboard();
    if (ok == 63) passed |= 8;
}
static unsigned records;
int CALLBACK EnumRecord(HDC dc, HANDLETABLE FAR *table, METARECORD FAR *record, int objects, LPARAM data)
{
    if (data == 0x12345678L && objects == 1) { records++; PlayMetaFileRecord(dc, table, record, objects); }
    return 1;
}
static void metafiles(HINSTANCE inst, HDC dc)
{
    HDC meta = CreateMetaFile(NULL);
    HMETAFILE mf, copy;
    HGLOBAL bits;
    MFENUMPROC proc = (MFENUMPROC)MakeProcInstance((FARPROC)EnumRecord, inst);
    SelectObject(meta, CreatePen(PS_SOLID, 1, RGB(255, 0, 0)));
    LineTo(meta, 30, 30);
    mf = CloseMetaFile(meta);
    /* CreatePenIndirect, SelectObject, LineTo and the end record. */
    if (!EnumMetaFile(dc, mf, proc, 0x12345678L) || records != 4) return;
    bits = GetMetaFileBits(mf);
    if (!mf || bits != (HGLOBAL)mf || GlobalSize(bits) < 18) return;
    mf = SetMetaFileBits(bits);
    copy = CopyMetaFile(mf, NULL);
    if (copy && copy != mf && PlayMetaFile(dc, mf) && PlayMetaFile(dc, copy) && DeleteMetaFile(copy) && DeleteMetaFile(mf))
        passed |= 16;
}
int PASCAL WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    HDC screen, dc;
    HGLOBAL drop;
    LPSTR p;
    (void)prev; (void)cmd; (void)show;
    server = make(inst, "CiukiServer", ServerProc);
    client = make(inst, "CiukiClient", ClientProc);
    if (!server || !client) return 1;
    dde();
    screen = GetDC(client);
    dc = CreateCompatibleDC(screen);
    SelectObject(dc, CreateCompatibleBitmap(screen, 64, 64));
    clipboard(dc);
    metafiles(inst, dc);
    /* DROPFILESTRUCT16: wSize 8, ptMousePos (5,7), fInNonClientArea 0. */
    drop = GlobalAlloc(GHND | GMEM_SHARE, 8 + 32);
    p = GlobalLock(drop);
    *(WORD FAR *)p = 8; *(WORD FAR *)(p + 2) = 5; *(WORD FAR *)(p + 4) = 7;
    lstrcpy(p + 8, "C:\\CIUKI.TXT"); lstrcpy(p + 21, "C:\\README.TXT");
    GlobalUnlock(drop);
    PostMessage(client, WM_DROPFILES, (WPARAM)drop, 0);
    pump(2);
    if (dropped) passed |= 32;
    DeleteDC(dc);
    ReleaseDC(client, screen);
    DestroyWindow(server);
    DestroyWindow(client);
    return passed == 63 ? 55 : (int)(passed & 0x3f);
}
