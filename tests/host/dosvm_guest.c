/* f3-04 host runner: boots the real DOSBOOT.IMG in one DOS VM with the
 * production dosvm/v86/BIOS/XMS/EMS/DPMI code and libx86emu as the guest
 * CPU (dosvm_guest_cpu.c), types payload commands at the shell and reports
 * their verdict lines and the kernel DPMI host state. PMM, scheduler, VFS
 * transport and time are host fakes; one simulated millisecond per SLICE
 * guest instructions. Not QEMU or hardware evidence: a pre-QEMU check of
 * the payloads against the real kernel host paths.
 * Usage: dosvm_guest DOSBOOT.IMG [COMMAND NAME | fault:COMMAND NAME | gate:COMMAND NAME |
 *        keys:\VMVIDEO.COM VMVIDEO | shell:COMMAND - | shell:COMMAND launch]...
 * (shell:COMMAND launch: arms the DOS Box launch first and reports H61 LAUNCH,
 * the state behind "dosbox: program returned", after the prompt returns.)
 * (gate: the VM's DPMI flag cleared; the client must report FAIL 01 01.
 * keys: f3-02 window typing: set-1 make/break codes into the focused VM's
 * 8042 (dosvm_input_event), IRQ1 and the guest INT 9 to the shell blocked in
 * INT 16h AH=00h; VMVIDEO must stop at stage 1 with flags 3, then each Enter
 * through the 8042 advances one stage until the prompt returns.)
 * GUEST_TCG=1 models QEMU TCG: no data-segment limit checks and TCG's CPUID
 * signature and the production TF tracker selection.
 * GUEST_TRACKER=tf|breakpoint selects the production VM platform flag for
 * comparison on the architectural host CPU (including segmented #DB).
 * f3-06: GUEST_BUDGET=<instructions per command> for long workloads, e.g. the
 * base image of a local DOOM fixture (scripts/test/dos_fixtures.py; extract
 * CIUKIGAM.IMG with mcopy): GUEST_BUDGET=9000000000 dosvm_guest base.img
 * '\RUNREC.COM \DOOM DOOM.EXE -config CIUKI.CFG -nosound -timedemo demo1' RUNREC
 * ends with the timed line on the screen and RUNREC FAIL R01 T00 (exit 1).
 * With an rc: prefix and GUEST_EXPECT_TEXT='timed 1710 gametics in', the
 * runner goes on to the shell prompt and checks the verdict-time screen.
 * f3-10 menu:COMMAND NAME continues beyond video startup, checks IRQ0/DMA
 * progress, opens/navigates/closes DOOM's menu through the virtual 8042 and
 * compares the rendered title/menu frames. GUEST_MENU_SOUND=1 additionally
 * requires SB transfer/IRQ progress (leave unset for -nosound).
 * GUEST_IRQ0_RESTORE=<PM EIP> advances the PIT once at that armed POPF
 * #DB, before the production monitor restores virtual IF. This forces an
 * IRQ0 edge in the return-boundary window without changing guest bytes.
 * GUEST_UART_BAUD=38400 with GUEST_VERBOSE=1 advances device time during
 * monitor diagnostic output (8N1). This models the physical timer running
 * while the kernel polls the UART; the zero-time logger misses IRQ nesting.
 * war2vbe: GUEST_INT10_TRACE=1 prints the INT 10h calls the VM's BIOS serves;
 * GUEST_PLAY_KEYS=01@12000,... presses window keys during play:, whose end
 * prints the window picture (H61 PLAY FRAME, GUEST_PLAY_SHOT=<file.ppm>).
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kheap_limits.h>
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <setjmp.h>
#include <stdbool.h>
#include <time.h>
#include <unistd.h>
#undef _SC_PAGESIZE
#undef _SC_OPEN_MAX
#undef _SC_ARG_MAX
#undef _SC_THREAD_KEYS_MAX
#undef _SC_THREAD_STACK_MIN
#undef WIFEXITED
#undef WEXITSTATUS
#undef WIFSIGNALED
#undef WTERMSIG
#undef CLOCKS_PER_SEC
#include <ciuki/abi.h>
static void host_clock_tick(void);
#define CIUKI_CPU_H
uint64_t g_tsc_per_ms;
static bool guest_perf;
static uint64_t presenter_sample_max;
/* fx-27: the monitor's clock reads are counted by kind. On the T23 a
 * dosvm_perf_clock read is read_tsc_serialized (two CPUIDs and RDTSC) and a
 * dosvm_perf_task_clock read is cpu_path_clock (irq_save/RDTSC); here both
 * are a clock_gettime system call that costs far more than either. */
static uint64_t host_clock_calls;
/* fx-war2intro GUEST_SIM_CLOCK=1: the monitor's TSC is simulated time (ns):
 * whole simulated milliseconds plus the executed part of the current
 * instruction slice. The PIT oscillator follows wall time
 * (dosvm_pit_sync), the SB16 and the presenter follow simulated ticks, so
 * with the host thread clock the replay's IRQ 0 rate depended on this
 * host's speed (175-310 edges per simulated second at 200 Hz). Charged
 * monitor and off-CPU time advance simulated time too (t23_settle). */
static bool sim_clock;
static uint64_t sim_clock_ns(void);
static uint64_t read_tsc_serialized(void)
{
    if (!guest_perf) return 0;
    if (sim_clock) return sim_clock_ns();
    host_clock_calls++;
    struct timespec t;
    if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t)) abort();
    return (uint64_t)t.tv_sec * 1000000000u + (uint64_t)t.tv_nsec;
}
/* fx-doomwin: the exit boundary stamps (dosvm_perf_stamp) are RDTSC alone
 * on the T23; here the same host clock, counted apart. */
static uint64_t host_plain_calls;
#ifndef FX27_HEAD_BASELINE
static uint64_t read_tsc_unserialized(void)
{
    if (!guest_perf) return 0;
    if (sim_clock) return sim_clock_ns();
    host_plain_calls++;
    struct timespec t;
    if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t)) abort();
    return (uint64_t)t.tv_sec * 1000000000u + (uint64_t)t.tv_nsec;
}
#endif
#include <ciuki/kernel.h>
#include <ciuki/task.h>
#include <ciuki/input.h>
#include <ciuki/dosvm.h>
#include <ciuki/sha256.h>
#include "dosvm_guest.h"

#define CHECK(c) do { if (!(c)) { fprintf(stderr,"FAIL %d: %s\n",__LINE__,#c); exit(1); } } while (0)
#define KERNEL_VBASE 0xC0000000u
#define P2V(p) ((void *)(ram + (p)))
#define V2P(p) ((uint32_t)((uint8_t *)(p) - ram))
#define HOST_PAGES 32768u
#define SLICE 4000u
static unsigned guest_slice = SLICE;
static unsigned used_pages, unexpected;
#ifdef CIUKI_DOSVM_FILE_CPU
static unsigned h50_fail_pages;
#endif
static bool allocated[HOST_PAGES];
static uint8_t *ram;
static uint32_t cpu_cr3, cpu_flags = V86_IF, next_pfn = 4096, fake_cr2;
static uint32_t kpd[1024], kpd_phys;
static struct task caller;
struct task *g_current = &caller;
uint32_t g_task_count, g_user_mappings;
volatile uint64_t g_ticks;
volatile bool g_need_resched;
struct ciuki_boot_info g_boot;
static uint32_t read_cr3(void) { return cpu_cr3; }
static void write_cr3(uint32_t x) { cpu_cr3 = x; }
static uint32_t read_cr2(void) { return fake_cr2; }
static void cli(void) { cpu_flags = 0; }
static void sti(void) { cpu_flags = V86_IF; }
static uint64_t invlpg_calls;
static void invlpg(uint32_t va) { (void)va; invlpg_calls++; }
static double t23_trap_ns, t23_invlpg_ns, t23_trap_total_ns, t23_invlpg_total_ns;
/* fx-doswin3: calibration of the window's VGA port and aperture-fault
 * prices to the latest trial (GUEST_T23_VGA_SCALE, GUEST_T23_PF_SCALE). */
static double t23_vga_scale = 1.0, t23_pf_scale = 1.0;
static uint32_t *table_va(uint32_t p) { return P2V(p); }
static uint32_t irq_save(void) { uint32_t f = cpu_flags; cli(); return f; }
static void irq_restore(uint32_t f) { cpu_flags = f; }
static unsigned uart_baud, uart_fraction, uart_records;
static uint64_t uart_ms;
static void uart_delay(unsigned bytes)
{
    if (!uart_baud) return;
    CHECK(cpu_flags & V86_IF);
    /* 8N1: ten wire bits per byte; retain sub-millisecond fractions. */
    uint64_t wire = uart_fraction + (uint64_t)bytes * 10000;
    unsigned ms = wire / uart_baud;
    uart_fraction = wire % uart_baud;
    uart_records++;
    uart_ms += ms;
    g_ticks += ms;
    host_clock_tick();
}

void arch_ldt_load(const void *base, unsigned entries) { (void)base; (void)entries; }
bool g_cpu_vme; /* libx86emu is the no-VME CPU; never advertise native VME */
void arch_vme_install(const uint8_t *map, bool enabled) { (void)map; CHECK(!enabled); }
void arch_pvi_install(bool enabled) { CHECK(!enabled); }
/* Debug registers of the runner's CPU: DR0-DR3/DR7 as loaded by the VM,
 * data breakpoints checked by the CPU wrapper on every guest access. */
static uint32_t debug_addr[4], debug_dr7, debug_dr6;
void arch_debug_load(const uint32_t a[4], uint32_t dr7) { for (unsigned i = 0; i < 4; i++) debug_addr[i] = a[i]; debug_dr7 = dr7; }
uint32_t arch_debug_take(void) { uint32_t d = debug_dr6; debug_dr6 = 0; return d; }
static unsigned debug_watch(uint32_t lin, unsigned n, bool write)
{
    unsigned hits = 0;
    for (unsigned i = 0; i < 4; i++) {
        if (!(debug_dr7 & (1u << (i * 2)))) continue;
        unsigned rw = (debug_dr7 >> (16 + i * 4)) & 3, len = ((debug_dr7 >> (18 + i * 4)) & 3) + 1;
        if (rw == 0 || rw == 2 || (rw == 1 && !write)) continue;
        if (len == 3) len = 4;
        if (lin < debug_addr[i] + len && debug_addr[i] < lin + n) hits |= 1u << i;
    }
    return hits;
}
uint8_t arch_cpu_family(void) { return 6; }
#include "../../src/kernel/vm/dosvm_internal.h"
/* G5b: the DOS clipboard upcall resolves its client process and copies
 * through user memory; the guest-execution harness never posts a request. */
struct process *proc_find(uint32_t pid) { (void)pid; return NULL; }
int copy_from_user(void *dst, uint32_t src, uint32_t bytes) { (void)dst; (void)src; (void)bytes; return -EFAULT; }
int copy_to_user(uint32_t dst, const void *src, uint32_t bytes) { (void)dst; (void)src; (void)bytes; return -EFAULT; }
#include "dosvm_fullscreen_stubs.inc"
uint32_t pmm_alloc(void)
{
    for (unsigned n = 0; n < HOST_PAGES; n++) {
        unsigned p = next_pfn++;
        if (next_pfn >= HOST_PAGES) next_pfn = 4096;
        if (p >= 4096 && !allocated[p]) { allocated[p] = true; used_pages++; return p * PAGE_SIZE; }
    }
    return 0;
}
uint32_t pmm_alloc_contig(uint32_t pages)
{
#ifdef CIUKI_DOSVM_FILE_CPU
    if (h50_fail_pages && pages==h50_fail_pages) { h50_fail_pages=0; return 0; }
#endif
    for (unsigned first = 4096; first + pages <= HOST_PAGES; first++) {
        unsigned n = 0;
        while (n < pages && !allocated[first + n]) n++;
        if (n != pages) { first += n; continue; }
        for (n = 0; n < pages; n++) { allocated[first + n] = true; used_pages++; }
        return first * PAGE_SIZE;
    }
    return 0;
}
uint32_t pmm_alloc_zone(int zone) { (void)zone; return pmm_alloc(); }
uint32_t pmm_alloc_normal_run(uint32_t pages) { return pmm_alloc_contig(pages); }
void pmm_free(uint32_t p) { allocated[p / PAGE_SIZE] = false; used_pages--; }
uint32_t pmm_free_count(void) { return HOST_PAGES - 4096 - used_pages; }
uint32_t vmm_kernel_pd(void) { return kpd_phys; }
void panic(const char *fmt, ...) { fprintf(stderr, "panic: %s\n", fmt); abort(); }
/* f1-86: the periodic VM exit profile logs through klog_periodic; ignored here like klog. */
void klog_periodic(const char *fmt, ...) { (void)fmt; }
void klog_wire(const char *fmt, ...) { (void)fmt; } /* fx-accdos: wire-only periodic rows */
void klog(const char *fmt, ...)
{
    if (!strncmp(fmt, "[dpmi] fail ", 12) || !strncmp(fmt, "[dpmi] exception ", 17) ||
        !strncmp(fmt, "[dpmi] exit_in_irq ", 19) || !strncmp(fmt, "[dpmi] exit vm=", 15) || !strncmp(fmt, "[dpmi] resident ", 16)) { /* fx-dosvm-beta1 */
        va_list ap; va_start(ap, fmt); vprintf(fmt, ap); va_end(ap); putchar('\n');
        return;
    }
    if (!strncmp(fmt, "[dosvm] protected", 17)) { /* fx-bc-dos3: Protected records always print */
        va_list ap; va_start(ap, fmt); vprintf(fmt, ap); va_end(ap); putchar('\n');
        return;
    }
    if (getenv("GUEST_FILE_FAILURE_TRACE") && (!strncmp(fmt,"[dosvm] dos-fail ",17) || !strncmp(fmt,"[dosvm] ifs-fail ",17))) {
        va_list ap; va_start(ap,fmt); vprintf(fmt,ap); va_end(ap); putchar('\n');
    }
    if (!uart_baud) return;
    char line[256];
    va_list ap; va_start(ap, fmt); vsnprintf(line, sizeof(line), fmt, ap); va_end(ap);
    printf("  log %s\n", line);
    uart_delay((unsigned)strlen(line) + 2); /* CRLF */
}
void klog_diag(const char *fmt,...)
{
    if (!(g_boot.flags & CBI_F_DIAG_VERBOSE) || !uart_baud) return;
    char line[256];va_list ap;va_start(ap,fmt);
    vsnprintf(line,sizeof(line),fmt,ap);va_end(ap);klog("%s",line);
}

void *(kmalloc)(size_t n) { if (n > KHEAP_MAX_REQUEST) return 0; return malloc(n); }
void kfree(void *p) { free(p); }
#include "dosvm_aspace.inc"


static jmp_buf guest_return, idle_return;
static bool waiting_input;
static void (*sleep_hook)(void);
struct task *task_create_kernel(const char *name, void (*fn)(void *), void *arg, enum task_prio prio)
{
    (void)name; (void)fn; (void)arg; (void)prio;
    struct task *t = calloc(1, sizeof(*t));
    t->state = T_BLOCKED; t->kstack = malloc(KSTACK_SIZE); t->fpu_alloc = malloc(512); t->fpu_area = t->fpu_alloc;
    g_task_count++;
    return t;
}
void task_start(struct task *t) { t->state = T_READY; }
bool task_alive(const struct task *t) { return t->state < T_ZOMBIE; }
void task_kill(struct task *t, int reason) { t->state = T_ZOMBIE; t->exit_code = reason; }
void task_reap(struct task *t) { g_task_count--; free(t->kstack); free(t->fpu_alloc); free(t); }
void task_exit(int reason) { (void)reason; abort(); }
/* dosvm.c revokes a forwarded input boost at DOS focus transfer; no
 * native input forwarding exists in this runner. */
void task_input_withdraw(struct task *t) { (void)t; }
void schedule(void) { g_need_resched = false; }
void kpreempt_point(void) { if ((cpu_flags & V86_IF) && g_need_resched) schedule(); }
void crit_begin(void) { }
void crit_end(void) { }
void task_sleep_ms(uint32_t ms)
{
    g_ticks += ms;
    host_clock_tick();
    if (sleep_hook) sleep_hook();
}
void tss_set_kernel_stack(uint32_t sp) { (void)sp; }
void fpu_handle_nm(void) {}
gen_t gen_alloc(void) { static gen_t generation; return ++generation; }
bool gen_matches(gen_t a, gen_t b) { return a && a == b; }
uint64_t deadline_after_ms(uint32_t ms) { return g_ticks + ms; }
bool deadline_passed(uint64_t t) { return g_ticks - t < (1ull << 63); }
void kwait_init(struct kwait *q) { q->head = 0; }
void kwait_wake_all(struct kwait *q) { (void)q; }
void kwait_wake_ready(struct kwait *q) { (void)q; }
void kmutex_init(struct kmutex *m) { memset(m, 0, sizeof(*m)); }
void kmutex_lock(struct kmutex *m) { m->owner = g_current; }
void kmutex_unlock(struct kmutex *m) { m->owner = 0; }
bool kwait_wait_until(struct kwait *q, kwait_cond_fn fn, void *arg, uint64_t until)
{ (void)q; while (!fn(arg) && !deadline_passed(until)) task_sleep_ms(1); return fn(arg); }
bool input_read(struct input_event *e) { (void)e; return false; }
void v86_leave(uint32_t continuation) { (void)continuation; longjmp(guest_return, 1); }
void v86_enter(const struct v86_frame *initial, uint32_t *continuation) { (void)initial; (void)continuation; abort(); }

/* VFS transport: the real image read-only, a per-run scratch overlay file. */
static struct storage store = {.ready = true};
static FILE *disk_image, *cow, *sidecar;
static char cow_path[96];
static const char *disk_path;
static uint64_t pos[3];
struct storage *storage_get(void) { return &store; }
#ifdef CIUKI_DOSVM_FILE_CPU
#define vfs_table_init transport_vfs_table_init
#define vfs_table_destroy transport_vfs_table_destroy
#define vfs_stat transport_vfs_stat
#define vfs_open transport_vfs_open
#define vfs_close transport_vfs_close
#define vfs_delete transport_vfs_delete
#define vfs_seek transport_vfs_seek
#define vfs_read transport_vfs_read
#define vfs_write transport_vfs_write
#define vfs_commit transport_vfs_commit
#define vfs_handle_version transport_vfs_handle_version
#define vfs_handle_stat transport_vfs_handle_stat
#define vfs_version_pin(...) transport_vfs_version_pin(__VA_ARGS__)
#define vfs_version_unpin transport_vfs_version_unpin
#define vfs_mkdir transport_vfs_mkdir
#endif
int vfs_table_init(struct vfs *vfs, struct vfs_table *table, unsigned drive) { (void)vfs; (void)table; (void)drive; return 0; }
/* sec-k05: the VM-private scratch directory already exists in this transport. */
int vfs_mkdir(struct vfs_table *table, const char *path, uint8_t attr) { (void)table; (void)path; (void)attr; return -FS_EEXIST; }
#ifndef CIUKI_DOSVM_FILE_CPU
/* Internal VMs only: the identity adapter's host-view gate is never used. */
void vfs_lock(struct vfs *v, uint32_t mask) { (void)v; (void)mask; abort(); }
void vfs_unlock(struct vfs *v) { (void)v; abort(); }
#endif
void vfs_table_destroy(struct vfs_table *table) { (void)table; }
int vfs_handle_stat(struct vfs_table *table,int h,struct fat_entry *entry,uint64_t *pos)
{ (void)table;(void)h;(void)entry;(void)pos;return -FS_EOPNOTSUPP; }
/* The image's real size: a cut base (the bundled games disk, owner decision
 * 2026-10-12) must be read through dosvm_disk.c's zero fill, never past its end. */
static uint64_t disk_bytes;
int vfs_stat(struct vfs_table *table, const char *path, struct fat_entry *entry)
{ (void)table; (void)path; memset(entry, 0, sizeof(*entry)); entry->size = (uint32_t)disk_bytes; return 0; }
int vfs_open(struct vfs_table *table, const char *path, unsigned access, enum vfs_share share, uint8_t attr)
{
    (void)table; (void)access; (void)share; (void)attr;
    if (strstr(path, ".IMG")) return 0; /* the explicit host fixture, never a runtime selector */
    size_t length = strlen(path);
    if (length > 4 && !strcmp(path + length - 4, ".SHA")) {
        /* f3-61: kernel=freedos-1.3/unified sidecar, next to the host image. */
        char host[512]; size_t n = strlen(disk_path);
        CHECK(n > 4 && n < sizeof(host) && !strcmp(disk_path + n - 4, ".IMG"));
        memcpy(host, disk_path, n - 4); memcpy(host + n - 4, ".SHA", 5);
        CHECK(!sidecar); sidecar = fopen(host, "rb"); CHECK(sidecar);
        pos[2] = 0;
        return 2;
    }
    snprintf(cow_path, sizeof(cow_path), "build/host/dosvm-guest-XXXXXX");
    int fd = mkstemp(cow_path); CHECK(fd >= 0); cow = fdopen(fd, "w+b"); CHECK(cow);
    return 1;
}
int vfs_close(struct vfs_table *table, int handle)
{ (void)table; if (handle == 2 && sidecar) { fclose(sidecar); sidecar = 0; } return 0; }
int vfs_delete(struct vfs_table *table, const char *path)
{ (void)table; (void)path; if (cow) { fclose(cow); unlink(cow_path); cow = 0; } return 0; }
int vfs_seek(struct vfs_table *table, int handle, int64_t offset, enum vfs_whence whence, uint64_t *position)
{ (void)table; (void)whence; pos[handle] = (uint64_t)offset; *position = (uint64_t)offset; return 0; }
int vfs_read(struct vfs_table *table, int handle, void *data, size_t bytes, size_t *done)
{
    (void)table;
    if (handle == 2) { *done = fread(data, 1, bytes, sidecar); pos[2] += *done; return 0; }
    FILE *f = handle ? cow : disk_image;
    CHECK(handle || pos[0] + bytes <= disk_bytes);
    CHECK(fseek(f, (long)pos[handle], SEEK_SET) == 0);
    size_t n = fread(data, 1, bytes, f);
    if (n < bytes) memset((uint8_t *)data + n, 0, bytes - n);
    *done = bytes;
    pos[handle] += bytes;   /* sequential readers (base hash) seek once */
    return 0;
}
int vfs_write(struct vfs_table *table, int handle, const void *data, size_t bytes, size_t *done)
{ (void)table; CHECK(handle == 1 && fseek(cow, (long)pos[1], SEEK_SET) == 0); *done = fwrite(data, 1, bytes, cow); pos[1] += *done; return 0; }
int vfs_commit(struct vfs_table *table, int handle) { (void)table; (void)handle; return 0; }
/* f3-51c: no content version; a game/kernel base would be hashed each launch. */
int vfs_handle_version(struct vfs_table *table, int handle, struct vfs_file_version *out)
{ (void)table; (void)handle; (void)out; return -FS_EOPNOTSUPP; }

int vfs_version_pin(struct vfs_table *t,int h,const struct vfs_file_version *v,struct vfs_version_pin *pin)
{ (void)t; (void)h; (void)v; *pin=(struct vfs_version_pin){0}; return -FS_EOPNOTSUPP; }
void vfs_version_unpin(struct vfs_version_pin *pin) { *pin=(struct vfs_version_pin){0}; }

static struct dosvm *gv;
static int hexv(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; }
void rec_emit(const char *probe, const char *event, const char *fmt, ...)
{
    char extra[256];
    va_list ap; va_start(ap, fmt); vsnprintf(extra, sizeof(extra), fmt, ap); va_end(ap);
    const char *data = strstr(extra, " data=");
    if (strstr(extra, "group=guest") && data) {
        char text[100]; unsigned k = 0;
        for (const char *p = data + 6; p[0] && p[1] && k + 1 < sizeof(text); p += 2) text[k++] = (char)(hexv(p[0]) * 16 + hexv(p[1]));
        text[k] = 0;
        printf("  guest: %s\n", text);
#ifdef CIUKI_DOSVM_FILE_CPU
        /* Transport adapter for the unchanged, hash-pinned f3-48 COM format. */
        if (gv && !strncmp(gv->verdict_name,"D48",3) && !strncmp(text,gv->verdict_name,6) && text[6]==' ') {
            bool pass=!strcmp(text+7,"PASS 0000");
            bool fail=!strncmp(text+7,"FAIL ",5) && strlen(text+7)==9;
            if (pass || fail) { gv->info.verdict_done=true; gv->info.verdict_pass=pass;
                if (fail) memcpy(gv->info.verdict_detail,text+12,5); }
        }
#endif
        return;
    }
    printf("  record %s %s %s\n", probe, event, extra);
}
bool rec_active(void) { return true; } /* host replay owns its record scope */
void rec_diag_disk_bootlog(const char *probe, const char *fmt, ...)
{
    if (!guest_perf) return;
    char extra[240]; va_list ap; va_start(ap, fmt);
    int n = vsnprintf(extra, sizeof(extra), fmt, ap); va_end(ap);
    CHECK(n >= 0 && n < (int)sizeof(extra));
    printf("  perf %s %s\n", probe, extra);
}
void rec_diag(const char *probe, const char *fmt, ...)
{
    if (!(g_boot.flags & CBI_F_VERBOSE)) return;
    CHECK(cpu_flags & V86_IF);
    char extra[240]; va_list ap; va_start(ap,fmt);
    int n=vsnprintf(extra,sizeof(extra),fmt,ap); va_end(ap);
    CHECK(n>=0 && n<(int)sizeof(extra));
    rec_emit(probe,"DATA","%s",extra);
    char wire[512];
    n = snprintf(wire, sizeof(wire), "CIUKI_TEST v=1 run=00000000 seq=000000 probe=%s event=DATA %s\r\n", probe, extra);
    CHECK(n > 0 && n < (int)sizeof(wire));
    uart_delay((unsigned)n);
}
#include "../../src/kernel/vm/dosvm_pic.c"
#include "../../src/kernel/vm/v86.c"
#include "dosvm_work.inc"
/* This runner opens explicit fixture images, without a managed games volume. */
int dosvm_game_program(unsigned game, bool remove, uint32_t *size)
{
    (void)game; (void)remove; (void)size;
    return -ENOSYS;
}
#include "../../src/kernel/vm/dosvm.c"
/* This CPU/storage harness admits no LAN port or network-enabled launch.
 * The real network adapters run in tests/host/vm/lifecycle_test.c instead. */
void dosvm_network_service(struct dosvm *v, uint64_t now) { (void)v; (void)now; }
int dosvm_network_dispatch(struct dosvm *v, struct v86_frame *f) { (void)v; (void)f; return 0; }
int dosvm_network_interrupt(struct dosvm *v, struct v86_frame *f, uint8_t vector)
{ (void)v; (void)f; (void)vector; return -ENOSYS; }
int dosvm_network_detach(struct dosvm *v) { (void)v; return 0; }
void dosvm_network_process_exit(struct dosvm *v, uint16_t psp) { (void)v; (void)psp; }
#ifndef CIUKI_DOSVM_FILE_CPU
#include "dosvm_request_context.inc"
void fs_service(void) { }
#endif
/* Explicit guest fixtures have no native persistent title store. */
#include "dos/save_store_absent.inc"
int dos_save_store_open(struct dos_save_file *f,struct dos_save *s,const struct dos_save_identity *id,
                        const char *root,char path[DOS_SAVE_PATH],unsigned *archived)
{
    (void)s; *archived=0; f->fd=-1; f->absent=true;
    snprintf(path,DOS_SAVE_PATH,"%s\\G%uK%u%s.COW",root,id->game,id->kernel,id->base);
    return -FS_EROFS;
}
#include "../../src/kernel/vm/dos_save.c"
#include "../../src/kernel/vm/dosvm_disk.c"
/* sec-k05 identity adapter on the same transport as the VM's disk table. */
#include "../../src/kernel/vm/dos_identity.c"
#ifdef CIUKI_DOSVM_FILE_CPU
#undef vfs_table_init
#undef vfs_table_destroy
#undef vfs_stat
#undef vfs_open
#undef vfs_close
#undef vfs_delete
#undef vfs_seek
#undef vfs_read
#undef vfs_write
#undef vfs_commit
#undef vfs_handle_version
#undef vfs_handle_stat
#undef vfs_version_pin
#undef vfs_version_unpin
#undef vfs_mkdir
#endif

/* GUEST_INT10_TRACE=1: every INT 10h the VM's BIOS serves (the end of the
 * guest's own INT 10h chain, V86 or reflected from a DPMI client) as one
 * line with its input and output registers; teletype/cursor/scroll calls
 * are left out, VBE 4F00h/4F01h also print the start of the returned
 * block. Observation only (the war2vbe VESA trace, 2026-10-25). */
static int guest_int10_traced(struct dosvm *v, struct v86_frame *f);
static int guest_int33_traced(struct dosvm *v, struct v86_frame *f);
#define dosvm_vga_bios guest_int10_traced
#define dosvm_mouse_bios guest_int33_traced
#include "../../src/kernel/vm/dosvm_bios.c"
#undef dosvm_vga_bios
#undef dosvm_mouse_bios
#include "../../src/kernel/vm/dosvm_floppy.c"
#include "../../src/kernel/vm/floppy_model.c"
#include "../../src/kernel/drivers/floppy_media.c"
#include "../../src/kernel/vm/dosvm_pit.c"
#include "../../src/kernel/vm/dosvm_kbd.c"
#include "../../src/kernel/vm/dosvm_mouse.c"
static int guest_int33_traced(struct dosvm *v, struct v86_frame *f)
{
    static unsigned count[256];
    unsigned ax=(uint16_t)f->tf.eax, cx=(uint16_t)f->tf.ecx, dx=(uint16_t)f->tf.edx, es=(uint16_t)f->es;
    int e=dosvm_mouse_bios(v,f);
    if (getenv("GUEST_INT33_TRACE") && (ax>=256 || count[ax]++<32 ||
        (ax==0xB && ((uint16_t)f->tf.ecx || (uint16_t)f->tf.edx)) ||
        (ax==3 && ((uint16_t)f->tf.ebx&7))))
        printf("I33 ax=%04x cx=%04x es:dx=%04x:%04x -> e=%d ax=%04x bx=%04x cx=%04x dx=%04x mask=%x ms=%llu\n",
               ax,cx,es,dx,e,(uint16_t)f->tf.eax,(uint16_t)f->tf.ebx,(uint16_t)f->tf.ecx,
               (uint16_t)f->tf.edx,v->mouse.mask,(unsigned long long)g_ticks);
    return e;
}
#include "dosvm_uart_seams.inc"
#include "../../src/kernel/vm/uart16550.c"
#include "../../src/kernel/vm/dosvm_uart.c"
#include "../../src/kernel/vm/dosvm_xms.c"
#include "../../src/kernel/vm/dosvm_pool.c"
#include "../../src/kernel/vm/dosvm_umb.c"
#include "../../src/kernel/vm/dosvm_ems.c"
/* f3-02 VGA adapter and f3-05 audio devices, created with every VM since
 * the F3 merge; the VGA models and presenter link as separate units, as in
 * the kernel (scripts/test/host_kernel_tests.sh). */
#include "dosvm_font.inc"
#include "../../src/kernel/vm/dosvm_vga.c"
#include "../../src/kernel/vm/dosvm_vga_vbe.c"
static int guest_int10_traced(struct dosvm *v, struct v86_frame *f)
{
    static int on = -1;
    static unsigned long count;
    if (on < 0) on = getenv("GUEST_INT10_TRACE") != 0;
    unsigned ax = (uint16_t)f->tf.eax, bx = (uint16_t)f->tf.ebx, cx = (uint16_t)f->tf.ecx, dx = (uint16_t)f->tf.edx;
    unsigned es = (uint16_t)f->es, di = (uint16_t)f->tf.edi, ah = ax >> 8;
    int e = dosvm_vga_bios(v, f);
    if (!on || ah == 2 || ah == 3 || ah == 6 || ah == 7 || ah == 8 || ah == 9 || ah == 0x0A || ah == 0x0E || ah == 0x13)
        return e;
    printf("I10 n=%lu ax=%04x bx=%04x cx=%04x dx=%04x es:di=%04x:%04x -> e=%d ax=%04x bx=%04x cx=%04x dx=%04x vbe=%x ms=%llu\n",
           ++count, ax, bx, cx, dx, es, di, e, (uint16_t)f->tf.eax, (uint16_t)f->tf.ebx, (uint16_t)f->tf.ecx,
           (uint16_t)f->tf.edx, v->vbe_mode, (unsigned long long)g_ticks);
    if (!e && (ax == 0x4F00 || ax == 0x4F01) && (uint16_t)f->tf.eax == 0x004F) {
        uint8_t block[64];
        if (!dosvm_read(v, ((uint32_t)es << 4) + di, block, sizeof(block))) {
            printf("I10   block");
            for (unsigned i = 0; i < sizeof(block); i++) printf(" %02x", block[i]);
            printf("\n");
        }
    }
    return e;
}
/* fx-redsd: GUEST_INT10_TRACE=1 also records the VBE 4F0Ah window entry.
 * Since fx-dosvesa2 (950b20e82) the entry far-calls the host stub
 * DPMI_PM_VBE_WINDOW instead of INT 10h AX=4F05h, so its bank switches no
 * longer pass guest_int10_traced: one "V0A window" line each, the entry's
 * input BX/DX and its AX result. Observation only. */
static int guest_vbe_pm_window_traced(struct dosvm *v, struct v86_frame *f)
{
    static int on = -1;
    static unsigned long count;
    if (on < 0) on = getenv("GUEST_INT10_TRACE") != 0;
    unsigned bx = (uint16_t)f->tf.ebx, dx = (uint16_t)f->tf.edx;
    int e = dosvm_vbe_pm_window(v, f);
    if (on)
        printf("V0A window n=%lu bx=%04x dx=%04x -> e=%d ax=%04x vbe=%x ms=%llu\n", ++count, bx, dx, e,
               (uint16_t)f->tf.eax, v->vbe_mode, (unsigned long long)g_ticks);
    return e;
}
#define dosvm_vbe_pm_window guest_vbe_pm_window_traced
#include "../../src/kernel/vm/dosvm_dma.c"
#include "../../src/kernel/vm/dosvm_opl.c"
#include "../../src/kernel/vm/dosvm_sb16.c"
#include "../../src/kernel/vm/dpmi_desc.c"
#include "../../src/kernel/vm/dpmi_switch.c"
#include "../../src/kernel/vm/dpmi_dispatch.c"
#include "../../src/kernel/vm/dpmi_dos.c"
#include "../../src/kernel/vm/dpmi.c"
#undef dosvm_vbe_pm_window
#ifdef CIUKI_DOSVM_FILE_CPU
#include "../../src/kernel/vm/dos_file_vm.c"
#endif
static unsigned guest_kernel;   /* f3-61: 0 CiukiDOS, 1 freedos-1.3, 2 unified */
#ifdef CIUKI_DOSVM_FILE_CPU
static void unified_report(const char *when)
{
    const struct unified_runtime *u=(const struct unified_runtime *)gv->unified;
    if (!u) { printf("H61 IFS %s kernel=%u bound=0 active=0\n",when,guest_kernel); return; }
    const struct dfv2_ifs_stats *t=&u->ifs.stats;
    printf("H61 IFS %s kernel=%u bound=1 active=%u owned=%x requests=%u owned_requests=%u chained=%u failed=%u critical=%u "
           "retries=%u expired=%u forged=%u opens=%u closes=%u reads=%u writes=%u finds=%u read_bytes=%llu written_bytes=%llu "
           "held=%u refusals=%u why=%s\n",when,guest_kernel,u->ifs.active,u->ifs.owned,t->requests,t->owned,t->chained,t->failed,
           t->critical,t->retries,t->expired,t->forged,t->opens,t->closes,t->reads,t->writes,t->finds,
           (unsigned long long)t->read_bytes,(unsigned long long)t->written_bytes,dfv2_ifs_held(&u->ifs),t->refusals,
           u->ifs.why ? u->ifs.why : "-");
    /* f3-61c: the first failed requests, as the vm-game probe records them. */
    for (unsigned i=0;i<t->failed && i<DFV2_IFS_FAILURES;i++)
        printf("H61 IFS %s failed n=%u fn=%04x error=%u name=%s\n",when,i+1,u->ifs.failure[i].fn,u->ifs.failure[i].error,
               u->ifs.failure[i].name[0] ? u->ifs.failure[i].name : "-");
}
#else
static void unified_report(const char *when) { (void)when; }
#endif

/* ---- guest CPU glue ---- */
static struct dosvm *gv;
/* Abandon an empty BIOS keyboard wait or cooperative DOS input idle call.
 * The fake CPU retains the pre-trap frame and retries that same INT when
 * typing resumes. f3-17's COMMAND prompt yields via INT 28h before INT 16h;
 * treating only F000:0160 as idle would spin through its whole test budget.
 * This is a host transport shortcut, never a change to guest instructions. */
/* fx-pmwvesa: what /Programs/dosbox reads with CIUKI_DOSVM_STATUS on every
 * turn of its loop while the VM sleeps (dosvm_client.c status_flags):
 * PROGRAM_RETURNED and SHELL_READY together end an armed command, and a
 * "close on exit" window closes. One record per EXEC return whose shell was
 * then seen ready, with the wait the VM slept in. This hook runs once per
 * simulated millisecond of every monitor wait. */
static unsigned gate_records;
static uint64_t gate_returned_tick;
/* fx-batchpause: the same facts at the wait the runner is about to answer
 * (batch: below), sampled while the VM still sleeps in it. */
static struct { bool returned, ready, idle; } wait_seen;
/* fx-instexit: SHELL_READY as the DOS Box's STATUS reads it during the last
 * monitor wait (the typist's gate before each line of a waited command). */
static bool session_ready_seen;
/* The typist's gate (apps/dosbox/dosbox.c autorun_step): after a line's Enter
 * the DOS Box waits for SHELL_READY, then (before a waited or shortcut
 * program's command) reads the guest's current directory and cancels the
 * launch when it is not the requested one. The first SHELL_READY seen after a
 * typed line, with the directory DOS had then and the wait the VM slept in. */
static struct { bool armed, seen; uint64_t tick; int error; char directory[68]; uint16_t cs, ip; uint8_t op[2]; } typist;
static void gate_observe(void)
{
    if (gv) session_ready_seen = dosvm_shell_ready(gv);
    if (gv && typist.armed && !typist.seen && session_ready_seen) {
        uint32_t page = 0, at = gv->frame.tf.eip;
        typist.seen = true; typist.tick = g_ticks;
        typist.error = dosvm_file_session(gv, typist.directory, sizeof(typist.directory), &page);
        typist.cs = (uint16_t)gv->frame.tf.cs; typist.ip = (uint16_t)at;
        typist.op[0] = typist.op[1] = 0;
        if (at >= 2) (void)dosvm_read(gv, (gv->frame.tf.cs << 4) + at - 2, typist.op, sizeof(typist.op));
    }
    /* fx-batchpause: an armed command, not only an armed EXEC: a batch file
     * that runs no program ends without one (dosvm_shell_state). */
    if (!gv || !gv->launch_armed || !dosvm_program_returned(gv) || !dosvm_shell_ready(gv)) return;
    if (gate_records && gate_returned_tick == gv->launch_returned_tick) return;
    gate_returned_tick = gv->launch_returned_tick;
    uint8_t op[2] = {0};
    uint32_t ip = gv->frame.tf.eip;
    if (ip >= 2) (void)dosvm_read(gv, (gv->frame.tf.cs << 4) + ip - 2, op, sizeof(op));
    printf("H61 GATE n=%u tick=%llu returned_tick=%llu at=%04x:%04x op=%02x%02x idle28=%u idle16=%u idle2f=%u idlehlt=%u\n",
           ++gate_records, (unsigned long long)g_ticks, (unsigned long long)gv->launch_returned_tick,
           (unsigned)(gv->frame.tf.cs & 0xFFFF), (unsigned)(ip & 0xFFFF), op[0], op[1],
           gv->idle.count[DOSVM_IDLE_28], gv->idle.count[DOSVM_IDLE_16], gv->idle.count[DOSVM_IDLE_2F],
           gv->idle.count[DOSVM_IDLE_HLT]);
    fflush(stdout);
}
static void input_hook(void)
{
    gate_observe();
    if (!gv || gv->frame_pm || gv->key_count || dosvm_kbd_irq_ready(gv)) return;
    uint8_t op[2] = {0};
    uint32_t ip = gv->frame.tf.eip;
    bool cooperative = gv->idle.sleeping && ip >= 2 &&
        !dosvm_read(gv, (gv->frame.tf.cs << 4) + ip - 2, op, sizeof(op)) && op[0] == 0xCD &&
        (op[1] == 0x28 || (op[1] == 0x2F && (uint16_t)gv->frame.tf.eax == 0x1680));
#ifdef CIUKI_DOSVM_FILE_CPU
    /* A probe's 1680h yield is not the command interpreter waiting for input. */
    if (cooperative && !strncmp(gv->verdict_name,"D48",3) && !gv->info.verdict_done) return;
#endif
    if (cooperative || (gv->frame.tf.cs == 0xF000 && ip == 0x16 * 16 + 2)) {
        wait_seen.returned = dosvm_program_returned(gv); wait_seen.ready = dosvm_shell_ready(gv);
        wait_seen.idle = dosvm_shell_idle(gv);
        gv->info.state = DOSVM_RUNNABLE;
        gv->idle.sleeping = false; gv->idle.last_tick = g_ticks;
        waiting_input = true;
        longjmp(idle_return, 1);
    }
}
static struct v86_frame cpu;
static uint64_t instructions, traps;
static struct v86_frame last_cli;
static uint16_t last_cli_seed_cs;
static uint32_t last_cli_seed_ip;
static unsigned last_cli_depth;
/* Optional startup cost replay, usable with both pre-f3-14 and current VM
 * sources. Classify the trapped bytes, never execute or patch guest code. */
static uint64_t replay_cost[14], replay_ns[14];
/* fx-16 GUEST_T23=1 (with GUEST_PERF=1): the T23 time model of trial
 * e831e685. Every monitor exit costs wall time: this host's measured
 * monitor time of that exit (production trap_cycles) times the ratio of the
 * T23's average for its cause (BOOT.LOG vm_perf_cost, banks n=7 and n=8,
 * DOOM full screen) to this host's HEAD average for the same cause in the
 * same replay window (fx-16 report, calibration table). An exit made
 * cheaper on the host is cheaper on the model T23 by the same factor. Monitor
 * time and the trial's off-CPU time (vm-clock 40 us each ms, refill/device
 * work 1.2 ms each 10 ms, a 7 ms desktop stretch each 100 ms: about 23 %,
 * the trial measured 30 % off-CPU) consume the instruction clock; PIT ticks
 * inside them are sampled as monitor time (VM current, no trap) or as
 * descheduled time (another task current). Not hardware evidence. */
static bool t23_model;
/* GUEST_T23_FULLSCREEN=1: the full-screen DOS VM owns the physical VGA
 * ports and aperture (arch_vga_io, map_aperture): its VGA cycles are not
 * monitor exits on the T23; the runner still emulates them, charged 1 us. */
static bool t23_fullscreen;
static uint64_t t23_monitor, t23_off;       /* owed time, instruction units */
static double t23_off_total_ns;             /* fx-doswin3: all off-CPU time charged */
static uint64_t t23_charged_ns[DOSVM_COST_COUNT], t23_exits[DOSVM_COST_COUNT];
static double t23_ratio(unsigned cause)
{
    /* T23 us/exit (n=7+8) / host HEAD us/exit (shooting window). */
    switch (cause) {
    case DOSVM_COST_IO: return 21.6 / 0.79;
    case DOSVM_COST_PIT_PIC: return 19.2 / 0.79;
    case DOSVM_COST_PM_FLAGS: return 56.6 / 3.04;
    case DOSVM_COST_DB: return 37.4 / 0.83;
    case DOSVM_COST_TIMER: return 60.7 / 4.84;
    case DOSVM_COST_VGA_IO: return 19.7 / 1.86;
    default: return 21.6 / 0.79;           /* the I/O exit ratio */
    }
}
/* fx-27 GUEST_T23_MODEL=fx27, a two-point model. The fx-16 ratio scales
 * the host's whole measured exit time; on this host most of that time is
 * the monitor's own clock_gettime calls (about 0.43 us each, three per VGA
 * exit) and the rest varies with this host's cache state, which the lean
 * path itself changes (fewer exits keep the full path's code warm here).
 * So: an ordinary exit of a fixed-length path (port I/O, CLI/STI, #DB,
 * timer, V86 flag/IRET) costs exactly the T23's measured average for its
 * cause, whatever the host saw; an exit of variable work (DOS/BIOS/DPMI
 * services, mode switches, aperture faults) keeps the fx-16 scaling. A lean
 * exit costs the T23 average of its cause scaled by its host code time
 * (clock calls removed) over the HEAD code time of that cause, plus the
 * T23 cost of its own clock reads. Agner Fog's instruction tables give
 * CPUID about 130 and RDTSC about 42 clocks (Pentium M, the T23's P6
 * lineage): read_tsc_serialized (CPUID, RDTSC, CPUID) is about 300 cycles
 * = 265 ns at 1.13 GHz; cpu_path_clock (RDTSC plus the irq_save/restore
 * section stamps) about 150 ns. Host-specific HEAD code times (this
 * workstation, HEAD 6b0a5481 sources, DOOM shooting replay, t23x_calibration
 * lines): vga_io 589 ns, pit_pic 375 ns, io 349 ns. */
static bool t23_fx27;
/* fx-doomfs2: fixed hot-exit costs from 5bb73dba DOOM n=8, rather than
 * scaling noisy host timings. Non-display port/flags traps also see the
 * real fullscreen flag; the fake VGA transport still uses its model. */
static bool t23_doomfs2;
static double host_clock_ns;
#define T23_SERIALIZED_NS 265.0
#define T23_PATH_NS 150.0
static uint64_t t23x_code_ns[DOSVM_COST_COUNT], t23x_ser[DOSVM_COST_COUNT], t23x_path[DOSVM_COST_COUNT];
/* fx-27: the same split for exits retired on the lean path. */
static uint64_t t23x_lean_ns[DOSVM_COST_COUNT], t23x_lean_exits[DOSVM_COST_COUNT], t23x_lean_charged[DOSVM_COST_COUNT];
static bool t23x_lean_exit;
/* fx-doomwin: exits retired by dosvm_trap_fast (a subset of the lean ones),
 * and their host code time apart from the lean path's for the same cause. */
static bool t23x_fast_exit;
static uint64_t t23x_fast_ns[DOSVM_COST_COUNT], t23x_fast_exits[DOSVM_COST_COUNT];
/* T23 price of a plain RDTSC (dosvm_perf_stamp): about 42 clocks on the P6
 * line (Agner Fog's instruction tables), 37 ns at 1.13 GHz. */
#define T23_PLAIN_NS 37.0
/* fx-doomwin GUEST_T23_STAMP_NS (default 230): what the trial's per-cause
 * averages paid inside each exit's measured interval for its serialized
 * boundary stamps and these sources no longer do: the second CPUID of the
 * entry read_tsc_serialized and the first of the exit's, about 130 clocks
 * each (Agner Fog), 2 x 115 ns at 1.13 GHz. Subtracted from every fixed
 * price; the CPUIDs outside the interval (one at entry, one or three at the
 * return) are left in the trial's guest time, uncredited. 0 restores the
 * fx-doswin3 prices for a replay of earlier sources. */
static double t23_stamp_ns = 230.0;
/* GUEST_T23_FAST_NS (default 0): the fixed model's what-if saving of a
 * plane select retired by dosvm_trap_fast against fx-27's lean VGA exit,
 * beyond the stamps. The measured host code time ratio of the two paths
 * (H61 T23X lines, GUEST_NO_FAST=1 for the lean path) gives its scale. */
static double t23_fast_ns;
/* T23 us per exit (trial e831e685 n=7/8 as fx-16; V86 flag/IRET exits and
 * the keyboard from trial f441c5bd n=3); 0: variable work, fx-16 scaling. */
static double t23x_average(unsigned cause)
{
    if (t23_doomfs2) {
        switch (cause) {
        case DOSVM_COST_IO: return 19.946;
        case DOSVM_COST_PIT_PIC: return 17.728;
        case DOSVM_COST_PM_FLAGS: return 18.072;
        case DOSVM_COST_DB: return 18.464;
        case DOSVM_COST_TIMER: return 58.016;
        default: break;
        }
    }
    switch (cause) {
    case DOSVM_COST_IO: return 21.6;
    case DOSVM_COST_PIT_PIC: return 19.2;
    case DOSVM_COST_PM_FLAGS: return 56.6;
    case DOSVM_COST_DB: return 37.4;
    case DOSVM_COST_TIMER: return 60.7;
    case DOSVM_COST_VGA_IO: return 19.7;
    case DOSVM_COST_KBD: return 40.0;
    case DOSVM_COST_RM_IRET: return 12.7;
    case DOSVM_COST_RM_PUSHF: return 13.5;
    case DOSVM_COST_RM_POPF: return 13.9;
    case DOSVM_COST_RM_CLI: return 11.9;
    case DOSVM_COST_RM_STI: return 12.2;
    default: return 0;
    }
}
static double t23x_head_code_ns(unsigned cause)
{
    return cause == DOSVM_COST_VGA_IO ? 589.1 : cause == DOSVM_COST_PIT_PIC ? 375.1 : 348.7;
}
/* fx-doswin3 GUEST_T23_MODEL=fixed: every exit costs the T23's measured
 * average for its cause in trial 5bb73dba (BOOT.LOG vm_perf_cost, the
 * Wolfenstein 3-D window bank n=6 and full-screen n=9, DOOM window n=4 and
 * full screen n=7), independent of this host's load: the fx-27 lean model
 * scales host code time, which varied 2.4x between concurrent replays of
 * the same sources. Window prices are mostly lean exits; full-screen prices
 * are ordinary exits (no lean path in a full-screen session) and the
 * hardware owns the VGA ports and aperture there (no exit, 0 ns). The VGA
 * port price excludes its sixteen INVLPGs per remap (6.70 us measured,
 * less 16 x INVLPG_NS per remap), which are charged per call; a lean V86
 * CLI/STI (fx-doswin3) is priced as the trial's cheapest lean exit, a
 * 3DAh status read (2.52 us, Wolfenstein bank n=6), plus 0.5 us for
 * v86_emulate. An aperture fault is the round-1 Wolfenstein price (233 us
 * x 0.35, fx-doswin3 round 1). Prices in ns. */
static bool t23_fixed;
/* fx-war2intro GUEST_T23_PRICE_SCALE (default 1): a what-if multiplier on
 * every fixed price, to separate a CPU-bound guest from a waiting one. */
static double t23_price_scale = 1.0;
static double t23_xchg_ns;      /* GUEST_T23_XCHG_NS: per locked PTE exchange of a remap */
static double t23_fixed_price(unsigned cause, bool lean)
{
    if (t23_fullscreen) switch (cause) {
    /* fx-war2intro: with GUEST_SIM_CLOCK a physical VGA port cycle still
     * takes bus time (about 1 us on the T23's AGP/ISA path), or a retrace
     * poll would spin the simulated clock without advancing it. */
    case DOSVM_COST_VGA_IO: return sim_clock ? 1000 + t23_stamp_ns : 0;
    case DOSVM_COST_VGA_PF: return 0;
    case DOSVM_COST_IO: return 15600;          /* Wolf 11.2, DOOM 20.1 (OPL) */
    case DOSVM_COST_PIT_PIC: return 15000;     /* Wolf 12.0, DOOM 17.8 */
    case DOSVM_COST_PM_FLAGS: return 17800;
    case DOSVM_COST_TIMER: return 54000;       /* Wolf 49.7, DOOM 58.2 */
    case DOSVM_COST_DB: return 15700;          /* Wolf 13.5, DOOM 18.0 */
    case DOSVM_COST_HOST_IRQ: return 63800;
    default: break;
    }
    switch (cause) {
    case DOSVM_COST_VGA_IO: return 6700 - 16 * t23_invlpg_ns * 0.86; /* 0.86 remaps per port exit (DOOM n=4) */
    case DOSVM_COST_VGA_PF: return 81600;
    case DOSVM_COST_PIT_PIC: return 5500;      /* DOOM 6.52, Wolf 4.44 */
    case DOSVM_COST_IO: return 6700;           /* lean OPL, DOOM 6.70 */
    case DOSVM_COST_PM_FLAGS: return lean ? 6630 : 17800;
    case DOSVM_COST_DB: return 35400;          /* DOOM n=4 return checkpoints */
    case DOSVM_COST_TIMER: return 39000;       /* DOOM 44.5, Wolf 33.1 */
    case DOSVM_COST_RM_CLI: return lean ? 3020 : 7850;
    case DOSVM_COST_RM_STI: return lean ? 3020 : 8870;
    case DOSVM_COST_RM_IRET: return 11300;
    case DOSVM_COST_RM_PUSHF: return 10300;
    case DOSVM_COST_RM_POPF: return 9200;
    case DOSVM_COST_RM_INT: return 44700;
    case DOSVM_COST_PM_INT: return 26200;
    case DOSVM_COST_DPMI: return 25400;
    case DOSVM_COST_SWITCH: return 20500;
    case DOSVM_COST_HOST_IRQ: return 61900;
    case DOSVM_COST_KBD: return 14000;
    default: return 23200;                     /* other */
    }
}
static void t23_charge_calls(uint64_t serialized, uint64_t path, uint64_t plain)
{
    if (!t23_model || !g_tsc_per_ms) return;
    unsigned cause = gv->perf.cause < DOSVM_COST_COUNT ? gv->perf.cause : DOSVM_COST_OTHER;
    double trap = (double)gv->perf.trap_cycles * 1000000.0 / (double)g_tsc_per_ms;
    /* fx-doomwin: the boundary stamps are plain reads (dosvm_perf_stamp):
     * the entry and exit stamps (half of each inside the interval) and, for
     * an ordinary exit, the return to guest time after it. Every serialized
     * read is now inside the interval. */
    uint64_t boundary = t23x_lean_exit || t23x_fast_exit ? 2 : 3;
    uint64_t inner = plain >= boundary ? plain - boundary : 0;
    double code = trap - (double)(serialized + inner + 1 + path) * host_clock_ns;
    if (code < 0) code = 0;
    if (t23x_fast_exit) { t23x_fast_ns[cause] += (uint64_t)code; t23x_fast_exits[cause]++; }
    else if (t23x_lean_exit) { t23x_lean_ns[cause] += (uint64_t)code; t23x_lean_exits[cause]++; }
    if (t23_fixed) {
        double ns = (t23_fixed_price(cause, t23x_lean_exit) - t23_stamp_ns) * t23_price_scale;
        if (t23x_fast_exit) ns -= t23_fast_ns;
        if (ns < 0) ns = 0;
        if (!t23_fullscreen && cause == DOSVM_COST_VGA_PF) ns *= t23_pf_scale;
        if (!t23_fullscreen && cause == DOSVM_COST_VGA_IO) ns *= t23_vga_scale;   /* what-if only */
        t23_charged_ns[cause] += (uint64_t)ns; t23_exits[cause]++;
        t23_monitor += (uint64_t)(ns * guest_slice / 1000000.0);
        return;
    }
    t23x_code_ns[cause] += (uint64_t)code; t23x_ser[cause] += serialized; t23x_path[cause] += path;
    double clocks = (double)serialized * T23_SERIALIZED_NS + (double)path * T23_PATH_NS +
        (double)(inner + 1) * T23_PLAIN_NS;
    double average = t23x_average(cause) * 1000.0, ns;
    if (t23x_lean_exit) {
        /* HEAD's ordinary exit of the same cause: one serialized read, and
         * two path reads for a VGA register write. */
        double head_clocks = T23_SERIALIZED_NS + (cause == DOSVM_COST_VGA_IO ? 2 * T23_PATH_NS : 0);
        double base = average ? average : 21600.0;
        /* fx-wc2-pmflags: the HEAD code time is calibrated for the port
         * causes only. Scaling any other cause's ordinary average by the
         * I/O exit's 348.7 ns charged a trap-entry PM CLI/STI 64 us (56.6
         * us x 397/349) against the trials' 4.5-6.0 us (vm_perf_cost
         * pm_flags, 712f000a and de346273): such a lean exit costs the
         * fixed model's trial price instead. */
        bool calibrated = cause == DOSVM_COST_IO || cause == DOSVM_COST_PIT_PIC || cause == DOSVM_COST_VGA_IO;
        ns = t23_doomfs2 ? 6600.0 : calibrated ? (base - head_clocks) * code / t23x_head_code_ns(cause) + clocks :
            t23_fixed_price(cause, true) - t23_stamp_ns;
        t23x_lean_charged[cause] += (uint64_t)ns;
    } else ns = average ? average - t23_stamp_ns : trap * t23_ratio(cause);
    if (!t23_fx27 && !t23_doomfs2) return;
    if (t23_fullscreen && (cause == DOSVM_COST_VGA_IO || cause == DOSVM_COST_VGA_PF)) ns = 1000.0;
    else if (cause == DOSVM_COST_VGA_IO) ns *= t23_vga_scale;
    else if (cause == DOSVM_COST_VGA_PF) ns *= t23_pf_scale;
    t23_charged_ns[cause] += (uint64_t)ns; t23_exits[cause]++;
    t23_monitor += (uint64_t)(ns * guest_slice / 1000000.0);
}
static void t23_charge(void)
{
    if (!t23_model || !g_tsc_per_ms || t23_fx27 || t23_doomfs2) return;
    unsigned cause = gv->perf.cause < DOSVM_COST_COUNT ? gv->perf.cause : DOSVM_COST_OTHER;
    double ns = (double)gv->perf.trap_cycles * 1000000.0 / (double)g_tsc_per_ms * t23_ratio(cause);
    if (t23_fullscreen && (cause == DOSVM_COST_VGA_IO || cause == DOSVM_COST_VGA_PF)) ns = 1000.0;
    t23_charged_ns[cause] += (uint64_t)ns; t23_exits[cause]++;
    t23_monitor += (uint64_t)(ns * guest_slice / 1000000.0);
}
static uint64_t replay_clock(void)
{
    struct timespec t;
    CHECK(!clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t));
    return (uint64_t)t.tv_sec * 1000000000u + (uint64_t)t.tv_nsec;
}
static unsigned replay_cause(const struct v86_frame *f)
{
    unsigned vector = f->tf.vector;
    bool pm = !(f->tf.eflags & V86_VM);
    if (vector == 1) return 11;
    if (vector == 0x20) return 12;
    if (vector == 14 && fake_cr2 >= 0xA0000 && fake_cr2 < 0xC0000) return 7;
    if (vector != 13) return 13;
    if (pm && (f->tf.err & 3) == 2) return 3;
    uint8_t bytes[15] = {0};
    uint32_t linear = pm ? dpmi_fault_linear(gv, f) : (f->tf.cs << 4) + f->tf.eip;
    if (dosvm_read(gv, linear, bytes, sizeof(bytes))) return 13;
    unsigned at = 0;
    while (at < sizeof(bytes) && (bytes[at] == 0x66 || bytes[at] == 0x67 || bytes[at] == 0xF2 || bytes[at] == 0xF3 ||
        bytes[at] == 0x26 || bytes[at] == 0x2E || bytes[at] == 0x36 || bytes[at] == 0x3E || bytes[at] == 0x64 || bytes[at] == 0x65)) at++;
    if (at == sizeof(bytes)) return 13;
    unsigned op = bytes[at];
    if (!pm && op == 0xCD) return 0;
    if (!pm && op == 0xCF) return 1;
    if ((op >= 0xE4 && op <= 0xE7) || (op >= 0xEC && op <= 0xEF) || (op >= 0x6C && op <= 0x6F)) {
        unsigned port = (uint16_t)f->tf.edx;
        if (op >= 0xE4 && op <= 0xE7) {
            if (at + 1 == sizeof(bytes)) return 13;
            port = bytes[at + 1];
        }
        if (port >= 0x3B0 && port <= 0x3DF) return 6;
        if ((port >= 0x40 && port <= 0x43) || port == 0x61 || port == 0x20 || port == 0x21 || port == 0xA0 || port == 0xA1) return 8;
        if (port == 0x60 || port == 0x64) return 9;
        return 10;
    }
    return pm ? (op == 0xFA || op == 0xFB ? 4 : 13) : 2;
}
static uint64_t db_rm, db_flags, db_return, db_other;
/* f3-61d: #DB exits by monitor owner (dosvm_step_owner), for the TCG cost
 * analysis of a windowed game (one #DB exit is a full monitor round trip). */
static struct { const char *owner; uint64_t count; } db_owners[16];
static void db_owner_count(const char *owner)
{
    for (unsigned i = 0; i < 16; i++) {
        if (!db_owners[i].owner) db_owners[i].owner = owner;
        if (!strcmp(db_owners[i].owner, owner)) { db_owners[i].count++; return; }
    }
}
static uint64_t db_return_tf, db_return_breakpoint;
static uint32_t rstack_low = 0xFFFF;   /* lowest SP seen on the DPMI host real-mode stack */
static int trace = -1, ring_on = -1;
#define RING 3000u
static struct ring_entry { struct gcpu_state s; uint8_t b[6]; unsigned depth; } ring[RING];
static unsigned ring_pos;
static void ring_dump(void)
{
    if (ring_on <= 0) return;
    unsigned first = ring_pos > RING ? ring_pos - RING : 0;
    for (unsigned i = first; i < ring_pos; i++) {
        const struct ring_entry *r = &ring[i % RING];
        printf("    pm %04x:%08x %02x %02x %02x %02x %02x %02x eax=%08x ebx=%08x ecx=%08x edx=%08x esi=%08x edi=%08x ebp=%08x ss:esp=%04x:%08x ds=%04x es=%04x fs=%04x d=%u\n",
               r->s.cs, r->s.eip, r->b[0], r->b[1], r->b[2], r->b[3], r->b[4], r->b[5], r->s.eax, r->s.ebx, r->s.ecx, r->s.edx,
               r->s.esi, r->s.edi, r->s.ebp, r->s.ss, r->s.esp, r->s.ds, r->s.es, r->s.fs, r->depth);
    }
}
static bool frame_pm(void);
#include "dosvm_guest_exec.inc"
#include "dosvm_dpmi_trace.inc"
static void trace_trap(const struct gcpu_event *ev)
{
    if (trace < 0) trace = getenv("GUEST_TRACE") != 0;
    if (!trace) return;
    bool pm = frame_pm();
    uint32_t lin = pm ? dpmi_fault_linear(gv, &cpu) : ((cpu.tf.cs & 0xFFFF) << 4) + (cpu.tf.eip & 0xFFFF);
    uint8_t op[2] = {0};
    dosvm_read(gv, lin, op, 2);
    uint16_t nest = 0, slot = 0; dosvm_read(gv, 0x3000 + 0xAADC, &nest, 2); dosvm_read(gv, 0x3000 + 0x9C4D, &slot, 2);
    if (pm && ev->vector != 0x20 && !(ev->vector == 13 && (ev->err & 3) == 2) &&
        !(ev->vector == 13 && !ev->err && (op[0] == 0xFA || op[0] == 0xFB || op[0] == 0xE4 || op[0] == 0xE6 || op[0] == 0xEC || op[0] == 0xEE)))
        printf("    trace PM trap vec=%u err=%x at %04x:%08x op=%02x %02x ss:esp=%04x:%08x depth=%u\n", ev->vector, ev->err,
               cpu.tf.cs & 0xFFFF, cpu.tf.eip, op[0], op[1], cpu.tf.user_ss & 0xFFFF, cpu.tf.user_esp, gv->dpmi.depth);
    if (ev->vector == 13 && op[0] == 0xCD && (op[1] == 0x21 || op[1] == 0x31 || op[1] == 0x2F || op[1] == 0x20))
        printf("    trace nest=%u slot=%u %s %04x:%08x INT %02x ax=%04x bx=%04x cx=%04x dx=%04x ss:sp=%04x:%08x ds=%04x es=%04x si=%08x di=%08x bp=%08x flags=%08x depth=%u clients=%u\n", nest, slot,
               pm ? "PM " : "V86", cpu.tf.cs & 0xFFFF, cpu.tf.eip, op[1], cpu.tf.eax & 0xFFFF, cpu.tf.ebx & 0xFFFF,
               cpu.tf.ecx & 0xFFFF, cpu.tf.edx & 0xFFFF, cpu.tf.user_ss & 0xFFFF, cpu.tf.user_esp,
               (pm ? cpu.tf.ds : cpu.ds) & 0xFFFF, (pm ? cpu.tf.es : cpu.es) & 0xFFFF,
               cpu.tf.esi,cpu.tf.edi,cpu.tf.ebp,cpu.tf.eflags,gv->dpmi.depth,gv->dpmi.clients);
}
/* f3-61 GUEST_INT21_TRACE=1: every INT 21h the guest's DOS kernel serves,
 * as one entry/return line. V86 INT 21h is matched to the kernel's IRET
 * (trapped, IOPL-sensitive) by return address and stack; DPMI 0300h and
 * reflected PM INT 21h are matched at the host's real-mode return stub,
 * whose top record still holds the caller's input registers. Observation
 * only: the guest and the production monitor see the same traps. */
static int i21_on = -1;
static unsigned long i21_count;
struct i21_entry { uint16_t cs, ip, ss, sp, ax, bx, cx, dx, si, di, bp, ds, es, flags, vector; char path[128]; };
static struct i21_entry i21_stack[48];
static unsigned i21_depth;
static void i21_string(uint32_t linear, char *out, size_t n)
{
    size_t k = 0;
    for (; k + 1 < n; k++) {
        uint8_t c = 0;
        if (dosvm_read(gv, linear + (uint32_t)k, &c, 1) || !c) break;
        out[k] = c >= 32 && c < 127 && c != '"' ? (char)c : '?';
    }
    out[k] = 0;
}
static void i21_path(struct i21_entry *e)
{
    unsigned ah = e->ax >> 8, al = e->ax & 255;
    e->path[0] = 0;
    if (e->vector != 0x21) return;
    bool si = ah == 0x60 || ah == 0x6C || (ah == 0x71 && (al == 0x60 || al == 0x6C || al == 0xA9));
    bool dx = ah == 0x39 || ah == 0x3A || ah == 0x3B || ah == 0x3C || ah == 0x3D || ah == 0x41 || ah == 0x43 ||
              ah == 0x4B || ah == 0x4E || ah == 0x56 || ah == 0x5A || ah == 0x5B ||
              (ah == 0x71 && (al == 0x39 || al == 0x3A || al == 0x3B || al == 0x41 || al == 0x43 || al == 0x4E || al == 0x56 || al == 0xA0));
    unsigned off = si ? e->si : e->dx;
    if (si || dx) i21_string(((uint32_t)e->ds << 4) + off, e->path,
                            sizeof(e->path) < 65536u-off ? sizeof(e->path) : 65536u-off);
}
static void i21_line(const char *src, const struct i21_entry *e, uint32_t ax, uint32_t bx, uint32_t cx, uint32_t dx, uint32_t flags)
{
    printf("I%02X n=%lu src=%s ax=%04x bx=%04x cx=%04x dx=%04x si=%04x di=%04x bp=%04x ds=%04x es=%04x flags=%04x%s%s%s -> ax=%04x bx=%04x cx=%04x dx=%04x si=%04x di=%04x bp=%04x ds=%04x es=%04x cf=%u ms=%llu\n",
           e->vector, ++i21_count, src, e->ax, e->bx, e->cx, e->dx, e->si, e->di, e->bp, e->ds, e->es, e->flags,
           e->path[0] ? " path=\"" : "", e->path, e->path[0] ? "\"" : "",
           ax & 0xFFFF, bx & 0xFFFF, cx & 0xFFFF, dx & 0xFFFF, (uint16_t)cpu.tf.esi, (uint16_t)cpu.tf.edi,
           (uint16_t)cpu.tf.ebp, (uint16_t)cpu.ds, (uint16_t)cpu.es, flags & 1, (unsigned long long)g_ticks);
}
static void i21_observe(const struct gcpu_event *ev)
{
    if (i21_on < 0) i21_on = getenv("GUEST_INT21_TRACE") != 0;
    if (!i21_on || ev->vector != 13 || frame_pm()) return;
    uint16_t cs = (uint16_t)cpu.tf.cs, ip = (uint16_t)cpu.tf.eip, ss = (uint16_t)cpu.tf.user_ss, sp = (uint16_t)cpu.tf.user_esp;
    uint8_t op[2] = {0};
    if (dosvm_read(gv, ((uint32_t)cs << 4) + ip, op, 2)) return;
    if (op[0] == 0xCD && (op[1] == 0x21 || op[1] == 0x2F)) {
        if (i21_depth == sizeof(i21_stack) / sizeof(i21_stack[0])) {
            memmove(i21_stack, i21_stack + 1, sizeof(i21_stack) - sizeof(i21_stack[0])); i21_depth--;
        }
        struct i21_entry *e = &i21_stack[i21_depth++];
        *e = (struct i21_entry){.cs=cs, .ip=(uint16_t)(ip+2), .ss=ss, .sp=sp, .ax=(uint16_t)cpu.tf.eax,
            .bx=(uint16_t)cpu.tf.ebx, .cx=(uint16_t)cpu.tf.ecx, .dx=(uint16_t)cpu.tf.edx,
            .si=(uint16_t)cpu.tf.esi, .di=(uint16_t)cpu.tf.edi, .bp=(uint16_t)cpu.tf.ebp,
            .ds=(uint16_t)cpu.ds, .es=(uint16_t)cpu.es, .flags=(uint16_t)cpu.tf.eflags, .vector=op[1]};
        i21_path(e);
        return;
    }
    if (op[0] == 0xCF) {
        uint16_t frame[3];
        if (dosvm_read(gv, ((uint32_t)ss << 4) + sp, frame, sizeof(frame))) return;
        for (unsigned k = i21_depth; k-- > 0;) {
            const struct i21_entry *e = &i21_stack[k];
            if (e->cs == frame[1] && e->ip == frame[0] && e->ss == ss && e->sp == (uint16_t)(sp + 6)) {
                i21_line("v86", e, cpu.tf.eax, cpu.tf.ebx, cpu.tf.ecx, cpu.tf.edx, frame[2]);
                i21_depth = k;
                return;
            }
        }
        return;
    }
    if (op[0] == 0xCD && op[1] == 0xFE && cs == 0xF000 && ip == DPMI_RM_RETURN && gv->dpmi.depth) {
        const struct dpmi_record *r = &gv->dpmi.rec[gv->dpmi.depth - 1];
        if (r->kind != DPMI_REC_REALCALL && (r->kind != DPMI_REC_REFLECT || (r->vector != 0x21 && r->vector != 0x2F))) return;
        struct i21_entry e = {0};
        if (r->kind == DPMI_REC_REALCALL) {
            uint32_t lin; uint8_t b[0x32]; uint16_t ivt[2];
            if (!dpmi_ptr(gv, r->sel, r->off, sizeof(b), false, &lin) || dosvm_read(gv, lin, b, sizeof(b))) return;
            /* 0300h BL=21h, or 0301h/0302h straight into the INT 21h vector
             * (DOS/4GW calls the kernel's handler with 0302h). */
            bool vector = false;
            for (unsigned n=0x21;n<=0x2F;n+=0xE) {
                if (dosvm_read(gv, n * 4, ivt, sizeof(ivt))) return;
                if (r->arg[0] == 0x0300 ? r->vector == n : vm_u16(b + 0x2C) == ivt[1] && vm_u16(b + 0x2A) == ivt[0]) {
                    vector=true; e.vector=(uint16_t)n; break;
                }
            }
            if (!vector) return;
            e.ax = vm_u16(b + 0x1C); e.bx = vm_u16(b + 0x10); e.cx = vm_u16(b + 0x18); e.dx = vm_u16(b + 0x14);
            e.si = vm_u16(b + 0x04); e.ds = vm_u16(b + 0x24);
            e.di = vm_u16(b); e.bp = vm_u16(b + 0x08); e.es = vm_u16(b + 0x22); e.flags = vm_u16(b + 0x20);
            i21_path(&e);
        } else {
            e.ax = (uint16_t)r->saved.tf.eax; e.bx = (uint16_t)r->saved.tf.ebx;
            e.cx = (uint16_t)r->saved.tf.ecx; e.dx = (uint16_t)r->saved.tf.edx;
            e.si = (uint16_t)r->saved.tf.esi; e.di = (uint16_t)r->saved.tf.edi; e.bp = (uint16_t)r->saved.tf.ebp;
            e.ds = (uint16_t)r->saved.ds; e.es = (uint16_t)r->saved.es; e.flags = (uint16_t)r->saved.tf.eflags;
            e.vector = r->vector;
            if (r->flags & DPMI_RF_XLAT) {      /* fx-dpmi21: PM selectors; the path as DOS read it from the TLB */
                struct i21_entry rm = e;
                rm.ds = (uint16_t)cpu.ds; rm.dx = (uint16_t)cpu.tf.edx; rm.si = (uint16_t)cpu.tf.esi;
                i21_path(&rm); memcpy(e.path, rm.path, sizeof(e.path));
                e.ds = (uint16_t)r->saved.tf.ds; e.es = (uint16_t)r->saved.tf.es;
            }
        }
        i21_line(r->kind != DPMI_REC_REALCALL ? (r->flags & DPMI_RF_XLAT ? "xlat" : "reflect") :
                 r->arg[0] == 0x0300 ? "dpmi0300" : r->arg[0] == 0x0301 ? "dpmi0301" : "dpmi0302", &e, cpu.tf.eax, cpu.tf.ebx, cpu.tf.ecx, cpu.tf.edx,
                 cpu.tf.eflags);
    }
}
static unsigned slice_left = SLICE;
static uint64_t sim_clock_ns(void)
{
    /* Monotonic: the slice's executed part, clamped below one tick. */
    static uint64_t last;
    uint64_t done = guest_slice > slice_left ? guest_slice - slice_left : 0;
    uint64_t ns = g_ticks * 1000000ull + done * 1000000ull / guest_slice;
    if (ns < last) ns = last;
    return last = ns;
}
/* fx-27: guest cycles to A0000h-BFFFFh obey the VM's page tables as the
 * CPU does (Intel SDM Vol. 3A 4.6 access rights, 4.8 accessed/dirty
 * flags): a present user page (writable for a store) is accessed in its
 * mapped frame (a plane shadow or the chain-4 linear backing) with A, and D
 * for a store, set in the PTE; anything else is a #PF before any byte
 * moves, with P set when the PTE was present (a protection violation, as
 * the supervisor-only window produces on hardware) and U (CPL 3). Before
 * fx-27 these cycles reached the VGA model directly at no cost, so the
 * runner never produced the aperture faults a closed window costs. */
static bool aperture_fault_present;
static uint64_t aperture_direct_bytes, aperture_faults;
static uint32_t *aperture_pte(uint32_t lin)
{
    uint32_t pde = ((uint32_t *)P2V(gv->as.pd_phys))[lin >> 22];
    if (!(pde & PTE_P)) return 0;
    return &((uint32_t *)P2V(pde & ~0xFFFu))[(lin >> 12) & 1023];
}
static bool aperture_access(uint32_t lin, void *b, unsigned n, bool write)
{
    /* Validate every page of the access first: a split access faults
     * without a partial store, as on hardware. */
    for (uint32_t at = lin & ~0xFFFu; at < lin + n; at += PAGE_SIZE) {
        uint32_t *pte = aperture_pte(at);
        if (!pte || !(*pte & PTE_P) || !(*pte & PTE_U) || (write && !(*pte & PTE_W))) {
            aperture_fault_present = pte && (*pte & PTE_P);
            aperture_faults++;
            return false;
        }
    }
    uint8_t *bytes = b;
    for (unsigned i = 0; i < n; i++) {
        uint32_t *pte = aperture_pte(lin + i), at = lin + i, frame = *pte & ~0xFFFu;
        /* Model planes live in the static VM slot outside fake RAM (as in
         * dosvm_workloads_test.inc): resolve a plane frame explicitly. */
        uint8_t *cell = 0;
        if (at < 0xB0000) for (unsigned plane = 0; plane < 4 && !cell; plane++)
            if (frame == plane_frame(gv, plane, (at - 0xA0000) / PAGE_SIZE))
                cell = &gv->vga.plane[plane][at - 0xA0000];
        if (!cell) { CHECK(frame < HOST_PAGES * PAGE_SIZE); cell = (uint8_t *)P2V(frame | (at & 0xFFFu)); }
        *pte |= write ? 0x60u : 0x20u;
        if (write) *cell = bytes[i]; else bytes[i] = *cell;
    }
    aperture_direct_bytes += n;
    return true;
}
static bool aperture(uint32_t lin, unsigned n) { return lin < 0xC0000 && lin + n > 0xA0000; }
/* fx-bc-dos3: a guest store to a Protected page obeys its R/W bit as the
 * CPU does (SDM Vol. 3A 4.6: CPL 3 write, R/W=0, a #PF with P|W|U and CR2
 * the first byte of the refused page); dosvm_write is the VMM's own store. */
static bool protect_fault_present;
static uint32_t protect_fault_cr2;
static bool protect_denied(uint32_t lin, unsigned n)
{
    if (!gv->wp.armed || !n) return false;
    for (uint32_t at = lin & ~0xFFFu; at < lin + n; at += PAGE_SIZE) {
        if (!dosvm_protect_covers(gv, at)) continue;
        uint32_t *pte = aperture_pte(at);
        if (pte && (*pte & PTE_P) && !(*pte & PTE_W)) {
            protect_fault_present = true; protect_fault_cr2 = at > lin ? at : lin;
            gcpu_fault_restartable();
            return true;
        }
    }
    return false;
}
static bool g_read(uint32_t lin, void *b, unsigned n)
{ return aperture(lin, n) ? aperture_access(lin, b, n, false) : !dosvm_read(gv, lin, b, n); }
static uint64_t vram_write_bytes; /* fx-war2intro: guest stores to A0000h-AFFFFh */
static bool g_write(uint32_t lin, const void *b, unsigned n)
{ if (lin >= 0xA0000 && lin < 0xB0000) vram_write_bytes += n;
  return aperture(lin, n) ? aperture_access(lin, (void *)b, n, true) : !protect_denied(lin, n) && !dosvm_write(gv, lin, b, n); }
static void g_descriptor(uint16_t sel, bool write, uint32_t d[2])
{
    (void)write;
    d[0] = d[1] = 0;
    if (sel & 4) {
        unsigned i = sel >> 3;
        if (gv->dpmi.active && i < DPMI_LDT_ENTRIES) { d[0] = gv->dpmi.ldt[i][0]; d[1] = gv->dpmi.ldt[i][1]; }
        return;
    }
    /* The GDT a DPMI worker runs with: flat user code/data, and selector
     * 40h (the VM's BIOS data area) while the VM's LDT is loaded. */
    dpmi_gdt_descriptor(gv, sel, d);
}
static void g_unexpected(const char *what)
{
    unexpected++;
    fprintf(stderr, "unexpected: %s at %04x:%08x pm=%u\n", what, cpu.tf.cs & 0xFFFF, cpu.tf.eip, gv->frame_pm);
}
static const struct gcpu_ops guest_ops = {g_read, g_write, g_descriptor, g_unexpected, debug_watch};

static bool frame_pm(void) { return !(cpu.tf.eflags & V86_VM); }
/* fx-irqstack: trap_return's IRET to a DPMI client (isr.asm). To a 16-bit
 * SS the CPU loads SP only and ESP[31:16] is that of the ESP the IRET ran
 * with: the worker's kernel stack (f020 in d2fd39d3) or, with arch_espfix,
 * the ESPFIX segment's zero. The V86 IRET loads all of ESP. */
#define GUEST_IRET_FRAME_ESP 0xF0200FECu
static uint32_t iret_user_esp(void)
{
    uint32_t d[2] = {0, 0}, esp = GUEST_IRET_FRAME_ESP;
    g_descriptor((uint16_t)cpu.tf.user_ss, false, d);
    uint32_t rights = d[1] & 0x00F0FF00u;
    arch_espfix(cpu.tf.cs, cpu.tf.eflags, rights, &esp);
    return rights & (1u << 22) ? cpu.tf.user_esp : (esp & 0xFFFF0000u) | (uint16_t)cpu.tf.user_esp;
}
static void to_state(struct gcpu_state *s)
{
    bool pm = frame_pm();
    memset(s, 0, sizeof(*s));
    s->eax = cpu.tf.eax; s->ebx = cpu.tf.ebx; s->ecx = cpu.tf.ecx; s->edx = cpu.tf.edx;
    s->esi = cpu.tf.esi; s->edi = cpu.tf.edi; s->ebp = cpu.tf.ebp; s->esp = pm ? iret_user_esp() : cpu.tf.user_esp;
    s->eip = cpu.tf.eip; s->eflags = cpu.tf.eflags; s->pm = pm;
    s->cs = (uint16_t)cpu.tf.cs; s->ss = (uint16_t)cpu.tf.user_ss;
    s->ds = (uint16_t)(pm ? cpu.tf.ds : cpu.ds); s->es = (uint16_t)(pm ? cpu.tf.es : cpu.es);
    s->fs = (uint16_t)(pm ? cpu.tf.fs : cpu.fs); s->gs = (uint16_t)(pm ? cpu.tf.gs : cpu.gs);
    s->ldt_limit = DPMI_LDT_ENTRIES * 8 - 1;
    memcpy(s->dr, debug_addr, sizeof(s->dr)); s->dr7 = debug_dr7;
    if (gv->return_tracker_tf) for (unsigned i = 0; i < DPMI_WATCH; i++)
        CHECK(gv->dpmi.watch[i].used || (gv->wp.bp_dr7 && i == gv->wp.bp_slot) || !(debug_dr7 & (3u << (i * 2))));
}
static void from_state(const struct gcpu_state *s)
{
    cpu.tf.eax = s->eax; cpu.tf.ebx = s->ebx; cpu.tf.ecx = s->ecx; cpu.tf.edx = s->edx;
    cpu.tf.esi = s->esi; cpu.tf.edi = s->edi; cpu.tf.ebp = s->ebp; cpu.tf.user_esp = s->esp;
    cpu.tf.eip = s->eip; cpu.tf.cs = s->cs; cpu.tf.user_ss = s->ss;
    cpu.tf.eflags = (s->eflags & ~V86_VM) | (s->pm ? 0 : V86_VM);
    if (s->pm) { cpu.tf.ds = s->ds; cpu.tf.es = s->es; cpu.tf.fs = s->fs; cpu.tf.gs = s->gs; }
    else { cpu.ds = s->ds; cpu.es = s->es; cpu.fs = s->fs; cpu.gs = s->gs; }
}
/* One trap into the production monitor, exactly as trap_return/v86_enter
 * would resume the worker: in place, or re-entered after a mode switch. */
/* fx-27 GUEST_LEAN_DIAG=1: why port exits did not take the lean path. */
static uint64_t lean_why[24];
static const char *const lean_names[24] = {"lean_or_tail", "state", "fullscreen", "idle_poll", "network",
    "sb_entry", "halted", "resched", "pm_inactive", "pm_shadow", "pm_if_image", "pm_if_recovery",
    "pm_return", "pm_dr7", "pm_depth", "pm_host_cs", "pm_tf", "pm_seed", "v86_dpmi", "v86_shadow_tf",
    "v86_mouse", "not_port", 0, 0};
static void lean_diag(const struct v86_frame *hw)
{
#ifdef FX27_HEAD_BASELINE
    (void)hw; return;           /* baseline sources: no lean path */
#endif
#ifndef FX27_HEAD_BASELINE
    /* GUEST_NO_LEAN=1: the same production state that refuses lean exits
     * for an IPX VM, for A/B replays of the lean path alone. */
    if (getenv("GUEST_NO_LEAN")) gv->network_attached = true;
#endif
    if (!getenv("GUEST_LEAN_DIAG") || hw->tf.vector != 13 || hw->tf.err) return;
    bool pm = !(hw->tf.eflags & V86_VM);
    uint8_t op = 0;
    uint32_t lin = pm ? dpmi_fault_linear(gv, hw) : (hw->tf.cs << 4) + hw->tf.eip;
    if (dosvm_read(gv, lin, &op, 1)) return;
    if (op == 0x66 && dosvm_read(gv, lin + 1, &op, 1)) return;
    if (op < 0xE4 || (op > 0xE7 && op < 0xEC) || op > 0xEF) return;
    const struct dpmi *d = &gv->dpmi;
    unsigned why = 0;
    if (gv->info.state >= DOSVM_STOPPING || !gv->info.dos_ready) why = 1;
    else if (gv->fullscreen || gv->fullscreen_hold || gv->fullscreen_suspended) why = 2;
    else if (gv->idle.depth) why = 3;
#ifndef FX27_HEAD_BASELINE
    else if (gv->network_attached) why = 4;
#endif
    else if (gv->audio.sb.irq_entry_ready) why = 5;
    else if (gv->monitor.state == V86_HALTED) why = 6;
    else if (g_need_resched) why = 7;
    else if (pm) {
        if (!d->active) why = 8;
        else if (d->shadow) why = 9;
        /* why 10 (pm_if_image) retired: an armed flags image is lean (fx-27). */
        else if (d->if_waiting || d->if_step || d->if_restore_step) why = 11;
        else if (d->return_steps || d->return_step || d->return_replan) why = 12;
        else if (d->dr7) why = 13;
        else if (d->depth) why = 14;
        else if ((uint16_t)hw->tf.cs == DPMI_HOST_CS) why = 15;
        else if (hw->tf.eflags & (V86_TF | (1u << 14))) why = 16;
        else if (dpmi_seed_wanted(gv)) why = 17;
    } else if (d->active) why = 18;
    else if (gv->monitor.shadow || (hw->tf.eflags & V86_TF)) why = 19;
    else if (gv->mouse.pending_mask && gv->mouse.mask && !gv->mouse.active) why = 20;
    lean_why[why]++;
}
/* fx-doswin3 GUEST_ISR_RING=1: the last ISR/IRR/depth transitions of the
 * master PIC around each exit, printed with the H61 STATE lines (a stuck
 * in-service bit names the exit that set it and the last one that cleared
 * it). Diagnostic only. */
#define ISR_RING 48u
static struct isr_event { uint64_t tick; uint32_t eip; uint16_t cs; uint8_t vector, isr0, isr1, irr1, depth0, depth1, pm, vif; } isr_ring[ISR_RING];
static unsigned isr_ring_pos;
static bool isr_ring_on;
static void isr_ring_dump(void)
{
    for (unsigned i = 0; i < ISR_RING; i++) {
        const struct isr_event *e = &isr_ring[(isr_ring_pos + i) % ISR_RING];
        if (!e->tick) continue;
        printf("H61 ISR t=%llu vec=%02x pm=%u %04x:%08x isr %02x->%02x irr=%02x depth %u->%u vif=%u\n",
               (unsigned long long)e->tick, e->vector, e->pm, e->cs, e->eip, e->isr0, e->isr1, e->irr1, e->depth0, e->depth1, e->vif);
    }
}
/* fx-wc2-pmflags GUEST_EXIT_SITES=1: #GP(0) and #DB exits by guest site
 * (mode, CS:EIP, first opcode, route), the top sites printed at the end with
 * their code bytes, for the classification of flag and port exits.
 * Diagnostic only; nothing in the guest or the monitor changes. */
#define SITE_SLOTS 4096u
static struct exit_site { uint64_t count, fast, lean; uint32_t eip; uint16_t cs; uint8_t pm, vector, op, used, code[32]; } exit_sites[SITE_SLOTS];
static int site_on = -1;
/* fx-wc2-pmflags: session counts for the cost bound (the opl and
 * flags lines of stats()): exits that accessed an OPL alias, and PM CLI/STI
 * exits by route. */
static uint64_t opl_port_exits, pmf_exits, pmf_fast, pmf_lean;
static bool opl_alias(uint16_t port)
{
    uint16_t sb = gv->audio.sb.base;
    return (port >= 0x388 && port <= 0x38B) || (sb && ((port >= sb && port <= sb + 3) || port == sb + 8 || port == sb + 9));
}
static struct exit_site *site_of(const struct v86_frame *hw)
{
    if (site_on < 0) site_on = getenv("GUEST_EXIT_SITES") != 0;
    if (!site_on || (hw->tf.vector != 13 && hw->tf.vector != 1) || (hw->tf.vector == 13 && hw->tf.err)) return 0;
    bool pm = !(hw->tf.eflags & V86_VM);
    uint32_t key = (hw->tf.eip * 2654435761u) ^ ((uint32_t)hw->tf.cs << 7) ^ hw->tf.vector ^ (pm ? 0x55u : 0);
    for (unsigned i = 0; i < SITE_SLOTS; i++) {
        struct exit_site *s = &exit_sites[(key + i) % SITE_SLOTS];
        if (s->used && (s->eip != hw->tf.eip || s->cs != (uint16_t)hw->tf.cs || s->pm != pm || s->vector != hw->tf.vector)) continue;
        if (!s->used) {
            uint8_t op = 0;
            uint32_t lin = pm ? dpmi_fault_linear(gv, hw) : ((uint32_t)hw->tf.cs << 4) + hw->tf.eip;
            (void)dosvm_read(gv, lin, &op, 1);
            *s = (struct exit_site){.eip = hw->tf.eip, .cs = (uint16_t)hw->tf.cs, .pm = pm, .vector = (uint8_t)hw->tf.vector, .op = op, .used = 1};
            for (unsigned b = 0; b < sizeof(s->code); b++) (void)dosvm_read(gv, lin - 12 + b, &s->code[b], 1);
        }
        return s;
    }
    return 0;
}
static int site_cmp(const void *a, const void *b)
{
    const struct exit_site *x = a, *y = b;
    return x->count < y->count ? 1 : x->count > y->count ? -1 : 0;
}
static void sites_report(void)
{
    if (site_on <= 0) return;
    static struct exit_site sorted[SITE_SLOTS];
    memcpy(sorted, exit_sites, sizeof(sorted));
    qsort(sorted, SITE_SLOTS, sizeof(sorted[0]), site_cmp);
    uint64_t by_op[256][2] = {{0}};
    for (unsigned i = 0; i < SITE_SLOTS; i++) if (sorted[i].used) by_op[sorted[i].op][sorted[i].pm] += sorted[i].count;
    for (unsigned op = 0; op < 256; op++) for (unsigned pm = 0; pm < 2; pm++) if (by_op[op][pm])
        printf("H61 EXIT OP pm=%u op=%02x exits=%llu\n", pm, op, (unsigned long long)by_op[op][pm]);
    for (unsigned i = 0; i < 40 && sorted[i].used; i++) {
        const struct exit_site *s = &sorted[i];
        printf("H61 EXIT SITE vec=%u pm=%u %04x:%08x op=%02x exits=%llu fast=%llu lean=%llu", s->vector, s->pm, s->cs, s->eip,
               s->op, (unsigned long long)s->count, (unsigned long long)s->fast, (unsigned long long)s->lean);
        printf(" code-12:");
        for (unsigned b = 0; b < sizeof(s->code); b++) printf(b == 12 ? " [%02x]" : " %02x", s->code[b]);
        printf("\n");
    }
}
static void deliver(unsigned vector, uint32_t err, uint32_t cr2)
{
    struct v86_frame hw = cpu;
    uint8_t isr_before = gv->monitor.pic[0].isr, depth_before = (uint8_t)gv->dpmi.depth;
    uint16_t cs_before = (uint16_t)cpu.tf.cs; uint32_t eip_before = cpu.tf.eip; bool pm_before = !(cpu.tf.eflags & V86_VM);
    hw.tf.vector = vector; hw.tf.err = err; fake_cr2 = cr2;
    lean_diag(&hw);
    struct exit_site *site = site_of(&hw);
    unsigned cost = getenv("GUEST_COSTS") || t23_doomfs2 ? replay_cause(&hw) : 13;
    uint64_t begin = getenv("GUEST_COSTS") ? replay_clock() : 0;
    g_current = gv->task; gv->continuation = 0x12345678; cpu_flags = 0;
    unsigned forced = gv->perf.if_enable[DOSVM_IF_FORCED];
    if (guest_perf && vector == 13 && !err && !(hw.tf.eflags & V86_VM)) {
        uint8_t op;
        if (!dosvm_read(gv, dpmi_fault_linear(gv, &hw), &op, 1) && op == 0xFA) {
            last_cli = hw; last_cli_seed_cs = gv->dpmi.decode_cs;
            last_cli_seed_ip = gv->dpmi.decode_eip; last_cli_depth = gv->dpmi.depth;
        }
    }
    traps++;
    if (vector == 1) {
        const char *owner = dosvm_step_owner(gv, &cpu, dpmi_debug_status(gv, debug_dr6));
        db_owner_count(owner);
        if (!strcmp(owner, "rm_ss") || !strcmp(owner, "rm_irq")) db_rm++;
        else if (!strcmp(owner, "pm_flags")) db_flags++;
        else if (!strcmp(owner, "pm_return") || !strcmp(owner, "pm_checkpoint")) {
            db_return++;
            if (!strcmp(owner, "pm_checkpoint")) db_return_breakpoint++;
            else db_return_tf++;
        }
        else db_other++;
    }
    if (setjmp(idle_return)) { g_current = &caller; sti(); return; }
    /* The runner has no cpu_path_clock, so dosvm_perf_task_clock reads the
     * same host clock: its reads are the two per VGA register byte written
     * (dosvm_vga_port) and per dirty collection (video_collect). */
#ifndef FX27_HEAD_BASELINE
    uint32_t lean_before = gv->perf.lean_exits;
#endif
    uint64_t calls = host_clock_calls, harvest = gv->perf.harvest_cycles, ports = 0, invlpgs = invlpg_calls;
    uint64_t plain0 = host_plain_calls;
#ifndef FX27_HEAD_BASELINE
    uint32_t fast_before = gv->perf.fast_exits;
#endif
    uint32_t remaps0 = gv->perf.port_remaps;
    for (unsigned i = 0; i < DOSVM_VGA_REGS; i++) ports += gv->perf.port_count[i];
    bool saved_fullscreen = gv->fullscreen;
    if (t23_doomfs2 && t23_fullscreen && vector == 13 && !err && (cost == 4 || cost == 8 || cost == 10))
        gv->fullscreen = true;
    /* fx-doomwin: trap_dispatch offers a VM's #GP to dosvm_trap_fast first
     * (GUEST_NO_FAST=1: fx-27's lean path alone, for A/B replays). */
    if (!setjmp(guest_return)) {
#ifndef FX27_HEAD_BASELINE
        if (getenv("GUEST_NO_FAST") || !dosvm_trap_fast(&hw.tf))
#endif
            CHECK(dosvm_trap(&hw.tf));
        cpu = hw;
    }
    else cpu = gv->frame;
    gv->fullscreen = saved_fullscreen;
    t23_charge();
    uint64_t after = 0;
    for (unsigned i = 0; i < DOSVM_VGA_REGS; i++) after += gv->perf.port_count[i];
    uint64_t path = 2 * (after - ports) + (gv->perf.harvest_cycles != harvest ? 2 : 0), total = host_clock_calls - calls;
    if (path > total) path = total;
#ifndef FX27_HEAD_BASELINE
    t23x_lean_exit = gv->perf.lean_exits != lean_before;
#endif
#ifndef FX27_HEAD_BASELINE
    t23x_fast_exit = gv->perf.fast_exits != fast_before;
#endif
    t23_charge_calls(total - path, path, host_plain_calls - plain0);
    if (site) { site->count++; site->fast += t23x_fast_exit; site->lean += t23x_lean_exit && !t23x_fast_exit; }
    if (gv->perf.cause == DOSVM_COST_IO && gv->perf.io_valid && opl_alias(gv->perf.io_port)) opl_port_exits++;
    if (gv->perf.cause == DOSVM_COST_PM_FLAGS && vector == 13) {
        pmf_exits++; pmf_fast += t23x_fast_exit; pmf_lean += t23x_lean_exit && !t23x_fast_exit;
    }
    if (isr_ring_on && (gv->monitor.pic[0].isr != isr_before || gv->dpmi.depth != depth_before)) {
        isr_ring[isr_ring_pos++ % ISR_RING] = (struct isr_event){g_ticks, eip_before, cs_before, (uint8_t)vector,
            isr_before, gv->monitor.pic[0].isr, gv->monitor.pic[0].irr, depth_before, (uint8_t)gv->dpmi.depth,
            pm_before, gv->monitor.vif};
    }
    /* fx-doswin3: the exit's hardware round trip (fault delivery, entry
     * stub, IRET), outside the monitor's own stamps, and each INVLPG at
     * the caller's T23 prices (GUEST_T23_TRAP_NS, GUEST_T23_INVLPG_NS). */
    if (t23_model && t23_fx27 && (t23_trap_ns || t23_invlpg_ns || t23_xchg_ns)) {
        /* Full screen: the hardware aperture has no window PTEs to swap. */
        double invalidate = t23_fullscreen ? 0 : (double)(invlpg_calls - invlpgs) * t23_invlpg_ns +
            (double)(gv->perf.port_remaps - remaps0) * 16.0 * t23_xchg_ns;
        double extra = t23_trap_ns + invalidate;
        t23_trap_total_ns += t23_trap_ns; t23_invlpg_total_ns += invalidate;
        t23_monitor += (uint64_t)(extra * guest_slice / 1000000.0);
    }
    if (guest_perf && gv->perf.if_enable[DOSVM_IF_FORCED] != forced)
        printf("isr_forced cli=%04x:%08x ss:sp=%04x:%08x depth=%u seed=%04x:%08x at=%04x:%08x\n",
               last_cli.tf.cs, last_cli.tf.eip, last_cli.tf.user_ss, last_cli.tf.user_esp,
               last_cli_depth, last_cli_seed_cs, last_cli_seed_ip, hw.tf.cs, hw.tf.eip);
    if (getenv("GUEST_COSTS")) {
        if ((hw.tf.eflags & V86_VM) != (cpu.tf.eflags & V86_VM)) cost = 5;
        replay_cost[cost]++;
        replay_ns[cost] += replay_clock() - begin;
    }
    g_current = &caller; sti();
}
static bool stopped(void) { return gv->info.state >= DOSVM_STOPPING; }
/* f3-09 startup replay: reach the application's unchained graphics and
 * two page flips with a running PM timer. This is not a timedemo verdict. */
static uint32_t startup_irqs;
static unsigned restore_edges;
static bool video_started(void)
{
    struct dosvm_video_info video;
    return dosvm_video_info(gv->info.key, &video) && video.mode == 0x13 && video.unchained &&
        video.starts >= 2 && gv->dpmi.stats.irqs_pm - startup_irqs >= 10;
}
static int perf_row(void *arg, unsigned y, const void *pixels, unsigned bytes)
{ (void)arg; (void)y; (void)pixels; (void)bytes; return 0; }
/* fx-doswin3 GUEST_T23_PRESENT=KERNEL,DOSBOX,DESKTOP,FRAME (with the T23
 * model, window only): the presentation pipeline as two stages that run
 * beside the VM, each charged as off-CPU time.
 * 1. The DOS Box presenter loop. Its WAIT_PRESENT wake mirrors
 *    dosvm_client.c present_events (the video event, including the shared
 *    dosvm_present_store_wake rule and both cadences) and PRESENT_BANDS the
 *    same bookkeeping around the production dosvm_vga_present, whose rows
 *    go to a host copy of the shared VM surface with put_row's comparison
 *    (a row proven by an exact index difference is written without
 *    comparing). It runs GUEST_T23_PRESENT_DELAY ms after the event (the
 *    trial's WAIT dispatch delay). A wake costs PRESENT_WAKE_US (WAIT,
 *    STATUS and PRESENT system calls, the harvest), a changed frame its
 *    written rows x (KERNEL + DOSBOX) ns; then it sends the damage and
 *    waits again (dosbox.c never waits for the desktop).
 * 2. The desktop composes and presents the latest damage: FRAME us plus
 *    rows x DESKTOP ns. Damage that arrives while it is busy coalesces
 *    (the frames in between are never shown); a composed frame is a
 *    visible frame.
 * Each stage drains at most its share of every millisecond: the DOS Box
 * GUEST_T23_PRESENT_SHARE (default 0.20, its turns beside a focused VM's
 * eight of ten ticks), the desktop GUEST_T23_DESKTOP_SHARE (default 0.25,
 * the f1-98 desktop group share). The stage prices are the caller's
 * (window_parity.py); the wake, row and frame counts are the production
 * code's. Not hardware evidence. */
#define PRESENT_WAKE_US 60.0
/* fx-doswin3 round 3: GUEST_T23_ACK models the DOS Box's composed
 * acknowledgement (dosbox.c, at most DOSBOX_ACK_MS = 100 ms of waiting).
 * 1: after handing a frame to the desktop it converts the next one only once
 * the desktop has shown it (no overlap of the two stages). 2 (production):
 * a frame carries the marker when none is outstanding; the DOS Box may
 * convert one more frame, then waits for the marker's answer, so it is at
 * most one frame ahead of the desktop. GUEST_T23_DESKTOP_HZ (default 60) is
 * the desktop's frame cadence (compositor.c: a frame starts at least
 * DESK_FRAME_NS, 1/60 s, after the previous one started). */
static unsigned t23_ack;
static double t23_desktop_slot_us = 1e6 / 60.0;
static bool ack_wait, pending_ack, desktop_frame_ack;
static unsigned ack_unmarked;
static uint64_t ack_since, desktop_next_us, ack_timeouts;
static double PRESENT_SHARE = 0.20, DESKTOP_SHARE = 0.25;
static bool t23_present;
static double t23_present_row_ns, t23_present_frame_ns, t23_desktop_row_ns;
static unsigned t23_present_delay;
static uint32_t *present_surface;
static uint64_t present_frames, present_rows, present_wakes, present_wake_at, desktop_frames, desktop_rows;
static double present_charged_ns, present_debt_ns, desktop_debt_ns;
static unsigned desktop_pending, present_handoff;
static struct { bool observed, pending, waiting; uint32_t changes, display, starts, vbe; uint16_t mode; } present_seen;
struct present_target { bool force; unsigned written; };
static int present_put_row(void *arg, unsigned y, const void *pixels, unsigned bytes)
{
    struct present_target *t = arg;
    CHECK(y < DOSVM_VIDEO_HEIGHT && bytes == DOSVM_VIDEO_WIDTH * 4);
    uint32_t *row = present_surface + (size_t)y * DOSVM_VIDEO_WIDTH;
    if (!t->force && !gv->video_row_proven && !memcmp(row, pixels, bytes)) return 1;
    memcpy(row, pixels, bytes);
    t->written++;
    return 0;
}
#ifdef DOSVM_FLIP_HOLD_MS
#define present_store_wake(v) dosvm_present_store_wake((v), g_ticks)
#else
#define present_store_wake(v) true          /* sources before fx-doswin3 round 2 */
#endif
static bool present_video_event(void)
{
    struct dosvm *v = gv;
    return !v->fullscreen && !v->fullscreen_hold && deadline_passed(v->present_due_us / 1000u) &&
        (!v->video_presented || (!v->vbe_mode && v->video_geometry.text) || deadline_passed(v->video_due_us / 1000u)) &&
        (present_seen.pending || !present_seen.observed ||
         (present_store_wake(v) && present_seen.changes != v->vga.changes) ||
         present_seen.display != v->vga.display_changes || present_seen.starts != v->video_starts ||
         present_seen.mode != v->vbe_mode || present_seen.vbe != v->present_vbe_changes);
}
static double drain(double *debt, double share)
{
    double take = *debt < share * 1e6 ? *debt : share * 1e6;
    *debt -= take;
    t23_off += (uint64_t)(take * guest_slice / 1000000.0);
    t23_off_total_ns += take;
    return take;
}
static void t23_present_tick(void)
{
    struct dosvm *v = gv;
    /* Stage 2: the desktop composes the latest damage it was given. */
    if (desktop_debt_ns > 0) drain(&desktop_debt_ns, DESKTOP_SHARE);
    if (desktop_debt_ns <= 0 && desktop_frame_ack) { ack_wait = false; desktop_frame_ack = false; ack_unmarked = 0; }
    if (desktop_debt_ns <= 0 && desktop_pending && (double)g_ticks * 1000.0 >= (double)desktop_next_us) {
        double ns = t23_present_frame_ns + (double)desktop_pending * t23_desktop_row_ns;
        desktop_debt_ns += ns; present_charged_ns += ns;
        desktop_frames++; desktop_rows += desktop_pending; desktop_pending = 0;
        desktop_frame_ack = pending_ack; pending_ack = false;
        desktop_next_us = g_ticks * 1000u + (uint64_t)t23_desktop_slot_us;
    }
    /* Stage 1: the DOS Box loop. */
    if (present_debt_ns > 0) {
        drain(&present_debt_ns, PRESENT_SHARE);
        if (present_debt_ns > 0) return;          /* still converting/painting */
    }
    if (present_handoff) {                        /* DESK_DAMAGE sent: coalesced if busy */
        if (present_handoff > desktop_pending) desktop_pending = present_handoff;
        present_handoff = 0;
        if (t23_ack && !ack_wait) { pending_ack = ack_wait = true; ack_since = g_ticks; ack_unmarked = 0; }
        else if (t23_ack) ack_unmarked++;
    }
    if (ack_wait && (t23_ack == 1 || ack_unmarked)) {   /* the composed acknowledgement */
        if (g_ticks - ack_since < 100) return;
        ack_wait = pending_ack = desktop_frame_ack = false; ack_unmarked = 0; ack_timeouts++;
    }
    if (!present_seen.waiting) {
        if (!present_video_event()) return;
        present_seen.waiting = true; present_wake_at = g_ticks + t23_present_delay;
    }
    if (g_ticks < present_wake_at) return;
    present_seen.waiting = false;
    if (!present_video_event()) return;           /* as WAIT re-evaluates on return */
    /* wait_present: the VIDEO event's marks and the WAIT cadence. */
    present_seen.pending = true; present_seen.observed = true;
    present_seen.changes = v->vga.changes; present_seen.display = v->vga.display_changes;
    present_seen.starts = v->video_starts; present_seen.mode = v->vbe_mode; present_seen.vbe = v->present_vbe_changes;
    v->present_due_us = dosvm_vga_next_due(v->present_due_us, dosvm_vga_period_us(v, g_ticks), g_ticks);
    /* PRESENT_BANDS */
    struct present_target target = {.force = !v->video_presented};
    struct ciuki_rect damage;
    uint32_t samples = v->present_samples;
    int e = dosvm_vga_present(v, present_put_row, &target, g_ticks, &damage);
    if (e >= 0 && v->present_samples != samples) {
        present_seen.pending = false;
        v->present_due_us = v->video_due_us; v->present_sample_due_us = v->video_due_us;
    }
    double ns = PRESENT_WAKE_US * 1000.0;
    present_wakes++;
    if (e > 0 && target.written) {
        ns += (double)target.written * t23_present_row_ns;
        present_frames++; present_rows += target.written;
        present_handoff = target.written;
    }
    present_charged_ns += ns; present_debt_ns += ns;
}
/* The presenter progresses on every simulated millisecond, whether the VM
 * spent it in guest code, in the monitor or off the CPU: its own work is
 * charged as off-CPU time above. */
static void t23_present_service(void)
{
    struct task *saved = g_current;
    if (guest_perf) dosvm_task_switch(&caller);
    uint32_t space = cpu_cr3; cpu_cr3 = 0;   /* the DOS Box's own space */
    t23_present_tick();
    cpu_cr3 = space;
    if (guest_perf) dosvm_task_switch(saved == &caller ? &caller : gv->task);
    g_current = saved;
}
static uint64_t t23_desktop_stretch(void);
static uint64_t t23_off_us(void)
{
    if (t23_doomfs2) {
        /* Measured ~30% off CPU, with a 4 ms stretch; do not charge those
         * four milliseconds twice. The guest and device clocks continue. */
        unsigned phase = (unsigned)(g_ticks % 100);
        return phase == 50 ? 4000 : phase >= 51 && phase <= 54 ? 0 : 274;
    }
    return 40 + (g_ticks % 10 == 0 ? 1200 : 0) + t23_desktop_stretch();
}
/* fx-war2intro GUEST_PLAY_FPS=1: the replay's frame-rate meter. Every
 * other simulated millisecond of a mode 13h screen the 64000-byte aperture
 * is compared with the previous sample (host-side dosvm_read: no presenter,
 * dirty-tracking or monitor state changes, no charged time). A frame starts
 * at a changed sample after an unchanged one: a movie player's blit spans
 * at most a few samples, so the count is its frames shown. */
static bool play_fps;
static uint8_t fps_prev[64000], fps_now[64000];
static bool fps_valid, fps_changing;
static uint64_t fps_frames, fps_changed, fps_samples, fps_last_at, fps_gap_max, fps_gap_sum, fps_gaps;
static uint64_t profile_base;
static void fps_sample(void)
{
    uint8_t mode = 0;
    if (gv->vbe_mode || dosvm_read(gv, 0x449, &mode, 1) || mode != 0x13 ||
        dosvm_read(gv, 0xA0000, fps_now, sizeof(fps_now))) { fps_valid = false; fps_changing = false; return; }
    fps_samples++;
    bool changed = fps_valid && memcmp(fps_now, fps_prev, sizeof(fps_now));
    if (changed && getenv("GUEST_PLAY_FPS_LOG")) {
        unsigned diff = 0, nonzero = 0, x0 = 320, y0 = 200, x1 = 0, y1 = 0;
        for (unsigned i = 0; i < sizeof(fps_now); i++) {
            nonzero += fps_now[i] != 0;
            if (fps_now[i] == fps_prev[i]) continue;
            diff++;
            unsigned x = i % 320, y = i / 320;
            if (x < x0) x0 = x; if (x > x1) x1 = x; if (y < y0) y0 = y; if (y > y1) y1 = y;
        }
        printf("H61 FPSLOG t=%llu new=%u diff=%u nonzero=%u box=%u,%u-%u,%u\n", (unsigned long long)(g_ticks - profile_base),
               !fps_changing, diff, nonzero, x0, y0, x1, y1);
    }
    if (changed) {
        fps_changed++;
        if (!fps_changing) {
            fps_frames++;
            if (fps_last_at) {
                uint64_t gap = g_ticks - fps_last_at;
                fps_gap_sum += gap; fps_gaps++;
                if (gap > fps_gap_max) fps_gap_max = gap;
            }
            fps_last_at = g_ticks;
        }
    }
    fps_changing = changed;
    if (!fps_valid || changed) memcpy(fps_prev, fps_now, sizeof(fps_now));
    fps_valid = true;
}
/* fx-war2intro GUEST_PLAY_PROFILE=FROM-TO (simulated ms of the play run):
 * the guest's CS:EIP (16-byte buckets) at every guest timer tick in that
 * span, the instruction-weighted profile printed at the end of the run. */
static uint64_t profile_from = UINT64_MAX, profile_to, profile_base;
static struct { uint16_t cs; uint8_t pm; uint32_t eip; uint32_t hits; } profile[4096];
static unsigned profile_samples;
static struct { uint32_t ret, hits; } profile_ret[1024];
static void profile_stack(void)
{
    /* Return addresses on the flat client stack: dwords whose preceding five
     * bytes are a CALL rel32 (E8) in the flat code range. Heuristic. */
    struct dpmi_seg ss;
    if (!(cpu.tf.eflags & V86_VM) && dpmi_seg(gv, (uint16_t)cpu.tf.user_ss, &ss) && ss.big) {
        uint32_t seen[64]; unsigned n = 0;
        for (unsigned i = 0; i < 256; i++) {
            uint32_t value = 0; uint8_t call = 0;
            if (dosvm_read(gv, ss.base + cpu.tf.user_esp + 4 * i, &value, 4)) break;
            if (value < 0x200005 || value >= 0x270000 || dosvm_read(gv, value - 5, &call, 1) || call != 0xE8) continue;
            bool dup = false;
            for (unsigned j = 0; j < n; j++) dup |= seen[j] == value;
            if (dup || n == 64) continue;
            seen[n++] = value;
            unsigned h = (value * 2654435761u) >> 22;
            for (unsigned k = 0; k < 1024; k++, h = (h + 1) & 1023) {
                if (!profile_ret[h].hits) profile_ret[h].ret = value;
                if (profile_ret[h].ret == value) { profile_ret[h].hits++; break; }
            }
        }
    }
}
/* fx-war2intro GUEST_PLAY_W2PROBE=1: the pinned Warcraft II demo v1.20's
 * Smacker player (WAR2.EXE object 1, flat CS 01F7h; read-only, nothing is
 * patched). Its frame loop (0x20B96C) decodes a frame (0x23C840: the frame
 * count at movie+764h, frames dropped for lateness at +768h), then polls
 * GetEvent (0x1FC164: CLI/STI, Watcom clock() = INT 21h AH=2Ch) and its
 * wait (0x23B650) until the Miles sample position (0x229850: Miles timer
 * ticks at 2602C8h interpolated with an 8254 latch read, from the last DMA
 * block's base) reaches the frame's audio time. The handles come from the
 * stack frame of that position call: [ESP+8] the movie, [ESP+10h] the
 * sample, [ESP+0Ch] the return 0x23B69B. One line each 100 simulated ms. */
static uint32_t w2_movie, w2_sample;
static bool w2_on;
static void w2_probe(void)
{
    if (!w2_on || w2_movie || (cpu.tf.eflags & V86_VM) ||
        cpu.tf.eip < 0x229857 || cpu.tf.eip > 0x2298f0) return;
    struct dpmi_seg ss;
    uint32_t frame[5] = {0};
    if (!dpmi_seg(gv, (uint16_t)cpu.tf.user_ss, &ss) || dosvm_read(gv, ss.base + cpu.tf.user_esp, frame, sizeof(frame))) return;
    if (frame[3] != 0x23b69b) return;
    w2_movie = frame[2]; w2_sample = frame[4];
}
static void w2_print(void)
{
    uint32_t ticks = 0, index = 0, sample = 0, m[3] = {0};
    (void)dosvm_read(gv, 0x2602c8, &ticks, 4);
    /* The movie object is reused; follow its current audio track. */
    if (!dosvm_read(gv, w2_movie + 0x728, &index, 4) && index < 8 &&
        !dosvm_read(gv, w2_movie + 0x70c + 4 * index, &sample, 4) && sample) w2_sample = sample;
    uint32_t f[0x268 / 4] = {0};
    (void)dosvm_read(gv, w2_sample, f, sizeof(f));
    (void)dosvm_read(gv, w2_movie + 0x0c, &m[0], 4);
    (void)dosvm_read(gv, w2_movie + 0x764, &m[1], 4);
    (void)dosvm_read(gv, w2_movie + 0x768, &m[2], 4);
    /* 0x229850's estimate without the 8254 phase (Miles ticks at 200 Hz). */
    uint32_t ms = ticks * 5, pos = f[0x244 / 4];
    if (ms >= f[0x25c / 4] && f[0x260 / 4]) {
        uint32_t el = ms - f[0x25c / 4];
        pos += el >= f[0x260 / 4] ? f[0x264 / 4] : (uint32_t)((uint64_t)f[0x264 / 4] * el / f[0x260 / 4]);
        if (pos > f[0x28 / 4]) pos = f[0x28 / 4];
    }
    printf("H61 W2 t=%llu ail_ms=%u pos=%u target=%u frames=%u done=%u dropped=%u vram=%llu\n",
           (unsigned long long)(g_ticks - profile_base), ms, pos, f[0x20 / 4] >> 7, m[0], m[1], m[2],
           (unsigned long long)vram_write_bytes);
}
static void profile_sample(void)
{
    w2_probe();
    if (profile_from == UINT64_MAX || !profile_base) return;
    uint64_t t = g_ticks - profile_base;
    if (t < profile_from || t >= profile_to) return;
    profile_stack();
    uint32_t eip = cpu.tf.eip & ~15u;
    uint16_t cs = (uint16_t)cpu.tf.cs;
    uint8_t pm = !(cpu.tf.eflags & V86_VM);
    unsigned h = (eip ^ (eip >> 12) ^ cs ^ pm) & 4095;
    for (unsigned i = 0; i < 4096; i++, h = (h + 1) & 4095) {
        if (!profile[h].hits) { profile[h].cs = cs; profile[h].pm = pm; profile[h].eip = eip; }
        if (profile[h].cs == cs && profile[h].eip == eip && profile[h].pm == pm) { profile[h].hits++; profile_samples++; return; }
    }
}
static void profile_print(void)
{
    if (profile_from == UINT64_MAX) return;
    printf("H61 PROFILE samples=%u from=%llu to=%llu\n", profile_samples, (unsigned long long)profile_from,
           (unsigned long long)profile_to);
    for (unsigned rank = 0; rank < 30; rank++) {
        unsigned best = 4096;
        for (unsigned i = 0; i < 4096; i++)
            if (profile[i].hits && (best == 4096 || profile[i].hits > profile[best].hits)) best = i;
        if (best == 4096) break;
        uint8_t code[16] = {0};
        if (profile[best].pm) {
            struct dpmi_seg seg;
            if (dpmi_seg(gv, profile[best].cs, &seg)) (void)dosvm_read(gv, seg.base + profile[best].eip, code, 16);
        } else (void)dosvm_read(gv, ((uint32_t)profile[best].cs << 4) + (profile[best].eip & 0xFFFF), code, 16);
        printf("H61 PROFILE rank=%u %s=%04x:%08x hits=%u bytes=", rank + 1, profile[best].pm ? "pm" : "rm",
               profile[best].cs, profile[best].eip, profile[best].hits);
        for (unsigned i = 0; i < 16; i++) printf("%02x", code[i]);
        printf("\n");
        profile[best].hits = 0;
    }
    for (unsigned rank = 0; rank < 40; rank++) {
        unsigned best = 1024;
        for (unsigned i = 0; i < 1024; i++)
            if (profile_ret[i].hits && (best == 1024 || profile_ret[i].hits > profile_ret[best].hits)) best = i;
        if (best == 1024) break;
        printf("H61 PROFILE caller rank=%u ret=%08x hits=%u\n", rank + 1, profile_ret[best].ret, profile_ret[best].hits);
        profile_ret[best].hits = 0;
    }
}
static void guest_timer_tick(void)
{
    g_ticks++;
    if (play_fps && !(g_ticks & 1)) fps_sample();
    profile_sample();
    static uint64_t w2_last;
    if (w2_movie && g_ticks - w2_last >= 100) { w2_last = g_ticks; w2_print(); }
    if (guest_perf) perf_phase(gv, 2);
    host_clock_tick();
    deliver(0x20, 0, 0);        /* the host's 1 kHz timer IRQ: a delivery point */
    if (t23_present && !t23_fullscreen) t23_present_service();
    else if (guest_perf && !(g_ticks % 16)) {
        dosvm_task_switch(&caller);
        struct ciuki_rect damage;
        /* Time one whole sample, outside production accounting.
         * Per-yield clocks would dominate the cheap row groups. */
        uint64_t presenter_begin = replay_clock();
        dosvm_vga_present(gv, perf_row, 0, g_ticks, &damage);
        uint64_t elapsed = replay_clock() - presenter_begin;
        if (elapsed > presenter_sample_max) presenter_sample_max = elapsed;
        dosvm_task_switch(gv->task);
    }
    if (t23_model) {
        uint64_t off_us = t23_off_us();
        t23_off += off_us * guest_slice / 1000;
        t23_off_total_ns += off_us * 1000.0;
    }
}
/* fx-16: consume owed monitor and off-CPU time before the guest runs on.
 * A tick inside monitor time interrupts the VM's kernel code (sampled as
 * running, no trap); a tick inside off-CPU time interrupts another task. */
/* The generic desktop stretch: 7 ms of every 100 ms (fx-16). fx-doswin3:
 * GUEST_T23_STRETCH_SPLIT=1 spreads it as 1.75 ms every 25 ms, as trial
 * 5bb73dba's [kernel] stretch_max_ms records bound continuous non-VM
 * stretches at 1-4 ms; one 7 ms block re-entered DMX's 7.1 ms timer service
 * four deep in the DOOM replay (its return without EOI, f3-12, stalled
 * IRQ0 in service), which the trial's DOOM banks never show. */
static bool t23_stretch_split;
static uint64_t t23_desktop_stretch(void)
{
    if (t23_stretch_split) return g_ticks % 25 == 12 ? 1750 : 0;
    return g_ticks % 100 == 50 ? 7000 : 0;
}
static void t23_settle(void)
{
    /* GUEST_SIM_CLOCK: owed monitor time is monitor phase on the VM's
     * clock and off-CPU time is another task's (the VM descheduled), so the
     * production foreground clock (pit_foreground_ready, the IRQ 0 gate)
     * sees what the T23 would. */
    int state = 0; /* 0 guest, 1 monitor, 2 descheduled */
    while (t23_model && (t23_monitor || t23_off) && !stopped()) {
        bool off = !t23_monitor;
        uint64_t *debt = off ? &t23_off : &t23_monitor;
        if (sim_clock && state != (off ? 2 : 1)) {
            if (state == 2) dosvm_task_switch(gv->task);
            if (off) dosvm_task_switch(&caller); else perf_phase(gv, 2);
            state = off ? 2 : 1;
        }
        if (*debt < slice_left) { slice_left -= (unsigned)*debt; *debt = 0; continue; }
        *debt -= slice_left; slice_left = guest_slice;
        g_ticks++;
        g_current = off ? &caller : gv->task;
        host_clock_tick();
        g_current = gv->task;
        if (t23_present && !t23_fullscreen) t23_present_service();
        uint64_t off_us = t23_off_us();
        t23_off += off_us * guest_slice / 1000;
        t23_off_total_ns += off_us * 1000.0;
    }
    if (state == 2) dosvm_task_switch(gv->task);
    if (state) perf_phase(gv, 1);
}
/* Run until done() or the VM stops or the instruction budget runs out. */
static int run(uint64_t budget, bool (*done)(void))
{
    if (guest_perf) { dosvm_task_switch(gv->task); perf_phase(gv, 1); }
    while (budget && !stopped()) {
        if (done && done()) return 1;
        if (waiting_input) return 2;
        struct gcpu_state s;
        struct gcpu_event ev;
        to_state(&s);
        static unsigned steps;
        if (trace && gv->dpmi.stats.terminations && steps < 4000 && !s.pm) {
            steps++;
            uint8_t b[4] = {0}; dosvm_read(gv, ((uint32_t)s.cs << 4) + (s.eip & 0xFFFF), b, 4);
            printf("    step %04x:%04x %02x %02x %02x %02x ax=%04x bx=%04x cx=%04x dx=%04x si=%04x di=%04x bp=%04x sp=%04x:%04x ds=%04x es=%04x fl=%04x\n",
                   s.cs, s.eip & 0xFFFF, b[0], b[1], b[2], b[3], s.eax & 0xFFFF, s.ebx & 0xFFFF, s.ecx & 0xFFFF, s.edx & 0xFFFF,
                   s.esi & 0xFFFF, s.edi & 0xFFFF, s.ebp & 0xFFFF, s.ss, s.esp & 0xFFFF, s.ds, s.es, s.eflags & 0xFFFF);
        }
        unsigned n = slice_left;
        g_current = gv->task; /* guest execution/ticks belong to the VM */
        if (ring_on < 0) ring_on = getenv("GUEST_RING") != 0;
        if (ring_on && s.pm) {
            n = 1;
            struct ring_entry *r = &ring[ring_pos++ % RING];
            r->s = s;
            dosvm_read(gv, dpmi_fault_linear(gv, &cpu), r->b, sizeof(r->b));
            r->depth = gv->dpmi.depth;
        }
        int rc = gcpu_run(&s, n, &ev);
        uint64_t retired = 0;   /* guest instructions the monitor retired in this exit */
        from_state(&s);
        if (!s.pm && s.ss == DPMI_RSTACK_SEG && (s.esp & 0xFFFF) < rstack_low) rstack_low = s.esp & 0xFFFF;
        instructions += ev.executed;
        budget = ev.executed >= budget ? 0 : budget - ev.executed;
        if (rc != GCPU_BUDGET) {
            quake_exec_trap(&ev);
            trace_trap(&ev);
            dpmi_trace_before(&ev);
            bool was_pm = frame_pm();
            /* DR6 is sticky until arch_debug_take clears it. Disabled
             * breakpoint comparisons are permitted alongside BS (SDM
             * 18.2.3); opt in for replay without altering the guest image. */
            debug_dr6 |= ev.dr6;
            const char *restore_pc = getenv("GUEST_IRQ0_RESTORE");
            if (restore_pc && !restore_edges && s.pm && ev.vector == 1 &&
                (ev.dr6 & (1u << 14)) && gv->dpmi.if_armed &&
                s.eip == strtoul(restore_pc, 0, 0)) {
                uint64_t edges = gv->pit.edges;
                dosvm_pit_advance(gv, 8);
                restore_edges++;
                printf("restore edge: pc=%04x:%08x vif=%u armed=%u irr=%02x isr=%02x edges=%llu->%llu\n",
                       s.cs, s.eip, gv->monitor.vif, gv->dpmi.if_armed,
                       gv->monitor.pic[0].irr, gv->monitor.pic[0].isr,
                       (unsigned long long)edges, (unsigned long long)gv->pit.edges);
            }
            const char *unused = getenv("GUEST_DR6_UNUSED");
            if (unused && (ev.dr6 & 0x4000)) {
                uint32_t bits = (uint32_t)strtoul(unused, 0, 0) & 15;
                for (unsigned j = 0; j < 4; j++)
                    if (debug_dr7 & (1u << (2 * j))) bits &= ~(1u << j);
                debug_dr6 |= bits;
            }
            i21_observe(&ev);
            if (ev.vector == 14 && aperture(ev.cr2, 1) && aperture_fault_present) ev.err |= 1;
            aperture_fault_present = false;
            if (ev.vector == 14 && protect_fault_present) { ev.err |= 1; ev.cr2 = protect_fault_cr2; }
            protect_fault_present = false;
            uint32_t burst_before = gv->video_burst;
            deliver(ev.vector, ev.err, ev.cr2);
            retired = gv->video_burst - burst_before;
            dpmi_trace_after();
            t23_settle();
            if (quake_exec_mode && quake_alias_calls && !quake_alias_returned &&
                frame_pm() && cpu.tf.cs == quake_alias_cs && cpu.tf.eip == quake_alias_ip &&
                !(cpu.tf.eflags & V86_CF)) {
                struct dpmi_seg source, alias;
                CHECK(dpmi_seg(gv, cpu.tf.ds, &source) && dpmi_seg(gv, cpu.tf.eax, &alias));
                CHECK(!alias.code && alias.writable && alias.base == source.base && alias.limit == source.limit);
                quake_alias_returned = true;
            }
            if (trace && was_pm != frame_pm())
                printf("    trace switch -> %s %04x:%08x ss:sp=%04x:%08x depth=%u\n", frame_pm() ? "PM" : "V86",
                       cpu.tf.cs & 0xFFFF, cpu.tf.eip, cpu.tf.user_ss & 0xFFFF, cpu.tf.user_esp, gv->dpmi.depth);
        }
        if (stopped() || unexpected) break;
        if (ev.executed >= slice_left && !(rc == GCPU_BUDGET && ev.ss_shadow)) {
            slice_left = guest_slice;
            guest_timer_tick();
            t23_settle();
        } else if (ev.executed < slice_left) slice_left -= ev.executed ? ev.executed : (rc == GCPU_BUDGET ? 1 : 0);
        else slice_left = 1;            /* MOV SS shadow: the timer waits one instruction */
        /* fx-redsd: the instruction clock also counts the guest
         * instructions the monitor retired for the guest inside this exit
         * (dosvm_vga_dac_burst, video_burst: v->video_burst). On the
         * machine they take real time and a burst ends at the next host
         * tick (dac_replay_allowed: g_ticks == tick); here g_ticks advances
         * only from this clock, so an uncharged burst froze guest time.
         * fx-dosvga (cea1c64bc) extended the DAC burst to 3DAh status
         * reads: a retrace wait (IN/TEST/Jcc on 3DAh until the vertical
         * blank due at a later tick) then retired up to DAC_BURST_INSN
         * polls per exit while the clock moved by the two or three
         * instructions x86emu ran between exits, and the Warcraft II demo's
         * VGA/VBE retrace waits took minutes of host time per frame
         * (run_dos_extenders.sh war2-ems timed out from 2026-11-08 on). The
         * charge follows the exit, as a burst of up to 8192 instructions
         * may span the 4000-instruction tick. */
        while (retired && !stopped()) {
            if (retired < slice_left) { slice_left -= (unsigned)retired; break; }
            retired -= slice_left;
            slice_left = guest_slice;
            guest_timer_tick();
            t23_settle();
        }
    }
    return done && done() ? 1 : waiting_input ? 2 : stopped() ? -1 : 0;
}
static bool prompt(void)
{
    const uint16_t *text = dosvm_text(gv, 0);
    for (unsigned row = 0; row < 25; row++) {
        bool drive = false;
        for (unsigned col = 0; col < 80; col++) {
            unsigned i = row * 80 + col;
            if (col < 78 && (uint8_t)text[i] == 'C' && (uint8_t)text[i + 1] == ':' && (uint8_t)text[i + 2] == '\\') drive = true;
            if (drive && (uint8_t)text[i] == '>') return true;
        }
    }
    return false;
}
static bool booted(void) { return gv->info.dos_ready && prompt(); }
static bool verdict(void) { return gv->info.verdict_done; }
static void screen_of(const uint16_t *text, const char *prefix)
{
    for (unsigned row = 0; row < 25; row++) {
        char line[81]; unsigned len = 0;
        for (unsigned col = 0; col < 80; col++) {
            uint8_t ch = (uint8_t)text[row * 80 + col];
            line[col] = ch >= 32 && ch < 127 ? (char)ch : '.';
            if (ch > 32 && ch < 127) len = col + 1;
        }
        line[len] = 0;
        if (len) printf("  %s %s\n", prefix, line);
    }
}
static void screen(void) { screen_of(dosvm_text(gv, 0), "|"); }
/* f3-06: does the screen latched at the verdict line hold text? */
static bool latched_has(const char *text)
{
    const uint16_t *cells = dosvm_verdict_text(gv);
    if (!cells || !text) return false;
    size_t n = strlen(text);
    for (unsigned row = 0; row < 25; row++) {
        char line[81];
        for (unsigned col = 0; col < 80; col++) line[col] = (char)(uint8_t)cells[row * 80 + col];
        line[80] = 0;
        for (unsigned col = 0; col + n <= 80; col++) if (!memcmp(line + col, text, n)) return true;
    }
    return false;
}
static void fault_dump(void)
{
    if (!stopped()) return;
    ring_dump();
    const struct v86_frame *f = &gv->frame;
    uint8_t code[12] = {0};
    dosvm_read(gv, gv->info.fault_eip, code, sizeof(code));
    printf("  stop: reason=%u vector=%u eip_lin=%08x err=%x cr2=%08x pm=%u cs=%04x:%08x ss=%04x:%08x ax=%08x bx=%08x cx=%08x dx=%08x si=%08x di=%08x bp=%08x ds=%04x es=%04x depth=%u\n",
           gv->info.reason, gv->info.fault_vector, gv->info.fault_eip, gv->info.fault_error, gv->info.fault_address, gv->frame_pm,
           f->tf.cs & 0xFFFF, f->tf.eip, f->tf.user_ss & 0xFFFF, f->tf.user_esp, f->tf.eax, f->tf.ebx, f->tf.ecx, f->tf.edx,
           f->tf.esi, f->tf.edi, f->tf.ebp, (gv->frame_pm ? f->tf.ds : f->ds) & 0xFFFF, (gv->frame_pm ? f->tf.es : f->es) & 0xFFFF, gv->dpmi.depth);
    printf("  code:");
    for (unsigned i = 0; i < sizeof(code); i++) printf(" %02x", code[i]);
    printf("\n");
}
/* f3-06: the BIOS buffer holds 15 keys; long command lines (RUNREC
 * launchers) wait for the shell to take keys instead of failing. */
static bool key_room(void) { return !dosvm_keyboard_refresh(gv) && gv->key_count < 14; }
static void type(const char *command)
{
    for (unsigned i = 0; ; i++) {
        uint16_t code = command[i] ? (uint8_t)command[i] : 0x1C0D;
        for (unsigned tries = 0; !dosvm_keyboard(dosvm_key(gv), code); tries++) {
            CHECK(tries < 1000 && !stopped());
            waiting_input = false;
            run(2000000ull, key_room);
        }
        if (!command[i]) break;
    }
    waiting_input = false;
}
/* f3-02: a line typed the way /Programs/dosbox forwards a window's keys. */
static void window_key(unsigned code, int value)
{
    struct ciuki_input_event e = {.type = CIUKI_INPUT_KEY, .code = (int32_t)code, .value = value};
    CHECK(dosvm_input_event(dosvm_key(gv), &e));
}
static unsigned window_code(char c, bool *shift)
{
    static const char row1[] = "1234567890", qwerty[] = "qwertyuiop", home[] = "asdfghjkl", bottom[] = "zxcvbnm";
    char lower = c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c;
    *shift = c >= 'A' && c <= 'Z';
    const char *at;
    if ((at = strchr(row1, lower)) && lower) return 0x02 + (unsigned)(at - row1);
    if ((at = strchr(qwerty, lower)) && lower) return 0x10 + (unsigned)(at - qwerty);
    if ((at = strchr(home, lower)) && lower) return 0x1E + (unsigned)(at - home);
    if ((at = strchr(bottom, lower)) && lower) return 0x2C + (unsigned)(at - bottom);
    switch (c) {
    case '\\': return 0x2B; case '.': return 0x34; case ' ': return 0x39; case '-': return 0x0C;
    case ':': *shift = true; return 0x27;
    default: CHECK(false); return 0;
    }
}
static void window_type(const char *command)
{
    CHECK(dosvm_input_focus(dosvm_key(gv), true));
    bool held = false;
    for (unsigned i = 0; ; i++) {
        bool shift = false;
        unsigned code = command[i] ? window_code(command[i], &shift) : 0x1C;
        if (shift != held) { window_key(0x2A, shift); held = shift; }
        window_key(code, 1); window_key(code, 0);
        if (!command[i]) break;
    }
    if (held) window_key(0x2A, 0);
    waiting_input = false;
}
/* VMVIDEO through window keys: stage 1 exactly, then Enter per stage. */
static int window_vmvideo(const char *command)
{
    /* The actual COMMAND.COM prompt must release its slice before typing. */
    waiting_input = false;
    uint32_t blocks = gv->idle.blocks;
    int r = run(400000000ull, 0);
    printf("  -> shell idle: wait=%d idle_blocks=%u idle_reasons=%x\n", r, gv->idle.blocks, gv->idle.reasons);
    if (r != 2 || gv->idle.blocks <= blocks || !(gv->idle.reasons & (1u << DOSVM_IDLE_28))) return 1;
    window_type(command);
    r = run(2000000000ull, 0);
    struct dosvm_frame frame;
    char hex[65] = "none";
    if (!dosvm_frame_digest(gv, 0, &frame)) sha256_hex(frame.digest, hex);
    printf("  -> window keys: wait=%d stage=%u flags=%u mode=%u %ux%u text=%u queued=%u bios=%u digest=%s\n", r,
           gv->info.video_stage, gv->info.video_flags, frame.mode, frame.width, frame.height, frame.text,
           gv->kbd.count, gv->key_count, hex);
    if (r != 2 || gv->info.video_stage != 1 || gv->info.video_flags != 3 || frame.mode != 3 ||
        frame.width != 640 || frame.height != 400 || !frame.text || gv->kbd.count) return 1;
    for (uint32_t stage = 2; stage <= 6; stage++) {
        window_key(0x1C, 1); window_key(0x1C, 0);
        waiting_input = false;
        r = run(2000000000ull, 0);
        printf("  -> Enter: wait=%d stage=%u flags=%u\n", r, gv->info.video_stage, gv->info.video_flags);
        if (r != 2 || gv->info.video_stage != stage) return 1;
    }
    return prompt() ? 0 : 1;
}
static uint64_t menu_until;
static bool menu_elapsed(void) { return g_ticks >= menu_until; }
/* t23-dosperf: the T23 model's charged monitor time so far (ms). */
static double t23_total_ms(void)
{
    uint64_t total = 0;
    for (unsigned i = 0; i < DOSVM_COST_COUNT; i++) total += t23_charged_ns[i];
    return total / 1e6;
}
/* f3-61 play:COMMAND NAME: a game started the way the DOS Box types it,
 * run for GUEST_PLAY_MS simulated milliseconds (default 30000) or until
 * the shell prompt returns or the VM stops. One progress line per second
 * (video mode, page flips, PM timer IRQs, DPMI, IFS counters), then the
 * text screen: the game's exit or error message, if any. */
static void play_progress(uint64_t begin)
{
    struct dosvm_video_info video = {0};
    dosvm_video_info(dosvm_key(gv), &video);
    unsigned reads = 0, failed = 0, critical = 0;
#ifdef CIUKI_DOSVM_FILE_CPU
    const struct unified_runtime *u = (const struct unified_runtime *)gv->unified;
    if (u) { reads = u->ifs.stats.reads; failed = u->ifs.stats.failed; critical = u->ifs.stats.critical; }
#endif
    unsigned xms_kb = 0;   /* XMS and EMS the game holds (DOS Box memory, dos_memory.py) */
    for (unsigned i = 0; i < VM_MEM_HANDLES; i++) if (gv->memory.xms[i].used) xms_kb += gv->memory.xms[i].bytes / 1024;
    printf("H61 PLAY t=%llu mode=%02x vbe=%x unchained=%u flips=%u irq_pm=%u dpmi=%u clients=%u terminations=%u faults=%u "
           "sb_units=%u ifs_reads=%u ifs_failed=%u ifs_critical=%u instr=%llu xms_kb=%u ems_kb=%u "
           "sb_irq=%u sb_dma8=%u sb_dma16=%u\n",
           (unsigned long long)(g_ticks - begin), video.mode, gv->vbe_mode, video.unchained, video.starts,
           gv->dpmi.stats.irqs_pm, gv->dpmi.active, gv->dpmi.clients, gv->dpmi.stats.terminations, gv->dpmi.stats.faults,
           gv->audio.sb.units, reads, failed, critical,
           (unsigned long long)instructions, xms_kb, (unsigned)(gv->memory.ems_bytes / 1024),
           gv->audio.sb.irq, gv->audio.sb.dma8, gv->audio.sb.dma16);
    /* GUEST_PLAY_WATCH=SEL:OFFSET,...: guest dwords once per second. */
    if (getenv("GUEST_PLAY_WATCH")) {
        printf("H61 WATCH t=%llu irq0=%u edges=%llu sb_irq=%u sb_edges=%u units=%u", (unsigned long long)(g_ticks - begin),
               gv->monitor.stats.delivered[0], (unsigned long long)gv->pit.edges,
               gv->monitor.stats.delivered[gv->audio.sb.irq & 15], gv->audio.sb.irq_edges, gv->audio.sb.units);
#ifdef CIUKI_DOSVM_FILE_CPU
        {
            const struct unified_runtime *u = (const struct unified_runtime *)gv->unified;
            struct dosvm_unified_info info;
            if (u) printf(" ifs_reads=%u ifs_bytes=%llu", u->ifs.stats.reads, (unsigned long long)u->ifs.stats.read_bytes);
            if (dosvm_file_unified_info(gv, &info))
                printf(" fast_reads=%u fast_bytes=%llu", info.fast_reads, (unsigned long long)info.fast_bytes);
        }
#endif
        for (const char *d = getenv("GUEST_PLAY_WATCH"); *d;) {
            char *end;
            unsigned sel = (unsigned)strtoul(d, &end, 16); CHECK(*end == ':');
            uint32_t off = (uint32_t)strtoul(end + 1, &end, 16), value = 0;
            struct dpmi_seg seg;
            if (sel ? dpmi_seg(gv, (uint16_t)sel, &seg) && !dosvm_read(gv, seg.base + off, &value, 4) :
                      !dosvm_read(gv, off, &value, 4)) printf(" %x:%x=%u", sel, off, value);
            else printf(" %x:%x=?", sel, off);
            d = *end == ',' ? end + 1 : end;
        }
        printf("\n");
    }
    if (play_fps)
        printf("H61 FPS t=%llu vram_bytes=%llu frames=%llu changed=%llu samples=%llu gap_avg_ms=%.1f gap_max_ms=%llu\n",
               (unsigned long long)(g_ticks - begin), (unsigned long long)vram_write_bytes, (unsigned long long)fps_frames,
               (unsigned long long)fps_changed, (unsigned long long)fps_samples,
               fps_gaps ? (double)fps_gap_sum / fps_gaps : 0.0, (unsigned long long)fps_gap_max);
    /* t23-dosperf GUEST_PLAY_PERF=1: cumulative exit causes, lean exits,
     * the fx-16 PM CLI proof cache (BOOT.LOG [vm-audio] cadence_clock
     * cli_hits/cli_learned/cli_missed) and the seed demand that keeps
     * port exits off the lean path, once per simulated second. */
    if (getenv("GUEST_PLAY_PERF")) {
        const struct dpmi_cli_stats *c = &gv->dpmi.cli;
        const uint32_t *n = gv->perf.cost_count;
        bool wanted = dpmi_seed_wanted(gv);
        if (getenv("GUEST_PLAY_STATE")) {
            uint8_t code[24] = {0};
            uint32_t at = gv->frame_pm ? dpmi_fault_linear(gv, &cpu) : ((cpu.tf.cs & 0xFFFFu) << 4) + (cpu.tf.eip & 0xFFFFu);
            (void)dosvm_read(gv, at - 8, code, sizeof(code));
            printf("H61 CODE t=%llu linear=%08x bytes=", (unsigned long long)(g_ticks - begin), at - 8);
            for (unsigned i = 0; i < sizeof(code); i++) printf("%02x", code[i]);
            printf(" eax=%08x ebx=%08x ecx=%08x edx=%08x esi=%08x edi=%08x ds=%04x\n", cpu.tf.eax, cpu.tf.ebx, cpu.tf.ecx,
                   cpu.tf.edx, cpu.tf.esi, cpu.tf.edi, (unsigned)(cpu.tf.ds & 0xFFFF));
        }
        if (isr_ring_on && g_ticks - begin >= strtoull(getenv("GUEST_ISR_RING"), 0, 10)) { isr_ring_dump(); isr_ring_on = false; }
        if (getenv("GUEST_PLAY_STATE"))
            printf("H61 STATE t=%llu pm=%u cs=%04x eip=%08x vif=%u shadow=%u/%u irr=%02x isr=%02x imr=%02x irr2=%02x isr2=%02x "
                   "depth=%u armed=%u if_waiting=%u if_step=%u return_steps=%u t23_off=%llu t23_monitor=%llu\n",
                   (unsigned long long)(g_ticks - begin), gv->frame_pm, (unsigned)(cpu.tf.cs & 0xFFFF), cpu.tf.eip,
                   gv->monitor.vif, gv->monitor.shadow, gv->dpmi.shadow, gv->monitor.pic[0].irr, gv->monitor.pic[0].isr,
                   gv->monitor.pic[0].imr, gv->monitor.pic[1].irr, gv->monitor.pic[1].isr, gv->dpmi.depth,
                   gv->dpmi.if_armed, gv->dpmi.if_waiting, gv->dpmi.if_step, gv->dpmi.return_steps,
                   (unsigned long long)t23_off, (unsigned long long)t23_monitor);
        printf("H61 PERF t=%llu traps=%llu fast=%u lean=%u pm_flags=%u pm_int=%u pit_pic=%u vga_io=%u io=%u db=%u timer=%u "
               "rm=%u cli_cand=%u hits=%u proved=%u pattern=%u control=%u missed=%u unprovable=%u seeds=%u skipped=%u "
               "seed_wanted=%u irq0_lost=%llu irq0_reinjected=%llu frames=%u t23_ms=%.1f t23_pit_ms=%.1f t23_flags_ms=%.1f dac=%u armed=%u ret=%u "
               "t23_vga_ms=%.1f t23_db_ms=%.1f present_frames=%llu present_rows=%llu present_ms=%.1f off_ms=%.1f remaps=%u "
               "present_wakes=%llu invlpg=%llu trap_ms=%.1f invlpg_ms=%.1f shown_frames=%llu shown_rows=%llu ack_timeouts=%llu\n",
               (unsigned long long)(g_ticks - begin), (unsigned long long)traps, gv->perf.fast_exits, gv->perf.lean_exits,
               n[DOSVM_COST_PM_FLAGS], n[DOSVM_COST_PM_INT], n[DOSVM_COST_PIT_PIC], n[DOSVM_COST_VGA_IO],
               n[DOSVM_COST_IO], n[DOSVM_COST_DB], n[DOSVM_COST_TIMER],
               n[DOSVM_COST_RM_INT] + n[DOSVM_COST_RM_IRET] + n[DOSVM_COST_RM_FLAGS] + n[DOSVM_COST_RM_PUSHF] +
               n[DOSVM_COST_RM_POPF] + n[DOSVM_COST_RM_CLI] + n[DOSVM_COST_RM_STI],
               c->candidates, c->hits, c->proved, c->pattern, c->control, c->missed, c->unprovable,
               c->seeds, c->seeds_skipped, wanted, (unsigned long long)gv->pit.lost_edges,
               (unsigned long long)gv->pit.reinjected, gv->video_frames, t23_total_ms(),
               t23_charged_ns[DOSVM_COST_PIT_PIC] / 1e6, t23_charged_ns[DOSVM_COST_PM_FLAGS] / 1e6,
               gv->perf.dac_batched, gv->dpmi.if_armed, gv->perf.return_armed,
               (t23_charged_ns[DOSVM_COST_VGA_IO] + t23_charged_ns[DOSVM_COST_VGA_PF]) / 1e6,
               t23_charged_ns[DOSVM_COST_DB] / 1e6, (unsigned long long)present_frames,
               (unsigned long long)present_rows, present_charged_ns / 1e6, t23_off_total_ns / 1e6,
               gv->perf.port_remaps, (unsigned long long)present_wakes, (unsigned long long)invlpg_calls,
               t23_trap_total_ns / 1e6, t23_invlpg_total_ns / 1e6, (unsigned long long)desktop_frames,
               (unsigned long long)desktop_rows, (unsigned long long)ack_timeouts);
    }
}
/* GUEST_PLAY_KEYS="01@12000,1c@20000": a window key (set-1 code, hex) is
 * pressed and released at that simulated millisecond of the play run, as
 * a player skips an intro (war2vbe: the Warcraft II demo's movies). */
static bool menu_wait(uint32_t ms);
static void play_keys(uint64_t elapsed)
{
    const char *keys = getenv("GUEST_PLAY_KEYS");
    static unsigned done;
    unsigned index = 0;
    for (const char *k = keys; k && *k; index++) {
        char *end;
        unsigned code = (unsigned)strtoul(k, &end, 16);
        CHECK(*end == '@');
        unsigned long long at = strtoull(end + 1, &end, 10);
        if (index >= done && elapsed >= at) {
            CHECK(dosvm_input_focus(dosvm_key(gv), true));
            window_key(code, 1); menu_wait(80); window_key(code, 0);
            printf("H61 PLAY KEY code=%02x t=%llu\n", code, (unsigned long long)elapsed);
            done = index + 1;
        }
        k = *end == ',' ? end + 1 : end;
    }
}
/* fx-dosmouse: inject through the focused window API after the game's
 * actual INT33 handler is installed, and leave time for its thunk to run. */
static void play_mouse(uint64_t elapsed)
{
    static unsigned stage;
    const char *start=getenv("GUEST_PLAY_MOUSE_AT");
    uint64_t at=start ? strtoull(start,0,10) : 28000;
    if (!getenv("GUEST_PLAY_MOUSE") || (!gv->mouse.mask && !getenv("GUEST_PLAY_MOUSE_POLL")) ||
        elapsed<at+stage*1000 || stage>=4) return;
    struct ciuki_input_event e={.type=CIUKI_INPUT_MOTION,.value=100,.value2=100};
    if (stage==1) { e.value=137; e.value2=121; }
    else if (stage>=2) { e.type=CIUKI_INPUT_BUTTON; e.code=1; e.value=stage==2; }
    CHECK(dosvm_input_event(dosvm_key(gv),&e));
    printf("H61 MOUSE stage=%u x=%d y=%d buttons=%u pending=%x callbacks=%llu active=%u pm=%u\n",
           stage,gv->mouse.x,gv->mouse.y,gv->mouse.buttons,gv->mouse.pending_mask,
           (unsigned long long)gv->dpmi.stats.callbacks,gv->mouse.active,gv->frame_pm);
    stage++;
}
/* The window picture at the end of a play run: what the DOS window shows
 * (dosvm_frame_capture, the presenter's own rows), its non-black pixel
 * count, and with GUEST_PLAY_SHOT=<file.ppm> the 640x480 image itself. */
struct play_shot { FILE *ppm; unsigned nonblack; };
static int play_shot_row(void *arg, unsigned y, const void *pixels, unsigned bytes)
{
    struct play_shot *shot = arg;
    const uint32_t *p = pixels;
    (void)y;
    for (unsigned x = 0; x < bytes / 4; x++) {
        if (p[x] & 0xFFFFFF) shot->nonblack++;
        if (shot->ppm) { uint8_t rgb[3] = {(uint8_t)(p[x] >> 16), (uint8_t)(p[x] >> 8), (uint8_t)p[x]}; fwrite(rgb, 1, 3, shot->ppm); }
    }
    return 0;
}
static void play_frame(void)
{
    const char *path = getenv("GUEST_PLAY_SHOT");
    struct play_shot shot = {path ? fopen(path, "wb") : 0, 0};
    if (shot.ppm) fprintf(shot.ppm, "P6\n%u %u\n255\n", DOSVM_VIDEO_WIDTH, DOSVM_VIDEO_HEIGHT);
    struct dosvm_frame frame = {0};
    int e = dosvm_frame_capture(gv, g_ticks, &frame, play_shot_row, &shot);
    if (shot.ppm) fclose(shot.ppm);
    printf("H61 PLAY FRAME e=%d mode=%x %ux%u text=%u nonblack=%u\n", e, frame.mode, frame.width, frame.height,
           frame.text, shot.nonblack);
}
/* fx-doswin3 GUEST_PLAY_HOLD="4d@6000-30000,...": a window key held from
 * the first to the second simulated millisecond of the play run (a player
 * turning, so every rendered frame differs). Checked once per play step. */
static void play_holds(uint64_t elapsed)
{
    const char *holds = getenv("GUEST_PLAY_HOLD");
    static uint32_t down, up;
    unsigned index = 0;
    for (const char *k = holds; k && *k; index++) {
        char *end;
        unsigned code = (unsigned)strtoul(k, &end, 16);
        CHECK(*end == '@' && index < 32);
        unsigned long long from = strtoull(end + 1, &end, 10);
        CHECK(*end == '-');
        unsigned long long to = strtoull(end + 1, &end, 10);
        if (!(down & (1u << index)) && elapsed >= from) {
            CHECK(dosvm_input_focus(dosvm_key(gv), true));
            window_key(code, 1); down |= 1u << index;
            printf("H61 PLAY HOLD code=%02x down t=%llu\n", code, (unsigned long long)elapsed);
        }
        if ((down & (1u << index)) && !(up & (1u << index)) && elapsed >= to) {
            window_key(code, 0); up |= 1u << index;
            printf("H61 PLAY HOLD code=%02x up t=%llu\n", code, (unsigned long long)elapsed);
        }
        k = *end == ',' ? end + 1 : end;
    }
}
static int play_run(void)
{
    const char *limit = getenv("GUEST_PLAY_MS");
    uint64_t total = limit ? strtoull(limit, 0, 10) : 30000, begin = g_ticks;
    int r = 0;
    profile_base = begin ? begin : 1;
    if (getenv("GUEST_PLAY_MOUSE")) {
        /* Capture before the application's reset/handler installation, so
         * the activation click cannot satisfy its later click assertions. */
        CHECK(dosvm_input_focus(dosvm_key(gv),true));
        struct ciuki_input_event capture={.type=CIUKI_INPUT_MOTION,.value=100,.value2=100};
        CHECK(dosvm_input_event(dosvm_key(gv),&capture));
        capture=(struct ciuki_input_event){.type=CIUKI_INPUT_BUTTON,.code=1,.value=1};
        CHECK(dosvm_input_event(dosvm_key(gv),&capture));
        capture.value=0; CHECK(dosvm_input_event(dosvm_key(gv),&capture));
    }
    while (g_ticks - begin < total) {
        play_keys(g_ticks - begin);
        play_mouse(g_ticks - begin);
        play_holds(g_ticks - begin);
        menu_until = g_ticks + 1000;
        if (menu_until > begin + total) menu_until = begin + total;
        r = run(4000000000ull, menu_elapsed);
        play_progress(begin);
        if (r == 2 && dosvm_shell_idle(gv) && prompt()) break;
        if (r == -1 || stopped()) break;
        if (r == 0) { printf("H61 PLAY instruction budget exhausted\n"); break; }
        if (r == 2) waiting_input = false; /* a game waiting for a key: keep time running */
    }
    profile_print();
    if (getenv("GUEST_PLAY_MOUSE"))
        printf("H61 MOUSE END mask=%x pending=%x active=%u callbacks=%llu x=%d y=%d buttons=%u\n",
               gv->mouse.mask,gv->mouse.pending_mask,gv->mouse.active,(unsigned long long)gv->dpmi.stats.callbacks,
               gv->mouse.x,gv->mouse.y,gv->mouse.buttons);
    return r;
}
static bool menu_wait(uint32_t ms)
{
    menu_until = g_ticks + ms;
    return run((uint64_t)ms * guest_slice * 4, menu_elapsed) == 1;
}
static bool menu_frame(uint8_t digest[32])
{
    struct dosvm_frame f;
    if (dosvm_frame_digest(gv, 0, &f) || f.text || f.mode != 0x13) return false;
    memcpy(digest, f.digest, sizeof(f.digest));
    return true;
}
static bool menu_timer_progress(uint32_t ticks, uint64_t begin, uint64_t wire_begin,
                                unsigned low, unsigned high)
{
    if (!uart_baud) return ticks >= low && ticks <= high;
    /* The PIT keeps running during output but the PIC has one IRR bit:
     * several edges can coalesce while the worker polls the UART. Bound
     * deliveries by runnable time and total wall time, retaining the
     * original eight-tick phase tolerance. A stopped timer cannot pass. */
    uint64_t elapsed = g_ticks - begin, wire = uart_ms - wire_begin;
    CHECK(elapsed >= wire);
    uint64_t minimum = (elapsed - wire) * 140 / 1000;
    return minimum > 8 && ticks >= minimum - 8 && ticks <= elapsed * 140 / 1000 + 8;
}
/* Compare stable title -> Escape menu -> Down item -> Escape title. Timer
 * delivery alone is not proof that DOOM consumes its input: rendering must
 * change and closing the menu must restore the original title pixels. */
static bool menu_replay(void)
{
    bool sound = getenv("GUEST_MENU_SOUND") != 0;
    uint8_t title[32], menu[32], down[32], closed[32];
    if (getenv("GUEST_MENU_RING")) ring_on = 1;
    CHECK(dosvm_input_focus(dosvm_key(gv), true));
    if (!menu_wait(500) || !menu_frame(title)) return false;
    uint64_t begin = g_ticks, wire_begin = uart_ms;
    uint32_t timer = gv->monitor.stats.delivered[0], keys = gv->monitor.stats.delivered[1];
    uint32_t reads = gv->kbd.reads, units = gv->audio.sb.units, sb_irqs = gv->audio.sb.irq_edges;
    uint32_t flips = gv->video_starts;
    window_key(0x01, 1); window_key(0x01, 0);
    if (!menu_wait(400) || !menu_frame(menu)) return false;
    window_key(0x150, 1); window_key(0x150, 0);
    if (!menu_wait(400) || !menu_frame(down)) return false;
    window_key(0x01, 1); window_key(0x01, 0);
    if (!menu_wait(400) || !menu_frame(closed)) return false;
    uint32_t ticks = gv->monitor.stats.delivered[0] - timer;
    uint32_t irq1 = gv->monitor.stats.delivered[1] - keys, bytes = gv->kbd.reads - reads;
    uint32_t transfers = gv->audio.sb.units - units, edges = gv->audio.sb.irq_edges - sb_irqs;
    bool opened = memcmp(title, menu, 32) != 0, moved = memcmp(menu, down, 32) != 0;
    bool restored = memcmp(title, closed, 32) == 0;
    bool images = opened && moved && restored;
    bool pass = images && menu_timer_progress(ticks, begin, wire_begin, 160, 175) && irq1 == 8 && bytes == 8 && !gv->kbd.count &&
                gv->video_starts > flips && (!sound || (transfers && edges));
    printf("menu replay: %s ms=%llu uart_ms=%llu irq0=%u irq1=%u bytes=%u images=%u/%u/%u flips=%u dma_units=%u sb_edges=%u vif=%u pending=%02x/%02x\n",
           pass ? "PASS" : "FAIL", (unsigned long long)(g_ticks - begin), (unsigned long long)(uart_ms - wire_begin), ticks, irq1, bytes, opened, moved, restored, gv->video_starts - flips,
           transfers, edges, gv->monitor.vif, gv->monitor.pic[0].irr, gv->monitor.pic[0].isr);
    if (!pass) {
        printf("menu PC: %04x:%08x linear=%08x flags=%08x arm=%u sh=%u depth=%u seed=%04x:%08x\n",
               cpu.tf.cs & 0xFFFF, cpu.tf.eip, dpmi_fault_linear(gv, &cpu), cpu.tf.eflags,
               gv->dpmi.if_armed, gv->dpmi.shadow, gv->dpmi.depth, gv->dpmi.decode_cs, gv->dpmi.decode_eip);
        ring_dump();
    }
    if (!pass) return false;
    /* Continue long enough for two periodic verbose samples and for a
     * stall after the last key to fail. The title digest comparison above
     * finishes before DOOM's attract sequence can replace that page. */
    begin = g_ticks; wire_begin = uart_ms; timer = gv->monitor.stats.delivered[0];
    units = gv->audio.sb.units; sb_irqs = gv->audio.sb.irq_edges; flips = gv->video_starts;
    if (!menu_wait(2400)) return false;
    ticks = gv->monitor.stats.delivered[0] - timer;
    transfers = gv->audio.sb.units - units; edges = gv->audio.sb.irq_edges - sb_irqs;
    pass = menu_timer_progress(ticks, begin, wire_begin, 330, 340) && gv->video_starts > flips &&
           (!sound || (transfers && edges));
    printf("menu sustain: %s ms=%llu uart_ms=%llu irq0=%u flips=%u dma_units=%u sb_edges=%u heartbeats=%u\n",
           pass ? "PASS" : "FAIL", (unsigned long long)(g_ticks - begin), (unsigned long long)(uart_ms - wire_begin), ticks,
           gv->video_starts - flips, transfers, edges, gv->trace.heartbeats);
    return pass;
}
#include "dosvm_guest_isr.inc"
static void stats(const char *name)
{
    /* fx-wc2-ems: the session's cumulative LIM EMS work (vm_perf_ems). */
    const struct dosvm_ems_count *ems = &gv->perf.ems;
    printf("  ems phase=%s calls=%u rm=%u pm=%u call=%u stub=%u maps=%u windows=%u ptes=%u same=%u moves=%u move_bytes=%llu ems_calls=%08x\n",
           name, ems->calls, ems->rm, ems->pm, ems->call, ems->calls - ems->rm - ems->pm - ems->call, ems->maps,
           ems->windows, ems->ptes, ems->same, ems->moves, (unsigned long long)ems->move_bytes, gv->info.ems_calls);
    /* fx-wc2-pmflags: OPL register writes (data port), the exits that
     * reached an OPL alias, the accesses retired in runs; PM CLI/STI exits
     * by route and the T23 model's charge for them. */
    printf("  opl phase=%s writes=%llu exits=%llu runs=%u reads_retired=%u writes_retired=%u\n", name,
           (unsigned long long)gv->audio.opl_writes, (unsigned long long)opl_port_exits, gv->perf.oplpoll.runs,
           gv->perf.oplpoll.reads,
#ifdef FX_WC2_PMFLAGS_BASELINE
           0u);        /* -DFX_WC2_PMFLAGS_BASELINE: the sources before fx-wc2-pmflags */
#else
           gv->perf.oplpoll.writes);
#endif
    /* A guest that never ran DOSREADY.COM leaves dos_ready clear: every
     * lean and trap-entry exit is then refused with reason=state, as in
     * fx-wc2-ems's replay image (docs/validation/fx-wc2-pmflags.md 1.2). */
    printf("  lean phase=%s dos_ready=%u lean=%u fast=%u\n", name, gv->info.dos_ready, gv->perf.lean_exits,
           gv->perf.fast_exits);
    printf("  pm_flags phase=%s exits=%llu fast=%llu lean=%llu ordinary=%llu t23_ms=%.1f\n", name,
           (unsigned long long)pmf_exits, (unsigned long long)pmf_fast, (unsigned long long)pmf_lean,
           (unsigned long long)(pmf_exits - pmf_fast - pmf_lean), t23_charged_ns[DOSVM_COST_PM_FLAGS] / 1e6);
    if (getenv("GUEST_COSTS")) {
        static const char *const causes[14] = {"rm_int", "rm_iret", "rm_flags", "pm_int", "pm_flags", "switch",
            "vga_io", "vga_pf", "pit_pic", "kbd", "io", "db", "timer", "other"};
        for (unsigned i = 0; i < 14; i++) printf("  replay_cost phase=%s cause=%s exits=%llu us=%llu avg_ns=%llu\n", name, causes[i],
            (unsigned long long)replay_cost[i], (unsigned long long)(replay_ns[i] / 1000),
            (unsigned long long)(replay_cost[i] ? replay_ns[i] / replay_cost[i] : 0));
        printf("  replay_vectors phase=%s gp=%u pf=%u db=%u timer=%u other=%u pm=%u\n", name,
            gv->perf.exits[0], gv->perf.exits[1], gv->perf.exits[2], gv->perf.exits[3], gv->perf.exits[4], gv->perf.exits[5]);
    }
    struct dpmi_info info;
    CHECK(dosvm_dpmi_info(dosvm_key(gv), &info));
    printf("  dpmi %s: active=%u clients=%u selectors=%u blocks=%u callbacks=%u watch=%u depth=%u pool=%u entries=%u fails=%u term=%u faults=%u irq_pm=%u irq_rm=%u soft=%u exc=%u cb=%u raw=%u realcalls=%u max_depth=%u stale=%u\n",
           name, info.active, info.clients, info.selectors, info.blocks, info.callbacks, info.watchpoints, info.depth,
           info.pool_used, info.stats.entries, info.stats.entry_failures, info.stats.terminations, info.stats.faults,
           info.stats.irqs_pm, info.stats.irqs_reflected, info.stats.soft_reflected, info.stats.exceptions,
           info.stats.callbacks, info.stats.raw_switches, info.stats.realcalls, info.stats.max_depth, info.stats.stale);
    printf("  host real-mode stack lowest SP=%04x\n", rstack_low);
    struct dosvm_video_info video;
    if (dosvm_video_info(dosvm_key(gv), &video))
        printf("  video: mode=%02x unchained=%u %ux%u faults=%u pm_faults=%u flips=%u windows=%u harvested=%u\n",
               video.mode, video.unchained, video.width, video.height, video.faults, video.pm_faults, video.starts,
               video.maps, video.flushes);
    printf("  rows ok=%08x%08x%08x fail=%08x%08x%08x\n", info.stats.rows_ok[2], info.stats.rows_ok[1], info.stats.rows_ok[0],
           info.stats.rows_fail[2], info.stats.rows_fail[1], info.stats.rows_fail[0]);
#ifdef CIUKI_DOSVM_FILE_CPU
    /* fx-t34-dos: the unified IFS's reads (gate and monitor) and the INT 21h
     * 3Fh/42h calls the monitor answered without entering the kernel. */
    struct dosvm_unified_info unified;
    if (dosvm_file_unified_info(gv, &unified))
        printf("  ifs %s: reads=%u read_bytes=%llu fast_reads=%u fast_seeks=%u fast_bytes=%llu fast_declined=%u requests=%u\n",
               name, unified.reads, (unsigned long long)unified.read_bytes, unified.fast_reads, unified.fast_seeks,
               (unsigned long long)unified.fast_bytes, unified.fast_declined, unified.requests);
#endif
}

int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "usage: %s DOSBOOT.IMG|CIUKIGAM.IMG [COMMAND NAME]...\n", argv[0]); return 2; }
    setvbuf(stdout, 0, _IOLBF, 0);
    guest_perf = getenv("GUEST_PERF") != 0;
    t23_model = guest_perf && getenv("GUEST_T23") != 0;
    t23_fixed = t23_model && getenv("GUEST_T23_MODEL") && !strcmp(getenv("GUEST_T23_MODEL"), "fixed");
    t23_fx27 = t23_model && getenv("GUEST_T23_MODEL") && (!strcmp(getenv("GUEST_T23_MODEL"), "fx27") || t23_fixed);
    t23_doomfs2 = t23_model && getenv("GUEST_T23_MODEL") && !strcmp(getenv("GUEST_T23_MODEL"), "doomfs2");
    if (getenv("GUEST_T23_XCHG_NS")) t23_xchg_ns = strtod(getenv("GUEST_T23_XCHG_NS"), 0);
    if (getenv("GUEST_T23_STAMP_NS")) t23_stamp_ns = strtod(getenv("GUEST_T23_STAMP_NS"), 0);
    if (getenv("GUEST_T23_FAST_NS")) t23_fast_ns = strtod(getenv("GUEST_T23_FAST_NS"), 0);
    if (getenv("GUEST_T23_PRICE_SCALE")) t23_price_scale = strtod(getenv("GUEST_T23_PRICE_SCALE"), 0);
    CHECK(t23_price_scale > 0 && t23_price_scale <= 10);
    CHECK(t23_stamp_ns >= 0 && t23_stamp_ns <= 2000 && t23_fast_ns >= 0 && t23_fast_ns <= 5000);
    if (guest_perf) {
        /* Host cost of one monitor clock read (a CLOCK_THREAD_CPUTIME_ID
         * system call); the median of five 20000-call batches. */
        double batch[5];
        for (unsigned b = 0; b < 5; b++) {
            struct timespec t0, t1, t;
            clock_gettime(CLOCK_MONOTONIC, &t0);
            for (unsigned i = 0; i < 20000; i++) clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
            clock_gettime(CLOCK_MONOTONIC, &t1);
            batch[b] = ((double)(t1.tv_sec - t0.tv_sec) * 1e9 + (double)(t1.tv_nsec - t0.tv_nsec)) / 20000.0;
        }
        for (unsigned i = 0; i < 5; i++) for (unsigned j = i + 1; j < 5; j++)
            if (batch[j] < batch[i]) { double x = batch[i]; batch[i] = batch[j]; batch[j] = x; }
        host_clock_ns = batch[2];
        printf("host clock: %.1f ns per monitor clock read (thread CPU clock system call)\n", host_clock_ns);
    }
    t23_fullscreen = t23_model && getenv("GUEST_T23_FULLSCREEN") != 0;
    play_fps = getenv("GUEST_PLAY_FPS") != 0;
    w2_on = getenv("GUEST_PLAY_W2PROBE") != 0;
    sim_clock = guest_perf && getenv("GUEST_SIM_CLOCK") != 0;
    if (getenv("GUEST_PLAY_PROFILE")) {
        char *end;
        profile_from = strtoull(getenv("GUEST_PLAY_PROFILE"), &end, 10);
        CHECK(*end == '-');
        profile_to = strtoull(end + 1, 0, 10);
    }
    isr_ring_on = getenv("GUEST_ISR_RING") != 0;
    t23_stretch_split = getenv("GUEST_T23_STRETCH_SPLIT") != 0;
    if (getenv("GUEST_T23_VGA_SCALE")) t23_vga_scale = strtod(getenv("GUEST_T23_VGA_SCALE"), 0);
    if (getenv("GUEST_T23_PF_SCALE")) t23_pf_scale = strtod(getenv("GUEST_T23_PF_SCALE"), 0);
    CHECK(t23_vga_scale > 0 && t23_vga_scale <= 10 && t23_pf_scale > 0 && t23_pf_scale <= 10);
    if (getenv("GUEST_T23_TRAP_NS")) t23_trap_ns = strtod(getenv("GUEST_T23_TRAP_NS"), 0);
    if (getenv("GUEST_T23_INVLPG_NS")) t23_invlpg_ns = strtod(getenv("GUEST_T23_INVLPG_NS"), 0);
    CHECK(t23_trap_ns >= 0 && t23_trap_ns <= 100000 && t23_invlpg_ns >= 0 && t23_invlpg_ns <= 100000);
    const char *present_prices = getenv("GUEST_T23_PRESENT");
    if (present_prices && t23_model) {
        double kernel = -1, dosbox = -1, desktop = -1, frame = -1;
        CHECK(sscanf(present_prices, "%lf,%lf,%lf,%lf", &kernel, &dosbox, &desktop, &frame) == 4 &&
              kernel >= 0 && dosbox >= 0 && desktop >= 0 && frame >= 0);
        t23_present = true;
        if (getenv("GUEST_T23_PRESENT_SHARE")) PRESENT_SHARE = strtod(getenv("GUEST_T23_PRESENT_SHARE"), 0);
        if (getenv("GUEST_T23_DESKTOP_SHARE")) DESKTOP_SHARE = strtod(getenv("GUEST_T23_DESKTOP_SHARE"), 0);
        CHECK(PRESENT_SHARE > 0 && PRESENT_SHARE <= 1 && DESKTOP_SHARE > 0 && DESKTOP_SHARE <= 1);
        const char *delay = getenv("GUEST_T23_PRESENT_DELAY");
        t23_present_delay = delay ? (unsigned)strtoul(delay, 0, 10) : 0;
        CHECK(t23_present_delay <= 1000);
        t23_present_row_ns = kernel + dosbox; t23_desktop_row_ns = desktop;
        t23_present_frame_ns = frame * 1000.0;
        t23_ack = getenv("GUEST_T23_ACK") ? (unsigned)strtoul(getenv("GUEST_T23_ACK"), 0, 10) : 0;
        CHECK(t23_ack <= 2);
        if (getenv("GUEST_T23_DESKTOP_HZ")) {
            double hz = strtod(getenv("GUEST_T23_DESKTOP_HZ"), 0);
            CHECK(hz >= 0 && hz <= 1000);
            t23_desktop_slot_us = hz > 0 ? 1e6 / hz : 0;
        }
        present_surface = calloc((size_t)DOSVM_VIDEO_WIDTH * DOSVM_VIDEO_HEIGHT, 4);
        CHECK(present_surface);
        printf("T23 present model: DOS Box %.0f ns per written row, desktop %.0f ns per row and %.0f us per frame, "
               "%.0f us per wake, dispatch %u ms, shares %.0f/%.0f %%, desktop %.0f Hz, composed ack %s%s\n", t23_present_row_ns, t23_desktop_row_ns, frame,
               PRESENT_WAKE_US, t23_present_delay, PRESENT_SHARE * 100, DESKTOP_SHARE * 100,
               t23_desktop_slot_us > 0 ? 1e6 / t23_desktop_slot_us : 0.0,
               t23_ack == 2 ? "one frame ahead" : t23_ack ? "serial" : "off",
               t23_fullscreen ? " (full screen: not charged)" : "");
    }
    if (guest_perf) {
        g_tsc_per_ms = 1000000;
        puts("host perf: CPU=thread nanoseconds, interval ms=instruction-clock; guest includes emulation, paging/IRQ transport are fakes; NOT hardware share/FPS");
    }
    const char *baud = getenv("GUEST_UART_BAUD");
    if (baud) {
        char *end;
        unsigned long value = strtoul(baud, &end, 10);
        CHECK(*baud && !*end && value >= 110 && value <= 4000000 && getenv("GUEST_VERBOSE"));
        uart_baud = (unsigned)value;
    }
    const char *slice = getenv("GUEST_SLICE");
    if (slice) {
        unsigned long value = strtoul(slice, 0, 10);
        CHECK(value >= 100 && value <= 1000000);
        slice_left = guest_slice = (unsigned)value;
    }
    ram = aligned_alloc(PAGE_SIZE, HOST_PAGES * PAGE_SIZE); CHECK(ram);
    memset(ram, 0, HOST_PAGES * PAGE_SIZE);
    CHECK(dosvm_init()==0);
    disk_path = argv[1];
    disk_image = fopen(argv[1], "rb"); CHECK(disk_image);
    if (getenv("GUEST_VERBOSE")) g_boot.flags |= CBI_F_VERBOSE;
    const char *tracker = getenv("GUEST_TRACKER");
    if (getenv("GUEST_TCG") || (tracker && !strcmp(tracker, "tf"))) g_boot.flags |= CBI_F_SMBIOS_QEMU;
    if (tracker) {
        CHECK(!strcmp(tracker, "tf") || !strcmp(tracker, "breakpoint"));
        if (!strcmp(tracker, "breakpoint")) g_boot.flags &= ~CBI_F_SMBIOS_QEMU;
    }
    CHECK(fseek(disk_image, 0, SEEK_END) == 0); disk_bytes = (uint64_t)ftell(disk_image);
#ifdef CIUKI_DOSVM_FILE_CPU
    CHECK(!cache_init(&store.cache,65536)); vfs_init(&store.vfs);
#endif
    gcpu_init(&guest_ops);
    struct dosvm_config config = {.commitment = 0, .probe = "dpmi", .dpmi = true, .base="HOST-FIXTURE.IMG"};
#ifdef CIUKI_DOSVM_FILE_CPU
    const char *bridge_policy=getenv("GUEST_NO_FILE_HOOK");
    config.disable_file_bridge=bridge_policy && !strcmp(bridge_policy,"disabled");
    /* f3-61: the per-game DOS kernel exactly as /Programs/dosbox creates it
     * (dosvm_client.c): the pinned base, its SHA sidecar and the v1 bridge
     * disabled for every kernel other than CiukiDOS. */
    const char *kernel_choice=getenv("GUEST_KERNEL");
    if (kernel_choice) {
        CHECK(!strcmp(kernel_choice,"freedos-1.3") || !strcmp(kernel_choice,"unified"));
        guest_kernel=!strcmp(kernel_choice,"unified") ? 2 : 1;
        /* The pristine reference exists only inside this host transport. */
        config.kernel=guest_kernel==2 ? 2 : 0; config.disable_file_bridge=true;
        config.base=guest_kernel==2 ? "C:\\SYSTEM\\DOS\\UNIFIED.IMG" : "HOST-REFERENCE.IMG";
        config.probe="vm-window";
    }
#endif
    /* fx-pif: GUEST_CONVENTIONAL_KB, the PIF conventional total of the VM
     * (CREATE limits, as /Programs/dosbox passes a program's Memory page). */
    const char *conventional=getenv("GUEST_CONVENTIONAL_KB");
    if (conventional) config.conventional_kb=(uint32_t)strtoul(conventional,NULL,10);
    /* fx-bc-dos3: GUEST_PROTECT=1, the PIF Memory "Protected" setting. */
    config.protect = getenv("GUEST_PROTECT") != 0;
    CHECK(dosvm_create(&config, &gv) == 0);
    printf("return tracker: %s (production VM creation)\n", gv->return_tracker_tf ? "tf" : "breakpoint");
    /* GUEST_NO_X87=1: a machine without a coprocessor. The BIOS equipment
     * word (0040:0010 bit 1) reports none and FNINIT/FNSTCW/FNSTSW store
     * nothing (dosvm_guest_cpu.c), so a Borland C program selects its own
     * INT 34h-3Dh x87 emulator and Open Watcom's start-up finds no 8087;
     * libx86emu has no x87 (Wolfenstein 3-D, tests/host/dos/dos_memory.py;
     * DOS/4GW clients, tests/host/dos/dos_extenders.py). */
    if (getenv("GUEST_NO_X87")) {
        uint16_t equipment = 0;
        CHECK(!dosvm_read(gv, 0x410, &equipment, 2));
        equipment &= (uint16_t)~2u;
        CHECK(!dosvm_write(gv, 0x410, &equipment, 2));
    }
#ifdef CIUKI_DOSVM_FILE_CPU
    const char *disabled=getenv("GUEST_NO_FILE_HOOK");
    if (disabled && !strcmp(disabled,"alloc")) h50_fail_pages=(sizeof(struct file_runtime)+PAGE_SIZE-1)/PAGE_SIZE;
    else if (disabled && strcmp(disabled,"disabled")) {
        uint8_t *descriptor=(uint8_t *)P2V(gv->frames[0xf1])+(DOS_HOOK_DESCRIPTOR&0xfff);
        if (!strcmp(disabled,"swap")) {
            uint32_t gate=vm_u32(descriptor+12); vm_w32(descriptor+12,vm_u32(descriptor+16)); vm_w32(descriptor+16,gate);
        } else if (!strcmp(disabled,"overlap")) vm_w32(descriptor+16,vm_u32(descriptor+12));
        else if (!strcmp(disabled,"occupied")) vm_w16(descriptor+12,DPMI_RM_RETURN);
        else if (!strcmp(disabled,"outside")) vm_w16(descriptor+16,0xfffe);
        else if (!strcmp(disabled,"old")) vm_w16(descriptor+4,0);
        else if (!strcmp(disabled,"short")) vm_w16(descriptor+6,19);
        else descriptor[0]='?';
    }
#endif
#ifdef CIUKI_DOSVM_FILE_CPU
    /* f3-61 replay of images before the fix: the DFV2 gates go unserved, so
     * CIUKIDF.SYS finds no host and the fork runs unbound on its local FAT
     * (the b453bc92 T23 state). The ROM and base stay those of kernel=unified. */
    if (guest_kernel==2 && getenv("GUEST_UNIFIED_UNBOUND")) gv->kernel=0;
#endif
    /* fx-t34-dos GUEST_NO_FILE_FAST=1: the kernel-only INT 21h 3Fh/42h route
     * (every call enters the fork), for A/B replays of the monitor's handle path. */
    if (getenv("GUEST_NO_FILE_FAST")) gv->file_fast_off = true;
    CHECK(dosvm_boot(gv) == 0);
    /* fx-doswin3: the VM's space is current while its worker runs (worker()
     * loads it), so window PTE swaps invalidate (INVLPG, counted). */
    cpu_cr3 = gv->as.pd_phys;
    cpu = gv->frame;
    int failures = 0;
    sleep_hook = input_hook;
    int r = run(400000000ull, booted);
    printf("boot: %s after %llu instructions, %llu traps, %llu ms\n", r > 0 ? "prompt" : "FAILED",
           (unsigned long long)instructions, (unsigned long long)traps, (unsigned long long)g_ticks);
    if (r <= 0) { fault_dump(); screen(); return 1; } /* fx-bc-dos3: name a boot-time stop */
    if (guest_kernel) {
        unified_report("boot"); screen();
        /* fx-pmwvesa: the prompt's text is on the screen before FreeCOM
         * reads its first key (cgetchar: an INT 21h character input, whose
         * wait the kernel announces with INT 28h). The record describes the
         * shell at that input wait, where the DOS Box types a command;
         * until fx-pmwvesa a keyboard-peek sleep of FDAUTO.BAT's own DOS
         * calls counted as one. */
        (void)run(30000000ull, 0);
        printf("H61 SHELL exec_pending=%u overflow=%u shell_idle=%u\n",gv->exec_pending,gv->exec_overflow,dosvm_shell_idle(gv));
        waiting_input = false;
        for (unsigned k=0;k<gv->exec_pending;k++)
            printf("H61 SHELL frame=%u %04x:%04x ss:sp=%04x:%04x\n",k,gv->exec_frame[k].cs,gv->exec_frame[k].ip,gv->exec_frame[k].ss,gv->exec_frame[k].sp);
    }
#ifdef CIUKI_DOSVM_FILE_CPU
    if (getenv("GUEST_FILE_TRACE") && gv->files) gv->files->trace_enabled=true;
#endif
    if (getenv("GUEST_COSTS")) stats("boot");
    for (int i = 2; i + 1 < argc; i += 2) {
#ifdef CIUKI_DOSVM_FILE_CPU
        if (!strncmp(argv[i],"shell:",6)) {
            printf("H50 SHELL %s\n",argv[i]+6);
            /* fx-acc28 "launch": the DOS Box's CIUKI_DOSVM_LAUNCH before the
             * command's Enter (apps/dosbox autorun): the first INT 21h/4B00h
             * after it is the armed program; G20RUN.BAT runs each line from
             * the same FreeCOM call site. */
            bool armed=!strcmp(argv[i+1],"launch");
            if (armed) { gv->launch_armed=true; gv->launch_exec=gv->launch_failed=gv->launch_returned=false; }
            /* fx-pmwvesa GUEST_WINDOW=1: the command runs in the focused DOS
             * Box window (CIUKI_DOSVM_FOCUS), where the monitor counts empty
             * keyboard peeks across host ticks (dosvm.c idle_poll_return). */
            if (getenv("GUEST_WINDOW")) CHECK(dosvm_input_focus(dosvm_key(gv), true));
            memset(&typist, 0, sizeof(typist)); typist.armed = true;
            type(argv[i]+6);
            CHECK(run(30000000ull,0)==2 && prompt());
            if (guest_kernel) {
                screen();
                printf("H61 SHELL after %s exec_pending=%u overflow=%u shell_idle=%u\n",argv[i]+6,
                       gv->exec_pending,gv->exec_overflow,dosvm_shell_idle(gv));
            }
            if (armed)
                printf("H61 LAUNCH %s exec=%u returned=%u failed=%u exec_pending=%u shell_idle=%u dpmi=%u clients=%u\n",
                       argv[i]+6,gv->launch_exec,gv->launch_returned,gv->launch_failed,gv->exec_pending,
                       dosvm_shell_idle(gv),gv->dpmi.active,gv->dpmi.clients);
            if (guest_kernel && getenv("GUEST_SESSION")) {
                /* fx-instexit: what the DOS Box reads before it types a
                 * waited program's command (CIUKI_DOSVM_SESSION: the guest's
                 * current directory) and when that command has ended (STATUS:
                 * PROGRAM_RETURNED, SHELL_READY, LAUNCH_FAILED, the exit word). */
                char directory[68]=""; uint32_t page=0;
                int session=dosvm_file_session(gv,directory,sizeof(directory),&page);
                printf("H61 TYPIST %s seen=%u tick=%llu error=%d directory=%s at=%04x:%04x op=%02x%02x\n",argv[i]+6,
                       typist.seen,(unsigned long long)typist.tick,typist.error,typist.seen && !typist.error ? typist.directory : "-",
                       typist.cs,typist.ip,typist.op[0],typist.op[1]);
                printf("H61 SESSION %s error=%d directory=%s page=%u returned=%u ready=%u failed=%u exit_valid=%u exit=%04x\n",
                       argv[i]+6,session,session ? "-" : directory,(unsigned)page,
                       dosvm_program_returned(gv),session_ready_seen,gv->launch_failed,
                       gv->launch_exit_valid,(unsigned)gv->launch_exit);
            }
            typist.armed = false;
            if (armed)
                printf("H61 GATES %s records=%u idle28=%u idle16=%u\n",argv[i]+6,gate_records,
                       gv->idle.count[DOSVM_IDLE_28],gv->idle.count[DOSVM_IDLE_16]);
            if (gv->files && argv[i+1][0]=='?') {
                struct fat_entry entry;
                int found=vfs_stat(gv->files->view[2].table,argv[i+1]+2,&entry);
                CHECK(argv[i+1][1]=='+' ? !found : found==-FS_ENOENT);
            }
            continue;
        }
        if (!strncmp(argv[i],"batch:",6)) {
            /* fx-batchpause: one armed DOS Box launch (CIUKI_DOSVM_LAUNCH,
             * then the command line and its Enter) that waits for keys on
             * its way: PAUSE, CHOICE, a program reading the keyboard. The
             * second argument holds one key per expected wait ('_' is
             * Enter, "-" none); the wait after the last key must be the
             * shell's prompt. One H61 BWAIT record per wait with what
             * /Programs/dosbox would read from STATUS while the VM sleeps
             * there; H61 GATE (gate_observe) still marks every moment the
             * close condition holds. */
            const char *name=argv[i]+6,*keys=strcmp(argv[i+1],"-") ? argv[i+1] : "";
            unsigned expected=(unsigned)strlen(keys),waits=0;
            printf("H50 BATCH %s keys=%u\n",name,expected);
            gv->launch_armed=true;
            gv->launch_exec=gv->launch_failed=gv->launch_returned=gv->launch_ready=gv->launch_enter_consumed=false;
            gv->shell.launch_batch=false; /* a VM has one armed launch; the runner may replay several */
            gate_records=0;
            if (getenv("GUEST_WINDOW")) CHECK(dosvm_input_focus(dosvm_key(gv), true));
            type(name);
            for (;;) {
                memset(&wait_seen,0,sizeof(wait_seen));
                int r=run(60000000ull,0);
                uint8_t op[2]={0};
                uint32_t ip=gv->frame.tf.eip;
                if (ip>=2) (void)dosvm_read(gv,(gv->frame.tf.cs<<4)+ip-2,op,sizeof(op));
                printf("H61 BWAIT %s n=%u run=%d tick=%llu aware=%u said_prompt=%u batch=%u exec_pending=%u returned=%u "
                       "ready=%u idle=%u launch_exec=%u launch_ready=%u launch_failed=%u launch_batch=%u gates=%u "
                       "at=%04x:%04x op=%02x%02x screen_prompt=%u\n",name,++waits,r,(unsigned long long)g_ticks,
                       gv->shell.aware,gv->shell.prompt,gv->shell.batch,gv->exec_pending,wait_seen.returned,
                       wait_seen.ready,wait_seen.idle,gv->launch_exec,gv->launch_ready,gv->launch_failed,
                       gv->shell.launch_batch,gate_records,(unsigned)(gv->frame.tf.cs&0xFFFF),(unsigned)(ip&0xFFFF),
                       op[0],op[1],prompt());
                screen();
                if (r!=2 || waits>expected) { CHECK(r==2 && waits==expected+1); break; }
                CHECK(dosvm_keyboard(dosvm_key(gv),keys[waits-1]=='_' ? 0x1C0D : (uint8_t)keys[waits-1]));
                waiting_input=false;
            }
            printf("H61 LAUNCH %s exec=%u returned=%u failed=%u exec_pending=%u shell_idle=%u dpmi=%u clients=%u\n",
                   name,gv->launch_exec,gv->launch_returned,gv->launch_failed,gv->exec_pending,
                   wait_seen.idle,gv->dpmi.active,gv->dpmi.clients);
            printf("H61 GATES %s records=%u idle28=%u idle16=%u announces=%u\n",name,gate_records,
                   gv->idle.count[DOSVM_IDLE_28],gv->idle.count[DOSVM_IDLE_16],gv->shell.announces);
            continue;
        }
#endif
        bool fault = !strncmp(argv[i], "fault:", 6), gate = !strncmp(argv[i], "gate:", 5);
        /* f3-06 rc: the payload reports a child's exit code (RUNREC): any
         * verdict counts; the shell then gets its prompt back, and the screen
         * latched at the verdict must still hold GUEST_EXPECT_TEXT. */
        bool rc = !strncmp(argv[i], "rc:", 3);
        bool video = !strncmp(argv[i], "video:", 6);
        bool menu = !strncmp(argv[i], "menu:", 5);
        bool isr = !strncmp(argv[i], "isr:", 4);
        bool play = !strncmp(argv[i], "play:", 5);
        quake_exec_mode = !strncmp(argv[i], "quake:", 6);
        if (!strncmp(argv[i], "keys:", 5)) {
            CHECK(!strcmp(argv[i + 1], "VMVIDEO"));
            printf("run %s through window keys (expect VMVIDEO stage 1, then stages 2-6)\n", argv[i] + 5);
            if (window_vmvideo(argv[i] + 5)) { failures++; screen(); break; }
            continue;
        }
        const char *command = fault ? argv[i] + 6 : gate ? argv[i] + 5 : rc ? argv[i] + 3 : isr ? argv[i] + 4 : menu || play ? argv[i] + 5 : video || quake_exec_mode ? argv[i] + 6 : argv[i];
        gv->dpmi_enabled = !gate;       /* gate: as a VM created without dosvm_config.dpmi */
        uint64_t start = instructions, ms = g_ticks;
#ifdef CIUKI_DOSVM_FILE_CPU
        /* Real monitor throttles records to 16/s; controller waits between COMs. */
        task_sleep_ms(1000);
#endif
        dosvm_expect(gv, argv[i + 1]);
        startup_irqs = gv->dpmi.stats.irqs_pm;
        printf("run %s (expect %s%s)\n", command, argv[i + 1], fault ? ", VM fault" : gate ? ", no DPMI host" : "");
#ifdef CIUKI_DOSVM_FILE_CPU
        if (gv->files && getenv("GUEST_FILE_TRACE")) {
            struct dos_file_trace discarded; while (dos_file_trace_pop(gv->files,&discarded)) { }
        }
#endif
        type(command);
        if (play) {
            int pr = play_run();
            bool returned = pr == 2 && dosvm_shell_idle(gv) && prompt();
            /* f3-61 GUEST_PLAY_QUIT=1: leave DOOM through its own menu (Esc,
             * Up to Quit Game, Enter, y) as a player does, then require the
             * shell prompt: the EXEC frame completes and the shell is idle. */
            if (!returned && !stopped() && getenv("GUEST_PLAY_QUIT")) {
                CHECK(gv->exec_pending && !dosvm_shell_idle(gv));
                CHECK(dosvm_input_focus(dosvm_key(gv), true));
                static const unsigned quit_keys[] = {0x01, 0x148, 0x1C, 0x15};
                for (unsigned k = 0; k < sizeof(quit_keys) / sizeof(quit_keys[0]); k++) {
                    window_key(quit_keys[k], 1); menu_wait(80); window_key(quit_keys[k], 0); menu_wait(700);
                }
                menu_until = g_ticks + 60000;
                pr = run(4000000000ull, menu_elapsed);
                returned = pr == 2 && dosvm_shell_idle(gv) && prompt();
                if (pr == 2) { waiting_input = false; run(20000000ull, 0); }
                printf("H61 QUIT returned=%u exec_pending=%u overflow=%u shell_idle=%u dpmi=%u clients=%u\n", returned,
                       gv->exec_pending, gv->exec_overflow, dosvm_shell_idle(gv), gv->dpmi.active, gv->dpmi.clients);
                if (!returned || gv->exec_pending || !dosvm_shell_idle(gv)) failures++;
            }
            if (!stopped()) play_frame();
            printf("H61 PLAY END %s returned=%u stopped=%u reason=%u vector=%u eip=%08x console=\"%s\"\n", argv[i + 1],
                   returned, stopped(), gv->info.reason, gv->info.fault_vector, gv->info.fault_eip, gv->console_line);
            unified_report("play");
            stats("play");
            fault_dump();
            screen();
            if (stopped()) failures++;
            /* fx-dpmi21: a play that returned to the prompt may be followed
             * by the next command in the same VM (Jazz Jackrabbit's SETUP.EXE
             * writes SOUNDCRD.INF to the session's overlay, then JAZZ.EXE). */
            if (returned && !stopped() && i + 3 < argc) continue;
            break;
        }
        /* GUEST_BUDGET (instructions per command): long workloads (f3-06 DOOM). */
        const char *budget = getenv("GUEST_BUDGET");
        r = run(budget ? strtoull(budget, 0, 10) : 2000000000ull,
                fault ? 0 : quake_exec_mode ? quake_exec_done : video || menu || isr ? video_started : verdict);
        if (isr) {
            bool pass = r == 1 && isr_replay();
            printf("ISR shooting replay: %s\n", pass ? "PASS" : "FAIL");
            if (!pass) { failures++; fault_dump(); screen(); }
            break;
        }
        if (quake_exec_mode) {
            bool pass = r == 1 && quake_alias_returned && quake_alias_calls == 1 &&
                gv->dpmi.active && !gv->info.verdict_done && !gv->dpmi.stats.terminations && !gv->dpmi.stats.faults;
            printf("f3-28 Quake CRT data alias: %s (EXEC=%u reopened=%u aliases=%u active=%u entries=%u terminations=%u verdict=%s)\n",
                   pass ? "PASS" : "FAIL", quake_exec_checked, quake_reopened, quake_alias_calls,
                   gv->dpmi.active, gv->dpmi.stats.entries, gv->dpmi.stats.terminations, gv->info.verdict_detail);
            if (getenv("GUEST_COSTS")) stats("quake-crt");
            if (!pass) { failures++; screen(); }
            break;
        }
        if (video || menu) {
            printf("video startup replay: %s (%llu instructions, %llu ms, PM timer IRQs=%u)\n",
                   r == 1 ? "PASS" : "FAIL", (unsigned long long)(instructions - start),
                   (unsigned long long)(g_ticks - ms), gv->dpmi.stats.irqs_pm - startup_irqs);
            stats("video-startup");
            if (r != 1) { failures++; screen(); }
            else if (menu) {
                bool pass = menu_replay();
                if (getenv("GUEST_COSTS")) stats("menu");
                if (!pass) { failures++; fault_dump(); screen(); }
            }
            break;
        }
        printf("  -> %s %s detail=%s state=%u reason=%u vector=%u after %llu instructions, %llu ms\n",
               argv[i + 1], gv->info.verdict_done ? (gv->info.verdict_pass ? "PASS" : "FAIL") : "NO-VERDICT",
               gv->info.verdict_detail, gv->info.state, gv->info.reason, gv->info.fault_vector,
               (unsigned long long)(instructions - start), (unsigned long long)(g_ticks - ms));
        stats(argv[i + 1]);
        fault_dump();
        if (fault) {
            if (!stopped() || gv->info.reason != DOSVM_FAULT) failures++;
            break;
        }
        if (gate) {
            bool refused = gv->info.verdict_done && !gv->info.verdict_pass && !strcmp(gv->info.verdict_detail, "01_01");
            r = run(400000000ull, 0);
            if (!refused || r != 2 || gv->dpmi.stats.entries) { failures++; screen(); break; }
            continue;
        }
        if (rc) {
            if (!gv->info.verdict_done) { failures++; screen(); break; }
            r = run(400000000ull, 0);
            printf("  live screen with the prompt back:\n"); screen();
            printf("  screen latched at the verdict line:\n"); screen_of(dosvm_verdict_text(gv), "latched |");
            const char *expect = getenv("GUEST_EXPECT_TEXT");
            if (r != 2 || gv->dpmi.active || (expect && !latched_has(expect))) { failures++; break; }
            continue;
        }
        if (!gv->info.verdict_pass) {
#ifdef CIUKI_DOSVM_FILE_CPU
            if (gv->files) {
                struct dos_file_trace tr;
                while (dos_file_trace_pop(gv->files,&tr)) printf("H50 trace seq=%llu ret=%u ax=%04x bx=%04x cx=%04x dx=%04x ds=%04x flags=%04x cs:ip=%04x:%04x psp=%04x\n",
                    (unsigned long long)tr.sequence,tr.returning,tr.frame.ax,tr.frame.bx,tr.frame.cx,tr.frame.dx,tr.frame.ds,tr.frame.flags,tr.frame.cs,tr.frame.ip,tr.psp);
            }
#endif
            failures++; screen(); break;
        }
        r = run(400000000ull, 0);
        stats("after-exit");
        /* f3-61 launch state once the program returned (FreeCOM may have
         * reloaded itself from its XMS swap): no pending EXEC, shell idle. */
        if (guest_kernel)
            printf("H61 SHELL after %s exec_pending=%u overflow=%u shell_idle=%u\n", argv[i + 1],
                   gv->exec_pending, gv->exec_overflow, dosvm_shell_idle(gv));
#ifdef CIUKI_DOSVM_FILE_CPU
        if (gv->files) {
            unsigned processes=0; for (unsigned n=0;n<DOS_FILE_PSPS;n++) processes+=gv->files->process[n].used;
            printf("H50 live PSPs=%u selected=%04x owning=%04x\n",processes,gv->files->selected,gv->files->owning);
        }
#endif
        if (r != 2 || gv->dpmi.active) { failures++; screen(); break; }
    }
    if (guest_perf) {
        perf_phase(gv, 0);
        printf("host totals: guest_emulator_us=%llu monitor_us=%llu present_us=%llu harvest_us=%llu audio_us=%llu\n",
               (unsigned long long)perf_us(gv->perf.guest_cycles), (unsigned long long)perf_us(gv->perf.monitor_cycles),
               (unsigned long long)perf_us(gv->perf.present_cycles), (unsigned long long)perf_us(gv->perf.harvest_cycles),
               (unsigned long long)perf_us(gv->perf.audio_cycles));
        printf("host presenter: max_sample_us=%llu (whole-sample thread CPU; no cpustat/physical timer)\n",
               (unsigned long long)(presenter_sample_max / 1000));
#ifdef FX27_HEAD_BASELINE
        if (0) {
            printf("lean diag:");
#else
        if (getenv("GUEST_LEAN_DIAG")) {
            printf("lean diag: lean_exits=%u", gv->perf.lean_exits);
#endif
            for (unsigned i = 0; i < 24; i++) if (lean_why[i]) printf(" %s=%llu", lean_names[i], (unsigned long long)lean_why[i]);
            printf("\n");
        }
        printf("guest aperture: direct_bytes=%llu faults=%llu linear_maps=%u plane_maps=%u harvests=%u\n",
               (unsigned long long)aperture_direct_bytes, (unsigned long long)aperture_faults,
               gv->video_linear_maps, gv->video_maps, gv->perf.harvests);
    }
    if (getenv("GUEST_IRQ0_RESTORE") && restore_edges != 1) {
        printf("restore edge: FAIL (requested PM boundary was not reached)\n");
        failures++;
    }
    sites_report();
    printf("debug traps: rm=%llu flags=%llu returns=%llu other=%llu\n",
           (unsigned long long)db_rm, (unsigned long long)db_flags,
           (unsigned long long)db_return, (unsigned long long)db_other);
    /* fx-doomwin: host code time per exit (clock reads removed) of the lean
     * and trap-entry paths, by cause, for the fixed model's fast price. */
    for (unsigned c = 0; c < DOSVM_COST_COUNT; c++) if (t23x_lean_exits[c] || t23x_fast_exits[c])
        printf("H61 T23X cause=%u lean=%llu lean_ns=%.1f fast=%llu fast_ns=%.1f\n", c,
               (unsigned long long)t23x_lean_exits[c],
               t23x_lean_exits[c] ? (double)t23x_lean_ns[c] / (double)t23x_lean_exits[c] : 0.0,
               (unsigned long long)t23x_fast_exits[c],
               t23x_fast_exits[c] ? (double)t23x_fast_ns[c] / (double)t23x_fast_exits[c] : 0.0);
    printf("debug trap owners:");
    for (unsigned i = 0; i < 16 && db_owners[i].owner; i++)
        printf(" %s=%llu", db_owners[i].owner, (unsigned long long)db_owners[i].count);
    printf("\n");
    printf("return causes: tf=%llu breakpoint=%llu armed=%u hits=%u expired=%u fallback=%u reacquired=%u segmented=%u\n",
           (unsigned long long)db_return_tf, (unsigned long long)db_return_breakpoint,
           gv->perf.return_armed, gv->perf.return_hits, gv->perf.return_expired,
           gv->perf.return_fallbacks, gv->perf.return_reacquired, gv->perf.return_segmented);
    if (uart_baud) printf("UART timing: baud=%u records=%u ms=%llu\n", uart_baud, uart_records, (unsigned long long)uart_ms);
    if (gv->wp.armed || gv->protect)       /* fx-bc-dos3: GUEST_PROTECT=1 evidence */
        printf("H61 PROTECT armed=%u pages=%u data=%u spans=%u opens=%u closes=%u system_faults=%u violations=%u last=%05x>%05x\n",
               gv->wp.armed, gv->wp.pages, gv->wp.data_pages, gv->wp.map.systems, gv->wp.opens, gv->wp.closes,
               gv->wp.system_faults, gv->wp.violations, gv->wp.last_code, gv->wp.last_store);
    printf("guest runner: %s (%llu instructions, %llu traps, %u unexpected)\n", failures || unexpected ? "FAIL" : "PASS",
           (unsigned long long)instructions, (unsigned long long)traps, unexpected);
#ifdef CIUKI_DOSVM_FILE_CPU
    printf("H50 CPU binding=%u dispatches=%llu resident=%u\n",gv->files && gv->files->personality.live,
           (unsigned long long)(gv->files ? gv->files->sequence : 0),gv->info.resident);
    if (guest_kernel) {
        /* f3-61: the v1 bridge never binds a FreeDOS kernel; the unified
         * fork binds DFV2 and activates its IFS (C: owned). */
        unified_report("end");
        CHECK(!gv->files);
        if (guest_kernel==1 || getenv("GUEST_UNIFIED_UNBOUND")) CHECK(!gv->unified);
        else {
            const struct unified_runtime *u=(const struct unified_runtime *)gv->unified;
            CHECK(u && u->ifs.active && (u->ifs.owned&4) && !u->ifs.stats.forged && gv->file_volume==&((struct unified_runtime *)gv->unified)->volume);
        }
    }
    else if (!getenv("GUEST_NO_FILE_HOOK")) CHECK(gv->files && gv->files->personality.live);
    else CHECK(!gv->files);
    unsigned file_pages=(gv->file_bytes+gv->unified_bytes)/PAGE_SIZE, before_pages=used_pages;
    CHECK(!dosvm_file_destroy(gv));
    CHECK(!gv->files && !gv->file_volume && !gv->unified && used_pages+file_pages==before_pages);
    vfs_destroy(&store.vfs); cache_destroy(&store.cache);
#endif
    if (cow) { fclose(cow); unlink(cow_path); }
    gcpu_done();
    return failures || unexpected;
}
