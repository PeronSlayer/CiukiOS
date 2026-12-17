/* SPDX-License-Identifier: LGPL-2.1-or-later
 * HHCTRL hosted NetSurf child view. Wine owns the windows, CHM storage and
 * HTML Help UI; the native NetSurf process owns HTML/CSS/image layout.
 * Shared surfaces are painted through the normal child HWND's GDI clip.
 * No separate desktop browser window or proxy success handle is used. */
#include "protocol.h"
#include "help_bridge.h"
#include "hhctrl.h"
#include <stdio.h>
#include "urlmon.h"
#include "shlwapi.h"
struct help_browser {
    HHInfo *info;
    HWND window;
    int channel,store,pid,surface;
    void *pixels;
    struct ciuki_surface_info geometry;
    uint32_t serial,request,fetch_token;
    uint32_t fetch_expected,location_expected;
    size_t fetch_used;
    char fetch_url[CIUKI_HELP_URL_MAX];
    char location[CIUKI_HELP_URL_MAX];
    size_t location_used;
    uint32_t location_token;
    struct ciuki_message reply;
    BOOL replying;
    WCHAR *url;
    HCURSOR cursor;
    BOOL clipboard_open;
    struct ciuki_message outgoing[64];
    unsigned outgoing_head,outgoing_count;
};
static const WCHAR browser_class[]=L"CiukiHtmlHelpNetSurfView";
struct browser_create { struct help_browser *browser; BOOL transferred; };
static const WCHAR *proposed_type(const WCHAR *path)
{
    const WCHAR *extension=path?wcsrchr(path,'.'):NULL;
    static const struct { const WCHAR *extension,*mime; } types[]={
        {L".htm",L"text/html"},{L".html",L"text/html"},{L".css",L"text/css"},
        {L".js",L"application/javascript"},{L".png",L"image/png"},{L".gif",L"image/gif"},
        {L".jpg",L"image/jpeg"},{L".jpeg",L"image/jpeg"},{L".bmp",L"image/bmp"},
        {L".svg",L"image/svg+xml"},{L".webp",L"image/webp"},{L".txt",L"text/plain"}};
    for(unsigned i=0;extension && i<ARRAY_SIZE(types);i++)if(!wcsicmp(extension,types[i].extension))return types[i].mime;
    return NULL;
}
static uint32_t native_call(uint32_t op,uint32_t a,uint32_t b,uint32_t c)
{
#if defined(__i386__)
    uint32_t result;
    __asm__ volatile("pushl %%ebp; xorl %%ebp,%%ebp; int $0x80; popl %%ebp"
        : "=a"(result) : "a"(op),"b"(a),"c"(b),"d"(c),"S"(0),"D"(0) : "memory","cc");
    return result;
#else
    (void)op;(void)a;(void)b;(void)c;return (uint32_t)-38;
#endif
}
#define PTR(p) ((uint32_t)(uintptr_t)(p))
static int native_error(uint32_t value) { return value>=0xfffff001u; }
static void close_fd(int fd) { if (fd>=0) native_call(CIUKI_SYS_CLOSE,fd,0,0); }
static void unmap(void *p,uint32_t n) { if(p)native_call(CIUKI_SYS_MUNMAP,PTR(p),n,0); }
static int send_message(int fd,const struct ciuki_message *m)
{ return (int32_t)native_call(CIUKI_SYS_CHANNEL_SEND,fd,PTR(m),1); }
/* Match the existing 64-message channel queue. Never consume another child
 * request while its acknowledgement cannot be retained; no unbounded retry
 * allocation and no dropped RESULT under normal channel backpressure. */
static void flush_display(struct help_browser *b)
{
    while (b->outgoing_count) {
        int status=send_message(b->channel,&b->outgoing[b->outgoing_head]);
        if (status) {
            if (status!=-11 && status!=-4) PostMessageW(b->window,WM_CLOSE,0,0);
            return;
        }
        for (unsigned i=0;i<b->outgoing[b->outgoing_head].fd_count;i++)
            close_fd(b->outgoing[b->outgoing_head].fds[i]);
        b->outgoing_head=(b->outgoing_head+1)%ARRAY_SIZE(b->outgoing);
        b->outgoing_count--;
    }
}
static BOOL send_display(struct help_browser *b,const struct ciuki_message *message)
{
    flush_display(b);
    if (b->outgoing_count==ARRAY_SIZE(b->outgoing)) return FALSE;
    b->outgoing[(b->outgoing_head+b->outgoing_count)%ARRAY_SIZE(b->outgoing)]=*message;
    b->outgoing_count++;
    flush_display(b);
    return TRUE;
}
static HCURSOR browser_cursor(unsigned shape)
{
    const WCHAR *id=(const WCHAR *)IDC_ARROW;
    switch(shape) {
    case DESK_CURSOR_BUSY:id=(const WCHAR *)IDC_WAIT;break;
    case DESK_CURSOR_ARROW_BUSY:id=(const WCHAR *)IDC_APPSTARTING;break;
    case DESK_CURSOR_TEXT:id=(const WCHAR *)IDC_IBEAM;break;
    case DESK_CURSOR_FORBIDDEN:id=(const WCHAR *)IDC_NO;break;
    case DESK_CURSOR_RESIZE_EW:id=(const WCHAR *)IDC_SIZEWE;break;
    case DESK_CURSOR_RESIZE_NS:id=(const WCHAR *)IDC_SIZENS;break;
    case DESK_CURSOR_RESIZE_NWSE:id=(const WCHAR *)IDC_SIZENWSE;break;
    case DESK_CURSOR_RESIZE_NESW:id=(const WCHAR *)IDC_SIZENESW;break;
    case DESK_CURSOR_MOVE:id=(const WCHAR *)IDC_SIZEALL;break;
    case DESK_CURSOR_HAND:case DESK_CURSOR_OPEN_HAND:case DESK_CURSOR_CLOSED_HAND:id=(const WCHAR *)IDC_HAND;break;
    case DESK_CURSOR_HELP:id=(const WCHAR *)IDC_HELP;break;
    case DESK_CURSOR_CROSSHAIR:case DESK_CURSOR_PRECISION:id=(const WCHAR *)IDC_CROSS;break;
    }
    return LoadCursorW(NULL,id);
}
static void packet(struct help_browser *b,unsigned op,const void *payload,unsigned bytes,uint32_t request)
{
    struct ciuki_message m;
    desk_v3_message(&m,op,bytes,request,1,1);
    if(bytes)memcpy(m.data+16,payload,bytes);
    send_display(b,&m);
}
static void result(struct help_browser *b,const struct desk_packet *p,int status)
{ BYTE data[8];desk_put32(data,p->opcode);desk_put32(data+4,status);packet(b,DESK_V3_RESULT,data,8,p->request); }
static void drop_surface(struct help_browser *b)
{ unmap(b->pixels,b->geometry.allocation_bytes);b->pixels=NULL;close_fd(b->surface);b->surface=-1; }
/* Translate the child's existing G5 clipboard requests to the real USER
 * clipboard. The browser publishes eager Unicode text, not private storage. */
static void clipboard_request(struct help_browser *b,const struct desk_packet *packet,int attachment,
                              const struct ciuki_surface_info *source)
{
    const struct desk_clip_wire *request=&packet->clip;
    struct desk_clip_wire reply={0};
    struct ciuki_message message;
    int fd=-1;
    reply.serial=request->serial;reply.op=request->op;reply.kind=DESK_CLIP_REPLY;
    reply.format=request->format;reply.result=-5;
    switch(request->op) {
    case DESK_CLIP_OPEN:
        if(!b->clipboard_open && OpenClipboard(b->window)) { b->clipboard_open=TRUE;reply.result=0; }
        break;
    case DESK_CLIP_CLOSE:
        if(b->clipboard_open && CloseClipboard()) { b->clipboard_open=FALSE;reply.result=0; }
        break;
    case DESK_CLIP_EMPTY:
        if(b->clipboard_open && EmptyClipboard())reply.result=0;
        break;
    case DESK_CLIP_WATCH:
        /* A zero result byte explicitly declines asynchronous watching;
         * the toolkit then queries the actual sequence on every read. */
        reply.result=0;reply.bytes=0;break;
    case DESK_CLIP_QUERY: {
        BOOL temporary=!b->clipboard_open;
        UINT format=0;
        if(temporary && !OpenClipboard(b->window))break;
        while(reply.count<DESK_CLIP_LIST_MAX && (format=EnumClipboardFormats(format)))
            reply.formats[reply.count++]=format;
        HWND owner=GetClipboardOwner();
        reply.bytes=owner?DESK_CLIP_OWNER:0;
        if(owner==b->window)reply.bytes|=DESK_CLIP_MINE;
        reply.token=(uint32_t)(ULONG_PTR)owner;reply.result=0;
        if(temporary)CloseClipboard();
        break;
    }
    case DESK_CLIP_GET: {
        HANDLE handle;
        SIZE_T bytes;
        const void *text;
        if(!b->clipboard_open || !(handle=GetClipboardData(request->format)))break;
        bytes=GlobalSize(handle);
        if(!bytes || bytes>DESK_CLIP_ITEM_MAX || !(text=GlobalLock(handle)))break;
        uint32_t width,height;
        struct ciuki_surface_info geometry={sizeof(geometry)};
        desk_clip_dims(bytes,&width,&height);
        {
            uint32_t value=native_call(CIUKI_SYS_SURFACE_CREATE,width,height,CIUKI_SURFACE_XRGB8888);
            if(!native_error(value)) {
                fd=value;
                value=native_call(CIUKI_SYS_SURFACE_INFO,fd,PTR(&geometry),0);
                if(!native_error(value) && geometry.allocation_bytes>=bytes) {
                    value=native_call(CIUKI_SYS_SURFACE_MAP,fd,3,0);
                    if(!native_error(value)) {
                        memcpy((void *)(uintptr_t)value,text,bytes);
                        unmap((void *)(uintptr_t)value,geometry.allocation_bytes);
                        reply.bytes=bytes;reply.result=0;
                    }
                }
            }
        }
        GlobalUnlock(handle);break;
    }
    case DESK_CLIP_PUT: {
        uint32_t address;
        HGLOBAL handle;
        void *text;
        if(!b->clipboard_open || request->flags || !request->bytes ||
           request->bytes>DESK_CLIP_ITEM_MAX || attachment<0 || source->allocation_bytes<request->bytes)break;
        address=native_call(CIUKI_SYS_SURFACE_MAP,attachment,1,0);
        if(native_error(address))break;
        handle=GlobalAlloc(GMEM_MOVEABLE,request->bytes);
        text=handle?GlobalLock(handle):NULL;
        if(text) {
            memcpy(text,(void *)(uintptr_t)address,request->bytes);GlobalUnlock(handle);
            if(SetClipboardData(request->format,handle)) { handle=NULL;reply.result=0; }
        }
        if(handle)GlobalFree(handle);
        unmap((void *)(uintptr_t)address,source->allocation_bytes);break;
    }
    case DESK_CLIP_REGISTER: {
        WCHAR name[DESK_CLIP_NAME_MAX+1];
        int count=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,request->name,request->count,name,ARRAY_SIZE(name)-1);
        if(count>0) { name[count]=0;reply.format=RegisterClipboardFormatW(name);if(reply.format)reply.result=0; }
        break;
    }
    case DESK_CLIP_NAME: {
        WCHAR name[DESK_CLIP_NAME_MAX+1];
        int count=GetClipboardFormatNameW(request->format,name,ARRAY_SIZE(name));
        if(count>0) {
            count=WideCharToMultiByte(CP_UTF8,0,name,count,reply.name,DESK_CLIP_NAME_MAX,NULL,NULL);
            if(count>0) { reply.count=count;reply.result=0; }
        }
        break;
    }
    default:reply.result=-38;break;
    }
    reply.sequence=GetClipboardSequenceNumber();
    if(reply.result) { close_fd(fd);fd=-1;reply.bytes=0; }
    if(desk_clip_message(&message,3,0,&reply,fd) || !send_display(b,&message))close_fd(fd);
}
static void storage_request(struct help_browser *b)
{
    WCHAR *url=NULL,*mime=NULL;
    ChmPath path={0};
    IStream *stream=NULL;
    STATSTG stat;
    ULONG got;
    uint32_t address=0,bytes=0;
    int fd=-1;
    struct ciuki_surface_info geometry={sizeof(geometry)};
    unsigned char *memory=NULL;
    HRESULT status=E_FAIL;
    int units=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,b->fetch_url,-1,NULL,0);
    ciuki_help_message(&b->reply,CIUKI_HELP_BODY,b->fetch_token);
    if (!units || !(url=malloc((size_t)units*sizeof(WCHAR)))) goto done;
    MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,b->fetch_url,-1,url,units);
    if (_wcsnicmp(url,L"its:",4) && _wcsnicmp(url,L"ms-its:",7) && _wcsnicmp(url,L"mk:@MSITStore:",13)) goto done;
    /* URL fragments identify an HTML anchor, never a storage stream. */
    { WCHAR *end=wcspbrk(url,L"#?");if(end)*end=0; }
    UrlUnescapeW(url,NULL,NULL,URL_UNESCAPE_INPLACE|URL_UNESCAPE_AS_UTF8);
    SetChmPath(&path,b->info->pCHMInfo->szFile,url);
    stream=GetChmStream(b->info->pCHMInfo,b->info->pCHMInfo->szFile,&path);
    if (!stream || FAILED(IStream_Stat(stream,&stat,STATFLAG_NONAME)) || stat.cbSize.HighPart || stat.cbSize.LowPart>CIUKI_HELP_BODY_MAX) goto done;
    bytes=stat.cbSize.LowPart;
    if (bytes) {
        uint32_t descriptor=native_call(CIUKI_SYS_SURFACE_CREATE,1024,(bytes+4095)/4096,CIUKI_SURFACE_XRGB8888);
        if(native_error(descriptor))goto done;fd=(int)descriptor;
        if(native_error(native_call(CIUKI_SYS_SURFACE_INFO,fd,PTR(&geometry),0)))goto done;
        address=native_call(CIUKI_SYS_SURFACE_MAP,fd,3,0);
        if(native_error(address))goto done;memory=(void *)(uintptr_t)address;
        if(geometry.allocation_bytes<bytes || FAILED(IStream_Read(stream,memory,bytes,&got)) || got!=bytes)goto done;
    }
    status=FindMimeFromData(NULL,path.chm_index,memory,bytes<256?bytes:256,proposed_type(path.chm_index),0,&mime,0);
    if (FAILED(status)) { status=S_OK;mime=NULL; }
done:
    if (memory) unmap(memory,geometry.allocation_bytes);
    ciuki_wh_put32(b->reply.data+20,SUCCEEDED(status)?0:1);
    ciuki_wh_put32(b->reply.data+24,SUCCEEDED(status)?bytes:0);
    b->reply.length=28;
    if (mime) {
        int n=WideCharToMultiByte(CP_UTF8,0,mime,-1,(char *)b->reply.data+28,96,NULL,NULL);
        if(n>0)b->reply.length+=n;
    }
    if (b->reply.length==28) { static const char fallback[]="application/octet-stream";memcpy(b->reply.data+28,fallback,sizeof(fallback));b->reply.length+=sizeof(fallback); }
    if(SUCCEEDED(status) && bytes) { b->reply.fd_count=1;b->reply.fds[0]=fd;fd=-1; }
    close_fd(fd);CoTaskMemFree(mime);
    if(stream)IStream_Release(stream);
    free(path.chm_file);free(path.chm_index);free(url);
    b->replying=TRUE;
}
static void pump(struct help_browser *b)
{
    struct ciuki_message m;
    flush_display(b);
    for (unsigned turn=0;turn<64 && b->outgoing_count<ARRAY_SIZE(b->outgoing);turn++) {
        struct desk_packet p;
        struct ciuki_surface_info geometry={sizeof(geometry)};
        int fd=-1,got=(int32_t)native_call(CIUKI_SYS_CHANNEL_RECV,b->channel,PTR(&m),1);
        if(got!=1) {
            if (!got || (got!=-11 && got!=-4)) PostMessageW(b->window,WM_CLOSE,0,0);
            break;
        }
        if(ciuki_help_valid(&m)) {
            if(ciuki_help_fragment(&m,CIUKI_HELP_LOCATION,&b->location_token,&b->location_expected,&b->location_used,b->location)==1) {
                int length=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,b->location,-1,NULL,0);
                WCHAR *url=length?malloc((size_t)length*sizeof(WCHAR)):NULL;
                if(url){MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,b->location,-1,url,length);free(b->url);b->url=url;}
            }
            for(unsigned i=0;i<m.fd_count&&i<4;i++)close_fd(m.fds[i]);
            continue;
        }
        if(m.fd_count==1)fd=m.fds[0];
        if(fd>=0)native_call(CIUKI_SYS_SURFACE_INFO,fd,PTR(&geometry),0);
        /* DAMAGE and SCROLL bring no surface: they name pixels of the one shown. */
        if(!desk_parse(&m,1,fd>=0?&geometry:b->pixels?&b->geometry:NULL,&p)) { for(unsigned i=0;i<m.fd_count && i<4;i++)close_fd(m.fds[i]);continue; }
        if(p.opcode==DESK_V3_CLIPBOARD) {
            clipboard_request(b,&p,fd,&geometry);
        } else if(p.opcode==DESK_CREATE_WINDOW || p.opcode==DESK_V3_RESIZE) {
            uint32_t address=desk_surface_valid(&geometry) ? native_call(CIUKI_SYS_SURFACE_MAP,fd,1,0) : (uint32_t)-22;
            if(!native_error(address)) {
                drop_surface(b);b->pixels=(void *)(uintptr_t)address;b->geometry=geometry;
                result(b,&p,0);InvalidateRect(b->window,NULL,FALSE);
            } else result(b,&p,-12);
        } else if(p.opcode==DESK_DAMAGE || p.opcode==DESK_V3_PRESENT || p.opcode==DESK_SCROLL) {
            InvalidateRect(b->window,NULL,FALSE);
            if(p.request)result(b,&p,0);
        } else if(p.opcode==DESK_SET_CURSOR) {
            b->cursor=browser_cursor(p.flags);
            if(b->cursor)SetCursor(b->cursor);
            if(p.request)result(b,&p,b->cursor?0:-38);
        } else if(p.opcode==DESK_SET_TITLE) {
            if(p.request)result(b,&p,0);
        } else if(p.opcode==DESK_CLOSE) {
            if(p.request)result(b,&p,0);
            PostMessageW(b->window,WM_CLOSE,0,0);
        } else if(p.request)result(b,&p,-38);
        for(unsigned i=0;i<m.fd_count && i<4;i++)close_fd(m.fds[i]);
    }
    if(b->replying && !send_message(b->store,&b->reply)) {
        if(b->reply.fd_count)close_fd(b->reply.fds[0]);b->replying=FALSE;
    }
    if(!b->replying) for(unsigned turn=0;turn<16;turn++) {
        int got=(int32_t)native_call(CIUKI_SYS_CHANNEL_RECV,b->store,PTR(&m),1);
        if(got!=1)break;
        int complete=ciuki_help_fragment(&m,CIUKI_HELP_FETCH,&b->fetch_token,&b->fetch_expected,&b->fetch_used,b->fetch_url);
        for(unsigned i=0;i<m.fd_count && i<4;i++)close_fd(m.fds[i]);
        if(complete==1) { storage_request(b);break; }
    }
}
static BOOL send_text(struct help_browser *b,unsigned operation,const WCHAR *text)
{
    char utf8[CIUKI_HELP_URL_MAX];
    int total=WideCharToMultiByte(CP_UTF8,0,text,-1,utf8,sizeof(utf8),NULL,NULL);
    uint32_t token=++b->request;if(!token)token=++b->request;
    if(total<=0)return FALSE;
    flush_display(b);
    if(((unsigned)total+235)/236>ARRAY_SIZE(b->outgoing)-b->outgoing_count)return FALSE;
    for(unsigned offset=0;offset<(unsigned)total;) {
        struct ciuki_message m;
        unsigned n=total-offset;if(n>236)n=236;
        ciuki_help_message(&m,operation,token);ciuki_wh_put32(m.data+12,total);ciuki_wh_put32(m.data+16,offset);
        memcpy(m.data+20,utf8+offset,n);m.length+=n;
        if(!send_display(b,&m))return FALSE;
        offset+=n;
    }
    return TRUE;
}
BOOL HH_BrowserNavigate(HHInfo *info,const WCHAR *url)
{
    struct help_browser *b=(void *)GetWindowLongPtrW(info->web_browser->hosted,0);
    WCHAR *copy;
    if(!b || !(copy=wcsdup(url)))return FALSE;
    if(!send_text(b,CIUKI_HELP_NAVIGATE,url)) { free(copy);return FALSE; }
    free(b->url);b->url=copy;return TRUE;
}
BSTR HH_BrowserURL(HHInfo *info)
{
    struct help_browser *b=(void *)GetWindowLongPtrW(info->web_browser->hosted,0);
    return SysAllocString(b&&b->url?b->url:L"");
}
void HH_BrowserAction(WebBrowserContainer *container,DWORD action)
{
    struct help_browser *b=(void *)GetWindowLongPtrW(container->hosted,0);
    struct ciuki_message m;
    if(!b)return;
    if(action==WB_GOHOME || action==WB_SEARCH) {
        NavigateToChm(b->info,b->info->pCHMInfo->szFile,b->info->WinType.pszHome ? b->info->WinType.pszHome : b->info->WinType.pszFile);return;
    }
    ciuki_help_message(&m,CIUKI_HELP_ACTION,++b->request);
    ciuki_wh_put32(m.data+20,action);m.length=24;send_display(b,&m);
}
static LRESULT CALLBACK browser_proc(HWND window,UINT message,WPARAM wp,LPARAM lp)
{
    struct help_browser *b=(void *)GetWindowLongPtrW(window,0);
    if(message==WM_NCCREATE) { struct browser_create *create=((CREATESTRUCTW *)lp)->lpCreateParams;b=create->browser;create->transferred=TRUE;b->window=window;SetWindowLongPtrW(window,0,(LONG_PTR)b);return TRUE; }
    if(!b)return DefWindowProcW(window,message,wp,lp);
    switch(message) {
    case WM_TIMER:pump(b);return 0;
    case WM_SETCURSOR:
        if (LOWORD(lp)==HTCLIENT && b->cursor) { SetCursor(b->cursor);return TRUE; }
        break;
    case WM_SIZE: {
        BYTE payload[32]={0};
        if(!LOWORD(lp)||!HIWORD(lp))return 0;
        desk_put32(payload,LOWORD(lp));desk_put32(payload+4,HIWORD(lp));desk_put32(payload+8,1);desk_put32(payload+12,++b->serial);
        packet(b,DESK_CONFIGURE,payload,sizeof(payload),0);return 0;
    }
    case WM_PAINT: {
        PAINTSTRUCT paint;HDC dc=BeginPaint(window,&paint);
        if(b->pixels) {
            BITMAPINFO bitmap={0};RECT rect;
            bitmap.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);bitmap.bmiHeader.biWidth=b->geometry.stride/4;
            bitmap.bmiHeader.biHeight=-(LONG)b->geometry.height;bitmap.bmiHeader.biPlanes=1;bitmap.bmiHeader.biBitCount=32;
            GetClientRect(window,&rect);
            StretchDIBits(dc,0,0,rect.right,rect.bottom,0,0,b->geometry.width,b->geometry.height,b->pixels,&bitmap,DIB_RGB_COLORS,SRCCOPY);
        }
        EndPaint(window,&paint);return 0;
    }
    case WM_SETFOCUS: case WM_KILLFOCUS: {
        BYTE payload[8]={0};desk_put32(payload,message==WM_SETFOCUS);desk_put32(payload+4,message==WM_SETFOCUS);
        packet(b,DESK_V3_ACTIVATE,payload,sizeof(payload),0);return 0;
    }
    case WM_MOUSEMOVE: case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_RBUTTONDOWN: case WM_RBUTTONUP:
    case WM_MOUSEWHEEL: case WM_KEYDOWN: case WM_KEYUP: case WM_CHAR: {
        BYTE payload[40]={0};unsigned op=DESK_KEY,type=CIUKI_INPUT_KEY,code=0,value=0,value2=0;
        if(message==WM_MOUSEMOVE) { op=DESK_MOTION;type=CIUKI_INPUT_MOTION;value=(short)LOWORD(lp);value2=(short)HIWORD(lp); }
        else if(message==WM_CHAR) { type=CIUKI_INPUT_TEXT;code=wp; }
        else if(message==WM_MOUSEWHEEL) { op=DESK_MOTION;type=CIUKI_INPUT_WHEEL;value=(short)HIWORD(wp)/120; }
        else if(message==WM_KEYDOWN||message==WM_KEYUP) { code=((unsigned)lp>>16)&255;if(lp&(1u<<24))code|=0x100;value=message==WM_KEYDOWN; }
        else { op=DESK_BUTTON;type=CIUKI_INPUT_BUTTON;code=(message==WM_RBUTTONDOWN||message==WM_RBUTTONUP)?2:1;value=message==WM_LBUTTONDOWN||message==WM_RBUTTONDOWN;if(value){SetFocus(window);SetCapture(window);}else ReleaseCapture(); }
        desk_put32(payload,++b->serial);desk_put32(payload+8,1);desk_put32(payload+12,type);
        desk_put32(payload+24,code);desk_put32(payload+28,value);desk_put32(payload+32,value2);
        packet(b,op,payload,sizeof(payload),0);return 0;
    }
    case WM_NCDESTROY:
        KillTimer(window,1);drop_surface(b);close_fd(b->channel);close_fd(b->store);
        if(b->clipboard_open)CloseClipboard();
        for(unsigned i=0;i<b->outgoing_count;i++) {
            struct ciuki_message *m=&b->outgoing[(b->outgoing_head+i)%ARRAY_SIZE(b->outgoing)];
            for(unsigned j=0;j<m->fd_count;j++)close_fd(m->fds[j]);
        }
        if(b->replying&&b->reply.fd_count)close_fd(b->reply.fds[0]);
        if(b->pid>0){int status;native_call(CIUKI_SYS_KILL,b->pid,15,0);native_call(CIUKI_SYS_WAITPID,b->pid,PTR(&status),0);}
        SetWindowLongPtrW(window,0,0);free(b->url);free(b);return 0;
    }
    return DefWindowProcW(window,message,wp,lp);
}
HWND HH_BrowserCreate(HHInfo *info,HWND parent)
{
    struct help_browser *b=calloc(1,sizeof(*b));
    int channels[2]={-1,-1},stores[2]={-1,-1};
    char dimensions[48];RECT rect;
    const char *argv[]={"netsurf",dimensions,"--channel-fd=3","--help-store-fd=4","-f","ciuki","about:blank",NULL};
    const char *environment[]={NULL};
    struct ciuki_spawn_fd fds[2];
    struct ciuki_spawn_args spawn={0};
    WNDCLASSW klass={0};
    HWND window;
    struct browser_create create={0};
    if(!b)return NULL;
    b->surface=-1;b->channel=b->store=b->pid=-1;b->info=info;
    if(native_error(native_call(CIUKI_SYS_CHANNEL_PAIR,PTR(channels),0,0)) || native_error(native_call(CIUKI_SYS_CHANNEL_PAIR,PTR(stores),0,0)))goto fail;
    GetClientRect(parent,&rect);
    snprintf(dimensions,sizeof(dimensions),"--help-view=%u,%u",max(1,min(1024,rect.right)),max(1,min(768,rect.bottom)));
    fds[0]=(struct ciuki_spawn_fd){channels[1],3};fds[1]=(struct ciuki_spawn_fd){stores[1],4};
    spawn.size=sizeof(spawn);spawn.path=PTR("/Programs/netsurf");spawn.argv=PTR(argv);spawn.envp=PTR(environment);
    spawn.fd_list=PTR(fds);spawn.fd_count=2;
    b->pid=(int32_t)native_call(CIUKI_SYS_SPAWN,PTR(&spawn),0,0);
    if(b->pid<=0)goto fail;
    b->channel=channels[0];b->store=stores[0];
    klass.lpfnWndProc=browser_proc;klass.cbWndExtra=sizeof(void *);klass.hInstance=hhctrl_hinstance;klass.lpszClassName=browser_class;
    if(!RegisterClassW(&klass)&&GetLastError()!=ERROR_CLASS_ALREADY_EXISTS)goto fail;
    create.browser=b;
    window=CreateWindowExW(0,browser_class,L"",WS_CHILD|WS_VISIBLE|WS_TABSTOP,0,0,rect.right,rect.bottom,parent,NULL,hhctrl_hinstance,&create);
    if(!window && !create.transferred)goto fail;
    close_fd(channels[1]);close_fd(stores[1]);
    if(!window)return NULL; /* WM_NCDESTROY owned b after successful NCCREATE. */
    if(!SetTimer(window,1,16,NULL)) { DestroyWindow(window);return NULL; }
    return window;
fail:
    for(unsigned i=0;i<2;i++){close_fd(channels[i]);close_fd(stores[i]);}
    if(b->pid>0){int status;native_call(CIUKI_SYS_KILL,b->pid,15,0);native_call(CIUKI_SYS_WAITPID,b->pid,PTR(&status),0);}
    free(b);return NULL;
}
