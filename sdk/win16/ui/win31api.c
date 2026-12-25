/* fx-win16beta: the KERNEL, USER, SHELL, GDI and MMSYSTEM imports the import-closure scan of Windows 3.1's own programs
 * (PROGMAN, WINFILE, WRITE, CARDFILE, PBRUSH, TERMINAL, SOUNDREC, PACKAGER, CLOCK, CONTROL, SETUP, the accessories)
 * and of Windows 98 SE's 16-bit programs (MSGSRV32, WINFILE, the Mwave and network tools) found unbound after
 * win98api.c. Each follows the Wine 10.0 16-bit module named at it (dlls/krnl386.exe16, user.exe16, shell.dll16,
 * gdi.exe16, mmsystem.dll16; read only, nothing copied). Where Wine has no implementation, the behaviour of Windows 98
 * SE's KRNL386.EXE/USER.EXE/GDI.EXE of the owner's media was observed for interoperability (return values, argument
 * bytes, accepted flags, call order) and is recorded as facts in the comment; no Microsoft code was translated: the
 * code here is written from those facts, the Windows 3.1 SDK and Wine.
 * SPDX-License-Identifier: MIT */
#include "internal.h"

#define NATIVE(dll,symbol,ret,params) \
    uintptr_t address=c->ops.resolve(c->opaque,dll,symbol); \
    if(!address)return w16ui_fail(c,127,"win16-native-export-missing"); \
    typedef ret (W32API *function) params; function call=(function)address
static int dos(struct w16ui *c,struct w16ui_dos_regs *r) {
    if(!c->ops.task_dos || !c->ops.task_dos(c->opaque,r)){r->flags|=1u;r->ax=31;}
    return !(r->flags&1u);
}

/* ------------------------------------------------------------------ KERNEL */
static int kernel(struct w16ui *c,const struct w16ui_export *e,const uint32_t *a,struct w16ui_scope *s,uintptr_t *out) {
    *out=0;
    switch(e->ordinal) {
    case 76: {   /* DeletePathName(LPCSTR): observed in Windows 98 SE: the file is deleted with DOS function 4100h
        and the answer is 0 when DOS deletes it, HFILE_ERROR (-1) when DOS refuses. The name goes to the task's DOS
        session in the OEM code page, as KERNEL.DeleteFile (win98api.c) sends it. */
        const char *ansi=a[0]?w16ui_scope_string(c,s,a[0],0):0;
        if(!ansi){*out=0xffffu;return a[0]==0;}
        unsigned n=0;while(ansi[n])n++;
        if(n>=260){*out=0xffffu;return 1;}
        char *oem=w16ui_scope_block(c,s,n+1);if(!oem)return 0;
        {NATIVE("user32.dll","CharToOemBuffA",int,(const char *,char *,uint32_t));for(unsigned i=0;i<=n;i++)oem[i]=ansi[i];call(ansi,oem,n);oem[n]=0;}
        uint32_t block;
        if(!c->ops.temporary || !c->ops.temporary(c->opaque,n+1,&block))return w16ui_fail(c,8,"win16-file-name-block");
        int ok=w16ui_write(c,block,oem,n+1);
        struct w16ui_dos_regs r={.ax=0x4100,.ds=(uint16_t)(block>>16),.dx=(uint16_t)block};
        if(ok)ok=dos(c,&r)?1:2;
        c->ops.free_temporary(c->opaque,block);
        if(!ok)return 0;
        *out=ok==1?0:0xffffu;return 1;
    }
    case 319: return 1;   /* FlushCachedFileHandle(HMODULE): in Windows 98 SE it closes the file handle the loader keeps
        open for loading a module's segments; this loader keeps each module's image in memory and holds no handle. */
    case 432: {   /* FileTimeToLocalFileTime: Windows 98 SE forwards it to KERNEL32's FileTimeToLocalFileTime */
        uint32_t times[2],local[2];
        if(!a[0] || !a[1] || !w16ui_read(c,a[0],times,8)){*out=0;return 1;}
        NATIVE("kernel32.dll","FileTimeToLocalFileTime",int,(const uint32_t *,uint32_t *));
        if(!call(times,local)){*out=0;return 1;}
        if(!w16ui_write(c,a[1],local,8))return 0;
        *out=1;return 1;
    }
    }
    return w16ui_fail(c,50,"win16-win31-kernel-export");
}

/* ------------------------------------------------------------------ USER: installable drivers */
/* Windows 3.1 installable drivers (USER.250-257; Windows 3.1 SDK "Installable Drivers"): OpenDriver loads the driver
 * module and sends its DriverProc(DWORD dwDriverID, HDRVR hDriver, UINT msg, LPARAM, LPARAM) (Pascal) DRV_LOAD and
 * DRV_ENABLE on the module's first instance, then DRV_OPEN for the instance, whose answer is its dwDriverID; CloseDriver
 * sends DRV_CLOSE, and DRV_DISABLE and DRV_FREE on the module's last instance. Ported from Wine 10.0
 * dlls/mmsystem.dll16/driver.c (DrvOpen16, DRIVER_TryOpenDriver16, DRIVER_AddToList, DRIVER_RemoveFromList,
 * DrvClose16, DrvGetModuleHandle16), whose USER.250-257 rows are stubs. Deviation from Wine, as Windows: each
 * OpenDriver's module use is released by its CloseDriver (Wine's DrvClose16 never frees the library). The list is one
 * per Win16 group, as every program of the group shares USER.
 * The list has no fixed bound: its storage comes from the group's heap (the bridge allocator) and doubles when it is
 * full, so only the group's memory limits it, besides the 16-bit handle space (65535 instances). When it cannot grow,
 * OpenDriver returns NULL, its documented failure (Windows 3.1 SDK, OpenDriver: "NULL if the function fails"), before
 * the module loads, or after DRV_LOAD/DRV_ENABLE with DRV_DISABLE/DRV_FREE sent back when that first instance was the
 * module's only one. */
struct driver16 {uint16_t handle,module;uint32_t proc,id;char alias[128];};
static struct driver16 *driver_list;   /* in open order (Wine lpDrvItemList) */
static unsigned driver_count,driver_capacity;
static uint16_t driver_counter;
static void driver_storage_release(struct w16ui *c) {
    if(driver_list && c->ops.release)c->ops.release(c->opaque,driver_list);
    driver_list=0;driver_capacity=0;driver_count=0;
}
void w16ui_win31_shutdown(struct w16ui *c) {driver_storage_release(c);}   /* forced teardown: no DriverProc runs */
/* Room for one more instance: 1, or 0 when the group's heap cannot hold the grown list (the old list stays). */
static int driver_room(struct w16ui *c) {
    if(driver_count<driver_capacity)return 1;
    if(driver_count>=0xffffu || !c->ops.allocate || !c->ops.release)return 0;
    unsigned capacity=driver_capacity?driver_capacity*2u:16u;
    if(capacity>0xffffu)capacity=0xffffu;
    struct driver16 *grown=c->ops.allocate(c->opaque,capacity*(uint32_t)sizeof(*grown));
    if(!grown)return 0;
    for(unsigned n=0;n<driver_count;n++)grown[n]=driver_list[n];
    if(driver_list)c->ops.release(c->opaque,driver_list);
    driver_list=grown;driver_capacity=capacity;w16ui_win31_shutdown_hook=w16ui_win31_shutdown;
    return 1;
}
static int driver_find(uint16_t handle) {
    for(unsigned n=0;handle && n<driver_count;n++)if(driver_list[n].handle==handle)return (int)n;
    return -1;
}
static unsigned driver_module_uses(uint16_t module) {
    unsigned n=0;for(unsigned k=0;k<driver_count;k++)n+=driver_list[k].module==module;return n;
}
/* DRIVER_SendMessage: the DriverProc's Pascal words, first argument pushed first; DX:AX is the answer. */
static int driver_send(struct w16ui *c,const struct driver16 *d,uint16_t message,uint32_t p1,uint32_t p2,uint32_t *result) {
    const uint16_t words[8]={(uint16_t)(d->id>>16),(uint16_t)d->id,d->handle,message,(uint16_t)(p1>>16),(uint16_t)p1,
        (uint16_t)(p2>>16),(uint16_t)p2};
    *result=0;
    if(!c->ops.invoke_words)return w16ui_fail(c,50,"win16-driver-procedure-unbound");
    if(c->ops.invoke_words(c->opaque,d->proc,0,words,8,2 /* W16_RET_LONG */,result))return 1;
    return c->error?0:w16ui_fail(c,1114,"win16-driver-procedure");
}
/* DRIVER_RemoveFromList: out of the list, DRV_DISABLE and DRV_FREE when it was the module's last instance, then the
 * module use released. SEND 0 skips the messages (a DriverProc that faulted is not entered again). Entries are found
 * by handle after every 16-bit call: a DriverProc may open or close drivers itself, which moves the list. */
static int driver_remove(struct w16ui *c,uint16_t handle,int send) {
    int at=driver_find(handle);if(at<0)return 1;
    struct driver16 d=driver_list[at];d.id=0;
    int last=driver_module_uses(d.module)==1;
    for(unsigned k=(unsigned)at;k+1<driver_count;k++)driver_list[k]=driver_list[k+1];
    if(!--driver_count)driver_storage_release(c);
    uint32_t ignored;int ok=1;
    if(send && last)ok=driver_send(c,&d,5 /* DRV_DISABLE */,0,0,&ignored) && driver_send(c,&d,6 /* DRV_FREE */,0,0,&ignored);
    if(c->ops.driver_free)(void)c->ops.driver_free(c->opaque,d.module);
    return ok;
}
/* DRIVER_TryOpenDriver16: FILE is "module [parameters]"; the parameters go to DRV_OPEN as lParam1, a far pointer to
 * the text after the file name (Windows 3.1 DDK, DRV_OPEN; Wine passes a flat pointer there). 1 with *handle 0 when
 * the module does not load, has no DRIVERPROC, or refuses DRV_LOAD or DRV_OPEN; 0 only for a bridge failure. */
static int driver_try_open_list(struct w16ui *,char *,const char *,uint32_t,uint16_t *);
static int driver_try_open(struct w16ui *c,char *file,const char *alias,uint32_t lparam2,uint16_t *handle) {
    int ok=driver_try_open_list(c,file,alias,lparam2,handle);
    if(!driver_count)driver_storage_release(c);   /* a refused open keeps no storage */
    return ok;
}
static int driver_try_open_list(struct w16ui *c,char *file,const char *alias,uint32_t lparam2,uint16_t *handle) {
    *handle=0;
    char *parameters=0;
    for(char *p=file;*p;p++)if(*p==' '){*p=0;parameters=p+1;while(*parameters==' ')parameters++;if(!*parameters)parameters=0;break;}
    if(!file[0])return 1;
    if(!c->ops.driver_load)return w16ui_fail(c,50,"win16-driver-load-unbound");
    if(!driver_room(c)){if(c->ops.diagnostic)c->ops.diagnostic(c->opaque,"win16-driver-list-memory",8);return 1;}
    uint16_t module=0;uint32_t proc=0,error=c->ops.driver_load(c->opaque,file,&module,&proc);
    if(error){if(c->ops.diagnostic)c->ops.diagnostic(c->opaque,"win16-driver-load",error);return 1;}
    struct driver16 d={.module=module,.proc=proc};
    do driver_counter++;while(!driver_counter || driver_find(driver_counter)>=0);
    d.handle=driver_counter;
    unsigned n=0;for(;alias[n] && n+1<sizeof(d.alias);n++)d.alias[n]=alias[n];d.alias[n]=0;
    uint32_t answer;int first=!driver_module_uses(module);
    if(first) {   /* DRIVER_AddToList: the module's first instance */
        if(!driver_send(c,&d,1 /* DRV_LOAD */,0,0,&answer)){(void)c->ops.driver_free(c->opaque,module);return 0;}
        if(answer!=1 /* DRV_SUCCESS */){(void)c->ops.driver_free(c->opaque,module);return 1;}
        if(!driver_send(c,&d,2 /* DRV_ENABLE */,0,0,&answer)){(void)c->ops.driver_free(c->opaque,module);return 0;}
    }
    if(!driver_room(c)) {   /* its DriverProc filled the list during DRV_LOAD or DRV_ENABLE and it cannot grow */
        int ok=1;
        if(first && !driver_module_uses(module))
            ok=driver_send(c,&d,5 /* DRV_DISABLE */,0,0,&answer) && driver_send(c,&d,6 /* DRV_FREE */,0,0,&answer);
        (void)c->ops.driver_free(c->opaque,module);
        if(c->ops.diagnostic)c->ops.diagnostic(c->opaque,"win16-driver-list-memory",8);
        return ok;
    }
    driver_list[driver_count++]=d;
    uint32_t text=0;int ok=1;
    if(parameters) {
        unsigned length=0;while(parameters[length])length++;
        if(!c->ops.temporary || !c->ops.temporary(c->opaque,length+1,&text))ok=w16ui_fail(c,8,"win16-driver-parameters");
        else ok=w16ui_write(c,text,parameters,length+1);
    }
    if(ok)ok=driver_send(c,&d,3 /* DRV_OPEN */,text,lparam2,&answer);
    if(text)c->ops.free_temporary(c->opaque,text);
    if(!ok){(void)driver_remove(c,d.handle,0);return 0;}
    int at=driver_find(d.handle);
    if(at<0)return 1;   /* its DriverProc closed it during DRV_OPEN */
    driver_list[at].id=answer;
    if(!answer)return driver_remove(c,d.handle,1);
    *handle=d.handle;return 1;
}
static int installable_driver(struct w16ui *c,const struct w16ui_export *e,const uint32_t *a,struct w16ui_scope *s,uintptr_t *out) {
    *out=0;
    switch(e->ordinal) {
    case 251: {   /* SendDriverMessage(hDriver, msg, lParam1, lParam2): 0 for a handle that is not open */
        int at=driver_find((uint16_t)a[0]);if(at<0)return 1;
        const struct driver16 d=driver_list[at];uint32_t answer;
        if(!driver_send(c,&d,(uint16_t)a[1],a[2],a[3],&answer))return 0;
        *out=answer;return 1;
    }
    case 252: {   /* OpenDriver(name, section, lParam2) (DrvOpen16): with no section the name is first a module file,
        then a key of SYSTEM.INI [Drivers]; with a section, a key of that section. The value is "file [parameters]". */
        const char *name=a[0]?w16ui_scope_string(c,s,a[0],0):0,*section=a[1]?w16ui_scope_string(c,s,a[1],0):0;
        if((a[0] && !name) || (a[1] && !section))return 0;
        if(!name || !name[0])return 1;
        char file[128];uint16_t handle=0;
        if(!section) {
            unsigned n=0;while(name[n] && n+1<sizeof(file)){file[n]=name[n];n++;}file[n]=0;
            if(!driver_try_open(c,file,name,a[2],&handle))return 0;
            if(handle){*out=handle;return 1;}
            section="Drivers";
        }
        NATIVE("kernel32.dll","GetPrivateProfileStringA",uint32_t,(const char *,const char *,const char *,char *,uint32_t,const char *));
        if(call(section,name,"",file,sizeof(file),"SYSTEM.INI") && !driver_try_open(c,file,name,a[2],&handle))return 0;
        *out=handle;return 1;
    }
    case 253: {   /* CloseDriver(hDriver, lParam1, lParam2) (DrvClose16): TRUE once the instance is closed */
        int at=driver_find((uint16_t)a[0]);if(at<0)return 1;
        uint32_t ignored;const struct driver16 d=driver_list[at];
        if(!driver_send(c,&d,4 /* DRV_CLOSE */,a[1],a[2],&ignored)){(void)driver_remove(c,d.handle,0);return 0;}
        if(!driver_remove(c,d.handle,1))return 0;   /* nothing when its DriverProc closed it itself */
        *out=1;return 1;
    }
    case 254: {   /* GetDriverModuleHandle(hDriver) (DrvGetModuleHandle16) */
        int at=driver_find((uint16_t)a[0]);if(at>=0)*out=driver_list[at].module;return 1;
    }
    case 255: {   /* DefDriverProc(dwDriverID, hDriver, msg, lParam1, lParam2), as observed in Windows 98 SE: an
        invalid hDriver (zero, or beyond USER's handles) is a parameter error ERR_BAD_HDRVR (6046h) answering DX:AX 0;
        otherwise it answers 1 for DRV_LOAD, DRV_ENABLE, DRV_DISABLE, DRV_FREE, DRV_INSTALL and message 10h, and 0 for
        every other message (DRV_POWER, 0Fh in the Windows SDK's MMSYSTEM.H and Wine 10.0 include/mmsystem.h, among
        them), DX 0, with no dialog (review r1 F5: re-observed on 2026-12-20 in Windows 98 SE USER.EXE's jump table,
        messages 1-10h; Windows 3.1 USER.EXE answers 1 only for 1, 2, 5, 6 and 9). Wine's DrvDefDriverProc16 shows a
        message box for DRV_CONFIGURE and answers DRV_SUCCESS for DRV_REMOVE; Windows answers 0 to both. Only the zero handle is refused here: USER's bound
        has no equivalent in this list (handles are 16-bit). */
        static const uint16_t yes=(1u<<1)|(1u<<2)|(1u<<5)|(1u<<6)|(1u<<9);
        unsigned message=(uint16_t)a[2];
        if(!(uint16_t)a[1])return 1;
        *out=message==16 || (message<16 && (yes>>message&1));return 1;
    }
    case 256: {   /* GetDriverInfo(hDriver, LPDRIVERINFOSTRUCT): the length word must be 134 (Windows 98 SE answers
        FALSE for any other); hDriver, hModule and the alias name, TRUE (Windows 3.1 SDK) */
        int at=driver_find((uint16_t)a[0]);uint16_t length;
        if(!a[1] || !w16ui_read(c,a[1],&length,2) || length!=134 || at<0)return 1;
        uint8_t info[134]={0};const struct driver16 *d=&driver_list[at];
        info[0]=134;info[2]=(uint8_t)d->handle;info[3]=(uint8_t)(d->handle>>8);info[4]=(uint8_t)d->module;info[5]=(uint8_t)(d->module>>8);
        for(unsigned n=0;n<sizeof(d->alias);n++)info[6+n]=(uint8_t)d->alias[n];
        if(!w16ui_write(c,a[1],info,sizeof(info)))return 0;
        *out=1;return 1;
    }
    case 257: {   /* GetNextDriver(hDriver, flags): the next open instance in open order, or the previous with
        GND_REVERSE (2); hDriver 0 starts at the first (or last); GND_FIRSTINSTANCEONLY (1) passes over instances of a
        module opened earlier (Windows 3.1 SDK). Windows 98 SE answers 0 for flags above 3. */
        uint32_t flags=a[1];
        if(flags&~3u)return 1;
        int reverse=(flags&2)!=0,at;
        if(!(uint16_t)a[0])at=reverse?(int)driver_count-1:0;
        else {at=driver_find((uint16_t)a[0]);if(at<0)return 1;at+=reverse?-1:1;}
        for(;at>=0 && at<(int)driver_count;at+=reverse?-1:1) {
            int earlier=0;
            if(flags&1)for(int k=0;k<at && !earlier;k++)earlier=driver_list[k].module==driver_list[at].module;
            if(!earlier){*out=driver_list[at].handle;return 1;}
        }
        return 1;
    }
    }
    return w16ui_fail(c,50,"win16-win31-driver-export");
}

/* ------------------------------------------------------------------ USER: DragObject */
/* DragObject (USER.464), ported from Wine 10.0 dlls/user.exe16/user.c DragObject16 and DRAG_QueryUpdate16, as
 * Windows 3.1 File Manager drags files and directories with it (Windows 3.1 SDK, "Dragging Objects": WM_QUERYDROPOBJECT,
 * WM_DRAGLOOP, WM_DRAGSELECT, WM_DRAGMOVE, WM_DROPOBJECT with a DRAGINFO far pointer in lParam). */
#define DRAG_FILE 0x454c4946u   /* 'FILE', DefWindowProc's WM_DROPOBJECT answer (Wine 10.0 win32u/defwnd.c) */
#define DRAGINFO_BYTES 18u      /* hWnd, hScope, wFlags, hList, hOfStruct, POINT16 pt, LONG l (Wine winuser16.h DRAGINFO16) */
/* DefWindowProc's drag answers (Wine 10.0 win32u/defwnd.c DefWindowProc): WM_QUERYDROPOBJECT is whether the window has
 * WS_EX_ACCEPTFILES (10h), WM_DROPOBJECT is DRAG_FILE; WM_BEGINDRAG, WM_DRAGLOOP, WM_DRAGSELECT and WM_DRAGMOVE 0. Used
 * for DefWindowProc16 too (special.c), whose 16->32 conversion declines these messages (messages.inc DROP). */
int w16ui_drag_default(struct w16ui *c,uintptr_t hwnd,unsigned message,uint32_t *result) {
    *result=0;
    if(message==0x22a)*result=DRAG_FILE;
    else if(message==0x22b){NATIVE("user32.dll","GetWindowLongA",LONG,(HWND,int));*result=(call((HWND)hwnd,-20)&0x10)!=0;}
    return 1;
}
/* SendMessage16 of a drag message. A window whose procedure is a 16-bit window procedure of this program gets the
 * message in its 16-bit form, the DRAGINFO far pointer in lParam, as SendMessage16 calls a 16-bit procedure directly
 * (Wine 10.0 user.exe16/message.c); these messages never go through USER32, where no 32-bit form of DRAGINFO exists.
 * Any other window (a native control, another program's window) answers as DefWindowProc does. */
static int drag_send(struct w16ui *c,uintptr_t hwnd,uint16_t message,uint16_t wparam,uint32_t lparam,uint32_t *result) {
    *result=0;
    if(!hwnd)return 1;
    NATIVE("user32.dll","GetWindowLongA",LONG,(HWND,int));
    uintptr_t procedure=(uint32_t)call((HWND)hwnd,-4);
    for(unsigned i=0;i<W16UI_CALLBACKS;i++) {
        const struct w16ui_callback *p=&c->callbacks[i];
        if(p->used!=1 || p->native!=procedure || p->owner!=c->owner || p->procedure_kind!=W16UI_PROC_WINDOW)continue;
        uint16_t window;if(!w16ui_handle16(c,W16UI_WINDOW,hwnd,&window))return 0;
        if(c->callback_depth>=W16UI_DEPTH)return w16ui_fail(c,8,"win16-callback-depth");
        if(!c->ops.enter16_typed && !c->ops.enter16)return w16ui_fail(c,50,"win16-callback-runtime-unbound-or-dying");
        const struct w16ui_message m={window,message,wparam,lparam};
        uint32_t farproc=p->farproc;uint16_t instance=p->instance;
        c->callback_depth++;
        int entered=c->ops.enter16_typed?c->ops.enter16_typed(c->opaque,farproc,instance,W16UI_PROC_WINDOW,&m,result):
            c->ops.enter16(c->opaque,farproc,instance,&m,result);
        c->callback_depth--;
        if(!entered)return w16ui_fail(c,c->error?c->error:50,"win16-callback-entry-failed");
        if(c->ops.escaping && c->ops.escaping(c->opaque))return w16ui_fail(c,50,"win16-callback-escaped");
        return 1;
    }
    return w16ui_drag_default(c,hwnd,message,result);
}
/* DRAG_QueryUpdate16: the deepest enabled, visible child under the point is asked first (WM_QUERYDROPOBJECT, wParam 0),
 * then each parent up to the scope window (wParam 1 when the point is outside its client area); the DRAGINFO holds the
 * asked window's client point and hScope, restored to the screen point when the window refuses. */
static int drag_query(struct w16ui *c,uintptr_t window,uint32_t info,uint32_t *answer) {
    *answer=0;
    {NATIVE("user32.dll","IsWindowEnabled",BOOL,(HWND));if(!call((HWND)window))return 1;}
    int16_t old[2];if(!w16ui_read(c,info+10,old,4))return 0;
    POINT pt={old[0],old[1]};
    {NATIVE("user32.dll","ScreenToClient",BOOL,(HWND,POINT *));call((HWND)window,&pt);}
    uintptr_t child;
    {NATIVE("user32.dll","ChildWindowFromPointEx",HWND,(HWND,POINT,unsigned));child=(uintptr_t)call((HWND)window,pt,1 /* CWP_SKIPINVISIBLE */);}
    if(!child)return 1;
    uint16_t wparam=0;
    if(child!=window) {
        if(!drag_query(c,child,info,answer))return 0;
        if(*answer)return 1;
    } else {
        RECT rect={0};
        NATIVE("user32.dll","GetClientRect",BOOL,(HWND,RECT *));call((HWND)window,&rect);
        wparam=!(pt.x>=rect.left && pt.x<rect.right && pt.y>=rect.top && pt.y<rect.bottom);
    }
    uint16_t scope;if(!w16ui_handle16(c,W16UI_WINDOW,window,&scope))return 0;
    const int16_t client[2]={(int16_t)pt.x,(int16_t)pt.y};
    if(!w16ui_write(c,info+10,client,4) || !w16ui_write(c,info+2,&scope,2))return 0;
    if(!drag_send(c,window,0x22b /* WM_QUERYDROPOBJECT */,wparam,info,answer))return 0;
    if(!*answer && !w16ui_write(c,info+10,old,4))return 0;
    return 1;
}
static uintptr_t drag_cursor(struct w16ui *c,uint16_t guest) {
    if(!guest || guest>=W16UI_HANDLES || c->handles[guest].used!=1 || (!c->group_handles && c->handles[guest].owner!=c->owner))return 0;
    return c->handles[guest].kind==W16UI_CURSOR || c->handles[guest].kind==W16UI_ICON?c->handles[guest].native:0;
}
/* The modal drag (DragObject16): the mouse captured by hWnd, every mouse message updates the DRAGINFO and the scope
 * window under the point, the "no" cursor shows where nobody accepts; the left button's release drops on the window that
 * accepted, whose WM_DROPOBJECT answer is the result. Deviation from Wine: the cursor shown before the drag comes back
 * (Wine restores a cursor it never saved). */
static int drag_object(struct w16ui *c,const uint32_t *a,uintptr_t *out) {
    *out=0;
    uintptr_t scope,source;
    if(!w16ui_window32(c,(uint16_t)a[0],&scope) || !w16ui_window32(c,(uint16_t)a[1],&source))return 0;
    static const uint8_t zero[2*DRAGINFO_BYTES];uint16_t block;uint32_t info,size;
    if(!w16ui_guest_alloc(c,0x2040 /* GMEM_SHARE|GMEM_ZEROINIT */,zero,sizeof(zero),&block))return 0;
    if(!c->ops.global_lock(c->opaque,block,&info,&size)){w16ui_guest_free(c,block);return w16ui_fail(c,6,"win16-drag-info-lock");}
    int ok=1;uintptr_t bummer,previous=0,current_cursor=0,cursor=drag_cursor(c,(uint16_t)a[5]);
    {NATIVE("user32.dll","LoadCursorA",HCURSOR,(HINSTANCE,const char *));bummer=(uintptr_t)call(0,(const char *)(uintptr_t)32648 /* IDC_NO */);}
    if(!bummer){c->ops.global_unlock(c->opaque,block);w16ui_guest_free(c,block);return 1;}
    uintptr_t set_cursor=c->ops.resolve(c->opaque,"user32.dll","SetCursor"),capture=c->ops.resolve(c->opaque,"user32.dll","SetCapture"),
        release=c->ops.resolve(c->opaque,"user32.dll","ReleaseCapture"),show=c->ops.resolve(c->opaque,"user32.dll","ShowCursor"),
        get=c->ops.resolve(c->opaque,"user32.dll","GetMessageA");
    if(!set_cursor || !capture || !release || !show || !get) {
        c->ops.global_unlock(c->opaque,block);w16ui_guest_free(c,block);return w16ui_fail(c,127,"win16-native-export-missing");
    }
    typedef HCURSOR (W32API *cursor_fn)(HCURSOR);
    if(cursor)previous=(uintptr_t)((cursor_fn)set_cursor)((HCURSOR)cursor);
    const uint16_t head[5]={(uint16_t)a[1],0,(uint16_t)a[2],(uint16_t)a[4] /* a near pointer */,(uint16_t)a[3]};
    ok=w16ui_write(c,info,head,sizeof(head));
    ((HWND (W32API *)(HWND))capture)((HWND)source);((int (W32API *)(BOOL))show)(1);
    uint16_t current_window=0;
    MSG msg={0};
    while(ok) {
        int got=((BOOL (W32API *)(MSG *,HWND,UINT,UINT))get)(&msg,0,0x200,0x20d);   /* WM_MOUSEFIRST..LAST */
        if(got<=0){current_cursor=bummer;break;}   /* WM_QUIT or a dead queue ends the drag without a drop */
        uint8_t now[DRAGINFO_BYTES];
        if(!(ok=w16ui_read(c,info,now,DRAGINFO_BYTES) && w16ui_write(c,info+DRAGINFO_BYTES,now,DRAGINFO_BYTES)))break;
        const int16_t point[2]={(int16_t)msg.pt.x,(int16_t)msg.pt.y};
        if(!(ok=w16ui_write(c,info+10,point,4)))break;
        uint32_t accepted=0;
        if(!(ok=drag_query(c,scope,info,&accepted)))break;
        if((int32_t)accepted>0)current_cursor=cursor;
        else {current_cursor=bummer;const uint16_t none=0;if(!(ok=w16ui_write(c,info+2,&none,2)))break;}
        if(current_cursor)((cursor_fn)set_cursor)((HCURSOR)current_cursor);
        uint32_t ignored;
        if(!(ok=drag_send(c,source,0x22d /* WM_DRAGLOOP */,current_cursor!=bummer,info,&ignored)))break;
        uint16_t hscope;if(!(ok=w16ui_read(c,info+2,&hscope,2)))break;
        uintptr_t target;
        if(current_window!=hscope) {
            if(current_window && !(ok=w16ui_window32(c,current_window,&target) &&
                drag_send(c,target,0x22e /* WM_DRAGSELECT */,0,info+DRAGINFO_BYTES,&ignored)))break;
            current_window=hscope;
            if(current_window && !(ok=w16ui_window32(c,current_window,&target) && drag_send(c,target,0x22e,1,info,&ignored)))break;
        } else if(current_window && !(ok=w16ui_window32(c,current_window,&target) &&
            drag_send(c,target,0x22f /* WM_DRAGMOVE */,0,info,&ignored)))break;
        if(msg.message==0x202 /* WM_LBUTTONUP */ || msg.message==0xa2 /* WM_NCLBUTTONUP */)break;
    }
    ((BOOL (W32API *)(void))release)();((int (W32API *)(BOOL))show)(0);
    if(cursor)((cursor_fn)set_cursor)((HCURSOR)previous);
    if(ok && current_cursor!=bummer) {
        uint16_t hscope;uintptr_t target;uint32_t answer=0;
        ok=w16ui_read(c,info+2,&hscope,2) && w16ui_window32(c,hscope,&target) &&
            drag_send(c,target,0x22a /* WM_DROPOBJECT */,(uint16_t)a[1],info,&answer);
        if(ok)*out=answer;
    }
    c->ops.global_unlock(c->opaque,block);w16ui_guest_free(c,block);
    return ok;
}

/* ------------------------------------------------------------------ USER */
/* SysErrorBox buttons (Windows 3.1 DDK: SEB_OK 1, SEB_CANCEL 2, SEB_YES 3, SEB_NO 4, SEB_RETRY 5, SEB_ABORT 6,
 * SEB_IGNORE 7, SEB_CLOSE 8, SEB_DEFBUTTON 8000h) and the MessageBox button sets that show them. */
static unsigned seb_id(unsigned b) {
    static const unsigned ids[9]={0,1,2,6,7,4,3,5,2};   /* IDOK IDCANCEL IDYES IDNO IDRETRY IDABORT IDIGNORE IDCANCEL */
    return (b&0x7fffu)<9?ids[b&0x7fffu]:0;
}
static int system_error_box(struct w16ui *c,const uint32_t *a,struct w16ui_scope *s,uintptr_t *out) {
    const char *text=a[0]?w16ui_scope_string(c,s,a[0],0):"",*caption=a[1]?w16ui_scope_string(c,s,a[1],0):"";
    if(!text || !caption)return 0;
    unsigned buttons[3]={(uint16_t)a[2],(uint16_t)a[3],(uint16_t)a[4]},have=0,def=0;
    for(unsigned i=0;i<3;i++)if(buttons[i]&0x7fffu){have|=1u<<seb_id(buttons[i]);if(buttons[i]&0x8000u)def=seb_id(buttons[i]);}
    /* the MessageBox set holding every button asked, its buttons in order */
    static const struct {unsigned type,ids[3];} sets[]={{0,{1,0,0}},{1,{1,2,0}},{2,{3,4,5}},{3,{6,7,2}},{4,{6,7,0}},{5,{4,2,0}}};
    unsigned pick=0;
    for(unsigned i=0;i<sizeof(sets)/sizeof(*sets);i++) {
        unsigned set=0;for(unsigned j=0;j<3;j++)if(sets[i].ids[j])set|=1u<<sets[i].ids[j];
        if((have&set)==have){pick=i;break;}
    }
    unsigned style=sets[pick].type|0x1000u|0x10u;   /* MB_SYSTEMMODAL | MB_ICONHAND */
    for(unsigned j=0;j<3;j++)if(def && sets[pick].ids[j]==def)style|=j<<8;
    NATIVE("user32.dll","MessageBoxA",int,(uintptr_t,const char *,const char *,unsigned));
    unsigned id=(unsigned)call(0,text,caption,style);
    *out=0;
    for(unsigned i=0;i<3;i++)if((buttons[i]&0x7fffu) && seb_id(buttons[i])==id){*out=i+1;break;}
    return 1;
}
static int user(struct w16ui *c,const struct w16ui_export *e,const uint32_t *a,struct w16ui_scope *s,uintptr_t *out) {
    uintptr_t hwnd=0;*out=0;
    switch(e->ordinal) {
    case 198: case 199: {   /* CascadeChildWindows16 / TileChildWindows16 (window.c): CascadeWindows/TileWindows of the
        parent's children, no rectangle, every child */
        if(!w16ui_window32(c,(uint16_t)a[0],&hwnd))return 0;
        NATIVE("user32.dll",e->ordinal==198?"CascadeWindows":"TileWindows",uint16_t,(uintptr_t,unsigned,const void *,unsigned,const uintptr_t *));
        call(hwnd,(uint16_t)a[1],0,0,0);return 1;
    }
    case 222: case 223: {   /* GetKeyboardState16 / SetKeyboardState16 (message.c): the 256-byte key state */
        uint8_t keys[256];
        if(e->ordinal==223 && !w16ui_read(c,a[0],keys,256))return 0;
        NATIVE("user32.dll",e->ordinal==222?"GetKeyboardState":"SetKeyboardState",int,(uint8_t *));
        int ok=call(keys);
        if(e->ordinal==222 && ok && !w16ui_write(c,a[0],keys,256))return 0;
        *out=ok!=0;return 1;
    }
    case 231: return 1;   /* GetSystemDebugState16 (user.c): no debugger: none of the SDS_* states (Windows 98 SE sets
        SDS_NOTASKQUEUE only for a task without a message queue, and every task here has one) */
    case 251: case 252: case 253: case 254: case 255: case 256: case 257: return installable_driver(c,e,a,s,out);
    case 464: return drag_object(c,a,out);
    case 320: return system_error_box(c,a,s,out);
    case 372: {   /* GetInternalIconHeader(LPVOID resource, LPVOID header): Windows 98 SE USER.EXE answers 0 for an
        animated cursor ('anih') and otherwise copies the 12-byte CURSORICONINFO header and answers 1 */
        uint8_t header[12];
        if(!w16ui_read(c,a[0],header,4))return 0;
        if(header[0]=='a' && header[1]=='n' && header[2]=='i' && header[3]=='h')return 1;
        if(!w16ui_read(c,a[0],header,12) || !w16ui_write(c,a[1],header,12))return 0;
        *out=1;return 1;
    }
    case 456: {   /* LoadIconHandler16 (user.c): CreateIconFromResourceEx on the locked resource, version 3.0 for a
        new-format icon and 2.0 for an old one */
        uint32_t far,bytes;
        if(!c->ops.global_lock || !c->ops.global_lock(c->opaque,(uint16_t)a[0],&far,&bytes))return 1;
        uint8_t *bits=bytes && bytes<=W16UI_TRANSFER_LIMIT?c->ops.allocate(c->opaque,bytes):0;
        int ok=bits && w16ui_read_huge(c,far,bits,bytes);
        c->ops.global_unlock(c->opaque,(uint16_t)a[0]);
        uintptr_t icon=0;
        if(ok) {
            uintptr_t f=c->ops.resolve(c->opaque,"user32.dll","CreateIconFromResourceEx");
            if(f)icon=((uintptr_t (W32API *)(const uint8_t *,uint32_t,int,uint32_t,int,int,unsigned))f)(bits,bytes,1,
                (uint16_t)a[1]?0x00030000u:0x00020000u,0,0,0);
            else ok=w16ui_fail(c,127,"win16-native-export-missing");
        }
        if(bits)c->ops.release(c->opaque,bits);
        if(!ok)return 0;
        uint16_t guest=0;if(icon && !w16ui_handle16(c,W16UI_ICON,icon,&guest))return 0;
        *out=guest;return 1;
    }
    case 604: {   /* BroadcastSystemMessage(flags, LPDWORD recipients, message, WPARAM, LPARAM) (Windows 95 USER) */
        uint32_t recipients=0;
        if(a[1] && !w16ui_read(c,a[1],&recipients,4))return 0;
        NATIVE("user32.dll","BroadcastSystemMessageA",int32_t,(uint32_t,uint32_t *,unsigned,uintptr_t,intptr_t));
        int32_t r=call(a[0],a[1]?&recipients:0,(uint16_t)a[2],(uint16_t)a[3],(intptr_t)(int32_t)a[4]);
        if(a[1] && !w16ui_write(c,a[1],&recipients,4))return 0;
        *out=(uint32_t)r;return 1;
    }
    }
    return w16ui_fail(c,50,"win16-win31-user-export");
}

/* ------------------------------------------------------------------ SHELL */
/* The calling task's DOS environment: the far address of NAME's value (after '='), 0 when absent. Wine 10.0
 * shell.dll16 shell.c SHELL_FindString: the name compared without case over its length, then '=' or the end. */
static int environment_value(struct w16ui *c,const char *name,uint32_t *value) {
    uint32_t p=c->ops.task_environment?c->ops.task_environment(c->opaque):0;
    unsigned key=0;while(name[key])key++;
    *value=0;
    if(!p || !key)return 1;
    for(;;) {
        char ch;unsigned k=0;
        if((p&65535u)==65535u || !w16ui_read(c,p,&ch,1))return 0;
        if(!ch)return 1;                                     /* the block's closing empty string */
        for(;;) {                                            /* the entry's first KEY bytes, without case */
            char want=name[k];
            if(k==key)break;
            if((ch>='a' && ch<='z'?ch-32:ch)!=(want>='a' && want<='z'?want-32:want))break;
            k++;if((p&65535u)+k>65535u || !w16ui_read(c,p+k,&ch,1))return 0;
        }
        if(k==key && (!ch || ch=='=')){*value=p+key+(ch=='=');return 1;}
        while(ch){k++;if((p&65535u)+k>65535u || !w16ui_read(c,p+k,&ch,1))return 0;}   /* the rest of the entry */
        p+=k+1u;
    }
}
static int shell(struct w16ui *c,const struct w16ui_export *e,const uint32_t *a,struct w16ui_scope *s,uintptr_t *out) {
    *out=0;
    switch(e->ordinal) {
    case 36: {   /* ExtractAssociatedIcon(hInst, LPSTR path, LPWORD index) (Wine: ExtractAssociatedIconA): the file's own
        icon, else the first icon of the program associated with it (its path and index 0 written back), else
        the default application icon */
        char path[260];uint16_t index;
        const char *name=a[1]?w16ui_scope_string(c,s,a[1],0):0;
        if(!name || !a[2] || !w16ui_read(c,a[2],&index,2))return 0;
        unsigned n=0;while(name[n] && n<sizeof(path)-1u){path[n]=name[n];n++;}path[n]=0;
        uintptr_t icon;
        {NATIVE("shell32.dll","ExtractIconA",uintptr_t,(uintptr_t,const char *,unsigned));icon=call(0,path,index);
            if(icon<=1) {
                char exe[260];exe[0]=0;
                uintptr_t f=c->ops.resolve(c->opaque,"shell32.dll","FindExecutableA");
                if(!f)return w16ui_fail(c,127,"win16-native-export-missing");
                if(((uintptr_t (W32API *)(const char *,const char *,char *))f)(path,0,exe)>32 && exe[0] &&
                   (icon=call(0,exe,0))>1) {
                    unsigned m=0;while(exe[m] && m<127u)m++;   /* the caller's buffer holds 128 bytes (Windows 3.1 SDK) */
                    char zero=0;uint16_t first=0;
                    if(!w16ui_write(c,a[1],exe,m) || !w16ui_write(c,a[1]+m,&zero,1) || !w16ui_write(c,a[2],&first,2))return 0;
                }
            }
        }
        if(icon<=1) {
            NATIVE("user32.dll","LoadIconA",uintptr_t,(uintptr_t,uintptr_t));
            icon=call(0,32512);   /* IDI_APPLICATION */
        }
        uint16_t guest=0;if(icon && !w16ui_handle16(c,W16UI_ICON,icon,&guest))return 0;
        *out=guest;return 1;
    }
    case 38: {   /* FindEnvironmentString16 (shell.c): the far address of the value in the task's environment */
        const char *name=a[0]?w16ui_scope_string(c,s,a[0],0):0;if(!name)return a[0]==0;
        uint32_t value;if(!environment_value(c,name,&value))return 0;
        *out=value;return 1;
    }
    case 39: {   /* InternalExtractIcon16 (shell.c): a fixed block of n HICON16s from the file, starting at the index;
        index -1 puts the file's icon count in the first */
        uint16_t n=(uint16_t)a[3];
        if(!n)return 1;
        const char *file=a[1]?w16ui_scope_string(c,s,a[1],0):0;if(!file)return 0;
        uint16_t *handles=w16ui_scope_block(c,s,(uint32_t)n*2u);uintptr_t *icons=w16ui_scope_block(c,s,(uint32_t)n*sizeof(uintptr_t));
        if(!handles || !icons)return 0;
        for(unsigned i=0;i<n;i++){handles[i]=0;icons[i]=0;}
        NATIVE("user32.dll","PrivateExtractIconsA",unsigned,(const char *,int,int,int,uintptr_t *,unsigned *,unsigned,unsigned));
        if((uint16_t)a[2]==0xffffu)handles[0]=(uint16_t)call(file,0,0,0,0,0,0,0);
        else {
            uintptr_t metrics=c->ops.resolve(c->opaque,"user32.dll","GetSystemMetrics");
            if(!metrics)return w16ui_fail(c,127,"win16-native-export-missing");
            typedef int (W32API *metric_fn)(int);
            /* SM_CXICON/SM_CYICON as Wine; a negative index other than -1 is a resource id (Windows 95 ExtractIcon) */
            unsigned got=call(file,(int)(int16_t)a[2],((metric_fn)metrics)(11),((metric_fn)metrics)(12),icons,0,n,0);
            if(!got || got==0xffffffffu)return 1;
            for(unsigned i=0;i<n;i++)if(icons[i] && !w16ui_handle16(c,W16UI_ICON,icons[i],&handles[i])) {
                uintptr_t destroy=c->ops.resolve(c->opaque,"user32.dll","DestroyIcon");   /* the icons not handed out */
                if(destroy)for(unsigned k=i;k<n;k++)if(icons[k])((int (W32API *)(uintptr_t))destroy)(icons[k]);
                return 0;
            }
        }
        uint16_t block;if(!w16ui_guest_alloc(c,0x0040,handles,(uint32_t)n*2u,&block))return 0;
        *out=block;return 1;
    }
    case 102:   /* RegisterShellHook16 (shell.c): registering a shell window needs a WH_SHELL hook, which this USER32
        does not provide (SetWindowsHookEx refuses hook 10), so the answer is FALSE as Wine's when the hook fails */
        return 1;
    }
    return w16ui_fail(c,50,"win16-win31-shell-export");
}

int w16ui_win31_owned(const struct w16ui_export *e) {
    static const uint16_t kernel_list[]={76,319,432},user_list[]={198,199,222,223,231,251,252,253,254,255,256,257,320,372,456,464,604},shell_list[]={36,38,39,102};
    const uint16_t *list=0;unsigned count=0;
    if(e->module[0]=='K'){list=kernel_list;count=sizeof(kernel_list)/sizeof(*kernel_list);}
    else if(e->module[0]=='U' && e->module[1]=='S'){list=user_list;count=sizeof(user_list)/sizeof(*user_list);}
    else if(e->module[0]=='S' && e->module[1]=='H'){list=shell_list;count=sizeof(shell_list)/sizeof(*shell_list);}
    else if(e->module[0]=='G' && e->module[1]=='D')return e->ordinal==367 || e->ordinal==467;
    else if(e->module[0]=='M' && e->module[1]=='M')return e->ordinal==1226;
    for(unsigned n=0;n<count;n++)if(list[n]==e->ordinal)return 1;
    return 0;
}
int w16ui_win31_export(struct w16ui *c,const struct w16ui_export *e,const uint32_t *a,struct w16ui_scope *s,uintptr_t *out) {
    if(e->module[0]=='K')return kernel(c,e,a,s,out);
    if(e->module[0]=='U')return user(c,e,a,s,out);
    if(e->module[0]=='S')return shell(c,e,a,s,out);
    *out=0;
    if(e->module[0]=='G' && e->ordinal==467) {   /* UnicodeToAnsi(LPCWSTR, LPSTR), as observed in Windows 98 SE's GDI.EXE
        (ordinal 467, 8 argument bytes): it converts the string up to and including its NUL with the system ANSI code page, a character it cannot
        map becoming 1Fh, and answers the bytes written, the NUL included; 0 for a NULL source. Wine has no
        implementation (gdi.exe16.spec: stub). */
        if(!a[0] || !a[1])return 1;
        NATIVE("kernel32.dll","WideCharToMultiByte",int,(unsigned,uint32_t,const uint16_t *,int,char *,int,const char *,int *));
        /* 256 characters at a time: the conversion keeps no state between BMP characters. */
        uint16_t wide[256];char narrow[512];uint32_t read=0,written=0;int end=0;
        while(!end) {
            unsigned n=0;
            while(n<256 && !end) {
                if((a[0]&0xffffu)+2u*read+1u>0xffffu)return w16ui_fail(c,487,"win16-unicode-string-limit");
                if(!w16ui_read(c,a[0]+2u*read,&wide[n],2))return 0;
                end=!wide[n++];read++;
            }
            int bytes=call(0 /* CP_ACP */,0,wide,(int)n,narrow,(int)sizeof(narrow),"\x1f",0);
            if(bytes<=0 || (uint32_t)bytes>0x10000u-(a[1]&0xffffu)-written)return w16ui_fail(c,487,"win16-unicode-conversion");
            if(!w16ui_write(c,a[1]+written,narrow,(uint32_t)bytes))return 0;
            written+=(uint32_t)bytes;
        }
        *out=(uint16_t)written;return 1;
    }
    if(e->module[0]=='G') {   /* AnimatePalette16 (gdi.c): the PALETTEENTRY run, 4 bytes in both ABIs */
        uintptr_t palette;uint16_t count=(uint16_t)a[2];
        if(!w16ui_handle32(c,W16UI_GDI,(uint16_t)a[0],&palette))return 0;
        uint8_t *entries=w16ui_scope_block(c,s,(uint32_t)count*4u+4u);
        if(!entries || (count && !w16ui_read(c,a[3],entries,(uint32_t)count*4u)))return 0;
        NATIVE("gdi32.dll","AnimatePalette",int,(uintptr_t,unsigned,unsigned,const uint8_t *));
        call(palette,(uint16_t)a[1],count,entries);return 1;
    }
    /* mmioRename16 (mmio16.c): MMIOINFO16 gives the procedure by FOURCC (fccIOProc at 4) to mmioRenameA in a zeroed
     * MMIOINFO, as Wine does. A 16-bit procedure without a FOURCC is MMSYSERR_ERROR as in Wine; one with a FOURCC
     * cannot run through the 32-bit call (MMSYSTEM.1221 mmioInstallIOProc is not bridged, so a 16-bit program has no
     * installed 16-bit procedure) and is MMSYSERR_ERROR too. */
    const char *from=a[0]?w16ui_scope_string(c,s,a[0],0):0,*to=a[1]?w16ui_scope_string(c,s,a[1],0):0;
    if((a[0] && !from) || (a[1] && !to))return 0;
    struct {uint32_t flags,fourcc;uintptr_t procedure;uint32_t error;void *task;int32_t buffer_bytes;char *buffer,*next,*read_end,
        *write_end;int32_t buffer_offset,disk_offset;uint32_t info[3],reserved[2];uintptr_t handle;} info={0};   /* MMIOINFO */
    if(a[2]) {
        uint32_t head[3];if(!w16ui_read(c,a[2],head,12))return 0;
        if(head[2]){*out=1;return 1;}
        info.fourcc=head[1];
    }
    NATIVE("winmm.dll","mmioRenameA",uint32_t,(const char *,const char *,const void *,uint32_t));
    *out=call(from,to,&info,a[3]);return 1;
}
