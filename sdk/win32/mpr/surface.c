/* fx-inst-sysfacts: the rest of the Windows 98 SE MPR.DLL export surface.
 *
 * Names: Wine 10.0 dlls/mpr/mpr.spec (the Windows 9x/NT MPR export list).
 * Semantics: Microsoft Learn winnetwk.h (WNetGetUniversalNameA,
 * WNetUseConnectionA, WNetGetProviderNameA, WNetGetNetworkInformationA,
 * WNetGetUserA, WNetConnectionDialog1A, WNetDisconnectDialog1A) and Wine
 * 10.0 dlls/mpr/wnet.c for the shapes Wine leaves as stubs. Every Inno
 * Setup 2.0-5.x setup program imports WNetGetUniversalNameA statically: a
 * missing export refuses the whole setup at load (census, 2026-11-18).
 * The single provider is the CiukiOS Microsoft Windows Network router.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "internal.h"
extern BOOL W32API GetUserNameA(char *,DWORD *);
extern BOOL W32API GetUserNameW(WCHAR *,DWORD *);
static const char provider_name[]="Microsoft Windows Network";
static DWORD length(const char *s) { DWORD n=0;while(s[n])n++;return n; }
static int wide_to_ansi(const WCHAR *in,char *out,DWORD capacity)
{ BOOL used=0;return in&&WideCharToMultiByte(1252,0,in,-1,out,(int)capacity,0,&used)>0&&!used; }
/* Bytes one string takes in the caller's character set, terminator included. */
static DWORD string_bytes(const char *s,BOOL wide)
{ return wide?(DWORD)MultiByteToWideChar(1252,0,s,-1,0,0)*2:length(s)+1; }
static void *put_string(uint8_t **at,const char *s,BOOL wide)
{
    void *start=*at;DWORD n=string_bytes(s,wide);
    if(wide)MultiByteToWideChar(1252,0,s,-1,(WCHAR *)*at,(int)(n/2));else w32_copy(*at,s,n);
    *at+=n;return start;
}
/* lpLocalPath "X:\\rest" on a redirected drive: UNIVERSAL_NAME_INFO is
 * "\\\\server\\share\\rest"; REMOTE_NAME_INFO adds the connection name and
 * the remaining path. A local drive answers ERROR_NOT_CONNECTED (2250), a
 * path without a drive letter ERROR_BAD_DEVICE (1200), a short buffer
 * ERROR_MORE_DATA (234) with the size needed. */
static DWORD universal(const char *path,DWORD level,void *buffer,DWORD *size,BOOL wide)
{
    if(!path||!size)return 487;
    if(level!=UNIVERSAL_NAME_INFO_LEVEL&&level!=REMOTE_NAME_INFO_LEVEL)return 87;
    unsigned c=(uint8_t)path[0];
    if(!((c>='A'&&c<='Z')||(c>='a'&&c<='z'))||path[1]!=':')return 1200;
    char remote[1040];DWORD count=sizeof(remote);
    DWORD e=mpr_drive_remote((char)c,remote,&count);if(e)return e;
    const char *rest=path+2;
    DWORD remote_n=length(remote),rest_n=length(rest);
    if(remote_n+rest_n+1>sizeof(remote)+1040)return 206;
    char joined[2080];w32_copy(joined,remote,remote_n);
    /* "X:" alone and "X:\\" both name the share root. */
    DWORD at=remote_n;
    if(rest_n&&!(rest[0]=='\\'||rest[0]=='/')) joined[at++]='\\';
    for(DWORD i=0;i<rest_n;i++)joined[at++]=rest[i]=='/'?'\\':rest[i];
    joined[at]=0;
    char remaining[1040];DWORD r=0;
    if(rest_n&&!(rest[0]=='\\'||rest[0]=='/'))remaining[r++]='\\';
    for(DWORD i=0;i<rest_n&&r+1<sizeof(remaining);i++)remaining[r++]=rest[i]=='/'?'\\':rest[i];
    remaining[r]=0;
    DWORD header=level==UNIVERSAL_NAME_INFO_LEVEL?sizeof(char *):3*sizeof(char *);
    DWORD need=header+string_bytes(joined,wide)+
        (level==REMOTE_NAME_INFO_LEVEL?string_bytes(remote,wide)+string_bytes(remaining,wide):0);
    if(!buffer||*size<need) { *size=need;return 234; }
    uint8_t *cursor=(uint8_t *)buffer+header;void **fields=buffer;
    fields[0]=put_string(&cursor,joined,wide);
    if(level==REMOTE_NAME_INFO_LEVEL) {
        fields[1]=put_string(&cursor,remote,wide);
        fields[2]=put_string(&cursor,remaining,wide);
    }
    return 0;
}
DWORD W32API WNetGetUniversalNameA(const char *path,DWORD level,void *buffer,DWORD *size)
{ DWORD e=universal(path,level,buffer,size,0);SetLastError(e);return e; }
DWORD W32API WNetGetUniversalNameW(const WCHAR *path,DWORD level,void *buffer,DWORD *size)
{
    char a[1040];
    DWORD e=!path?487:!wide_to_ansi(path,a,sizeof(a))?1200:universal(a,level,buffer,size,1);
    SetLastError(e);return e;
}
/* The user of a connection is the logged-on user (Wine wnet.c WNetGetUserA). */
DWORD W32API WNetGetUserA(const char *name,char *user,DWORD *size)
{ (void)name;if(!size)return 487;return GetUserNameA(user,size)?0:GetLastError(); }
DWORD W32API WNetGetUserW(const WCHAR *name,WCHAR *user,DWORD *size)
{ (void)name;if(!size)return 487;return GetUserNameW(user,size)?0:GetLastError(); }
static DWORD provider(DWORD type,void *out,DWORD *size,BOOL wide)
{
    if(!size)return 487;
    if(type!=WNNC_NET_LANMAN)return 1222; /* ERROR_NO_NETWORK: no provider of that type */
    DWORD chars=sizeof(provider_name);
    if(!out||*size<chars) { *size=chars;return 234; }
    uint8_t *at=out;put_string(&at,provider_name,wide);return 0;
}
DWORD W32API WNetGetProviderNameA(DWORD type,char *out,DWORD *size) { return provider(type,out,size,0); }
DWORD W32API WNetGetProviderNameW(DWORD type,WCHAR *out,DWORD *size) { return provider(type,out,size,1); }
static int same(const char *a,const char *b)
{
    for(;*a&&*b;a++,b++) { unsigned x=(uint8_t)*a,y=(uint8_t)*b;if(x>='a'&&x<='z')x-=32;if(y>='a'&&y<='z')y-=32;if(x!=y)return 0; }
    return !*a&&!*b;
}
DWORD W32API WNetGetNetworkInformationA(const char *name,NETINFOSTRUCT *info)
{
    if(!name||!info)return 487;
    if(!same(name,provider_name))return 1204;            /* ERROR_BAD_PROVIDER */
    if(info->cbStructure<sizeof(*info))return 87;
    w32_fill(info,0,sizeof(*info));info->cbStructure=sizeof(*info);
    info->dwProviderVersion=0x00040000u;                  /* Windows 9x network provider 4.0 */
    info->wNetType=(unsigned short)(WNNC_NET_LANMAN>>16);
    info->dwPrinters=~0u;info->dwDrives=~0u;              /* as Wine fills them */
    return 0;
}
DWORD W32API WNetGetNetworkInformationW(const WCHAR *name,NETINFOSTRUCT *info)
{ char a[64];if(!name||!info)return 487;return wide_to_ansi(name,a,sizeof(a))?WNetGetNetworkInformationA(a,info):1204; }
/* WNetUseConnection: WNetAddConnection3 plus the access name (the local
 * device when one is redirected, else the remote name) and its result. */
DWORD W32API WNetUseConnectionA(HWND owner,const NETRESOURCEA *r,const char *password,const char *user,DWORD flags,
                                char *access,DWORD *size,DWORD *result)
{
    if(!r)return 487;
    if(access&&!size)return 487;
    /* The access name is known before connecting (Wine wnet.c
     * use_connection_pre_set_accessname): a short buffer connects nothing. */
    const char *name=r->lpLocalName&&*r->lpLocalName?r->lpLocalName:r->lpRemoteName;
    DWORD n=name?length(name)+1:1;
    if(access&&*size<n) { *size=n;return 234; }
    DWORD e=WNetAddConnection3A(owner,r,password,user,flags);
    if(e)return e;
    if(result)*result=r->lpLocalName&&*r->lpLocalName?CONNECT_LOCALDRIVE:0;
    if(access) { if(name)w32_copy(access,name,n);else access[0]=0; }
    return 0;
}
DWORD W32API WNetUseConnectionW(HWND owner,const NETRESOURCEW *r,const WCHAR *password,const WCHAR *user,DWORD flags,
                                WCHAR *access,DWORD *size,DWORD *result)
{
    if(!r)return 487;
    if(access&&!size)return 487;
    const WCHAR *name=r->lpLocalName&&*r->lpLocalName?r->lpLocalName:r->lpRemoteName;
    DWORD n=1;if(name)while(name[n-1])n++;
    if(access&&*size<n) { *size=n;return 234; }
    DWORD e=WNetAddConnection3W(owner,r,password,user,flags);
    if(e)return e;
    if(result)*result=r->lpLocalName&&*r->lpLocalName?CONNECT_LOCALDRIVE:0;
    if(access) { if(name)w32_copy(access,name,n*2);else access[0]=0; }
    return 0;
}
DWORD W32API WNetConnectionDialog1A(CONNECTDLGSTRUCTA *s)
{ if(!s||s->cbStructure<sizeof(*s))return 87;DWORD e=WNetConnectionDialog(s->hwndOwner,1);if(!e)s->dwDevNum=~0u;return e; }
DWORD W32API WNetConnectionDialog1W(CONNECTDLGSTRUCTW *s)
{ if(!s||s->cbStructure<sizeof(*s))return 87;DWORD e=WNetConnectionDialog(s->hwndOwner,1);if(!e)s->dwDevNum=~0u;return e; }
DWORD W32API WNetDisconnectDialog1A(DISCDLGSTRUCTA *s)
{
    if(!s||s->cbStructure<sizeof(*s))return 87;
    const char *name=s->lpLocalName&&*s->lpLocalName?s->lpLocalName:s->lpRemoteName;
    return name?WNetCancelConnection2A(name,s->dwFlags&1?CONNECT_UPDATE_PROFILE:0,0):WNetDisconnectDialog(s->hwndOwner,1);
}
DWORD W32API WNetDisconnectDialog1W(DISCDLGSTRUCTW *s)
{
    if(!s||s->cbStructure<sizeof(*s))return 87;
    const WCHAR *name=s->lpLocalName&&*s->lpLocalName?s->lpLocalName:s->lpRemoteName;
    return name?WNetCancelConnection2W(name,s->dwFlags&1?CONNECT_UPDATE_PROFILE:0,0):WNetDisconnectDialog(s->hwndOwner,1);
}
/* Wine wnet.c WNetClearConnections: cancel every connected redirection. */
DWORD W32API WNetClearConnections(HWND owner)
{
    (void)owner;
    for(char d='A';d<='Z';d++) {
        char remote[1040],local[3]={d,':',0};DWORD n=sizeof(remote);
        if(!mpr_drive_remote(d,remote,&n))(void)WNetCancelConnection2A(local,0,1);
    }
    return 0;
}
/* Entry points the single Windows Network provider does not support:
 * ERROR_NOT_SUPPORTED (50), the result Windows 98 gives when the provider
 * lacks the function (winnetwk.h "WN_NOT_SUPPORTED"). Argument counts from
 * the Wine 10.0 mpr.spec so that stdcall cleans the caller's stack. */
#pragma clang diagnostic ignored "-Wunused-parameter"
#define NS(name,...) DWORD W32API name(__VA_ARGS__) { return 50; }
NS(WNetGetResourceInformationA,void *a,void *b,DWORD *c,char **d)
NS(WNetGetResourceInformationW,void *a,void *b,DWORD *c,WCHAR **d)
NS(WNetGetResourceParentA,void *a,void *b,DWORD *c)
NS(WNetGetResourceParentW,void *a,void *b,DWORD *c)
NS(WNetSetConnectionA,const char *a,DWORD b,void *c)
NS(WNetSetConnectionW,const WCHAR *a,DWORD b,void *c)
NS(MultinetGetConnectionPerformanceA,void *a,void *b)
NS(MultinetGetConnectionPerformanceW,void *a,void *b)
NS(MultinetGetErrorTextA,DWORD a,DWORD b,DWORD c)
NS(MultinetGetErrorTextW,DWORD a,DWORD b,DWORD c)
NS(WNetLogonA,const char *a,HWND b)
NS(WNetLogonW,const WCHAR *a,HWND b)
NS(WNetLogoffA,const char *a,HWND b)
NS(WNetLogoffW,const WCHAR *a,HWND b)
NS(WNetVerifyPasswordA,const char *a,BOOL *b)
NS(WNetVerifyPasswordW,const WCHAR *a,BOOL *b)
NS(WNetFormatNetworkNameA,const char *a,const char *b,char *c,DWORD *d,DWORD e,DWORD f)
NS(WNetFormatNetworkNameW,const WCHAR *a,const WCHAR *b,WCHAR *c,DWORD *d,DWORD e,DWORD f)
NS(WNetGetHomeDirectoryA,const char *a,char *b,DWORD *c)
NS(WNetGetHomeDirectoryW,const WCHAR *a,WCHAR *b,DWORD *c)
NS(WNetGetDirectoryTypeA,const char *a,DWORD *b,BOOL c)
NS(WNetGetPropertyTextA,DWORD a,DWORD b,const char *c,char *d,DWORD e,DWORD f)
NS(WNetPropertyDialogA,HWND a,DWORD b,DWORD c,const char *d,DWORD e)
NS(WNetFMXEditPerm,const char *a,HWND b,DWORD c)
NS(WNetFMXGetPermCaps,const char *a)
NS(WNetFMXGetPermHelp,const char *a,DWORD b,BOOL c,char *d,DWORD *e,DWORD *f)
NS(WNetLogonNotify,DWORD a,DWORD b,DWORD c,DWORD d,DWORD e,DWORD f,DWORD g,DWORD h,DWORD i)
NS(WNetPasswordChangeNotify,DWORD a,DWORD b,DWORD c,DWORD d,DWORD e,DWORD f,DWORD g,DWORD h)
NS(WNetRestoreConnection,HWND a,const char *b)
NS(PwdChangePasswordA,const char *a,HWND b,DWORD c,void *d)
NS(PwdChangePasswordW,const WCHAR *a,HWND b,DWORD c,void *d)
NS(PwdGetPasswordStatusA,const char *a,DWORD b,DWORD *c)
NS(PwdGetPasswordStatusW,const WCHAR *a,DWORD b,DWORD *c)
NS(PwdSetPasswordStatusA,const char *a,DWORD b,DWORD c)
NS(PwdSetPasswordStatusW,const WCHAR *a,DWORD b,DWORD c)
NS(NPSAuthenticationDialogA,void *a)
NS(NPSCopyStringA,const char *a,void *b,DWORD *c)
NS(NPSDeviceGetNumberA,const char *a,DWORD *b,DWORD *c)
NS(NPSDeviceGetStringA,DWORD a,DWORD b,char *c,DWORD *d)
NS(NPSGetProviderHandleA,void *a)
NS(NPSGetProviderNameA,DWORD a,const char **b)
NS(NPSGetSectionNameA,DWORD a,const char **b)
NS(NPSNotifyGetContextA,void *a)
NS(NPSNotifyRegisterA,DWORD a,void *b)
NS(NPSSetCustomTextA,const char *a)
NS(NPSSetExtendedErrorA,DWORD a,const char *b)
