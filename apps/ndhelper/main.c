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
 * 3 the device or its driver could not be opened. Each run logs its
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
void W32API entry(void)
{
    if(ndh_parse(GetCommandLineA(),&run.command)) finish("command-line",2);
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
