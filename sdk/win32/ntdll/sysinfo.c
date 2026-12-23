/* NtQuerySystemInformation as Windows XP SP2 answers it on a single-processor
 * i686 (fx-gtasysinfo). Original implementation over the CiukiOS copied-record
 * transport. Sources, recorded in docs/design/win32-personality-contract.md
 * (fx-gtasysinfo):
 *   - Microsoft Learn, NtQuerySystemInformation / ZwQuerySystemInformation;
 *   - Geoff Chappell, "NtQuerySystemInformation" (api/ex/sysinfo/query.htm)
 *     and the structure pages it links: classes valid in 5.1, sizes, and
 *     which classes need an exact or an "at least" buffer;
 *   - Wine 10.0 dlls/ntdll/unix/system.c (the classes Wine implements) and
 *     dlls/ntdll/tests/info.c (the ReturnLength Windows XP gives).
 * SPDX-License-Identifier: LGPL-2.1-or-later
 * Copyright 2026 CiukiOS contributors. */
#include <w32/ldr.h>
#include <w32/shims.h>
#include "xp_calls.h"
#include <ciuki/abi.h>
#include <ciuki/w32_core.h>
#include <stddef.h>
#define STATUS_INVALID_INFO_CLASS ((NTSTATUS)0xc0000003)
#define STATUS_INFO_LENGTH_MISMATCH ((NTSTATUS)0xc0000004)
#define STATUS_ACCESS_VIOLATION ((NTSTATUS)0xc0000005)
#define STATUS_IN_PAGE_ERROR ((NTSTATUS)0xc0000006)
#define STATUS_NOT_SUPPORTED ((NTSTATUS)0xc00000bb)
#define STATUS_GUARD_PAGE_VIOLATION ((NTSTATUS)0x80000001)
#define STATUS_DATATYPE_MISALIGNMENT ((NTSTATUS)0x80000002)
#define W32_PTR(p) ((ULONG)(uintptr_t)(p))
NTSTATUS w32_status_from_error(ULONG);
NTSTATUS W32API NT_SERVICE(NtAllocateVirtualMemory)(void *process, void **base, ULONG zero_bits,
                                                    ULONG *size, ULONG type, ULONG protect);
NTSTATUS W32API NT_SERVICE(NtFreeVirtualMemory)(void *process, void **base, ULONG *size, ULONG type);
NTSTATUS W32API NT_SERVICE(NtQuerySystemTime)(int64_t *);
void w32_nt_time_zone(void *record);    /* timezone.c: 172 bytes (fx-w32user) */

/* The XP x86 layouts. Pointer members are 32-bit fields, so the host models
 * (64-bit) check the same offsets as the i386 DLL. */
#pragma pack(push, 4)
struct xp_basic {                       /* SYSTEM_BASIC_INFORMATION */
    uint32_t reserved, timer_resolution, page_size, physical_pages;
    uint32_t lowest_page, highest_page, granularity;
    uint32_t minimum_address, maximum_address, affinity;
    uint8_t processors, pad[3];
};
struct xp_processor {                   /* SYSTEM_PROCESSOR_INFORMATION */
    uint16_t architecture, level, revision, reserved;
    uint32_t features;
};
struct xp_performance {                 /* SYSTEM_PERFORMANCE_INFORMATION */
    int64_t idle_time, io_read_bytes, io_write_bytes, io_other_bytes;
    uint32_t io_read_ops, io_write_ops, io_other_ops;
    uint32_t available_pages, committed_pages, commit_limit, peak_commitment;
    uint32_t counters[63];              /* PageFaultCount .. SystemCalls */
};
struct xp_timeofday {                   /* SYSTEM_TIMEOFDAY_INFORMATION */
    int64_t boot_time, current_time, time_zone_bias;
    uint32_t time_zone_id, reserved;
    uint64_t boot_time_bias, sleep_time_bias;
};
struct xp_process {                     /* SYSTEM_PROCESS_INFORMATION */
    uint32_t next, threads;
    int64_t spare[3];
    int64_t create_time, user_time, kernel_time;
    uint16_t name_length, name_maximum;
    uint32_t name_buffer;
    int32_t base_priority;
    uint32_t pid, parent, handles, session, key;
    uint32_t peak_virtual, virtual_size, page_faults, peak_working_set, working_set;
    uint32_t quota_peak_paged, quota_paged, quota_peak_nonpaged, quota_nonpaged;
    uint32_t pagefile, peak_pagefile, private_pages;
    int64_t io[6];                      /* IO_COUNTERS */
};
struct xp_thread {                      /* SYSTEM_THREAD_INFORMATION */
    int64_t kernel_time, user_time, create_time;
    uint32_t wait_time, start_address, client_process, client_thread;
    int32_t priority, base_priority;
    uint32_t context_switches, state, wait_reason, pad;
};
struct xp_extended_thread {             /* SYSTEM_EXTENDED_THREAD_INFORMATION */
    struct xp_thread thread;
    uint32_t stack_base, stack_limit, win32_start, teb, reserved[3], pad;
};
struct xp_processor_performance {       /* SYSTEM_PROCESSOR_PERFORMANCE_INFORMATION */
    int64_t idle_time, kernel_time, user_time, dpc_time, interrupt_time;
    uint32_t interrupt_count, pad;
};
struct xp_module {                      /* RTL_PROCESS_MODULE_INFORMATION */
    uint32_t section, mapped_base, image_base, image_size, flags;
    uint16_t load_order, init_order, load_count, file_name_offset;
    char path[256];
};
struct xp_file_cache {                  /* SYSTEM_FILECACHE_INFORMATION */
    uint32_t current_size, peak_size, page_faults, minimum_working_set;
    uint32_t maximum_working_set, current_transition, peak_transition;
    uint32_t transition_repurpose, flags;
};
struct xp_interrupt {                   /* SYSTEM_INTERRUPT_INFORMATION */
    uint32_t context_switches, dpc_count, dpc_rate, time_increment;
    uint32_t dpc_bypass, apc_bypass;
};
struct xp_time_adjust {                 /* SYSTEM_QUERY_TIME_ADJUST_INFORMATION */
    uint32_t adjustment, increment;
    uint8_t enable, pad[3];
};
struct xp_registry_quota {              /* SYSTEM_REGISTRY_QUOTA_INFORMATION */
    uint32_t allowed, used, paged_pool;
};
#pragma pack(pop)
_Static_assert(sizeof(struct xp_basic) == 0x2c && offsetof(struct xp_basic, processors) == 0x28, "basic");
_Static_assert(sizeof(struct xp_processor) == 0x0c && offsetof(struct xp_processor, features) == 8, "processor");
_Static_assert(sizeof(struct xp_performance) == 0x138 && offsetof(struct xp_performance, available_pages) == 0x2c &&
               offsetof(struct xp_performance, peak_commitment) == 0x38 &&
               offsetof(struct xp_performance, counters) + 59 * 4 == 0x128, "performance");
_Static_assert(sizeof(struct xp_timeofday) == 0x30 && offsetof(struct xp_timeofday, time_zone_id) == 0x18 &&
               offsetof(struct xp_timeofday, boot_time_bias) == 0x20, "time of day");
_Static_assert(sizeof(struct xp_process) == 0xb8 && offsetof(struct xp_process, create_time) == 0x20 &&
               offsetof(struct xp_process, name_length) == 0x38 && offsetof(struct xp_process, base_priority) == 0x40 &&
               offsetof(struct xp_process, pid) == 0x44 && offsetof(struct xp_process, session) == 0x50 &&
               offsetof(struct xp_process, peak_virtual) == 0x58 && offsetof(struct xp_process, private_pages) == 0x84 &&
               offsetof(struct xp_process, io) == 0x88, "process");
_Static_assert(sizeof(struct xp_thread) == 0x40 && offsetof(struct xp_thread, client_process) == 0x20 &&
               offsetof(struct xp_thread, priority) == 0x28 && offsetof(struct xp_thread, wait_reason) == 0x38, "thread");
_Static_assert(sizeof(struct xp_extended_thread) == 0x60 && offsetof(struct xp_extended_thread, teb) == 0x4c, "extended thread");
_Static_assert(sizeof(struct xp_processor_performance) == 0x30 &&
               offsetof(struct xp_processor_performance, interrupt_count) == 0x28, "processor performance");
_Static_assert(sizeof(struct xp_module) == 0x11c && offsetof(struct xp_module, load_order) == 0x14 &&
               offsetof(struct xp_module, path) == 0x1c, "module");
_Static_assert(sizeof(struct xp_file_cache) == 0x24, "file cache");
_Static_assert(sizeof(struct xp_interrupt) == 0x18, "interrupt");
_Static_assert(sizeof(struct xp_time_adjust) == 0x0c, "time adjust");
_Static_assert(sizeof(struct xp_registry_quota) == 0x0c, "registry quota");

/* The clock interval GetSystemTimeAdjustment reports (kernel32 win98.c). */
#define XP_TIME_INCREMENT 100000u

static NTSTATUS transport(int32_t s) {
    if (s < 0 && s >= -4095)
        return s == -12 ? STATUS_NO_MEMORY : s == -14 ? STATUS_ACCESS_VIOLATION
                                                       : STATUS_INVALID_PARAMETER;
    return s;
}

/* ---- Data the kernel already provides ---- */
#ifdef W32_HOST_MODEL
/* Host models supply the shared page, the native gate and cpuid. */
const volatile uint8_t *w32_nt_shared_page __attribute__((weak));
#define NT_SHARED w32_nt_shared_page
extern int32_t w32_nt_host_gate(uint32_t, uintptr_t, uintptr_t, uintptr_t) __attribute__((weak));
extern void w32_nt_host_cpuid(uint32_t, uint32_t[4]) __attribute__((weak));
#pragma weak w32_shim_current
#else
#define NT_SHARED ((const volatile uint8_t *)(uintptr_t)CIUKI_W32_SHARED)
#endif
static const struct ciuki_w32_compat *shims(void) {
#ifdef W32_HOST_MODEL
    if (!w32_shim_current) return 0;
#endif
    return w32_shim_current();
}
static int32_t native_call(uint32_t op, uintptr_t ebx, uintptr_t ecx, uintptr_t edx) {
#ifdef W32_HOST_MODEL
    return w32_nt_host_gate ? w32_nt_host_gate(op, ebx, ecx, edx) : -38;
#else
    int32_t result;
    __asm__ volatile("pushl %%ebp; xorl %%ebp,%%ebp; int $0x80; popl %%ebp"
                     : "=a"(result) : "a"(op), "b"(ebx), "c"(ecx), "d"(edx), "S"(0), "D"(0)
                     : "memory", "cc");
    return result;
#endif
}
static void cpu_query(uint32_t leaf, uint32_t r[4]) {
#ifdef W32_HOST_MODEL
    if (w32_nt_host_cpuid) { w32_nt_host_cpuid(leaf, r); return; }
#endif
    __asm__ volatile("cpuid" : "=a"(r[0]), "=b"(r[1]), "=c"(r[2]), "=d"(r[3]) : "a"(leaf), "c"(0));
}
/* A KSYSTEM_TIME of the shared page, read until High1Time and High2Time
 * agree (the kernel stores High2, Low, High1). */
static int ksystem(const volatile struct ciuki_w32_ksystem_time *t, int64_t *value) {
    for (unsigned tries = 0; tries < 16; tries++) {
        int32_t high = t->high1;
        __asm__ volatile("" ::: "memory");
        uint32_t low = t->low;
        __asm__ volatile("" ::: "memory");
        if (high == t->high2) {
            *value = (int64_t)(((uint64_t)(uint32_t)high << 32) | low);
            return 1;
        }
    }
    return 0;
}
/* KUSER_SHARED_DATA, published once the first tick has set the multiplier. */
static const volatile struct ciuki_w32_kuser *kuser(void) {
    const volatile struct ciuki_w32_kuser *k = (const volatile struct ciuki_w32_kuser *)NT_SHARED;
    return k && k->tick_count_multiplier ? k : 0;
}
struct clock { int64_t now, boot, bias; uint32_t zone; };
static void clock_read(struct clock *c) {
    *c = (struct clock){0};
    const volatile struct ciuki_w32_kuser *k = kuser();
    int64_t since = 0;
    if (k && ksystem(&k->system_time, &c->now) && ksystem(&k->interrupt_time, &since)) {
        if (!ksystem(&k->time_zone_bias, &c->bias)) c->bias = 0;
        c->zone = k->time_zone_id;
    } else {
        since = 0;
        if (NT_SERVICE(NtQuerySystemTime)(&c->now)) c->now = 0;
    }
    c->boot = c->now - since;
}
/* W32_S_MEMORY: usable and free pages, with the process's memory shim cap,
 * as GlobalMemoryStatusEx (kernel32 time.c) reports them. */
static void memory_pages(uint32_t *total, uint32_t *available) {
    struct ciuki_w32_system_args a = {.header = {1, sizeof(a), W32_SYSTEM, 0}, .action = W32_S_MEMORY};
    uint32_t t = 0, v = 0;
    if (!transport(w32_ciuki_call(&a, sizeof(a))) && !a.error) { t = a.low; v = a.high; }
    else {
        const volatile struct ciuki_w32_kuser *k = kuser();
        t = k ? k->number_of_physical_pages : 0;
    }
    const struct ciuki_w32_compat *c = shims();
    uint32_t cap = c && c->memory_mib ? c->memory_mib * 256u : 0;
    if (cap && t > cap) t = cap;
    if (v > t) v = t;
    *total = t;
    *available = v;
}
/* Call 70's system header (counts, idle ticks, disk traffic). */
static int system_header(struct ciuki_proc_system *out) {
    union { struct ciuki_proc_system system; uint8_t raw[CIUKI_PROC_LIST_MIN]; } u;
    w32_fill(&u, 0, sizeof(u));
    if (native_call(CIUKI_SYS_PROC_LIST, (uintptr_t)&u, sizeof(u), 0) < 0 ||
        u.system.version != CIUKI_PROC_VERSION)
        return 0;
    *out = u.system;
    return 1;
}

/* ---- Fixed records ---- */
static void basic_info(struct xp_basic *b) {
    uint32_t total, available;
    memory_pages(&total, &available);
    *b = (struct xp_basic){.timer_resolution = XP_TIME_INCREMENT, .page_size = 4096,
        .physical_pages = total, .lowest_page = 1, .highest_page = total,
        .granularity = 65536, .minimum_address = 0x10000, .maximum_address = 0x7ffeffff,
        .affinity = 1, .processors = 1};
}
/* Architecture 0 (Intel), level and revision as GetSystemInfo (kernel32
 * time.c), feature bits as Wine 10.0 get_cpuinfo maps CPUID for i386
 * (winternl.h CPU_FEATURE_*), limited to the bits XP-era processors have. */
static void processor_info(struct xp_processor *p) {
    uint32_t r[4], ext[4] = {0}, max_ext[4];
    cpu_query(1, r);
    cpu_query(0x80000000u, max_ext);
    if (max_ext[0] >= 0x80000001u && max_ext[0] < 0x8000ffffu) cpu_query(0x80000001u, ext);
    uint32_t cpu = r[0], ecx = r[2], edx = r[3];
    uint16_t level = (uint16_t)((cpu >> 8) & 15);
    if (level == 15) level = (uint16_t)(level + ((cpu >> 20) & 255));
    uint16_t revision = (uint16_t)(((((cpu >> 4) & 15) | ((cpu >> 12) & 0xf0)) << 8) | (cpu & 15));
    uint32_t f = 0x5 | 0x200 | 0x14;    /* VME, X86, PGE: Wine's i386 baseline */
    if (edx & (1u << 3)) f |= 0x24;     /* PSE */
    if (edx & (1u << 4)) f |= 0x2;      /* TSC */
    if (edx & (1u << 6)) f |= 0x200000; /* PAE */
    if (edx & (1u << 8)) f |= 0x80;     /* CX8 */
    if (edx & (1u << 11)) f |= 0x1000;  /* SEP */
    if (edx & (1u << 12)) f |= 0x40;    /* MTRR */
    if (edx & (1u << 15)) f |= 0x8;     /* CMOV */
    if (edx & (1u << 16)) f |= 0x400;   /* PAT */
    if (edx & (1u << 23)) f |= 0x100;   /* MMX */
    if (edx & (1u << 24)) f |= 0x800;   /* FXSR */
    if (edx & (1u << 25)) f |= 0x2000;  /* SSE */
    if (edx & (1u << 26)) f |= 0x10000; /* SSE2 */
    if (ecx & 1u) f |= 0x80000;         /* SSE3 */
    if (ext[3] & (1u << 31)) f |= 0x4000;     /* 3DNOW */
    if (ext[3] & (1u << 20)) f |= 0x20000000; /* NX */
    *p = (struct xp_processor){.architecture = 0, .level = level, .revision = revision, .features = f};
}
static void performance_info(struct xp_performance *p) {
    uint32_t total, available;
    memory_pages(&total, &available);
    struct ciuki_proc_system s;
    w32_fill(p, 0, sizeof(*p));
    if (system_header(&s)) {
        p->idle_time = (int64_t)s.idle_ticks * (10000000 / (s.tick_hz ? s.tick_hz : 1000));
        p->io_read_bytes = (int64_t)s.disk_read_kib * 1024;
        p->io_write_bytes = (int64_t)s.disk_write_kib * 1024;
    }
    /* No paging file: the commit limit is physical memory (GlobalMemoryStatusEx). */
    p->available_pages = available;
    p->committed_pages = total - available;
    p->commit_limit = total;
    p->peak_commitment = total - available;
}
static void timeofday_info(struct xp_timeofday *t) {
    struct clock c;
    clock_read(&c);
    *t = (struct xp_timeofday){.boot_time = c.boot, .current_time = c.now,
        .time_zone_bias = c.bias, .time_zone_id = c.zone};
}
static void processor_performance(struct xp_processor_performance *p) {
    struct ciuki_proc_system s;
    w32_fill(p, 0, sizeof(*p));
    if (!system_header(&s)) return;
    int64_t unit = 10000000 / (s.tick_hz ? s.tick_hz : 1000);
    /* XP's KernelTime includes the idle time. */
    p->idle_time = (int64_t)s.idle_ticks * unit;
    p->kernel_time = (int64_t)s.total_ticks * unit;
    p->interrupt_count = (uint32_t)s.total_ticks;
}

/* ---- SystemModuleInformation ---- */
struct module_row { const char *path; uint32_t base, size; };
/* The kernel modules of a Windows XP SP2 uniprocessor ACPI machine, in load
 * order: the loader's images and boot drivers, then the system drivers and
 * win32k.sys. Bases and sizes are representative of such a machine.
 * secdrv.sys, Macrovision's driver that ships with XP, is listed only when
 * the process's Secdrv shim makes the SCM answer it as a running kernel
 * driver (advapi32 security.c); it is the last one loaded. */
static const struct module_row xp_modules[] = {
    {"\\WINDOWS\\system32\\ntoskrnl.exe", 0x804d7000u, 0x20b000u},
    {"\\WINDOWS\\system32\\hal.dll", 0x806e2000u, 0x20000u},
    {"\\WINDOWS\\system32\\KDCOM.DLL", 0xf8b9a000u, 0x2000u},
    {"\\WINDOWS\\system32\\BOOTVID.dll", 0xf8aaa000u, 0x3000u},
    {"ACPI.sys", 0xf856b000u, 0x2e000u},
    {"\\WINDOWS\\system32\\DRIVERS\\WMILIB.SYS", 0xf8b9c000u, 0x2000u},
    {"pci.sys", 0xf855a000u, 0x11000u},
    {"isapnp.sys", 0xf865b000u, 0x10000u},
    {"pciide.sys", 0xf8d29000u, 0x1000u},
    {"\\WINDOWS\\system32\\DRIVERS\\PCIIDEX.SYS", 0xf89db000u, 0x7000u},
    {"MountMgr.sys", 0xf866b000u, 0xb000u},
    {"ftdisk.sys", 0xf853b000u, 0x1f000u},
    {"dmload.sys", 0xf8b9e000u, 0x2000u},
    {"dmio.sys", 0xf8515000u, 0x26000u},
    {"PartMgr.sys", 0xf89e3000u, 0x5000u},
    {"VolSnap.sys", 0xf867b000u, 0xd000u},
    {"atapi.sys", 0xf84fd000u, 0x18000u},
    {"disk.sys", 0xf868b000u, 0x9000u},
    {"\\WINDOWS\\system32\\DRIVERS\\CLASSPNP.SYS", 0xf869b000u, 0xd000u},
    {"fltMgr.sys", 0xf84dd000u, 0x20000u},
    {"sr.sys", 0xf84cb000u, 0x12000u},
    {"KSecDD.sys", 0xf84b4000u, 0x17000u},
    {"Ntfs.sys", 0xf8427000u, 0x8d000u},
    {"NDIS.sys", 0xf83fa000u, 0x2d000u},
    {"Mup.sys", 0xf83e0000u, 0x1a000u},
    {"\\SystemRoot\\system32\\DRIVERS\\i8042prt.sys", 0xf86ab000u, 0xd000u},
    {"\\SystemRoot\\system32\\DRIVERS\\kbdclass.sys", 0xf8a0b000u, 0x6000u},
    {"\\SystemRoot\\system32\\DRIVERS\\mouclass.sys", 0xf8a13000u, 0x6000u},
    {"\\SystemRoot\\system32\\DRIVERS\\cdrom.sys", 0xf86bb000u, 0xd000u},
    {"\\SystemRoot\\system32\\DRIVERS\\redbook.sys", 0xf86cb000u, 0x10000u},
    {"\\SystemRoot\\system32\\DRIVERS\\imapi.sys", 0xf86db000u, 0xb000u},
    {"\\SystemRoot\\system32\\DRIVERS\\audstub.sys", 0xf8bc2000u, 0x1000u},
    {"\\SystemRoot\\system32\\DRIVERS\\tcpip.sys", 0xf2b5a000u, 0x58000u},
    {"\\SystemRoot\\System32\\Drivers\\Fs_Rec.SYS", 0xf8ba0000u, 0x2000u},
    {"\\SystemRoot\\System32\\Drivers\\Null.SYS", 0xf8d1f000u, 0x1000u},
    {"\\SystemRoot\\System32\\Drivers\\Beep.SYS", 0xf8ba2000u, 0x2000u},
    {"\\SystemRoot\\System32\\drivers\\vga.sys", 0xf8a1b000u, 0x5000u},
    {"\\SystemRoot\\System32\\Drivers\\Msfs.SYS", 0xf8ba4000u, 0x2000u},
    {"\\SystemRoot\\System32\\Drivers\\Npfs.SYS", 0xf8a23000u, 0x8000u},
    {"\\SystemRoot\\System32\\Drivers\\Cdfs.SYS", 0xf87bb000u, 0x10000u},
    {"\\SystemRoot\\System32\\win32k.sys", 0xbf800000u, 0x1c1000u},
    {"\\SystemRoot\\System32\\drivers\\Dxapi.sys", 0xf8bfe000u, 0x3000u},
    {"\\SystemRoot\\System32\\watchdog.sys", 0xf8a2b000u, 0x5000u},
    {"\\SystemRoot\\System32\\drivers\\dxg.sys", 0xbf9c1000u, 0x12000u},
    {"\\SystemRoot\\System32\\drivers\\dxgthk.sys", 0xf8d2d000u, 0x1000u},
    {"\\SystemRoot\\System32\\vga.dll", 0xbf9d3000u, 0x5000u},
    {"\\SystemRoot\\System32\\Drivers\\Fastfat.SYS", 0xf2a5a000u, 0x23000u},
};
#define XP_MODULES (sizeof(xp_modules) / sizeof(xp_modules[0]))
static const struct module_row xp_secdrv = {"\\SystemRoot\\system32\\DRIVERS\\secdrv.sys", 0xf2a2a000u, 0xb000u};
static int secdrv_listed(void) {
    const struct ciuki_w32_compat *c = shims();
    return c && (c->mask & W32_SHIM_BIT(W32_SH_SECDRV));
}
/* ExpQueryModuleInformation (ReactOS ntoskrnl/ex/sysinfo.c, Chappell): the
 * required length is always returned; the count is written once the buffer
 * holds it and each whole entry that fits is written. */
static NTSTATUS module_info(uint8_t *out, ULONG bytes, ULONG *length) {
    uint32_t count = (uint32_t)XP_MODULES + (secdrv_listed() ? 1u : 0u);
    ULONG needed = 4 + count * (ULONG)sizeof(struct xp_module);
    *length = needed;
    NTSTATUS status = 0;
    if (bytes >= 4) status = w32_nt_copy(out, &count, 4);
    for (uint32_t i = 0; !status && i < count && 4 + (i + 1) * sizeof(struct xp_module) <= bytes; i++) {
        const struct module_row *row = i < XP_MODULES ? &xp_modules[i] : &xp_secdrv;
        struct xp_module m;
        w32_fill(&m, 0, sizeof(m));
        m.image_base = row->base;
        m.image_size = row->size;
        m.load_order = (uint16_t)i;
        m.load_count = 1;
        unsigned n = 0, file = 0;
        for (; row->path[n] && n < sizeof(m.path) - 1; n++) {
            m.path[n] = row->path[n];
            if (row->path[n] == '\\') file = n + 1;
        }
        m.file_name_offset = (uint16_t)file;
        status = w32_nt_copy(out + 4 + i * sizeof(struct xp_module), &m, sizeof(m));
    }
    return status ? status : bytes < needed ? STATUS_INFO_LENGTH_MISMATCH : 0;
}

/* ---- SystemProcessInformation / SystemExtendedProcessInformation ---- */
/* The scratch state of one query lives in pages of its own, allocated and
 * released by the call (no process heap use, as a native service never
 * allocates in the caller's heap, and no shared state: a thread suspended
 * or terminated inside the query holds nothing another query needs). */
#define SYS_PROCESSES CIUKI_PROCESS_MAX
#define SYS_THREADS CIUKI_THREAD_MAX
struct sys_process { uint32_t pid, parent, threads; char name[32]; };
struct sys_scratch {
    struct {
        struct ciuki_proc_system system;
        struct ciuki_proc_record records[CIUKI_PROCESS_MAX];
    } list;
    struct sys_process processes[SYS_PROCESSES];
    struct { uint32_t tid, owner; } threads[SYS_THREADS];
};
/* Per-call scratch pages, released before the call returns. */
static NTSTATUS pages_alloc(ULONG size, void **out) {
    void *base = 0;
    NTSTATUS s = NT_SERVICE(NtAllocateVirtualMemory)((void *)(intptr_t)-1, &base, 0, &size,
                                                     W32_MEM_COMMIT | W32_MEM_RESERVE, W32_PAGE_READWRITE);
    *out = s ? 0 : base;
    return s;
}
static void pages_free(void *pages) {
    void *base = pages;
    ULONG size = 0;
    (void)NT_SERVICE(NtFreeVirtualMemory)((void *)(intptr_t)-1, &base, &size, W32_MEM_RELEASE);
}
static NTSTATUS scratch_alloc(struct sys_scratch **out) {
    void *base;
    NTSTATUS s = pages_alloc(sizeof(struct sys_scratch), &base);
    *out = base;
    return s;
}
static void scratch_free(struct sys_scratch *s) { pages_free(s); }
static NTSTATUS snapshot_call(struct ciuki_w32_snapshot_args *a) {
    a->header = (struct ciuki_w32_header){1, sizeof(*a), W32_SNAPSHOT, 0};
    NTSTATUS s = transport(w32_ciuki_call(a, sizeof(*a)));
    return s ? s : a->error ? w32_status_from_error(a->error) : 0;
}
/* The processes and threads of the Toolhelp snapshot (kernel snapshot.c),
 * so the list agrees with CreateToolhelp32Snapshot. */
static NTSTATUS collect(struct sys_scratch *x, unsigned *processes, unsigned *threads) {
    struct ciuki_w32_snapshot_args a = {.action = 1, .flags = 2 | 4};
    NTSTATUS status = snapshot_call(&a);
    if (status) return status;
    uint32_t handle = a.result;
    struct ciuki_w32_snapshot_entry e;
    *processes = *threads = 0;
    for (uint32_t kind = 0; kind < 2; kind++) {
        for (uint32_t action = 2;; action = 3) {
            a = (struct ciuki_w32_snapshot_args){.action = action, .handle = handle, .flags = kind,
                .buffer = W32_PTR(&e), .bytes = sizeof(e)};
            if (snapshot_call(&a) || a.result != 1) break;
            if (kind == 0 && *processes < SYS_PROCESSES) {
                struct sys_process *p = &x->processes[(*processes)++];
                p->pid = e.id;
                p->parent = e.parent;
                p->threads = 0;
                for (unsigned i = 0; i < sizeof(p->name); i++)
                    p->name[i] = i + 1 < sizeof(p->name) ? e.name[i] : 0;
            } else if (kind == 1 && *threads < SYS_THREADS) {
                x->threads[*threads].tid = e.id;
                x->threads[(*threads)++].owner = e.owner;
            }
        }
    }
    /* NtClose's object path (a snapshot is never a registry key). */
    struct ciuki_w32_object_args close = {.header = {1, sizeof(close), W32_OBJECT, 0},
                                          .action = W32_OBJ_CLOSE, .handle = handle};
    (void)w32_ciuki_call(&close, sizeof(close));
    for (unsigned t = 0; t < *threads; t++)
        for (unsigned p = 0; p < *processes; p++)
            if (x->processes[p].pid == x->threads[t].owner) { x->processes[p].threads++; break; }
    /* Times and working sets from call 70, matched by PID. */
    w32_fill(&x->list, 0, sizeof(x->list));
    if (native_call(CIUKI_SYS_PROC_LIST, (uintptr_t)&x->list, sizeof(x->list), 0) < 0 ||
        x->list.system.version != CIUKI_PROC_VERSION)
        w32_fill(&x->list, 0, sizeof(x->list));
    return 0;
}
static const struct ciuki_proc_record *times_of(const struct sys_scratch *x, uint32_t pid) {
    for (uint32_t i = 0; i < x->list.system.records && i < CIUKI_PROCESS_MAX; i++)
        if (x->list.records[i].pid == pid) return &x->list.records[i];
    return 0;
}
static unsigned name_chars(const char *name) {
    unsigned n = 0;
    while (n < 31 && name[n]) n++;
    return n;
}
/* Wine 10.0 get_system_process_info with XP's records: whole records are
 * written while they fit; the idle process (PID 0) comes first, as on XP. */
static NTSTATUS process_info(ULONG kind, uint8_t *out, ULONG bytes, ULONG *length) {
    unsigned processes, threads;
    struct sys_scratch *x;
    NTSTATUS status = scratch_alloc(&x);
    if (status) return status;
    status = collect(x, &processes, &threads);
    if (status) { scratch_free(x); return status; }
    struct clock c;
    clock_read(&c);
    uint32_t hz = x->list.system.tick_hz ? x->list.system.tick_hz : 1000;
    int64_t unit = 10000000 / hz;
    ULONG thread_size = kind == 57 ? sizeof(struct xp_extended_thread) : sizeof(struct xp_thread);
    ULONG total = 0;
    for (unsigned i = 0; i <= processes; i++) {
        const struct sys_process *p = i ? &x->processes[i - 1] : 0;
        unsigned count = p ? p->threads : 1, chars = p ? name_chars(p->name) : 0;
        ULONG name_bytes = p ? ((2 * (chars + 1) + 7) & ~7u) : 0;
        ULONG record = sizeof(struct xp_process) + count * thread_size + name_bytes;
        ULONG at = total;
        total += record;
        if (status || total > bytes) continue;
        struct xp_process r;
        w32_fill(&r, 0, sizeof(r));
        r.next = i < processes ? record : 0;
        r.threads = count;
        if (p) {
            const struct ciuki_proc_record *t = times_of(x, p->pid);
            r.base_priority = 8;
            r.pid = p->pid;
            r.parent = p->parent;
            if (t) {
                r.create_time = c.boot + (int64_t)t->start_tick * unit;
                r.user_time = (int64_t)t->cpu_ticks * unit;
                uint32_t set = t->resident_pages * 4096u;
                r.peak_virtual = r.virtual_size = r.peak_working_set = r.working_set = set;
                r.pagefile = r.peak_pagefile = r.private_pages = set;
            }
            r.name_length = (uint16_t)(2 * chars);
            r.name_maximum = (uint16_t)name_bytes;
            r.name_buffer = W32_PTR(out + at + sizeof(r) + count * thread_size);
        } else
            r.kernel_time = (int64_t)x->list.system.idle_ticks * unit;
        status = w32_nt_copy(out + at, &r, sizeof(r));
        /* Thread records: Wine fills the client ID and priorities; times,
         * state and wait reason stay zero. The idle thread is {0, 0}. */
        struct xp_extended_thread th;
        uint8_t *slot = out + at + sizeof(r);
        if (!status && !p) {
            w32_fill(&th, 0, sizeof(th));
            th.thread.kernel_time = r.kernel_time;
            status = w32_nt_copy(slot, &th, thread_size);
        }
        for (unsigned t = 0, written = 0; !status && p && t < threads && written < count; t++) {
            if (x->threads[t].owner != p->pid) continue;
            w32_fill(&th, 0, sizeof(th));
            th.thread.client_process = p->pid;
            th.thread.client_thread = x->threads[t].tid;
            th.thread.priority = th.thread.base_priority = 8;
            status = w32_nt_copy(slot + written++ * thread_size, &th, thread_size);
        }
        if (!status && p) {
            WCHAR name[32];
            w32_fill(name, 0, sizeof(name));
            for (unsigned n = 0; n < chars; n++) name[n] = w32_ansi_decode((uint8_t)p->name[n]);
            uint8_t *dest = out + at + sizeof(r) + count * thread_size;
            status = w32_nt_copy(dest, name, 2 * (chars + 1));
            if (!status && name_bytes > 2 * (chars + 1)) {
                static const uint8_t zero[8];
                status = w32_nt_copy(dest + 2 * (chars + 1), zero, name_bytes - 2 * (chars + 1));
            }
        }
    }
    scratch_free(x);
    if (status) return status;
    /* XP returns no length when the list does not fit: Wine's conformance
     * test (info.c test_query_process) records that only Windows Server 2003
     * and later return the needed size. */
    if (total > bytes) { *length = 0; return STATUS_INFO_LENGTH_MISMATCH; }
    *length = total;
    return 0;
}

/* NtQueryInformationProcess(ProcessVmCounters) (native.c, fx-w32user): the
 * process's resident pages from call 70, the figure the class 5 records
 * above report; 0 when the kernel does not list the PID. */
uint32_t w32_nt_resident_pages(uint32_t pid) {
    struct sys_scratch *x;
    uint32_t pages = 0;
    if (scratch_alloc(&x)) return 0;
    w32_fill(&x->list, 0, sizeof(x->list));
    if (native_call(CIUKI_SYS_PROC_LIST, (uintptr_t)&x->list, sizeof(x->list), 0) >= 0 &&
        x->list.system.version == CIUKI_PROC_VERSION) {
        const struct ciuki_proc_record *t = times_of(x, pid);
        if (t) pages = t->resident_pages;
    }
    scratch_free(x);
    return pages;
}

/* ---- SystemHandleInformation (16), SystemExtendedHandleInformation (64) ---- */
/* Wine 10.0 dlls/ntdll/unix/system.c: a buffer below the header and one
 * entry is a mismatch with ReturnLength 0; a list that does not fit is a
 * mismatch with the size it needs and nothing written; otherwise the count
 * and the entries, ReturnLength = FIELD_OFFSET(..., Handle[count]). The
 * rows come from the kernel's W32_S_HANDLES (server/handle.c
 * get_system_handles); Object stays 0 as in Wine. */
#pragma pack(push, 4)
struct xp_handle {                      /* SYSTEM_HANDLE_ENTRY (Wine winternl.h) */
    uint32_t pid;
    uint8_t type, attributes;
    uint16_t handle;
    uint32_t object, access;
};
struct xp_handle_ex {                   /* SYSTEM_HANDLE_TABLE_ENTRY_INFO_EX */
    uint32_t object, pid, handle, access;
    uint16_t backtrace, type;
    uint32_t attributes, reserved;
};
#pragma pack(pop)
_Static_assert(sizeof(struct xp_handle) == 16 && offsetof(struct xp_handle, handle) == 6 &&
               offsetof(struct xp_handle, access) == 12, "handle entry");
_Static_assert(sizeof(struct xp_handle_ex) == 28 && offsetof(struct xp_handle_ex, type) == 18 &&
               offsetof(struct xp_handle_ex, attributes) == 20, "extended handle entry");
/* The object type index Wine 10.0 reports for each kind: the position of
 * its type in server/directory.c types[] (Token 3, Process 5, Thread 6,
 * Event 8, Mutant 9, Semaphore 10, Timer 11, WindowStation 13, File 17,
 * Section 18). A find or change-notification handle is a directory File
 * there (NtOpenFile), a Toolhelp snapshot a Section (kernel32 toolhelp.c
 * maps one); the internal kinds never sit in a handle table. */
static uint8_t handle_type(uint32_t kind) {
    switch (kind) {
    case W32_OBJ_TOKEN: return 3;
    case W32_OBJ_PROCESS: return 5;
    case W32_OBJ_THREAD: return 6;
    case W32_OBJ_EVENT: return 8;
    case W32_OBJ_MUTEX: return 9;
    case W32_OBJ_SEMAPHORE: return 10;
    case W32_OBJ_TIMER: return 11;
    case W32_OBJ_WINSTATION: return 13;
    case W32_OBJ_SECTION: case W32_OBJ_VIEW: case W32_OBJ_SNAPSHOT: return 18;
    default: return 17;                 /* FILE, FIND, CHANGE */
    }
}
static NTSTATUS handles_query(struct ciuki_w32_system_args *a) {
    a->header = (struct ciuki_w32_header){1, sizeof(*a), W32_SYSTEM, 0};
    a->action = W32_S_HANDLES;
    NTSTATUS s = transport(w32_ciuki_call(a, sizeof(*a)));
    return s ? s : a->error ? w32_status_from_error(a->error) : 0;
}
static NTSTATUS handle_info(ULONG kind, uint8_t *out, ULONG bytes, ULONG *length) {
    const ULONG header = kind == 16 ? 4 : 8;
    const ULONG entry = kind == 16 ? sizeof(struct xp_handle) : sizeof(struct xp_handle_ex);
    if (bytes < header + entry) return STATUS_INFO_LENGTH_MISMATCH;
    const ULONG room = (bytes - header) / entry;
    struct ciuki_w32_system_args a = {0};
    NTSTATUS status = handles_query(&a);
    if (status) return status;
    uint32_t count = a.result;
    /* Rows for the count plus handles opened meanwhile; a table that grew
     * past them is read again. */
    for (unsigned tries = 0; tries < 4 && count <= room; tries++) {
        uint32_t capacity = count + 16 < W32_HANDLES_MAX ? count + 16 : W32_HANDLES_MAX;
        struct ciuki_w32_handle_entry *rows;
        status = pages_alloc(capacity * (ULONG)sizeof(*rows), (void **)&rows);
        if (status) return status;
        a = (struct ciuki_w32_system_args){.low = W32_PTR(rows), .extra = capacity};
        status = handles_query(&a);
        count = a.result;
        if (status || count > a.value || count > room) {
            pages_free(rows);
            if (status) return status;
            continue;
        }
        uint32_t head[2] = {count, 0};      /* Count, or NumberOfHandles and Reserved */
        status = w32_nt_copy(out, head, header);
        for (uint32_t i = 0; !status && i < count; i++) {
            const struct ciuki_w32_handle_entry *r = &rows[i];
            if (kind == 16) {
                struct xp_handle h = {.pid = r->pid, .type = handle_type(r->type),
                    .attributes = (uint8_t)r->attributes, .handle = (uint16_t)r->handle, .access = r->access};
                status = w32_nt_copy(out + header + i * entry, &h, sizeof(h));
            } else {
                struct xp_handle_ex h = {.pid = r->pid, .handle = r->handle, .access = r->access,
                    .type = handle_type(r->type), .attributes = r->attributes};
                status = w32_nt_copy(out + header + i * entry, &h, sizeof(h));
            }
        }
        pages_free(rows);
        if (!status) *length = header + count * entry;
        return status;
    }
    *length = header + count * entry;
    return STATUS_INFO_LENGTH_MISMATCH;
}

/* ---- The service ---- */
/* Copy a fixed record: `exact` classes need the exact size, the others at
 * least the record. */
static NTSTATUS fixed(void *out, ULONG bytes, const void *data, ULONG size, int exact, ULONG *length) {
    *length = size;
    if (exact ? bytes != size : bytes < size) return STATUS_INFO_LENGTH_MISMATCH;
    return w32_nt_copy(out, data, size);
}
static NTSTATUS query(ULONG kind, uint8_t *out, ULONG bytes, ULONG *length) {
    *length = 0;
    switch (kind) {
    case 0: case 62: {                  /* Basic, EmulationBasic: exact */
        struct xp_basic b;
        basic_info(&b);
        return fixed(out, bytes, &b, sizeof(b), 1, length);
    }
    case 1: case 63: {                  /* Processor, EmulationProcessor: at least */
        struct xp_processor p;
        processor_info(&p);
        return fixed(out, bytes, &p, sizeof(p), 0, length);
    }
    case 2: {                           /* Performance: at least */
        struct xp_performance p;
        performance_info(&p);
        return fixed(out, bytes, &p, sizeof(p), 0, length);
    }
    case 3: {                           /* TimeOfDay: up to 0x30 bytes */
        struct xp_timeofday t;
        timeofday_info(&t);
        if (bytes > sizeof(t)) return STATUS_INFO_LENGTH_MISMATCH; /* XP: length 0 */
        *length = bytes;
        return bytes ? w32_nt_copy(out, &t, bytes) : 0;
    }
    case 5: case 57:                    /* Process, ExtendedProcess */
        return process_info(kind, out, bytes, length);
    case 8: {                           /* ProcessorPerformance: one per CPU */
        struct xp_processor_performance p;
        if (bytes < sizeof(p)) return STATUS_INFO_LENGTH_MISMATCH; /* Wine: length 0 */
        processor_performance(&p);
        *length = sizeof(p);
        return w32_nt_copy(out, &p, sizeof(p));
    }
    case 11:                            /* Module */
        return module_info(out, bytes, length);
    case 16: case 64:                   /* Handle, ExtendedHandle (fx-w32user) */
        return handle_info(kind, out, bytes, length);
    case 21: {                          /* FileCache: 0x24, at least 0x0C on x86 */
        struct xp_file_cache f;
        w32_fill(&f, 0, sizeof(f));
        if (bytes < 12) { *length = 12; return STATUS_INFO_LENGTH_MISMATCH; }
        *length = bytes < sizeof(f) ? 12 : sizeof(f);
        return w32_nt_copy(out, &f, *length);
    }
    case 23: {                          /* Interrupt: one per CPU */
        struct xp_interrupt i = {.time_increment = XP_TIME_INCREMENT};
        if (bytes < sizeof(i)) { *length = sizeof(i); return STATUS_INFO_LENGTH_MISMATCH; }
        return w32_nt_copy(out, &i, sizeof(i)); /* XP: success with length 0 */
    }
    case 28: {                          /* TimeAdjustment: exact, XP length 0 */
        struct xp_time_adjust t = {XP_TIME_INCREMENT, XP_TIME_INCREMENT, 1, {0}};
        if (bytes != sizeof(t)) return STATUS_INFO_LENGTH_MISMATCH;
        return w32_nt_copy(out, &t, sizeof(t));
    }
    case 35: {                          /* KernelDebugger: no debugger */
        const uint8_t value[2] = {0, 1};
        return fixed(out, bytes, value, 2, 0, length);
    }
    case 37: {                          /* RegistryQuota: Wine's 32 MB answer */
        struct xp_registry_quota q = {0x2000000u, 0x200000u, 0x200000u};
        return fixed(out, bytes, &q, sizeof(q), 0, length);
    }
    case 44: {                          /* CurrentTimeZone: at least 172 (Wine), fx-w32user */
        uint32_t zone[43];              /* RTL_TIME_ZONE_INFORMATION */
        w32_nt_time_zone(zone);
        return fixed(out, bytes, zone, sizeof(zone), 0, length);
    }
    case 58: {                          /* RecommendedSharedDataAlignment */
        uint32_t line = 64;
        return fixed(out, bytes, &line, 4, 0, length);
    }
    /* Classes XP 5.1 keeps without an implementation (Chappell). */
    case 4: case 10: case 14: case 15: case 25: case 29:
        return STATUS_NOT_IMPLEMENTED;
    case 6:
        return STATUS_NOT_SUPPORTED;
    default:
        return STATUS_INVALID_INFO_CLASS;
    }
}
static int fault_status(NTSTATUS s) {
    return s == STATUS_ACCESS_VIOLATION || s == STATUS_IN_PAGE_ERROR ||
           s == STATUS_GUARD_PAGE_VIOLATION || s == STATUS_DATATYPE_MISALIGNMENT;
}
/* NT's order: probe the buffer (ULONG alignment, BOOLEAN for class 35) and
 * ReturnLength, zero ReturnLength, answer the class, then store the length
 * the class produced. Wine 10.0 also stores the length on every path, 0 for
 * a class it does not know. */
NTSTATUS W32API NT_SERVICE(NtQuerySystemInformation)(ULONG kind, void *out, ULONG bytes, ULONG *returned) {
    NTSTATUS status = 0;
    if (bytes && kind != 35 && ((uintptr_t)out & 3)) status = STATUS_DATATYPE_MISALIGNMENT;
    else if (bytes) status = w32_nt_probe_write(out, bytes);
    if (!status && returned) {
        ULONG zero = 0;
        status = ((uintptr_t)returned & 3) ? STATUS_DATATYPE_MISALIGNMENT : w32_nt_copy(returned, &zero, 4);
    }
    if (!status) {
        ULONG length = 0;
        status = query(kind, out, bytes, &length);
        if (returned && !fault_status(status)) {
            NTSTATUS fault = w32_nt_copy(returned, &length, 4);
            if (fault) status = fault;
        }
    }
    return w32_nt_note("NtQuerySystemInformation", kind, status);
}
