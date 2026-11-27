/* Win9x Multiple Provider Router ABI. SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef CIUKI_W32_MPR_H
#define CIUKI_W32_MPR_H
#include <w32/kernel32.h>
typedef HANDLE HWND;
#define RESOURCE_CONNECTED 1u
#define RESOURCE_GLOBALNET 2u
#define RESOURCE_REMEMBERED 3u
#define RESOURCE_CONTEXT 5u
#define RESOURCETYPE_ANY 0u
#define RESOURCETYPE_DISK 1u
#define RESOURCETYPE_PRINT 2u
#define RESOURCEUSAGE_CONNECTABLE 1u
#define RESOURCEUSAGE_CONTAINER 2u
#define RESOURCEDISPLAYTYPE_GENERIC 0u
#define RESOURCEDISPLAYTYPE_SERVER 2u
#define RESOURCEDISPLAYTYPE_SHARE 3u
#define RESOURCEDISPLAYTYPE_NETWORK 6u
#define CONNECT_UPDATE_PROFILE 1u
#define CONNECT_TEMPORARY 4u
#define CONNECT_INTERACTIVE 8u
#define CONNECT_PROMPT 16u
#define CONNECT_REDIRECT 128u
#define CONNECT_CURRENT_MEDIA 512u
typedef struct {
    DWORD dwScope;
    DWORD dwType;
    DWORD dwDisplayType;
    DWORD dwUsage;
    char *lpLocalName;
    char *lpRemoteName;
    char *lpComment;
    char *lpProvider;
} NETRESOURCEA;
typedef struct {
    DWORD dwScope;
    DWORD dwType;
    DWORD dwDisplayType;
    DWORD dwUsage;
    WCHAR *lpLocalName;
    WCHAR *lpRemoteName;
    WCHAR *lpComment;
    WCHAR *lpProvider;
} NETRESOURCEW;
DWORD W32API WNetAddConnection2A(const NETRESOURCEA *,const char *,const char *,DWORD);
DWORD W32API WNetAddConnection2W(const NETRESOURCEW *,const WCHAR *,const WCHAR *,DWORD);
DWORD W32API WNetAddConnectionA(const char *,const char *,const char *);
DWORD W32API WNetAddConnectionW(const WCHAR *,const WCHAR *,const WCHAR *);
DWORD W32API WNetAddConnection3A(HWND,const NETRESOURCEA *,const char *,const char *,DWORD);
DWORD W32API WNetAddConnection3W(HWND,const NETRESOURCEW *,const WCHAR *,const WCHAR *,DWORD);
DWORD W32API WNetCancelConnection2A(const char *,DWORD,BOOL);
DWORD W32API WNetCancelConnection2W(const WCHAR *,DWORD,BOOL);
DWORD W32API WNetCancelConnectionA(const char *,BOOL);
DWORD W32API WNetCancelConnectionW(const WCHAR *,BOOL);
DWORD W32API WNetGetConnectionA(const char *,char *,DWORD *);
DWORD W32API WNetGetConnectionW(const WCHAR *,WCHAR *,DWORD *);
DWORD W32API WNetOpenEnumA(DWORD,DWORD,DWORD,const NETRESOURCEA *,HANDLE *);
DWORD W32API WNetOpenEnumW(DWORD,DWORD,DWORD,const NETRESOURCEW *,HANDLE *);
DWORD W32API WNetEnumResourceA(HANDLE,DWORD *,void *,DWORD *);
DWORD W32API WNetEnumResourceW(HANDLE,DWORD *,void *,DWORD *);
DWORD W32API WNetGetLastErrorA(DWORD *,char *,DWORD,char *,DWORD);
DWORD W32API WNetGetLastErrorW(DWORD *,WCHAR *,DWORD,WCHAR *,DWORD);
DWORD W32API WNetRestoreConnectionA(HWND,const char *);
DWORD W32API WNetRestoreConnectionW(HWND,const WCHAR *);
DWORD W32API WNetCloseEnum(HANDLE);
DWORD W32API WNetConnectionDialog(HWND,DWORD);
DWORD W32API WNetDisconnectDialog(HWND,DWORD);
/* Windows 9x password cache (winnetwk.h; Wine dlls/mpr/pwcache.c). */
typedef struct {
    unsigned short cbEntry;
    unsigned short cbResource;
    unsigned short cbPassword;
    unsigned char iEntry;
    unsigned char nType;
    unsigned char abResource[1];
} PASSWORD_CACHE_ENTRY;
typedef BOOL (W32API *ENUMPASSWORDPROC)(PASSWORD_CACHE_ENTRY *,DWORD);
DWORD W32API WNetCachePassword(char *,unsigned short,char *,unsigned short,unsigned char,unsigned short);
DWORD W32API WNetGetCachedPassword(char *,unsigned short,char *,unsigned short *,unsigned char);
DWORD W32API WNetRemoveCachedPassword(char *,unsigned short,unsigned char);
DWORD W32API WNetEnumCachedPasswords(char *,unsigned short,unsigned char,ENUMPASSWORDPROC,DWORD);
/* fx-inst-sysfacts: the rest of the Windows 98 SE MPR surface (winnetwk.h). */
#define UNIVERSAL_NAME_INFO_LEVEL 1u
#define REMOTE_NAME_INFO_LEVEL 2u
#define WNNC_NET_LANMAN 0x00020000u
#define CONNECT_LOCALDRIVE 0x100u
typedef struct { char *lpUniversalName; } UNIVERSAL_NAME_INFOA;
typedef struct { WCHAR *lpUniversalName; } UNIVERSAL_NAME_INFOW;
typedef struct { char *lpUniversalName,*lpConnectionName,*lpRemainingPath; } REMOTE_NAME_INFOA;
typedef struct { WCHAR *lpUniversalName,*lpConnectionName,*lpRemainingPath; } REMOTE_NAME_INFOW;
typedef struct {
    DWORD cbStructure,dwProviderVersion,dwStatus,dwCharacteristics;
    uintptr_t dwHandle;
    unsigned short wNetType;
    DWORD dwPrinters,dwDrives;
} NETINFOSTRUCT;
typedef struct { DWORD cbStructure;HWND hwndOwner;NETRESOURCEA *lpConnRes;DWORD dwFlags,dwDevNum; } CONNECTDLGSTRUCTA;
typedef struct { DWORD cbStructure;HWND hwndOwner;NETRESOURCEW *lpConnRes;DWORD dwFlags,dwDevNum; } CONNECTDLGSTRUCTW;
typedef struct { DWORD cbStructure;HWND hwndOwner;char *lpLocalName,*lpRemoteName;DWORD dwFlags; } DISCDLGSTRUCTA;
typedef struct { DWORD cbStructure;HWND hwndOwner;WCHAR *lpLocalName,*lpRemoteName;DWORD dwFlags; } DISCDLGSTRUCTW;
DWORD W32API WNetGetUniversalNameA(const char *,DWORD,void *,DWORD *);
DWORD W32API WNetGetUniversalNameW(const WCHAR *,DWORD,void *,DWORD *);
DWORD W32API WNetUseConnectionA(HWND,const NETRESOURCEA *,const char *,const char *,DWORD,char *,DWORD *,DWORD *);
DWORD W32API WNetGetProviderNameA(DWORD,char *,DWORD *);
DWORD W32API WNetGetNetworkInformationA(const char *,NETINFOSTRUCT *);
DWORD W32API WNetClearConnections(HWND);
DWORD W32API WNetUseConnectionW(HWND,const NETRESOURCEW *,const WCHAR *,const WCHAR *,DWORD,WCHAR *,DWORD *,DWORD *);
DWORD W32API WNetGetProviderNameW(DWORD,WCHAR *,DWORD *);
DWORD W32API WNetGetNetworkInformationW(const WCHAR *,NETINFOSTRUCT *);
DWORD W32API WNetGetUserA(const char *,char *,DWORD *);
DWORD W32API WNetGetUserW(const WCHAR *,WCHAR *,DWORD *);
DWORD W32API WNetGetResourceParentA(void *,void *,DWORD *);
#endif
