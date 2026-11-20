/* f5-19b wave 2 (fx-bc-w16rt): the fixture harness for the production
 * Win16 host (sdk/win16/host, lane w16ui). Each Open Watcom fixture of
 * tests/host/win16/apps runs on the production host with the executing RUN
 * backend (x86run.c, libx86emu) over the mock LDT and memory; the host's
 * trace hook records every builtin call ("MODULE.ordinal name"), and the
 * run is compared with tests/host/win16/apps/fixtures.json: exit code, the
 * required call-sequence prefix, and FNV-1a checksums of the full call
 * trace and of the GDI calls (the screen checksum is pinned by the first
 * green run on production USER/GDI, see fixtures.json).
 *
 * Written against w16ui's host.h of 2026-11-06 (read-only); adapt at merge.
 * test_rt16.py builds it only when sdk/win16/host/host.h exists.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "../../../sdk/win16/host/host.h"
#include "x86run.h"
#include "../../../sdk/win32/user32/internal.h"
#include <assert.h>

static struct w16_host *active;
static HWND primary;
static unsigned script_step;
static uint32_t screen_crc;
void app16_lz_checks(struct w16_host *,unsigned);
void app16_files_init(void),app16_files_done(void),app16_gdi_init(void);
void app16_files_put(const char *,const void *,size_t);
unsigned app16_dos_path(unsigned,const char *);
unsigned app16_dos_kind(const char *);
int app16_dos_find(const char *,unsigned,unsigned,char [13],unsigned *,uint32_t *);
/* fx-wormsw16: FindFirst patterns (the DTA's reserved bytes name a slot). */
static char find_patterns[16][130];static unsigned find_next;
uint8_t *app16_files_get(const char *,size_t *);
uint32_t app16_printer_dc(void);
uint32_t ui_kernel_tid(void);
int ui_kernel_queue_count(uint32_t,uint32_t *);
static int queue_count(void *p,uint32_t tid,uint32_t *count){(void)p;return ui_kernel_queue_count(tid,count);}
int host_app_file(unsigned,uintptr_t,uintptr_t,uintptr_t,uintptr_t,uintptr_t *);
struct app16 {
    struct w16_mock mock;
    struct x86run cpu;
    uint32_t tid, faults;
    uint32_t trace_hash, gdi_hash, calls, gdi_calls;
    char trace[1 << 20];   /* fx-is5win16: an original setup stub makes thousands of calls */
    size_t trace_used;
};
static uint32_t fnv(uint32_t h, const char *s) { while (*s) { h ^= (uint8_t)*s++; h *= 16777619u; } return h; }
/* fx-inst-win16: the USER model's cross-task message queue carries lParam in 32 bits, so a pointer lParam of a
 * sent message (ACME's broadcast WM_WININICHANGE with a section name) must live below 4 GiB, as every address does
 * in the 32-bit kernel. The metadata blocks the message scopes come from are therefore allocated from one
 * MAP_32BIT arena (power-of-two size classes with a free list, 16-byte header holding the class). */
#include <sys/mman.h>
static uint8_t *arena32;static size_t arena32_used;static void *arena32_free[32];
#define ARENA32_BYTES ((size_t)512<<20)
static void *alloc(uint32_t n) {
    if (!arena32) {
        arena32 = mmap(0, ARENA32_BYTES, PROT_READ|PROT_WRITE, MAP_PRIVATE|MAP_ANONYMOUS|MAP_32BIT|MAP_NORESERVE, -1, 0);
        if (arena32 == MAP_FAILED) {arena32 = 0;return calloc(1, n);}
    }
    unsigned cls = 4;while (((size_t)1 << cls) < (size_t)n + 16 && cls < 31) cls++;
    uint8_t *block;
    if (arena32_free[cls]) {block = arena32_free[cls];arena32_free[cls] = *(void **)(block + 16);}
    else {
        if (arena32_used + ((size_t)1 << cls) > ARENA32_BYTES) return 0;
        block = arena32 + arena32_used;arena32_used += (size_t)1 << cls;
    }
    memset(block, 0, (size_t)1 << cls);*(uint32_t *)block = cls;return block + 16;
}
static void afree(void *p) {
    uint8_t *b = p;
    if (!p) return;
    if (!arena32 || b < arena32 || b >= arena32 + ARENA32_BYTES) {free(p);return;}
    b -= 16;unsigned cls = *(uint32_t *)b;*(void **)(b + 16) = arena32_free[cls];arena32_free[cls] = b;
}
/* fx-bc-w16c round 4: a second task. The USER model has two threads in
 * the host process (kernel_bridge.c ui_threads[0] and [1]); the first task
 * runs on thread 0 and a WinExec'd child on thread 1. The harness is one
 * native thread, so the child runs when the parent gives up the Win16 lock
 * (KERNEL.Yield and every other pause of w16_host_yield): it runs to its
 * exit there, as a SETUP.EXE bootstrapper waiting on GetModuleUsage sees
 * it. A child that waits for its parent is not modelled (it would only
 * spin); the deterministic order is the evidence. */
void ui_kernel_switch(unsigned);
unsigned ui_kernel_current(void);
static int child_pending=-1;
static unsigned task_count;
static int parent_task=-1;
static uint32_t child_exit,child_status,children;
static uint32_t tid(void *p) { (void)p; return ui_kernel_tid(); }
static void wait_word(void *p, volatile uint32_t *v, uint32_t expected) { (void)p; (void)v; (void)expected; }
static void wake_word(void *p, volatile uint32_t *v) { (void)p; (void)v; }
static void pause_cpu(void *p);
static uint32_t harness_worker(void *p,struct w16_host *h,unsigned i,uint32_t *thread) {
    (void)p;(void)h;
    if(!task_count++){parent_task=(int)i;*thread=ui_kernel_tid();return 0;}
    if(child_pending>=0 || ui_kernel_current())return 8;   /* one child at a time */
    ui_kernel_switch(1);*thread=ui_kernel_tid();ui_kernel_switch(0);
    child_pending=(int)i;return 0;
}
HANDLE W32API GlobalAlloc(DWORD,DWORD);
void *W32API GlobalLock(HANDLE);
BOOL W32API GlobalUnlock(HANDLE);
HANDLE W32API GlobalFree(HANDLE);
DWORD W32API GlobalSize(HANDLE);
extern void *host_gdi_proc(const char *);
BOOL W32API CharToOemBuffA(const char *,char *,DWORD);
BOOL W32API OemToCharBuffA(const char *,char *,DWORD);
static uintptr_t resolve(void *,const char *,const char *);
static int probe(void *p, uint32_t address, uint32_t bytes, int write)
{
    struct app16 *a = p;
    for (uint32_t i = 0; i < bytes; i++) {
        uint32_t at = address + i;
        if (at < W16_MOCK_LINEAR_BASE || at - W16_MOCK_LINEAR_BASE >= W16_MOCK_LINEAR_BYTES) return 0;
        uint8_t s = a->mock.committed[(at - W16_MOCK_LINEAR_BASE) / W16_PAGE];
        if (!s || (write && s != 1)) return 0;
    }
    return 1;
}
static void fault(void *p, const struct ciuki_w32_win16_args *r, const char *name)
{
    struct app16 *a = p;
    a->faults++;
    fprintf(stderr,"adapter reason %u %s\n",active?active->ui.error:0,active && active->ui.reason?active->ui.reason:"");
    fprintf(stderr, "app16 fault %s at %04x:%04x vector %u error %x address %08x\n", name, r->cs, r->eip, r->vector, r->error_code, r->address);
    fprintf(stderr, "app16 fault registers eax=%08x ebx=%08x ecx=%08x edx=%08x esi=%08x edi=%08x ebp=%08x ss:esp=%04x:%08x ds=%04x es=%04x fs=%04x gs=%04x\n",
            r->eax, r->ebx, r->ecx, r->edx, r->esi, r->edi, r->ebp, r->ss, r->esp, r->ds, r->es, r->fs, r->gs);
    if (active) {
        const uint16_t sels[] = {r->cs, r->ss, r->ds, r->es};
        for (unsigned n = 0; n < 4; n++) {
            uint32_t lo = 0, hi = 0;
            if (!w16_sel_descriptor(&active->selectors, sels[n], &lo, &hi))
                fprintf(stderr, "app16 fault descriptor %04x = %08x:%08x\n", sels[n], hi, lo);
        }
        /* fx-inst-win16: CIUKI_APP16_CODEDUMP=BEFORE,AFTER prints the code bytes around the faulting CS:EIP
         * (diagnosis of an original installer's crash). */
        const char *dump = getenv("CIUKI_APP16_CODEDUMP");unsigned before = 0, after = 0;
        if (dump && sscanf(dump, "%u,%u", &before, &after) == 2 && before <= 512 && after <= 512) {
            uint16_t at = (uint16_t)(r->eip >= before ? r->eip - before : 0);uint32_t linear;
            if (!w16_linear32(&active->selectors, (struct w16_address32){at, r->cs, 0}, before + after, false, &linear)) {
                const uint8_t *code = w16_mock_memory_ops.pointer(&a->mock, linear, before + after);
                if (code) {
                    fprintf(stderr, "app16 fault code %04x:%04x", r->cs, at);
                    for (unsigned n = 0; n < before + after; n++) fprintf(stderr, " %02x", code[n]);
                    fprintf(stderr, "\n");
                }
            }
        }
    }
}
static void capture(void) {
    if(!primary || !IsWindow(primary))return;
    struct u32_window *w=u32_window(primary);assert(w && w->surface.pixels);
    uint32_t crc=~0u;const uint8_t *bytes=w->surface.pixels;
    for(uint32_t n=0;n<w->surface.height*w->surface.pitch;n++){crc^=bytes[n];for(unsigned b=0;b<8;b++)crc=(crc>>1)^((0u-(crc&1))&0xedb88320u);}
    screen_crc=~crc;
    const char *path=getenv("CIUKI_APP16_FRAME");
    if(path) {
        FILE *f=fopen(path,"wb");assert(f);fprintf(f,"P6\n%u %u\n255\n",w->surface.width,w->surface.height);
        for(unsigned y=0;y<w->surface.height;y++)for(unsigned x=0;x<w->surface.width;x++) {
            const uint8_t *p=bytes+y*w->surface.pitch+x*4;uint8_t rgb[3]={p[2],p[1],p[0]};assert(fwrite(rgb,1,3,f)==3);
        }assert(!fclose(f));
    }
}
void ui_kernel_pause(uint32_t);
void ui_fixture_motion(HWND,int,int);
static unsigned defaults_idle,defaults_waits,defaults_sent,idle_polls;
static void defaults_fire(void);
static void trace(void *p, const char *module, unsigned ordinal, const char *name)
{
    struct app16 *a = p;
    /* fx-inst-win16: CIUKI_APP16_LIVETRACE prints each call as it happens. */
    static int live=-1;if(live<0)live=getenv("CIUKI_APP16_LIVETRACE")!=0;
    if(live)fprintf(stderr,"API %s.%u %s @%llu\n",module,ordinal,name?name:"",(unsigned long long)a->cpu.executed);
    defaults_waits=0;
    /* An installer that polls PeekMessage for its timer never waits; after enough polls with nothing
     * else going on (only the message-loop and window-state calls below) it counts as idle too. */
    if(defaults_idle && defaults_sent<256) {
        static const unsigned idle_user[]={109,47,110,12,135,13,90,178,113,114,107,15,111,108,200};
        int idle=0;if(!strcmp(module,"USER"))for(unsigned k=0;k<sizeof idle_user/sizeof *idle_user;k++)if(ordinal==idle_user[k])idle=1;
        if(!idle)idle_polls=0;else if(++idle_polls>=defaults_idle*50){idle_polls=0;defaults_fire();}
    }
    /* The fixture clock moves only when a thread blocks; an original
     * installer that polls PeekMessage for its timer would wait forever.
     * CIUKI_APP16_POLL_TICK lets each USER.PeekMessage, GetTickCount and
     * GetCurrentTime poll take 1 ms. */
    static int poll_tick=-1;if(poll_tick<0)poll_tick=getenv("CIUKI_APP16_POLL_TICK")?(atoi(getenv("CIUKI_APP16_POLL_TICK"))>1?atoi(getenv("CIUKI_APP16_POLL_TICK")):1):0;
    /* A delay loop polls USER.GetTickCount (13) or GetCurrentTime (15).
     * win16fix: CIUKI_APP16_POLL_TICK=N (N>1) lets each poll take N ms, the
     * pace of the trial machine (timers and the stub's 90 ms animation fire
     * while it works, as they do there). */
    if(poll_tick && !strcmp(module,"USER") && (ordinal==109 || ordinal==13 || ordinal==15))ui_kernel_pause((uint32_t)poll_tick);
    /* Win16 GetMessage/PeekMessage/WaitMessage yield to the other tasks
     * (Windows 3.1 SDK); this single-threaded fixture runs a task that
     * WinExec started there, as a parent that waits in its message loop
     * for the child (setup stubs) lets it run on Windows. */
    if(child_pending>=0 && active && !strcmp(module,"USER") && (ordinal==108 || ordinal==109 || ordinal==112))
        w16_host_yield(active,0);
    if(!strcmp(module,"USER") && ordinal==108 && primary) {
        const char *image=getenv("CIUKI_APP16_IMAGE");
        if(strstr(image,"notepad")) {
            if(!script_step)PostMessageA(primary,WM_COMMAND,102,0);
            else if(script_step==1){UpdateWindow(primary);capture();PostMessageA(primary,WM_CLOSE,0,0);}
            script_step++;
        } else if(strstr(image,"write") && script_step++==1){capture();PostMessageA(primary,WM_CLOSE,0,0);}
        else if(strstr(image,"generic")) {
            /* Open Watcom's Win386 sample: MENU_CMDSTR (2) shows the command
             * string from the 32-bit window procedure, then the window closes. */
            if(!script_step)PostMessageA(primary,WM_COMMAND,2,0);
            else if(script_step==1){UpdateWindow(primary);capture();PostMessageA(primary,WM_CLOSE,0,0);}
            script_step++;
        }
    }
    /* win16fix: CIUKI_APP16_MOTION=N: every N calls of the task the mouse moves over the topmost program window
     * (the operator's hand on the trial machine while an installer works: DESK_MOTION packets the desktop sends). */
    static int motion=-1;if(motion<0)motion=getenv("CIUKI_APP16_MOTION")?atoi(getenv("CIUKI_APP16_MOTION")):0;
    if(motion>0){static unsigned n;if(!(++n%(unsigned)motion))ui_fixture_motion(0,20+(int)(n/(unsigned)motion%40),20+(int)(n/(unsigned)motion%30));}
    /* win16fix: CIUKI_APP16_REENTER=N: the trial machine's mouse burst. While an original 16-bit
     * window procedure is inside DefWindowProc, the native USER delivers the next mouse event's
     * WM_NCHITTEST synchronously to the window under the pointer (user32 input.c point_transparent,
     * reached from a desktop request's wait pump), whose procedure calls DefWindowProc again: one
     * nested 16->32->16 level per queued event, N events in the burst (upd12f T23 log: 20 fault
     * records, a 0x4a-byte LgoBitmapCls frame per level). */
    static int reenter=-1;if(reenter<0)reenter=getenv("CIUKI_APP16_REENTER")?atoi(getenv("CIUKI_APP16_REENTER")):0;
    if(reenter>0 && !strcmp(module,"USER") && ordinal==107) {
        HWND target=FindWindowA("LgoBitmapCls",0);
        if(target){reenter--;SendMessageA(target,0x84u,0,(LPARAM)((20u)|(20u<<16)));}
    }
    if(!strcmp(module,"USER") && ordinal==53)capture();
    char key[32], line[96];
    snprintf(key, sizeof key, "%s.%u;", module, ordinal);          /* names differ by table: hash ordinals */
    snprintf(line, sizeof line, "%s.%u %s", module, ordinal, name ? name : "");
    if (getenv("CIUKI_APP16_LIVE")) {   /* diagnosis: the full call stream with 16 bytes of arguments */
        fprintf(stderr, "LIVE %s", line);
        unsigned task=ui_kernel_current();
        if(active && task<W16_TASKS_MAX) {
            const struct ciuki_w32_win16_args *f=&active->state[task].frame;uint32_t linear;
            if(!w16_linear32(&active->selectors,(struct w16_address32){f->esp&0xffffu,f->ss,0},20,false,&linear)) {
                const uint8_t *r=w16_mock_memory_ops.pointer(&a->mock,linear,20),*b=r?r+4:0;
                if(r)fprintf(stderr," from %02x%02x:%02x%02x sp=%04x",r[3],r[2],r[1],r[0],(unsigned)(f->esp&0xffffu));
                if(b){fprintf(stderr," [");for(unsigned n=0;n<16;n+=2)fprintf(stderr,"%s%02x%02x",n?" ":"",b[n+1],b[n]);fprintf(stderr,"]");}
                /* OpenFile/_lopen/LoadLibrary/WinExec name: the far pointer named by the import's argument layout. */
                unsigned at=!strcmp(line,"KERNEL.74 OpenFile")?6:!strcmp(line,"KERNEL.85 _lopen")?2:!strcmp(line,"KERNEL.95 LoadLibrary")?0:
                    !strcmp(line,"KERNEL.166 WinExec")?2:99;
                /* RegisterClass: the WNDCLASS16 (hInstance at 10, lpszClassName at 22); GetClassInfo: its class name argument. */
                if(b && (!strcmp(line,"USER.57 RegisterClass") || !strcmp(line,"USER.404 GetClassInfo"))) {
                    uint16_t woff=(uint16_t)(b[0]|b[1]<<8),wsel=(uint16_t)(b[2]|b[3]<<8);
                    uint32_t name=0,instance=0,style=0;
                    if(!strcmp(line,"USER.404 GetClassInfo"))name=(uint32_t)b[4]|((uint32_t)b[5]<<8)|((uint32_t)b[6]<<16)|((uint32_t)b[7]<<24),instance=b[8]|b[9]<<8;
                    else if(!w16_linear32(&active->selectors,(struct w16_address32){woff,wsel,0},26,false,&linear)) {
                        const uint8_t *wc=w16_mock_memory_ops.pointer(&a->mock,linear,26);
                        if(wc)style=wc[0]|wc[1]<<8,name=(uint32_t)wc[22]|((uint32_t)wc[23]<<8)|((uint32_t)wc[24]<<16)|((uint32_t)wc[25]<<24),instance=wc[10]|wc[11]<<8;
                    }
                    if((name>>16) && !w16_linear32(&active->selectors,(struct w16_address32){(uint16_t)name,(uint16_t)(name>>16),0},1,false,&linear)) {
                        const char *text=(const char *)w16_mock_memory_ops.pointer(&a->mock,linear,1);
                        if(text)fprintf(stderr," class=\"%.40s\" hInstance=%04x style=%04x",text,instance,style);
                    }
                }
                if(b && at<16) {
                    uint16_t off=(uint16_t)(b[at]|b[at+1]<<8),sel=(uint16_t)(b[at+2]|b[at+3]<<8);
                    if(!w16_linear32(&active->selectors,(struct w16_address32){off,sel,0},1,false,&linear)) {
                        const char *text=(const char *)w16_mock_memory_ops.pointer(&a->mock,linear,1);
                        if(text)fprintf(stderr," \"%.120s\"",text);
                    }
                }
            }
        }
        fprintf(stderr,"\n");
    }
    a->trace_hash = fnv(a->trace_hash, key); a->calls++;
    if (!strcmp(module, "GDI")) { a->gdi_hash = fnv(a->gdi_hash, key); a->gdi_calls++; }
    size_t length = strlen(line);
    if (a->trace_used + length + 2 < sizeof a->trace) {
        memcpy(a->trace + a->trace_used, line, length); a->trace_used += length;
        a->trace[a->trace_used++] = '\n'; a->trace[a->trace_used] = 0;
    }
}

static struct {uint32_t proc;uint16_t instance;unsigned kind;} callbacks[64];
static uint8_t callback_live[64];
static unsigned callback_count;
static LRESULT callback_invoke(unsigned slot,HWND hwnd,UINT msg,WPARAM wp,LPARAM lp) {
    if(msg==WM_CREATE && !GetParent(hwnd))primary=hwnd;
    struct w16ui_call call={hwnd,msg,wp,lp};intptr_t result=0;
    if(callbacks[slot].kind==W16UI_PROC_ABORT) {
        uint16_t dc;assert(w16ui_handle16(&active->ui,W16UI_DC,(uintptr_t)hwnd,&dc));
        uint16_t args[]={dc,(uint16_t)msg};uint32_t value=0;
        active->ui.ops.invoke_words(&active->binding,callbacks[slot].proc,callbacks[slot].instance,args,2,W16_RET_WORD,&value);return value;
    }
    if(!w16ui_call16_as(&active->ui,callbacks[slot].proc,callbacks[slot].instance,callbacks[slot].kind,&call,&result))
        fprintf(stderr,"callback %x failed %u %s\n",msg,active->ui.error,active->ui.reason);
    return result;
}
#define CALLBACK(n) static LRESULT W32API cb##n(HWND h,UINT m,WPARAM w,LPARAM l){return callback_invoke(n,h,m,w,l);}
CALLBACK(0) CALLBACK(1) CALLBACK(2) CALLBACK(3) CALLBACK(4) CALLBACK(5) CALLBACK(6) CALLBACK(7)
CALLBACK(8) CALLBACK(9) CALLBACK(10) CALLBACK(11) CALLBACK(12) CALLBACK(13) CALLBACK(14) CALLBACK(15)
CALLBACK(16) CALLBACK(17) CALLBACK(18) CALLBACK(19) CALLBACK(20) CALLBACK(21) CALLBACK(22) CALLBACK(23)
CALLBACK(24) CALLBACK(25) CALLBACK(26) CALLBACK(27) CALLBACK(28) CALLBACK(29) CALLBACK(30) CALLBACK(31)
CALLBACK(32) CALLBACK(33) CALLBACK(34) CALLBACK(35) CALLBACK(36) CALLBACK(37) CALLBACK(38) CALLBACK(39)
CALLBACK(40) CALLBACK(41) CALLBACK(42) CALLBACK(43) CALLBACK(44) CALLBACK(45) CALLBACK(46) CALLBACK(47)
CALLBACK(48) CALLBACK(49) CALLBACK(50) CALLBACK(51) CALLBACK(52) CALLBACK(53) CALLBACK(54) CALLBACK(55)
CALLBACK(56) CALLBACK(57) CALLBACK(58) CALLBACK(59) CALLBACK(60) CALLBACK(61) CALLBACK(62) CALLBACK(63)
static const WNDPROC entries[]={cb0,cb1,cb2,cb3,cb4,cb5,cb6,cb7,cb8,cb9,cb10,cb11,cb12,cb13,cb14,cb15,cb16,cb17,cb18,cb19,cb20,cb21,cb22,cb23,cb24,cb25,cb26,cb27,cb28,cb29,cb30,cb31,cb32,cb33,cb34,cb35,cb36,cb37,cb38,cb39,cb40,cb41,cb42,cb43,cb44,cb45,cb46,cb47,cb48,cb49,cb50,cb51,cb52,cb53,cb54,cb55,cb56,cb57,cb58,cb59,cb60,cb61,cb62,cb63};
static int callback_typed(void *p,uint32_t proc,uint16_t inst,unsigned kind,uintptr_t *out) {
    (void)p;unsigned slot=0;
    /* fx-inst-win16: slots are released by revoke_callback (an installer creates and destroys many dialogs). */
    while(slot<64 && callback_live[slot])slot++;
    assert(slot<64);callback_live[slot]=1;if(slot>=callback_count)callback_count=slot+1;
    callbacks[slot].proc=proc;callbacks[slot].instance=inst;callbacks[slot].kind=kind;*out=(uintptr_t)entries[slot];return 1;
}
static int callback(void *p,uint32_t proc,uint16_t inst,uintptr_t *out){return callback_typed(p,proc,inst,W16UI_PROC_WINDOW,out);}
static void revoke_callback(void *p,uintptr_t entry){(void)p;for(unsigned n=0;n<64;n++)if((uintptr_t)entries[n]==entry)callback_live[n]=0;}
unsigned W32API GetWindowsDirectoryA(char *,unsigned),GetSystemDirectoryA(char *,unsigned);
unsigned W32API GetProfileIntA(const char *,const char *,int);
BOOL W32API WriteProfileStringA(const char *,const char *,const char *);
BOOL W32API WritePrivateProfileStringA(const char *,const char *,const char *,const char *);
unsigned W32API GetFileVersionInfoSizeA(const char *,uint32_t *);
int W32API GetFileVersionInfoA(const char *,uint32_t,uint32_t,void *);
unsigned W32API VerFindFileA(unsigned,const char *,const char *,const char *,char *,uint32_t *,char *,uint32_t *);
unsigned W32API VerInstallFileA(unsigned,const char *,const char *,const char *,const char *,const char *,char *,uint32_t *);
uint16_t W32API GlobalAddAtomA(const char *),GlobalDeleteAtom(uint16_t);
int W32API lstrcmpiA(const char *,const char *),lstrcmpA(const char *,const char *);
intptr_t W32API PackDDElParam(unsigned,uintptr_t,uintptr_t);
int W32API UnpackDDElParam(unsigned,intptr_t,uintptr_t *,uintptr_t *);
int W32API FreeDDElParam(unsigned,intptr_t);
DWORD W32API GetTempPathA(DWORD,char *),GetTempFileNameA(const char *,const char *,DWORD,char *),GetCurrentDirectoryA(DWORD,char *);
unsigned W32API GetDriveTypeA(const char *);
DWORD W32API GlobalGetAtomNameA(uint16_t,char *,int);
uint16_t W32API GlobalFindAtomA(const char *);
BOOL W32API MoveFileA(const char *,const char *);
DWORD W32API GetCurrentProcessId(void);
struct open_dialog {uint32_t size;HWND owner;HINSTANCE instance;const char *filter;char *custom;uint32_t max_custom,index;char *file;uint32_t max_file;char *title;uint32_t max_title;const char *directory,*caption;uint32_t flags;uint16_t offset,extension;const char *defext;intptr_t data;uintptr_t hook;const char *template_name;};
/* A Win16 message box is a modal fixture event: the harness records its
 * text (the Win386 supervisor reports its load errors this way) and answers
 * IDOK, the only button such boxes have. */
/* kernel32's single-byte code-page answers (sdk/win32/kernel32/text.c,
 * which this USER fixture cannot link beside its own text seam). */
HICON W32API CreateIconFromResourceEx(const uint8_t *,DWORD,BOOL,DWORD,int,int,UINT);
static BOOL W32API IsDBCSLeadByte(uint8_t ch){(void)ch;return 0;}
static DWORD W32API GetOEMCP(void){return 437;}
static int W32API message_box(HWND owner,const char *text,const char *caption,unsigned style) {
    (void)owner;(void)style;printf("APP16_MESSAGEBOX %s: %s\n",caption?caption:"",text?text:"");return 1;
}
static int W32API save_dialog(struct open_dialog *d) {assert(d->max_file>13);strcpy(d->file,"C:\\CIUKI.TXT");return 1;}
struct print_dialog {uint32_t size;HWND owner;HANDLE mode,names;HDC dc;uint32_t flags;uint16_t from,to,min,max,copies;HINSTANCE instance;intptr_t data;uintptr_t hook,setup;const char *print_name,*setup_name;HANDLE print_template,setup_template;};
static int W32API print_dialog(struct print_dialog *d) {d->dc=(HDC)(uintptr_t)app16_printer_dc();assert(d->dc);return 1;}
extern unsigned app16_drive;extern char app16_cwd[26][80];
void app16_dos_full(const char *,char [300]);unsigned app16_dos_rename(const char *,const char *);unsigned app16_dos_kind(const char *);
static uint32_t dos_call(void *,struct w16_task *,struct ciuki_w32_win16_args *);
/* fx-inst-win16: CIUKI_APP16_DOSTRACE prints each INT 21h request and its
 * result (diagnostics of installer runs; names stay in the local log). */
static uint32_t dos(void *opaque,struct w16_task *task,struct ciuki_w32_win16_args *r) {
    static int trace=-1;if(trace<0)trace=getenv("CIUKI_APP16_DOSTRACE")!=0;
    uint32_t ax=r?r->eax&65535:0,bx=r?r->ebx&65535:0,cx=r?r->ecx&65535:0,dx_in=r?r->edx&65535:0;char name[64]={0};
    if(trace && r && (ax>>8==0x3c || ax>>8==0x3d || ax>>8==0x39 || ax>>8==0x3b || ax>>8==0x41 || ax>>8==0x43 || ax>>8==0x4e || ax>>8==0x5b || ax>>8==0x6c)) {
        uint32_t at;uint16_t off=(uint16_t)(ax>>8==0x6c?r->esi:r->edx);
        if(!w16_linear32(&active->selectors,(struct w16_address32){off,r->ds,0},1,0,&at))
            for(unsigned i=0;i<63;i++){uint8_t *b=w16_mock_memory_ops.pointer(&((struct app16 *)opaque)->mock,at+i,1);if(!b || !*b)break;name[i]=(char)*b;}
    }
    uint32_t e=dos_call(opaque,task,r);
    if(trace && r)fprintf(stderr,"DOS %04x bx=%04x cx=%04x dx=%04x %s -> e=%u cf=%u ax=%04x dx=%04x\n",ax,bx,cx,dx_in,name,e,r->eflags&1,r->eax&65535,r->edx&65535);
    return e;
}
static uint32_t dos_call(void *opaque,struct w16_task *task,struct ciuki_w32_win16_args *r) {
    struct app16 *a=opaque;if(!r)return 0;
    unsigned op=r->eax>>8&255;uintptr_t result=0;DWORD count=0;
    uint32_t address=0;void *data=0;
    if(op==0x3c || op==0x3d || op==0x3f || op==0x40 || op==0x6c) {
        uint32_t n=op==0x3c || op==0x3d || op==0x6c?128:r->ecx&65535,limit;
        /* fx-inst-win16: the extended open 6Ch (the host forwards 716Ch to it) names the file in DS:SI. */
        uint32_t name_off=(op==0x6c?r->esi:r->edx)&65535;
        /* fx-inst-win16: a file name near the end of its segment is read up to the limit. */
        if((op==0x3c || op==0x3d || op==0x6c) && !w16_sel_get_limit(&active->selectors,r->ds,&limit) && name_off<=limit &&
           limit-name_off+1<n)n=limit-name_off+1;
        if(w16_linear32(&active->selectors,(struct w16_address32){name_off,r->ds,0},n,op==0x3f,&address))return 487;
        data=w16_mock_memory_ops.pointer(&a->mock,address,n);if(!data)return 487;
    }
    r->eflags&=~1u;
    if(op==0x3c || op==0x3d || op==0x6c) {
        /* fx-inst-win16: AL bits 0-1 of 3Dh are the access mode (0 read, 1 write, 2 read/write); 6Ch has them in
         * BX and an action in DX (bit 0 open, bit 1 replace, bit 4 create): create/replace is 3Ch, open is 3Dh. */
        int create=op==0x3c || (op==0x6c && (r->edx&0x12));
        unsigned mode=op==0x6c?(r->ebx&3):(r->eax&3);
        assert(host_app_file(1,(uintptr_t)data,create?0x40000000:mode?0xc0000000:0x80000000,create?2:3,0,&result));
        if(result==(uintptr_t)-1){r->eflags|=1;r->eax=2;}else {r->eax=(uint32_t)result-0x6000+5;if(op==0x6c)r->ecx=create?2:1;}
    } else if(op==0x3f || op==0x40) {
        if(!host_app_file(op==0x3f?2:5,(r->ebx&65535)-5+0x6000,(uintptr_t)data,r->ecx&65535,(uintptr_t)&count,&result) || !result){r->eflags|=1;r->eax=6;}else r->eax=count;
    } else if(op==0x3e) {
        if(!host_app_file(6,(r->ebx&65535)-5+0x6000,0,0,0,&result) || !result){r->eflags|=1;r->eax=6;}else r->eax=0;
    } else if(op==0x42) {
        if(!host_app_file(4,(r->ebx&65535)-5+0x6000,((r->ecx&65535)<<16)|(r->edx&65535),r->eax&255,0,&result) || result==UINT32_MAX){r->eflags|=1;r->eax=6;}
        else {r->eax=result&65535;r->edx=result>>16;}
    } else if(op==0x39 || op==0x3a || op==0x41) {
        /* fx-bc-w16c round 4: MKDIR, RMDIR and UNLINK on the fixture disk
         * (DOS errors: 2 file, 3 path, 5 access, as MS-DOS 5 INT 21h). */
        char name[129]={0};
        if(w16_linear32(&active->selectors,(struct w16_address32){r->edx&65535,r->ds,0},1,0,&address))return 487;
        for(unsigned i=0;i<128;i++){uint8_t *b=w16_mock_memory_ops.pointer(&a->mock,address+i,1);if(!b)return 487;name[i]=(char)*b;if(!*b)break;}
        unsigned error=app16_dos_path(op,name);
        if(error){r->eflags|=1;r->eax=error;}else r->eax=0;
    } else if(op==0x36) {
        unsigned drive=r->edx&255;
        extern int app16_cdrom(void);
        /* A: and B: are floppies' letters here, C: a 2 GiB volume, D: the
         * CD-ROM when the run has one (a full 650 MB disc, nothing free, 2048
         * byte sectors); an installer asks the source drive's size. */
        if(drive==4 && app16_cdrom()){r->eax=1;r->ebx=0;r->ecx=2048;r->edx=330000;}
        else if(drive>3){r->eax=0xffff;}
        else {r->eax=64;r->ebx=40000;r->ecx=512;r->edx=60000;}   /* 2 GiB volume, 1.2 GiB free */
    } else if(op==0x43 || op==0x60) {
        /* fx-is5win16: attributes (43h AL=0) and TRUENAME (60h) on the
         * fixture disk, for OpenFile's Windows 3.1 search. */
        char name[129]={0};uint16_t off=(uint16_t)(op==0x60?r->esi:r->edx);
        if(w16_linear32(&active->selectors,(struct w16_address32){off,r->ds,0},1,0,&address))return 487;
        for(unsigned i=0;i<128;i++){uint8_t *b=w16_mock_memory_ops.pointer(&a->mock,address+i,1);if(!b)return 487;name[i]=(char)*b;if(!*b)break;}
        if(op==0x43) {
            unsigned kind=app16_dos_kind(name);
            if(!kind){r->eflags|=1;r->eax=2;}else{r->ecx=(r->ecx&~0xffffu)|(kind==2?0x10:0x20);r->eax&=~0xffffu;}
        } else {
            char full[300];app16_dos_full(name,full);
            if(w16_linear32(&active->selectors,(struct w16_address32){r->edi&65535,r->es,0},128,1,&address))return 487;
            uint8_t *out=w16_mock_memory_ops.pointer(&a->mock,address,128);if(!out)return 487;
            snprintf((char *)out,128,"%s",full);r->eax&=~0xffffu;
        }
    } else if(op==0x1a) {
        /* fx-wormsw16: the DTA (MS-DOS 5 INT 21h 1Ah/2Fh/4Eh/4Fh) */
        task->dos.dta_seg=r->ds;task->dos.dta_off=(uint16_t)r->edx;
    } else if(op==0x2f) {
        r->es=task->dos.dta_seg;r->ebx=(r->ebx&~0xffffu)|task->dos.dta_off;
    } else if(op==0x4e || op==0x4f) {
        uint8_t *dta=0;
        if(!w16_linear32(&active->selectors,(struct w16_address32){task->dos.dta_off,task->dos.dta_seg,0},43,1,&address))
            dta=w16_mock_memory_ops.pointer(&a->mock,address,43);
        if(!dta)return 487;
        unsigned slot,index,attributes;
        if(op==0x4e) {
            char name[129]={0};
            if(w16_linear32(&active->selectors,(struct w16_address32){r->edx&65535,r->ds,0},1,0,&address))return 487;
            for(unsigned i=0;i<128;i++){uint8_t *b=w16_mock_memory_ops.pointer(&a->mock,address+i,1);if(!b)return 487;name[i]=(char)*b;if(!*b)break;}
            slot=find_next++%16;snprintf(find_patterns[slot],sizeof find_patterns[slot],"%s",name);
            index=0;attributes=r->ecx&0xff;
        } else {
            if(dta[0]!=0x57 || dta[1]>=16){r->eflags|=1;r->eax=0x12;return 0;}
            slot=dta[1];index=dta[2]|dta[3]<<8;attributes=dta[4];
        }
        char found[13];unsigned attribute;uint32_t bytes;
        if(!app16_dos_find(find_patterns[slot],attributes,index,found,&attribute,&bytes)){r->eflags|=1;r->eax=op==0x4e?2:0x12;return 0;}
        memset(dta,0,43);dta[0]=0x57;dta[1]=(uint8_t)slot;dta[2]=(uint8_t)(index+1);dta[3]=(uint8_t)((index+1)>>8);dta[4]=(uint8_t)attributes;
        dta[0x15]=(uint8_t)attribute;dta[0x16]=0x00;dta[0x17]=0x60;dta[0x18]=0x71;dta[0x19]=0x26;   /* 12:00:00, 1999-03-17 */
        memcpy(dta+0x1a,&bytes,4);memcpy(dta+0x1e,found,13);r->eax&=~0xffffu;
    } else if(op==0x57) {
        r->ecx=(r->ecx&~0xffffu)|0x6000;r->edx=(r->edx&~0xffffu)|0x2671;   /* 12:00:00, 1999-03-17 */
    } else if(op==0x30) {
        r->eax=0x0a07;r->ebx&=~0xffffu;r->ecx&=~0xffffu;   /* MS-DOS 7.10, as run.c's INT 21h 30h */
    } else if(op==0x19) {
        r->eax=(r->eax&~0xffu)|task->dos.drive;
    } else if(op==0x0e) {
        if((r->edx&255)<26){task->dos.drive=(uint8_t)(r->edx&255);app16_drive=task->dos.drive;}r->eax=(r->eax&~0xffu)|26;
    } else if(op==0x3b || op==0x47 || op==0x56) {
        /* fx-inst-win16: CHDIR, GETCWD (DL drive, 0 default; DS:SI gets the
         * path without drive or leading backslash) and RENAME (DS:DX to
         * ES:DI), MS-DOS 5 semantics and errors (3 path, 0Fh drive). */
        char name[129]={0},target[129]={0};
        if(op!=0x47) {
            if(w16_linear32(&active->selectors,(struct w16_address32){r->edx&65535,r->ds,0},1,0,&address))return 487;
            for(unsigned i=0;i<128;i++){uint8_t *b=w16_mock_memory_ops.pointer(&a->mock,address+i,1);if(!b)return 487;name[i]=(char)*b;if(!*b)break;}
        }
        if(op==0x56) {
            if(w16_linear32(&active->selectors,(struct w16_address32){r->edi&65535,r->es,0},1,0,&address))return 487;
            for(unsigned i=0;i<128;i++){uint8_t *b=w16_mock_memory_ops.pointer(&a->mock,address+i,1);if(!b)return 487;target[i]=(char)*b;if(!*b)break;}
            unsigned error=app16_dos_rename(name,target);if(error){r->eflags|=1;r->eax=error;}else r->eax&=~0xffffu;
        } else if(op==0x3b) {
            char full[300];app16_dos_full(name,full);
            if(app16_dos_kind(full)!=2){r->eflags|=1;r->eax=3;}
            else {unsigned drive=(unsigned)(full[0]-'A');const char *rest=full+3;size_t n=strlen(rest);
                if(n && rest[n-1]=='\\')n--;if(n>=sizeof app16_cwd[0]){r->eflags|=1;r->eax=3;}
                else {memcpy(app16_cwd[drive],rest,n);app16_cwd[drive][n]=0;r->eax&=~0xffffu;}}
        } else {
            unsigned drive=(r->edx&255)?(r->edx&255)-1:task->dos.drive;
            if(drive>25){r->eflags|=1;r->eax=0x0f;return 0;}
            if(w16_linear32(&active->selectors,(struct w16_address32){r->esi&65535,r->ds,0},64,1,&address))return 487;
            uint8_t *out=w16_mock_memory_ops.pointer(&a->mock,address,64);if(!out)return 487;
            snprintf((char *)out,64,"%s",app16_cwd[drive]);r->eax=(r->eax&~0xffffu)|0x0100;
        }
    } else if(op==0x44) {
        /* fx-inst-win16: IOCTL (MS-DOS 5 INT 21h 44h): 00h device information
         * (handles 0-4 are the console and AUX/PRN devices, a file gives its
         * drive number), 01h set, 08h removable (A: removable), 09h remote
         * (the CD-ROM is a redirected MSCDEX drive, bit 12), 0Eh logical
         * map (none); other subfunctions are invalid (1). */
        unsigned sub=r->eax&255,handle=r->ebx&65535,drive=(r->ebx&255)?(r->ebx&255)-1:task->dos.drive;
        if(sub==0){r->edx=(r->edx&~0xffffu)|(handle<5?0x80d3u:handle<0x80?2u:2u);r->eax=(r->eax&~0xffffu)|(r->edx&0xffff);}
        else if(sub==1)r->eax&=~0xffffu;
        else if(sub==8){if(drive>25){r->eflags|=1;r->eax=0x0f;}else r->eax=(r->eax&~0xffffu)|(drive==0?0:1);}
        else if(sub==9){if(drive>25){r->eflags|=1;r->eax=0x0f;}else r->edx=(r->edx&~0xffffu)|(drive==3?0x1000u:0);}
        else if(sub==0x0e)r->eax&=~0xffu;
        else {r->eflags|=1;r->eax=1;}
    } else if(op==0x2a) {
        r->ecx=(r->ecx&~0xffffu)|1999;r->edx=(r->edx&~0xffffu)|0x0311;r->eax=(r->eax&~0xffu)|3;   /* Wednesday 1999-03-17 */
    } else if(op==0x2c) {
        r->ecx=(r->ecx&~0xffffu)|0x0c00;r->edx&=~0xffffu;   /* 12:00:00.00 */
    } else if(op==0x59) {
        r->eax=(r->eax&~0xffffu)|2;r->ebx=(r->ebx&~0xffffu)|0x0801;r->ecx&=~0xff00u;
    } else if(op==0x25 || op==0x35) {
        /* fx-is5win16: DOS3Call vectors (Windows' DOS3Call reaches the same
         * INT 21h; the fixture keeps no handler and answers a null vector). */
        if(op==0x35){r->es=0;r->ebx&=~0xffffu;}
    } else if(op==0x71) {
        /* fx-inst-win16 lane B round 2: the Windows 9x LFN search and volume calls (run.c forwards 714Eh/714Fh/71A0h/
         * 71A1h unchanged). The fixture disk has 8.3 names only, so the long name is the found name and the short
         * name is empty (RBIL 714Eh note). Handles are slot+1; the DOS errors are those of the kernel personality
         * (src/kernel/vm/dos_file_lfn.inc): 18 no more files, 6 invalid handle, 24 buffer too small. */
        static unsigned lfn_slot_index[16];static char lfn_slot_used[16];
        unsigned al=r->eax&255;
        uint8_t *record=0;
        if(al==0x4e || al==0x4f || al==0xa0) {
            uint32_t want=al==0xa0?32:318;
            if(w16_linear32(&active->selectors,(struct w16_address32){r->edi&65535,r->es,0},want,1,&address))return 487;
            record=w16_mock_memory_ops.pointer(&a->mock,address,want);if(!record)return 487;
        }
        if(al==0xa0) {
            if((r->ecx&65535)<4){r->eflags|=1;r->eax=24;return 0;}
            memcpy(record,"FAT",4);r->eax&=~0xffffu;r->ebx=(r->ebx&~0xffffu)|0x4006;r->ecx=(r->ecx&~0xffffu)|255;r->edx=(r->edx&~0xffffu)|260;
        } else if(al==0x4e || al==0x4f) {
            unsigned slot,attributes;char found[13];unsigned attribute;uint32_t bytes;
            if(al==0x4e) {
                char name[129]={0};
                if(w16_linear32(&active->selectors,(struct w16_address32){r->edx&65535,r->ds,0},1,0,&address))return 487;
                for(unsigned i=0;i<128;i++){uint8_t *b=w16_mock_memory_ops.pointer(&a->mock,address+i,1);if(!b)return 487;name[i]=(char)*b;if(!*b)break;}
                for(slot=0;slot<16 && lfn_slot_used[slot];slot++);
                if(slot==16){r->eflags|=1;r->eax=4;return 0;}
                snprintf(find_patterns[slot],sizeof find_patterns[slot],"%s",name);lfn_slot_index[slot]=0;
                attributes=r->ecx&0xff;
            } else {
                slot=(r->ebx&65535)-1;
                if(slot>=16 || !lfn_slot_used[slot]){r->eflags|=1;r->eax=6;return 0;}
                attributes=0x16;
            }
            if(!app16_dos_find(find_patterns[slot],attributes,lfn_slot_index[slot],found,&attribute,&bytes)){r->eflags|=1;r->eax=al==0x4e?2:18;return 0;}
            lfn_slot_index[slot]++;
            memset(record,0,318);
            uint32_t attr=attribute;memcpy(record,&attr,4);
            uint32_t low=(r->esi&65535)==1?0x26710000u:0;   /* date 1999-03-17 in the high word of DOS format */
            for(unsigned t=0;t<3;t++){uint32_t at=4+8*t;if((r->esi&65535)==1)memcpy(record+at,&low,4);else {uint64_t ft=125912558440000000ULL;memcpy(record+at,&ft,8);}}
            memcpy(record+0x20,&bytes,4);snprintf((char *)record+0x2c,260,"%s",found);
            if(al==0x4e){lfn_slot_used[slot]=1;r->eax=slot+1;}else r->eax=0x4f00|((slot+1)&255);
            r->ecx&=~0xffffu;
        } else if(al==0xa1) {
            unsigned slot=(r->ebx&65535)-1;
            if(slot>=16 || !lfn_slot_used[slot]){r->eflags|=1;r->eax=6;return 0;}
            lfn_slot_used[slot]=0;r->eax&=~0xffffu;
        } else {r->eflags|=1;r->eax=0x7100;}
    } else {fprintf(stderr,"fixture DOS %x\n",op);r->eflags|=1;r->eax=1;}
    return 0;
}
/* fx-is5win16: KERNEL32 services of the KERNEL.169/107 adapters
 * (GlobalMemoryStatus: 64 MiB free of 128 MiB, a period machine). */
static void W32API memory_status(uint32_t *status) {
    status[1]=50;status[2]=128u<<20;status[3]=64u<<20;status[4]=256u<<20;status[5]=192u<<20;status[6]=2047u<<20;status[7]=1984u<<20;
}
static uint32_t error_mode_value;
static uint32_t W32API set_error_mode(uint32_t mode){uint32_t old=error_mode_value;error_mode_value=mode;return old;}
/* fx-is5win16: a Win32 image a Win16 task starts (WinExec/LoadModule of a
 * PE, the InstallShield 5 hand-off to its 32-bit engine) is recorded with
 * its command line and show state; the fixture answers a module handle. */
static unsigned launches;
char *W32API CharUpperA(char *),*W32API CharLowerA(char *),*W32API CharNextA(const char *),*W32API CharPrevA(const char *,const char *);
DWORD W32API CharUpperBuffA(char *,DWORD),CharLowerBuffA(char *,DWORD);
BOOL W32API IsCharAlphaA(char),IsCharAlphaNumericA(char),IsCharUpperA(char),IsCharLowerA(char);
BOOL W32API GetWindowPlacement(HWND,void *),SetWindowPlacement(HWND,const void *);
HWND W32API GetDesktopWindow(void),GetAncestor(HWND,UINT);BOOL W32API InvertRect(HDC,const RECT *),OpenIcon(HWND);
DWORD W32API GetProfileStringA(const char *,const char *,const char *,char *,DWORD);
/* fx-inst-win16: SHELL.DLL ShellExecute (ACME's final "view the readme" step): the fixture records the request and
 * answers an instance above 32 (success); production binds the real shell32. */
/* fx-inst-win16: ExitWindows/ExitWindowsExec (an installer's "restart Windows"): the host model has no session
 * server, so the request is recorded and answered with success, as the shutdown service accepts it. */
static int W32API exit_windows(unsigned flags,unsigned reserved) {
    (void)reserved;printf("APP16_EXITWINDOWS flags=%u\n",flags);
    /* The session ends: every live task ends at the return of this call, as the kernel ends the group. */
    for(unsigned j=0;active && j<W16_TASKS_MAX;j++)
        if(active->tasks[j].flags&W16_TASK_LIVE){active->state[j].exiting=1;active->state[j].exit_code=0;}
    return 1;
}
static uintptr_t W32API shell_execute(void *window,const char *verb,const char *file,const char *parameters,const char *directory,int show) {
    (void)window;printf("APP16_SHELLEXECUTE verb=%s file=%s parameters=%s directory=%s show=%d\n",verb?verb:"",file?file:"",
        parameters?parameters:"",directory?directory:"",show);return 33;
}
uint8_t *app16_files_get(const char *,size_t *);
static uint32_t launch_pe(void *p,const char *command,uint16_t show) {
    (void)p;launches++;printf("APP16_LAUNCH_PE show=%u %s\n",show,command);
    /* win16fix: the launched image as it is at the hand-off. An InstallShield stub deletes its
     * expanded engine when the engine has ended, and this fixture's child ends at once, so the
     * disk no longer holds it after the run. */
    char path[260];unsigned n=0;const char *q=command;int quoted=*q=='"';if(quoted)q++;
    while(*q && n+1<sizeof(path) && (quoted?*q!='"':*q!=' '))path[n++]=*q++;
    path[n]=0;size_t size=0;uint8_t *image=app16_files_get(path,&size);
    if(image) {
        uint32_t pe=size>=64?(uint32_t)image[60]|(uint32_t)image[61]<<8|(uint32_t)image[62]<<16|(uint32_t)image[63]<<24:0;
        int valid=size>=64 && image[0]=='M' && image[1]=='Z' && pe<=size-4 && !memcmp(image+pe,"PE\0\0",4);
        printf("APP16_LAUNCH_IMAGE pe=%d bytes=%zu\n",valid,size);free(image);
    } else printf("APP16_LAUNCH_IMAGE missing\n");
    return 33;
}
/* fx-inst-win16: the natives of inst16.c (DDEML, menus, help, SPI). */
UINT W32API DdeInitializeA(DWORD *,void *,DWORD,DWORD);BOOL W32API DdeUninitialize(DWORD);UINT W32API DdeGetLastError(DWORD);
uintptr_t W32API DdeCreateStringHandleA(DWORD,const char *,int);BOOL W32API DdeFreeStringHandle(DWORD,uintptr_t);
int W32API DdeCmpStringHandles(uintptr_t,uintptr_t);DWORD W32API DdeQueryStringA(DWORD,uintptr_t,char *,DWORD,int);
uintptr_t W32API DdeNameService(DWORD,uintptr_t,uintptr_t,UINT);uintptr_t W32API DdeConnect(DWORD,uintptr_t,uintptr_t,void *);
BOOL W32API DdeDisconnect(uintptr_t);uintptr_t W32API DdeClientTransaction(void *,DWORD,uintptr_t,uintptr_t,UINT,UINT,DWORD,DWORD *);
uintptr_t W32API DdeCreateDataHandle(DWORD,const void *,DWORD,DWORD,uintptr_t,UINT,UINT);DWORD W32API DdeGetData(uintptr_t,void *,DWORD,DWORD);
BOOL W32API DdeFreeDataHandle(uintptr_t);void *W32API DdeAccessData(uintptr_t,DWORD *);BOOL W32API DdeUnaccessData(uintptr_t);
BOOL W32API WinHelpA(HWND,const char *,UINT,uintptr_t);
DWORD W32API GetCurrentThreadId(void);
int W32API ExcludeUpdateRgn(DWORD,HWND);   /* fx-inst-win16 (ACME block of inst16.c) */
uint32_t W32API RegOpenKeyA(uint32_t,const char *,uint32_t *),RegCreateKeyA(uint32_t,const char *,uint32_t *),RegCloseKey(uint32_t),
    RegDeleteKeyA(uint32_t,const char *),RegSetValueA(uint32_t,const char *,uint32_t,const char *,uint32_t),
    RegQueryValueA(uint32_t,const char *,char *,uint32_t *),RegEnumKeyA(uint32_t,uint32_t,char *,uint32_t);
#define EXPORT(n) {#n,(uintptr_t)n}
static uintptr_t resolve(void *p,const char *module,const char *name) {
    (void)p;
    /* fx-wormsw16: the natives a run binds, for the production export closure */
    if(getenv("CIUKI_APP16_LIVE"))fprintf(stderr,"RESOLVE %s %s\n",module,name);
    if(!strcmp(name,"lstrlenA"))return (uintptr_t)w32_strlen;
    if(!strcmp(module,"gdi32.dll")) {
        void *proc=host_gdi_proc(name);
        if(!proc)fprintf(stderr,"unbound fixture native %s!%s\n",module,name);
        return (uintptr_t)proc;
    }
    static const struct {const char *name;uintptr_t address;} functions[]={
        {"ShellExecuteA",(uintptr_t)shell_execute},{"GetSaveFileNameA",(uintptr_t)save_dialog},{"MessageBoxA",(uintptr_t)message_box},EXPORT(IsDBCSLeadByte),EXPORT(GetOEMCP),EXPORT(CharToOemBuffA),EXPORT(OemToCharBuffA),EXPORT(OemKeyScan),EXPORT(VkKeyScanA),
        EXPORT(GetKeyboardType),EXPORT(MapVirtualKeyA),EXPORT(GetKeyNameTextA),EXPORT(ToAscii),EXPORT(MessageBeep),EXPORT(CreateIconFromResourceEx),EXPORT(DestroyIcon),EXPORT(SetWindowLongA),EXPORT(GetWindowLongA),{"PrintDlgA",(uintptr_t)print_dialog},
        EXPORT(GetWindowsDirectoryA),EXPORT(GetSystemDirectoryA),EXPORT(GetTickCount),
        EXPORT(GetProfileIntA),EXPORT(WriteProfileStringA),EXPORT(WritePrivateProfileStringA),
        EXPORT(GetFileVersionInfoSizeA),EXPORT(GetFileVersionInfoA),EXPORT(VerFindFileA),EXPORT(VerInstallFileA),EXPORT(GlobalAddAtomA),EXPORT(GlobalDeleteAtom),EXPORT(lstrcmpiA),EXPORT(PackDDElParam),EXPORT(UnpackDDElParam),EXPORT(FreeDDElParam),
        EXPORT(LoadMenuIndirectA),EXPORT(DestroyMenu),EXPORT(GetWindowThreadProcessId),EXPORT(FillRect),EXPORT(RegisterClassA),EXPORT(CreateWindowExA),EXPORT(DefWindowProcA),
        EXPORT(LoadIconA),EXPORT(LoadCursorA),EXPORT(ShowWindow),EXPORT(UpdateWindow),
        EXPORT(InvalidateRect),EXPORT(GetClientRect),EXPORT(MoveWindow),EXPORT(SetWindowTextA),EXPORT(GetWindowTextA),
        EXPORT(BeginPaint),EXPORT(EndPaint),EXPORT(GetDC),EXPORT(ReleaseDC),EXPORT(DestroyWindow),
        EXPORT(TranslateMessage),EXPORT(TranslateAcceleratorA),EXPORT(CreateAcceleratorTableA),
        EXPORT(GetWindowWord),EXPORT(SetFocus),EXPORT(PostQuitMessage),EXPORT(SendMessageA),EXPORT(GetClassNameA),
        EXPORT(GlobalAlloc),EXPORT(GlobalLock),EXPORT(GlobalUnlock),EXPORT(GlobalFree),EXPORT(GlobalSize),
        /* fx-bc-w16c round 4: temporary files, VER builtins, DDE, clipboard. */
        EXPORT(GetTempPathA),EXPORT(GetTempFileNameA),EXPORT(GetCurrentDirectoryA),EXPORT(GetDriveTypeA),EXPORT(CreateFileA),
        EXPORT(CloseHandle),EXPORT(ReadFile),EXPORT(GetFileSize),EXPORT(GetLastError),EXPORT(MoveFileA),EXPORT(DeleteFileA),
        EXPORT(GetFileAttributesA),EXPORT(GetCurrentProcessId),EXPORT(GlobalGetAtomNameA),EXPORT(OpenClipboard),EXPORT(CloseClipboard),
        EXPORT(EmptyClipboard),EXPORT(SetClipboardData),EXPORT(GetClipboardData),EXPORT(CountClipboardFormats),EXPORT(EnumClipboardFormats),
        EXPORT(RegisterClipboardFormatA),EXPORT(GetClipboardFormatNameA),EXPORT(IsClipboardFormatAvailable),EXPORT(GetPriorityClipboardFormat),
        EXPORT(GetClipboardOwner),EXPORT(GlobalFindAtomA),EXPORT(lstrcmpA),
        EXPORT(GetClipboardSequenceNumber),   /* fx-w16r7: transfer.c foreign-change check */
        /* fx-is5win16: compat31.c and the KERNEL.107/169/137 services. */
        EXPORT(DrawTextA),EXPORT(IsDialogMessageA),EXPORT(IsChild),EXPORT(RegisterWindowMessageA),EXPORT(CharUpperA),
        EXPORT(CharLowerA),EXPORT(CharUpperBuffA),EXPORT(CharLowerBuffA),EXPORT(CharNextA),EXPORT(CharPrevA),
        EXPORT(IsCharAlphaA),EXPORT(IsCharAlphaNumericA),EXPORT(IsCharUpperA),EXPORT(IsCharLowerA),
        EXPORT(GetWindowPlacement),EXPORT(SetWindowPlacement),EXPORT(DispatchMessageA),
        {"GlobalMemoryStatus",(uintptr_t)memory_status},{"SetErrorMode",(uintptr_t)set_error_mode},
        /* fx-is5win16: the remaining typed USER/KERNEL adapters of exports.json
         * this fixture links (an original setup stub reaches many of them). */
        EXPORT(GetPrivateProfileIntA),EXPORT(GetPrivateProfileStringA),EXPORT(GetProfileStringA),
        EXPORT(BringWindowToTop),EXPORT(CheckDlgButton),EXPORT(CheckMenuItem),EXPORT(CheckRadioButton),
        EXPORT(ClientToScreen),EXPORT(CloseWindow),EXPORT(CopyRect),EXPORT(CreateMenu),EXPORT(CreatePopupMenu),
        EXPORT(DeleteMenu),EXPORT(DestroyCursor),EXPORT(DrawIcon),EXPORT(DrawMenuBar),EXPORT(EnableMenuItem),
        EXPORT(EnableWindow),EXPORT(EndDialog),EXPORT(FindWindowA),EXPORT(FrameRect),EXPORT(GetActiveWindow),
        EXPORT(GetAsyncKeyState),EXPORT(GetCursorPos),EXPORT(GetDesktopWindow),EXPORT(GetDialogBaseUnits),
        EXPORT(GetDlgCtrlID),EXPORT(GetDlgItem),EXPORT(GetDlgItemTextA),EXPORT(GetDoubleClickTime),EXPORT(GetFocus),
        EXPORT(GetKeyState),EXPORT(GetMenu),EXPORT(GetMenuItemCount),EXPORT(GetMenuItemID),EXPORT(GetParent),
        EXPORT(GetScrollPos),EXPORT(GetSubMenu),EXPORT(GetSysColor),EXPORT(GetSystemMenu),EXPORT(GetSystemMetrics),
        EXPORT(GetUpdateRect),EXPORT(GetWindow),EXPORT(GetWindowDC),EXPORT(GetWindowRect),EXPORT(GetWindowTextLengthA),
        EXPORT(InflateRect),EXPORT(IntersectRect),EXPORT(InvertRect),EXPORT(IsDlgButtonChecked),EXPORT(IsIconic),
        EXPORT(IsRectEmpty),EXPORT(IsWindow),EXPORT(IsWindowEnabled),EXPORT(IsWindowVisible),EXPORT(KillTimer),
        EXPORT(MapDialogRect),EXPORT(OffsetRect),EXPORT(OpenIcon),EXPORT(ReleaseCapture),EXPORT(RemoveMenu),
        EXPORT(ScreenToClient),EXPORT(SetActiveWindow),EXPORT(SetCapture),EXPORT(SetCursor),EXPORT(SetCursorPos),
        EXPORT(SetDlgItemInt),EXPORT(SetDlgItemTextA),EXPORT(SetDoubleClickTime),EXPORT(SetMenu),EXPORT(SetParent),
        EXPORT(SetRect),EXPORT(SetRectEmpty),EXPORT(SetScrollPos),EXPORT(SetScrollRange),EXPORT(SetWindowPos),
        EXPORT(SetWindowWord),EXPORT(GetClassInfoA),EXPORT(SetTimer),EXPORT(EndMenu),EXPORT(GetAncestor),EXPORT(CreateDialogIndirectParamA),EXPORT(DialogBoxIndirectParamA),
        EXPORT(LoadBitmapA),EXPORT(PostMessageA),EXPORT(PostThreadMessageA),EXPORT(ShowCursor),EXPORT(UnionRect),EXPORT(UnregisterClassA),EXPORT(ValidateRect),
        /* fx-inst-win16 */
        EXPORT(DdeInitializeA),EXPORT(DdeUninitialize),EXPORT(DdeGetLastError),EXPORT(DdeCreateStringHandleA),EXPORT(DdeFreeStringHandle),
        EXPORT(DdeCmpStringHandles),EXPORT(DdeQueryStringA),EXPORT(DdeNameService),EXPORT(DdeConnect),EXPORT(DdeDisconnect),
        EXPORT(DdeClientTransaction),EXPORT(DdeCreateDataHandle),EXPORT(DdeGetData),EXPORT(DdeFreeDataHandle),EXPORT(DdeAccessData),
        EXPORT(DdeUnaccessData),EXPORT(WinHelpA),{"ExitWindowsEx",(uintptr_t)exit_windows},EXPORT(EnumWindows),EXPORT(GetClassLongA),EXPORT(SetClassLongA),
        EXPORT(RedrawWindow),EXPORT(InsertMenuA),EXPORT(ModifyMenuA),EXPORT(SystemParametersInfoA),EXPORT(GetMenuStringA),
        EXPORT(GetLastActivePopup),EXPORT(GetCurrentThreadId),EXPORT(RegOpenKeyA),EXPORT(RegCreateKeyA),EXPORT(RegCloseKey),EXPORT(RegDeleteKeyA),EXPORT(RegSetValueA),EXPORT(RegQueryValueA),EXPORT(RegEnumKeyA),EXPORT(SetWindowsHookExA),EXPORT(UnhookWindowsHookEx),EXPORT(CallNextHookEx),EXPORT(CallMsgFilterA),EXPORT(DrawFocusRect),EXPORT(EnumChildWindows),EXPORT(GetScrollRange),EXPORT(GetCursor),
        /* fx-inst-win16 (ACME block of inst16.c) */
        EXPORT(GetPropA),EXPORT(SetPropA),EXPORT(RemovePropA),EXPORT(HideCaret),EXPORT(ShowCaret),EXPORT(GetCapture),EXPORT(ExcludeUpdateRgn)
    };
    for(unsigned i=0;i<sizeof(functions)/sizeof(functions[0]);i++)if(!strcmp(name,functions[i].name))return functions[i].address;
    fprintf(stderr,"unbound fixture native %s!%s\n",module,name);return 0;
}
/* fx-bc-w16c round 2: the paired 32-bit DLL of the generic-thunk fixture
 * (thunk16.c). Production loads a PE DLL into the host process and calls
 * it natively (main.c); this model stands for THUNK32.DLL: each call is
 * printed with its argument count, convention and arguments, and pointers
 * are the flat (linear) addresses GetVDMPointer32W/CallProc32W convert. */
static uint32_t thunk32_uses;
static uint32_t flat_connect(void);
static uint32_t flat32;
static uint32_t load32(void *p,const char *path,uint32_t file,uint32_t flags) {
    (void)p;size_t n=strlen(path);
    printf("APP16_THUNK32 load %s %u %u\n",path,file,flags);
    if(n<11 || strcasecmp(path+n-11,"THUNK32.DLL"))return 0;
    thunk32_uses++;
    if(thunk32_uses==1 && getenv("CIUKI_APP16_LIBDIR") && !getenv("CIUKI_APP16_NOCONNECT"))flat_connect();
    return 0x10000000u;
}
static uint32_t free32(void *p,uint32_t module) {
    (void)p;if(module!=0x10000000u || !thunk32_uses)return 0;
    thunk32_uses--;printf("APP16_THUNK32 free %u\n",thunk32_uses);
    if(!thunk32_uses && flat32){active->memory->release(active->memory_cookie,flat32,4096);flat32=0;}
    return 1;
}
static uint32_t proc32(void *p,uint32_t module,const char *name,uint32_t ordinal) {
    (void)p;static const char *const names[]={"Add3","Upper","SumCdecl","Echo"};
    if(module!=0x10000000u || !thunk32_uses)return 0;
    for(unsigned n=0;n<4;n++)if(name?!strcmp(name,names[n]):ordinal==n+1)return 0x10001000u+n;
    return 0;
}
static uint32_t call32(void *p,uint32_t proc,const uint32_t *arguments,unsigned count,int cdecl_target) {
    (void)p;printf("APP16_THUNK32 call %x %u %s",proc,count,cdecl_target?"cdecl":"stdcall");
    for(unsigned n=0;n<count;n++)printf(" %x",arguments[n]);
    printf("\n");
    switch(proc) {
    case 0x10001000u:return count==3 && !cdecl_target?arguments[0]*100+arguments[1]*10+arguments[2]:0xdeadu;
    case 0x10001001u: {
        if(count!=2 || cdecl_target || !arguments[0])return 0xdeadu;
        uint8_t *text=active->memory->pointer(active->memory_cookie,arguments[0],arguments[1]);
        if(!text)return 0xdeadu;
        for(uint32_t n=0;n<arguments[1];n++)if(text[n]>='a' && text[n]<='z')text[n]-=32;
        return arguments[1];
    }
    case 0x10001002u: {
        if(!cdecl_target)return 0xdeadu;uint32_t sum=0;
        for(unsigned n=0;n<count;n++)sum+=arguments[n];return sum;
    }
    case 0x10001003u:return count==1?arguments[0]:0xdeadu;
    }
    return 0xdeadu;
}
/* fx-bc-w16c round 2: DLL files of a fixture run come from
 * CIUKI_APP16_LIBDIR (module name, ".DLL" appended without an extension);
 * each image stays live until the run ends, as the loader requires. */
static uint8_t *library_images[64];
static unsigned library_count;
/* fx-inst-win16: a fixture disk file for the Windows 3.1 search order of
 * a bare module name (search.c, as the production host's find_image):
 * the current directory, C:\WINDOWS, C:\WINDOWS\SYSTEM, the task's
 * directory, PATH. */
static int disk_probe(void *p,const char *candidate,char *out,uint32_t cap) {
    (void)p;if(app16_dos_kind(candidate)!=1)return 0;
    char full[300];app16_dos_full(candidate,full);snprintf(out,cap,"%s",full);return 1;
}
static uint32_t open_library(void *p,const char *module,const uint8_t **bytes,uint32_t *size,char *path,uint32_t capacity) {
    (void)p;const char *dir=getenv("CIUKI_APP16_LIBDIR");
    if(library_count==64)return 2;
    if(!strchr(module,'\\') && !strchr(module,':')) {
        char found[W16_MODULE_PATH],application[W16_MODULE_PATH]={0};
        int current=active && active->binding.current?(int)(active->binding.current-active->tasks):-1;
        if(current>=0)snprintf(application,sizeof application,"%s",active->loader.modules[active->state[current].slot].path);
        if(w16_search(module,".DLL",application,"C:\\WINDOWS","C:\\WINDOWS\\SYSTEM","C:\\WINDOWS",disk_probe,0,found,sizeof found)) {
            size_t disk_size;uint8_t *disk=app16_files_get(found,&disk_size);
            if(disk) {
                library_images[library_count++]=disk;*bytes=disk;*size=(uint32_t)disk_size;
                snprintf(path,capacity,"%s",found);return 0;
            }
        }
    }
    /* Round 4: a module named with a directory is read from the fixture
     * disk (a setup engine expanded into a temporary directory). */
    if(strchr(module,'\\') || strchr(module,':')) {
        size_t disk_size;uint8_t *disk=app16_files_get(module,&disk_size);
        if(disk) {
            library_images[library_count++]=disk;*bytes=disk;*size=(uint32_t)disk_size;
            snprintf(path,capacity,"%s",module);for(char *c=path;*c;c++)if(*c>='a' && *c<='z')*c-=32;
            return 0;
        }
    }
    if(!dir)return 2;
    const char *base=module;for(const char *c=module;*c;c++)if(*c=='\\' || *c=='/' || *c==':')base=c+1;
    char file[512];snprintf(file,sizeof file,"%s/%s%s",dir,base,strchr(base,'.')?"":".DLL");
    for(char *c=file+strlen(dir)+1;*c;c++)if(*c>='a' && *c<='z')*c-=32;
    FILE *f=fopen(file,"rb");if(!f)return 2;
    uint8_t *image=malloc(1<<20);size_t n=image?fread(image,1,1<<20,f):0;fclose(f);
    if(!n){free(image);return 2;}
    library_images[library_count++]=image;*bytes=image;*size=(uint32_t)n;
    snprintf(path,capacity,"C:\\WINDOWS\\SYSTEM\\%s%s",base,strchr(base,'.')?"":".DLL");
    for(char *c=path;*c;c++)if(*c>='a' && *c<='z')*c-=32;
    /* Round 3: the module file is also on the fixture disk at that path, as
     * Windows finds it there: a Win386 DLL supervisor reads its own file
     * (GetModuleFileName, INT 21h open/read) to load the 32-bit image. */
    app16_files_put(path,image,n);
    return 0;
}
/* The 32-bit half of the flat-thunk fixture (thkdll16.asm): THUNK32.DLL's
 * DllMain calls KERNEL32 ThunkConnect32 with its ThunkDataSL32 (SL01, the
 * same checksum, offsetTargetTable at 20h relative to the thunk-data name),
 * placed in this process's memory; the target bodies read the 16-bit frame
 * through EBX (EBX+22 = first argument) and return DX:AX and CL. */
static uint32_t flat_connect(void) {
    if(!active->memory->commit || active->memory->commit(active->memory_cookie,4096,&flat32))return 0;
    uint8_t *data=active->memory->pointer(active->memory_cookie,flat32,4096);
    memset(data,0,4096);memcpy(data,"SL01",4);data[4]=0xcd;data[5]=0xab;data[6]=0x34;data[7]=0x12;
    memcpy(data+0x100,"THK_THUNKDATA16",16); /* the 16-bit thunk data name */
    uint32_t table=0x200-0x100;memcpy(data+0x20,&table,4);
    uint32_t targets[3]={0x10002000u,0x10002001u,0x10002002u};memcpy(data+0x200,targets,12);
    uint32_t r=w16_host_thunk_connect32(active,flat32,flat32+0x100,"THKDLL16.DLL","THUNK32.DLL",0x10000000u,1);
    uint32_t back;memcpy(&back,data+0x0c,4);
    printf("APP16_THUNK32 connect %u data=%s\n",r,back?"set":"none");
    return r;
}
/* fx-bc-w16c round 3: the 32->16 half of THUNK32.DLL, run from the body of
 * the SL target ThkLs. It connects its ThunkDataLS32 ("LS01", same checksum
 * as THK_THUNKDATA16LS) and calls the 16-bit targets of the LS table the
 * way KERNEL32 QT_Thunk/FT_Thunk hand them to the host (production: the
 * provider of w32/win16_thunk.h): argument blocks on a "32-bit stack" in
 * this process's memory, MapLS aliases, an FT structure pointer. Each
 * check sets one bit of the result (0xff = all). */
static uint32_t ls_call(uint32_t target,uint32_t args,uint32_t bytes,uint32_t map,struct w16_call16 *c) {
    *c=(struct w16_call16){.target=target,.args=args,.bytes=bytes,.map=map,.copy_back=map!=0};
    return w16_host_call16(active,c);
}
static uint32_t ls_body(void) {
    uint8_t *page=active->memory->pointer(active->memory_cookie,flat32,4096),*stack=page+0x800;
    uint32_t mask=0,args=flat32+0x800,targets[5]={0},table=0,e;struct w16_call16 c;uint16_t w[8];
    memset(page+0x300,0,0x100);memcpy(page+0x300,"LS01\x01\xef\x78\x56",8);strcpy((char *)page+0x380,"THK_THUNKDATA16LS");
    uint32_t r=w16_host_thunk_connect32(active,flat32+0x300,flat32+0x380,"THKDLL16.DLL","THUNK32.DLL",0x10000000u,1);
    memcpy(&table,page+0x308,4);
    uint8_t *t=table?active->memory->pointer(active->memory_cookie,table,20):0;
    if(t)memcpy(targets,t,20);
    if(r==1 && t && targets[0] && targets[1] && targets[2] && targets[3] && targets[4])mask|=1;
    w[0]=7;w[1]=300;memcpy(stack,w,4); /* Pascal Ls16Mul(300, 7): b at the lowest address */
    if(!ls_call(targets[0],args,4,0,&c) && ((c.edx&65535u)<<16|(c.eax&65535u))==2100 && c.popped==4)mask|=2;
    uint32_t buffer=flat32+0x405;memset(page+0x400,0,32);
    uint32_t seg=w16_host_map_ls(active,buffer),seg2=w16_host_map_ls(active,buffer+3);
    if(seg>>16 && seg2>>16==seg>>16 && (seg2&65535u)==(seg&65535u)+3 && w16_host_map_sl(active,seg)==buffer &&
       w16_host_map_ls(active,0x1234)==0x1234)mask|=4;
    w[0]='W';w[1]=6;w[2]=(uint16_t)seg;w[3]=(uint16_t)(seg>>16);memcpy(stack,w,8);
    if(!ls_call(targets[1],args,8,0,&c) && (c.eax&65535u)==6 && c.popped==8 && !memcmp(page+0x405,"WWWWWW",6) &&
       !page[0x404] && !page[0x40b])mask|=8;
    w16_host_unmap_ls(active,seg2);w16_host_unmap_ls(active,seg);
    unsigned uses=1;for(unsigned n=0;n<W16_MAPLS_MAX;n++)if(active->maps[n].selector==seg>>16)uses=active->maps[n].count;
    /* FT: Ls16Rect(&rect) with the structure copied into the block. */
    uint32_t pointer=args+4;int16_t rect[4]={10,20,0,0};memcpy(stack,&pointer,4);memcpy(stack+4,rect,8);
    e=ls_call(targets[2],args,12,1,&c);memcpy(rect,stack+4,8);
    uint32_t back;memcpy(&back,stack,4);
    if(!e && (c.eax&65535u)==110 && c.popped==4 && rect[2]==110 && rect[3]==70 && rect[0]==10 && back==pointer)mask|=16;
    w[0]=50;w[1]=8;memcpy(stack,w,4); /* cdecl Ls16Sub(50, 8): the caller pops */
    if(!ls_call(targets[3],args,4,0,&c) && (c.eax&65535u)==42 && c.popped==0)mask|=32;
    c=(struct w16_call16){.target=targets[4],.esi=5,.edi=9};
    if(!w16_host_call16(active,&c) && (c.eax&65535u)==14 && (c.ecx&65535u)==0x77 && !c.popped)mask|=64;
    /* Refusals without a fault: an oversized block; LS01 data of a 16-bit
     * DLL that cannot be loaded; MapLS references released. */
    if(ls_call(targets[0],args,W16_CALL16_BYTES+2,0,&c)==87 && !uses &&
       !w16_host_thunk_connect32(active,flat32+0x300,flat32+0x380,"NOSUCH16.DLL","THUNK32.DLL",0x10000000u,1) &&
       w16_host_thunk_connect32(active,flat32+0x300,flat32+0x380,"THKDLL16.DLL","THUNK32.DLL",0x10000000u,0)==1)mask|=128;
    printf("APP16_THUNK32 ls connect %u table=%s mask=%x\n",r,t?"set":"none",mask);
    return mask;
}
static uint32_t call_sl(void *p,uint32_t target,uint32_t frame,uint32_t *edx,uint32_t *ecx) {
    (void)p;uint8_t *f=active->memory->pointer(active->memory_cookie,frame,32);
    if(!f){*ecx=0;return 0;}
    uint16_t bp,ip,cs,a;uint32_t b;memcpy(&bp,f+16,2);memcpy(&ip,f+18,2);memcpy(&cs,f+20,2);
    if(target==0x10002000u) {
        memcpy(&b,f+22,4);memcpy(&a,f+26,2);uint32_t r=a+b;
        printf("APP16_THUNK32 sl ThkAdd %u %x return=%s\n",a,b,cs?"far":"none");
        *edx=r>>16;*ecx=6;return r&0xffffu;
    }
    if(target==0x10002001u){memcpy(&a,f+22,2);printf("APP16_THUNK32 sl ThkNeg %u\n",a);*edx=0;*ecx=2;return (uint16_t)-a;}
    if(target==0x10002002u){uint32_t mask=ls_body();*edx=mask>>16;*ecx=0;return mask&0xffffu;}
    *ecx=0;return 0;
}
/* fx-inst-win16: CIUKI_APP16_DEFAULTS=N: after N waits of the fixture
 * kernel with no API call of the task in between (a modal dialog or
 * message box waiting for the user), Enter goes to the active window, as
 * the H1 harness's "defaults" action does for Win32 installers. */
void ui_fixture_enter(HWND);
void ui_fixture_input(HWND,unsigned,unsigned);
void u32_pump(void);
void ui_kernel_schedule(void (*)(void));
static void defaults_fire(void) {
    defaults_waits=0;defaults_sent++;
    /* CIUKI_APP16_SCRIPT="Name|TAB|Company|ENTER|...": what the operator types at each idle dialog, one item
     * per trigger (text is typed character by character; ENTER, TAB and ESC are keys); Enter once it is spent. */
    static const char *script;static int script_read;
    if(!script_read){script=getenv("CIUKI_APP16_SCRIPT");script_read=1;}
    if(script && *script) {
        char item[96];unsigned n=0;while(script[n] && script[n]!='|' && n<sizeof(item)-1){item[n]=script[n];n++;}
        item[n]=0;script+=n;if(*script=='|')script++;
        if(!strcmp(item,"ENTER"))ui_fixture_input(0,28,'\r');
        else if(!strcmp(item,"TAB"))ui_fixture_input(0,15,'\t');
        else if(!strcmp(item,"ESC"))ui_fixture_input(0,1,27);
        else for(unsigned k=0;item[k];k++)ui_fixture_input(0,0,(unsigned char)item[k]);
        fprintf(stderr,"APP16_DEFAULTS script %s\n",item);
    } else {ui_fixture_enter(0);fprintf(stderr,"APP16_DEFAULTS enter %u\n",defaults_sent);}
}
static int child_running;
/* win16fix: the host's diagnostic op (production main.c ui_diagnostic logs it on the serial line). */
static void host_diagnostic(void *p,const char *reason,uint32_t error) {(void)p;printf("APP16_DIAGNOSTIC %s:%u\n",reason,error);}
/* fx-inst-win16: a dynamic lookup (GetProcAddress, LoadLibrary of a builtin export) with its name and result. */
static void demand_trace(void *p,const char *module,unsigned ordinal,const char *name,int ok) {
    (void)p;if(getenv("CIUKI_APP16_LIVETRACE"))fprintf(stderr,"LOOKUP %s %s %u %s\n",ok?"hit":"MISS",module,ordinal,name);
}
/* fx-inst-win16: Windows 3.x SendMessage between tasks calls the window
 * procedure of the other task at once. The fixture runs a WinExec'd child
 * nested in its parent's wait, on the same native thread; a message the
 * child sends to a window of the parent (an installer's registered
 * broadcast) is therefore served here, while the child waits for its
 * reply: the parent's logical thread takes its sent messages, as
 * schedule_peer does in user32_test.c, then the child goes on. */
static void app16_schedule(void) {
    static unsigned calls,nesting;
    if(getenv("CIUKI_APP16_DEFAULTS_DEBUG") && !(++calls%1000))fprintf(stderr,"APP16_DEFAULTS waits %u\n",calls);
    if(child_running && ui_kernel_current()==1 && !nesting) {
        /* The parent's window procedure runs as the parent's task: the callback needs that task
         * current and holding the cooperative token, as when the parent's thread takes its turn. */
        MSG message;struct w16_task *current=active->binding.current;uint32_t token=active->token;
        nesting++;
        if(parent_task>=0){active->binding.current=&active->tasks[parent_task];active->token=active->state[parent_task].tid;}
        ui_kernel_switch(0);
        PeekMessageA(&message,0,0,0,0x40u<<16);   /* QS_SENDMESSAGE */
        ui_kernel_switch(1);
        active->binding.current=current;active->token=token;nesting--;
    }
    if(!defaults_idle || ++defaults_waits<defaults_idle || defaults_sent>=256)return;
    defaults_fire();
    if(!nesting){nesting++;u32_pump();nesting--;}   /* a modal dialog's wait receives the Enter just queued */
}
static void pause_cpu(void *p) {
    (void)p;
    if(child_pending<0 || ui_kernel_current() || !active)return;
    unsigned child=(unsigned)child_pending;child_pending=-1;
    ui_kernel_switch(1);child_running=1;
    child_status=w16_host_execute(active,child);child_exit=active->state[child].exit_code;children++;
    child_running=0;ui_kernel_switch(0);
    printf("APP16_CHILD status=%u exit=%u\n",child_status,child_exit);
}
int app16_main(int,char **);
void test_w16apps(void) {
    const char *image=getenv("CIUKI_APP16_IMAGE");assert(image);char *args[]={"app16",(char *)image,getenv("CIUKI_APP16_COMMAND")};
    callback_count=0;memset(callback_live,0,sizeof callback_live);assert(!app16_main(3,args));
}
int app16_main(int argc, char **argv)
{
    if (argc < 3) { fprintf(stderr, "usage: app16_host_test image.exe command-line\n"); return 2; }
    FILE *f = fopen(argv[1], "rb");
    if (!f) return 2;
    static uint8_t image[1 << 20];
    size_t n = fread(image, 1, sizeof image, f);
    fclose(f);
    struct app16 *a = calloc(1, sizeof *a);
    struct w16_host *h = calloc(1, sizeof *h);
    uint8_t *space = calloc(1, W16_MOCK_LINEAR_BYTES);
    app16_files_init();app16_gdi_init();primary=0;script_step=0;screen_crc=0;
    defaults_idle=getenv("CIUKI_APP16_DEFAULTS")?(unsigned)atoi(getenv("CIUKI_APP16_DEFAULTS")):0;defaults_waits=defaults_sent=0;
    ui_kernel_schedule(app16_schedule);child_running=0;
    a->tid = ui_kernel_tid(); a->trace_hash = a->gdi_hash = 2166136261u;
    w16_mock_init(&a->mock, space, alloc, afree);
    x86run_init(&a->cpu, &a->mock);
    struct w16_host_ops ops = { .tid = tid, .wait = wait_word, .wake = wake_word, .pause = pause_cpu,
                                .resolve = resolve, .probe = probe, .fault = fault, .trace = trace };
    ops.demand = demand_trace; ops.diagnostic = host_diagnostic; ops.dos = dos; ops.queue_count = queue_count; ops.worker = harness_worker; task_count = 0; child_pending = -1; children = 0;
    ops.load32 = load32; ops.free32 = free32; ops.proc32 = proc32; ops.call32 = call32; ops.call_sl = call_sl; thunk32_uses = 0; flat32 = 0;
    ops.launch_pe = launch_pe; launches = 0;
    uint32_t e = w16_host_init(h, &ops, a, &w16_mock_memory_ops, &a->mock, &w16_ldt_mock_ops, &a->mock,
                               &x86run_ops, &a->cpu, open_library, a);
    unsigned task = 0;
    active=h;
    /* CIUKI_APP16_GETVERSION (hex): KERNEL.GetVersion answer, for an installer whose own gate refuses Windows 9x. */
    if (getenv("CIUKI_APP16_GETVERSION")) h->binding.get_version = (uint32_t)strtoul(getenv("CIUKI_APP16_GETVERSION"), 0, 16);
    if (!e) {h->ui.ops.callback=callback;h->ui.ops.callback_typed=callback_typed;h->ui.ops.revoke=revoke_callback;}
    /* CIUKI_APP16_GUEST names the module's guest path (C:\\...): the image
     * is placed there and the task gets that module file name. */
    const char *guest=getenv("CIUKI_APP16_GUEST");
    if (guest) app16_files_put(guest, image, n);
    if (!e) e = w16_host_task(h, image, (uint32_t)n, guest ? guest : argv[1], argv[2], "PATH=C:\\WINDOWS\0\0", 1, &task);
    if (!e) app16_lz_checks(h,task);
    if (!e) e = w16_host_execute(h, task);
    printf("app16 %s: status=%u exit=%u faults=%u calls=%u trace=%08x gdi=%u/%08x instructions=%llu\n",
           argv[1], e, e ? 0 : h->state[task].exit_code, a->faults, a->calls, a->trace_hash, a->gdi_calls,
           a->gdi_hash, a->cpu.executed);
    printf("%s", a->trace);
    printf("APP16_SCREEN %08x\n",screen_crc);
    if(children)printf("APP16_CHILDREN %u\n",children);
    if(launches)printf("APP16_LAUNCHES %u\n",launches);
    assert(!e && !a->faults);
    assert(w16_host_destroy(h, 0));
    x86run_done();
    free(h); free(space); free(a);
    app16_files_done();
    while(library_count)free(library_images[--library_count]);
    return 0;
}
