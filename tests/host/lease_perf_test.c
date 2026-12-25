/* Production accounting and frame windows, deterministic clocks. MIT */
#include <assert.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <ciuki/kernel.h>
#include <ciuki/process.h>
#include "../../src/kernel/drivers/video/drm/frame_perf.h"
volatile uint64_t g_ticks;
static unsigned records;
static char lines[48][256];
static uint32_t irq_save(void) { return 0; }
static void irq_restore(uint32_t f) { (void)f; }
static uint64_t per_ms(void) { return 1000; }
void cpu_account(void) { }
void klog_periodic(const char *format,...)
{
    assert(records<48);
    va_list args; va_start(args,format);
    int n=vsnprintf(lines[records++],256,format,args);
    va_end(args); assert(n>0 && n<256);
}
#include "../../src/kernel/core/lease_perf.inc"
/* fx-hlperf2: the calling thread's CPU since its int 0x80 entry (cpustat.c
 * cpu_call_end), set by each call below as the kernel stamp would. */
static uint64_t call_cycles;
uint64_t cpu_call_end(void) { return call_cycles; }
static void call_with_cpu(uint32_t pid,uint64_t elapsed,uint32_t operation,uint32_t action,uint64_t cycles)
{
    call_cycles=cycles; lease_perf_syscall(pid,elapsed,operation,action); call_cycles=0;
}
int main(void)
{
    setbuf(stdout,NULL);
    struct drm_frame_perf p={.start=100};
    drm_frame_perf_present(&p,1000);
    assert(p.frames==1 && !p.intervals);
    drm_frame_perf_present(&p,21000);
    drm_frame_perf_present(&p,51000);
    assert(p.frames==3 && p.intervals==2 && p.sum_us==50000 && p.max_us==30000);
    drm_frame_perf_reset(&p,1000100);
    assert(p.last==51000 && !p.frames && !p.intervals && !p.max_us);
    drm_frame_perf_reset(&p,2000100); /* zero-frame window */
    drm_frame_perf_present(&p,2051000);
    assert(p.intervals==1 && p.max_us==2000000 && p.sum_us==2000000);

    struct process game={.pid=53},desktop={.pid=9},other={.pid=7};
    struct task a={.id=159,.name="quake3.exe",.process=&game},b={.id=48,.name="desktop",.process=&desktop},
        c={.id=76,.name="display-watchdo"},d={.process=&other},a2={.id=160,.name="quake3,ex:",.process=&game};
    g_ticks=100; lease_perf_begin(53,9,77,42);
    lease_perf_charge(&a,400000);lease_perf_charge(&a,200000); /* all game threads */
    lease_perf_charge(&b,70000);lease_perf_charge(&c,110000);lease_perf_charge(&d,900000);
    call_with_cpu(53,120,W32_RENDER3D,0,5000);call_with_cpu(53,50,W32_COUNTER,0,20);call_with_cpu(7,900,W32_COUNTER,0,90000);
    lease_perf_sample(&a,true,0x00401234u);lease_perf_sample(&a,false,0xC0123456u);lease_perf_sample(&d,false,0x00401000u);
    lease_perf_fault(53);lease_perf_fault(7);
    lease_perf_file(53,W32_F_READ,0,0);lease_perf_file(53,W32_F_WRITE,3,9000);
    lease_perf_file(53,W32_F_SEEK,0,0);lease_perf_file(53,W32_F_FLUSH,1,3000);
    lease_perf_file(7,W32_F_WRITE,20,90000);
    lease_perf_path(53,W32_F_WRITE,0,"q3config.cfg\nunsafe");
    assert(lease_cpu.game==600000 && lease_cpu.desktop_cpu==70000 && lease_cpu.display==110000);
    assert(lease_cpu.calls==2 && lease_cpu.wall_ms==170 && lease_cpu.faults==1);
    assert(lease_cpu.barriers==4 && lease_cpu.barrier_us==12000);
    /* fx-q3mesa profile: the hottest pages, game/desktop/display tasks and
     * Win32 operations of the window; other processes are not sampled. */
    for (unsigned i=0;i<5;i++) lease_perf_sample(&a,true,0x76012000u+i);
    for (unsigned i=0;i<3;i++) lease_perf_sample(&a2,false,0xC0400000u);
    lease_perf_sample(&b,true,0x10000000u);lease_perf_sample(&b,false,0xC0000000u);
    lease_perf_sample(&c,false,0xC0500000u);lease_perf_sample(&d,true,0x76012000u);
    for (unsigned i=0;i<3;i++) call_with_cpu(53,0,W32_COUNTER,0,20);
    call_with_cpu(53,1,W32_OBJECT,7,300);
    lease_perf_tail(&a,700);lease_perf_tail(&a2,300);lease_perf_tail(&d,5000); /* fx-hlperf2: exits; pid 7 is not the game */
    lease_perf_poll();assert(!records);
    g_ticks=1100;lease_perf_poll();assert(records==9);
    assert(strstr(lines[0],"game_us=600000 desktop_us=70000 display_us=110000"));
    assert(strstr(lines[1],"syscalls=6 wall_ms=171 user_ms=6 kernel_ms=4 faults=1 barriers=4"));
    assert(strstr(lines[1],"reads=1 writes=1 seeks=1 flushes=1"));
    assert(strstr(lines[2],"last_leaf=q3config.cfg_unsafe"));
    assert(strstr(lines[3],"[3d] prof pid=53 samples=10 user=6 kernel=4 replaced=0 top=76012000:5,c0400000:3,"));
    assert(strstr(lines[3],"00401000:1") && strstr(lines[3],"c0123000:1"));
    /* fx-q3cpu: the same samples in 64-byte buckets. */
    assert(strstr(lines[4],"[3d] prof64 pid=53 replaced=0 top=76012000:5,c0400000:3,"));
    assert(strstr(lines[4],"00401200:1") && strstr(lines[4],"c0123440:1"));
    assert(strstr(lines[5],"[3d] tasks pid=53 other=0 top=g:quake3.e#159:6/1,g:quake3_e#160:0/3,"));
    assert(strstr(lines[5],"d:desktop#48:1/1") && strstr(lines[5],"k:display-#76:0/1"));
    /* Ties keep slot order: Render3D was seen before SetEvent-class 256.7. */
    assert(!strcmp(lines[6],"[3d] ops pid=53 other=0 top=2.0:4/50,514.0:1/120,256.7:1/1"));
    /* fx-q3cpu3: every sample of the game by 1 MiB region, exact; the
     * desktop's, the display worker's and other processes' are not in it. */
    assert(!strcmp(lines[7],"[3d] prof-regions pid=53 samples=10 exe=1 dll=5 gate=0 kernel=4 rest=0 top=760:5,c04:3,004:1,c01:1"));
    /* fx-hlperf2: the same operations by the CPU their calls ran (per_ms 1000
     * here: one cycle is one microsecond), largest first; another process's
     * call is not in it. */
    assert(!strcmp(lines[8],"[3d] ops-cpu pid=53 calls=6 cpu_us=5380 tail_us=1000 tail_max_us=700 other_us=0 top=514.0:1/5000/5000,256.7:1/300/300,2.0:4/80/20"));
    assert(!lease_prof.cpu_calls && !lease_prof.cpu[0].count && !lease_prof.cpu_tail && !lease_prof.cpu_tail_max);
    assert(!lease_cpu.game && !lease_cpu.calls && !lease_cpu.leaf[0] && !lease_prof.samples && !lease_prof.ops[0].count);
    assert(!lease_prof.regions[0x760] && !lease_prof.regions[0xc04]);
    /* Bounded tables: 70 distinct pages and 20 operations in one window. */
    for (unsigned i=0;i<70;i++) lease_perf_sample(&a,true,i<<12);
    for (unsigned i=0;i<20;i++) call_with_cpu(53,0,W32_FILE,i,(i+1)*10u);
    for (unsigned i=0;i<30;i++) call_with_cpu(53,0,0x80000000u,27,7); /* native call 27 */
    /* fx-q3cpu3: 700 samples in 20 regions (the page list above replaces
     * most of its 70 pages; the regions lose none), the system-call gate. */
    for (unsigned i=0;i<20;i++) for (unsigned k=0;k<35+i;k++) lease_perf_sample(&a,i>=10,(0x700u+i*0x12u)<<20|k<<6);
    for (unsigned k=0;k<9;k++) lease_perf_sample(&a,true,0x7FFE0100u);
    g_ticks=2100;lease_perf_poll();assert(records==18); /* idle game still reported */
    assert(strstr(lines[11],"samples=969 user="));
    assert(strstr(lines[12],"[3d] prof64 pid=53 replaced="));
    assert(strstr(lines[14],"[3d] ops pid=53 other=5 top=65535.27:31/0,"));
    {
        /* exe: the 70 pages below 10000000; dll: regions 700..7fd; gate: 7ff;
         * kernel: the rest. The 16 largest are printed and `rest` is exactly
         * what the others hold: nothing is replaced or lost. */
        unsigned samples=0,exe=0,dll=0,gate=0,kernel=0,rest=0,expect_dll=0,expect_kernel=0,all=0;
        unsigned count[21]; unsigned regions=0;
        for (unsigned i=0;i<20;i++) { unsigned r=0x700u+i*0x12u; if (r<0x7FEu) expect_dll+=35+i; else expect_kernel+=35+i; count[regions++]=35+i; }
        count[regions++]=9;
        assert(sscanf(lines[15],"[3d] prof-regions pid=53 samples=%u exe=%u dll=%u gate=%u kernel=%u rest=%u top=",
            &samples,&exe,&dll,&gate,&kernel,&rest)==6);
        assert(samples==969 && exe==70 && dll==expect_dll && gate==9 && kernel==expect_kernel);
        assert(exe+dll+gate+kernel==samples);
        const char *top=strstr(lines[15],"top="); assert(top); top+=4;
        unsigned printed=0,shown=0,last=UINT32_MAX;
        for (const char *q=top;*q;) {
            unsigned region=0,c=0; int used=0;
            assert(sscanf(q,"%x:%u%n",&region,&c,&used)==2 && c<=last);
            last=c; printed++; shown+=c; q+=used; if (*q==',') q++;
        }
        assert(printed==16 && shown+rest==samples);
        assert(!strncmp(top,"000:70,856:54,844:53,832:52,",28));   /* largest first */
        for (unsigned i=0;i<regions;i++) all+=count[i];
        assert(all+70==samples);
    }
    /* fx-hlperf2: 21 operations, 16 slots: the five of fewest cycles when a
     * newcomer arrived (file actions 0-4, 150 us) are other_us; the rest are
     * exact, the ten largest printed: eight fit the 139-byte list, the last
     * two follow in the "more" record. */
    assert(!strcmp(lines[16],"[3d] ops-cpu pid=53 calls=50 cpu_us=2310 tail_us=0 tail_max_us=0 other_us=150 top=65535.27:30/210/7,265.19:1/200/200,"
                             "265.18:1/190/190,265.17:1/180/180,265.16:1/170/170,265.15:1/160/160,265.14:1/150/150,"
                             "265.13:1/140/140"));
    assert(!strcmp(lines[17],"[3d] ops-cpu pid=53 more=265.12:1/130/130,265.11:1/120/120"));
    for (unsigned i=0;i<18;i++) assert(strlen(lines[i])<240);
    lease_perf_end(76);assert(lease_cpu.active);
    lease_perf_fault(53);lease_perf_end(77);assert(!lease_cpu.active);
    lease_perf_fault(53);lease_perf_charge(&a,999);lease_perf_sample(&a,true,0x400000u);
    g_ticks=2110;lease_perf_poll();assert(records==24 && strstr(lines[18],"ended=1"));   /* no call: no ops-cpu record */
    assert(strstr(lines[20],"samples=0 user=0 kernel=0 replaced=0 top=-"));
    assert(!strcmp(lines[21],"[3d] prof64 pid=53 replaced=0 top=-"));
    lease_perf_poll();assert(records==24);   /* no sample: no prof-regions record */
    lease_perf_begin(54,9,78,43);assert(!lease_cpu.calls && !lease_cpu.faults);
    lease_perf_path(54,W32_F_OPEN,0,"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789");
    assert(strlen(lease_cpu.leaf)==47);
    /* fx-hlplay round 2: the game's page allocations by class, so a T23 log
     * names their source (upd12a: 100-550 a second, caller unknown). */
    const uint32_t rc=W32_MEM_RESERVE|W32_MEM_COMMIT;
    for (unsigned i=0;i<3;i++) lease_perf_vm(54,W32_VM_ALLOC,rc|W32_MEM_TOP_DOWN,0,4096,0); /* Win32 runtime pages */
    for (unsigned i=0;i<2;i++) lease_perf_vm(54,W32_VM_ALLOC,W32_MEM_COMMIT,0x00510000u+i*4096,4096,0); /* CRT heap commit */
    lease_perf_vm(54,W32_VM_ALLOC,W32_MEM_RESERVE,0,0x100000,0);
    lease_perf_vm(54,W32_VM_ALLOC,rc,0,0x10000,0);
    lease_perf_vm(54,W32_VM_ALLOC,rc|W32_MEM_TOP_DOWN,0x00700000u,4096,0); /* placed: the program's */
    for (unsigned i=0;i<2;i++) lease_perf_vm(54,W32_VM_FREE,W32_MEM_DECOMMIT,0x00510000u,4096,0);
    for (unsigned i=0;i<3;i++) lease_perf_vm(54,W32_VM_FREE,W32_MEM_RELEASE,0x00700000u,0,0);
    lease_perf_vm(54,W32_VM_ALLOC,rc,0,4096,(int32_t)0xc0000017u);
    lease_perf_vm(7,W32_VM_ALLOC,rc|W32_MEM_TOP_DOWN,0,4096,0); /* another process */
    g_ticks=3200;lease_perf_poll();assert(records==32);
    assert(!strcmp(lines[31],"[3d] vm pid=54 runtime=3 commit=2 reserve=1 app=2 release=3 decommit=2 failed=1 "
                              "page=6 small=1 large=1 alloc_kib=1112"));
    g_ticks=4300;lease_perf_poll();assert(records==38 && strstr(lines[37],"[3d] ops pid=54")); /* no VM call: no vm record */
    /* fx-q3cpu: one page, two 64-byte functions: one prof entry, two prof64 entries. */
    struct task q={.id=161,.name="quake3.exe",.process=&(struct process){.pid=54}};
    lease_perf_sample(&q,true,0x76013044u);lease_perf_sample(&q,true,0x7601307cu);lease_perf_sample(&q,true,0x76013080u);
    g_ticks=5400;lease_perf_poll();assert(records==45);
    assert(strstr(lines[40],"samples=3 user=3 kernel=0 replaced=0 top=76013000:3"));
    assert(!strcmp(lines[41],"[3d] prof64 pid=54 replaced=0 top=76013040:2,76013080:1"));
    assert(!strcmp(lines[44],"[3d] prof-regions pid=54 samples=3 exe=0 dll=3 gate=0 kernel=0 rest=0 top=760:3"));
    puts("Exclusive 3D: frame windows, zero-frame/stall intervals, CPU groups, syscall/PF/barrier attribution, revocation, page/64-byte/task/operation profile, per-operation CPU (fx-hlperf2), exact 1 MiB regions and bounded records PASS");
}
