/* SPDX-License-Identifier: LGPL-2.1-or-later
 * CiukiOS HH_DISPLAY_TEXT_POPUP implementation for Wine 10.0 hhctrl.
 * Microsoft HTML Help API: literal text, string resource, or a .topic entry
 * in a CHM text member. State belongs to the actual returned popup HWND. */
#include "hhctrl.h"

struct text_popup {
    WCHAR *text;
    HFONT font;
    HBRUSH background;
    COLORREF foreground;
    RECT margins;
};
static const WCHAR popup_class[]=L"CiukiHtmlHelpTextPopup";
static HWND current_popup;
struct popup_create { struct text_popup *popup; BOOL transferred; };
void HH_CloseTextPopup(void)
{ if (current_popup) DestroyWindow(current_popup); }

static LRESULT CALLBACK text_popup_proc(HWND window, UINT message, WPARAM wp, LPARAM lp)
{
    struct text_popup *p=(void *)GetWindowLongPtrW(window,0);
    if (message==WM_NCCREATE) {
        struct popup_create *create=((CREATESTRUCTW *)lp)->lpCreateParams;
        p=create->popup; create->transferred=TRUE;
        SetWindowLongPtrW(window,0,(LONG_PTR)p);
        return TRUE;
    }
    if (!p) return DefWindowProcW(window,message,wp,lp);
    switch (message) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT paint;
        RECT rc;
        HDC dc=BeginPaint(window,&paint);
        HGDIOBJ old=SelectObject(dc,p->font ? p->font : GetStockObject(DEFAULT_GUI_FONT));
        GetClientRect(window,&rc); FillRect(dc,&rc,p->background);
        rc.left+=p->margins.left; rc.top+=p->margins.top;
        rc.right-=p->margins.right; rc.bottom-=p->margins.bottom;
        SetTextColor(dc,p->foreground); SetBkMode(dc,TRANSPARENT);
        DrawTextW(dc,p->text,-1,&rc,DT_WORDBREAK|DT_NOPREFIX);
        SelectObject(dc,old); EndPaint(window,&paint); return 0;
    }
    case WM_KEYDOWN:
        if (wp!=VK_ESCAPE) break;
        /* fall through */
    case WM_LBUTTONDOWN: case WM_RBUTTONDOWN: case WM_KILLFOCUS: case WM_CLOSE:
        DestroyWindow(window); return 0;
    case WM_NCDESTROY:
        if (current_popup==window) current_popup=NULL;
        SetWindowLongPtrW(window,0,0);
        if (p->font) DeleteObject(p->font);
        DeleteObject(p->background); free(p->text); free(p);
        return 0;
    }
    return DefWindowProcW(window,message,wp,lp);
}

static WCHAR *popup_chm_text(const WCHAR *filename, UINT id)
{
    WCHAR *name, *separator, *wide=NULL;
    char *bytes=NULL, *line, *end, *text=NULL;
    CHMInfo *chm=NULL;
    ChmPath path={0};
    IStream *stream=NULL;
    STATSTG stat;
    ULONG got;
    size_t count;
    if (!filename || !(name=wcsdup(skip_schema(filename)))) return NULL;
    separator=wcsstr(name,L"::");
    if (!separator) goto done;
    *separator=0; separator+=2;
    chm=OpenCHM(name);
    if (!chm) goto done;
    SetChmPath(&path,chm->szFile,separator);
    stream=GetChmStream(chm,chm->szFile,&path);
    if (!stream || FAILED(IStream_Stat(stream,&stat,STATFLAG_NONAME)) || stat.cbSize.HighPart ||
        stat.cbSize.LowPart>0x7ffffffe) goto done;
    count=stat.cbSize.LowPart;
    bytes=malloc(count+1);
    if (!bytes || FAILED(IStream_Read(stream,bytes,count,&got)) || got!=count) goto done;
    bytes[count]=0;
    /* HTML Help popup text format: .topic <numeric id>, followed by text
     * up to the next directive. Never interpret the text as executable HTML. */
    for (line=bytes; *line; line=end) {
        char *number_end;
        unsigned long number;
        end=strchr(line,'\n');
        if (!end) end=bytes+count;
        else end++;
        if (!strncmp(line,".topic",6) && (line[6]==' ' || line[6]=='\t')) {
            number=strtoul(line+6,&number_end,0);
            if (number_end!=line+6 && number==id) { text=end; break; }
        }
    }
    if (text) {
        char *last=text;
        for (line=text; *line; line=end) {
            if (*line=='.' && (!strncmp(line,".topic",6) || !strncmp(line,".end",4))) break;
            end=strchr(line,'\n'); if (!end) end=bytes+count; else end++;
            last=end;
        }
        while (last>text && (last[-1]=='\r' || last[-1]=='\n')) last--;
        *last=0;
        count=MultiByteToWideChar(chm->codePage,0,text,-1,NULL,0);
        wide=count ? malloc(count*sizeof(WCHAR)) : NULL;
        if (wide) MultiByteToWideChar(chm->codePage,0,text,-1,wide,count);
    }
done:
    if (stream) IStream_Release(stream);
    free(path.chm_file); free(path.chm_index);
    if (chm) CloseCHM(chm);
    free(bytes); free(name);
    return wide;
}

HWND HH_ControlPopup(HWND control,const WCHAR *file,const DWORD *map)
{
    HH_POPUPW popup={0};
    DWORD id;
    WCHAR *name=NULL;
    HWND window;
    if (!control || !file || !map) return NULL;
    id=GetDlgCtrlID(control);
    for (unsigned i=0;i<8192;i+=2) {
        if (!map[i]) return NULL;
        if (map[i]!=id) continue;
        if (map[i+1]==~0u) return NULL;
        popup.idString=map[i+1];
        break;
    }
    if (!popup.idString) return NULL;
    /* Both TP commands display the topic directly. Microsoft explicitly
     * says CONTEXTMENU does not create a separate What's This menu. */
    popup.cbStruct=sizeof(popup);
    popup.clrForeground=popup.clrBackground=CLR_INVALID;
    SetRect(&popup.rcMargins,-1,-1,-1,-1);
    GetCursorPos(&popup.pt);
    if (!wcsstr(file,L"::")) {
        static const WCHAR suffix[]=L"::/cshelp.txt";
        size_t length=wcslen(file);
        name=malloc((length+ARRAY_SIZE(suffix))*sizeof(WCHAR));
        if (!name) return NULL;
        memcpy(name,file,length*sizeof(WCHAR));
        memcpy(name+length,suffix,sizeof(suffix));
        file=name;
    }
    window=HH_TextPopup(control,file,&popup);
    free(name);
    return window;
}

HWND HH_TextPopup(HWND owner, const WCHAR *file, const HH_POPUPW *request)
{
    struct text_popup *p;
    WNDCLASSW klass={0};
    RECT rc={0}, work;
    HWND window;
    HDC dc;
    HGDIOBJ old;
    int width, height, x, y;
    struct popup_create create={0};
    if (!request || request->cbStruct<sizeof(*request)) { SetLastError(ERROR_INVALID_PARAMETER); return NULL; }
    p=calloc(1,sizeof(*p));
    if (!p) return NULL;
    if (request->pszText) p->text=wcsdup(request->pszText);
    else if (request->hinst) {
        const WCHAR *resource=NULL;
        int length=LoadStringW(request->hinst,request->idString,(WCHAR *)&resource,0);
        if (length>0 && (p->text=malloc((length+1)*sizeof(WCHAR)))) {
            memcpy(p->text,resource,length*sizeof(WCHAR)); p->text[length]=0;
        }
    } else p->text=popup_chm_text(file,request->idString);
    if (!p->text) { free(p); return NULL; }
    p->foreground=request->clrForeground==CLR_INVALID ? GetSysColor(COLOR_INFOTEXT) : request->clrForeground;
    p->background=CreateSolidBrush(request->clrBackground==CLR_INVALID ? GetSysColor(COLOR_INFOBK) : request->clrBackground);
    p->margins=request->rcMargins;
    if (p->margins.left<0) p->margins.left=8;
    if (p->margins.top<0) p->margins.top=8;
    if (p->margins.right<0) p->margins.right=8;
    if (p->margins.bottom<0) p->margins.bottom=8;
    if (request->pszFont && *request->pszFont) {
        LOGFONTW font={0};
        const WCHAR *comma=wcschr(request->pszFont,',');
        size_t length=comma ? (size_t)(comma-request->pszFont) : wcslen(request->pszFont);
        if (length>=LF_FACESIZE) length=LF_FACESIZE-1;
        memcpy(font.lfFaceName,request->pszFont,length*sizeof(WCHAR));
        font.lfHeight=-12; font.lfWeight=FW_NORMAL; font.lfCharSet=DEFAULT_CHARSET;
        if (comma) {
            int points=wcstol(comma+1,NULL,10);
            if (points>0 && points<1000) font.lfHeight=-MulDiv(points,96,72);
            if (wcsstr(comma,L"BOLD")) font.lfWeight=FW_BOLD;
            if (wcsstr(comma,L"ITALIC")) font.lfItalic=TRUE;
            if (wcsstr(comma,L"UNDERLINE")) font.lfUnderline=TRUE;
        }
        p->font=CreateFontIndirectW(&font);
    }
    if (!SystemParametersInfoW(SPI_GETWORKAREA,0,&work,0)) SetRect(&work,0,0,GetSystemMetrics(SM_CXSCREEN),GetSystemMetrics(SM_CYSCREEN));
    width=max(1,min(400,work.right-work.left-32));
    rc.right=max(1,width-p->margins.left-p->margins.right);
    dc=GetDC(owner); old=SelectObject(dc,p->font ? p->font : GetStockObject(DEFAULT_GUI_FONT));
    DrawTextW(dc,p->text,-1,&rc,DT_CALCRECT|DT_WORDBREAK|DT_NOPREFIX);
    SelectObject(dc,old); ReleaseDC(owner,dc);
    height=max(1,min(rc.bottom+p->margins.top+p->margins.bottom+2,work.bottom-work.top));
    x=max(work.left,min(request->pt.x-width/2,work.right-width));
    y=max(work.top,min(request->pt.y+16,work.bottom-height));
    klass.lpfnWndProc=text_popup_proc; klass.cbWndExtra=sizeof(void *);
    klass.hInstance=hhctrl_hinstance; klass.lpszClassName=popup_class;
    klass.hCursor=LoadCursorW(NULL,(const WCHAR *)IDC_ARROW);
    if (!RegisterClassW(&klass) && GetLastError()!=ERROR_CLASS_ALREADY_EXISTS) goto fail;
    HH_CloseTextPopup();
    create.popup=p;
    window=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_TOPMOST,popup_class,L"",WS_POPUP|WS_BORDER,
        x,y,width,height,owner,NULL,hhctrl_hinstance,&create);
    if (!window) { if (create.transferred) return NULL; goto fail; }
    current_popup=window;
    ShowWindow(window,SW_SHOW); SetFocus(window);
    return window;
fail:
    if (p->font) DeleteObject(p->font);
    if (p->background) DeleteObject(p->background);
    free(p->text); free(p); return NULL;
}
