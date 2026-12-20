/* fx-ndis round 13 (lead decision 1): /System/Win32/ndhelper.exe, the
 * isolated Win32 process that runs a driver package's device co-installers
 * (the INF's CoInstallers32 entries) for Device Manager, as SetupAPI's
 * SetupDiCallClassInstaller runs them on Windows (Microsoft "Co-installer
 * Operation", "Co-installer Interface"). Device Manager starts it as the
 * installing administrator with the REGISTRY broker's capture token
 * (command.h); after JOIN every registry request of this process reads and
 * writes the capture's detached view, never the live registry, and the
 * broker turns the view's net changes into the package's own effects.
 *
 * The device information set is Wine's setupapi.dll (the reused builtin):
 * SetupDiOpenDeviceInfo opens the instance key the broker synthesized
 * (Enum\PCI\...), SetupDiBuildDriverInfoList(SPDIT_COMPATDRIVER) with
 * DI_ENUMSINGLEINF reads the package INF, and SetupDiSelectBestCompatDrv
 * selects the best-ranked driver (for the co-installers'
 * SetupDiGetSelectedDriver and SetupDiGetDriverInfoDetail). The
 * default handler of DIF_REGISTER_COINSTALLERS, DIF_INSTALLINTERFACES and
 * DIF_INSTALLDEVICE is the broker's PHASE request; the order of calls,
 * post-processing and results is dif.c's.
 *
 * Exit status: 0 the device installation succeeded (DIF_INSTALLDEVICE;
 * for remove, DIF_REMOVE);
 * 1 a co-installer or default handler failed the installation; 2 the
 * command line, the join, a DLL or its entry point could not be used;
 * 3 the device or its driver could not be opened; 4 (round 32, properties
 * only) the user cancelled the pages or the component has none: nothing
 * changed. Each run logs its
 * outcome as a Win32 diagnostic, "ndhelper check=ended|failed module=<step>"
 * (step: install, remove, command-line, join, load-dll, entry-point,
 * device-set, device-open). A crash ends the process: Device Manager
 * treats any status but 0 as a failure and rolls the installation back;
 * there is no deadline (round 14, lead decision 2): the user's Cancel in
 * Device Manager ends this process.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <w32/base.h>
#include <w32/server.h>
#include "command.h"
#include "dif.h"
#include "netcfg_list.h"
typedef uint32_t DWORD;
typedef int32_t BOOL;
typedef void *HANDLE;
typedef void *HMODULE;
typedef void *HDEVINFO;
#define INVALID_HANDLE_VALUE ((HANDLE)(intptr_t)-1)
/* setupapi.h (Wine 10.0 include/setupapi.h; 32-bit builds use 1-byte
 * packing): the records this process hands to setupapi.dll. */
#pragma pack(push,1)
typedef struct { uint32_t Data1; uint16_t Data2, Data3; uint8_t Data4[8]; } GUID;
typedef struct { DWORD cbSize; GUID ClassGuid; DWORD DevInst; uintptr_t Reserved; } SP_DEVINFO_DATA;
typedef struct {
    DWORD cbSize, Flags, FlagsEx; HANDLE hwndParent; void *InstallMsgHandler, *InstallMsgHandlerContext;
    HANDLE FileQueue; uintptr_t ClassInstallReserved; DWORD Reserved; char DriverPath[260];
} SP_DEVINSTALL_PARAMS_A;
#pragma pack(pop)
_Static_assert(sizeof(SP_DEVINFO_DATA)==28 && sizeof(SP_DEVINSTALL_PARAMS_A)==296,"setupapi 32-bit layouts");
#define DI_ENUMSINGLEINF 0x00010000u
#define DI_QUIETINSTALL 0x00800000u
#define SPDIT_COMPATDRIVER 2u
/* GUID_DEVCLASS_NET {4D36E972-E325-11CE-BFC1-08002BE10318} (devguid.h). */
static const GUID net_class={0x4d36e972,0xe325,0x11ce,{0xbf,0xc1,0x08,0x00,0x2b,0xe1,0x03,0x18}};
extern char *W32API GetCommandLineA(void);
extern void W32API ExitProcess(DWORD);
extern HMODULE W32API LoadLibraryA(const char *);
extern void *W32API GetProcAddress(HMODULE,const char *);
extern BOOL W32API FreeLibrary(HMODULE);
extern HDEVINFO W32API SetupDiCreateDeviceInfoList(const GUID *,HANDLE);
extern BOOL W32API SetupDiOpenDeviceInfoA(HDEVINFO,const char *,HANDLE,DWORD,SP_DEVINFO_DATA *);
extern BOOL W32API SetupDiDestroyDeviceInfoList(HDEVINFO);
extern BOOL W32API SetupDiGetDeviceInstallParamsA(HDEVINFO,SP_DEVINFO_DATA *,SP_DEVINSTALL_PARAMS_A *);
extern BOOL W32API SetupDiSetDeviceInstallParamsA(HDEVINFO,SP_DEVINFO_DATA *,SP_DEVINSTALL_PARAMS_A *);
extern BOOL W32API SetupDiBuildDriverInfoList(HDEVINFO,SP_DEVINFO_DATA *,DWORD);
extern BOOL W32API SetupDiSelectBestCompatDrv(HDEVINFO,SP_DEVINFO_DATA *);
void w32_diag(const char *,const char *,const char *);
/* The co-installer entry (setupapi.h COINSTALLER_CONTEXT_DATA is dif.h's
 * struct dif_context: BOOL, DWORD, PVOID on i386). */
typedef DWORD (W32API *coinstaller)(DWORD,HDEVINFO,SP_DEVINFO_DATA *,struct dif_context *);
struct run {
    struct ndh_command command;
    HDEVINFO set;
    SP_DEVINFO_DATA device;
    HMODULE module[NDH_HELPERS];
    coinstaller entry[NDH_HELPERS];
};
static struct run run;
static void fill(void *p,unsigned char v,size_t n) { for(size_t i=0;i<n;i++) ((volatile unsigned char *)p)[i]=v; }
static void put(void *to,const void *from,size_t n) { for(size_t i=0;i<n;i++) ((unsigned char *)to)[i]=((const unsigned char *)from)[i]; }
/* One W32R_DRIVER_CAPTURE request; the Win32 error of the reply. */
static uint32_t capture(uint32_t index,uint32_t type,const void *data,uint32_t bytes)
{
    uint8_t message[sizeof(struct w32r_request)+2+NDH_TOKEN];
    struct w32r_request q;fill(&q,0,sizeof(q));
    q.version=W32R_VERSION;q.op=W32R_DRIVER_CAPTURE;q.index=index;q.type=type;q.path_bytes=1;q.name_bytes=1;q.data_bytes=bytes;
    if(bytes>NDH_TOKEN) return 87;
    put(message,&q,sizeof(q));message[sizeof(q)]=0;message[sizeof(q)+1]=0;
    if(bytes) put(message+sizeof(q)+2,data,bytes);
    struct w32r_reply r;uint32_t used=0;
    uint32_t e=w32_server_exchange(message,(uint32_t)(sizeof(q)+2+bytes),&r,sizeof(r),&used);
    if(e) return e;
    return used==sizeof(r) && r.version==W32R_VERSION?r.error:13u;
}
static uint32_t call(void *ctx,unsigned i,uint32_t dif,struct dif_context *c)
{
    struct run *r=ctx;
    return r->entry[i](dif,r->set,&r->device,c);
}
/* The default handlers SetupAPI runs after the co-installers' pre-processing
 * ("Co-installer Operation"); the codes without one ("Default DIF Code
 * Handler: None") succeed. */
static uint32_t handler(void *ctx,uint32_t dif)
{
    (void)ctx;
    /* Round 14 (lead decision 5): DIF_REMOVE's default handler is
     * SetupDiRemoveDevice, the broker's PHASE on the removal view. */
    if(dif==DIF_REGISTER_COINSTALLERS || dif==DIF_INSTALLINTERFACES || dif==DIF_INSTALLDEVICE || dif==DIF_REMOVE)
        return capture(W32R_CAPTURE_PHASE,dif,0,0);
    return DIF_NO_ERROR;
}
static void finish(const char *what,uint32_t status)
{
    w32_diag("ndhelper",what,status?"failed":"ended");
    if(run.set && run.set!=INVALID_HANDLE_VALUE) SetupDiDestroyDeviceInfoList(run.set);
    for(unsigned i=0;i<NDH_HELPERS;i++) if(run.module[i]) FreeLibrary(run.module[i]);
    ExitProcess(status);
}
/* The best-ranked compatible driver of the package INF, as Device Manager's
 * "Have Disk" selection would pick it; without one the co-installers still
 * run (SetupDiGetSelectedDriver then fails for them, ERROR_NO_DRIVER_SELECTED). */
static void select_driver(void)
{
    SP_DEVINSTALL_PARAMS_A p;fill(&p,0,sizeof(p));p.cbSize=sizeof(p);
    if(!SetupDiGetDeviceInstallParamsA(run.set,&run.device,&p)) { w32_diag("ndhelper","install-params","failed");return; }
    put(p.DriverPath,run.command.inf,sizeof(p.DriverPath));p.Flags|=DI_ENUMSINGLEINF|DI_QUIETINSTALL;
    if(!SetupDiSetDeviceInstallParamsA(run.set,&run.device,&p) || !SetupDiBuildDriverInfoList(run.set,&run.device,SPDIT_COMPATDRIVER)) {
        w32_diag("ndhelper","driver-list","failed");return;
    }
    /* DIF_SELECTBESTCOMPATDRV's default handler: the lowest rank (Wine
     * devinst.c SetupDiSelectBestCompatDrv; the list itself is unsorted). */
    if(!SetupDiSelectBestCompatDrv(run.set,&run.device)) w32_diag("ndhelper","driver-select","failed");
}
/* --- fx-ndis round 31 (lead decision 3): a network component's notify
 * object (netcfg.h). The component list comes from the installer
 * (netcfg_list.h); the object is created as CoCreateInstance creates an
 * in-process server (LoadLibrary, DllGetClassObject, IClassFactory::
 * CreateInstance), from the verified copy of Ndi\ComponentDll. */
typedef void *HKEY;
#define HKEY_LOCAL_MACHINE ((HKEY)(uintptr_t)0x80000002u)
#define KEY_READ_WRITE 0x0002001fu      /* KEY_READ|KEY_WRITE, as ReactOS OpenParamKey opens it */
#define GENERIC_READ 0x80000000u
#define FILE_SHARE_READ 1u
#define OPEN_EXISTING 3u
#define REG_SZ 1u
#define REG_DWORD 4u
extern void *W32API CoTaskMemAlloc(size_t);
extern void W32API CoTaskMemFree(void *);
extern int32_t W32API CoInitialize(void *);
extern void W32API CoUninitialize(void);
extern int32_t W32API RegCreateKeyExA(HKEY,const char *,DWORD,char *,DWORD,DWORD,void *,HKEY *,DWORD *);
extern int32_t W32API RegSetValueExA(HKEY,const char *,DWORD,DWORD,const void *,DWORD);
extern int32_t W32API RegDeleteKeyA(HKEY,const char *);
extern int32_t W32API RegCloseKey(HKEY);
extern int W32API MultiByteToWideChar(uint32_t,DWORD,const char *,int,uint16_t *,int);
extern int W32API WideCharToMultiByte(uint32_t,DWORD,const uint16_t *,int,char *,int,const char *,BOOL *);
extern HANDLE W32API CreateFileA(const char *,DWORD,DWORD,void *,DWORD,DWORD,HANDLE);
extern BOOL W32API ReadFile(HANDLE,void *,DWORD,DWORD *,void *);
extern BOOL W32API CloseHandle(HANDLE);
/* fx-ndis round 32: the property sheet (comctl32, Wine's reused builtin),
 * the selection dialog (user32) and recursive key removal (advapi32). */
extern intptr_t W32API PropertySheetW(const void *);
extern BOOL W32API DestroyPropertySheetPage(void *);
extern intptr_t W32API DialogBoxIndirectParamA(HANDLE,const void *,HANDLE,void *,intptr_t);
extern BOOL W32API EndDialog(HANDLE,intptr_t);
extern intptr_t W32API SendDlgItemMessageA(HANDLE,int,uint32_t,uintptr_t,intptr_t);
extern int W32API MessageBoxA(HANDLE,const char *,const char *,uint32_t);
extern int32_t W32API RegOpenKeyExA(HKEY,const char *,DWORD,DWORD,HKEY *);
extern int32_t W32API RegEnumKeyExA(HKEY,DWORD,char *,DWORD *,DWORD *,char *,DWORD *,void *);
static struct ncx_list notify_list;
static struct ncx_session notify_session;
static char list_text[NCX_LIST_MAX+1];
static void *n_alloc(void *ctx,size_t n) { (void)ctx;return CoTaskMemAlloc(n); }
static void n_free(void *ctx,void *p) { (void)ctx;CoTaskMemFree(p); }
static uint32_t n_open(void *ctx,const char *path,void **key)
{
    (void)ctx;HKEY k=0;DWORD disposition=0;
    int32_t e=RegCreateKeyExA(HKEY_LOCAL_MACHINE,path,0,0,0,KEY_READ_WRITE,0,&k,&disposition);
    *key=e?0:k;return (uint32_t)e;
}
static unsigned n_widen(void *ctx,const char *t,ncx_wchar *out,unsigned cap)
{ (void)ctx;int n=MultiByteToWideChar(0,0,t,-1,out,(int)cap);return n>0?(unsigned)n:0; }
static unsigned n_narrow(void *ctx,const ncx_wchar *w,char *out,unsigned cap)
{
    (void)ctx;BOOL lost=0;
    /* No replacement character: a name outside the system code page is refused (round 16 decision 1). */
    int n=WideCharToMultiByte(0,0x400u /* WC_NO_BEST_FIT_CHARS */,w,-1,out,(int)cap,0,&lost);
    return n>0 && !lost?(unsigned)n:0;
}
/* INetCfgClassSetup::Install: the next pre-assigned instance of that
 * component, with the values the network class installer writes to a new
 * adapter's driver key (ComponentId, NetCfgInstanceId, Characteristics,
 * DriverDesc; Windows XP's netcfgx). The registry writes are the capture's. */
static ncx_hresult n_install(void *ctx,unsigned cls,const char *id,struct ncx_component_desc *out)
{
    (void)ctx;
    int i=ncx_list_take(&notify_list,cls,id);
    if(i<0) return NCX_NETCFG_E_ADAPTER_NOT_FOUND;
    put(out,&notify_list.slot[i],sizeof(*out));
    HKEY k=0;
    if(n_open(0,out->param_key,&k)) return NCX_E_FAIL;
    char guid[39];ncx_guid_format(&out->instance,guid);
    size_t idn=0,gn=38,dn=0;while(out->id[idn]) idn++;while(out->display[dn]) dn++;
    int32_t e=RegSetValueExA(k,"ComponentId",0,REG_SZ,out->id,(DWORD)idn+1);
    if(!e) e=RegSetValueExA(k,"NetCfgInstanceId",0,REG_SZ,guid,(DWORD)gn+1);
    if(!e) e=RegSetValueExA(k,"Characteristics",0,REG_DWORD,&out->characteristics,4);
    if(!e && dn) e=RegSetValueExA(k,"DriverDesc",0,REG_SZ,out->display,(DWORD)dn+1);
    RegCloseKey(k);
    w32_diag("ndhelper","notify-install",e?"failed":"ended");
    return e?NCX_E_FAIL:NCX_S_OK;
}
/* Round 32: the component's driver key and everything below it, as
 * SetupDiRemoveDevice removes a devnode's driver key (Microsoft
 * "DIF_REMOVE"); RegDeleteKey removes only a key without subkeys. The
 * depth and the names are bounded by the registry's own limits. */
static int32_t delete_tree(const char *path,unsigned depth)
{
    HKEY k=0;
    if(depth>16) return 1010;                         /* ERROR_BADKEY: deeper than any driver key */
    int32_t e=RegOpenKeyExA(HKEY_LOCAL_MACHINE,path,0,KEY_READ_WRITE,&k);
    if(e==2) return 0;                                /* already gone */
    if(e) return e;
    for(;;) {
        char name[256];DWORD n=sizeof(name);
        e=RegEnumKeyExA(k,0,name,&n,0,0,0,0);
        if(e==259) { e=0;break; }                     /* ERROR_NO_MORE_ITEMS */
        if(e) break;
        char child[NCX_TEXT+260];size_t at=0;
        while(path[at] && at<NCX_TEXT) { child[at]=path[at];at++; }
        child[at++]='\\';
        for(DWORD i=0;i<n && at+1<sizeof(child);i++) child[at++]=name[i];
        child[at]=0;
        if((e=delete_tree(child,depth+1))) break;
    }
    RegCloseKey(k);
    return e?e:RegDeleteKeyA(HKEY_LOCAL_MACHINE,path);
}
static ncx_hresult n_deinstall(void *ctx,const struct ncx_component_desc *d)
{ (void)ctx;return delete_tree(d->param_key,0)?NCX_E_FAIL:NCX_S_OK; }
/* PROPSHEETHEADERW (commctrl.h; 32-bit layout, the version-2 size). */
typedef struct {
    DWORD dwSize, dwFlags; HANDLE hwndParent, hInstance; const void *pszIcon; const uint16_t *pszCaption;
    uint32_t nPages; const uint16_t *pStartPage; void *const *phpage; void *pfnCallback;
    HANDLE hbmWatermark, hplWatermark, hbmHeader;
} PROPSHEETHEADERW_32;
_Static_assert(sizeof(PROPSHEETHEADERW_32)==52,"PROPSHEETHEADERW layout");
#define PSH_PROPTITLE 0x1u
#define PSH_USEPSTARTPAGE 0x40u
#define PSH_NOAPPLYNOW 0x80u
#define PSH_NOCONTEXTHELP 0x2000000u
/* The sheet NetCfg shows (ReactOS 0.4.15 INetCfgComponent_fnRaisePropertyUi:
 * PSH_NOCONTEXTHELP | PSH_PROPTITLE | PSH_NOAPPLYNOW, the component's
 * display name as caption, the notify object's pages). */
static int n_sheet(void *ctx,void *window,const char *caption,void *const *pages,unsigned count,const ncx_wchar *start)
{
    (void)ctx;static uint16_t title[NCX_TEXT];
    if(MultiByteToWideChar(0,0,caption,-1,title,NCX_TEXT)<=0) title[0]=0;
    PROPSHEETHEADERW_32 h;fill(&h,0,sizeof(h));
    h.dwSize=sizeof(h);h.dwFlags=PSH_NOCONTEXTHELP|PSH_PROPTITLE|PSH_NOAPPLYNOW|(start?PSH_USEPSTARTPAGE:0);
    h.hwndParent=window;h.pszCaption=title;h.nPages=count;h.pStartPage=start;h.phpage=pages;
    intptr_t r=PropertySheetW(&h);
    w32_diag("ndhelper","properties-sheet",r>0?"ok":r?"failed":"cancel");
    return r>0?1:r<0?-1:0;
}
static void n_destroy(void *ctx,void *page) { (void)ctx;DestroyPropertySheetPage(page); }
/* INetCfgClassSetup::SelectAndInstall's "Select Network Component": the
 * components of the class the list offers for installation (its I lines),
 * in a list box with OK, Cancel and Have Disk.
 * fx-ndis round 33 (agent D, lead decision 5): Have Disk asks the Control
 * Panel to browse, as the class installer's Select dialog does on Windows
 * (DI_SHOWOEM; Windows 98's "Install From Disk" and the disk's own list):
 * the request goes to the private folder (netcfg_list.h), the Control
 * Panel shows its location prompt and the location's components of the
 * class, and answers with the chosen one (installed with this component,
 * in the same transaction) or CANCEL; this dialog then returns it, as
 * Windows installs the component chosen from the disk. */
static struct { unsigned count; int chosen; const struct ncx_component_desc *item[NCX_COMPONENTS]; } selection;
#define SELECT_LIST 100
#define SELECT_HAVE_DISK 3
#define SELECT_DISK_RESULT 0x7ffe
extern BOOL W32API WriteFile(HANDLE,const void *,DWORD,DWORD *,void *);
extern BOOL W32API MoveFileA(const char *,const char *);
extern BOOL W32API DeleteFileA(const char *);
extern void W32API Sleep(DWORD);
#define GENERIC_WRITE_ACCESS 0x40000000u
#define CREATE_NEW_FILE 1u
static intptr_t W32API select_proc(HANDLE dialog,uint32_t message,uintptr_t wparam,intptr_t lparam)
{
    (void)lparam;
    if(message==0x110) {                              /* WM_INITDIALOG */
        for(unsigned i=0;i<selection.count;i++)
            SendDlgItemMessageA(dialog,SELECT_LIST,0x180,0,(intptr_t)(selection.item[i]->display[0]?selection.item[i]->display:selection.item[i]->id));
        SendDlgItemMessageA(dialog,SELECT_LIST,0x186,0,0);   /* LB_SETCURSEL */
        return 1;
    }
    if(message==0x111) {                              /* WM_COMMAND */
        unsigned id=(unsigned)(wparam&0xffffu);
        if(id==1) { intptr_t at=SendDlgItemMessageA(dialog,SELECT_LIST,0x188,0,0);EndDialog(dialog,at>=0?at+1:0);return 1; }
        if(id==2) { EndDialog(dialog,0);return 1; }
        if(id==SELECT_HAVE_DISK) { EndDialog(dialog,SELECT_DISK_RESULT);return 1; }
    }
    return 0;
}
static size_t put_word(uint8_t *out,size_t at,uint16_t v) { out[at]=(uint8_t)v;out[at+1]=(uint8_t)(v>>8);return at+2; }
static size_t put_dword(uint8_t *out,size_t at,uint32_t v) { at=put_word(out,at,(uint16_t)v);return put_word(out,at,(uint16_t)(v>>16)); }
static size_t put_text(uint8_t *out,size_t at,const char *s) { while(*s) at=put_word(out,at,(uint8_t)*s++);return put_word(out,at,0); }
static size_t put_item(uint8_t *out,size_t at,uint32_t style,int16_t x,int16_t y,int16_t cx,int16_t cy,uint16_t id,uint16_t atom,const char *text)
{
    at=(at+3u)&~(size_t)3u;
    at=put_dword(out,at,style|0x50000000u);at=put_dword(out,at,0);      /* WS_CHILD|WS_VISIBLE */
    at=put_word(out,at,(uint16_t)x);at=put_word(out,at,(uint16_t)y);at=put_word(out,at,(uint16_t)cx);at=put_word(out,at,(uint16_t)cy);
    at=put_word(out,at,id);at=put_word(out,at,0xffffu);at=put_word(out,at,atom);at=put_text(out,at,text);
    return put_word(out,at,0);
}
/* The private folder's file name (the list file's folder). */
static int folder_file(const char *name,char out[NCX_PATH])
{
    size_t n=0,slash=0;
    while(run.command.list[n]) { if(run.command.list[n]=='\\') slash=n+1;n++; }
    size_t k=0;while(name[k]) k++;
    if(!slash || slash+k+1>NCX_PATH) return -1;
    for(size_t i=0;i<slash;i++) out[i]=run.command.list[i];
    for(size_t i=0;i<=k;i++) out[slash+i]=name[i];
    return 0;
}
static char disk_answer[NCX_LIST_MAX+1];
/* 1 with the chosen component's ID, 0 when the user cancelled, -1. */
static int have_disk(unsigned cls,char id[NCX_TEXT])
{
    char text[64],temp[NCX_PATH],request[NCX_PATH],answer[NCX_PATH];
    size_t n=ncx_havedisk_request(text,sizeof(text),cls);
    if(!n || folder_file("havedisk.tmp",temp) || folder_file(NCX_HAVEDISK_REQUEST,request) || folder_file(NCX_HAVEDISK_ANSWER,answer)) return -1;
    HANDLE f=CreateFileA(temp,GENERIC_WRITE_ACCESS,0,0,CREATE_NEW_FILE,0,0);
    if(!f || f==INVALID_HANDLE_VALUE) return -1;
    DWORD wrote=0;BOOL ok=WriteFile(f,text,(DWORD)n,&wrote,0);CloseHandle(f);
    if(!ok || wrote!=n || !MoveFileA(temp,request)) { DeleteFileA(temp);w32_diag("ndhelper","have-disk-request","failed");return -1; }
    /* No deadline: the Control Panel's Cancel ends this process. */
    for(;;) {
        HANDLE a=CreateFileA(answer,GENERIC_READ,FILE_SHARE_READ,0,OPEN_EXISTING,0,0);
        if(a && a!=INVALID_HANDLE_VALUE) {
            DWORD got=0;ok=ReadFile(a,disk_answer,NCX_LIST_MAX+1,&got,0);CloseHandle(a);
            unsigned first=0;
            int r=ok && got<=NCX_LIST_MAX?ncx_havedisk_answer_parse(disk_answer,got,cls,&notify_list,&first):-1;
            if(r!=-2) {
                DeleteFileA(answer);
                w32_diag("ndhelper","have-disk",r>0?"ended":r?"failed":"cancel");
                if(r<=0) return r;
                const char *chosen=notify_list.slot[first].id;size_t k=0;
                while(chosen[k] && k+1<NCX_TEXT) { id[k]=chosen[k];k++; }
                id[k]=0;return 1;
            }
        }
        Sleep(100);
    }
}
static int select_once(unsigned cls,void *window,char id[NCX_TEXT]);
static int n_select(void *ctx,unsigned cls,void *window,char id[NCX_TEXT])
{
    (void)ctx;
    for(;;) {
        int r=select_once(cls,window,id);
        if(r!=SELECT_DISK_RESULT) return r;
        r=have_disk(cls,id);
        if(r) return r;           /* the disk's component, or a failure */
    }
}
static int select_once(unsigned cls,void *window,char id[NCX_TEXT])
{
    selection.count=0;selection.chosen=0;
    for(unsigned i=0;i<notify_list.slots;i++) {
        if(notify_list.used[i] || notify_list.slot[i].cls!=cls) continue;
        int seen=0;
        for(unsigned k=0;k<selection.count;k++) {
            const char *a=selection.item[k]->id,*b=notify_list.slot[i].id;size_t n=0;
            while(a[n] && a[n]==b[n]) n++;
            if(!a[n] && !b[n]) seen=1;
        }
        if(!seen) selection.item[selection.count++]=&notify_list.slot[i];
    }
    /* No component prepared: the disk is the only source, as Windows' Select
     * dialog offers Have Disk with an empty list. */
    if(!selection.count && MessageBoxA(window,"No network component of this type is ready to install. Install one from a disk?",
                                       "Select Network Component",0x24u)!=6) return 0;   /* MB_YESNO|MB_ICONQUESTION; IDYES */
    if(!selection.count) return SELECT_DISK_RESULT;
    static uint8_t dialog[1024];size_t at=0;
    at=put_dword(dialog,at,0x80c80080u);at=put_dword(dialog,at,0);         /* WS_POPUP|WS_CAPTION|WS_SYSMENU|DS_MODALFRAME */
    at=put_word(dialog,at,4);at=put_word(dialog,at,20);at=put_word(dialog,at,20);at=put_word(dialog,at,220);at=put_word(dialog,at,120);
    at=put_word(dialog,at,0);at=put_word(dialog,at,0);at=put_text(dialog,at,"Select Network Component");
    at=put_item(dialog,at,0x00a10001u,8,8,204,84,SELECT_LIST,0x0083,"");    /* LBS_NOTIFY|WS_VSCROLL|WS_BORDER */
    at=put_item(dialog,at,0x00010000u,8,98,64,14,SELECT_HAVE_DISK,0x0080,"Have Disk...");
    at=put_item(dialog,at,0x00010001u,104,98,50,14,1,0x0080,"OK");          /* BS_DEFPUSHBUTTON|WS_TABSTOP */
    at=put_item(dialog,at,0x00010000u,162,98,50,14,2,0x0080,"Cancel");
    intptr_t r=DialogBoxIndirectParamA(0,dialog,window,(void *)select_proc,0);
    if(r<0) return -1;
    if(r==SELECT_DISK_RESULT) return SELECT_DISK_RESULT;
    if(!r || (uintptr_t)r>selection.count) return 0;
    const char *chosen=selection.item[r-1]->id;size_t n=0;
    while(chosen[n] && n+1<NCX_TEXT) { id[n]=chosen[n];n++; }
    id[n]=0;return 1;
}
static void *notify_factory;
typedef int32_t (W32API *create_fn)(void *,void *,const GUID *,void **);
typedef int32_t (W32API *class_object_fn)(const GUID *,const GUID *,void **);
typedef uint32_t (W32API *release_fn)(void *);
/* A new instance of the notify object's class (CoCreateInstance). */
static void *n_create(void *ctx)
{
    (void)ctx;void *object=0;
    if(!notify_factory || ((create_fn)(*(void *const *const *)notify_factory)[3])(notify_factory,0,(const GUID *)(const void *)&NCX_IID_IUnknown,&object)<0) return 0;
    return object;
}
/* fx-ndis round 32 (agent I): another listed component's own notify object
 * (the list's N line: its verified DLL and Ndi\ClsID), created as
 * CoCreateInstance creates an in-process server and as the round-31 run
 * creates component 0's: LoadLibrary, DllGetClassObject,
 * IClassFactory::CreateInstance. Each DLL loads once (its class factory is
 * kept until the helper ends, as COM keeps a server loaded while it is
 * referenced); a step that fails is logged by name (load-dll, entry-point,
 * class-object, create-instance) and the component has no property UI. */
static struct { HMODULE module; void *factory; uint8_t tried; } other_notify[NCX_COMPONENTS];
static void *n_create_for(void *ctx,unsigned index)
{
    if(!index) return n_create(ctx);
    if(index>=NCX_COMPONENTS || index>=notify_list.count || !notify_list.notify[index].present) return 0;
    if(!other_notify[index].tried) {
        other_notify[index].tried=1;
        HMODULE module=LoadLibraryA(notify_list.notify[index].dll);
        if(!module) { w32_diag("ndhelper","component-load-dll","failed");return 0; }
        class_object_fn get=(class_object_fn)GetProcAddress(module,"DllGetClassObject");
        void *factory=0;
        if(!get) { w32_diag("ndhelper","component-entry-point","failed");FreeLibrary(module);return 0; }
        if(get((const GUID *)(const void *)&notify_list.notify[index].clsid,(const GUID *)(const void *)&NCX_IID_IClassFactory,&factory)<0 || !factory) {
            w32_diag("ndhelper","component-class-object","failed");FreeLibrary(module);return 0;
        }
        other_notify[index].module=module;other_notify[index].factory=factory;
    }
    void *factory=other_notify[index].factory,*object=0;
    if(!factory || ((create_fn)(*(void *const *const *)factory)[3])(factory,0,(const GUID *)(const void *)&NCX_IID_IUnknown,&object)<0 || !object) {
        if(factory) w32_diag("ndhelper","component-create-instance","failed");
        return 0;
    }
    return object;
}
/* The driver is not running during its installation: the reconfiguration
 * is recorded; the protocol reads the new values when it binds. */
static ncx_hresult n_reconfig(void *ctx,uint32_t layer,const char *upper,const char *lower,const void *data,uint32_t bytes)
{ (void)ctx;(void)layer;(void)upper;(void)lower;(void)data;(void)bytes;w32_diag("ndhelper","notify-reconfig","ended");return NCX_S_OK; }
/* fx-ndis round 33 (agent D, lead decision 5): the component whose notify
 * object runs (W32R_CAPTURE_OWNER): what it writes is that component's
 * setting, recorded under it. A refusal is logged; the writes then stay the
 * run's own (an older broker). */
static void n_owner(void *ctx,const struct ncx_guid *instance)
{
    (void)ctx;
    uint32_t e=instance?capture(W32R_CAPTURE_OWNER,0,instance,16):capture(W32R_CAPTURE_OWNER,0,0,0);
    if(e) w32_diag("ndhelper","component-owner","failed");
}
static void notify_finish(const char *what,uint32_t status,HMODULE module,int com)
{
    w32_diag("ndhelper",what,status==4?"cancel":status?"failed":"ended");
    if(notify_factory) { ((release_fn)(*(void *const *const *)notify_factory)[2])(notify_factory);notify_factory=0; }
    /* Round 32 (agent I): the other components' servers. */
    for(unsigned i=0;i<NCX_COMPONENTS;i++) {
        if(other_notify[i].factory) ((release_fn)(*(void *const *const *)other_notify[i].factory)[2])(other_notify[i].factory);
        if(other_notify[i].module) FreeLibrary(other_notify[i].module);
        other_notify[i].factory=0;other_notify[i].module=0;
    }
    if(module) FreeLibrary(module);
    if(com) CoUninitialize();
    ExitProcess(status);
}
static void notify_run(void)
{
    HANDLE f=CreateFileA(run.command.list,GENERIC_READ,FILE_SHARE_READ,0,OPEN_EXISTING,0,0);
    if(!f || f==INVALID_HANDLE_VALUE) notify_finish("notify-list",3,0,0);
    DWORD got=0;BOOL ok=ReadFile(f,list_text,NCX_LIST_MAX+1,&got,0);CloseHandle(f);
    if(!ok || got>NCX_LIST_MAX || ncx_list_parse(list_text,got,&notify_list)) notify_finish("notify-list",3,0,0);
    struct ncx_ops ops={.alloc=n_alloc,.free=n_free,.open_key=n_open,.widen=n_widen,.narrow=n_narrow,.install=n_install,
                        .deinstall=n_deinstall,.reconfig=n_reconfig,.sheet=n_sheet,.destroy_page=n_destroy,.select=n_select,
                        .create=n_create,.create_for=n_create_for,.owner=n_owner};
    if(ncx_session_init(&notify_session,&ops,notify_list.component,notify_list.count)) notify_finish("notify-list",3,0,0);
    if(capture(W32R_CAPTURE_JOIN,0,run.command.token,NDH_TOKEN)) notify_finish("join",2,0,0);
    /* The class installer's own part first (the INF's registry), then the
     * notify object (Windows XP netcfgx: the component's INF sections, then
     * INetCfgComponentSetup::Install). A removal runs the object first and
     * then removes the component's keys. */
    if(!run.command.removal && (capture(W32R_CAPTURE_PHASE,DIF_REGISTER_COINSTALLERS,0,0) || capture(W32R_CAPTURE_PHASE,DIF_INSTALLDEVICE,0,0)))
        notify_finish("notify-registry",1,0,0);
    int com=CoInitialize(0)>=0;
    HMODULE module=LoadLibraryA(run.command.dll[0]);
    if(!module) notify_finish("load-dll",2,0,com);
    class_object_fn get=(class_object_fn)GetProcAddress(module,"DllGetClassObject");
    if(!get) notify_finish("entry-point",2,module,com);
    struct ncx_guid clsid;void *factory=0,*object=0;
    if(!ncx_guid_parse(run.command.clsid,&clsid) || get((const GUID *)(const void *)&clsid,(const GUID *)(const void *)&NCX_IID_IClassFactory,&factory)<0 || !factory)
        notify_finish("class-object",2,module,com);
    int32_t made=((create_fn)(*(void *const *const *)factory)[3])(factory,0,(const GUID *)(const void *)&NCX_IID_IUnknown,&object);
    notify_factory=factory;                          /* round 32: RaisePropertyUi's new instances */
    if(made<0 || !object) notify_finish("create-instance",2,module,com);
    struct ncx_trace trace;
    /* Round 32: the component's properties, or the removal of a component
     * it installed (a virtual adapter), named by its instance GUID. */
    if(run.command.notify>=3) {
        struct ncx_guid target;int index=-1;
        if(run.command.target[0]) {
            if(!ncx_guid_parse(run.command.target,&target)) notify_finish("notify-list",3,module,com);
            for(unsigned i=1;i<notify_session.count;i++) if(ncx_guid_equal(&notify_session.desc[i].instance,&target)) index=(int)i;
            if(index<0) notify_finish("notify-target",3,module,com);
        }
        uint32_t status;const char *what;
        if(run.command.notify==3) {
            struct ncx_property_trace pages;
            ncx_hresult r=ncx_run_properties(&notify_session,object,0,index,&pages);
            status=r<0 || pages.result<0?1u:pages.result==1?0u:4u;what="properties";
        } else {
            ncx_hresult r=ncx_run_component_removal(&notify_session,object,(unsigned)index,&trace);
            status=r<0?1u:0u;what="deinstall";
        }
        ((release_fn)(*(void *const *const *)object)[2])(object);
        notify_finish(what,status,module,com);
    }
    ncx_hresult outcome=run.command.removal?ncx_run_remove(&notify_session,object,&trace):
                                            ncx_run_install(&notify_session,object,NCX_NSF_POSTSYSINSTALL,&trace);
    ((release_fn)(*(void *const *const *)object)[2])(object);
    if(outcome>=0 && run.command.removal && capture(W32R_CAPTURE_PHASE,DIF_REMOVE,0,0)) outcome=NCX_E_FAIL;
    notify_finish(run.command.removal?"unnotify":"notify",outcome<0?1:0,module,com);
}
void W32API entry(void)
{
    if(ndh_parse(GetCommandLineA(),&run.command)) finish("command-line",2);
    if(run.command.notify) notify_run();
    /* The view first: every registry request from here on is the capture's. */
    if(capture(W32R_CAPTURE_JOIN,0,run.command.token,NDH_TOKEN)) finish("join",2);
    /* Each DLL as SetupAPI loads it (Wine call_coinstallers: LoadLibrary,
     * then GetProcAddress of the entry); a DLL that cannot load or lacks its
     * entry is ERROR_INVALID_COINSTALLER for the whole installation. */
    for(unsigned i=0;i<run.command.count;i++) {
        run.module[i]=LoadLibraryA(run.command.dll[i]);
        if(!run.module[i]) finish("load-dll",2);
        run.entry[i]=(coinstaller)GetProcAddress(run.module[i],run.command.entry[i]);
        if(!run.entry[i]) finish("entry-point",2);
    }
    run.set=SetupDiCreateDeviceInfoList(&net_class,0);
    if(!run.set || run.set==INVALID_HANDLE_VALUE) finish("device-set",3);
    fill(&run.device,0,sizeof(run.device));run.device.cbSize=sizeof(run.device);
    if(!SetupDiOpenDeviceInfoA(run.set,run.command.instance,0,0,&run.device)) finish("device-open",3);
    /* A removal selects no driver (DIF_REMOVE needs none). */
    if(!run.command.removal) select_driver();
    /* Round 14 (lead decision 8): each co-installer takes part in the
     * requests its CoInstallers32 origin gives it (dif.c). */
    struct dif_ops ops={.ctx=&run,.count=run.command.count,.phases=run.command.phase,.call=call,.handler=handler};
    struct dif_trace traces[DIF_SEQUENCE];unsigned ran=0;
    uint32_t outcome=dif_run_sequence(&ops,(int)run.command.removal,traces,&ran);
    finish(run.command.removal?"remove":"install",outcome?1:0);
}
