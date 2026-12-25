/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Whole-viewer acceptance on real USER/HHCTRL/WINHLP32 PEs. No viewer seams.
 * Fixtures live in C:\System\Win32\Fixtures\Help; assertions fail closed. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <htmlhelp.h>
#include <commctrl.h>

static unsigned errors;
static void log_line(const char *text)
{
    DWORD written; unsigned n=0; while(text[n])n++;
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE),text,n,&written,NULL);
}
static void failure(const char *text, DWORD error)
{
    char number[9];
    for(unsigned i=0;i<8;i++)number[i]="0123456789abcdef"[(error>>(28-4*i))&15];
    number[8]=0;
    log_line("FAIL ");log_line(text);log_line(" last_error=");log_line(number);log_line("\r\n");
}
#define CHECK(c, text) do { if (!(c)) { failure(text,GetLastError()); errors++; goto done; } } while (0)
/* A failed count names what the control holds instead of the last error. */
#define CHECK_COUNT(got, least, text) do { LONG n=(LONG)(got); SetLastError((DWORD)n); CHECK(n>=(least), text " (count)"); } while (0)
static void pump(unsigned milliseconds)
{
    DWORD start=GetTickCount(); MSG msg;
    do {
        while(PeekMessageW(&msg,NULL,0,0,PM_REMOVE)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
        Sleep(10);
    } while(GetTickCount()-start<milliseconds);
}
static HWND descendant(HWND parent,const char *class_name,const char *caption)
{
    HWND child=NULL,found;
    while((child=FindWindowExA(parent,child,NULL,NULL))) {
        char cls[128],text[128];GetClassNameA(child,cls,sizeof(cls));GetWindowTextA(child,text,sizeof(text));
        if((!class_name || !lstrcmpiA(cls,class_name)) && (!caption || !lstrcmpA(text,caption)))return child;
        if((found=descendant(child,class_name,caption)))return found;
    }
    return NULL;
}
static BOOL contains(const char *text,const char *word)
{
    unsigned n=0; while(word[n])n++;
    for(;*text;text++) { unsigned i=0;while(i<n && text[i]==word[i])i++;if(i==n)return TRUE; }
    return FALSE;
}
static HWND owner;
static void winhelp_test(void)
{
    const char *path="C:\\System\\Win32\\Fixtures\\Help\\authored.hlp";
    HWND main=NULL,edit,button,popup=NULL;
    char text[2048]; RECT rect; DWORD_PTR copied=0;
    struct { int size,x,y,dx,dy,show; char name[5]; } position={29,64,64,768,768,SW_SHOWNORMAL,"main"};
    CHECK(WinHelpA(owner,path,HELP_CONTEXT,41),"WinHelp launch and real HLP context");
    pump(200);
    while((main=FindWindowExA(NULL,main,"MS_WINHELP",NULL)))
        if((edit=GetDlgItem(main,0x701)))break;
    CHECK(main && edit,"Wine WinHelp RichEdit child exists");
    CHECK(SendMessageTimeoutA(edit,WM_GETTEXT,sizeof(text),(LPARAM)text,SMTO_ABORTIFHUNG,5000,&copied),"HLP text IPC");
    CHECK(copied && contains(text,"Styled title"),"real RichEdit layout contains authored first topic");
    CHECK(WinHelpA(owner,path,HELP_COMMAND,(ULONG_PTR)"CreateButton(`ACCEPT',`Accepted macro',`Back()')"),"original macro table CreateButton");
    button=descendant(main,"Button","Accepted macro");
    CHECK(button && IsWindowEnabled(button),"macro created a real enabled button");
    CHECK(WinHelpA(owner,path,HELP_COMMAND,(ULONG_PTR)"DisableButton(`ACCEPT')"),"original DisableButton macro");
    CHECK(!IsWindowEnabled(button),"macro disabled the real button");
    CHECK(WinHelpA(owner,path,HELP_SETWINPOS,(ULONG_PTR)&position),"HELP_SETWINPOS");
    CHECK(GetWindowRect(main,&rect) && rect.right>rect.left && rect.left==GetSystemMetrics(SM_CXSCREEN)/16,"1024-unit window position");
    CHECK(WinHelpA(owner,path,HELP_KEY,(ULONG_PTR)"Second"),"keyword topic");
    CHECK(WinHelpA(owner,path,HELP_SETCONTENTS,42) && WinHelpA(owner,path,HELP_CONTENTS,0),"contents override");
    CHECK(WinHelpA(owner,path,HELP_SETPOPUP_POS,MAKELONG(200,160)),"popup position");
    CHECK(WinHelpA(owner,path,HELP_CONTEXTPOPUP,42),"HLP context popup");
    while((popup=FindWindowExA(NULL,popup,"MS_WINHELP",NULL)))
        if((GetWindowLongA(popup,GWL_STYLE)&WS_POPUP) && GetDlgItem(popup,0x701))break;
    CHECK(popup && popup!=main && IsWindowVisible(popup),"HLP has an actual visible popup");
    SendMessageA(popup,WM_CLOSE,0,0);
    log_line("PASS whole Wine WinHelp HLP RichEdit macro effects contents keyword positioning popup\r\n");
done:
    WinHelpA(owner,path,HELP_QUIT,0);
    pump(50);
}

typedef HWND (WINAPI *html_a)(HWND,LPCSTR,UINT,DWORD_PTR);
typedef HWND (WINAPI *html_w)(HWND,LPCWSTR,UINT,DWORD_PTR);
static void htmlhelp_test(void)
{
    HMODULE module=LoadLibraryA("hhctrl.ocx");
    html_a help=NULL; html_w helpw=NULL;
    HWND main=NULL,tree,index,container,search_edit,search_list,popup,body;
    HH_WINTYPEA type={0},*actual=NULL; HH_WINTYPEW *wide=NULL;
    HH_FTS_QUERYA query={0}; HH_ALINKA link={0}; HH_POPUPA pop={0};
    char text[128];DWORD cookie=0;
    const char *file="C:\\System\\Win32\\Fixtures\\Help\\authored.chm>accept";
    CHECK(module,"real HHCTRL load");
    help=(html_a)GetProcAddress(module,"HtmlHelpA");helpw=(html_w)GetProcAddress(module,"HtmlHelpW");
    CHECK(help && helpw,"HHCTRL A/W exports");
    help(owner,NULL,HH_INITIALIZE,(DWORD_PTR)&cookie);
    CHECK(cookie,"HH_INITIALIZE cookie");
    type.cbStruct=sizeof(type);type.pszType="accept";type.pszCaption="Whole-viewer acceptance";
    type.fsValidMembers=HHWIN_PARAM_PROPERTIES|HHWIN_PARAM_RECT|HHWIN_PARAM_SHOWSTATE|HHWIN_PARAM_NAV_WIDTH;
    type.fsWinProperties=HHWIN_PROP_TRI_PANE|HHWIN_PROP_TAB_SEARCH;type.rcWindowPos=(RECT){20,20,620,460};
    type.nShowState=SW_SHOWNORMAL;type.iNavWidth=200;
    type.pszToc="contents.hhc";type.pszIndex="index.hhk";type.pszFile="first.htm";
    help(owner,NULL,HH_SET_WIN_TYPE,(DWORD_PTR)&type);
    main=help(owner,file,HH_DISPLAY_TOC,0);
    CHECK(main && IsWindow(main),"real CHM viewer window");
    pump(300);
    CHECK(help(owner,file,HH_GET_WIN_TYPE,(DWORD_PTR)&actual)==main && actual,"HH_GET_WIN_TYPE pointer result");
    CHECK(!lstrcmpA(actual->pszCaption,type.pszCaption) && actual->hwndHelp==main,"retained ANSI window definition");
    CHECK(helpw(owner,L"C:\\System\\Win32\\Fixtures\\Help\\authored.chm>accept",HH_GET_WIN_TYPE,(DWORD_PTR)&wide)==main && wide && wide->fUniCodeStrings,"Unicode window definition");
    tree=descendant(main,"SysTreeView32",NULL);
    CHECK(tree,"real Contents tree");
    CHECK_COUNT(SendMessageA(tree,TVM_GETCOUNT,0,0),2,"Contents tree topics");
    body=descendant(main,"CiukiHtmlHelpNetSurfView",NULL);
    CHECK(body && IsWindowVisible(body),"embedded NetSurf child HWND");
    {
        COLORREF pixel=CLR_INVALID;
        for(unsigned i=0;i<100 && pixel!=RGB(0x12,0x34,0x56);i++) {
            HDC dc=GetDC(body);pixel=GetPixel(dc,20,100);ReleaseDC(body,dc);pump(20);
        }
        SetLastError(pixel); /* a failure names the colour found */
        CHECK(pixel==RGB(0x12,0x34,0x56),"NetSurf painted the authored CHM CSS background");
    }
    CHECK(help(owner,file,HH_DISPLAY_INDEX,(DWORD_PTR)"Alpha")==main,"binary index selection");
    index=descendant(main,"SysListView32",NULL);
    CHECK(index && SendMessageA(index,LVM_GETITEMCOUNT,0,0)>=3,"binary index rows");
    link.cbStruct=sizeof(link);link.pszKeywords="Alias";link.fIndexOnFail=TRUE;
    CHECK(help(owner,file,HH_KEYWORD_LOOKUP,(DWORD_PTR)&link)==main,"binary See Also lookup");
    link.pszKeywords="Alpha";
    CHECK(help(owner,file,HH_ALINK_LOOKUP,(DWORD_PTR)&link)==main,"binary associative lookup");
    query.cbStruct=sizeof(query);query.pszSearchQuery="Related";query.fExecute=TRUE;
    CHECK(help(owner,file,HH_DISPLAY_SEARCH,(DWORD_PTR)&query)==main,"Search tab command");
    container=descendant(main,"HH Child",NULL);
    (void)container;
    /* Search edit is in the now visible tab container. Select by its actual
     * query text, then release Enter in it: HHCTRL's subclass of the edit
     * notifies the navigation pane, which runs the search. */
    search_edit=descendant(main,"Edit","Related");
    CHECK(search_edit,"Search query populated");
    CHECK(IsWindowVisible(search_edit) && !IsWindowVisible(index),"Search is the visible tab of the open window");
    search_list=descendant(GetParent(search_edit),"SysListView32",NULL);
    CHECK(search_list && !SendMessageA(search_list,LVM_GETITEMCOUNT,0,0),"HH_DISPLAY_SEARCH does not auto-execute");
    SendMessageA(search_edit,WM_KEYUP,VK_RETURN,0);
    CHECK(SendMessageA(search_list,LVM_GETITEMCOUNT,0,0)>0,"real Wine full-text search produces results");
    pop.cbStruct=sizeof(pop);pop.pszText="Authored popup";pop.pt=(POINT){200,150};
    pop.clrForeground=(COLORREF)-1;pop.clrBackground=(COLORREF)-1;pop.rcMargins=(RECT){-1,-1,-1,-1};
    popup=help(owner,NULL,HH_DISPLAY_TEXT_POPUP,(DWORD_PTR)&pop);
    CHECK(popup && IsWindowVisible(popup),"real HTML Help text popup");
    GetWindowTextA(popup,text,sizeof(text));
    SendMessageA(popup,WM_CLOSE,0,0);
    CHECK(help(owner,file,HH_HELP_CONTEXT,42)==main,"CHM context map");
    CHECK(help(owner,file,HH_GET_WIN_HANDLE,(DWORD_PTR)"accept")==main,"window type lookup");
    MoveWindow(main,30,30,580,400,TRUE);pump(100);
    CHECK(IsWindow(body),"hosted HWND survives resize and event dispatch");
    log_line("PASS whole Wine HTML Help CHM ITSS contents binary index ALink See Also search popup window types hosted HWND\r\n");
done:
    if(help) { help(owner,NULL,HH_CLOSE_ALL,0);if(cookie)help(owner,NULL,HH_UNINITIALIZE,cookie); }
    pump(100);
    if(main && IsWindow(main)) { log_line("FAIL Help window teardown\r\n");errors++; }
    if(module)FreeLibrary(module);
}
void __stdcall entry(void)
{
    owner=CreateWindowExA(0,"STATIC","Help acceptance caller",WS_OVERLAPPEDWINDOW,
                         10,10,160,100,NULL,NULL,GetModuleHandleA(NULL),NULL);
    if(!owner) { log_line("FAIL acceptance caller window\r\n");ExitProcess(1); }
    winhelp_test();htmlhelp_test();DestroyWindow(owner);
    if(!errors)log_line("PASS whole-viewer acceptance complete\r\n");
    ExitProcess(errors?1:0);
}
