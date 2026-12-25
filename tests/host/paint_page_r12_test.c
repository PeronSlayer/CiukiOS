/* Exact production page attribution with a deterministic scheduler clock.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ciuki/kernel.h>
#include <ciuki/w32_objects.h>
#include "../../src/kernel/proc/win32/paint_profile.h"
volatile uint64_t g_ticks;
static unsigned irq_off,reads;
static uint32_t irq_save(void) {uint32_t f=irq_off;irq_off=1;return f;}
static void irq_restore(uint32_t f) {irq_off=f;}
static unsigned char memory[8192];
int ua_read(const struct uaddr *u,void *dst,uint32_t at,uint32_t bytes) {
    (void)u;assert(!irq_off && at<=sizeof(memory) && bytes<=sizeof(memory)-at);
    reads++;memcpy(dst,memory+at,bytes);return 0;
}
static unsigned allocations;
void *w32_alloc(uint32_t bytes) {assert(!irq_off);allocations++;return calloc(1,bytes);}
void w32_free(void *p,uint32_t bytes) {(void)bytes;free(p);}
static struct w32_diagnostic_state {
    struct w32_profile_modules *profile_modules;
    struct w32_paint_slot paints[W32_PAINT_SLOTS];
#ifdef W32_PAINT_REPORTS
    struct w32_paint_report paint_reports[W32_PAINT_REPORTS];
#endif
    uint32_t paint_records,paint_dropped;
    uint64_t paint_second;
} state;
static struct w32_diagnostic_state *diag_state(struct process *p) {(void)p;return &state;}
static struct proc_thread *owner;
struct process *proc_find(uint32_t pid) {return owner && owner->process->pid==pid ? owner->process : 0;}
struct proc_thread *proc_thread_find(struct process *p,uint32_t tid) {
    return owner && owner->process==p && owner->tid==tid ? owner : 0;
}
static char last[512],timing[512];static unsigned records;
static unsigned summaries,samples;
static char summary[768],sample[512];
#ifdef HLMENU9_TEST
static unsigned timing_records;
#endif
void w32_log(const char *format,...) {
    assert(!irq_off);
    bool time=!strncmp(format,"[user32] paint-time ",20);
    bool aggregate=strstr(format,"[user32] paint-gdi ")!=NULL;
    if (aggregate || strstr(format,"[user32] paint-call ")) {
        char *line=aggregate ? summary : sample;
        unsigned capacity=aggregate ? sizeof(summary) : sizeof(sample);
        va_list args;va_start(args,format);int size=vsnprintf(line,capacity,format,args);va_end(args);
        assert(size>0 && (unsigned)size<capacity);
        if (aggregate) summaries++;else samples++;
#ifdef HLPAINT_TEST
        puts(line);
#endif
        return;
    }
    va_list ap;va_start(ap,format);int n=vsnprintf(time ? timing : last,sizeof(last),format,ap);va_end(ap);
    assert(n>0 && (unsigned)n<sizeof(last));
    if(!time)records++;
#ifdef HLMENU9_TEST
    else timing_records++;
    /* Serial admission may itself block. Every value must already have
     * been captured at the publication endpoint before the first log. */
    g_ticks+=37;if(owner)owner->task->blocked_ticks+=37;
#endif
}
#ifdef ROUND13_TEST
/* The current dispatch prelude also handles individual module-handle
 * lookups. The paint fixture only sends module-map changes and paint. */
static void __attribute__((unused)) module_lookup_record(struct proc_thread *t,const char *reason,const char *name) {
    (void)t;(void)reason;(void)name;assert(!"unexpected module lookup");
}
static void __attribute__((unused)) proc_lookup_record(struct proc_thread *t,const char *reason,const char *name) {
    (void)t;(void)reason;(void)name;assert(!"unexpected procedure lookup");
}
static void trace_record(struct proc_thread *t,struct ciuki_w32_diagnostic *a) {(void)t;(void)a;}
static void ui_record(struct proc_thread *t,struct w32_diagnostic_state *s,struct ciuki_w32_diagnostic *a) {
    (void)t;(void)s;(void)a;
}
static int (*play_runtime_diagnostic)(struct process *,const char *,uint32_t *);
#endif
/* Queue clocks live in a process-private page, separate from the record transport. */
static struct ciuki_w32_paint_clock clocks[CIUKI_W32_PAINT_SLOTS] __attribute__((unused));
#define P2V(frame) ((void *)((uintptr_t)clocks-CIUKI_W32_PAINT_CLOCKS))
#ifndef HLPAINT_TEST
int ua_user_read_resident(const struct uaddr *u,void *dst,uint32_t at,uint32_t bytes) {
    (void)u;(void)dst;(void)at;(void)bytes;abort();
}
#endif
#include "paint_page_production.inc"
#ifdef HLPAINT_TEST
#include <ciuki/arch.h>
#include "paint_trap_production.inc"
int ua_user_read_resident(const struct uaddr *u,void *dst,uint32_t at,uint32_t bytes) {
    (void)u;
    if (at>=6144 && at<=sizeof(memory)-256 && bytes<=256) {
        memcpy(dst,memory+at,bytes);return 0;
    }
    if (irq_off) return -EFAULT;
    assert(bytes==sizeof(struct ciuki_w32_paint_call));
    if (at!=4096) return -EFAULT;
    memcpy(dst,memory+at,bytes);
    return 0;
}
static int marker(struct proc_thread *t,const struct ciuki_w32_paint_call *q) {
    struct trap_frame tf={.edx=W32_DIAGNOSTIC,.esi=CIUKI_W32_DIAG_PAINT,
        .ecx=sizeof(*q),.ebx=q ? 4096 : 0};
    if (q) memcpy(memory+4096,q,sizeof(*q));
    uint32_t op=0,action=0;
    int err=w32_dispatch_record(&tf,t,&op,&action);
    assert(tf.eax==(uint32_t)err && !op && !action);
    return err;
}
uint64_t g_tsc_per_ms=1000000;
static uint64_t cycles;
uint64_t ktime_cycles(void) {return cycles;}
#endif
/* Simulate the publisher's outer USER release for the historical page
 * tests. Older revisions emit immediately and never request a drain. */
static void paint_turn(struct proc_thread *t,struct ciuki_w32_diagnostic *a) {
    paint_record(t,a);
    if (a->status) {
        struct ciuki_w32_diagnostic drain={.kind=CIUKI_W32_DIAG_PAINT,.payload={CIUKI_W32_PAINT_DRAIN}};
        a->status=0;
        paint_record(t,&drain);
    }
}
#ifdef HLMENU6M_TEST
static void wait_overlap(struct proc_thread *thread,const char *which) {
    uint32_t op=W32_WORD,action=0;
    if (!strcmp(which,"recv")) {op=0x80000000u;action=CIUKI_SYS_CHANNEL_RECV;}
    if (!strcmp(which,"send")) {op=0x80000000u;action=CIUKI_SYS_CHANNEL_SEND;}
    if (!strcmp(which,"other")) op=W32_WAIT;
    struct task *task=thread->task,worker_task={.blocked_ticks=99999};
    struct proc_thread worker=*thread;worker.tid=94;worker.task=&worker_task;
    struct ciuki_w32_diagnostic a={.kind=CIUKI_W32_DIAG_PAINT};
    struct ciuki_w32_paint q={.action=CIUKI_W32_PAINT_BEGIN,.owner_tid=thread->tid};
    task->blocked_ticks=7000;task->blocked_since=100;task->blocked_open=true;g_ticks=1100;
    for (unsigned i=0;i<2;i++) {
        q.hwnd=72709+i;memcpy(a.payload,&q,sizeof(q));paint_record(&worker,&a);
    }
    /* A later snapshot in the first slot also checks that capping one
     * page cannot truncate the charge made to the next page. */
    g_ticks=1105;q.hwnd=72709;memcpy(a.payload,&q,sizeof(q));paint_record(&worker,&a);
    g_ticks=1110;task->blocked_ticks=8010;task->blocked_open=false;
    q.hwnd=72711;memcpy(a.payload,&q,sizeof(q));paint_record(&worker,&a);
    w32_paint_blocked(thread,op,action,1010);
    w32_paint_blocked(&worker,op,action,99999);
    struct w32_paint_slot *late=w32_paint_find(state.paints,72711);
    for (unsigned i=0;i<2;i++) {
        struct w32_paint_slot *p=w32_paint_find(state.paints,72709+i);
        uint64_t overlap=i ? 10 : 5;
        printf("TRACE fx-hlmenu6m %s hwnd=%u blocked=%llu classified=%llu longest=%llu\n",
            which,p->hwnd,(unsigned long long)(task->blocked_ticks-p->blocked_start),
            (unsigned long long)(p->word+p->ipc),(unsigned long long)p->wait_ms);fflush(stdout);
        assert(p->wait_ms==overlap && p->wait_op==op && p->wait_action==action);
        assert(p->word==(op==W32_WORD ? overlap : 0));
        assert(p->ipc==(op==0x80000000u ? overlap : 0));
    }
    assert(late && !late->word && !late->ipc && !late->wait_ms && !late->wait_op);
    /* Later waits are wholly inside both pages and retain their duration. */
    task->blocked_ticks+=3;w32_paint_blocked(thread,W32_WORD,0,3);
    task->blocked_ticks+=7;w32_paint_blocked(thread,0x80000000u,CIUKI_SYS_CHANNEL_SEND,7);
    q.action=CIUKI_W32_PAINT_PUBLISH;q.hwnd=72710;
    memcpy(a.payload,&q,sizeof(q));paint_turn(&worker,&a);
    assert(records==1 && strstr(last,"blocked_ms=20 "));
    assert(strstr(last,op==W32_WORD ? "word_ms=13 ipc_ms=7 other_ms=0" :
        op==0x80000000u ? "word_ms=3 ipc_ms=17 other_ms=0" : "word_ms=3 ipc_ms=7 other_ms=10"));
    char expected[80];snprintf(expected,sizeof(expected),"longest_wait=%u:%u:10",op,action);
    assert(strstr(last,expected));
    paint_record(&worker,&a);assert(records==1);
    q.hwnd=72709;memcpy(a.payload,&q,sizeof(q));paint_turn(&worker,&a);
    assert(records==2 && strstr(last,"blocked_ms=15 "));
    snprintf(expected,sizeof(expected),"longest_wait=%u:%u:7",0x80000000u,CIUKI_SYS_CHANNEL_SEND);
    assert(strstr(last,expected));
    q.action=CIUKI_W32_PAINT_CANCEL;q.hwnd=72711;memcpy(a.payload,&q,sizeof(q));paint_record(&worker,&a);
    puts("PASS fx-hlmenu6m wait overlap: pre-BEGIN excluded, per-page snapshots, later waits, foreign thread, once/page");
}
#endif
int main(int argc,char **argv) {
    (void)argc;(void)argv;
    struct w32_process wp={.diagnostics=&state};
    struct process process={.pid=31,.w32=&wp,.state=PROC_LIVE,.w32_peb=0x1000};
    struct task task={.blocked_ticks=10};
    struct proc_thread thread={.process=&process,.task=&task,.tid=93};owner=&thread;
    uint32_t ldr=0x1100,head=0x110c,node=0x1200,row[13]={0};
    memcpy(memory+0x100c,&ldr,4);memcpy(memory+head,&node,4);
    row[0]=head;row[6]=0x76000000;row[8]=0x100000;row[11]=20;row[12]=0x1300;
    memcpy(memory+node,row,sizeof(row));
    const char *dll="user32.dll";
    for (unsigned i=0;i<10;i++) {uint16_t ch=(uint8_t)dll[i];memcpy(memory+0x1300+2*i,&ch,2);}
    profile_refresh(&process);assert(reads==4 && allocations && !summaries && !samples);
    char module[64]="unmapped";uint32_t base=0;
    assert(w32_profile_resolve(31,0x76012044,module,&base));
    assert(!strcmp(module,"user32.dll") && base==0x76000000 && reads==4 && !irq_off);
    assert(!w32_profile_resolve(31,0x77000000,module,&base));
    process.state=PROC_STOPPING;assert(!w32_profile_resolve(31,0x76012044,module,&base));process.state=PROC_LIVE;
    assert(!w32_profile_resolve(32,0x76012044,module,&base));
#ifdef HLMENU9_TEST
    /* Boot 176's first partial page: 235 wall, only 8 blocked. New
     * telemetry must retain that distinction, including an open fault
     * when another thread publishes. Clock work during logging is outside
     * the fixed endpoint. The CPU/fault distribution is a test input. */
    g_ticks=1000;task.user_ticks=100;task.kernel_ticks=200;task.page_fault_count=4;
    task.page_fault_ticks=20;task.page_fault_blocked=10;
    struct task presenter_task={.user_ticks=9999,.kernel_ticks=8888};
    struct proc_thread presenter={.process=&process,.task=&presenter_task,.tid=94};
    struct ciuki_w32_diagnostic event={0};
    struct ciuki_w32_paint page={.action=CIUKI_W32_PAINT_BEGIN,.hwnd=74757,.owner_tid=93};
    memcpy(event.payload,&page,sizeof(page));paint_record(&presenter,&event);
    g_ticks=1235;task.user_ticks+=163;task.kernel_ticks+=30;task.blocked_ticks+=5;
    task.blocked_open=true;task.blocked_since=1232;
    task.page_fault_count+=2;task.page_fault_depth=1;task.page_fault_since=1230;
    task.page_fault_blocked_start=15;task.wait_kind=3;task.wait_object=(void *)0x1234;
    task.wait_peer=8;struct task dependency={.id=13};task.depends_on=&dependency;
    page.action=CIUKI_W32_PAINT_PUBLISH;page.wall_ms=235;page.erase_ms=163;page.erase_count=7;
    memcpy(event.payload,&page,sizeof(page));paint_record(&presenter,&event);
    struct ciuki_w32_diagnostic drain={.header={1,sizeof(drain),W32_DIAGNOSTIC,0},
        .kind=CIUKI_W32_DIAG_PAINT,.payload={CIUKI_W32_PAINT_DRAIN}};
    if (event.status) {
        assert(event.status==1 && !timing_records && !records);
        assert(!w32_record_validate(&drain,sizeof(drain),true));
        drain.status=1;assert(w32_record_validate(&drain,sizeof(drain),true));drain.status=0;
        drain.payload[4]=1;assert(w32_record_validate(&drain,sizeof(drain),true));drain.payload[4]=0;
        drain.payload[sizeof(page)]=1;assert(w32_record_validate(&drain,sizeof(drain),true));
        drain.payload[sizeof(page)]=0;
        g_ticks+=300;task.user_ticks+=95;task.blocked_ticks+=179;task.wait_kind=0;
        paint_record(&thread,&drain); /* owner cannot drain another presenter's batch */
        assert(!timing_records && !records);
        paint_record(&presenter,&drain);paint_record(&presenter,&drain);
        event.status=0;
    }
    assert(timing_records==1 && strstr(timing,"start_ms=1000 end_ms=1235 user_ms=163 kernel_ms=30 unaccounted_ms=34"));
    assert(strstr(timing,"faults=2 fault_ms=5 fault_blocked_ms=3 fault_open=1"));
    assert(strstr(timing,"wait_kind=3 object=00001234 peer=8 dependency_task=13"));
    assert(records==1 && strstr(last,"blocked_ms=8"));
    paint_record(&presenter,&event);assert(records==1 && timing_records==1);
    g_ticks+=2000;
    for (unsigned i=0;i<5;i++) {
        page.action=CIUKI_W32_PAINT_BEGIN;memcpy(event.payload,&page,sizeof(page));paint_record(&presenter,&event);
        page.action=CIUKI_W32_PAINT_PUBLISH;memcpy(event.payload,&page,sizeof(page));paint_record(&presenter,&event);
        assert(event.status==(i<4));event.status=0;
    }
    assert(records==1 && timing_records==1);
    paint_record(&presenter,&drain);assert(records==5 && timing_records==5);
    g_ticks+=1000;
    page.action=CIUKI_W32_PAINT_BEGIN;memcpy(event.payload,&page,sizeof(page));paint_record(&presenter,&event);
    page.action=CIUKI_W32_PAINT_PUBLISH;memcpy(event.payload,&page,sizeof(page));paint_turn(&presenter,&event);
    assert(records==6 && timing_records==6 && strstr(last,"suppressed=1"));
    puts("PASS fx-hlmenu9 page CPU, open fault/blocked overlap and wait dependency endpoints");
    /* A publication worker must not block draining its own evidence.
     * Discard only its frozen reports, preserve peers, and count losses. */
    g_ticks+=1000;
    page.action=CIUKI_W32_PAINT_BEGIN;memcpy(event.payload,&page,sizeof(page));paint_record(&presenter,&event);
    page.action=CIUKI_W32_PAINT_PUBLISH;memcpy(event.payload,&page,sizeof(page));paint_record(&presenter,&event);
    struct ciuki_w32_diagnostic discard={.header={1,sizeof(discard),W32_DIAGNOSTIC,0},
        .kind=CIUKI_W32_DIAG_PAINT,.payload={CIUKI_W32_PAINT_DISCARD}};
    assert(!w32_record_validate(&discard,sizeof(discard),true));
    discard.payload[4]=1;assert(w32_record_validate(&discard,sizeof(discard),true));discard.payload[4]=0;
    paint_record(&thread,&discard);assert(!state.paint_dropped);
    paint_record(&presenter,&discard);assert(state.paint_dropped==1);
    paint_record(&presenter,&drain);assert(records==6 && timing_records==6);
    event.status=0;g_ticks+=1000;
    page.action=CIUKI_W32_PAINT_BEGIN;memcpy(event.payload,&page,sizeof(page));paint_record(&presenter,&event);
    page.action=CIUKI_W32_PAINT_PUBLISH;memcpy(event.payload,&page,sizeof(page));paint_turn(&presenter,&event);
    assert(records==7 && timing_records==7 && strstr(last,"suppressed=1"));
    puts("PASS fx-hlmenu9 presenter discard: no output, per-publisher isolation, counted suppression");
    w32_free(state.profile_modules,sizeof(*state.profile_modules));return 0;
#endif
#ifdef HLMENU6M_TEST
    assert(argc==2);wait_overlap(&thread,argv[1]);
    w32_free(state.profile_modules,sizeof(*state.profile_modules));return 0;
#endif
#ifdef ROUND13_TEST
    if (argc>1 && !strcmp(argv[1],"modules")) {
        struct ciuki_w32_diagnostic changed={.kind=1};
        strcpy((char *)changed.payload,"module-map check=changed module=ntdll.dll");
        /* A DLL inserted at its preferred base, then removed and replaced
         * at that same address. Existing cache is deliberately populated. */
        row[6]=0x77000000;memcpy(memory+node,row,sizeof(row));
        const char *names[]={"render.dll","new ui.dll"};
        const char *display_names[]={"render.dll","new_ui.dll"};
        for (unsigned cycle=0;cycle<2;cycle++) {
            for (unsigned i=0;i<10;i++) {uint16_t ch=(uint8_t)names[cycle][i];memcpy(memory+0x1300+2*i,&ch,2);}
            memcpy(memory+head,&node,4);w32_diagnostic_record(&thread,&changed);
            assert(w32_profile_resolve(31,0x77012044,module,&base) && !strcmp(module,display_names[cycle]));
            memcpy(memory+head,&head,4);w32_diagnostic_record(&thread,&changed);
            assert(!w32_profile_resolve(31,0x77012044,module,&base));
        }
        w32_free(state.profile_modules,sizeof(*state.profile_modules));
        puts("PASS fx-hlmenu6 r13 module insert/remove/address reuse refresh the populated sampler map");return 0;
    }
#endif
    struct ciuki_w32_diagnostic a={.header={1,sizeof(a),W32_DIAGNOSTIC,0},.kind=CIUKI_W32_DIAG_PAINT};
    struct ciuki_w32_paint q={.action=CIUKI_W32_PAINT_BEGIN,.hwnd=72709,.owner_tid=93};
    memcpy(a.payload,&q,sizeof(q));
    assert(!w32_record_validate(&a,sizeof(a),true));
    a.payload[sizeof(q)]=1;assert(w32_record_validate(&a,sizeof(a),true));a.payload[sizeof(q)]=0;
    struct ciuki_w32_paint invalid=q;invalid.action=0;memcpy(a.payload,&invalid,sizeof(invalid));
    assert(w32_record_validate(&a,sizeof(a),true));memcpy(a.payload,&q,sizeof(q));
    struct task worker_task={.blocked_ticks=900};
    struct proc_thread foreign=thread;foreign.tid=94;foreign.task=&worker_task;
#ifdef HLPAINT_TEST
    unsigned before=allocations,old_reads=reads;
    process.personality=PROC_WIN32;
    w32_free(state.profile_modules,sizeof(*state.profile_modules));
    state.profile_modules=NULL;
    g_ticks=1000;
    w32_diagnostic_record(&foreign,&a);
    assert(!state.profile_modules && allocations==before && reads==old_reads);
    struct ciuki_w32_paint_call bad={.sequence=1,.kind=CIUKI_W32_GDI_SURFACE+1};
    assert(marker(&thread,&bad)==-EINVAL);
    for (unsigned i=1;i<=21;i++) {
        struct ciuki_w32_paint_call call={.sequence=i,.kind=CIUKI_W32_GDI_BLT,
            .source=CIUKI_W32_SURF_DDB,.target=CIUKI_W32_SURF_PRIMARY,.source_bpp=16,.target_bpp=16,
            .source_format=CIUKI_W32_FMT_RGB565,.target_format=CIUKI_W32_FMT_RGB565,
            .source_width=196,.source_height=26,.width=196,.height=26,.rop=0xcc0020,.stretch=3,.clips=2};
        assert(!marker(&foreign,&call));
        assert(!marker(&thread,&call));
        cycles+=i*1000000+23000;g_ticks+=i;task.user_ticks+=i;
        task.page_fault_count+=2;task.page_fault_classes.private_vm+=2;
        w32_paint_vram(&thread,64);w32_paint_vram(&foreign,999);
        w32_paint_store(&thread,96,i==2);w32_paint_store(&foreign,999,false);
        call.end=1;
        assert(!marker(&thread,&call));
    }
    assert(marker(&thread,NULL)==-EFAULT);
    struct w32_paint_slot *slot=w32_paint_find(state.paints,q.hwnd);
    assert(slot && slot->calls.count==8 && slot->calls.dropped==14);
    for (unsigned i=0;i<8;i++) {
        struct w32_paint_sample *v=&slot->calls.top[i];
        assert(v->call.sequence==21-i && v->wall_us==(21-i)*1000+23);
        assert(v->user_us==(21-i)*1000 && v->faults==2 && v->read==64 && v->written==96);
    }
    assert(slot->calls.totals[CIUKI_W32_GDI_BLT].count==21 && !samples && !summaries && !records);
    q.action=CIUKI_W32_PAINT_PUBLISH;q.wall_ms=231;memcpy(a.payload,&q,sizeof(q));
    paint_record(&foreign,&a);assert(a.status && !samples && !summaries);
    task.page_fault_count+=999;cycles+=999999;
    struct ciuki_w32_diagnostic drain={.payload={CIUKI_W32_PAINT_DRAIN}};
    paint_record(&thread,&drain);assert(!samples && !summaries);
    paint_record(&foreign,&drain);paint_record(&foreign,&drain);
    assert(summaries==1 && samples==8 && records==1 && allocations==before);
    assert(strstr(summary,"kept=8 dropped=14 vram_read=1344 vram_write=2016 device_copy=96"));
    assert(strstr(summary,"peer_read=20979 peer_write=20979 "));
    assert(strstr(summary,"blt=21:231483:42 ") && strstr(summary,"pf_private=42 "));
    assert(strstr(sample,"rank=8 seq=14 ") && strstr(sample,"wall_us=14023 user_us=14000"));
    assert(strstr(last,"vram_read=1344 "));
    q.action=CIUKI_W32_PAINT_BEGIN;memcpy(a.payload,&q,sizeof(q));paint_record(&thread,&a);
    q.action=CIUKI_W32_PAINT_PUBLISH;q.wall_ms=49;memcpy(a.payload,&q,sizeof(q));paint_turn(&thread,&a);
    assert(summaries==1 && samples==8 && records==2 && allocations==before);
    assert(!state.profile_modules && reads==old_reads);
    /* One slow PUBLISH, including a different thread's counters. */
    wp.status_frame=1;task.proc_thread=&thread;g_ticks+=1000;
    struct ciuki_w32_paint_batch batch={.count=1,.dropped=37};
    batch.totals[4]=(struct ciuki_w32_paint_total){38,2,9000000,0};
    batch.top[0]=(struct ciuki_w32_paint_sample){.call={.sequence=23,.kind=4,.end=1},
        .cycles_lo=8000000,.user_ticks=3,.faults=2,.read=64,.written=96};
    for (unsigned round=0;round<5;round++) {
        if (round==4) {
            g_ticks+=1000;
            g_tsc_per_ms=0;
            batch.totals[4].cycles_lo=9;
            batch.top[0].cycles_lo=8;
        }
        q.action=CIUKI_W32_PAINT_BEGIN;a.status=0;memset(a.payload,0,sizeof(a.payload));
        memcpy(a.payload,&q,sizeof(q));paint_record(&foreign,&a);
        assert(a.status==1 && task.w32_paint_mask==1 && clocks[0].use_cycles==(round!=4));
        task.user_ticks+=3;task.page_fault_count+=2;w32_paint_clock_tick(&task);
        w32_paint_vram(&thread,64);w32_paint_store(&thread,96,true);
        assert(clocks[0].user_ticks==task.user_ticks && clocks[0].faults==task.page_fault_count);
        assert(clocks[0].read==64 && clocks[0].written==96);
        uint32_t address=round==3 ? 1024 : 6144;
        batch.count=round==1 ? 9 : 1;
        batch.top[0].call.kind=round==2 ? 99 : 4;
        memcpy(memory+6144,&batch,sizeof(batch));
        q.action=CIUKI_W32_PAINT_PUBLISH;q.wall_ms=49;a.status=0;
        memcpy(a.payload,&q,sizeof(q));memcpy(a.payload+sizeof(q),&address,4);
        assert(w32_record_validate(&a,sizeof(a),true));
        q.wall_ms=50;memcpy(a.payload,&q,sizeof(q));assert(!w32_record_validate(&a,sizeof(a),true));
        paint_record(&foreign,&a);
        assert(a.status && !task.w32_paint_mask && !clocks[0].use_cycles);
        struct w32_paint_calls *c=&state.paint_reports[0].slot.calls;
        if (!round || round==4) {
            assert(c->count==1 && c->dropped==37 && c->totals[4].count==38 && c->totals[4].us==9000);
            assert(c->top[0].wall_us==8000 && c->top[0].user_us==3000 && c->top[0].written==96);
        } else assert(!c->count && c->dropped==1);
        struct ciuki_w32_diagnostic discard={.payload={CIUKI_W32_PAINT_DISCARD}};
        paint_record(&foreign,&discard);
    }
    assert(allocations==before);
    puts("PASS hlpaint bounded owner endpoints, non-owner drain, no allocation, threshold and drops");
    return 0;
#endif
#ifdef ROUND13_TEST
    paint_record(&foreign,&a); /* worker invalidates; thread 93 paints */
#else
    paint_record(&thread,&a);
#endif
    task.blocked_ticks=14;
    w32_paint_blocked(&thread,W32_WORD,0,4);
    task.blocked_ticks=17;
    w32_paint_blocked(&thread,0x80000000u,CIUKI_SYS_CHANNEL_RECV,3);
    w32_paint_blocked(&foreign,W32_WORD,0,99);
    w32_paint_vram(&foreign,999);
    w32_paint_vram(&thread,64);
    task.blocked_ticks=20;g_ticks=10;task.blocked_open=true;task.blocked_since=7;
    q.action=CIUKI_W32_PAINT_PUBLISH;q.wall_ms=32;q.erase_count=1;q.paint_count=9;q.draw_count=9;q.hold_ms=17;
    memcpy(a.payload,&q,sizeof(q));paint_turn(&foreign,&a);
    assert(records==1 && strstr(last,"pid=31 tid=93 hwnd=72709 wall_ms=32 erase=1:0 paint=9:0 draw=9:0"));
    assert(strstr(last,"blocked_ms=13 word_ms=4 ipc_ms=3 other_ms=6 longest_wait="));
    assert(strstr(last,"vram_read=64 hold_ms=17"));
    task.blocked_open=false;
    paint_record(&thread,&a);assert(records==1); /* once per transaction */
    q.action=CIUKI_W32_PAINT_BEGIN;memcpy(a.payload,&q,sizeof(q));paint_record(&thread,&a);
    q.action=CIUKI_W32_PAINT_CANCEL;memcpy(a.payload,&q,sizeof(q));paint_record(&thread,&a);
    q.action=CIUKI_W32_PAINT_PUBLISH;memcpy(a.payload,&q,sizeof(q));paint_record(&thread,&a);assert(records==1);
    for (unsigned i=0;i<8;i++) {
        q.action=CIUKI_W32_PAINT_BEGIN;memcpy(a.payload,&q,sizeof(q));paint_record(&thread,&a);
        q.action=CIUKI_W32_PAINT_PUBLISH;memcpy(a.payload,&q,sizeof(q));paint_turn(&thread,&a);
    }
    assert(records==4);
    g_ticks=1000;q.action=CIUKI_W32_PAINT_BEGIN;memcpy(a.payload,&q,sizeof(q));paint_record(&thread,&a);
    q.action=CIUKI_W32_PAINT_PUBLISH;memcpy(a.payload,&q,sizeof(q));paint_turn(&thread,&a);
    assert(records==5 && strstr(last,"suppressed=5"));
    w32_free(state.profile_modules,sizeof(*state.profile_modules));state.profile_modules=0;
    puts("PASS fx-hlmenu6 r12 page summary: exact blocked ticks/word/IPC, thread isolation, cancel, once/page, bounded session");
}
