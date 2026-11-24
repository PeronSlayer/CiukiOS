/* Real MPR entry points over the production router. Device syscall alone is
 * substituted; both sides of the control record execute. SPDX-License-Identifier: MIT */
#define main earlier_provider_fixture
#include "network_provider_test.c"
#undef main
#undef CLOCKS_PER_SEC
#undef WIFEXITED
#undef WEXITSTATUS
#undef WIFSIGNALED
#undef WTERMSIG
#include "../../../sdk/win32/mpr/internal.h"
extern DWORD mpr_test_error(int);
static struct np_router *router;
static struct np_identity identity={1000,5};
static unsigned heaps,dialogs;
static DWORD last;
HANDLE W32API GetProcessHeap(void) { return (HANDLE)(uintptr_t)1; }
void *W32API HeapAlloc(HANDLE h,DWORD flags,DWORD n) { (void)h;assert(flags==8);void *p=calloc(1,n);if(p)heaps++;return p; }
BOOL W32API HeapFree(HANDLE h,DWORD flags,void *p) { (void)h;(void)flags;if(p)heaps--;free(p);return 1; }
void W32API Sleep(DWORD n) { (void)n; }
void W32API SetLastError(DWORD e) { last=e; }
DWORD W32API GetLastError(void) { return last; }
void w32_diag(const char *a,const char *b,const char *c) { (void)a;(void)b;(void)c; }
/* round 4: the spooler's Capture Printer Port entry points (gdi32), as MPR
 * binds them with LoadLibraryA/GetProcAddress. */
static char captured_to[3][1040];
static BOOL W32API fake_capture(const char *local,const char *remote)
{ unsigned p=(unsigned)(local[3]-'1');assert(p<3);if(remote)strcpy(captured_to[p],remote);else captured_to[p][0]=0;return 1; }
static BOOL W32API fake_captured(const char *local,char *remote,DWORD capacity)
{ unsigned p=(unsigned)(local[3]-'1');assert(p<3);if(!captured_to[p][0]) { last=2250;return 0; }assert(strlen(captured_to[p])<capacity);strcpy(remote,captured_to[p]);return 1; }
HANDLE W32API LoadLibraryA(const char *name) { assert(!strcmp(name,"gdi32.dll"));return (HANDLE)(uintptr_t)9; }
void *W32API GetProcAddress(HANDLE h,const char *name)
{ assert(h==(HANDLE)(uintptr_t)9);return !strcmp(name,"CiukiCapturePrinterPortA")?(void *)fake_capture:!strcmp(name,"CiukiPrinterPortCaptureA")?(void *)fake_captured:0; }
DWORD mpr_dialog(HWND h,BOOL disconnect,const NETRESOURCEA *r,DWORD flags)
{ (void)disconnect;(void)r;(void)flags;assert(h==(HWND)(uintptr_t)7||!h);dialogs++;return ~0u; }
DWORD mpr_restore_dialog(HWND h,const NETRESOURCEA *r,DWORD flags,const char *user)
{ assert(!strcmp(user,"WORKGROUP\\owner"));return mpr_dialog(h,0,r,flags); }
DWORD mpr_password_dialog(HWND h,const NETRESOURCEA *r,DWORD flags,const char *user)
{ (void)user;mpr_dialog(h,0,r,flags);return 1223; }
DWORD mpr_control(struct ciuki_network_mapping *q)
{
    struct np_mapping m={.letter=q->letter,.flags=q->flags};bool connected=false;
    memcpy(m.target,q->target,sizeof(m.target));memcpy(m.user,q->user,sizeof(m.user));memcpy(m.domain,q->domain,sizeof(m.domain));
    int e;
    switch(q->operation) {
    case CIUKI_NETWORK_MAP:e=np_map(router,identity,&m,q->password);break;
    case CIUKI_NETWORK_RECONNECT:e=np_reconnect_ex(router,identity,q->letter,q->password,q->flags&CIUKI_NETWORK_SAVE_PASSWORD);break;
    case CIUKI_NETWORK_DISCONNECT:e=q->letter?np_disconnect(router,identity,q->letter,q->flags):np_cancel_name(router,identity,q->target,q->flags);break;
    case CIUKI_NETWORK_ENUM:e=np_query_resource(router,identity,q->index,&m,&connected);break;
    case CIUKI_NETWORK_BROWSE:
        assert(!strcmp(q->target,"\\\\server"));
        if(q->index>=40) { e=-ENOENT;break; }
        snprintf(q->target,sizeof(q->target),"\\\\server\\Share%u",q->index);q->flags=q->index==39?CIUKI_NETWORK_PRINT:0;return 0;
    case CIUKI_NETWORK_CACHE_SET:e=np_cache_set(router,identity,q->target,q->index,q->user,q->domain,q->password);break;
    case CIUKI_NETWORK_CACHE_REMOVE:e=np_cache_forget(router,identity,q->target,q->index);break;
    default:abort();
    }
    if(!e&&q->operation==CIUKI_NETWORK_ENUM) {
        q->letter=m.letter;q->flags=m.flags;q->connected=connected;strcpy(q->target,m.target);strcpy(q->user,m.user);strcpy(q->domain,m.domain);
    }memset(q->password,0,sizeof(q->password));return mpr_test_error(e);
}
/* fx-bc-nw3: the password-list reads keep the password field. */
DWORD mpr_cache_get(struct ciuki_network_mapping *q)
{
    assert(q->version==CIUKI_NETWORK_VERSION&&q->size==sizeof(*q));int e;
    if(q->operation==CIUKI_NETWORK_CACHE_GET) { char secret[128];e=np_cache_get(router,identity,q->target,q->index,secret);if(!e)memcpy(q->password,secret,128); }
    else {
        assert(q->operation==CIUKI_NETWORK_CACHE_ENUM);struct np_cached c;e=np_cache_query(router,identity,q->index,q->letter,&c);
        if(!e) { strcpy(q->target,c.resource);strcpy(q->user,c.user);memcpy(q->password,c.password,128);q->index=c.type; }
    }
    return mpr_test_error(e);
}
static unsigned enumerated;
static BOOL W32API enumerate(PASSWORD_CACHE_ENTRY *e,DWORD param)
{ assert(param==77);assert(e->cbResource==9&&!memcmp(e->abResource,"GAME:ROOM",9)&&e->cbPassword==2&&!memcmp(e->abResource+9,"pw",2)&&e->nType==2);enumerated++;return 1; }
/* fx-bc-nw4: the redirector's own password-list entry for a share root. */
static bool share_listed(const char *root)
{
    for(unsigned i=0;i<NP_CACHE;i++)
        if(router->cache[i]&&router->cache[i]->type==NP_CACHE_NETWORK&&!strcmp(router->cache[i]->resource,root))return true;
    return false;
}
static void wide(const char *s,WCHAR *out) { while(*s)*out++=(uint8_t)*s++;*out=0; }
/* fx-inst-sysfacts: advapi32's logged-on user for WNetGetUser. */
BOOL W32API GetUserNameA(char *out,DWORD *n) { if(*n<6) { *n=6;last=122;return 0; }strcpy(out,"Ciuki");*n=6;return 1; }
BOOL W32API GetUserNameW(WCHAR *out,DWORD *n) { if(*n<6) { *n=6;last=122;return 0; }wide("Ciuki",out);*n=6;return 1; }
static size_t wlen(const WCHAR *s) { size_t n=0;while(s[n])n++;return n; }
/* fx-inst-sysfacts: the Windows 98 SE entry points Inno Setup and the
 * other installers import (WNetGetUniversalNameA/W, provider queries,
 * WNetUseConnection, WNetClearConnections), against a mapped drive Z:. */
static void surface(void)
{
    NETRESOURCEA r={.dwType=1,.lpLocalName="Z:",.lpRemoteName="\\\\server\\share"};
    char access[64];DWORD size=2,result=7;
    assert(WNetUseConnectionA(0,&r,"secret","WORKGROUP\\owner",0,access,&size,&result)==234&&size==3);
    assert(WNetCancelConnection2A("Z:",0,1)==2250);size=sizeof(access); /* nothing connected */
    assert(!WNetUseConnectionA(0,&r,"secret","WORKGROUP\\owner",0,access,&size,&result)&&!strcmp(access,"Z:")&&result==CONNECT_LOCALDRIVE);
    union { uint8_t raw[512];UNIVERSAL_NAME_INFOA u;REMOTE_NAME_INFOA rn;UNIVERSAL_NAME_INFOW uw;REMOTE_NAME_INFOW rw; } b;
    size=sizeof(b);
    assert(!WNetGetUniversalNameA("Z:\\games\\setup.exe",UNIVERSAL_NAME_INFO_LEVEL,&b,&size));
    assert(!strcmp(b.u.lpUniversalName,"\\\\server\\share\\games\\setup.exe"));
    assert((uint8_t *)b.u.lpUniversalName==b.raw+sizeof(b.u));
    size=sizeof(b);assert(!WNetGetUniversalNameA("z:games",REMOTE_NAME_INFO_LEVEL,&b,&size));
    assert(!strcmp(b.rn.lpUniversalName,"\\\\server\\share\\games")&&!strcmp(b.rn.lpConnectionName,"\\\\server\\share")&&
           !strcmp(b.rn.lpRemainingPath,"\\games"));
    size=sizeof(b);assert(!WNetGetUniversalNameA("Z:",UNIVERSAL_NAME_INFO_LEVEL,&b,&size)&&!strcmp(b.u.lpUniversalName,"\\\\server\\share"));
    size=8;assert(WNetGetUniversalNameA("Z:\\a",UNIVERSAL_NAME_INFO_LEVEL,&b,&size)==234&&size==sizeof(b.u)+strlen("\\\\server\\share\\a")+1);
    assert(GetLastError()==234);
    size=sizeof(b);assert(WNetGetUniversalNameA("C:\\WINDOWS",UNIVERSAL_NAME_INFO_LEVEL,&b,&size)==2250);
    size=sizeof(b);assert(WNetGetUniversalNameA("\\\\server\\share",UNIVERSAL_NAME_INFO_LEVEL,&b,&size)==1200);
    size=sizeof(b);assert(WNetGetUniversalNameA("Z:\\a",3,&b,&size)==87);
    WCHAR path[32];wide("Z:\\dir",path);size=sizeof(b);
    assert(!WNetGetUniversalNameW(path,REMOTE_NAME_INFO_LEVEL,&b,&size));
    assert(wlen(b.rw.lpUniversalName)==strlen("\\\\server\\share\\dir")&&b.rw.lpRemainingPath[0]=='\\'&&b.rw.lpRemainingPath[1]=='d');
    char name[64];size=4;assert(WNetGetProviderNameA(WNNC_NET_LANMAN,name,&size)==234&&size==26);
    assert(!WNetGetProviderNameA(WNNC_NET_LANMAN,name,&size)&&!strcmp(name,"Microsoft Windows Network"));
    assert(WNetGetProviderNameA(0x00010000,name,&size)==1222);
    NETINFOSTRUCT info={.cbStructure=sizeof(info)};
    assert(!WNetGetNetworkInformationA("Microsoft Windows Network",&info)&&info.wNetType==2&&info.cbStructure==sizeof(info));
    assert(WNetGetNetworkInformationA("Novell NetWare",&info)==1204);
    size=sizeof(name);assert(!WNetGetUserA(0,name,&size)&&!strcmp(name,"Ciuki"));
    assert(!WNetClearConnections(0));char remote[64];size=sizeof(remote);assert(WNetGetConnectionA("Z:",remote,&size)==2250);
    assert(WNetGetResourceParentA(0,0,0)==50);
}
int main(void)
{
    struct backend b={.occupied=7};struct np_router core;np_init(&core,(struct np_host){&b,occupied,save_provider,0});router=&core;
    assert(!np_register(router,&ops,&b));
    NETRESOURCEA r={.dwType=1,.lpLocalName="Z:",.lpRemoteName="\\\\server\\share"};
    assert(!WNetAddConnection2A(&r,"secret","WORKGROUP\\owner",CONNECT_UPDATE_PROFILE));assert(b.count==1);
    char remote[1040];DWORD count=1;assert(WNetGetConnectionA("z:",remote,&count)==234&&count==15);
    count=sizeof(remote);assert(!WNetGetConnectionA("Z:",remote,&count)&&!strcmp(remote,r.lpRemoteName));
    assert(!WNetAddConnection2A(&r,"secret","WORKGROUP\\owner",1));
    NETRESOURCEA default_user={.dwType=1,.lpLocalName="Y:",.lpRemoteName="\\\\server\\share"};
    assert(!WNetAddConnection2A(&default_user,0,0,0));assert(!WNetCancelConnection2A("Y:",0,0));
    HANDLE enum_;assert(!WNetOpenEnumA(RESOURCE_CONNECTED,1,0,0,&enum_));
    unsigned char buffer[4096];DWORD bytes=1;count=~0u;
    assert(WNetEnumResourceA(enum_,&count,buffer,&bytes)==234&&!count&&bytes>sizeof(NETRESOURCEA));
    bytes=sizeof(buffer);count=~0u;assert(!WNetEnumResourceA(enum_,&count,buffer,&bytes)&&count==1);
    NETRESOURCEA *row=(void *)buffer;assert(!strcmp(row->lpLocalName,"Z:")&&!strcmp(row->lpRemoteName,r.lpRemoteName));
    assert(row->lpRemoteName>=(char *)buffer&&row->lpRemoteName<(char *)buffer+bytes);
    count=1;bytes=sizeof(buffer);assert(WNetEnumResourceA(enum_,&count,buffer,&bytes)==259&&!count);
    HANDLE stale=enum_;assert(!WNetCloseEnum(enum_)&&WNetCloseEnum(stale)==6);
    struct np_info info;int fd=np_open(router,identity,"Z:\\file",0,&info);assert(fd>0);
    assert(WNetCancelConnection2A("Z:",0,0)==2401);
    assert(!WNetCancelConnection2A("Z:",0,1));assert(np_handle_check(router,identity,fd)==-ENOTCONN);assert(!np_close(router,identity,fd));
    count=sizeof(remote);assert(WNetGetConnectionA("Z:",remote,&count)==1201);
    assert(!WNetOpenEnumA(RESOURCE_REMEMBERED,1,0,0,&enum_));count=1;bytes=sizeof(buffer);
    assert(!WNetEnumResourceA(enum_,&count,buffer,&bytes)&&count==1);assert(!WNetCloseEnum(enum_));
    WCHAR restore_drive[4];wide("Z:",restore_drive);
    b.require_password=1;
    assert(WNetRestoreConnectionW(0,restore_drive)==1223&&dialogs==1);dialogs=0;b.require_password=0;
    assert(WNetRestoreConnectionA(0,"Q:")==2250);
    assert(WNetRestoreConnectionA(0,"Z")==1200);
    /* fx-bc-nw4: the password box's "Save this password" on the reconnect
     * of a remembered drive keeps the accepted password in the list. */
    assert(!share_listed("\\\\SERVER\\SHARE"));
    assert(mpr_add_connection(&r,"secret","WORKGROUP\\owner",CONNECT_INTERACTIVE,1)==87);
    assert(!mpr_add_connection(&r,"secret","WORKGROUP\\owner",1,1)&&share_listed("\\\\SERVER\\SHARE"));
    assert(!WNetRestoreConnectionW(0,restore_drive));
    DWORD extended=9;WCHAR error_text[1]={7},provider_text[1]={8};
    assert(!WNetGetLastErrorW(&extended,error_text,1,provider_text,1)&&!extended&&!error_text[0]&&!provider_text[0]);
    assert(WNetGetLastErrorW(0,error_text,1,provider_text,1)==487);
    assert(WNetGetLastErrorA(&extended,0,1,0,0)==487);
    r.lpLocalName=0;assert(!WNetAddConnection2A(&r,"secret","WORKGROUP\\owner",1));assert(b.count==1);
    assert(!WNetOpenEnumA(RESOURCE_CONNECTED,1,0,0,&enum_));count=~0u;bytes=sizeof(buffer);
    assert(!WNetEnumResourceA(enum_,&count,buffer,&bytes)&&count==2);assert(!WNetCloseEnum(enum_));
    assert(!WNetCancelConnection2A(r.lpRemoteName,1,0));count=sizeof(remote);assert(!WNetGetConnectionA("Z:",remote,&count));
    /* Old enumeration tokens cannot be resurrected after slot reuse. */
    assert(!WNetOpenEnumA(1,1,0,0,&enum_)&&enum_!=stale);count=1;bytes=sizeof(buffer);
    assert(WNetEnumResourceA(stale,&count,buffer,&bytes)==6);assert(!WNetCloseEnum(enum_));
    WCHAR local[4],target[40];wide("Z:",local);count=40;
    assert(!WNetGetConnectionW(local,target,&count)&&target[0]=='\\'&&count==15);
    assert(!WNetOpenEnumW(1,1,0,0,&enum_));bytes=sizeof(buffer);count=1;
    assert(!WNetEnumResourceW(enum_,&count,buffer,&bytes)&&count==1);NETRESOURCEW *w=(void *)buffer;
    assert(w->lpLocalName[0]=='Z'&&w->lpRemoteName[0]=='\\');assert(!WNetCloseEnum(enum_));
    assert(!WNetOpenEnumA(2,0,0,0,&enum_));bytes=sizeof(buffer);count=1;
    assert(!WNetEnumResourceA(enum_,&count,buffer,&bytes)&&count==1&&row->dwDisplayType==6);assert(!WNetCloseEnum(enum_));
    NETRESOURCEA server_resource={.lpRemoteName="\\\\server"};
    assert(!WNetOpenEnumA(2,1,0,&server_resource,&enum_));unsigned resources=0;
    for(;;) { count=~0u;bytes=sizeof(buffer);DWORD e=WNetEnumResourceA(enum_,&count,buffer,&bytes);
        if(e==259)break;assert(!e&&count);resources+=count; }
    assert(resources==39);assert(!WNetCloseEnum(enum_));
    assert(WNetConnectionDialog((HWND)(uintptr_t)7,1)==~0u&&dialogs==1);
    assert(WNetConnectionDialog(0,3)==87&&dialogs==1);
    NETRESOURCEW interactive={.dwType=1,.lpLocalName=local,.lpRemoteName=target};
    /* fx-bc-nw3: CONNECT_INTERACTIVE connects first and prompts only when
     * the server refuses; CONNECT_PROMPT always offers the dialog. */
    assert(WNetAddConnection3W((HWND)(uintptr_t)7,&interactive,0,0,CONNECT_INTERACTIVE)==85&&dialogs==1); /* Z: is assigned: no prompt */
    assert(!WNetCancelConnection2W(local,1,0)&&!b.count);
    assert(WNetAddConnection3W((HWND)(uintptr_t)7,&interactive,0,0,CONNECT_INTERACTIVE|CONNECT_PROMPT)==1223&&dialogs==2);
    b.require_password=1;
    NETRESOURCEA refused={.dwType=1,.lpRemoteName="\\\\server\\share7"};
    assert(WNetAddConnection3A((HWND)(uintptr_t)7,&refused,0,0,CONNECT_INTERACTIVE)==1223&&dialogs==3);
    b.require_password=0;
    /* Windows 9x password cache API (Wine pwcache.c semantics). */
    assert(!WNetCachePassword("GAME:ROOM",9,"pw",2,2,0));
    char pw[8];unsigned short n=sizeof(pw);assert(!WNetGetCachedPassword("GAME:ROOM",9,pw,&n,2)&&n==2&&!memcmp(pw,"pw",2));
    n=1;assert(WNetGetCachedPassword("GAME:ROOM",9,pw,&n,2)==234);
    n=sizeof(pw);assert(WNetGetCachedPassword("GAME:ROOM",9,pw,&n,3)==1223);
    assert(!WNetEnumCachedPasswords("GAME",4,2,enumerate,77)&&enumerated==1);
    assert(!WNetEnumCachedPasswords("OTHER",5,2,enumerate,77)&&enumerated==1);
    assert(!WNetRemoveCachedPassword("GAME:ROOM",9,2));n=sizeof(pw);assert(WNetGetCachedPassword("GAME:ROOM",9,pw,&n,2)==1223);
    assert(WNetCachePassword("A\0B",3,"pw",2,2,0)==87);
    /* A new map from the dialog with the box cleared keeps nothing; ticked, it does. */
    NETRESOURCEA fresh={.dwType=1,.lpLocalName="X:",.lpRemoteName="\\\\server\\share5"};
    assert(!mpr_add_connection(&fresh,"secret","WORKGROUP\\owner",0,0)&&!share_listed("\\\\SERVER\\SHARE5"));
    assert(!WNetCancelConnection2A("X:",0,1));
    assert(!mpr_add_connection(&fresh,"secret","WORKGROUP\\owner",0,1)&&share_listed("\\\\SERVER\\SHARE5"));
    assert(!WNetCancelConnection2A("X:",0,1));
    assert(!WNetAddConnection2A(&r,"secret","WORKGROUP\\owner",CONNECT_REDIRECT));
    count=sizeof(remote);assert(!WNetGetConnectionA("D:",remote,&count));assert(!WNetCancelConnection2A("D:",1,0));
    assert(WNetGetConnectionA("C:",remote,&count)==2250);
    assert(WNetGetConnectionA("Q",remote,&count)==1200);
    /* fx-netprint: WNetAddConnection2 RESOURCETYPE_PRINT makes a device-less
     * printer connection; LPT redirection belongs to Capture Printer Port. */
    NETRESOURCEA printer={.dwType=RESOURCETYPE_PRINT,.lpRemoteName="\\\\server\\share-laser"};
    assert(!mpr_add_connection(&printer,"secret",0,0,1));
    assert(share_listed("\\\\SERVER\\SHARE-LASER"));
    bool printer_found=false;for(unsigned i=0;!printer_found;i++) { struct np_mapping m;bool live;assert(!np_query_resource(router,identity,i,&m,&live));
        printer_found=!strcmp(m.target,"\\\\server\\share-laser")&&m.flags==NP_PRINT&&!m.letter&&live; }
    assert(!WNetCancelConnection2A("\\\\server\\share-laser",0,1));
    b.require_password=1;
    assert(!WNetAddConnection2A(&printer,0,0,0)); /* saved printer password, no dialog */
    assert(!WNetCancelConnection2A("\\\\server\\share-laser",0,1));b.require_password=0;
    /* round 4: an LPT device is Capture Printer Port: the share is connected
     * and LPT1 captured; WNetGetConnection, the connected enumeration and
     * WNetCancelConnection2 see and end the capture; LPT4 is no device. */
    printer.lpLocalName="LPT4";assert(WNetAddConnection2A(&printer,"secret",0,0)==1200);
    printer.lpLocalName="LPT1";assert(!WNetAddConnection2A(&printer,"secret",0,0));
    assert(!strcmp(captured_to[0],"\\\\server\\share-laser"));
    count=sizeof(remote);assert(!WNetGetConnectionA("LPT1:",remote,&count)&&!strcmp(remote,"\\\\server\\share-laser"));
    WCHAR wide_remote[64],lpt1[8];wide("LPT1",lpt1);count=2;
    assert(WNetGetConnectionW(lpt1,wide_remote,&count)==234&&count==strlen("\\\\server\\share-laser")+1);
    assert(!WNetGetConnectionW(lpt1,wide_remote,&count)&&wide_remote[0]=='\\'&&wide_remote[8]=='\\');
    HANDLE enumeration;assert(!WNetOpenEnumA(RESOURCE_CONNECTED,RESOURCETYPE_PRINT,0,0,&enumeration));
    char rows[4096];DWORD listed=16,size=sizeof(rows);bool lpt_listed=false;
    assert(!WNetEnumResourceA(enumeration,&listed,rows,&size));
    for(DWORD i=0;i<listed;i++) { NETRESOURCEA *row=(NETRESOURCEA *)rows+i;
        if(row->lpLocalName&&!strcmp(row->lpLocalName,"LPT1:"))lpt_listed=!strcmp(row->lpRemoteName,"\\\\server\\share-laser")&&row->dwType==RESOURCETYPE_PRINT; }
    assert(lpt_listed&&!WNetCloseEnum(enumeration));
    assert(!WNetCancelConnection2A("lpt1",0,1)&&!captured_to[0][0]);
    count=sizeof(remote);assert(WNetGetConnectionA("LPT1",remote,&count)==2250);
    assert(!WNetCancelConnection2A("\\\\server\\share-laser",0,1));
    printer.lpLocalName=0;assert(WNetAddConnection2A(&printer,"secret",0,CONNECT_REDIRECT)==1200);
    surface();
    np_destroy(router);assert(!allocations&&!heaps&&b.connects==b.disconnects);
    puts("PASS MPR A/W: shared maps, credentials, short buffers, snapshots, stale tokens, remembered/offline, forced busy disconnect, device-less cancellation preserves mapped drives, LPT capture to a network printer, and dialog dispatch; Windows 98 SE surface (universal names, provider, use/clear connections)");
}
