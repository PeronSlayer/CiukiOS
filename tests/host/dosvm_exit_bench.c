/* f3-33: aggregate thread CPU cost on production exits, with fake trap
 * transport. This cannot measure the CPU's ring transition or hardware IRET.
 * SPDX-License-Identifier: GPL-2.0-only */
/* fx-claude-exitcost: per-step marks of the ordinary route (dosvm.c
 * DOSVM_EXIT_PROBE), recorded as host instructions and TSC cycles. */
static void exit_probe(unsigned step);
#define DOSVM_EXIT_PROBE(step) exit_probe(step)
/* fx-duke3dperf round 2: the PM IRQ delivery's own steps (dpmi_dispatch.c). */
static void deliver_probe(unsigned step);
#define DPMI_DELIVER_PROBE(step) deliver_probe(step)
#define main dosvm_tests_main
#include "dosvm_test.c"
#undef main
#include <time.h>
long long insn_count(void);
#define EXIT_PROBE_STEPS 21u
static long long probe_insn[EXIT_PROBE_STEPS], probe_cycles[EXIT_PROBE_STEPS];
static long long probe_last_insn, probe_last_cycles;
static unsigned probe_exits;
static bool probe_on;
static void exit_probe(unsigned step)
{
    if (!probe_on) return;
    long long insn = insn_count(), cycles = (long long)__builtin_ia32_rdtsc();
    if (step) {
        probe_insn[step] += insn - probe_last_insn;
        probe_cycles[step] += cycles - probe_last_cycles;
    } else probe_exits++;
    probe_last_insn = insn_count(); probe_last_cycles = (long long)__builtin_ia32_rdtsc();
}
#define DELIVER_PROBE_STEPS 17u
static long long deliver_insn[DELIVER_PROBE_STEPS], deliver_last;
static __attribute__((unused)) void deliver_probe(unsigned step)
{
    if (!probe_on) return;
    long long insn = insn_count();
    if (step) deliver_insn[step] += insn - deliver_last;
    deliver_last = insn_count();
}
static uint64_t exit_ns(void)
{
    struct timespec t;
    CHECK(!clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t));
    return (uint64_t)t.tv_sec * 1000000000u + t.tv_nsec;
}
/* -DT23_HEAD_BASELINE: the same cases against a347ca76b sources. */
#ifdef T23_HEAD_BASELINE
#define T23_UNPROVABLE(v) 0u
#else
#define T23_UNPROVABLE(v) ((v)->dpmi.cli.unprovable)
#endif
static void exit_result(const char *name, uint64_t start, unsigned n)
{ printf("exit_bench case=%s iterations=%u avg_ns=%llu\n", name, n, (unsigned long long)((exit_ns()-start)/n)); }
static void __attribute__((noinline)) exit_copy(struct v86_frame *to, const struct v86_frame *from)
{ memcpy(to,from,sizeof(*to)); }
static struct dosvm *exit_vm(bool pm)
{
    struct dosvm *v = pm ? dpmi_vm(true) : create();
    if (pm) {
        v86_start(); enter(v, true);
        client_desc(v, 900, 0, UINT32_MAX, 0xFA, 0x40);
        client_desc(v, 901, 0, UINT32_MAX, 0xF2, 0x40);
        memset(&cur, 0, sizeof(cur));
        cur.tf.cs=DPMI_SEL(900); cur.tf.user_ss=cur.tf.ds=cur.tf.es=DPMI_SEL(901);
        cur.tf.user_esp=0x28000; cur.tf.eflags=V86_IF|2;
    } else {
        CHECK(!dosvm_boot(v)); v86_start();
        cur.tf.cs=0x3000;
    }
    v->info.dos_ready=true;
    v->monitor.pic[0].imr=v->monitor.pic[1].imr=0xFF;
    v->monitor.state=V86_RUNNING;
    return v;
}
static void exit_poll_bench(void)
{
    struct dosvm *v = exit_vm(false);
    const unsigned n = 20000;
    const uint8_t input[] = {0xEC, 0x90};
    CHECK(!dosvm_write(v, 0x30000, input, sizeof(input)));
    /* fx-fsload: the OPL/SB ports Warcraft II polls (220h/222h: 20-23 us an
     * exit on the T23) beside the 4 us VGA status port 3DAh. */
    /* fx-wc2-pmflags: the DSP's read data, write status and read status
     * (22Ah, 22Ch, 22Eh) take the lean route. fx-descent2: so do the
     * MPU-401's data and status reads (330h, 331h). */
    const uint16_t ports[] = {0x201, 0x20, 0x21, 0x40, 0x3DA, 0x388, 0x220, 0x222, 0x22A, 0x22C, 0x22E,
                              0x330, 0x331};
    for (unsigned p = 0; p < ARRAY_SIZE(ports); p++) {
        unsigned lean = v->perf.lean_exits, exits = v->perf.exits[0];
        uint64_t begin = exit_ns();
        for (unsigned i = 0; i < n; i++) {
            cur.tf.eip = 0; cur.tf.edx = ports[p];
            step(v, 13, 0); CHECK(!left && cur.tf.eip == 1);
            if (!p) CHECK((uint8_t)cur.tf.eax == 0xFF);
        }
        uint64_t elapsed = exit_ns() - begin;
        CHECK(v->perf.exits[0] == exits + n);
        if ((ports[p] >= 0x22A && ports[p] <= 0x22E) || ports[p] == 0x330 || ports[p] == 0x331)
            CHECK(v->perf.lean_exits - lean == n);
        printf("poll_bench port=%03x accesses=%u exits=%u lean=%u avg_ns=%llu exits_per_cpu_second=%llu\n",
               ports[p], n, n, v->perf.lean_exits - lean,
               (unsigned long long)(elapsed / n), (unsigned long long)(1000000000ull * n / elapsed));
    }
    destroy(v, true); empty();
}
/* fx-fsload: PM INT 21h AH=2Ch answered by the monitor against the plain
 * reflection's monitor cost (fake DOS: the IRET and the return stub only;
 * the CiukiDOS kernel's dispatcher, clock driver and INT 1Ah exit are not
 * in this figure). */
static void exit_time_bench(void)
{
    struct dosvm *v=dpmi_vm(true); v86_start(); enter(v,true);
    uint32_t ip=cur.tf.eip; const unsigned n=20000;
    for (unsigned fast=0;fast<2;fast++) {
        kernel_int21=fast ? (uint32_t)DOS_SEG<<16 : 0;
        unsigned calls=dos_calls; uint64_t start=exit_ns();
        for (unsigned i=0;i<n;i++) {
            cur.tf.eip=ip; cur.tf.eax=0x2C00; pm_int(v,0x21);
            if (!fast) time_reflected(v);
            CHECK(in_pm() && !v->dpmi.depth);
        }
        exit_result(fast ? "pm_int21_get_time_monitor" : "pm_int21_get_time_reflected",start,n);
        CHECK(dos_calls==calls);
    }
    kernel_int21=0; destroy(v,true); empty();
}
static void exit_mouse_bench(void)
{
    struct dosvm *v = dpmi_vm(true); v86_start(); enter(v, true);
    uint32_t ip = cur.tf.eip;
    const unsigned n = 20000;
    unsigned before = v->perf.exits[0]; uint64_t start = exit_ns();
    for (unsigned i = 0; i < n; i++) {
        cur.tf.eip = ip; cur.tf.eax = 3; pm_int(v, 0x33);
        unsigned hops = 0;
        while (!in_pm() && hops++ < 4) step(v, 13, 0);
        CHECK(in_pm() && !v->dpmi.depth);
    }
    exit_result("pm_int33_query", start, n);
    printf("mouse_query exits_per_call=%.2f\n", (double)(v->perf.exits[0] - before) / n);
    destroy(v, true); empty();
}
static void exit_vga_bench(bool pm)
{
    const unsigned n=20000;
    struct dosvm *v=exit_vm(pm); fast_planar(v);
    v->monitor.vif=false; v->dpmi.if_armed=false; v->dpmi.return_steps=0;
    unsigned address=0x30000;
    const uint8_t byte[]={0xEE,0x90}, word16[]={0xEF,0x90}, word32[]={0x66,0xEF,0x90};
    for (unsigned word=0;word<2;word++) {
        CHECK(!dosvm_write(v,address,word ? (pm ? word32 : word16) : byte,word && pm ? 3 : 2));
        uint64_t start=exit_ns();
        for (unsigned i=0;i<n;i++) {
            cur.tf.eip=pm ? address : 0; cur.tf.edx=word ? 0x3C4 : 0x3C5;
            cur.tf.eax=word ? ((1u<<(i&3))<<8)|2 : 1u<<(i&3);
            step(v,13,0); CHECK(!left);
        }
        exit_result(pm ? (word ? "pm_vga_word_exit" : "pm_vga_byte_exit") :
                    (word ? "rm_vga_word_exit" : "rm_vga_byte_exit"),start,n);
    }
    if (pm) {
        /* fx-27: the steady state of a settled client (fx-16: no CLI seed
         * demand), where map-mask OUTs may take the lean path. */
        bool settled = v->dpmi.cli_settled; uint64_t miss = v->dpmi.cli_miss_tick, ticks = g_ticks;
        v->dpmi.cli_settled = true; v->dpmi.cli_miss_tick = 0; if (g_ticks < 5000) g_ticks = 5000;
        CHECK(!dosvm_write(v,address,byte,sizeof(byte)));
        uint64_t start=exit_ns();
        for (unsigned i=0;i<n;i++) {
            cur.tf.eip=address; cur.tf.edx=0x3C5; cur.tf.eax=1u<<(i&3);
            step(v,13,0); CHECK(!left);
        }
        exit_result("pm_vga_byte_exit_settled",start,n);
#ifndef FX27_HEAD_BASELINE
        /* fx-27: the same settled exits with a cache-cold monitor, as on
         * the T23 where the game's working set evicts the monitor between
         * exits: 4 MiB are walked (one load per 64-byte line) before each
         * exit and timed separately. "ordinary" refuses the lean path with
         * the IPX-binding precondition only. Thread CPU time per exit. */
        static uint8_t polluter[4u << 20];
        /* fx-doomwin: mode 2, the same select retired at trap entry
         * (dosvm_trap_fast, as trap_dispatch offers it first). */
        static const char *const hot[] = {"pm_vga_byte_exit_settled_hot_lean",
            "pm_vga_byte_exit_settled_hot_ordinary", "pm_vga_byte_exit_settled_hot_fast"};
        static const char *const cold_name[] = {"pm_vga_byte_exit_settled_cold_lean",
            "pm_vga_byte_exit_settled_cold_ordinary", "pm_vga_byte_exit_settled_cold_fast"};
        for (unsigned mode = 0; mode < 3; mode++) {
            v->network_attached = mode == 1;
            uint64_t t0 = __builtin_ia32_rdtsc();
            for (unsigned i = 0; i < n; i++) {
                cur.tf.eip=address; cur.tf.edx=0x3C5; cur.tf.eax=1u<<(i&3);
                if (mode == 2) CHECK(step_entry(v)); else step(v,13,0);
                CHECK(!left);
            }
            printf("exit_bench case=%s iterations=%u avg_tsc_cycles=%llu\n", hot[mode], n,
                   (unsigned long long)((__builtin_ia32_rdtsc() - t0) / n));
        }
        for (unsigned mode = 0; mode < 3; mode++) {
            v->network_attached = mode == 1;
            uint64_t total = 0; volatile uint8_t sink = 0;
            const unsigned cold = 2000;
            for (unsigned i = 0; i < cold; i++) {
                for (unsigned at = 0; at < sizeof(polluter); at += 64) sink += polluter[at] + (uint8_t)i;
                cur.tf.eip=address; cur.tf.edx=0x3C5; cur.tf.eax=1u<<(i&3);
                uint64_t t0 = __builtin_ia32_rdtsc();   /* no system call inside the interval */
                bool fast = mode == 2 ? step_entry(v) : (step(v,13,0), false);
                total += __builtin_ia32_rdtsc() - t0;
                CHECK(!left && fast == (mode == 2));
            }
            (void)sink;
            printf("exit_bench case=%s iterations=%u avg_tsc_cycles=%llu\n", cold_name[mode], cold,
                   (unsigned long long)(total / cold));
        }
        v->network_attached = false;
#endif
        v->dpmi.cli_settled = settled; v->dpmi.cli_miss_tick = miss; g_ticks = ticks;
    }
    CHECK(!dosvm_write(v,address,byte,sizeof(byte)));
    tsc_clock_hook=exit_ns; g_tsc_per_ms=1000000;
    uint64_t clocked=exit_ns();
    for (unsigned i=0;i<n;i++) {
        cur.tf.eip=pm ? address : 0; cur.tf.edx=0x3C5; cur.tf.eax=1u<<(i&3);
        step(v,13,0); CHECK(!left);
    }
    exit_result(pm ? "pm_vga_byte_exit_clocked" : "rm_vga_byte_exit_clocked",clocked,n);
    tsc_clock_hook=0; g_tsc_per_ms=0;
    port_out(v,0x3CE,1,4);
    for (unsigned word=0;word<2;word++) {
        CHECK(!dosvm_write(v,address,word ? (pm ? word32 : word16) : byte,word && pm ? 3 : 2));
        uint64_t begin=exit_ns();
        for (unsigned i=0;i<n;i++) {
            cur.tf.eip=pm ? address : 0; cur.tf.edx=word ? 0x3CE : 0x3CF;
            cur.tf.eax=word ? ((i&3)<<8)|4 : i&3;
            step(v,13,0); CHECK(!left);
        }
        exit_result(pm ? (word ? "pm_gc_word_exit" : "pm_gc_byte_exit") :
                    (word ? "rm_gc_word_exit" : "rm_gc_byte_exit"),begin,n);
    }
    port_out(v,0x3C4,2,0x0102);
    /* Component measurements share active CR3 and the production PTE batch.
     * No host clock syscall inside these loops; they measure C/host fakes. */
    cpu_cr3=v->as.pd_phys;
    uint64_t start=exit_ns();
    for (unsigned i=0;i<n;i++) { v->video_writable=true; video_exchange(v,(i&3)+1); }
    exit_result(pm ? "pm_vga_pte_batch_only" : "rm_vga_pte_batch_only",start,n);
    start=exit_ns();
    for (unsigned i=0;i<n;i++) { uint32_t value=1u<<(i&3); CHECK(!dosvm_io(v,0x3C5,1,true,&value)); }
    exit_result(pm ? "pm_vga_dispatch_remap" : "rm_vga_dispatch_remap",start,n);
    CHECK(!dosvm_write(v,address,byte,sizeof(byte)));
    start=exit_ns();
    for (unsigned i=0;i<n;i++) {
        struct v86_frame f=cur; f.tf.eip=pm ? address : 0; f.tf.edx=0x3C5; f.tf.eax=1u<<(i&3);
        if (pm) {
            struct dpmi_seg cs; CHECK(dpmi_seg(v,f.tf.cs,&cs));
            CHECK(!emulate(v,&f));
        } else CHECK(!v86_emulate(&v->monitor,&f));
    }
    exit_result(pm ? "pm_vga_decode_dispatch_remap" : "rm_vga_decode_dispatch_remap",start,n);
    /* INC DX sequence has one native MOV AL and two OUTs at the boundary.
     * The control binary executes the unbatched second cycle explicitly. */
    const uint8_t sequence[]={0xEE,0xB0,8,0x42,0xEE,0x90};
    CHECK(!dosvm_write(v,address,sequence,sizeof(sequence)));
    start=exit_ns(); unsigned exits=0;
    for (unsigned i=0;i<n;i++) {
        unsigned ip=pm ? address : 0;
        cur.tf.eip=ip; cur.tf.edx=0x3C4; cur.tf.eax=2;
        step(v,13,0); exits++;
        if (cur.tf.eip==ip+1) {
            cur.tf.eax=8; cur.tf.edx=0x3C5; cur.tf.eip=ip+4;
            step(v,13,0); exits++;
        }
        CHECK(!left && cur.tf.eip==ip+5);
    }
    exit_result(pm ? "pm_vga_index_inc_data_sequence" : "rm_vga_index_inc_data_sequence",start,n);
    printf("exit_bench vga_sequence=%s exits_per_sequence=%.2f\n",pm ? "pm" : "rm",(double)exits/n);
    cpu_cr3=0; destroy(v,true); empty();
}
/* fx-exitcost: the primitives each exit executes, with the VM clock
 * calibrated (the T23's 1.13 GHz TSC, an hour after boot so every cycle
 * count has a high word) and the clock moving 97 cycles a read. Counts per
 * exit: RDTSC alone (raw), RDTSC between two CPUIDs (ser), PUSHF/CLI/POPF
 * sections (save), crit_begin/crit_end (one RDTSC each in the kernel) and,
 * in a -m32 build linked with a counting divdi3, the 64-bit divisions and
 * those of them that took the helper's 64-step loop (slow). The P-III
 * estimate weighs only these primitives (docs/validation/fx-exitcost.md:
 * RDTSC 42, CPUID 130, a save 30, a helper call 60, the loop 2400 cycles)
 * and adds the trap_dispatch/trap_return stamps the fake transport skips:
 * cpu_trap_enter, dosvm_perf_enter and cpu_user_return on the generic
 * route, the closing crit_end on every route. Not in the estimate: the
 * ring transitions (about 250 cycles), cache and TLB misses. */
extern unsigned long long div_calls __attribute__((weak)), div_slow __attribute__((weak));
static uint64_t cost_tsc;
static uint64_t cost_clock(void) { return cost_tsc += 97; }
uint64_t cpu_path_clock(void)
{ uint32_t f = irq_save(); uint64_t t = read_tsc_unserialized(); irq_restore(f); return t; }
struct cost_counts { unsigned long long raw, ser, save, crit, calls, slow; };
static struct cost_counts cost_now(void)
{
    return (struct cost_counts){fake_tsc_reads[0], fake_tsc_reads[1], fake_irq_saves,
        fake_crit[0] + fake_crit[1], &div_calls ? div_calls : 0, &div_slow ? div_slow : 0};
}
/* One exit as trap_dispatch runs it: dosvm_trap_fast first (entry), else
 * dosvm_perf_enter and dosvm_trap. Returns true when the fast path took it. */
static bool cost_step(struct dosvm *v, unsigned vector, uint32_t err)
{
    left = false;
    if (vector == 13) {
        struct v86_frame hw = cur; hw.tf.vector = 13; hw.tf.err = err;
        g_current = v->task; v->continuation = 0x12345678; cpu_flags = 0;
        bool fast = dosvm_trap_fast(&hw.tf);
        g_current = &caller; sti();
        if (fast) { cur = hw; cur.tf.vector = cur.tf.err = 0; return true; }
    }
    g_current = v->task; v->continuation = 0x12345678; dosvm_perf_enter(); g_current = &caller;
    step(v, vector, err);
    return false;
}
/* The 4 KiB pages of the VM's control block (struct dosvm, 800 KiB) one
 * exit touches (dosvm_touch.c: every page protected, the first access to
 * each recorded and reopened). A TLB-footprint proxy for the P-III: 64
 * data TLB entries for 4 KiB pages, no global kernel pages. */
void touch_arm(void *base, size_t bytes);
unsigned touch_disarm(void);
long long insn_count(void);
static unsigned cost_pages(struct dosvm *v, unsigned vector, uint32_t err)
{
    v->continuation = 0x12345678;
    touch_arm(v, sizeof(*v));
    cost_step(v, vector, err);
    return touch_disarm();
}
/* Each case at its own address (the trap-entry path learns imm8 sites). */
static void cost_case(struct dosvm *v, const char *name, const uint8_t *code, unsigned len, uint32_t address,
                      uint16_t dx, uint32_t ax, unsigned vector, uint32_t err, unsigned n)
{
    if (len) CHECK(!dosvm_write(v, address, code, len));
    uint32_t ip = in_pm() ? address : address - 0x30000u, flags = cur.tf.eflags, cs = cur.tf.cs;
    uint16_t sp = (uint16_t)cur.tf.user_esp;
    unsigned fast = 0;
    for (unsigned i = 0; i < 64; i++) {   /* warm: hints, decode caches */
        cur.tf.cs = cs; cur.tf.eip = ip; cur.tf.edx = dx; cur.tf.eax = ax; cur.tf.eflags = flags;
        cur.tf.user_esp = (cur.tf.user_esp & 0xFFFF0000u) | sp;
        cost_step(v, vector, err); CHECK(!left);
    }
    struct cost_counts a = cost_now();
    long long insn = insn_count();
    uint64_t start = exit_ns();
    for (unsigned i = 0; i < n; i++) {
        cur.tf.cs = cs; cur.tf.eip = ip; cur.tf.edx = dx; cur.tf.eax = ax; cur.tf.eflags = flags;
        cur.tf.user_esp = (cur.tf.user_esp & 0xFFFF0000u) | sp;
        fast += cost_step(v, vector, err); CHECK(!left);
    }
    uint64_t ns = exit_ns() - start;
    long long insn_end = insn_count();
    struct cost_counts b = cost_now();
    cur.tf.cs = cs; cur.tf.eip = ip; cur.tf.edx = dx; cur.tf.eax = ax; cur.tf.eflags = flags;
    cur.tf.user_esp = (cur.tf.user_esp & 0xFFFF0000u) | sp;
    unsigned pages = cost_pages(v, vector, err); CHECK(!left);
    cur.tf.cs = cs;
    double raw = (double)(b.raw - a.raw) / n, ser = (double)(b.ser - a.ser) / n, save = (double)(b.save - a.save) / n;
    double crit = (double)(b.crit - a.crit) / n, calls = (double)(b.calls - a.calls) / n, slow = (double)(b.slow - a.slow) / n;
    double route = fast == n ? 1 : 4;     /* crit_end at trap_return; + three trap_dispatch stamps */
    double p3 = (raw + crit + route) * 42 + ser * (42 + 2 * 130) + save * 30 + calls * 60 + slow * 2400;
    printf("exit_cost case=%s exits=%u fast=%u host_ns=%llu raw=%.2f ser=%.2f save=%.2f crit=%.2f div=%.2f slow=%.2f "
           "p3_primitive_cycles=%.0f p3_primitive_us=%.2f vm_pages=%u host_insn=%lld\n", name, n, fast, (unsigned long long)(ns / n),
           raw, ser, save, crit, calls, slow, p3, p3 / 1130, pages, insn < 0 || insn_end < 0 ? -1 : (insn_end - insn) / n);
}
static void exit_cost_bench(void)
{
    const unsigned n = 20000;
    uint64_t rate = g_tsc_per_ms;
    cost_tsc = 1ull << 42; tsc_clock_hook = cost_clock; g_tsc_per_ms = 1130000;
    struct dosvm *v = exit_vm(false);
    dosvm_pit_init(v); dosvm_opl_init(v);
    perf_switch(v);         /* the running VM, as dosvm_task_switch leaves it */
    const uint8_t in_dx[] = {0xEC, 0x90}, out_dx[] = {0xEE, 0x90}, out20[] = {0xE6, 0x20, 0x90};
    const uint8_t in40[] = {0xE4, 0x40, 0x90}, pushf[] = {0x9C, 0x90}, popf[] = {0x9D, 0x90};
    cur.tf.user_ss = 0x2000; cur.tf.user_esp = 0x1000;
    cost_case(v, "rm_opl_status_388", in_dx, 2, 0x30000, 0x388, 0, 13, 0, n);
    cost_case(v, "rm_opl_status_220", in_dx, 2, 0x30010, 0x220, 0, 13, 0, n);
    cost_case(v, "rm_opl_bank1_222", in_dx, 2, 0x30020, 0x222, 0, 13, 0, n);
    cost_case(v, "rm_opl_index_220", out_dx, 2, 0x30030, 0x220, 0x20, 13, 0, n);
    cost_case(v, "rm_opl_data_221", out_dx, 2, 0x30040, 0x221, 0x00, 13, 0, n);
    cost_case(v, "rm_pic_eoi", out20, 3, 0x30050, 0, 0x20, 13, 0, n);
    cost_case(v, "rm_pit_read_40", in40, 3, 0x30060, 0, 0, 13, 0, n);
    cost_case(v, "rm_pushf", pushf, 2, 0x30070, 0, 0, 13, 0, n);
    cost_case(v, "rm_popf", popf, 2, 0x30080, 0, 0, 13, 0, n);
    cost_case(v, "rm_host_timer", 0, 0, 0x30090, 0, 0, 0x20, 0, n);
    /* A V86 INT reflected through the IVT (the IRET is the next exit). */
    const uint8_t int1c[] = {0xCD, 0x1C, 0x90}, iret = 0xCF; const uint16_t vec1c[] = {0, 0x50};
    CHECK(!dosvm_write(v, 0x500, &iret, 1) && !dosvm_write(v, 0x70, vec1c, 4));
    cost_case(v, "rm_int_reflect", int1c, 3, 0x300a0, 0, 0, 13, 0, n);
    /* fx-descent2: an MPU-401 status read (the HMI SOS exit loop's IN). */
    cost_case(v, "rm_mpu_status_331", in_dx, 2, 0x300b0, 0x331, 0, 13, 0, n);
    perf_switch(0); destroy(v, true); empty();
    v = exit_vm(true);
    dosvm_pit_init(v); dosvm_opl_init(v);
    perf_switch(v);
    v->monitor.vif = false; v->dpmi.if_armed = false; v->dpmi.return_steps = 0;
    v->dpmi.cli_settled = true; v->dpmi.cli_miss_tick = 0; if (g_ticks < 5000) g_ticks = 5000;
    cost_case(v, "pm_opl_status_220", in_dx, 2, 0x300b0, 0x220, 0, 13, 0, n);
    cost_case(v, "pm_opl_bank1_222", in_dx, 2, 0x300c0, 0x222, 0, 13, 0, n);
    cost_case(v, "pm_opl_index_220", out_dx, 2, 0x300d0, 0x220, 0x20, 13, 0, n);
    cost_case(v, "pm_opl_data_221", out_dx, 2, 0x300e0, 0x221, 0x00, 13, 0, n);
    cost_case(v, "pm_pic_eoi", out20, 3, 0x300f0, 0, 0x20, 13, 0, n);
    cost_case(v, "pm_host_timer", 0, 0, 0x30100, 0, 0, 0x20, 0, n);
    cost_case(v, "pm_mpu_status_331", in_dx, 2, 0x30150, 0x331, 0, 13, 0, n);
    /* A DPMI host service from the client: INT 31h AX=0400h (version). */
    const uint8_t pm31[] = {0xCD, 0x31, 0x90};
    cost_case(v, "pm_int31_version", pm31, 3, 0x30110, 0, 0x0400, 13, 0x31u << 3 | 2, n);
    /* img18's dominant PM21/flags costs, with the real entry fast-path
     * offer (including the IDT #GP error), not just dosvm_trap. */
    const uint8_t pm21[] = {0xCD, 0x21, 0x90}, pmcli[] = {0xFA, 0x90}, pmsti[] = {0xFB, 0x90};
    kernel_int21 = (uint32_t)DOS_SEG << 16;
    time_ticks(v, 65535);
    cost_case(v, "pm_int21_get_time", pm21, 3, 0x30120, 0, 0x2C00, 13, 0x21u << 3 | 2, n);
    kernel_int21 = 0;
    cost_case(v, "pm_cli", pmcli, 2, 0x30130, 0, 0, 13, 0, n);
    cost_case(v, "pm_sti", pmsti, 2, 0x30140, 0, 0, 13, 0, n);
    perf_switch(0); destroy(v, true); empty();
    tsc_clock_hook = 0; g_tsc_per_ms = rate;
}
/* fx-wc2-ems: the mapping storm with the T23 cost model. One LIM EMS call
 * from the guest's INT through every exit it takes (cost_step: the
 * trap-entry offer, dosvm_perf_enter, dosvm_trap), as host instructions and
 * thread time per call. irets: exits that were the F100:0000 stub's IRET,
 * which a VME CPU retires without an exit (exits_vme excludes them). The
 * T23 estimate scales instructions by the ordinary route's measured price
 * on that machine: rm CLI, 3,300 host instructions, 17.3 us on img25
 * (docs/validation/fx-claude-exitcost.md), 5.24 ns an instruction (the
 * game evicting the monitor between exits included). Built with
 * -DFX_WC2_EMS_BASELINE against the pre-fix sources for the old figures. */
#include "dosvm_ems_replay.inc"
static void ems_cost_exit(struct dosvm *v, unsigned vector, uint32_t err) { (void)cost_step(v, vector, err); }
#define EMS_T23_NS_PER_INSN 5.24
static __attribute__((unused)) long long ems_case_insn;
static void ems_case(struct dosvm *v, const char *name, unsigned kind, unsigned handle, unsigned n)
{
    unsigned exits = 0, irets = 0;
    long long insn = 0;
    uint64_t ns = 0;
    for (unsigned i = 0; i < 64 + n; i++) {
        struct ems_route r;
        uint16_t page = kind == 1 ? 5 : (uint16_t)((i * 7 + i / 4) % 60);
        if (kind == 2 || kind == 4) {
            uint16_t pairs[8];
            for (unsigned w = 0; w < 4; w++) { pairs[w * 2] = (uint16_t)((page + w * 13) % 60); pairs[w * 2 + 1] = (uint16_t)w; }
            ems_write_pairs(v, pairs, 4);
        }
        long long i0 = insn_count(); uint64_t t0 = exit_ns();
        uint8_t ah = kind <= 2 ? ems_rm(v, kind == 2 ? 0x5000 : (uint16_t)(0x4400 | (i & 3)), page, 4, (uint16_t)handle, &r) :
                     kind == 3 ? ems_pm(v, (uint16_t)(0x4400 | (i & 3)), page, (uint16_t)handle, &r) :
                     ems_rmcall(v, 0x0300, 0x5000, 0, 4, (uint16_t)handle, &r);
        uint64_t t1 = exit_ns(); long long i1 = insn_count();
        CHECK(!ah);
        if (kind != 2 && kind != 4) CHECK(ems_window_is(v, i & 3, handle, page));
        if (i < 64) continue;
        exits += r.exits; irets += r.irets; ns += t1 - t0;
        insn = insn < 0 || i0 < 0 ? -1 : insn + (i1 - i0);
    }
    long long per = insn < 0 ? -1 : insn / n;
    ems_case_insn = per;
    printf("ems_storm case=%s calls=%u exits_per_call=%.2f irets_per_call=%.2f exits_vme_per_call=%.2f "
           "host_ns=%llu host_insn=%lld t23_est_us=%.1f\n", name, n, (double)exits / n, (double)irets / n,
           (double)(exits - irets) / n, (unsigned long long)(ns / n), per,
           per < 0 ? -1.0 : per * EMS_T23_NS_PER_INSN / 1000.0);
}
static void exit_ems_bench(void)
{
    const unsigned n = 4000;
    uint64_t rate = g_tsc_per_ms;
    cost_tsc = 1ull << 42; tsc_clock_hook = cost_clock; g_tsc_per_ms = 1130000;
    ems_exit = ems_cost_exit;
    struct dosvm *v = ems_rm_vm(false);
    perf_switch(v);
    CHECK(!ems_rm(v, 0x4300, 64, 0, 0, 0)); unsigned h = (uint16_t)cur.tf.edx;
    ems_case(v, "rm_44_map", 0, h, n);
#ifndef FX_WC2_EMS_BASELINE
    /* Bound: one exit (ems_case) and at most 4,500 host instructions per
     * V86 mapping call on the lean return (3,181 measured; the old route:
     * two exits with VME, three without, 14,856). */
    long long rm44 = ems_case_insn;
#endif
    ems_case(v, "rm_44_same", 1, h, n);
    ems_case(v, "rm_50_four", 2, h, n);
    perf_switch(0); destroy(v, true); empty();
    v = ems_pm_vm();
    perf_switch(v);
    v->dpmi.cli_settled = true; v->dpmi.cli_miss_tick = 0; if (g_ticks < 5000) g_ticks = 5000;
    CHECK(!ems_pm(v, 0x4300, 64, 0, 0)); h = (uint16_t)cur.tf.edx;
    ems_case(v, "pm_44_map", 3, h, n);
    ems_case(v, "pm_0300_50_four", 4, h, n);
    perf_switch(0); destroy(v, true); empty();
    ems_exit = 0; tsc_clock_hook = 0; g_tsc_per_ms = rate;
#ifndef FX_WC2_EMS_BASELINE
    if (rm44 >= 0) CHECK(rm44 <= 4500);
#endif
}
/* fx-dos26: the complete 0302h round trip, including the real-mode IRET
 * and private return stub. Play only the BIOS's nontrapping instructions;
 * every sensitive instruction uses the production trap transport. */
static unsigned chain_round(struct dosvm *v)
{
    unsigned exits = 0;
    do {
        if (!in_pm() && cur.tf.cs == 0xf000 && cur.tf.eip == 0x82) {
            rm_push16(v, (uint16_t)cur.tf.eax); /* PUSH AX; MOV AL,20h */
            cur.tf.eax = (cur.tf.eax & ~255u) | 0x20;
            cur.tf.eip = 0x85;
        } else if (!in_pm() && cur.tf.cs == 0xf000 && cur.tf.eip == 0x87) {
            dpmi_low(&cur.tf.eax, rm_pop16(v)); /* POP AX */
            cur.tf.eip = 0x88;
        }
        cost_step(v, 13, in_pm() ? 0x31u << 3 | 2 : 0);
        CHECK(++exits <= 12);
    } while (!in_pm());
    CHECK(!v->dpmi.depth && !(cur.tf.eflags & V86_CF));
    return exits;
}
static void exit_dpmichain_bench(void)
{
    const unsigned n = 20000;
    struct dosvm *v = exit_vm(true);
    v->dpmi.cli_settled = true;
    const uint8_t code[] = {0xcd, 0x31, 0x90}, iret = 0xcf;
    CHECK(!dosvm_write(v, 0x30000, code, sizeof(code)));
    CHECK(!dosvm_write(v, 0x5000, &iret, 1));
    struct v86_frame caller_frame = cur;
    uint64_t rate = g_tsc_per_ms;
    cost_tsc = 1ull << 42; tsc_clock_hook = cost_clock; g_tsc_per_ms = 1130000;
    perf_switch(v);
    for (unsigned pool = 0; pool < 2; pool++) {
        uint32_t structure = pool ? v->dpmi.hstack.base + 0x200 : 0x22000;
        for (unsigned bios = 0; bios < 2; bios++) {
            uint8_t s[0x32] = {0};
            vm_w32(s + 0x1c, 0x12345678); vm_w16(s + 0x20, 0x0203);
            vm_w16(s + 0x2a, bios ? 0x80 : 0); vm_w16(s + 0x2c, bios ? 0xf000 : 0x500);
            CHECK(!dosvm_write(v, structure, s, sizeof(s)));
            unsigned exits = 0;
            long long first = insn_count(); uint64_t start = exit_ns();
            for (unsigned i = 0; i < n; i++) {
                cur = caller_frame; cur.tf.eip = 0x30000; cur.tf.eax = 0x0302;
                cur.tf.ecx = 0; cur.tf.edi = structure; v->monitor.vif = true;
                exits += chain_round(v);
            }
            uint64_t ns = exit_ns() - start; long long last = insn_count();
            printf("dpmichain_bench case=%s memory=%s calls=%u exits=%u host_ns=%llu host_insn=%lld\n",
                   bios ? "bios8" : "guest_iret", pool ? "pool" : "low", n, exits,
                   (unsigned long long)(ns / n), first < 0 || last < 0 ? -1 : (last - first) / n);
        }
        /* Isolate img25's 1046h return service. Construct the suspended call
         * and play its native IRET outside each measurement. The two PMU/clock
         * probes per call add a common overhead before and after. */
        uint8_t s[0x32] = {0};
        vm_w16(s + 0x20, 0x0203); vm_w16(s + 0x2c, 0x500);
        CHECK(!dosvm_write(v, structure, s, sizeof(s)));
        uint64_t return_ns = 0; long long return_insn = 0;
        for (unsigned i = 0; i < n; i++) {
            cur = caller_frame; cur.tf.eip = 0x30002; cur.tf.eax = 0x0302;
            cur.tf.ecx = 0; cur.tf.edi = structure; v->monitor.vif = true;
            CHECK(!dpmi_translation(v, &cur, 0x0302) && !in_pm());
            uint16_t ip = rm_pop16(v), cs = rm_pop16(v), flags = rm_pop16(v);
            cur.tf.eip = ip; cur.tf.cs = cs;
            cur.tf.eflags = (flags & 0x0cd5u) | V86_VM | V86_IF | 2;
            v86_set_vif(&v->monitor, (flags & V86_IF) != 0);
            long long first = insn_count(); uint64_t start = exit_ns();
            cost_step(v, 13, 0);
            return_ns += exit_ns() - start; long long last = insn_count();
            if (first < 0 || last < 0) return_insn = -1;
            else if (return_insn >= 0) return_insn += last - first;
            CHECK(in_pm() && !v->dpmi.depth);
        }
        printf("dpmichain_bench case=return_1046 memory=%s calls=%u exits=%u host_ns=%llu host_insn=%lld\n",
               pool ? "pool" : "low", n, n, (unsigned long long)(return_ns / n), return_insn < 0 ? -1 : return_insn / n);
    }
    perf_switch(0); tsc_clock_hook = 0; g_tsc_per_ms = rate;
    destroy(v, true); empty();
}
/* fx-oplpoll: one OPL register write as the trial's games issue it (the
 * shapes of tests/host/dosvm_oplpoll_test.inc; no game bytes), every exit
 * on trap entry first (cost_step), the instructions that do not trap on
 * libcvx. Exits per write, of them taken at trap entry, status reads
 * retired without an exit, and the host TSC cycles inside the exits per
 * write (the CPU model's own time excluded). The VM clock moves 97 cycles
 * a read at the T23's 1.13 GHz, as in exit_cost_bench. With
 * -DOPLPOLL_HEAD_BASELINE the same cases build against the sources before
 * fx-oplpoll. */
#ifdef OPLPOLL_HEAD_BASELINE
#define OPLPOLL_READS(v) 0u
#else
#define OPLPOLL_READS(v) ((v)->perf.oplpoll.reads)
#endif
static double exit_oplwrite_case(const char *name, bool pm, const struct oplpoll_code *code, uint16_t port, unsigned writes)
{
    struct dosvm *v = fx27_vm(pm);
    dosvm_pit_init(v); dosvm_opl_init(v);
    perf_switch(v);
    v->monitor.vif = false; v->dpmi.if_armed = false; v->dpmi.return_steps = 0;
    CHECK(!dosvm_write(v, fx27_linear(pm) + 0x100, code->b, code->n));
    uint16_t var = port;                         /* DMX's port variable at DS:2345h */
    CHECK(!dosvm_write(v, (pm ? 0 : 0x20000u) + 0x2345, &var, sizeof(var)));
    uint32_t start = fx27_code(pm) + 0x100, end = start + code->n - 1;
    unsigned exits = 0, fast = 0, reads = OPLPOLL_READS(v);
    uint64_t cycles = 0;
    long long insn = 0;
    for (unsigned w = 0; w < writes; w++) {
        cur.tf.eip = start; cur.tf.ecx = port; cur.tf.edx = port; cur.tf.eax = 0x20 + (w & 15);
        while (cur.tf.eip != end) {
            if (!oplpoll_native(v)) continue;
            long long i0 = insn_count();
            uint64_t t0 = __builtin_ia32_rdtsc();
            fast += cost_step(v, 13, 0);
            cycles += __builtin_ia32_rdtsc() - t0;
            long long i1 = insn_count();
            insn = insn < 0 || i0 < 0 || i1 < 0 ? -1 : insn + (i1 - i0);
            exits++;
            CHECK(!left && v->info.state < DOSVM_STOPPING);
        }
    }
    printf("oplwrite_bench case=%s writes=%u exits_per_write=%.2f trap_entry_per_write=%.2f retired_reads_per_write=%.2f "
           "host_tsc_cycles_per_write=%llu host_tsc_cycles_per_exit=%llu host_insn_per_write=%lld\n", name, writes,
           (double)exits / writes, (double)fast / writes, (double)(OPLPOLL_READS(v) - reads) / writes,
           (unsigned long long)(cycles / writes), (unsigned long long)(cycles / exits), insn < 0 ? -1 : insn / writes);
    perf_switch(0); destroy(v, true); empty();
    return (double)exits / writes;
}
static void exit_oplwrite_bench(void)
{
    const unsigned writes = 2000;
    uint64_t rate = g_tsc_per_ms;
    cost_tsc = 1ull << 42; tsc_clock_hook = cost_clock; g_tsc_per_ms = 1130000;
    /* Apogee AL_SendOutputToPort, Watcom 32-bit (Duke Nukem 3D, ECX = port):
     * mov edx,ecx; mov ebx,6; out dx,al; L1: mov edx,ecx; dec ebx; sub eax,eax;
     * in al,dx; test ebx,ebx; jg L1; mov al,31h; mov edx,ecx; inc edx;
     * mov ebx,27; out dx,al; L2: (the same); nop. */
    struct oplpoll_code duke = {0};
    unsigned l;
    for (unsigned w = 0; w < 2; w++) {
        if (w) { oc(&duke, 2, 0xB0, 0x31); }
        oc(&duke, 2, 0x89, 0xCA);
        if (w) oc(&duke, 1, 0x42);
        oc(&duke, 5, 0xBB, w ? 27 : 6, 0, 0, 0); oc(&duke, 1, 0xEE); l = duke.n;
        oc(&duke, 2, 0x89, 0xCA); oc(&duke, 1, 0x4B); oc(&duke, 2, 0x29, 0xC0); oc(&duke, 1, 0xEC);
        oc(&duke, 2, 0x85, 0xDB); oc_jcc(&duke, 0x7F, l);
    }
    oc(&duke, 1, 0x90);
    /* DMX, the port reloaded from DS:[2345h] before every read. */
    struct oplpoll_code dmx = {0};
    for (unsigned w = 0; w < 2; w++) {
        oc(&dmx, 6, 0x8B, 0x15, 0x45, 0x23, 0, 0);
        if (w) { oc(&dmx, 1, 0x42); oc(&dmx, 2, 0xB0, 0x01); }
        oc(&dmx, 1, 0xEE); oc(&dmx, 5, 0xBB, w ? 27 : 6, 0, 0, 0); l = dmx.n;
        oc(&dmx, 6, 0x8B, 0x15, 0x45, 0x23, 0, 0); oc(&dmx, 1, 0x4B); oc(&dmx, 2, 0x29, 0xC0); oc(&dmx, 1, 0xEC);
        oc(&dmx, 2, 0x85, 0xDB); oc_jcc(&dmx, 0x7F, l);
    }
    oc(&dmx, 1, 0x90);
    /* id Software alOut (16-bit, DX = port): out; 6x in; inc dx; mov al,1;
     * out; dec dx; 35x in; nop. */
    struct oplpoll_code id = {0};
    oc(&id, 2, 0x89, 0xCA); oc(&id, 1, 0xEE); oc_rep(&id, 0xEC, 6); oc(&id, 1, 0x42); oc(&id, 2, 0xB0, 0x01);
    oc(&id, 1, 0xEE); oc(&id, 1, 0x4A); oc_rep(&id, 0xEC, 35); oc(&id, 1, 0x90);
    /* fx-wc2-pmflags: the AIL/Miles real-mode OPL3 driver (Warcraft II,
     * V86, DX = port): mov al,bl; out dx,al; mov ah,6; L1: in al,dx;
     * dec ah; jnz L1; mov al,cl; inc dx; out dx,al; dec dx; mov ah,8;
     * L2: in al,dx; dec ah; jnz L2; nop. 16 exits a write before. */
    struct oplpoll_code ail = {0};
    oc(&ail, 2, 0x8A, 0xD8); oc(&ail, 2, 0xB1, 0x01); oc(&ail, 2, 0x8A, 0xC3); oc(&ail, 1, 0xEE);
    oc(&ail, 2, 0xB4, 6); l = ail.n; oc(&ail, 1, 0xEC); oc(&ail, 2, 0xFE, 0xCC); oc_jcc(&ail, 0x75, l);
    oc(&ail, 2, 0x8A, 0xC1); oc(&ail, 1, 0x42); oc(&ail, 1, 0xEE); oc(&ail, 1, 0x4A);
    oc(&ail, 2, 0xB4, 8); l = ail.n; oc(&ail, 1, 0xEC); oc(&ail, 2, 0xFE, 0xCC); oc_jcc(&ail, 0x75, l);
    oc(&ail, 1, 0x90);
    /* Cost bound (fx-wc2-pmflags): one exit per OPL register write, the
     * index OUT's; every delay read and the data OUT retire in its run. */
    double per_write[] = {
        exit_oplwrite_case("pm_apogee_220", true, &duke, 0x220, writes),
        exit_oplwrite_case("pm_apogee_222", true, &duke, 0x222, writes),
        exit_oplwrite_case("pm_dmx_388", true, &dmx, 0x388, writes),
        exit_oplwrite_case("rm_id_alout_388", false, &id, 0x388, writes),
        exit_oplwrite_case("rm_ail_220", false, &ail, 0x220, writes),
        exit_oplwrite_case("rm_ail_222", false, &ail, 0x222, writes),
    };
#ifndef OPLPOLL_HEAD_BASELINE
    for (unsigned i = 0; i < ARRAY_SIZE(per_write); i++) CHECK(per_write[i] <= 1.0);
    printf("oplwrite_bench bound: at most 1 exit per OPL register write PASS\n");
#else
    (void)per_write;
#endif
    tsc_clock_hook = 0; g_tsc_per_ms = rate;
}
/* fx-descent2 round 3: HMI SOS mpu401.com's exit loop (PM32, UART mode,
 * 262,143 status reads: in al,dx; and al,80h; jz rel32; loop) and its
 * start-up delay (Enter UART's ACK pending, 65,535: in al,dx; loop), the
 * shapes of tests/host/dosvm_descent2_test.inc (no game bytes). Every exit
 * is offered to trap entry first (cost_step), the instructions between run
 * on libcvx with the near Jcc (d2_native). Per loop: exits, reads retired
 * without an exit, host instructions and TSC cycles inside the exits, the
 * PIT time the reads charged. The VM clock moves 97 cycles a read, as in
 * exit_cost_bench. Built from sources without the dosvm_mpu_poll call for
 * the before figures (docs/validation/fx-descent2.md section 11). */
static void exit_mpupoll_case(const char *name, const struct oplpoll_code *code, bool ack, uint32_t reads)
{
    struct dosvm *v = fx27_vm(true);
    dosvm_pit_init(v);
    perf_switch(v);
    v->monitor.vif = false; v->dpmi.if_armed = false; v->dpmi.return_steps = 0;
    a_out(v, 0x331, 0x3F);                              /* Enter UART: ACK queued */
    if (!ack) CHECK(a_in(v, 0x330) == 0xFE);
    v->monitor.pic[0].imr = 0xFD;                       /* HMI: or al,0FDh */
    CHECK(!dosvm_write(v, fx27_linear(true) + 0x100, code->b, code->n));
    uint32_t start = fx27_code(true) + 0x100, end = start + code->n - 1;
    cur.tf.eip = start; cur.tf.eax = 0; cur.tf.ecx = 0; cur.tf.edx = 0;
    dosvm_pit_sync(v);
    uint64_t us = v->pit.us;
    uint32_t rd = v->audio.mpu_diag.rd[1], retired = v->audio.mpu_diag.poll_reads;
    unsigned exits = 0, fast = 0;
    uint64_t cycles = 0;
    long long insn = 0;
    while (cur.tf.eip != end) {
        if (!d2_native(v)) continue;
        long long i0 = insn_count();
        uint64_t t0 = __builtin_ia32_rdtsc();
        fast += cost_step(v, 13, 0);
        cycles += __builtin_ia32_rdtsc() - t0;
        long long i1 = insn_count();
        insn = insn < 0 || i0 < 0 || i1 < 0 ? -1 : insn + (i1 - i0);
        exits++;
        CHECK(!left && v->info.state < DOSVM_STOPPING);
    }
    dosvm_pit_sync(v);
    CHECK(v->audio.mpu_diag.rd[1] - rd == reads);
    printf("mpupoll_bench case=%s reads=%u exits=%u trap_entry=%u retired_reads=%u host_insn=%lld host_tsc_cycles=%llu "
           "host_tsc_cycles_per_exit=%llu pit_us=%llu\n", name, reads, exits, fast,
           v->audio.mpu_diag.poll_reads - retired, insn, (unsigned long long)cycles,
           (unsigned long long)(cycles / exits), (unsigned long long)(v->pit.us - us));
    perf_switch(0); destroy(v, true); empty();
}
static void exit_mpupoll_bench(void)
{
    uint64_t rate = g_tsc_per_ms;
    cost_tsc = 1ull << 42; tsc_clock_hook = cost_clock; g_tsc_per_ms = 1130000;
    struct oplpoll_code exit_loop = {0}, delay = {0};
    oc(&exit_loop, 5, 0xBA, 0x31, 0x03, 0, 0); oc(&exit_loop, 5, 0xB9, 0xFF, 0xFF, 0x03, 0);
    unsigned l = exit_loop.n, j;
    oc(&exit_loop, 1, 0xEC); oc(&exit_loop, 2, 0x24, 0x80); j = exit_loop.n;
    d2_jcc_near(&exit_loop, 4, j + 6 + 2, true); oc_jcc(&exit_loop, 0xE2, l); oc(&exit_loop, 1, 0x90);
    oc(&delay, 5, 0xBA, 0x31, 0x03, 0, 0); oc(&delay, 5, 0xB9, 0xFF, 0xFF, 0, 0); l = delay.n;
    oc(&delay, 1, 0xEC); oc_jcc(&delay, 0xE2, l); oc(&delay, 1, 0x90);
    exit_mpupoll_case("pm_hmi_exit_loop", &exit_loop, false, 0x3FFFF);
    exit_mpupoll_case("pm_hmi_init_delay", &delay, true, 0xFFFF);
    tsc_clock_hook = 0; g_tsc_per_ms = rate;
}
/* fx-img25-a: identical physical pairs on the lean and entry routes.
 * Host time excludes ring transitions and real adapter latency. */
static void exit_duke3c4_bench(void)
{
    const unsigned n = 20000;
    uint64_t rate = g_tsc_per_ms;
    cost_tsc = 1ull << 42; tsc_clock_hook = cost_clock; g_tsc_per_ms = 1130000;
    for (unsigned mode = 0; mode < 3; mode++) {
        struct dosvm *v = duke3c4_vm(mode);
        dosvm_pit_init(v); perf_switch(v);
        for (unsigned p = 0; p < 2; p++) for (unsigned entry = 0; entry < 2; entry++) {
            unsigned fast0 = v->perf.fast_exits, lean0 = v->perf.lean_exits;
            struct cost_counts a = cost_now();
            uint64_t begin = exit_ns();
            for (unsigned i = 0; i < n; i++) {
                duke3c4_word(mode, p ? 0x3CE : 0x3C4, p ? 0x0304 : 0x0802);
                if (entry) CHECK(perfdos_fast(v, 0));
                else {
                    g_current = v->task; dosvm_perf_enter(); g_current = &caller;
                    step(v, 13, 0);
                }
                CHECK(!left && duke3c4_bytes == 2 && !v->fast_retired);
            }
            uint64_t ns = exit_ns() - begin;
            struct cost_counts b = cost_now();
            CHECK(v->perf.fast_exits - fast0 == entry * n && v->perf.lean_exits - lean0 == n);
            double raw = (double)(b.raw - a.raw) / n, ser = (double)(b.ser - a.ser) / n;
            double save = (double)(b.save - a.save) / n, crit = (double)(b.crit - a.crit) / n;
            /* Same weights as exit_cost_bench. Add the closing crit_end
             * on both routes and three generic trap accounting stamps. */
            double cycles = raw * 42 + ser * 302 + save * 30 + (crit + (entry ? 1 : 4)) * 42;
            printf("duke3c4_bench mode=%u port=%04x route=%s exits=%u fast=%u host_ns=%llu "
                   "raw=%.2f ser=%.2f save=%.2f crit=%.2f p3_primitive_us=%.3f\n",
                   mode, p ? 0x3CE : 0x3C4, entry ? "entry" : "lean", n,
                   v->perf.fast_exits - fast0, (unsigned long long)(ns / n), raw, ser, save, crit, cycles / 1130);
        }
        perf_switch(0); duke3c4_done(v);
    }
    tsc_clock_hook = 0; g_tsc_per_ms = rate;
}
/* fx-claude-exitcost: where the ordinary route's instructions go, step by
 * step (entry, lean decision, pre-dispatch checks, emulation, delivery,
 * settle/checkpoints, HLT loop, frame check/reports, IF-clear return, frame
 * restore), with the fast/lean routes of the same instruction for scale.
 * The lean route is refused by an idle poll record that matches no frame
 * (lean_before: v->idle.depth), the way a real obligation would. */
static const char *const probe_names[EXIT_PROBE_STEPS] = {
    "entry", "frame", "lean_decision", "pre_checks", "emulate", "deliver1_idle_poll",
    "settle_checkpoints", "hlt_loop", "prefault2", "exit_end", "restore",
    "d_services", "d_prefault", "d_flags_boundary", "d_kbd_net_mouse", "d_pic_delivery",
    "fs_checkpoint_frame_check", "sched_reports", "unused", "if_clear_sync", "vme_return"};
static void probe_case(struct dosvm *v, const char *name, const uint8_t *code, unsigned len, uint32_t address,
                       uint16_t dx, uint32_t ax, uint32_t err, bool ordinary, unsigned n)
{
    if (len) CHECK(!dosvm_write(v, address, code, len));
    uint32_t ip = in_pm() ? address : address - 0x30000u, flags = cur.tf.eflags, cs = cur.tf.cs;
    uint16_t sp = (uint16_t)cur.tf.user_esp;
    v->idle.depth = ordinary ? 1 : 0; v->idle.poll[0].cs = 0xFFFFFFFFu; v->idle.poll[0].pm = !in_pm();
    for (unsigned i = 0; i < 64; i++) {
        cur.tf.cs = cs; cur.tf.eip = ip; cur.tf.edx = dx; cur.tf.eax = ax; cur.tf.eflags = flags;
        cur.tf.user_esp = (cur.tf.user_esp & 0xFFFF0000u) | sp;
        cost_step(v, 13, err); CHECK(!left);
    }
    /* CIUKI_VM_EXIT_PROBE=old: the per-exit work before fx-claude-exitcost
     * (the redirection bitmap rebuilt and the periodic services run at
     * every exit), for the before/after columns. */
    bool old = !strcmp(getenv("CIUKI_VM_EXIT_PROBE"), "old");
    /* Whole-exit totals with the marks disabled (Codex review P2: the marks'
     * PMU/TSC reads must not be in the route comparison); the per-step
     * breakdown from a second, marked run of the same exits. */
    unsigned fast = 0, lean = v->perf.lean_exits;
    probe_on = false;
    long long i0 = insn_count(); uint64_t c0 = __builtin_ia32_rdtsc();
    for (unsigned i = 0; i < n; i++) {
        cur.tf.cs = cs; cur.tf.eip = ip; cur.tf.edx = dx; cur.tf.eax = ax; cur.tf.eflags = flags;
        cur.tf.user_esp = (cur.tf.user_esp & 0xFFFF0000u) | sp;
        if (old) { v->vme_map_valid = false; v->service_tick = 0; v->uart_tick = 0; }
        fast += cost_step(v, 13, err); CHECK(!left);
    }
    uint64_t c1 = __builtin_ia32_rdtsc(); long long i1 = insn_count();
    lean = v->perf.lean_exits - lean;
    memset(probe_insn, 0, sizeof(probe_insn)); memset(probe_cycles, 0, sizeof(probe_cycles));
    probe_exits = 0; probe_on = true;
    for (unsigned i = 0; i < n; i++) {
        cur.tf.cs = cs; cur.tf.eip = ip; cur.tf.edx = dx; cur.tf.eax = ax; cur.tf.eflags = flags;
        cur.tf.user_esp = (cur.tf.user_esp & 0xFFFF0000u) | sp;
        if (old) { v->vme_map_valid = false; v->service_tick = 0; v->uart_tick = 0; }
        cost_step(v, 13, err); CHECK(!left);
    }
    probe_on = false;
    printf("exit_probe case=%s route=%s exits=%u host_insn=%lld host_cycles=%llu", name,
           fast == n ? "entry" : lean == n ? "lean" : probe_exits == n ? "ordinary" : "mixed", n,
           (i1 - i0) / n, (unsigned long long)((c1 - c0) / n));
    if (probe_exits == n) for (unsigned s = 1; s < EXIT_PROBE_STEPS; s++)
        printf(" %s=%lld/%lld", probe_names[s], probe_insn[s] / n, probe_cycles[s] / n);
    printf("\n");
    v->idle.depth = 0;
    cur.tf.cs = cs;
}
static void exit_probe_bench(void)
{
    const unsigned n = 20000;
    uint64_t rate = g_tsc_per_ms;
    cost_tsc = 1ull << 42; tsc_clock_hook = cost_clock; g_tsc_per_ms = 1130000;
    g_cpu_vme = true; /* the T23: CR4.VME policy on every V86 return */
    struct dosvm *v = exit_vm(false);
    v->vme_allowed = true; v->monitor.vme = true;
    dosvm_pit_init(v); dosvm_opl_init(v);
    perf_switch(v);
    const uint8_t in_dx[] = {0xEC, 0x90}, out_dx16[] = {0xEF, 0x90}, pushf[] = {0x9C, 0x90}, cli[] = {0xFA, 0x90};
    const uint8_t pm_out16[] = {0x66, 0xEF, 0x90};
    cur.tf.user_ss = 0x2000; cur.tf.user_esp = 0x1000;
    probe_case(v, "rm_pushf", pushf, 2, 0x30000, 0, 0, 0, false, n);
    probe_case(v, "rm_cli_ordinary", cli, 2, 0x30010, 0, 0, 0, true, n);
    probe_case(v, "rm_cli_lean", cli, 2, 0x30020, 0, 0, 0, false, n);
    probe_case(v, "rm_opl_status_222_ordinary", in_dx, 2, 0x30030, 0x222, 0, 0, true, n);
    probe_case(v, "rm_opl_status_222_entry", in_dx, 2, 0x30040, 0x222, 0, 0, false, n);
    fast_planar(v);
    probe_case(v, "rm_vga_3c4_word_ordinary", out_dx16, 2, 0x30050, 0x3C4, 0x0202, 0, true, n);
    probe_case(v, "rm_vga_3c4_word_entry", out_dx16, 2, 0x30060, 0x3C4, 0x0202, 0, false, n);
    perf_switch(0); destroy(v, true); empty();
    v = exit_vm(true);
    dosvm_pit_init(v); dosvm_opl_init(v);
    perf_switch(v);
    v->monitor.vif = false; v->dpmi.if_armed = false; v->dpmi.return_steps = 0;
    v->dpmi.cli_settled = true; v->dpmi.cli_miss_tick = 0; if (g_ticks < 5000) g_ticks = 5000;
    probe_case(v, "pm_cli_ordinary", cli, 2, 0x30100, 0, 0, 0, true, n);
    probe_case(v, "pm_cli_entry", cli, 2, 0x30110, 0, 0, 0, false, n);
    probe_case(v, "pm_opl_status_220_ordinary", in_dx, 2, 0x30120, 0x220, 0, 0, true, n);
    probe_case(v, "pm_opl_status_220_entry", in_dx, 2, 0x30130, 0x220, 0, 0, false, n);
    fast_planar(v);
    probe_case(v, "pm_vga_3c4_word_ordinary", pm_out16, 3, 0x30140, 0x3C4, 0x0202, 0, true, n);
    probe_case(v, "pm_vga_3c4_word_entry", pm_out16, 3, 0x30150, 0x3C4, 0x0202, 0, false, n);
    const uint8_t pm31[] = {0xCD, 0x31, 0x90};
    probe_case(v, "pm_int31_version", pm31, 3, 0x30160, 0, 0x0400, 0x31u << 3 | 2, false, n);
    perf_switch(0); destroy(v, true); empty();
    tsc_clock_hook = 0; g_tsc_per_ms = rate; g_cpu_vme = false; arch_vme_install(0, false);
}
/* fx-duke3dperf round 2: Duke Nukem 3D's host timer exit as T23 boot 93
 * ran it (build/codex/boot93-duke3d-s2.log): a DOS/4GW client in
 * protected mode with IF set, the virtual PIT at the game's rate (IRQ 0
 * 7214 times per 5 s window, vm_perf_irqlat: 1443 Hz, divisor 827), a PM
 * IRQ 0 handler (INT 31h/0205h), and the PIT top half (dosvm_tick) having
 * interrupted the VM's own worker, so the exit's tail runs the clock turn
 * inline (fx-t34-dos; boot 93: 86.5 % of ticks, `[dosvm] clock` inline
 * 44620->96535, signalled 15056->23141). Each exit is one host tick later
 * (1.13 GHz fake TSC). The handler's EOI and IRET run between exits,
 * outside the measurement. Production code throughout; host instructions
 * per exit by probe step, with and without the inline clock turn. T23:
 * timer exits 82 us each (vm_perf_cost cause=timer 4159/339845 us),
 * phases entry 12.5 / dispatch 2.7 / handler 0 / tail 61.0 / return
 * 3.2 us (vm_perf_phase n=12). Returns the instructions per exit with the
 * clock turn. */
static long long duketimer_case(const char *name, bool clock, unsigned n)
{
    struct dosvm *v = dpmi_vm(true); v86_start(); enter(v, true);
    CHECK(in_pm());
    perf_switch(v);
    v->dpmi.cli_settled = true; v->dpmi.cli_miss_tick = 0; if (g_ticks < 5000) g_ticks = 5000;
    uint16_t code = (uint16_t)cur.tf.cs;
    cur.tf.ebx = 8; cur.tf.ecx = code; cur.tf.edx = 0x700; int31(v, 0x0205); CHECK(!cf());
    uint32_t control = 0x36; CHECK(!dosvm_io(v, 0x43, 1, true, &control));
    device_out(v, 0x40, 0x3B); device_out(v, 0x40, 0x03);   /* divisor 827: 1442.8 Hz */
    v->monitor.pic[0].imr &= (uint8_t)~1u;
    v->started = clock; v->ticks = g_ticks; /* dosvm_tick serves a started VM only */
    const struct v86_frame game = cur;
    uint64_t delivered = v->monitor.stats.delivered[0];
    long long total = 0, insn_sum = 0;
    unsigned measured = 0;
    memset(probe_insn, 0, sizeof(probe_insn)); memset(probe_cycles, 0, sizeof(probe_cycles)); probe_exits = 0;
    memset(deliver_insn, 0, sizeof(deliver_insn));
    /* Pass 0: whole-exit totals with the marks off (their PMU reads are not
     * in the figure); pass 1: the same exits marked, for the breakdown. */
    for (unsigned pass = 0; pass < 2; pass++) for (unsigned i = 0; i < 64 + n; i++) {
        cur = game; v->monitor.vif = true;
        cost_tsc += 1130000u; g_ticks++;
        if (clock) { struct task *was = g_current; g_current = v->task; dosvm_tick(); g_current = was; }
        bool count = i >= 64;
        probe_on = pass && count;
        long long a = insn_count();
        cost_step(v, 0x20, 0);
        long long b = insn_count();
        probe_on = false;
        CHECK(!left);
        if (count && !pass) { insn_sum += b - a; measured++; }
        if (in_pm() && cur.tf.eip == 0x700 && (uint16_t)cur.tf.cs == code) {
            cur.tf.eax = 0x20; static const uint8_t eoi[] = {0xE6, 0x20};
            exec(v, eoi, sizeof(eoi), 13, 0);
            pm_iret(v); at_stub(v, DPMI_PM_IRQRET);
        }
    }
    total = measured ? insn_sum / measured : -1;
    unsigned irqs = (unsigned)(v->monitor.stats.delivered[0] - delivered);
    printf("duketimer_bench case=%s exits=%u irq0=%u inline_turns=%u host_insn=%lld", name, measured, irqs,
           v->clock_inline_ticks, total);
    if (probe_exits == measured) for (unsigned s = 1; s < EXIT_PROBE_STEPS; s++)
        if (probe_insn[s]) printf(" %s=%lld", probe_names[s], probe_insn[s] / (long long)measured);
    printf("\n");
    static const char *const deliver_names[DELIVER_PROBE_STEPS] = {"start", "irq_resync", "irq_release",
        "return_resume", "armed_observe", "if_recovery", "flags_boundary", "pic_pending", "return_unstep",
        "enter_pm_handler_end", "isr_ack", "handler_live", "push_record", "frame_end", "hf_nested_seg", "hf_ptr", "hf_writes"};
    printf("duketimer_deliver case=%s", name);
    for (unsigned s = 1; s < DELIVER_PROBE_STEPS; s++)
        printf(" %s=%lld", deliver_names[s], measured ? deliver_insn[s] / (long long)measured : 0);
    printf("\n");
    CHECK(irqs >= 2 * n);       /* one IRQ 0 per exit at least: the game's rate is above the host tick */
    if (clock) CHECK(v->clock_inline_ticks >= 2 * n);
    v->started = false;
    perf_switch(0); destroy(v, true); empty();
    return total;
}
static void exit_duketimer_bench(void)
{
    const unsigned n = 4000;
    uint64_t rate = g_tsc_per_ms, ticks = g_ticks;
    cost_tsc = 1ull << 42; tsc_clock_hook = cost_clock; g_tsc_per_ms = 1130000;
    long long plain = duketimer_case("pm_irq0_delivery", false, n);
    long long inlined = duketimer_case("pm_irq0_delivery_clock_turn", true, n);
    if (plain > 0 && inlined > 0)
        printf("duketimer_bench clock_turn_insn=%lld t23_est_us_at_5.24ns=%.1f\n", inlined - plain, inlined * 5.24 / 1000);
    /* fx-duke3dperf round 2: 7563 before (three guarded copies for the PM
     * IRQ frame, a second PIT sync in the clock turn), 6675 after, x86-64
     * clang -O2. The bound sits between them. */
    if (inlined > 0) CHECK(inlined <= 7100);
    tsc_clock_hook = 0; g_tsc_per_ms = rate; g_ticks = ticks;
}
int main(void)
{
    const unsigned n=20000;
    ram = aligned_alloc(PAGE_SIZE, HOST_PAGES * PAGE_SIZE); CHECK(ram);
    memset(ram, 0, HOST_PAGES * PAGE_SIZE);
    init_slot_storage();
    if (getenv("CIUKI_VM_DPMICHAIN_BENCH")) { exit_dpmichain_bench(); free(ram); return 0; }
    if (getenv("CIUKI_VM_DUKE3C4_BENCH")) { exit_duke3c4_bench(); free(ram); return 0; }
    if (getenv("CIUKI_VM_EXIT_PROBE")) { exit_probe_bench(); free(ram); return 0; }
    if (getenv("CIUKI_VM_EMS_BENCH")) { exit_ems_bench(); free(ram); return 0; }
    if (getenv("CIUKI_VM_MPUPOLL_BENCH")) { exit_mpupoll_bench(); free(ram); return 0; }
    if (getenv("CIUKI_VM_DUKETIMER_BENCH")) { exit_duketimer_bench(); free(ram); return 0; }
    exit_cost_bench();
    exit_ems_bench();
    exit_dpmichain_bench();
    exit_duke3c4_bench();
    exit_oplwrite_bench();
    exit_mpupoll_bench();
    exit_duketimer_bench();
    exit_poll_bench();
    exit_time_bench();
    struct dosvm *v=exit_vm(false);
    struct v86_frame copied;
    uint64_t copy_start=exit_ns();
    for (unsigned i=0;i<n;i++) { cur.tf.eax=i; exit_copy(&copied,&cur); exit_copy(&cur,&copied); }
    CHECK(cur.tf.eax==n-1);
    exit_result("frame_save_restore_only",copy_start,n);
    uint8_t code[]={0xE6,0x43,0xE4,0x40,0x88,0xC4,0xE4,0x40,0x90};
    CHECK(!dosvm_write(v,0x30000,code,sizeof(code)));
    uint64_t start=exit_ns();
    for (unsigned i=0;i<n;i++) {
        cur.tf.eip=0; cur.tf.eax=0;
        step(v,13,0);
        if (cur.tf.eip==2) step(v,13,0);
        if (cur.tf.eip==4) { cur.tf.eax=(cur.tf.eax&~0xFF00u)|((cur.tf.eax&255)<<8); cur.tf.eip+=2; }
        if (cur.tf.eip==6) step(v,13,0);
        CHECK(cur.tf.eip==8 && !left);
    }
    exit_result("rm_pit_latch_two_reads",start,n);
    uint8_t pic[]={0xE6,0x20,0x90}; CHECK(!dosvm_write(v,0x30000,pic,sizeof(pic)));
    start=exit_ns();
    for (unsigned i=0;i<n;i++) { cur.tf.eip=0; cur.tf.eax=0x20; step(v,13,0); CHECK(!left); }
    exit_result("rm_pic_eoi_exit",start,n);
    start=exit_ns();
    for (unsigned i=0;i<n;i++) { uint32_t value=0x20; CHECK(!v86_io(&v->monitor,0x20,1,true,&value)); }
    exit_result("pic_dispatch_only",start,n);
    uint8_t intr[]={0xCD,0x1C,0x90}, iret=0xCF; uint16_t vec[]={0,0x50};
    CHECK(!dosvm_write(v,0x30000,intr,sizeof(intr)) && !dosvm_write(v,0x500,&iret,1) && !dosvm_write(v,0x70,vec,4));
    start=exit_ns();
    for (unsigned i=0;i<n;i++) { cur.tf.cs=0x3000; cur.tf.eip=0; step(v,13,0); step(v,13,0); CHECK(cur.tf.cs==0x3000 && cur.tf.eip==2 && !left); }
    exit_result("rm_int_iret_pair",start,n);
    start=exit_ns();
    for (unsigned i=0;i<n;i++) { struct v86_frame f=cur; CHECK(!v86_reflect(&v->monitor,&f,0x1C)); }
    exit_result("rm_reflection_only",start,n);
    start=exit_ns();
    for (unsigned i=0;i<n;i++) { struct v86_frame f=cur; v86_prepare_return(&v->monitor,&f); CHECK(f.tf.cs==cur.tf.cs); }
    exit_result("rm_resume_only",start,n);
    destroy(v,true); empty();
    v=exit_vm(true);
    uint8_t walk[515]; memset(walk,0x90,sizeof(walk)); walk[512]=0x9C; walk[513]=0x58; walk[514]=0xFA;
    CHECK(!dosvm_write(v,0x30000,walk,sizeof(walk)));
    struct dpmi_seg cs; CHECK(dpmi_seg(v,cur.tf.cs,&cs));
    v->dpmi.decode_valid=true; v->dpmi.decode_cs=cur.tf.cs; v->dpmi.decode_eip=0x30000;
    cur.tf.eip=0x30202;
    start=exit_ns();
    for (unsigned i=0;i<n/10;i++) {
        uint8_t pop=0; unsigned width=0;
        CHECK(flags_preceding(v,&cur,&cs,&pop,&width,false) && pop==0x58 && width==4);
    }
    exit_result("pm_flags_decode_only",start,n/10);
    for (unsigned armed=0;armed<2;armed++) {
        start=exit_ns();
        for (unsigned i=0;i<n/10;i++) {
            v->monitor.vif=true; v->dpmi.if_armed=false; v->dpmi.decode_valid=true;
            v->dpmi.decode_cs=cur.tf.cs; v->dpmi.decode_eip=0x30000;
            cur.tf.eip=0x30202; cur.tf.eax=armed ? V86_IF|2 : 0;
            step(v,13,0); CHECK(!left && v->dpmi.if_armed==!!armed);
        }
        exit_result(armed ? "pm_flags_proved_save_exit" : "pm_flags_no_image_exit",start,n/10);
    }
    destroy(v,true); empty();
    /* t23-dosperf: PM CLI/STI of a settled client (no seed demand), lean
     * against ordinary (the IPX-binding precondition only), TSC cycles per
     * exit; then Warcraft II's event-loop CLI (flags saved to a local:
     * PUSHFW; POP AX; MOV EDX,1; MOV [EBP-4],AX; MOV [EBP-0Ch],EDX; CLI),
     * a candidate that no proof can arm. */
    v=exit_vm(true);
    v->dpmi.cli_settled=true; v->dpmi.cli_miss_tick=0; if (g_ticks<5000) g_ticks=5000;
    static const uint8_t flags_code[]={0xFA,0xFB,0x90,
        0x66,0x9C,0x66,0x58,0xBA,0x01,0x00,0x00,0x00,0x66,0x89,0x45,0xFC,0x89,0x55,0xF4,0xFA,0x90};
    CHECK(!dosvm_write(v,0x30000,flags_code,sizeof(flags_code)));
    for (unsigned mode=0;mode<2;mode++) {
        v->network_attached=mode==1;
        uint64_t t0=__builtin_ia32_rdtsc();
        for (unsigned i=0;i<n;i++) {
            v->monitor.vif=true; cur.tf.eip=0x30000; step(v,13,0); CHECK(!left && !v->monitor.vif);
            step(v,13,0); CHECK(!left && v->monitor.vif && cur.tf.eip==0x30002);
        }
        printf("exit_bench case=%s iterations=%u avg_tsc_cycles=%llu\n", mode ? "pm_cli_sti_settled_ordinary" :
               "pm_cli_sti_settled_lean", 2*n, (unsigned long long)((__builtin_ia32_rdtsc()-t0)/(2*n)));
    }
    v->network_attached=false;
    unsigned missed=v->dpmi.cli.missed;
    uint64_t t0=__builtin_ia32_rdtsc();
    for (unsigned i=0;i<n;i++) {
        v->monitor.vif=true; cur.tf.eip=0x30013;
        cur.tf.eax=(cur.tf.eax&0xFFFF0000u)|(cur.tf.eflags&0x0CD5u)|V86_IF|2u;
        step(v,13,0); CHECK(!left && !v->monitor.vif && !v->dpmi.if_armed);
    }
    printf("exit_bench case=pm_cli_war2_event_loop iterations=%u avg_tsc_cycles=%llu missed=%u unprovable=%u\n", n,
           (unsigned long long)((__builtin_ia32_rdtsc()-t0)/n), v->dpmi.cli.missed-missed, T23_UNPROVABLE(v));
#ifndef T23_HEAD_BASELINE
    CHECK(v->dpmi.cli.missed==missed);
#endif
    destroy(v,true); empty();
    exit_mouse_bench();
    exit_vga_bench(false); exit_vga_bench(true);
    free(ram);
    return 0;
}
