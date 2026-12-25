/* SPDX-License-Identifier: GPL-2.0-only */
#include "fs_port.h"
#ifndef FS_HOST
#include <ciuki/sync.h>
#include <ciuki/work.h>
#endif
#ifdef FS_HOST
#include <ciuki/memory_limits.h>
unsigned fs_host_contig_fail, fs_host_contig_live;
unsigned fs_host_page_fail;
bool fs_host_page_fail_all;
/* Physical ownership, not the host malloc arena, limits parser/cache pages.
 * Private host metadata records runs without adding a kernel table limit
 * or weakening ASan redzones. Buffers retain alignment and zero fill. */
#define HOST_PAGE_SIZE PAGE_SIZE
static pthread_mutex_t memory_mutex=PTHREAD_MUTEX_INITIALIZER;
static uint8_t memory_used[PMM_MAX_PAGES];
static unsigned memory_normal=PMM_MAX_PAGES-PMM_NORMAL_START_PFN;
static unsigned memory_dma=PMM_NORMAL_START_PFN-PMM_DMA_START_PFN;
static unsigned memory_live;
struct host_memory_run { void *pointer; unsigned pfn, pages; bool contiguous; struct host_memory_run *next; };
static struct host_memory_run *memory_runs;
void fs_host_memory_configure(unsigned normal, unsigned dma) {
    pthread_mutex_lock(&memory_mutex);
    if (memory_live || normal>PMM_MAX_PAGES-PMM_NORMAL_START_PFN ||
        dma>PMM_NORMAL_START_PFN-PMM_DMA_START_PFN) abort();
    memset(memory_used,0,sizeof(memory_used)); memory_normal=normal; memory_dma=dma;
    pthread_mutex_unlock(&memory_mutex);
}
unsigned fs_host_memory_live(void) {
    pthread_mutex_lock(&memory_mutex); unsigned n=memory_live;
    pthread_mutex_unlock(&memory_mutex); return n;
}
unsigned fs_host_memory_free_pages(void) {
    pthread_mutex_lock(&memory_mutex); unsigned n=memory_normal+memory_dma-memory_live;
    pthread_mutex_unlock(&memory_mutex); return n;
}
unsigned fs_host_memory_pfn(const void *p) {
    pthread_mutex_lock(&memory_mutex); unsigned pfn=0;
    for (struct host_memory_run *r=memory_runs;r;r=r->next) if (r->pointer==p) { pfn=r->pfn; break; }
    pthread_mutex_unlock(&memory_mutex); return pfn;
}
static void *memory_alloc(size_t bytes, bool normal_only, bool contiguous) {
    if (!bytes || bytes>(size_t)(PMM_MAX_PAGES-PMM_NORMAL_START_PFN)*HOST_PAGE_SIZE) return NULL;
    unsigned pages=(unsigned)((bytes+HOST_PAGE_SIZE-1)/HOST_PAGE_SIZE), found=0;
    pthread_mutex_lock(&memory_mutex);
    for (unsigned pass=0;pass<(normal_only ? 1u : 2u) && !found;pass++) {
        unsigned lo=pass ? PMM_DMA_START_PFN : PMM_NORMAL_START_PFN;
        unsigned count=pass ? memory_dma : memory_normal;
        if (pages>count) continue;
        for (unsigned first=lo;first<=lo+count-pages;first++) {
            unsigned n=0; while (n<pages && !memory_used[first+n]) n++;
            if (n!=pages) { first+=n; continue; }
            found=first; break;
        }
    }
    struct host_memory_run *run=found ? malloc(sizeof(*run)) : NULL;
    void *allocation=run ? aligned_alloc(HOST_PAGE_SIZE,(size_t)pages*HOST_PAGE_SIZE) : NULL;
    if (allocation) {
        memset(memory_used+found,1,pages); memory_live+=pages;
        *run=(struct host_memory_run){allocation,found,pages,contiguous,memory_runs}; memory_runs=run;
        if (contiguous) __atomic_add_fetch(&fs_host_contig_live,1,__ATOMIC_RELAXED);
    } else free(run);
    pthread_mutex_unlock(&memory_mutex);
    if (!allocation) return NULL;
    memset(allocation,0,(size_t)pages*HOST_PAGE_SIZE); return allocation;
}
static void memory_free(void *p) {
    if (!p) return;
    pthread_mutex_lock(&memory_mutex);
    struct host_memory_run **slot=&memory_runs;
    while (*slot && (*slot)->pointer!=p) slot=&(*slot)->next;
    if (!*slot) abort();
    struct host_memory_run *run=*slot; *slot=run->next;
    memset(memory_used+run->pfn,0,run->pages); memory_live-=run->pages;
    if (run->contiguous) __atomic_sub_fetch(&fs_host_contig_live,1,__ATOMIC_RELAXED);
    pthread_mutex_unlock(&memory_mutex); free(p); free(run);
}
void *fs_page_alloc(void) {
    if (fs_host_page_fail_all || (fs_host_page_fail && !--fs_host_page_fail)) return NULL;
    return memory_alloc(HOST_PAGE_SIZE,false,false);
}
void *fs_normal_page_alloc(void) {
    if (fs_host_page_fail_all || (fs_host_page_fail && !--fs_host_page_fail)) return NULL;
    return memory_alloc(HOST_PAGE_SIZE,true,false);
}
void fs_page_free(void *p) { memory_free(p); }
void *fs_contig_alloc(size_t n) {
    if (fs_host_page_fail_all || (fs_host_contig_fail && !--fs_host_contig_fail)) return NULL;
    return memory_alloc(n,false,true);
}
void fs_contig_free(void *p,size_t n) { (void)n; memory_free(p); }
/* Shared across translation units, so fake transports can assert that their
 * caller released namespace/cache bookkeeping before issuing I/O. */
static pthread_mutex_t classes_mutex=PTHREAD_MUTEX_INITIALIZER;
static struct { fs_lock *lock; unsigned rank; char drive; } classes[1024];
static _Thread_local struct { fs_lock *lock; unsigned rank; } held[64];
static _Thread_local unsigned held_count;
#define CLASS_TOMBSTONE ((fs_lock *)(uintptr_t)1)
static unsigned class_bucket(fs_lock *l) { return (unsigned)(((uintptr_t)l>>3)^((uintptr_t)l>>13))&1023; }
static unsigned lock_rank(fs_lock *l) {
    pthread_mutex_lock(&classes_mutex); unsigned rank=0, base=class_bucket(l);
    for (unsigned n=0;n<1024;n++) {
        unsigned i=(base+n)&1023;
        if (classes[i].lock==l) {
            rank=classes[i].rank*256u;
            if (classes[i].rank==2) rank+=(unsigned char)classes[i].drive;
            break;
        }
        if (!classes[i].lock) break;
    }
    pthread_mutex_unlock(&classes_mutex); return rank;
}
void fs_lock_classified(fs_lock *l,unsigned rank,char drive) {
    pthread_mutex_lock(&classes_mutex);
    unsigned slot=1024,base=class_bucket(l);
    for (unsigned n=0;n<1024;n++) {
        unsigned i=(base+n)&1023;
        if (classes[i].lock==l) { slot=i; break; }
        if (classes[i].lock==CLASS_TOMBSTONE && slot==1024) slot=i;
        if (!classes[i].lock) { if (slot==1024) slot=i; break; }
    }
    if (slot==1024) abort();
    classes[slot].lock=rank ? l : CLASS_TOMBSTONE; classes[slot].rank=rank; classes[slot].drive=drive;
    pthread_mutex_unlock(&classes_mutex);
}
void fs_lock_before(fs_lock *l) {
    unsigned rank=lock_rank(l);
    for (unsigned i=0;i<held_count;i++)
        if (held[i].lock==l || (rank && held[i].rank>rank)) abort();
}
void fs_lock_acquired(fs_lock *l) {
    fs_lock_before(l); if (held_count==64) abort();
    held[held_count].lock=l; held[held_count++].rank=lock_rank(l);
}
void fs_lock_released(fs_lock *l) {
    for (unsigned i=0;i<held_count;i++) if (held[i].lock==l) {
        memmove(held+i,held+i+1,(--held_count-i)*sizeof(*held)); return;
    }
    /* Some existing device fixtures acquire an unclassified pthread mutex
     * directly to verify that the transport gate has been released. */
    if (lock_rank(l)) abort();
}
void fs_assert_io_unlocked(void) {
    for (unsigned i=0;i<held_count;i++) if (held[i].rank/256==1 || held[i].rank/256==3) abort();
}
/* fx-tdfxfin Part 14 (review r2 finding 1): the filesystem locks this
 * thread holds. In the kernel each one is a preemption hold (fs_port.h
 * fs_lock_take -> kpreempt_hold), which this host model does not keep. */
unsigned fs_host_locks_held(void) { return held_count; }
#endif
static fs_calendar_clock calendar;
void fs_set_calendar_clock(fs_calendar_clock clock) { calendar=clock; }
bool fs_calendar_sample(uint16_t *date, uint16_t *time, uint8_t *tenths) {
    return calendar && calendar(date,time,tenths);
}
/* G1: the kernel's local clock once the RTC seeded it (proc/clock.c);
 * until then, and in host harnesses, the RTC calendar itself. */
static fs_calendar_clock stamp;
void fs_set_timestamp_clock(fs_calendar_clock clock) { stamp=clock; }
void fs_timestamp(uint16_t *date, uint16_t *time, uint8_t *tenths) {
    if (stamp && stamp(date,time,tenths)) return;
    if (calendar && calendar(date,time,tenths)) return;
    *date=0x21; *time=0; *tenths=0;
}
extern int32_t timezone_offset_at(int64_t) __attribute__((weak));
void fs_filetime_dos(uint64_t ft,uint16_t *date,uint16_t *time,uint8_t *tenths) {
    *date=0; *time=0; *tenths=0; if (!ft) return;
    int64_t seconds=(int64_t)(ft/10000000u)-11644473600LL;
    if (timezone_offset_at) seconds+=timezone_offset_at(seconds);
    if (seconds<315532800LL) { *date=0x21; return; }
    if (seconds>=4354819200LL) { *date=0xff9f; *time=0xbf7d; *tenths=199; return; }
    unsigned days=(unsigned)(seconds/86400),year=1970,month=1;
    for (;;) {
        unsigned n=365+(!(year%4) && (year%100 || !(year%400)));
        if (days<n) break; days-=n; year++;
    }
    static const uint8_t months[]={31,28,31,30,31,30,31,31,30,31,30,31};
    for (;;) {
        unsigned n=months[month-1]+(month==2 && !(year%4) && (year%100 || !(year%400)));
        if (days<n) break; days-=n; month++;
    }
    unsigned dayseconds=(unsigned)(seconds%86400);
    *date=(uint16_t)((year-1980)<<9|month<<5|(days+1));
    *time=(uint16_t)(dayseconds/3600<<11|dayseconds/60%60<<5|dayseconds%60/2);
    *tenths=(uint8_t)(dayseconds%2*100+(ft%10000000u)/100000u);
}

/* fx-bc-ntfsw: the inverse, local DOS date/time to a UTC FILETIME (NTFS
 * stores UTC). Zero date means unavailable and maps to 0. */
uint64_t fs_dos_filetime(uint16_t date,uint16_t time,uint8_t tenths) {
    if (!date) return 0;
    unsigned year=1980+(date>>9),month=(date>>5)&15,day=date&31;
    if (month<1 || month>12 || !day) return 0;
    static const uint16_t before[]={0,31,59,90,120,151,181,212,243,273,304,334};
    int64_t days=0;
    for (unsigned y=1970;y<year;y++) days+=365+(!(y%4) && (y%100 || !(y%400)));
    days+=before[month-1]+(month>2 && !(year%4) && (year%100 || !(year%400)))+day-1;
    int64_t seconds=days*86400+(time>>11)*3600+((time>>5)&63)*60+(time&31)*2+tenths/100;
    if (timezone_offset_at) seconds-=timezone_offset_at(seconds);
    return (uint64_t)(seconds+11644473600LL)*10000000u+(uint64_t)(tenths%100)*100000u;
}
uint64_t fs_filetime_now(void) {
    uint16_t date,time; uint8_t tenths; fs_timestamp(&date,&time,&tenths);
    return fs_dos_filetime(date,time,tenths);
}
/* Behavioral references, not copied implementation:
 * https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/rtc/rtc-mc146818-lib.c
 * Seconds are sampled BEFORE UIP and checked again AFTER the fields/UIP.
 * https://raw.githubusercontent.com/torvalds/linux/v6.12/include/linux/mc146818rtc.h
 * Register B selects binary/BCD and 24/12 hours; bit 7 of a 12h hour is PM.
 * https://academy.cba.mit.edu/classes/networking_communications/SD/FAT.pdf
 * Section 6.3: local calendar, 1980..2107, two-second packed time. The
 * creation fraction holds hundredths within that two-second interval, so
 * an odd RTC second contributes 100. No subsecond precision is invented.
 * CBI1 does not identify a century register: do not assume CMOS 32h. The
 * explicit pivot is 80: years 80..99 => 1980..1999, 00..79 => 2000..2079.
 * fx-e500in: validity is the sample's own content, as in Linux, which never
 * consults register D bit 7 (VRT) or register B SET before trusting a
 * UIP-stable, calendar-valid time (drivers/rtc/rtc-mc146818-lib.c
 * mc146818_get_time, drivers/rtc/lib.c rtc_valid_tm; RTC_VRT appears only
 * in rtc-cmos.c's procfs "batt_status"). Both bits are recorded instead
 * (fs_rtc_last): a Compaq Armada E500 booted with rtc_valid=0 and no record
 * of which check refused it. */
static bool rtc_number(uint8_t raw, bool binary, unsigned *out)
{
    if (!binary && ((raw & 15) > 9 || (raw >> 4) > 9)) return false;
    *out = binary ? raw : (raw >> 4) * 10u + (raw & 15);
    return true;
}

static unsigned rtc_decode(const struct fs_rtc_sample *s, uint16_t *date, uint16_t *time, uint8_t *tenths)
{
    bool binary = !!(s->control & 4), mode24 = !!(s->control & 2);
    unsigned sec, min, hour, day, month, year;
    if (!rtc_number(s->second, binary, &sec) || !rtc_number(s->minute, binary, &min) ||
        !rtc_number(mode24 ? s->hour : s->hour & 0x7f, binary, &hour) ||
        !rtc_number(s->day, binary, &day) || !rtc_number(s->month, binary, &month) ||
        !rtc_number(s->year, binary, &year)) return FS_RTC_DIGIT;
    if (sec > 59 || min > 59 || year > 99 || !month || month > 12) return FS_RTC_RANGE;
    if (mode24) { if (hour > 23) return FS_RTC_RANGE; }
    else {
        if (!hour || hour > 12) return FS_RTC_RANGE;
        hour = hour % 12 + ((s->hour & 0x80) ? 12 : 0);
    }
    year += year >= 80 ? 1900 : 2000;
    static const uint8_t days[] = { 31,28,31,30,31,30,31,31,30,31,30,31 };
    unsigned limit = days[month - 1];
    if (month == 2 && !(year % 4) && (year % 100 || !(year % 400))) limit++;
    if (!day || day > limit) return FS_RTC_RANGE;
    *date = (uint16_t)((year - 1980) << 9 | month << 5 | day);
    *time = (uint16_t)(hour << 11 | min << 5 | sec / 2);
    *tenths = (uint8_t)((sec & 1) * 100);
    return FS_RTC_OK;
}
bool fs_rtc_decode(const struct fs_rtc_sample *s, uint16_t *date, uint16_t *time, uint8_t *tenths)
{
    return s && date && time && tenths && rtc_decode(s, date, time, tenths) == FS_RTC_OK;
}
/* The last sample fs_rtc_read took and its verdict; diagnostics only. */
static struct fs_rtc_report rtc_last;
void fs_rtc_last(struct fs_rtc_report *out) { if (out) *out = rtc_last; }

bool fs_rtc_read(const struct fs_rtc_ops *ops, void *ctx, uint16_t *date, uint16_t *time, uint8_t *tenths)
{
    if (!ops || !ops->begin || !ops->end || !ops->read || !ops->now_ms || !ops->pause) return false;
    uint32_t start = ops->now_ms(ctx);
    struct fs_rtc_report report = { .result = FS_RTC_UNSTABLE };
    /* 100 ms plus a finite stalled-clock escape; waits are outside IF=0. */
    for (unsigned attempt = 0; attempt < 1024; attempt++) {
        if ((uint32_t)(ops->now_ms(ctx) - start) >= 100) break;
        struct fs_rtc_sample s = { 0 };
        ops->begin(ctx);
        s.second = ops->read(ctx, 0);
        uint8_t freq = ops->read(ctx, 0x0a);
        bool stable = !(freq & 0x80) && s.second == ops->read(ctx, 0);
        if (stable) {
            s.control = ops->read(ctx, 0x0b);
            s.minute = ops->read(ctx, 2); s.hour = ops->read(ctx, 4);
            s.day = ops->read(ctx, 7); s.month = ops->read(ctx, 8); s.year = ops->read(ctx, 9);
            s.valid = ops->read(ctx, 0x0d);
            freq = ops->read(ctx, 0x0a);
            stable = !(freq & 0x80) && s.second == ops->read(ctx, 0) &&
                     s.control == ops->read(ctx, 0x0b);
        }
        ops->end(ctx);
        report.sample = s; report.freq = freq; report.sampled = true;
        if (stable) {
            report.result = (uint8_t)rtc_decode(&s, date, time, tenths);
            rtc_last = report;
            return report.result == FS_RTC_OK;
        }
        if (!ops->pause(ctx)) break;
    }
    rtc_last = report;
    return false;
}
const char *fs_rtc_result_name(unsigned result)
{
    static const char *const names[] = { "ok", "unstable", "digit", "range" };
    return result < sizeof(names) / sizeof(names[0]) ? names[result] : "unknown";
}

static uint8_t rtc_encode(unsigned v, bool binary) { return binary ? (uint8_t)v : (uint8_t)((v/10)*16+v%10); }
bool fs_rtc_write(const struct fs_rtc_writer *w,void *ctx,uint16_t date,uint16_t time,uint8_t tenths)
{
    if (!w || !w->write || !w->sample.begin || !w->sample.end || !w->sample.read ||
        !w->sample.now_ms || !w->sample.pause || tenths>=200) return false;
    unsigned year=1980+(date>>9),month=(date>>5)&15,day=date&31;
    unsigned hour=time>>11,minute=(time>>5)&63,second=(time&31)*2+tenths/100;
    struct fs_rtc_sample valid={.second=(uint8_t)second,.minute=(uint8_t)minute,.hour=(uint8_t)hour,
        .day=(uint8_t)day,.month=(uint8_t)month,.year=(uint8_t)(year%100),.control=6,.valid=128};
    uint16_t vd,vt; uint8_t vf;
    if (year>2079 || !fs_rtc_decode(&valid,&vd,&vt,&vf) || vd!=date || vt!=time || vf!=tenths) return false;
    const struct fs_rtc_ops *r=&w->sample;
    uint32_t start=r->now_ms(ctx);
    for (unsigned attempt=0;attempt<1024 && (uint32_t)(r->now_ms(ctx)-start)<100;attempt++) {
        r->begin(ctx);
        uint8_t b=r->read(ctx,0x0b);
        /* fx-e500in: VRT (register D bit 7) is no precondition; a clock
         * whose battery bit reads clear is still set and read back. */
        if (!(r->read(ctx,0x0a)&128) && !(b&128)) {
            bool binary=!!(b&4),mode24=!!(b&2);
            w->write(ctx,0x0b,b|128);
            w->write(ctx,0,rtc_encode(second,binary)); w->write(ctx,2,rtc_encode(minute,binary));
            w->write(ctx,4,mode24 ? rtc_encode(hour,binary) : (uint8_t)(rtc_encode(hour%12 ? hour%12 : 12,binary)|(hour>=12 ? 128 : 0)));
            unsigned days=0;
            for(unsigned y=1970;y<year;y++)days+=365+(!(y%4) && (y%100 || !(y%400)));
            static const uint8_t md[]={31,28,31,30,31,30,31,31,30,31,30,31};
            for(unsigned m=1;m<month;m++)days+=md[m-1]+(m==2 && !(year%4) && (year%100 || !(year%400)));
            days+=day-1;
            w->write(ctx,6,rtc_encode((days+4)%7+1,binary));
            w->write(ctx,7,rtc_encode(day,binary)); w->write(ctx,8,rtc_encode(month,binary)); w->write(ctx,9,rtc_encode(year%100,binary));
            /* Verify with SET held: no update may race the read-back. */
            struct fs_rtc_sample s={.second=r->read(ctx,0),.minute=r->read(ctx,2),.hour=r->read(ctx,4),
                .day=r->read(ctx,7),.month=r->read(ctx,8),.year=r->read(ctx,9),.control=b,.valid=r->read(ctx,0x0d)};
            bool ok=fs_rtc_decode(&s,&vd,&vt,&vf) && vd==date && vt==time && vf==tenths;
            w->write(ctx,0x0b,b); /* always restore SET and all interrupt bits */
            ok=ok && r->read(ctx,0x0b)==b;
            r->end(ctx); return ok;
        }
        r->end(ctx);
        if (!r->pause(ctx)) break;
    }
    return false;
}

#ifndef FS_HOST
/* Each sample holds the UP RTC lock briefly, never across a UIP wait.
 * Native calendar code does not read register C; IRQ8 remains masked. */
#include "fs_cmos.inc"
static uint32_t rtc_now(void *ctx) { (void)ctx; return fs_now_ms(); }
static bool rtc_pause(void *ctx) { (void)ctx; return !udelay(100); }
static bool rtc_calendar(uint16_t *date, uint16_t *time, uint8_t *tenths)
{
    static const struct fs_rtc_ops ops = { rtc_begin, rtc_end, rtc_read, rtc_now, rtc_pause };
    return fs_rtc_read(&ops, 0, date, time, tenths);
}
bool fs_rtc_store(uint16_t date,uint16_t time,uint8_t tenths)
{
    static const struct fs_rtc_writer w={{rtc_begin,rtc_end,rtc_read,rtc_now,rtc_pause},rtc_write};
    return fs_rtc_write(&w,0,date,time,tenths);
}
static struct task *fs_worker;
static uint32_t service_tick;
/* fx-syswait: 1 ms PIT ticks (deadline_after_ms adds milliseconds to g_ticks). */
void fs_task_clock(uint32_t *cpu_ms, uint32_t *blocked_ms)
{
    uint32_t f = irq_save();
    const struct task *t = g_current;
    *cpu_ms = t ? (uint32_t)(t->user_ticks + t->kernel_ticks) : 0;
    *blocked_ms = t ? (uint32_t)t->blocked_ticks : 0;
    irq_restore(f);
}
void fs_calendar_init(void) { fs_set_calendar_clock(rtc_calendar); }
/* fx-e500in: the boot [time] record's RTC fields (init.c). Register A, B, D
 * and the raw fields as read, so a refused sample names its cause. */
void fs_rtc_describe(char *out, size_t size)
{
    struct fs_rtc_report r; fs_rtc_last(&r);
    const struct fs_rtc_sample *s = &r.sample;
    if (!r.sampled) { ksnprintf(out, size, "rtc_result=%s rtc_sampled=0", fs_rtc_result_name(r.result)); return; }
    ksnprintf(out, size, "rtc_result=%s rtc_a=%02x rtc_b=%02x rtc_d=%02x vrt=%u set=%u raw=%02x-%02x-%02x,%02x:%02x:%02x",
              fs_rtc_result_name(r.result), r.freq, s->control, s->valid, (s->valid >> 7) & 1u, (s->control >> 7) & 1u,
              s->year, s->month, s->day, s->hour, s->minute, s->second);
}
void fs_worker_enter(void) { fs_worker = g_current; service_tick = fs_now_ms(); }
void fs_worker_leave(void) { fs_worker = 0; }
void fs_service(void)
{
    /* Resident reads must not hand the CPU to a spinning peer while they
     * own namespace/cache bookkeeping. Besides delaying the memory copy,
     * that parks every contender behind the voluntarily suspended holder.
     * Defer at most 2 ms: long invalidation/victim scans must still service
     * the scheduler while preserving their existing reservations. Actual
     * I/O/event waits keep their own lock-release/wake boundaries. */
    if (g_current && g_current->fs_bookkeeping_holds &&
        fs_now_ms()-g_current->fs_bookkeeping_since<2) return;
    if (g_current && fs_now_ms() != service_tick) {
        if (g_current->cost) g_current->cost->yields++; /* fx-q3io */
        if (g_current == fs_worker) kwork_yield();
        else if (g_current->preempt_holds) task_yield();
        else kpreempt_point();
        service_tick = fs_now_ms();
        if (g_current->fs_bookkeeping_holds) g_current->fs_bookkeeping_since=service_tick;
    }
}
/* T23 trial 2ca3b0b6 (fs_port.h): one record per long lock wait, in the
 * waiter's context, before it waits again; it reaches serial, the black
 * box and the boot log without taking any filesystem lock. Rank 1 is the
 * namespace, 2 a drive's volume lock, 3 the block cache; an owner of none
 * with serving==ticket-k means a served ticket's task has not run yet. */
void fs_lock_long_wait(fs_lock *l, uint32_t ticket, uint32_t waited_ms, bool polling)
{
    uint32_t f = irq_save();
    const struct task *owner = l->wait.owner, *self = g_current;
    char who[24], by[24];
    ksnprintf(who, sizeof(who), "%s#%u", self ? self->name : "boot", self ? self->id : 0u);
    if (owner) ksnprintf(by, sizeof(by), "%s#%u", owner->name, owner->id);
    else ksnprintf(by, sizeof(by), "none");
    uint32_t next = l->next, serving = l->serving;
    unsigned rank = l->rank; char drive = l->drive ? l->drive : '-';
    irq_restore(f);
    /* The periodic path never sleeps for UART capacity; the line is a
     * protected boot-log record ("[storage] queue" is the only statistic). */
    klog_periodic("[storage] lock_wait task=%s rank=%u drive=%c owner=%s mode=%s ticket=%u serving=%u next=%u waited_ms=%u",
         who, rank, drive, by, polling ? "poll" : "fifo", polling ? 0u : ticket, serving, next, waited_ms);
}
/* fx-e500boot (fs_port.h fs_lock_self_check): the record first, so that the
 * serial wire and the black box keep the lock's class even if the panic text
 * is cut; then, for a wait nothing can end, the panic with the same facts.
 * A request-bounded wait is recorded only (mode=request): its deadline ends
 * it. Rank 1 is the namespace, 2 a drive's volume lock, 3 the block cache. */
void fs_lock_recursive(fs_lock *l, uintptr_t site, bool fatal)
{
    const struct task *self = g_current;
    unsigned rank = l->rank; char drive = l->drive ? l->drive : '-';
    klog_periodic("[storage] lock_recursive task=%s#%u rank=%u drive=%c site=%08lx mode=%s", self ? self->name : "boot",
         self ? self->id : 0u, rank, drive, (unsigned long)site, fatal ? "fifo" : "request");
    if (fatal) panic("fs: recursive lock rank=%u drive=%c task=%s#%u site=%08lx", rank, drive,
                     self ? self->name : "boot", self ? self->id : 0u, (unsigned long)site);
}
#else
void fs_calendar_init(void) { }
uint8_t fs_floppy_cmos_types(void) { return 0; }
void fs_worker_enter(void) { }
void fs_worker_leave(void) { }
/* f1-98: host models observe the reservation dependencies the kernel would
 * turn into priority inheritance (sync.c ksync_depend). */
void fs_depend(uintptr_t holder,const void *object,unsigned reason) {
    if (fs_host_depend) fs_host_depend(holder,object,reason);
}
void fs_depend_release(const void *object) { if (fs_host_depend_release) fs_host_depend_release(object); }
/* f1-93b: host models observe the kernel's preemption points (a starved
 * holder loses the CPU at each one, T23 b453bc92). */
void fs_service(void) { if (fs_host_service) fs_host_service(); }
void fs_task_clock(uint32_t *cpu_ms, uint32_t *blocked_ms)
{
    *cpu_ms = *blocked_ms = 0;
    if (fs_host_task_clock) fs_host_task_clock(cpu_ms, blocked_ms);
}
#endif
