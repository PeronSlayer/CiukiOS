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
void app16_lz_fault_checks(struct w16_host *,unsigned);
void app16_files_init(void),app16_files_done(void),app16_gdi_init(void);
void app16_files_put(const char *,const void *,size_t),app16_files_thread(void),app16_files_snapshot(const char *);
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
/* fx-bc-w16c round 4, fx-inst-win16: more tasks. The USER model has five
 * threads in the host process (kernel_bridge.c ui_threads: 0, 1, 3 and 4 are
 * threads of the Win16 host's process). The first task runs on thread 0; a
 * WinExec'd task is a fiber: a native thread that runs only while it holds
 * the baton, on the USER thread given to its task, so the harness stays one
 * deterministic logical thread of control. A task gives the baton to the
 * next runnable one whenever it yields (KERNEL.Yield, GetMessage,
 * PeekMessage, WaitMessage: w16_host_yield leaves the Win16 token and calls
 * pause_cpu) or waits inside the USER server (the kernel's schedule hook,
 * app16_schedule, leaves and retakes the token around the switch); a task
 * that ends hands the baton on. A SETUP.EXE bootstrapper that waits on
 * GetModuleUsage, an installer engine that starts its own decompression
 * server (InstallShield 3 `_INz0433._MP`, a message-driven task that
 * outlives the call that started it) and the SendMessage between them are
 * served as on Windows 3.x/9x, one task at a time. */
void ui_kernel_switch(unsigned);
unsigned ui_kernel_current(void);
uint32_t ui_kernel_ticks(void);
#define FIBERS 5
struct fiber {int state;unsigned task;int started;};
void gcpu_fpu_save(void *),gcpu_fpu_load(const void *),gcpu_fpu_reset(void);
int app16_fiber_create(unsigned,void (*)(unsigned)),app16_fiber_adopt(unsigned);
void app16_fiber_post(unsigned),app16_fiber_wait(unsigned),app16_fiber_reap(unsigned);
enum {FIBER_FREE,FIBER_READY,FIBER_DONE};
static struct fiber fibers[FIBERS];
static char last_api[FIBERS][40];   /* the last API call of each task, for CIUKI_APP16_FIBERS diagnosis */
static const unsigned fiber_threads[]={1,3,4};   /* USER threads of the process that are free for tasks */
static unsigned task_count,phys_fiber;   /* phys_fiber: the native thread holding the baton (a task's window procedure
                                          * served for another task runs on it with that task's logical thread) */
static uint32_t children;
/* CIUKI_APP16_FIBERS[=:N] prints the task switches and the task table, from the Nth ended task on (the tail of a long run). */
static int fib_on(void) {
    const char *e=getenv("CIUKI_APP16_FIBERS"),*colon;
    if(!e)return 0;
    colon=strchr(e,':');
    return children>=(colon?(uint32_t)strtoul(colon+1,0,10):0u);
}
static uint32_t tid(void *p) { (void)p; return ui_kernel_tid(); }
static void wait_word(void *p, volatile uint32_t *v, uint32_t expected) { (void)p; (void)v; (void)expected; }
static void wake_word(void *p, volatile uint32_t *v) { (void)p; (void)v; }
static void pause_cpu(void *p);
static void fiber_main(unsigned);
static unsigned runnable_others(void) {
    unsigned n=0,me=phys_fiber;
    for(unsigned k=0;k<FIBERS;k++)if(k!=me && fibers[k].state==FIBER_READY)n++;
    return n;
}
static uint32_t harness_worker(void *p,struct w16_host *h,unsigned i,uint32_t *thread) {
    (void)p;(void)h;
    if(!task_count++){
        if(app16_fiber_adopt(0))return 8;
        fibers[0].state=FIBER_READY;fibers[0].task=i;fibers[0].started=1;*thread=ui_kernel_tid();return 0;
    }
    unsigned k=0;
    for(unsigned n=0;n<sizeof fiber_threads/sizeof *fiber_threads;n++)
        if(fibers[fiber_threads[n]].state!=FIBER_READY){k=fiber_threads[n];break;}
    if(!k)return 8;                                      /* more concurrent tasks than USER threads */
    unsigned me=ui_kernel_current();
    ui_kernel_switch(k);*thread=ui_kernel_tid();ui_kernel_switch(me);
    if(fibers[k].state==FIBER_DONE)app16_fiber_reap(k);   /* the slot's previous task has ended */
    memset(&fibers[k],0,sizeof fibers[k]);fibers[k].task=i;
    if(app16_fiber_create(k,fiber_main))return 8;
    fibers[k].state=FIBER_READY;return 0;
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
        /* fx-inst-win16: the bytes at the faulting instruction name what the guest tried to execute. */
        uint32_t at;
        if (!w16_linear32(&active->selectors,(struct w16_address32){(uint16_t)r->eip,r->cs,0},16,0,&at)) {
            const uint8_t *code=w16_mock_memory_ops.pointer(&a->mock,at,16);
            if (code) {
                fprintf(stderr, "app16 fault code");
                for (unsigned n = 0; n < 16; n++) fprintf(stderr, " %02x", code[n]);
                fprintf(stderr, "\n");
            }
        }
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
/* fx-accmisc: the native TIMERPROC of CIUKI_APP16_NATIVE_TIMER (one shot). Native
 * DispatchMessageA calls it with the current tick, never through 16-bit code. */
static HWND native_timer_window;
static unsigned native_timer_fired;
static void W32API native_timer_proc(HWND h,UINT m,uintptr_t id,DWORD t) {
    (void)t;KillTimer(h,id);native_timer_fired++;
    printf("APP16_NATIVE_TIMER fired=%u window=%d message=%04x id=%04x\n",native_timer_fired,h==native_timer_window,m,(unsigned)id);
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
/* The operator's Enter: counted per task (a task's own waits and idle polls; another task's calls are not its
 * activity), see app16_schedule for the machine-wide busy test. */
static unsigned defaults_idle,defaults_sent,defaults_waits_t[5],idle_polls_t[5];
static void defaults_fire(void);
static void trace(void *p, const char *module, unsigned ordinal, const char *name)
{
    struct app16 *a = p;
    /* fx-inst-win16: CIUKI_APP16_LIVETRACE prints each call as it happens. */
    static int live=-1;static uint32_t live_children;
    if(live<0){live=getenv("CIUKI_APP16_LIVETRACE")!=0;if(live && strchr(getenv("CIUKI_APP16_LIVETRACE"),':'))live_children=(uint32_t)strtoul(strchr(getenv("CIUKI_APP16_LIVETRACE"),':')+1,0,10);}
    /* CIUKI_APP16_LIVETRACE=1:N prints only once N started tasks have ended (the tail of a long run). */
    /* fx-hlacc3: CIUKI_APP16_LIVETICKS adds the USER model's clock (ms) to each line (a timer-paced retry loop). */
    static int live_ticks=-1;if(live_ticks<0)live_ticks=getenv("CIUKI_APP16_LIVETICKS")!=0;
    if(live && children>=live_children) {
        if(live_ticks)fprintf(stderr,"API%u %s.%u %s @%llu t=%u\n",ui_kernel_current(),module,ordinal,name?name:"",(unsigned long long)a->cpu.executed,ui_kernel_ticks());
        else fprintf(stderr,"API%u %s.%u %s @%llu\n",ui_kernel_current(),module,ordinal,name?name:"",(unsigned long long)a->cpu.executed);
    }
    defaults_waits_t[ui_kernel_current()]=0;
    snprintf(last_api[ui_kernel_current()%FIBERS],sizeof last_api[0],"%s.%u",module,ordinal);
    /* CIUKI_APP16_FIBERS: the task table once in a while while a task polls GetModuleHandle (what a task waits for). */
    if(active && !strcmp(module,"KERNEL") && ordinal==47 && fib_on()) {
        static unsigned polls;
        if(!(++polls%4000)) {
            fprintf(stderr,"TASKS");
            for(unsigned k=0;k<W16_TASKS_MAX;k++)
                if(active->tasks[k].flags&W16_TASK_LIVE)
                    fprintf(stderr," [%u handle=%04x exiting=%u waiting=%u ready=%u]",k,active->tasks[k].handle,active->state[k].exiting,active->state[k].waiting,active->state[k].ready);
            fprintf(stderr,"\n");
        }
    }
    /* An installer that polls PeekMessage for its timer never waits; after enough polls with nothing
     * else going on (only the message-loop and window-state calls below) it counts as idle too. */
    if(defaults_idle && defaults_sent<256 && runnable_others()) {
        /* Several tasks: the machine is idle when the guest has run almost nothing between many consecutive calls
         * of any task (every task polling or waiting); a task's busy stretch (decompression, copying) keeps the machine
         * busy for the next 3 M guest instructions, since the operator answers a dialog, not a progress bar whose default button is Cancel. */
        static unsigned long long last_executed,busy_until;static unsigned quiet;
        unsigned long long now=a->cpu.executed;
        if(now-last_executed>5000)busy_until=now+3000000;   /* busy stays busy while the polling tasks run in between */
        /* The machine waits when its tasks go round the same few calls (a message loop, a module or file poll); a task
         * that works (an engine laying out a dialog, an MS Setup Toolkit `_MSSETUP.EXE` expanding files with native code that
         * runs no guest instruction between its calls) makes just as close calls, but of many kinds, and the Enter would
         * land on the progress dialog whose default button is Cancel. */
        static unsigned recent[32],filled;
        unsigned id=ordinal;for(const char *c=module;*c;c++)id=id*31+(unsigned char)*c;
        recent[filled++%32]=id;
        unsigned distinct=0;
        for(unsigned i=0;i<32 && i<filled;i++){unsigned j=0;while(j<i && recent[j]!=recent[i])j++;if(j==i)distinct++;}
        int repetitive=filled>=32 && distinct<=8;
        if(now<busy_until || !repetitive)quiet=0;
        else if(++quiet>=defaults_idle*10){quiet=0;defaults_fire();}
        last_executed=now;
    } else if(defaults_idle && defaults_sent<256) {
        static const unsigned idle_user[]={109,47,110,12,135,13,90,178,113,114,107,15,111,108,200};
        int idle=0;if(!strcmp(module,"USER"))for(unsigned k=0;k<sizeof idle_user/sizeof *idle_user;k++)if(ordinal==idle_user[k])idle=1;
        unsigned cur=ui_kernel_current();
        if(!idle)idle_polls_t[cur]=0;else if(++idle_polls_t[cur]>=defaults_idle*50){idle_polls_t[cur]=0;defaults_fire();}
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
    if(runnable_others() && active && !strcmp(module,"USER") && (ordinal==108 || ordinal==109 || ordinal==112))
        w16_host_yield(active,0);
    if(!strcmp(module,"USER") && ordinal==108 && primary) {
        const char *image=getenv("CIUKI_APP16_IMAGE");
        if(strstr(image,"notepad")) {
            /* fx-accmisc: CIUKI_APP16_NATIVE_TIMER=1, before the close the focused window gets
             * a timer with a native TIMERPROC, as USER32's caret blink (classic.c caret_timer,
             * id 0xfffe) does on the trial machine; the close waits for it to fire. */
            static int native_timer=-1;if(native_timer<0)native_timer=getenv("CIUKI_APP16_NATIVE_TIMER")!=0;
            if(!script_step)PostMessageA(primary,WM_COMMAND,102,0);
            else if(script_step==1 && native_timer && !native_timer_fired) {
                if(!native_timer_window){HWND f=GetFocus();native_timer_window=f?f:primary;
                    assert(SetTimer(native_timer_window,0xfffe,1,native_timer_proc));}
                script_step--;
            }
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
    /* diagnosis: the full call stream with 16 bytes of arguments; CIUKI_APP16_LIVE=winexec only the programs
     * the tasks start (KERNEL.WinExec and LoadModule) */
    const char *live_mode=getenv("CIUKI_APP16_LIVE");
    if (live_mode && (strcmp(live_mode,"winexec") || (!strcmp(module,"KERNEL") && (ordinal==166 || ordinal==45))) &&
        (strcmp(live_mode,"profile") || (!strcmp(module,"KERNEL") && (ordinal==128 || ordinal==129 || ordinal==127 || ordinal==59)))) {
        fprintf(stderr, "LIVE%u %s", ui_kernel_current(), line);
        unsigned task=fibers[ui_kernel_current()].task;
        if(active && task<W16_TASKS_MAX) {
            const struct ciuki_w32_win16_args *f=&active->state[task].frame;uint32_t linear;
            if(!w16_linear32(&active->selectors,(struct w16_address32){f->esp&0xffffu,f->ss,0},20,false,&linear)) {
                const uint8_t *r=w16_mock_memory_ops.pointer(&a->mock,linear,20),*b=r?r+4:0;
                if(r)fprintf(stderr," from %02x%02x:%02x%02x sp=%04x",r[3],r[2],r[1],r[0],(unsigned)(f->esp&0xffffu));
                if(b){fprintf(stderr," [");for(unsigned n=0;n<16;n+=2)fprintf(stderr,"%s%02x%02x",n?" ":"",b[n+1],b[n]);fprintf(stderr,"]");}
                /* OpenFile/_lopen/LoadLibrary/WinExec name: the far pointer named by the import's argument layout. */
                unsigned at=!strcmp(line,"KERNEL.74 OpenFile")?6:!strcmp(line,"KERNEL.85 _lopen")?2:!strcmp(line,"KERNEL.95 LoadLibrary")?0:
                    !strcmp(line,"KERNEL.166 WinExec")?2:!strcmp(line,"KERNEL.47 GetModuleHandle")?0:99;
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
                if(b && (ordinal==129 || ordinal==128 || ordinal==127) && !strcmp(module,"KERNEL")) {
                    /* Get/WritePrivateProfileString: the far strings of the Pascal frame (last argument lowest). */
                    static const unsigned write_at[]={12,8,4,0},read_at[]={14,10,0},int_at[]={10,6,0};
                    const unsigned *list=ordinal==129?write_at:ordinal==127?int_at:read_at;unsigned count=ordinal==129?4:3;
                    for(unsigned n=0;n<count;n++) {
                        uint16_t off=(uint16_t)(b[list[n]]|b[list[n]+1]<<8),sel=(uint16_t)(b[list[n]+2]|b[list[n]+3]<<8);
                        if(list[n]+3<16 && sel && !w16_linear32(&active->selectors,(struct w16_address32){off,sel,0},1,false,&linear)) {
                            const char *text=(const char *)w16_mock_memory_ops.pointer(&a->mock,linear,1);
                            if(text)fprintf(stderr," \"%.60s\"",text);
                        }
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
    /* The record is the evidence of the closure check (every module.ordinal a run called). A long run (the InstallShield 3
     * extractor makes 1.4 million calls) fills it with the first calls, so past three quarters of the buffer only a call
     * not recorded yet is added: the last calls of a run (ExitWindows, the end of a chain) are never lost. */
    static char seen[8192][24];
    if (a->trace_used > sizeof a->trace/4*3) {
        unsigned hash=0;for(const char *c=key;*c;c++)hash=hash*131+(unsigned char)*c;
        unsigned slot=hash&8191u;
        while(seen[slot][0] && strcmp(seen[slot],key))slot=(slot+1)&8191u;
        if(!seen[slot][0]) {
            snprintf(seen[slot],sizeof seen[slot],"%s",key);
            if(a->trace_used + length + 2 < sizeof a->trace) {
                memcpy(a->trace + a->trace_used, line, length); a->trace_used += length;
                a->trace[a->trace_used++] = '\n'; a->trace[a->trace_used] = 0;
            }
        }
        return;
    }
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
    if(callbacks[slot].kind==W16UI_PROC_TIMER) {
        /* fx-accmisc: as production procedures.c relay_locked, a TIMERPROC gets the 16-bit
         * window and dwTime unchanged (Win16 TimerProc(hwnd,msg,idTimer,dwTime)); no
         * message packing turns the time into a procedure stub. */
        struct w16ui_message m={0,(uint16_t)msg,(uint16_t)wp,(uint32_t)lp};uint32_t ignored=0;
        if(!w16ui_handle16(&active->ui,W16UI_WINDOW,(uintptr_t)hwnd,&m.hwnd))return 0;
        assert(active->ui.ops.enter16_typed);
        if(!active->ui.ops.enter16_typed(&active->binding,callbacks[slot].proc,callbacks[slot].instance,W16UI_PROC_TIMER,&m,&ignored))
            fprintf(stderr,"callback %x failed %u %s\n",msg,active->ui.error,active->ui.reason);
        return 0;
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
/* fx-pointprint c34: Win16 MSGBOXCALLBACK entries (W16UI_PROC_HELP), stdcall with the HELPINFO pointer as USER32's
 * message box calls lpfnMsgBoxCallback; the production conversion (procedures.c w16ui_help16) enters the 16-bit procedure,
 * as procedures.c relay_help does. */
static struct {uint32_t proc;uint16_t instance;uint8_t live;} help_slots[8];
static void help_invoke(unsigned n,void *info) {
    if(!help_slots[n].live || !info)return;
    if(!w16ui_help16(&active->ui,help_slots[n].proc,help_slots[n].instance,(const HELPINFO *)info))
        fprintf(stderr,"help callback failed %u %s\n",active->ui.error,active->ui.reason?active->ui.reason:"");
}
#define HELPCB(n) static void W32API hb##n(void *i){help_invoke(n,i);}
HELPCB(0) HELPCB(1) HELPCB(2) HELPCB(3) HELPCB(4) HELPCB(5) HELPCB(6) HELPCB(7)
#undef HELPCB
static void (W32API *const help_entries[])(void *)={hb0,hb1,hb2,hb3,hb4,hb5,hb6,hb7};
static unsigned stub_relays;
static int callback_typed(void *p,uint32_t proc,uint16_t inst,unsigned kind,uintptr_t *out) {
    /* fx-accmisc: the production factory (procedures.c w16ui_runtime_make_callback_as)
     * accepts only an offset inside a present code selector; a value that is no
     * procedure (a TIMERPROC's dwTime read as one) fails "win16-callback-selector". A
     * relay into a W16NAT stub (a native procedure handed to 16-bit code) is counted:
     * the bridge must give the native procedure back instead (core.c). */
    struct w16ui_binding *b=p;
    const struct w16_selector *sel=b && b->selectors ? w16_sel_entry(b->selectors,(uint16_t)(proc>>16)) : 0;
    if(!sel || !(sel->flags&W16_SELF_CODE) || !(sel->flags&W16_SELF_PRESENT) || (proc&65535)>=sel->bytes)return 0;
    if(b->stubs && w16_stubs_lookup(b->stubs,(uint16_t)(proc>>16),(uint16_t)proc)>=0) {
        stub_relays++;printf("APP16_STUB_RELAY proc=%08x kind=%u\n",(unsigned)proc,kind);
    }
    if(kind==W16UI_PROC_HELP) {
        unsigned n=0;while(n<8 && help_slots[n].live)n++;
        assert(n<8);help_slots[n].proc=proc;help_slots[n].instance=inst;help_slots[n].live=1;
        printf("APP16_HELP_CALLBACK proc=%08x\n",(unsigned)proc);*out=(uintptr_t)help_entries[n];return 1;
    }
    unsigned slot=0;
    /* fx-inst-win16: slots are released by revoke_callback (an installer creates and destroys many dialogs). */
    while(slot<64 && callback_live[slot])slot++;
    assert(slot<64);callback_live[slot]=1;if(slot>=callback_count)callback_count=slot+1;
    callbacks[slot].proc=proc;callbacks[slot].instance=inst;callbacks[slot].kind=kind;*out=(uintptr_t)entries[slot];return 1;
}
static int callback(void *p,uint32_t proc,uint16_t inst,uintptr_t *out){return callback_typed(p,proc,inst,W16UI_PROC_WINDOW,out);}
static void revoke_callback(void *p,uintptr_t entry){(void)p;for(unsigned n=0;n<64;n++)if((uintptr_t)entries[n]==entry)callback_live[n]=0;
    for(unsigned n=0;n<8;n++)if((uintptr_t)help_entries[n]==entry)help_slots[n].live=0;}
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
    (void)owner;printf("APP16_MESSAGEBOX %s: %s\n",caption?caption:"",text?text:"");
    /* The operator takes the first button (the box's default): MB_YESNO and MB_YESNOCANCEL answer IDYES (6), MB_RETRYCANCEL
     * IDRETRY (4), MB_ABORTRETRYIGNORE IDABORT (3), the others IDOK (1). An answer of 1 to a Yes/No question is
     * neither (InstallShield 3's "Do you wish to resume installing?" took it as "no" and ended the setup). */
    switch(style&15u){case 3:case 4:return 6;case 5:return 4;case 2:return 3;default:return 1;}
}
/* fx-pointprint c34: a Win16 MessageBoxIndirect (USER.827) runs USER32's real box; the operator presses F1 on the focused
 * default button (a WM_KEYDOWN VK_F1 to it: DefWindowProc's WM_HELP, the box's help event, its lpfnMsgBoxCallback) and
 * then takes OK. */
extern int W32API MessageBoxIndirectA(const void *);
DWORD W32API GetCurrentThreadId(void);
static HWND help_box;
static intptr_t W32API help_box_cbt(int code,WPARAM wp,LPARAM lp) {
    (void)lp;
    if(code==9 /* HCBT_SETFOCUS */ && wp && !help_box) {
        HWND box=GetParent((HWND)wp);char klass[16]="";
        if(box)GetClassNameA(box,klass,sizeof klass);
        if(!strcmp(klass,"#32770") && GetDlgItem(box,0xffff)) {
            help_box=box;
            PostMessageA((HWND)wp,WM_KEYDOWN,0x70 /* VK_F1 */,0x003b0001);
            PostMessageA(box,WM_COMMAND,IDOK,0);
        }
    }
    return 0;
}
static int W32API message_box_indirect(const void *params) {
    struct {UINT size;HWND owner;HINSTANCE instance;const char *text,*caption;} head;
    memcpy(&head,params,sizeof head);
    printf("APP16_MESSAGEBOXINDIRECT %s: %s\n",head.caption?head.caption:"",head.text?head.text:"");
    help_box=0;
    HANDLE hook=SetWindowsHookExA(5 /* WH_CBT */,help_box_cbt,0,GetCurrentThreadId());
    assert(hook);
    int r=MessageBoxIndirectA(params);
    assert(UnhookWindowsHookEx(hook) && help_box && !IsWindow(help_box));
    return r;
}
static int W32API save_dialog(struct open_dialog *d) {assert(d->max_file>13);strcpy(d->file,"C:\\CIUKI.TXT");return 1;}
struct print_dialog {uint32_t size;HWND owner;HANDLE mode,names;HDC dc;uint32_t flags;uint16_t from,to,min,max,copies;HINSTANCE instance;intptr_t data;uintptr_t hook,setup;const char *print_name,*setup_name;HANDLE print_template,setup_template;};
static int W32API print_dialog(struct print_dialog *d) {d->dc=(HDC)(uintptr_t)app16_printer_dc();assert(d->dc);return 1;}
extern unsigned app16_drive;extern char app16_cwd[26][80];
void app16_dos_full(const char *,char [300]);unsigned app16_dos_rename(const char *,const char *);unsigned app16_dos_kind(const char *);
static uint32_t dos_call(void *,struct w16_task *,struct ciuki_w32_win16_args *);
static uint32_t dos_traced(void *,struct w16_task *,struct ciuki_w32_win16_args *);
/* fx-wormsinst: a physical CD returns short reads, read errors and slow or
 * retried completions; the kernel DOS backend can also report a count that
 * is not the one asked for. Modes (app16_dos_fault.mode):
 *  1 CF=1 AX=1Eh (read fault) at the AT-th DOS call; 2 every 3Fh asks for
 *  KEEP bytes only; 3 every 3Fh reports COUNT+0x7000 bytes in AX; 4 the
 *  AT-th call fails at the transport (ops.dos returns 5). */
struct app16_dos_fault {unsigned mode,at,keep,calls;} app16_dos_fault;
static uint32_t dos(void *opaque,struct w16_task *task,struct ciuki_w32_win16_args *r) {
    if(!r || !app16_dos_fault.mode)return dos_traced(opaque,task,r);
    unsigned op=r->eax>>8&255;unsigned k=++app16_dos_fault.calls;
    if(app16_dos_fault.mode==1 && k==app16_dos_fault.at){r->eflags|=1;r->eax=(r->eax&~0xffffu)|0x1e;return 0;}
    if(app16_dos_fault.mode==4 && k==app16_dos_fault.at)return 5;
    if(app16_dos_fault.mode==2 && op==0x3f && (r->ecx&65535)>app16_dos_fault.keep)r->ecx=(r->ecx&~0xffffu)|app16_dos_fault.keep;
    uint32_t asked=r->ecx&65535;
    uint32_t e=dos_traced(opaque,task,r);
    if(app16_dos_fault.mode==3 && op==0x3f && !e && !(r->eflags&1))r->eax=(r->eax&~0xffffu)|((asked+0x7000u)&65535);
    return e;
}
/* fx-inst-win16: CIUKI_APP16_DOSTRACE prints each INT 21h request and its
 * result (diagnostics of installer runs; names stay in the local log). */
static uint32_t dos_traced(void *opaque,struct w16_task *task,struct ciuki_w32_win16_args *r) {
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
static uint32_t launch_pe(void *p,const char *command,uint16_t show) {
    (void)p;launches++;printf("APP16_LAUNCH_PE show=%u %s\n",show,command);
    {char file[300];size_t n=0;const char *c=command;int quoted=*c=='"';c+=quoted;
     while(*c && n<sizeof file-1 && (quoted?*c!='"':*c!=' '))file[n++]=*c++;
     file[n]=0;app16_files_snapshot(file);}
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
/* COMDLG32.GetFileTitleA as Wine 10.0 dlls/comdlg32/filedlg.c GetFileTitleW (the production image binds the real
 * COMDLG32; this fixture has none): -1 for no/empty name, a wildcard or a name ending in a separator, the needed
 * size when the buffer is too small, else 0 with the part after the last '/', '\\' or ':'. */
static int16_t W32API file_title(const char *file,char *title,unsigned size) {
    if(!file || !title || !file[0] || strpbrk(file,"*[]"))return -1;
    size_t length=strlen(file);char last=file[length-1];
    if(last=='/' || last=='\\' || last==':')return -1;
    size_t at=length;while(at && file[at-1]!='/' && file[at-1]!='\\' && file[at-1]!=':')at--;
    size_t need=length-at+1;if((uint16_t)size<need)return (int16_t)need;
    memcpy(title,file+at,need);return 0;
}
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
        {"ShellExecuteA",(uintptr_t)shell_execute},{"GetFileTitleA",(uintptr_t)file_title},{"GetSaveFileNameA",(uintptr_t)save_dialog},{"MessageBoxA",(uintptr_t)message_box},{"MessageBoxIndirectA",(uintptr_t)message_box_indirect},EXPORT(IsDBCSLeadByte),EXPORT(GetOEMCP),EXPORT(CharToOemBuffA),EXPORT(OemToCharBuffA),EXPORT(OemKeyScan),EXPORT(VkKeyScanA),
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
    uint32_t mask=0,args=flat32+0x800,targets[7]={0},table=0,e;struct w16_call16 c;uint16_t w[8];
    memset(page+0x300,0,0x100);memcpy(page+0x300,"LS01\x01\xef\x78\x56",8);strcpy((char *)page+0x380,"THK_THUNKDATA16LS");
    uint32_t r=w16_host_thunk_connect32(active,flat32+0x300,flat32+0x380,"THKDLL16.DLL","THUNK32.DLL",0x10000000u,1);
    memcpy(&table,page+0x308,4);
    uint8_t *t=table?active->memory->pointer(active->memory_cookie,table,28):0;
    if(t)memcpy(targets,t,28);
    if(r==1 && t && targets[0] && targets[1] && targets[2] && targets[3] && targets[4] && targets[5] && targets[6])mask|=1;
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
    /* fx-followups1: Common32ThkLS and OT_32ThkLSF (Wine 10.0 krnl386.exe16/thunk.c), which clean the caller's
     * frame from the 16-bit EBX and ESP. Common32ThkLS: the 32 scratch bytes and the two argument DWORDs sit
     * behind an 8-byte 0x66 lret frame; DI = the target number * 4; the target returns AX = a + b, DX = DI,
     * BL = 8 and pops nothing itself (the 32-bit caller loses BL). */
    {
        uint32_t dw[2]={30,12};memset(stack,0xaa,32);memcpy(stack+32,dw,8);
        c=(struct w16_call16){.target=targets[5],.args=args,.bytes=40,.edi=20,.ebx=0x7700,.flags=W16_CALL_LONG_RETURN};
        e=w16_host_call16(active,&c);
        if(!e && (c.eax&65535u)==42 && (c.edx&65535u)==20 && (c.ebx&0xffu)==8 && !c.popped && c.esp>0 &&
           !memcmp(stack+32,dw,8) && (c.flags&W16_CALL_LONG_RETURN))mask|=256;
        /* A flag the host does not define is refused (87) before anything is pushed. */
        c=(struct w16_call16){.target=targets[5],.args=args,.bytes=40,.edi=20,.flags=2};
        if(w16_host_call16(active,&c)==87)mask|=1024;
        /* OT_32ThkLSF: far return + {count, a, b}; the relay returns AX = a + b, DX = 55h, writes over a and pops
         * 6 bytes: popped is the ESP delta, esp the 16-bit SP after the return, the block is copied back. */
        uint16_t ot[3]={2,0x1111,0x2222};memcpy(stack,ot,6);
        c=(struct w16_call16){.target=targets[6],.args=args,.bytes=6,.copy_back=1};
        e=w16_host_call16(active,&c);memcpy(ot,stack,6);
        if(!e && (c.eax&65535u)==0x3333 && (c.edx&65535u)==0x55 && c.popped==6 && c.esp>=6 && ot[0]==2 && ot[1]==0xaaaa && ot[2]==0x2222)mask|=512;
    }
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
void ui_fixture_key(HWND,unsigned,int);
void u32_pump(void);
void ui_kernel_schedule(void (*)(void));
static void defaults_fire(void) {
    memset(defaults_waits_t,0,sizeof defaults_waits_t);defaults_sent++;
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
        /* fx-bksp: Backspace with the kernel's TEXT '\b', with the TEXT 0 the desktop's
         * layout pass sent before fx-bksp, and with no TEXT. */
        else if(!strcmp(item,"BKSP"))ui_fixture_key(0,14,8);
        else if(!strcmp(item,"BKSP0"))ui_fixture_key(0,14,0);
        else if(!strcmp(item,"BKSPN"))ui_fixture_key(0,14,-1);
        else for(unsigned k=0;item[k];k++)ui_fixture_input(0,0,(unsigned char)item[k]);
        fprintf(stderr,"APP16_DEFAULTS script %s\n",item);
    } else {ui_fixture_enter(0);fprintf(stderr,"APP16_DEFAULTS enter %u\n",defaults_sent);}
}
/* win16fix: the host's diagnostic op (production main.c ui_diagnostic logs it on the serial line). */
static void host_diagnostic(void *p,const char *reason,uint32_t error) {(void)p;printf("APP16_DIAGNOSTIC %s:%u\n",reason,error);}
/* fx-inst-win16: a dynamic lookup (GetProcAddress, LoadLibrary of a builtin export) with its name and result. */
static void demand_trace(void *p,const char *module,unsigned ordinal,const char *name,int ok) {
    (void)p;if(getenv("CIUKI_APP16_LIVETRACE"))fprintf(stderr,"LOOKUP %s %s %u %s\n",ok?"hit":"MISS",module,ordinal,name);
}
/* The next runnable fiber after this one, round robin; -1 when none. */
static int next_fiber(void) {
    unsigned me=phys_fiber;
    for(unsigned n=1;n<=FIBERS;n++){unsigned k=(me+n)%FIBERS;if(k!=me && fibers[k].state==FIBER_READY)return (int)k;}
    return -1;
}
/* Give the baton to fiber `next` and wait until it comes back (the Win16 token is already left by the caller). */
static void fiber_switch(unsigned next) {
    unsigned me=phys_fiber;
    if(fib_on())fprintf(stderr,"FIBER switch %u -> %u (last %s)\n",me,next,last_api[me]);
    uint8_t fpu[112];gcpu_fpu_save(fpu);               /* the x87 state is the task's (WIN87EM saves it per task) */
    phys_fiber=next;ui_kernel_switch(next);app16_fiber_post(next);
    app16_fiber_wait(me);
    gcpu_fpu_load(fpu);ui_kernel_switch(me);
}
void W32API w32_user_thread_exit(void);
static void fiber_main(unsigned k) {
    app16_files_thread();gcpu_fpu_reset();
    fibers[k].started=1;
    if(fib_on())fprintf(stderr,"FIBER start %u task %u\n",k,fibers[k].task);
    uint32_t status=w16_host_execute(active,fibers[k].task),code=active->state[fibers[k].task].exit_code;
    children++;printf("APP16_CHILD status=%u exit=%u\n",status,code);
    /* The task's thread ends: ExitThread runs w32_user_thread_exit (kernel32 core.c, "the exiting thread's USER state
     * is released ... as the Windows window manager cleans a thread up at its termination"), which destroys the
     * windows the task left. A fiber is no kernel thread, so the harness does it here; a window left behind made a
     * later HWND_BROADCAST SendMessage wait for a receiver that no longer exists (InstallShield 3 SETUP.EXE after
     * its engine and _ISDEL.EXE ended). */
    w32_user_thread_exit();
    fibers[k].state=FIBER_DONE;
    if(fib_on())fprintf(stderr,"FIBER done %u status %u\n",k,status);
    int next=next_fiber();assert(next>=0);               /* the first task stays until the others have ended */
    phys_fiber=(unsigned)next;ui_kernel_switch((unsigned)next);app16_fiber_post((unsigned)next);
}
/* A wait inside the USER server (an empty GetMessage queue, a SendMessage whose receiver has not run): the
 * other tasks run, then this one retakes the token and looks again. */
static void fiber_wait(void) {
    static unsigned running[FIBERS];                    /* per task: a wait inside a wait is not switched again */
    unsigned me=ui_kernel_current();
    if(me!=phys_fiber)return;                           /* a window procedure served for another task: no switch */
    int next=next_fiber();if(next<0 || running[me])return;
    uint32_t depth;running[me]++;
    w16_host_before_wait(active,&depth);fiber_switch((unsigned)next);w16_host_after_wait(active,depth);
    running[me]--;
}
/* Windows 3.x SendMessage between tasks calls the window procedure of the receiving task at once, wherever that
 * task is (Win16 tasks are one thread of control); Windows 9x does the same for the 16-bit tasks of one VM. The
 * USER server queues the message for the receiver's thread and holds the sender in its wait, so while a task waits
 * here the sent messages of every other suspended task are taken with that task current (its window procedure
 * runs as it, on this stack: the callback needs its context and the token), as the production host's threads do
 * when each reaches its next message call. */
static void serve_sent_messages(void) {
    unsigned me=ui_kernel_current();
    for(unsigned k=0;k<FIBERS;k++) {
        if(k==me || k==phys_fiber || fibers[k].state!=FIBER_READY || !fibers[k].started)continue;
        unsigned task=fibers[k].task;
        struct w16_task *current=active->binding.current;uint32_t token=active->token;
        active->binding.current=&active->tasks[task];active->token=active->state[task].tid;
        ui_kernel_switch(k);
        MSG message;BOOL got=PeekMessageA(&message,0,0,0,0x40u<<16);   /* QS_SENDMESSAGE */
        if(fib_on())fprintf(stderr,"SERVE for %u (task %u) by %u: peek=%d\n",k,task,me,got);
        ui_kernel_switch(me);
        active->binding.current=current;active->token=token;
    }
}
/* The kernel's schedule hook: the USER server is about to wait or poll. */
static void app16_schedule(void) {
    static unsigned calls,nesting[FIBERS];
    unsigned me=ui_kernel_current();
    if(getenv("CIUKI_APP16_DEFAULTS_DEBUG") && !(++calls%1000))fprintf(stderr,"APP16_DEFAULTS waits %u\n",calls);
    if(fib_on())fprintf(stderr,"SCHED me=%u phys=%u nesting=%u others=%u\n",me,phys_fiber,nesting[me],runnable_others());
    if(active && !nesting[me]){nesting[me]++;serve_sent_messages();fiber_wait();nesting[me]--;}
    /* The operator's Enter with several tasks is the quiet test of the trace hook; one task: every 40th wait. */
    if(runnable_others())return;
    if(!defaults_idle || ++defaults_waits_t[me]<defaults_idle || defaults_sent>=256)return;
    defaults_fire();
    if(!nesting[me]){nesting[me]++;u32_pump();nesting[me]--;}   /* a modal dialog's wait receives the Enter just queued */
}
static void pause_cpu(void *p) {
    (void)p;
    if(ui_kernel_current()!=phys_fiber)return;
    int next=next_fiber();if(next<0 || !active)return;
    fiber_switch((unsigned)next);
}
void W32API w32_gdi_process_exit(void);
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
    app16_files_init();app16_gdi_init();primary=0;script_step=0;screen_crc=0;native_timer_window=0;native_timer_fired=0;stub_relays=0;
    defaults_idle=getenv("CIUKI_APP16_DEFAULTS")?(unsigned)atoi(getenv("CIUKI_APP16_DEFAULTS")):0;memset(defaults_waits_t,0,sizeof defaults_waits_t);memset(idle_polls_t,0,sizeof idle_polls_t);defaults_sent=0;
    ui_kernel_schedule(app16_schedule);
    a->tid = ui_kernel_tid(); a->trace_hash = a->gdi_hash = 2166136261u;
    w16_mock_init(&a->mock, space, alloc, afree);
    x86run_init(&a->cpu, &a->mock);
    struct w16_host_ops ops = { .tid = tid, .wait = wait_word, .wake = wake_word, .pause = pause_cpu,
                                .resolve = resolve, .probe = probe, .fault = fault, .trace = trace };
    ops.demand = demand_trace; ops.diagnostic = host_diagnostic; ops.dos = dos; ops.queue_count = queue_count; ops.worker = harness_worker; task_count = 0; phys_fiber = 0; children = 0; memset(fibers,0,sizeof fibers);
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
    if (!e) {app16_lz_checks(h,task);app16_lz_fault_checks(h,task);}
    if (!e) e = w16_host_execute(h, task);
    /* Tasks the first one started that are still alive (an engine's decompression server ends once its client
     * is gone) run until they end (the instruction limit of the run still applies); one that stops executing is left. */
    for(unsigned long long seen=a->cpu.executed,idle=0;!e && idle<20000;) {
        int next=next_fiber();if(next<0)break;
        fiber_switch((unsigned)next);
        if(a->cpu.executed!=seen){seen=a->cpu.executed;idle=0;}else idle++;   /* turns without a guest instruction */
    }
    for(unsigned k=1;k<FIBERS;k++)if(fibers[k].state==FIBER_READY)printf("APP16_CHILD_LEFT task=%u\n",fibers[k].task);
    printf("app16 %s: status=%u exit=%u faults=%u calls=%u trace=%08x gdi=%u/%08x instructions=%llu\n",
           argv[1], e, e ? 0 : h->state[task].exit_code, a->faults, a->calls, a->trace_hash, a->gdi_calls,
           a->gdi_hash, a->cpu.executed);
    printf("%s", a->trace);
    printf("APP16_SCREEN %08x\n",screen_crc);
    if(children)printf("APP16_CHILDREN %u\n",children);
    if(launches)printf("APP16_LAUNCHES %u\n",launches);
    if(native_timer_fired || stub_relays)printf("APP16_TIMER fired=%u stub_relays=%u\n",native_timer_fired,stub_relays);
    assert(!e && !a->faults);
    assert(w16_host_destroy(h, 0));
    /* The process is ending: gdi32's FreeLibrary detach releases the objects and the font faces every task left
     * (the kernel does it when the Win16 host process exits; a child task's fonts have no other owner here). */
    w32_gdi_process_exit();
    x86run_done();
    free(h); free(space); free(a);
    app16_files_done();
    while(library_count)free(library_images[--library_count]);
    return 0;
}
