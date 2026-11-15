/* SPDX-License-Identifier: LGPL-2.1-or-later
 * WinHelp and HHCTRL route to the installed complete Wine viewers;
 * the native desktop Help bridge remains the route on images without them. */
#include "unicode.h"
#include "../../../apps/desktop/help_request.h"
#include "../help/winhelp_wire.h"
static HWND html_proxy;
static DWORD popup_position;
static BOOL popup_position_set;
static struct u32_window *caller(HWND h)
{
    struct u32_window *w=u32_window(h);
    return w ? u32_root(w) : 0;
}
static BOOL native_path(const char *file,char path[161])
{
    if (!file || !*file) return u32_fail(87);
    char source[260],full[260],utf8[778]; UINT n=0;
    while (file[n] && file[n]!='>' && !(file[n]==':' && file[n+1]==':')) {
        if (n+1>=sizeof(source)) return u32_fail(206);
        source[n]=file[n]; n++;
    }
    source[n]=0;
    typedef DWORD (W32API *full_fn)(const char *,DWORD,char *,char **);
    full_fn fullpath=(full_fn)u32_kernel("GetFullPathNameA");
    if (!fullpath) return u32_fail(120);
    DWORD length=fullpath(source,sizeof(full),full,0);
    if (!length || length>=sizeof(full)) return u32_fail(length ? 206 : GetLastError());
    typedef DWORD (W32API *attributes_fn)(const char *);
    attributes_fn attributes=(attributes_fn)u32_kernel("GetFileAttributesA");
    if (!attributes) return u32_fail(120);
    DWORD attr=attributes(full); if (attr==UINT32_MAX) return 0;
    if (attr&16) return u32_fail(5);
    u32_utf8(utf8,sizeof(utf8),full);
    if (!utf8[0] || utf8[1]!=':' || (utf8[2]!='\\' && utf8[2]!='/')) return u32_fail(123);
    unsigned drive=(unsigned char)utf8[0]; if (drive>='a' && drive<='z') drive-=32;
    if (drive<'A' || drive>'Z') return u32_fail(15);
    UINT at=0;
    if (drive!='C') { const char prefix[]="/mnt/"; for (unsigned i=0;i<5;i++) path[at++]=prefix[i]; path[at++]=(char)drive; }
    for (UINT i=2;utf8[i];i++) { if (at==160) return u32_fail(206); path[at++]=utf8[i]=='\\' ? '/' : utf8[i]; }
    path[at]=0; return 1;
}
static BOOL dispatch(HWND h,unsigned format,const char *file,UINT command,DWORD context,const char *query)
{
    char path[161]="",argument[161],position[10];
    if (format==1 && command==DESK_WH_CONTEXTPOPUP && popup_position_set) {
        static const char hex[]="0123456789ABCDEF"; position[0]='@';
        for (unsigned i=0;i<8;i++) position[i+1]=hex[(popup_position>>(28-4*i))&15];
        position[9]=0; query=position;
    }
    BOOL quit=(format==1 && command==2) || (format==2 && command==18);
    if (!quit && !native_path(file,path)) return 0;
    if (!desk_help_encode(argument,format,command,context,path,query)) return u32_fail(206);
    struct u32_window *w=caller(h);
    /* A connection-scoped request is authenticated by the desktop service
     * and sender PID, even before this process has created any HWND. */
    if (h && !w) return u32_fail(1400);
    if (w && !w->wire) w=0; /* a valid message-only HWND also uses the broker */
    uint8_t payload[165]; UINT n=w32_strlen(argument); desk_put32(payload,n); w32_copy(payload+4,argument,n);
    return u32_wire(w,DESK_LAUNCH,payload,n+4,-1);
}
/* fx-bc-acc1 HP-5: HELP_SETCONTENTS chooses the topic a later HELP_CONTENTS shows for that file (Microsoft
 * WinHelpA: "Specifies the Contents topic"; Wine winhlp32 MACRO_SetContents). Kept per process, as the
 * request comes from the program that owns the help file. */
static struct { char path[161]; DWORD context; } contents_topics[8];
static BOOL same_path(const char *a,const char *b) { while (*a && *a==*b) { a++; b++; } return *a==*b; }
static void contents_set(const char *path,DWORD context)
{
    UINT slot=0;
    for (UINT i=0;i<8;i++) { if (same_path(contents_topics[i].path,path)) { slot=i; break; } if (!contents_topics[i].path[0]) slot=i; }
    UINT n=w32_strlen(path); w32_copy(contents_topics[slot].path,path,n+1); contents_topics[slot].context=context;
}
static BOOL contents_get(const char *path,DWORD *context)
{
    for (UINT i=0;i<8;i++) if (contents_topics[i].path[0] && same_path(contents_topics[i].path,path)) { *context=contents_topics[i].context; return 1; }
    return 0;
}
/* HELP_CONTEXTMENU / HELP_WM_HELP: the {control id, context id} pairs; -1 means "no help for this control". */
static BOOL control_context(HWND h,const DWORD *map,DWORD *context)
{
    if (!map) return u32_fail(87);
    int control=GetDlgCtrlID(h);
    for (UINT i=0;i<256;i++,map+=2) {
        if (!map[0]) break;
        if (map[0]==(DWORD)control) { if (map[1]==UINT32_MAX) break; *context=map[1]; return 1; }
    }
    return u32_fail(2);
}
static BOOL help_on_help(HWND h)
{
    /* HELP_HELPONHELP shows how to use Help: the built-in "Using Help" topic replaces Winhlp32.hlp. */
    struct u32_window *w=caller(h);
    if (h && !w) return u32_fail(1400);
    if (w && !w->wire) w=0;
    const char argument[]="topic:help"; uint8_t payload[4+sizeof(argument)];
    desk_put32(payload,sizeof(argument)-1); w32_copy(payload+4,argument,sizeof(argument)-1);
    return u32_wire(w,DESK_LAUNCH,payload,4+sizeof(argument)-1,-1);
}
static BOOL wine_help(HWND owner,const char *file,UINT command,uintptr_t value,BOOL *handled)
{
    typedef DWORD (W32API *windows_fn)(char *,UINT);
    typedef DWORD (W32API *attributes_fn)(const char *);
    typedef UINT (W32API *exec_fn)(const char *,UINT);
    typedef void (W32API *sleep_fn)(DWORD);
    typedef DWORD (W32API *full_fn)(const char *,DWORD,char *,char **);
    windows_fn windows=(windows_fn)u32_kernel("GetWindowsDirectoryA");
    attributes_fn attributes=(attributes_fn)u32_kernel("GetFileAttributesA");
    HWND viewer=FindWindowA("MS_WINHELP",0);
    char executable[300],resolved[520],source[260];
    const char *name=file,*extra=0; const void *data=0; size_t bytes=0;
    *handled=0;
    if(!windows || !attributes)return 0;
    UINT at=windows(executable,260);
    if(!at || at>=260)return 0;
    const char suffix[]="\\WINHLP32.EXE";
    w32_copy(executable+at,suffix,sizeof(suffix));
    if(!viewer && attributes(executable)==UINT32_MAX)return 0;
    *handled=1;
    if(owner && !IsWindow(owner))return u32_fail(1400);
    if(command==DESK_WH_QUIT && !viewer)return 1;
    if(file) {
        full_fn full=(full_fn)u32_kernel("GetFullPathNameA");UINT n=0;
        while(file[n] && file[n]!='>') { if(n==259)return u32_fail(206);source[n]=file[n];n++; }
        source[n]=0;if(file[n])extra=file+n;
        if(!full)return u32_fail(120);
        DWORD length=full(source,260,resolved,0);
        if(!length || length>=260)return u32_fail(length?206:GetLastError());
        DWORD attr=attributes(resolved);
        if(attr==UINT32_MAX)return 0;
        if(attr&16)return u32_fail(5);
        if(extra) {
            UINT n=w32_strlen(extra);if(n>=sizeof(resolved)-length)return u32_fail(206);
            w32_copy(resolved+length,extra,n+1);
        }
        name=resolved;
    }
    switch(command) {
    case DESK_WH_KEY: case DESK_WH_PARTIALKEY: case DESK_WH_COMMAND:
        if(!value)return u32_fail(87);
        data=(const void *)value;
        while(bytes<CIUKI_WINHELP_MAX && ((const char *)data)[bytes])bytes++;
        if(bytes==CIUKI_WINHELP_MAX)return u32_fail(206);
        bytes++;value=0;break;
    case DESK_WH_MULTIKEY: case DESK_WH_SETWINPOS:
        if(!value)return u32_fail(87);
        data=(const void *)value;bytes=ciuki_wh_u32(data);
        if(bytes<(command==DESK_WH_MULTIKEY?6u:25u) || bytes>CIUKI_WINHELP_MAX ||
           !ciuki_wh_find((const unsigned char *)data+(command==DESK_WH_MULTIKEY?5:24),0,
                         bytes-(command==DESK_WH_MULTIKEY?5:24)))return u32_fail(87);
        value=0;break;
    case DESK_WH_CONTEXTMENU: case DESK_WH_WM_HELP: {
        DWORD context;
        if(!control_context(owner,(const DWORD *)value,&context))return 0;
        if(command==DESK_WH_CONTEXTMENU) {
            HMENU menu=CreatePopupMenu();POINT point;UINT selected;
            if(!menu)return 0;
            AppendMenuA(menu,MF_STRING,1,"&What's This?");GetCursorPos(&point);
            selected=(UINT)TrackPopupMenu(menu,TPM_RETURNCMD|TPM_NONOTIFY|TPM_RIGHTBUTTON,point.x,point.y,0,owner,0);
            DestroyMenu(menu);if(selected!=1)return 1;
        }
        command=DESK_WH_CONTEXTPOPUP;value=context;break;
    }
    case DESK_WH_CONTEXT: case DESK_WH_CONTENTS: case DESK_WH_SETCONTENTS:
    case DESK_WH_QUIT: case DESK_WH_FORCEFILE: case DESK_WH_FINDER:
    case DESK_WH_HELPONHELP: case DESK_WH_CONTEXTPOPUP: case DESK_WH_SETPOPUP_POS:break;
    default:return u32_fail(120);
    }
    size_t total=CIUKI_WINHELP_HEADER+(name?ciuki_wh_length(name)+1:0)+bytes;
    if(total>CIUKI_WINHELP_MAX)return u32_fail(206);
    unsigned char *request=u32_alloc((UINT)total);
    if(!request)return u32_fail(8);
    total=ciuki_wh_encode(request,total,command,(uint32_t)value,name,data,bytes);
    if(!viewer) {
        exec_fn execute=(exec_fn)u32_kernel("WinExec");sleep_fn sleep=(sleep_fn)u32_kernel("Sleep");
        char launch[340];UINT n=w32_strlen(executable);
        launch[0]='"';w32_copy(launch+1,executable,n);launch[n+1]='"';w32_copy(launch+n+2," -x",4);
        if(!execute || !sleep || execute(launch,1)<32) { u32_text_free((char *)request);return 0; }
        for(UINT tries=0;tries<500 && !(viewer=FindWindowA("MS_WINHELP",0));tries++)sleep(10);
    }
    if(!viewer) { u32_text_free((char *)request);return u32_fail(1460); }
    COPYDATASTRUCT copy={CIUKI_WINHELP_MAGIC,(DWORD)total,request};uintptr_t answer=0;
    BOOL sent=SendMessageTimeoutA(viewer,WM_COPYDATA,(WPARAM)owner,(LPARAM)&copy,2,5000,&answer)!=0;
    u32_text_free((char *)request);
    return sent && answer!=0;
}
BOOL W32API WinHelpA(HWND h,const char *file,UINT command,uintptr_t data)
{
    U32_GUARD;
    const char *query=""; DWORD context=0; char multikey[161];
    /* HELP_TCARD only marks a training-card instance; the command is in the low bits. */
    if (command&DESK_WH_TCARD) command&=~(UINT)DESK_WH_TCARD;
    BOOL handled, delivered=wine_help(h,file,command,data,&handled);
    if(handled)return delivered;
    switch (command) {
    case DESK_WH_CONTEXT: case DESK_WH_CONTEXTPOPUP: context=(DWORD)data; break;
    case DESK_WH_QUIT: case DESK_WH_FORCEFILE: case DESK_WH_FINDER: break;          /* dwData ignored */
    case DESK_WH_CONTENTS: {                                                        /* also HELP_INDEX; dwData ignored */
        char path[161];
        if (!native_path(file,path)) return 0;
        if (contents_get(path,&context)) command=DESK_WH_CONTEXT;
        break;
    }
    case DESK_WH_SETCONTENTS: {                                                     /* also HELP_SETINDEX */
        char path[161];
        if (!native_path(file,path)) return 0;
        contents_set(path,(DWORD)data); return 1;
    }
    case DESK_WH_HELPONHELP: return help_on_help(h);
    case DESK_WH_KEY: case DESK_WH_PARTIALKEY: case DESK_WH_COMMAND:
        if (!data) return u32_fail(87);
        query=(const char *)data; break;
    case DESK_WH_MULTIKEY: {
        /* MULTIKEYHELP: DWORD mkSize, CHAR mkKeylist, CHAR szKeyphrase[] (Microsoft; Wine winhelp.c sizes it by mkSize). */
        const uint8_t *m=(const uint8_t *)data;
        if (!m) return u32_fail(87);
        DWORD size=(DWORD)m[0]|(DWORD)m[1]<<8|(DWORD)m[2]<<16|(DWORD)m[3]<<24;
        char table=(char)m[4];
        if (size<6 || !((table>='A' && table<='Z') || (table>='a' && table<='z'))) return u32_fail(87);
        UINT n=0; multikey[n++]=table;
        for (DWORD i=5;i<size && m[i];i++) { if (n+1>=sizeof(multikey)) return u32_fail(206); multikey[n++]=(char)m[i]; }
        multikey[n]=0; if (n==1) return u32_fail(87);
        query=multikey; break;
    }
    case DESK_WH_SETWINPOS: {
        /* Native legacy bridge has no placement payload. The Wine route
         * above sends every HELPWININFO field; never accept an ignored move. */
        const int *info=(const int *)data;
        if (!info || info[0]<(int)(6*sizeof(int))) return u32_fail(87);
        return u32_fail(120);
    }
    case DESK_WH_CONTEXTMENU: case DESK_WH_WM_HELP: {
        if (!control_context(h,(const DWORD *)data,&context)) return 0;
        if (command==DESK_WH_CONTEXTMENU) {
            /* "Displays the Help menu for the selected window, then ... the topic in a pop-up window." */
            HMENU menu=CreatePopupMenu(); if (!menu) return 0;
            AppendMenuA(menu,MF_STRING,1,"&What's This?");
            POINT at; GetCursorPos(&at);
            UINT chosen=(UINT)TrackPopupMenu(menu,TPM_RETURNCMD|TPM_NONOTIFY|TPM_RIGHTBUTTON,at.x,at.y,0,h,0);
            DestroyMenu(menu);
            if (chosen!=1) return 1;   /* the menu was dismissed: nothing to show, not an error */
        }
        command=DESK_WH_CONTEXTPOPUP; break;
    }
    case DESK_WH_SETPOPUP_POS:
        if (h && !caller(h)) return u32_fail(1400);
        popup_position=(DWORD)data; popup_position_set=1; return 1;
    default: return u32_fail(120);   /* HELP_TCARD_DATA / HELP_TCARD_OTHER_CALLER: no training cards */
    }
    return dispatch(h,1,file,command,context,query);
}
BOOL W32API WinHelpW(HWND h,const WCHAR *file,UINT command,uintptr_t data)
{
    U32_GUARD;
    char *name=u32_narrow(file),*query=0;
    if (file && !name) return 0;
    uintptr_t value=data; UINT plain=command&~(UINT)DESK_WH_TCARD;
    uint8_t *multikey=0,*position=0;
    if (plain==DESK_WH_KEY || plain==DESK_WH_PARTIALKEY || plain==DESK_WH_COMMAND) {
        query=u32_narrow((const WCHAR *)data); if (data && !query) { u32_text_free(name); return 0; }
        value=(uintptr_t)query;
    } else if (plain==DESK_WH_MULTIKEY && data) {
        /* MULTIKEYHELPW: DWORD mkSize, WCHAR mkKeylist, WCHAR szKeyphrase[]; converted to the ANSI layout. */
        const WCHAR *w=(const WCHAR *)((const uint8_t *)data+4);
        DWORD size=ciuki_wh_u32((const unsigned char *)data);UINT units=0;
        if(size<8 || size>CIUKI_WINHELP_MAX || (size&1)) { u32_text_free(name);return u32_fail(87); }
        while(units<(size-6)/2 && w[1+units])units++;
        if(units==(size-6)/2) { u32_text_free(name);return u32_fail(87); }
        query=u32_narrow(w+1); if (!query) { u32_text_free(name); return 0; }
        UINT n=w32_strlen(query); multikey=(uint8_t *)u32_alloc(n+6);
        if (!multikey) { u32_text_free(name); u32_text_free(query); return u32_fail(8); }
        size=n+6; ciuki_wh_put32(multikey,size);
        multikey[4]=w[0]<128 ? (uint8_t)w[0] : 0; w32_copy(multikey+5,query,n+1);
        value=(uintptr_t)multikey;
    } else if(plain==DESK_WH_SETWINPOS && data) {
        DWORD size=ciuki_wh_u32((const unsigned char *)data);UINT units=0;
        const WCHAR *member=(const WCHAR *)((const unsigned char *)data+24);
        if(size<26 || size>CIUKI_WINHELP_MAX || (size&1)) { u32_text_free(name);return u32_fail(87); }
        while(units<(size-24)/2 && member[units])units++;
        if(units==(size-24)/2) { u32_text_free(name);return u32_fail(87); }
        query=u32_narrow(member);if(!query){u32_text_free(name);return 0;}
        UINT n=w32_strlen(query);position=u32_alloc(25+n);
        if(!position){u32_text_free(name);u32_text_free(query);return u32_fail(8);}
        w32_copy(position,(const void *)data,24);ciuki_wh_put32(position,25+n);w32_copy(position+24,query,n+1);
        value=(uintptr_t)position;
    }
    BOOL ok=WinHelpA(h,name,command,value); u32_text_free(name); u32_text_free(query); u32_text_free(multikey);u32_text_free(position);return ok;
}
static void *wine_html(const char *entry,void *self)
{
    typedef void *(W32API *load_fn)(const char *);
    typedef void *(W32API *find_fn)(void *,const char *);
    typedef BOOL (W32API *free_fn)(void *);
    static void *module;
    load_fn load=(load_fn)u32_kernel("LoadLibraryA");
    find_fn find=(find_fn)u32_kernel("GetProcAddress");
    free_fn release=(free_fn)u32_kernel("FreeLibrary");
    if(!load || !find || !release)return 0;
    void *candidate=module?module:load("hhctrl.ocx");
    if(!candidate)return 0;
    void *function=find(candidate,entry);
    if(!function || function==self) { if(!module)release(candidate);return 0; }
    module=candidate;return function;
}
static LRESULT W32API proxy_proc(HWND h,UINT message,WPARAM wp,LPARAM lp)
{
    if (message==WM_CLOSE) { (void)dispatch(h,2,0,18,0,""); DestroyWindow(h); return 0; }
    if (message==WM_NCDESTROY && h==html_proxy) html_proxy=0;
    return DefWindowProcA(h,message,wp,lp);
}
/* The native viewer has no process-local USER handle. A hidden child proxy
 * supplies a real HWND for callers that close it. Window positioning and
 * embedded browser automation on that proxy are not implemented. */
HWND W32API CiukiHtmlHelpA(HWND h,const char *file,UINT command,uintptr_t data)
{
    U32_GUARD;
    typedef HWND (W32API *html_fn)(HWND,const char *,UINT,uintptr_t);
    html_fn real=(html_fn)wine_html("HtmlHelpA",(void *)CiukiHtmlHelpA);
    if(real)return real(h,file,command,data);
    const char *query=""; DWORD context=0;
    /* fx-bc-acc1 HP-5: the commands of Microsoft htmlhelp.h (Wine include/htmlhelp.h, dlls/hhctrl.ocx/hhctrl.c). */
    switch (command) {
    case DESK_HH_PRETRANSLATEMESSAGE: return 0;               /* called for every message: "not handled" */
    case DESK_HH_INITIALIZE:                                  /* dwData receives a cookie for HH_UNINITIALIZE */
        if (data) *(DWORD *)data=1;
        return 0;
    case DESK_HH_UNINITIALIZE: return 0;
    case DESK_HH_GET_WIN_HANDLE: return html_proxy && IsWindow(html_proxy) ? html_proxy : 0;
    case DESK_HH_GET_LAST_ERROR: {                            /* HH_LAST_ERROR: cbStruct, hr, description */
        struct { int cbStruct; int32_t hr; const WCHAR *description; } *e=(void *)data;
        if (!e || e->cbStruct<(int)sizeof(*e)) { u32_fail(87); return 0; }
        e->hr=0; e->description=0; return 0;
    }
    case DESK_HH_DISPLAY_TOPIC: case DESK_HH_SAFE_DISPLAY_TOPIC:
        command=DESK_HH_DISPLAY_TOPIC;
        query=(const char *)data;
        if (!query && file) for (const char *s=file;*s;s++) if (s[0]==':' && s[1]==':') { query=s+2; break; }
        if (!query) query="";
        break;
    case DESK_HH_DISPLAY_INDEX: query=data ? (const char *)data : ""; break;
    case DESK_HH_HELP_CONTEXT: context=(DWORD)data; break;
    case DESK_HH_KEYWORD_LOOKUP: case DESK_HH_ALINK_LOOKUP: {
        /* HH_AKLINK: cbStruct, fReserved, pszKeywords, pszUrl, pszMsgText, pszMsgTitle, pszWindow, fIndexOnFail.
         * One topic opens; none or several show the Index with the keyword. */
        struct { int cbStruct, fReserved; const char *keywords,*url,*message,*title,*window; int index_on_fail; } *link=(void *)data;
        if (!link || link->cbStruct<(int)sizeof(*link) || !link->keywords || !link->keywords[0]) { u32_fail(87); return 0; }
        query=link->keywords; break;
    }
    case DESK_HH_DISPLAY_TOC: case DESK_HH_DISPLAY_SEARCH: case DESK_HH_CLOSE_ALL: break;
    default: u32_fail(120); return 0;   /* window types, text pop-ups, information types: not provided */
    }
    if (!dispatch(h,2,file,command,context,query)) return 0;
    if (command==18) { if (html_proxy) DestroyWindow(html_proxy); html_proxy=0; return 0; }
    if (html_proxy && IsWindow(html_proxy)) return html_proxy;
    struct u32_window *w=caller(h);
    WNDCLASSA klass={.lpfnWndProc=proxy_proc,.lpszClassName="CiukiHtmlHelpProxy"};
    if (!u32_class(klass.lpszClassName,0) && !RegisterClassA(&klass)) return 0;
    html_proxy=CreateWindowExA(0,klass.lpszClassName,"CiukiOS Help",w ? WS_CHILD : WS_POPUP,0,0,1,1,w ? w->handle : 0,0,0,0);
    return html_proxy;
}
HWND W32API CiukiHtmlHelpW(HWND h,const WCHAR *file,UINT command,uintptr_t data)
{
    U32_GUARD;
    typedef HWND (W32API *html_fn)(HWND,const WCHAR *,UINT,uintptr_t);
    html_fn real=(html_fn)wine_html("HtmlHelpW",(void *)CiukiHtmlHelpW);
    if(real)return real(h,file,command,data);
    char *name=u32_narrow(file),*query=0; uintptr_t value=data;
    if (file && !name) return 0;
    if ((command==DESK_HH_DISPLAY_TOPIC || command==DESK_HH_SAFE_DISPLAY_TOPIC || command==DESK_HH_DISPLAY_INDEX) && data) {
        query=u32_narrow((const WCHAR *)data); if (!query) { u32_text_free(name); return 0; } value=(uintptr_t)query;
    }
    struct { int cbStruct, fReserved; const void *keywords,*url,*message,*title,*window; int index_on_fail; } link;
    if ((command==DESK_HH_KEYWORD_LOOKUP || command==DESK_HH_ALINK_LOOKUP) && data) {
        w32_copy(&link,(const void *)data,sizeof(link) <= (UINT)((const int *)data)[0] ? sizeof(link) : sizeof(int));
        if (link.cbStruct>=(int)sizeof(link) && link.keywords) {
            query=u32_narrow((const WCHAR *)link.keywords); if (!query) { u32_text_free(name); return 0; }
            link.keywords=query;
        }
        value=(uintptr_t)&link;
    }
    HWND result=CiukiHtmlHelpA(h,name,command,value); u32_text_free(name); u32_text_free(query); return result;
}
