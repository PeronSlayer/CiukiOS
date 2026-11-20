/* Windows installable-driver lifecycle used by Multimedia Properties.
 * DriverProc is called without the table lock, with a real generation-bound
 * HDRVR. A driver can query its module during OPEN/configuration. No callback
 * is invoked after a successful CloseDriver. SPDX-License-Identifier: MIT */
#include <w32/base.h>
#ifndef W32_HOST_MODEL
#define IMPORT __declspec(dllimport)
#else
#define IMPORT
#endif
IMPORT void *W32API LoadLibraryA(const char *);
IMPORT void *W32API GetProcAddress(void *,const char *);
IMPORT int W32API FreeLibrary(void *);
IMPORT void W32API Sleep(uint32_t);
typedef intptr_t (W32API *driver_proc)(uintptr_t,uintptr_t,uint32_t,uintptr_t,uintptr_t);
struct driver {void *module;driver_proc proc;uintptr_t id,token;unsigned state,refs;};
static struct driver drivers[16];static uint32_t sequence;static unsigned gate;
static void lock(void) {while(__atomic_exchange_n(&gate,1,__ATOMIC_ACQUIRE))Sleep(0);}
static void unlock(void) {__atomic_store_n(&gate,0,__ATOMIC_RELEASE);}
static struct driver *find(uintptr_t token)
{unsigned slot=(unsigned)(token&255u);if(!slot || slot>16)return NULL;struct driver *d=&drivers[slot-1];return d->state && d->token==token ? d : NULL;}
uintptr_t W32API GetDriverModuleHandle(uintptr_t token)
{lock();struct driver *d=find(token);uintptr_t module=d ? (uintptr_t)d->module : 0;unlock();return module;}
uintptr_t W32API DrvGetModuleHandle(uintptr_t token) {return GetDriverModuleHandle(token);}
intptr_t W32API DefDriverProc(uintptr_t id,uintptr_t token,uint32_t message,uintptr_t p1,uintptr_t p2)
{(void)id;(void)token;(void)p1;(void)p2;return message==1 || message==2 || message==3 || message==4 || message==5 || message==6 ? 1 : 0;}
static int path_utf8(const WCHAR *s,char out[1024])
{
    if(!s)return 0;unsigned at=0;
    for(unsigned i=0;s[i];i++) {
        if(i>=259)return 0;uint32_t c=s[i];
        if(c>=0xd800 && c<=0xdbff) {uint32_t low=s[++i];if(low<0xdc00 || low>0xdfff)return 0;c=65536+((c-0xd800)<<10)+low-0xdc00;}
        else if(c>=0xdc00 && c<=0xdfff)return 0;
        unsigned n=c<128 ? 1 : c<2048 ? 2 : c<65536 ? 3 : 4;if(at+n>=1024)return 0;
        if(n==1)out[at++]=(char)c;else {out[at++]=(char)((n==2 ? 0xc0 : n==3 ? 0xe0 : 0xf0)|(c>>(6*(n-1))));for(unsigned k=n-1;k;k--)out[at++]=(char)(0x80|((c>>(6*(k-1)))&63));}
    }
    out[at]=0;return at!=0;
}
/* Opening and closing callbacks share this retirement transaction. A failed
 * secondary OPEN may itself become the last instance while another CLOSE
 * callback succeeds. Count in-flight callbacks until their verdict. */
static void retire(struct driver *d,int loaded)
{
    void *module=d->module;driver_proc proc=d->proc;uintptr_t token=d->token;
    lock();d->state=4;unsigned last=1;
    for(unsigned i=0;i<16;i++)if(drivers[i].module==module && drivers[i].state && drivers[i].state!=4)last=0;
    unlock();
    if(loaded && last) {proc(0,token,5,0,0);proc(0,token,6,0,0);}
    FreeLibrary(module);lock();*d=(struct driver){0};unlock();
}
uintptr_t W32API OpenDriver(const WCHAR *name,const WCHAR *section,intptr_t parameter)
{
    /* An absolute module name bypasses SYSTEM.INI aliases. The Control Panel
     * passes the verified installed path. Unknown aliases fail in LoadLibrary. */
    (void)section;char path[1024];if(!path_utf8(name,path))return 0;
    void *module=LoadLibraryA(path);if(!module)return 0;
    driver_proc proc=(driver_proc)GetProcAddress(module,"DriverProc");if(!proc) {FreeLibrary(module);return 0;}
    lock();unsigned first=1;
    for(unsigned i=0;i<16;i++)if(drivers[i].module==module && drivers[i].state) {
        if(drivers[i].state!=2) {unlock();FreeLibrary(module);return 0;}first=0;
    }
    struct driver *d=NULL;
    for(unsigned i=0;i<16;i++)if(!drivers[i].state) {d=&drivers[i];uint32_t serial=++sequence;if(!(serial&0xffffffu))serial=++sequence;*d=(struct driver){.module=module,.proc=proc,.token=((uintptr_t)(serial&0xffffffu)<<8)|(i+1),.state=1};break;}
    unlock();if(!d) {FreeLibrary(module);return 0;}
    uintptr_t token=d->token;int loaded=!first || proc(0,token,1,0,0)!=0;
    if(loaded) {if(first)proc(0,token,2,0,0);d->id=(uintptr_t)proc(0,token,3,0,(uintptr_t)parameter);}
    if(!loaded || !d->id) {
        retire(d,loaded);return 0;
    }
    lock();d->state=2;unlock();return token;
}
/* OpenDriverA: the ANSI entry of OpenDriver (Wine 10.0 dlls/winmm/driver.c OpenDriverA widens both strings
 * with MultiByteToWideChar(CP_ACP) and calls OpenDriver; byte-to-UTF-16 widening is the CP_ACP result for
 * the ASCII and Latin-1 names a Windows 98 driver path uses). A longer name than 259 characters fails. */
uintptr_t W32API OpenDriverA(const char *name,const char *section,intptr_t parameter)
{
    (void)section;WCHAR wide[260];if(!name)return 0;
    unsigned i=0;for(;name[i];i++) {if(i>=259)return 0;wide[i]=(unsigned char)name[i];}
    wide[i]=0;return OpenDriver(wide,NULL,parameter);
}
intptr_t W32API SendDriverMessage(uintptr_t token,uint32_t message,uintptr_t p1,uintptr_t p2)
{
    lock();struct driver *d=find(token);if(!d || d->state!=2) {unlock();return 0;}
    d->refs++;driver_proc proc=d->proc;uintptr_t id=d->id;unlock();
    intptr_t result=proc(id,token,message,p1,p2);lock();d->refs--;unlock();return result;
}
intptr_t W32API CloseDriver(uintptr_t token,uintptr_t p1,uintptr_t p2)
{
    lock();struct driver *d=find(token);if(!d || d->state!=2 || d->refs) {unlock();return 0;}d->state=3;
    driver_proc proc=d->proc;uintptr_t id=d->id;
    unlock();
    intptr_t result=proc(id,token,4,p1,p2);if(!result) {lock();d->state=2;unlock();return 0;}
    retire(d,1);return result;
}
/* fx-gap61 w32r4: GetDriverFlags (Wine 10.0 dlls/winmm/driver.c): an open
 * driver answers WINE_GDF_EXIST (0x80000000) with its external flag bits
 * (none are set by OpenDriver here), anything else 0. */
uint32_t W32API GetDriverFlags(uintptr_t token)
{lock();struct driver *d=find(token);uint32_t flags=d && d->state==2 ? 0x80000000u : 0;unlock();return flags;}
