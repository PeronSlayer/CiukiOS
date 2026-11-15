/* SPDX-License-Identifier: LGPL-2.1-or-later
 * CiukiOS additions to Wine 10.0's WinHelp receiver. Microsoft WinHelpA,
 * HELPWININFO and MULTIKEYHELP define the externally visible commands.
 * The upstream HLP reader, macro interpreter and RichEdit layout remain
 * responsible for the document. Copied request bytes never contain local
 * pointers. Built as a separate unit in the complete winhlp32 module. */
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include "windef.h"
#include "winbase.h"
#include "wingdi.h"
#include "winnls.h"
#include "winuser.h"
#include "winhelp.h"
#include "winhelp_wire.h"

static POINT popup_position;
static BOOL popup_position_set;
struct help_client { HWND window; struct help_client *next; };
static struct help_client *clients;
struct contents_override { HLPFILE *file; struct contents_override *next; };
static struct contents_override *overrides;
BOOL WINHELP_RemoteSetContents(const char *filename,LONG context)
{
    HLPFILE *file=WINHELP_LookupHelpFile(filename);
    HLPFILE_PAGE *page;
    struct contents_override *p;
    ULONG relative;
    if(!file)return FALSE;
    page=HLPFILE_PageByMap(file,context,&relative);
    if(!page){HLPFILE_FreeHlpFile(file);return FALSE;}
    file->contents_start=page->offset;
    for(p=overrides;p;p=p->next)if(p->file==file){HLPFILE_FreeHlpFile(file);return TRUE;}
    p=malloc(sizeof(*p));
    if(!p){HLPFILE_FreeHlpFile(file);return FALSE;}
    p->file=file;p->next=overrides;overrides=p;return TRUE;
}

static BOOL client_add(HWND window)
{
    struct help_client *p;
    for (p=clients; p; p=p->next) if (p->window==window) return TRUE;
    p=malloc(sizeof(*p));
    if (!p) return FALSE;
    p->window=window; p->next=clients; clients=p;
    return TRUE;
}
static void client_remove(HWND window)
{
    struct help_client **p=&clients, *old;
    while (*p) {
        if ((*p)->window==window) { old=*p; *p=old->next; free(old); break; }
        p=&(*p)->next;
    }
}

BOOL WINHELP_RemotePopup(HLPFILE_PAGE *(*lookup)(HLPFILE *,LONG,ULONG *), const char *file, LONG context)
{
    static HLPFILE_WINDOWINFO wi;
    HLPFILE *hlp;
    WINHELP_WNDPAGE page;
    RECT parent={0};
    POINT at;
    BOOL ok;
    WINHELP_WINDOW *window=Globals.active_win;
    if (!file || !window || !(hlp=WINHELP_LookupHelpFile(file))) return FALSE;
    page.page=lookup(hlp,context,&page.relative);
    if (!page.page) { HLPFILE_FreeHlpFile(hlp); return FALSE; }
    memset(&wi,0,sizeof(wi));
    GetWindowRect(window->hMainWnd,&parent);
    wi.size.cx=max(200,(parent.right-parent.left)/2); wi.size.cy=10;
    if (popup_position_set) at=popup_position;
    else GetCursorPos(&at);
    wi.origin.x=max(0,min(at.x-wi.size.cx/2,GetSystemMetrics(SM_CXSCREEN)-wi.size.cx));
    wi.origin.y=at.y;
    wi.style=SW_SHOW; wi.win_style=WS_POPUP|WS_BORDER;
    wi.sr_color=hlp->has_popup_color ? hlp->popup_color : window->info->sr_color;
    wi.nsr_color=0xffffff;
    page.wininfo=&wi;
    page.page->file->wRefCount++;
    /* The window owns the page reference; release our lookup reference. */
    ok=WINHELP_CreateHelpWindow(&page,SW_SHOW,FALSE);
    HLPFILE_FreeHlpFile(hlp);
    return ok;
}

BOOL WINHELP_RemotePosition(const char *file, const char *name, int x, int y, int dx, int dy, int show)
{
    WINHELP_WINDOW *p;
    HLPFILE *hlp;
    if (dx<=0 || dy<=0 || show<SW_HIDE || show>SW_FORCEMINIMIZE) return FALSE;
    for (p=Globals.win_list; p; p=p->next)
        if (p->info && !lstrcmpiA(p->info->name,name)) break;
    if (!p && file && (hlp=WINHELP_LookupHelpFile(file))) {
        HLPFILE_WINDOWINFO *wi=WINHELP_GetWindowInfo(hlp,name);
        if (wi) WINHELP_OpenHelpWindow(HLPFILE_PageByHash,hlp,0,wi,SW_HIDE);
        HLPFILE_FreeHlpFile(hlp);
        for (p=Globals.win_list; p; p=p->next)
            if (p->info && !lstrcmpiA(p->info->name,name)) break;
    }
    if (!p) return FALSE;
    /* HELPWININFO remarks: the display is divided into 1024 units in both
     * directions. Scale with 64-bit arithmetic, including signed origins. */
    x=(int)((int64_t)x*GetSystemMetrics(SM_CXSCREEN)/1024);
    y=(int)((int64_t)y*GetSystemMetrics(SM_CYSCREEN)/1024);
    dx=(int)((int64_t)dx*GetSystemMetrics(SM_CXSCREEN)/1024);
    dy=(int)((int64_t)dy*GetSystemMetrics(SM_CYSCREEN)/1024);
    if (!SetWindowPos(p->hMainWnd,HWND_TOP,x,y,dx,dy,SWP_NOACTIVATE)) return FALSE;
    ShowWindow(p->hMainWnd,show);
    return TRUE;
}

struct keyword_match { const char *query; unsigned matches; ULONG offset; BOOL partial; };
static void keyword_enum(void *record, void **next, void *cookie)
{
    struct keyword_match *m=cookie;
    unsigned char *p=record;
    size_t n=strlen((const char *)p);
    *next=p+n+7;
    if ((!m->partial && !lstrcmpiA((const char *)p,m->query)) ||
        (m->partial && strlen((const char *)p)>=strlen(m->query) &&
         CompareStringA(LOCALE_USER_DEFAULT,NORM_IGNORECASE,(const char *)p,strlen(m->query),
                        m->query,strlen(m->query))==CSTR_EQUAL)) {
        m->matches+=ciuki_wh_u16(p+n+1);
        m->offset=ciuki_wh_u32(p+n+3);
    }
}
BOOL WINHELP_RemoteKeyword(const char *file, const char *name, const char *query, char table, BOOL partial)
{
    HLPFILE *hlp;
    BYTE *tree, *end, *data, *data_end;
    char internal[]="|KWBTREE", data_name[]="|KWDATA";
    struct keyword_match match={query,0,0,partial};
    BOOL ok=FALSE;
    if (!file || !query || !(hlp=WINHELP_LookupHelpFile(file))) return FALSE;
    internal[1]=data_name[1]=table;
    if (HLPFILE_FindSubFile(hlp,internal,&tree,&end) && HLPFILE_FindSubFile(hlp,data_name,&data,&data_end)) {
        HLPFILE_BPTreeEnum(tree,keyword_enum,&match);
        if (match.matches==1 && data_end-data>=13 && match.offset<=(size_t)(data_end-data)-13) {
            ULONG offset=ciuki_wh_u32(data+9+match.offset);
            if (offset!=0xffffffff)
                ok=WINHELP_OpenHelpWindow(HLPFILE_PageByOffset,hlp,offset,WINHELP_GetWindowInfo(hlp,name),SW_SHOW);
        } else if (match.matches || !query[0]) {
            /* Keep Wine's index UI for ambiguous matches, rather than
             * opening an arbitrary topic. */
            MACRO_JumpContents(file,name);
            ok=WINHELP_CreateIndexWindow(FALSE);
        }
    }
    HLPFILE_FreeHlpFile(hlp);
    return ok;
}

static BOOL remote_open(const char *file, const char *window, LONG context, BOOL by_map)
{
    HLPFILE *hlp;
    HLPFILE_WINDOWINFO *info;
    BOOL result=FALSE;
    if (!file || !(hlp=WINHELP_LookupHelpFile(file))) return FALSE;
    info=WINHELP_GetWindowInfo(hlp,window);
    if (info) result=WINHELP_OpenHelpWindow(by_map ? HLPFILE_PageByMap : HLPFILE_PageByHash,
        hlp,context,info,SW_SHOW);
    HLPFILE_FreeHlpFile(hlp);
    return result;
}

LRESULT WINHELP_RemoteCommand(HWND sender, const COPYDATASTRUCT *cds)
{
    struct ciuki_winhelp_request r;
    char *file=NULL, *member=NULL;
    const char *window="main";
    LRESULT result=FALSE;
    UINT command;
    if (!cds || cds->dwData!=CIUKI_WINHELP_MAGIC || !ciuki_wh_decode(cds->lpData,cds->cbData,&r)) return FALSE;
    command=r.command & ~HELP_TCARD;
    if (command==HELP_QUIT) {
        client_remove(sender);
        if (!clients) {
            while(overrides){struct contents_override *p=overrides;overrides=p->next;HLPFILE_FreeHlpFile(p->file);free(p);}
            MACRO_Exit();
        }
        return TRUE;
    }
    if (r.filename) {
        file=strdup(r.filename);
        if (!file) return FALSE;
        member=strchr(file,'>');
        if (member) { *member++=0; if (*member) window=member; }
    }
    switch (command) {
    case HELP_CONTEXT:
        result=remote_open(file,window,r.value,TRUE);
        break;
    case HELP_CONTENTS: case HELP_FORCEFILE:
        result=remote_open(file,window,0,FALSE);
        break;
    case HELP_SETCONTENTS:
        if (file) result=WINHELP_RemoteSetContents(file,r.value);
        break;
    case HELP_HELPONHELP: {
        const char *help=NULL;
        if(Globals.active_win && Globals.active_win->page)
            help=Globals.active_win->page->file->help_on_file;
        if(!help)help=Globals.wVersion>4 ? "winhlp32.hlp" : "winhelp.hlp";
        result=remote_open(help,"main",0,FALSE);
        break;
    }
    case HELP_FINDER:
        if (remote_open(file,window,0,FALSE))result=WINHELP_CreateIndexWindow(FALSE);
        break;
    case HELP_COMMAND:
        if (ciuki_wh_string(&r,0)) {
            if (file && !remote_open(file,window,0,FALSE)) break;
            if (Globals.active_win) result=MACRO_ExecuteMacro(Globals.active_win,(const char *)r.data);
        }
        break;
    case HELP_KEY: case HELP_PARTIALKEY:
        if (ciuki_wh_string(&r,0)) result=WINHELP_RemoteKeyword(file,window,(const char *)r.data,'K',command==HELP_PARTIALKEY);
        break;
    case HELP_MULTIKEY:
        if (r.data_bytes>=6 && ciuki_wh_u32(r.data)==r.data_bytes && ciuki_wh_string(&r,5))
            result=WINHELP_RemoteKeyword(file,window,(const char *)r.data+5,(char)r.data[4],FALSE);
        break;
    case HELP_SETWINPOS:
        if (r.data_bytes>=25 && ciuki_wh_u32(r.data)==r.data_bytes && ciuki_wh_string(&r,24)) {
            const char *name=(const char *)r.data+24;
            result=WINHELP_RemotePosition(file,*name ? name : window,(int32_t)ciuki_wh_u32(r.data+4),
                (int32_t)ciuki_wh_u32(r.data+8),(int32_t)ciuki_wh_u32(r.data+12),
                (int32_t)ciuki_wh_u32(r.data+16),(int32_t)ciuki_wh_u32(r.data+20));
        }
        break;
    case HELP_SETPOPUP_POS:
        popup_position.x=(short)LOWORD(r.value); popup_position.y=(short)HIWORD(r.value);
        popup_position_set=TRUE; result=TRUE;
        break;
    case HELP_CONTEXTPOPUP:
        result=WINHELP_RemotePopup(HLPFILE_PageByMap,file,r.value);
        break;
    default:
        break;
    }
    if (result && command!=HELP_CONTEXTPOPUP && command!=HELP_SETPOPUP_POS) result=client_add(sender);
    free(file);
    return result;
}
