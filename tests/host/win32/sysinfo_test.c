/* fx-gtasysinfo: NtQuerySystemInformation as Windows XP answers it, linked
 * against the production sysinfo.c/native.c. No game inputs: the fixture
 * kernel (memory, call 70, Toolhelp snapshot, KUSER_SHARED_DATA, CPUID) is
 * synthetic. The expected offsets are written out from the XP x86 layouts
 * (Geoff Chappell's structure pages, the XP DDK names), independently of
 * sysinfo.c's structure definitions.
 * Usage: sysinfo-test        all checks
 *        sysinfo-test probe  only the probe-then-allocate model (also run
 *                            against the base tree, where it fails)
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#define _GNU_SOURCE
#include <w32/ntdll.h>
#include <w32/shims.h>
#include <ciuki/abi.h>
#include <ciuki/w32_core.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%s:%d: CHECK(%s)\n", __FILE__, __LINE__, #x); exit(1); } } while (0)
#define MISMATCH ((NTSTATUS)0xc0000004)
#define INVALID_CLASS ((NTSTATUS)0xc0000003)
#define STALE 0x00a3f2c8u /* a heap address left in the caller's variable */

_Thread_local struct w32_teb *w32_model_teb;
W32_NORETURN void w32_terminate(uint32_t status) { (void)status; abort(); }
void W32API RtlRaiseException(struct w32_exception *r) { (void)r; abort(); }
/* Address 0x10000 faults (read or write) through the production SEH guard. */
void *w32_copy(void *d, const void *s, uint32_t n) {
    if (d == (void *)0x10000 || s == (const void *)0x10000) {
        struct w32_exception r = {.ExceptionCode = 0xc0000005};
        struct w32_context c = {0};
        struct w32_seh *frame = NtCurrentTeb()->Tib.ExceptionList, *dispatch = 0;
        while (frame && frame != (void *)~(uintptr_t)0) {
            if (frame->Handler(&r, frame, &c, &dispatch) != ExceptionContinueSearch) abort();
            frame = frame->Prev;
        }
        abort();
    }
    return n ? memmove(d, s, n) : d;
}
void *w32_fill(void *d, uint8_t v, uint32_t n) { return memset(d, v, n); }
uint32_t w32_strlen(const char *s) { return (uint32_t)strlen(s); }
WCHAR w32_ansi_decode(uint8_t c) { return c; }
static char last_note[128];
static unsigned notes;
void w32_diag(const char *event, const char *module, const char *text) {
    if (strcmp(event, "protect") || strcmp(module, "ntdll.dll")) abort();
    snprintf(last_note, sizeof(last_note), "%s", text);
    notes++;
}

/* ---- The fixture kernel ---- */
static struct ciuki_w32_compat shim;
const struct ciuki_w32_compat *w32_shim_current(void) { return &shim; }
static struct ciuki_w32_kuser kuser_page;
const volatile uint8_t *w32_nt_shared_page = (const volatile uint8_t *)&kuser_page;
static void kstore(struct ciuki_w32_ksystem_time *t, int64_t v) {
    t->high2 = (int32_t)((uint64_t)v >> 32); t->low = (uint32_t)v; t->high1 = t->high2;
}
#define NOW 0x01dd6e5c12345678ll
#define UPTIME_TICKS 500000u /* 500 s at 1000 Hz */
#define IDLE_TICKS 300000u
static void cpuid_p3(uint32_t leaf, uint32_t r[4]) {
    r[0] = r[1] = r[2] = r[3] = 0;
    if (leaf == 1) { r[0] = 0x686; r[3] = 0x0383f9ff; }  /* Pentium III, family 6 model 8 stepping 6 */
}
void w32_nt_host_cpuid(uint32_t leaf, uint32_t r[4]) { cpuid_p3(leaf, r); }
struct fixture_process { uint32_t pid, parent; const char *name; uint64_t cpu, start; uint32_t pages; };
static const struct fixture_process fixture_processes[] = {
    {1, 0, "CIUKIVMM", 1000, 0, 100},
    {12, 1, "explorer.exe", 2000, 1500, 300},
    {28, 12, "gta3.exe", 7000, 90000, 4000},
};
static const uint32_t fixture_threads[][2] = {{1, 1}, {20, 12}, {28 * 4, 28}, {21, 12}, {41, 28}, {42, 28}};
static unsigned gate_calls, snapshots_open, memory_calls;
/* The process classes take their scratch pages from NtAllocateVirtualMemory
 * per call and release them on every path (no shared state, no lock). */
static unsigned vm_allocs, vm_frees, vm_live;
static struct { uint32_t address, bytes; } vm_held[8];
int32_t w32_nt_host_gate(uint32_t op, uintptr_t buffer, uintptr_t bytes, uintptr_t flags) {
    if (op != CIUKI_SYS_PROC_LIST || flags || bytes < CIUKI_PROC_LIST_MIN || bytes > CIUKI_PROC_LIST_MAX) return -22;
    gate_calls++;
    struct ciuki_proc_system *s = (void *)buffer;
    uint32_t capacity = (uint32_t)((bytes - sizeof(*s)) / sizeof(struct ciuki_proc_record)), n = 0;
    struct ciuki_proc_record *r = (void *)(s + 1);
    for (; n < 3 && n < capacity; n++)
        r[n] = (struct ciuki_proc_record){.version = 1, .size = sizeof(r[n]), .pid = fixture_processes[n].pid,
            .ppid = fixture_processes[n].parent, .threads = 1, .resident_pages = fixture_processes[n].pages,
            .cpu_ticks = fixture_processes[n].cpu, .start_tick = fixture_processes[n].start};
    *s = (struct ciuki_proc_system){.version = CIUKI_PROC_VERSION, .size = sizeof(*s), .tick_hz = 1000,
        .records = n, .total_ticks = UPTIME_TICKS, .idle_ticks = IDLE_TICKS, .usable_pages = 65536,
        .free_pages = 40000, .processes = 3, .disk_read_kib = 2048, .disk_write_kib = 512};
    return (int32_t)n;
}
/* fx-w32user: the system time-zone record (syscall-97 record, W32_S_TIME_ZONE). */
static int zone_down, zone_flags = CIUKI_TIME_AUTO_DST;
static unsigned zone_calls;
static int32_t zone_call(struct ciuki_w32_system_args *a) {
    struct ciuki_time_zone *z = (void *)(uintptr_t)a->low;
    CHECK(a->low && a->extra == sizeof(*z) && !a->handle && !a->value && !a->high);
    CHECK(z->version == CIUKI_TIME_VERSION && z->size == sizeof(*z) && z->operation == CIUKI_TIME_GET);
    zone_calls++;
    if (zone_down) { a->error = 1314; return 0; }
    strcpy(z->zone, "Europe/Rome");
    strcpy(z->rule, "CET-1CEST,M3.5.0,M10.5.0/3");
    strcpy(z->standard_name, "CET");
    strcpy(z->daylight_name, "CEST");
    z->standard_minutes = 60;
    z->daylight_minutes = 120;
    z->offset_minutes = 60;
    z->flags = (uint32_t)zone_flags;
    return 0;
}
/* fx-w32user: the kernel's handle rows (W32_S_HANDLES): eight fixed rows,
 * then EVENT rows of PID 28; `handle_growth` rows appear after a count. */
static const struct ciuki_w32_handle_entry fixture_handles[] = {
    {1, 4, W32_OBJ_PROCESS, 0x1f0fff, 0},  {12, 4, W32_OBJ_EVENT, 0x1f0003, 2},
    {12, 8, W32_OBJ_FILE, 0x120089, 0},    {28, 4, W32_OBJ_THREAD, 0x1f03ff, 0},
    {28, 0x10, W32_OBJ_SNAPSHOT, 0, 2},    {28, 0x14, W32_OBJ_TOKEN, 8, 0},
    {28, 0x18, W32_OBJ_FIND, 1, 0},        {28, 0x4000, W32_OBJ_MUTEX, 0x1f0001, 0},
};
static const uint8_t fixture_handle_types[] = {5, 8, 17, 6, 18, 3, 17, 9};  /* Wine 10.0 server types[] */
static uint32_t handle_rows = 8, handle_growth;
static unsigned handle_calls;
static struct ciuki_w32_handle_entry handle_row(uint32_t i) {
    if (i < 8) return fixture_handles[i];
    return (struct ciuki_w32_handle_entry){28, 0x100 + 4 * i, W32_OBJ_EVENT, 0x1f0003, 0};
}
static int32_t handles_call(struct ciuki_w32_system_args *a) {
    CHECK(!a->handle && !a->value && !a->high && !a->result && !a->error);
    CHECK(!a->low == !a->extra && a->extra <= W32_HANDLES_MAX);
    handle_calls++;
    uint32_t n = 0;
    for (; n < handle_rows && n < a->extra; n++) {
        struct ciuki_w32_handle_entry r = handle_row(n);
        memcpy((uint8_t *)(uintptr_t)a->low + n * sizeof(r), &r, sizeof(r));
    }
    a->value = n;
    a->result = handle_rows;
    if (!a->extra && handle_growth) { handle_rows += handle_growth; handle_growth = 0; }
    return 0;
}
int32_t w32_ciuki_call(void *record, uint32_t size) {
    struct ciuki_w32_header *h = record;
    if (h->operation == W32_SYSTEM) {
        struct ciuki_w32_system_args *a = record;
        if (size != sizeof(*a)) return -22;
        if (a->action == W32_S_MEMORY) { memory_calls++; a->low = 65536; a->high = 40000; a->extra = 1000; return 0; }
        if (a->action == W32_S_TIME) { a->low = (uint32_t)NOW; a->high = (uint32_t)((uint64_t)NOW >> 32); return 0; }
        if (a->action == W32_S_YIELD) return 0;
        if (a->action == W32_S_TIME_ZONE) return zone_call(a);
        if (a->action == W32_S_HANDLES) return handles_call(a);
        if (a->action == W32_S_PROCESS_BASIC) {
            /* NtQueryInformationProcess: 0x40 is explorer (PID 12), 0x41 a
             * PID call 70 does not list, 0x99 invalid, 0x88 denied. */
            CHECK(!a->value && !a->low && !a->high && !a->extra);
            a->error = a->handle == 0x99 ? 6 : a->handle == 0x88 ? 5 : 0;
            a->value = a->handle == 0x41 ? 77 : 12;
            a->low = 1; a->high = 0x7ffdf000; a->extra = 259; a->result = 8;
            return 0;
        }
        abort();
    }
    if (h->operation == W32_SNAPSHOT) {
        struct ciuki_w32_snapshot_args *a = record;
        static uint32_t cursor[3];
        if (a->action == 1) {
            CHECK(a->flags == 6 && !a->pid);
            snapshots_open++; a->result = 0x44; cursor[0] = cursor[1] = 0; return 0;
        }
        CHECK(a->handle == 0x44 && a->flags < 2 && a->bytes == sizeof(struct ciuki_w32_snapshot_entry));
        if (a->action == 2) cursor[a->flags] = 0;
        uint32_t i = cursor[a->flags]++;
        uint32_t count = a->flags ? 6 : 3;
        if (i >= count) { a->error = 18; return 0; }
        struct ciuki_w32_snapshot_entry e;
        memset(&e, 0x5a, sizeof(e));
        e.kind = a->flags;
        if (!a->flags) {
            e.id = fixture_processes[i].pid; e.parent = fixture_processes[i].parent; e.threads = 9; e.priority = 8;
            memset(e.name, 0, sizeof(e.name));
            strcpy(e.name, fixture_processes[i].name);
        } else { e.id = fixture_threads[i][0]; e.owner = fixture_threads[i][1]; e.priority = 8; }
        memcpy((void *)(uintptr_t)a->buffer, &e, sizeof(e));
        a->result = 1;
        return 0;
    }
    if (h->operation == W32_VM_ALLOC) {
        struct ciuki_w32_vm *a = record;
        CHECK(size == sizeof(*a) && !a->address && a->bytes &&
              a->flags == (W32_MEM_COMMIT | W32_MEM_RESERVE) && a->protect == W32_PAGE_READWRITE);
        CHECK(vm_live < sizeof(vm_held) / sizeof(vm_held[0]));
        void *at = mmap(0, a->bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT, -1, 0);
        CHECK(at != MAP_FAILED);
        a->address = (uint32_t)(uintptr_t)at;
        vm_held[vm_live].address = a->address;
        vm_held[vm_live++].bytes = a->bytes;
        vm_allocs++;
        return 0;
    }
    if (h->operation == W32_VM_FREE) {
        struct ciuki_w32_vm *a = record;
        CHECK(size == sizeof(*a) && a->flags == W32_MEM_RELEASE && !a->bytes);
        unsigned i = 0;
        while (i < vm_live && vm_held[i].address != a->address) i++;
        CHECK(i < vm_live);
        CHECK(!munmap((void *)(uintptr_t)vm_held[i].address, vm_held[i].bytes));
        vm_held[i] = vm_held[--vm_live];
        vm_frees++;
        return 0;
    }
    if (h->operation == W32_OBJECT) {
        struct ciuki_w32_object_args *a = record;
        CHECK(a->action == W32_OBJ_CLOSE && a->handle == 0x44 && snapshots_open);
        snapshots_open--;
        return 0;
    }
    abort();
}
extern NTSTATUS W32API NtQuerySystemInformation(ULONG, void *, ULONG, ULONG *);
static uint32_t u32(const uint8_t *b, unsigned at) { uint32_t v; memcpy(&v, b + at, 4); return v; }
static uint16_t u16(const uint8_t *b, unsigned at) { uint16_t v; memcpy(&v, b + at, 2); return v; }
static int64_t i64(const uint8_t *b, unsigned at) { int64_t v; memcpy(&v, b + at, 8); return v; }

/* The probe-then-allocate pattern of XP-era callers: a size probe, an
 * allocation of the returned size, and the real call. A caller whose
 * variable still holds a stale heap address after the probe allocates that
 * address as a size, as GTA III did (boot 184, exit 0xFEEDFACE). For the
 * classes XP answers with ReturnLength 0, callers use the documented record
 * size (fixed classes) or grow the buffer (the process lists). */
struct probe_class { ULONG kind, record; int grow; };
static const struct probe_class probe_classes[] = {
    {0, 0x2c, 0}, {1, 0x0c, 0}, {2, 0x138, 0}, {3, 0x30, 0}, {5, 0, 1}, {8, 0x30, 0},
    {11, 0, 0}, {21, 0x24, 0}, {23, 0x18, 0}, {28, 0x0c, 0}, {35, 2, 0}, {37, 0x0c, 0},
    {57, 0, 1}, {58, 4, 0}, {62, 0x2c, 0}, {63, 0x0c, 0},
    /* fx-w32user: the handle lists grow from one entry; the zone record's size is answered. */
    {16, 0x14, 1}, {44, 0xac, 0}, {64, 0x24, 1},
};
static unsigned probe_then_allocate(void) {
    unsigned failed = 0;
    for (unsigned i = 0; i < sizeof(probe_classes) / sizeof(probe_classes[0]); i++) {
        const struct probe_class *c = &probe_classes[i];
        ULONG length = STALE;
        NTSTATUS status = NtQuerySystemInformation(c->kind, 0, 0, &length);
        int ok = length != STALE && (status == MISMATCH || (c->kind == 3 && !status));
        ULONG bytes = length ? length : c->record;
        for (unsigned round = 0; ok && round < 12; round++) {
            if (!bytes) bytes = 4096;
            void *buffer = malloc(bytes);  /* ASan: no write past the allocation */
            length = STALE;
            status = NtQuerySystemInformation(c->kind, buffer, bytes, &length);
            free(buffer);
            if (!status) break;
            ok = status == MISMATCH && length != STALE && c->grow;
            bytes = length ? length : bytes * 2;
        }
        ok = ok && !status;
        if (!ok) {
            printf("FAIL probe-then-allocate class %u: status %08x ReturnLength %08x\n",
                   (unsigned)c->kind, (unsigned)status, (unsigned)length);
            failed++;
        }
    }
    if (!failed) puts("PASS fx-gtasysinfo probe-then-allocate: every implemented class writes ReturnLength and the allocation succeeds");
    return failed;
}

/* A size probe on a class: zero-length and short buffers, then the record.
 * `needed` is the ReturnLength XP gives on a mismatch. Bytes past the
 * written length keep their canary. */
static void sizes(ULONG kind, ULONG size, int exact, ULONG needed) {
    uint8_t buffer[0x200] __attribute__((aligned(8)));
    ULONG length = STALE;
    CHECK(NtQuerySystemInformation(kind, 0, 0, &length) == MISMATCH && length == needed);
    memset(buffer, 0xa5, sizeof(buffer));
    length = STALE;
    CHECK(NtQuerySystemInformation(kind, buffer, size - 1, &length) == MISMATCH && length == needed);
    CHECK(buffer[0] == 0xa5);
    length = STALE;
    NTSTATUS status = NtQuerySystemInformation(kind, buffer, size + 8, &length);
    if (exact) CHECK(status == MISMATCH && length == needed && buffer[0] == 0xa5);
    else CHECK(!status && length == size && buffer[size] == 0xa5);
    CHECK(NtQuerySystemInformation(kind, 0, size, &length) == (NTSTATUS)0xc0000005);
    memset(buffer, 0xa5, sizeof(buffer));
    length = STALE;
    CHECK(!NtQuerySystemInformation(kind, buffer, size, &length) && length == size && buffer[size] == 0xa5);
}
static void fixed_classes(void) {
    uint8_t b[0x200] __attribute__((aligned(8)));
    ULONG length;
    /* 0 / 62 SYSTEM_BASIC_INFORMATION, exactly 0x2C */
    for (ULONG kind = 0; kind <= 62; kind += 62) {
        sizes(kind, 0x2c, 1, 0x2c);
        CHECK(!NtQuerySystemInformation(kind, b, 0x2c, &length));
        CHECK(u32(b, 0x00) == 0 && u32(b, 0x04) == 100000 && u32(b, 0x08) == 4096 && u32(b, 0x0c) == 65536 &&
              u32(b, 0x10) == 1 && u32(b, 0x14) == 65536 && u32(b, 0x18) == 0x10000 && u32(b, 0x1c) == 0x10000 &&
              u32(b, 0x20) == 0x7ffeffff && u32(b, 0x24) == 1 && b[0x28] == 1);
    }
    shim.memory_mib = 64;  /* the MEMSTATUS cap shim, as GlobalMemoryStatusEx applies it */
    CHECK(!NtQuerySystemInformation(0, b, 0x2c, &length) && u32(b, 0x0c) == 16384 && u32(b, 0x14) == 16384);
    shim.memory_mib = 0;
    /* 1 / 63 SYSTEM_PROCESSOR_INFORMATION, at least 0x0C */
    for (ULONG kind = 1; kind <= 63; kind += 62) {
        sizes(kind, 0x0c, 0, 0x0c);
        CHECK(!NtQuerySystemInformation(kind, b, 0x0c, &length));
        /* Intel, family 6, revision model 8 stepping 6 (GetSystemInfo), Wine's
         * i386 feature bits for the Pentium III EDX 0x0383F9FF. */
        CHECK(u16(b, 0) == 0 && u16(b, 2) == 6 && u16(b, 4) == 0x0806 && u16(b, 6) == 0 && u32(b, 8) == 0x00203fff);
    }
    /* 2 SYSTEM_PERFORMANCE_INFORMATION, at least 0x138 */
    sizes(2, 0x138, 0, 0x138);
    CHECK(!NtQuerySystemInformation(2, b, 0x138, &length));
    CHECK(i64(b, 0x00) == (int64_t)IDLE_TICKS * 10000 && i64(b, 0x08) == 2048ll * 1024 && i64(b, 0x10) == 512ll * 1024);
    CHECK(u32(b, 0x2c) == 40000 && u32(b, 0x30) == 25536 && u32(b, 0x34) == 65536 && u32(b, 0x38) == 25536);
    CHECK(u32(b, 0x128) == 0 && u32(b, 0x134) == 0);
    /* 8 SYSTEM_PROCESSOR_PERFORMANCE_INFORMATION: one 0x30 record per CPU; a
     * larger buffer succeeds on XP; a short one gives ReturnLength 0 (Wine). */
    length = STALE;
    CHECK(NtQuerySystemInformation(8, 0, 0, &length) == MISMATCH && length == 0);
    length = STALE;
    CHECK(NtQuerySystemInformation(8, b, 0x2f, &length) == MISMATCH && length == 0);
    memset(b, 0xa5, sizeof(b));
    CHECK(!NtQuerySystemInformation(8, b, 0x32, &length) && length == 0x30 && b[0x30] == 0xa5);
    CHECK(i64(b, 0) == (int64_t)IDLE_TICKS * 10000 && i64(b, 8) == (int64_t)UPTIME_TICKS * 10000 &&
          i64(b, 0x10) == 0 && u32(b, 0x28) == UPTIME_TICKS);
    /* 21 SYSTEM_FILECACHE_INFORMATION: 0x24, x86 accepts the original 0x0C */
    length = STALE;
    CHECK(NtQuerySystemInformation(21, b, 11, &length) == MISMATCH && length == 12);
    for (ULONG n = 12; n < 0x24; n++) CHECK(!NtQuerySystemInformation(21, b, n, &length) && length == 12);
    for (ULONG n = 0x24; n <= 128; n++) CHECK(!NtQuerySystemInformation(21, b, n, &length) && length == 0x24);
    /* 23 SYSTEM_INTERRUPT_INFORMATION: XP returns ReturnLength 0 on success */
    length = STALE;
    CHECK(NtQuerySystemInformation(23, b, 0, &length) == MISMATCH && length == 0x18);
    memset(b, 0xa5, sizeof(b));
    length = STALE;
    CHECK(!NtQuerySystemInformation(23, b, 0x18, &length) && length == 0 && u32(b, 0x0c) == 100000 &&
          !u32(b, 0) && b[0x18] == 0xa5);
    /* 28 SYSTEM_QUERY_TIME_ADJUST_INFORMATION: exact 0x0C, XP length 0 */
    length = STALE;
    CHECK(NtQuerySystemInformation(28, b, 11, &length) == MISMATCH && length == 0);
    length = STALE;
    CHECK(NtQuerySystemInformation(28, b, 13, &length) == MISMATCH && length == 0);
    length = STALE;
    CHECK(!NtQuerySystemInformation(28, b, 12, &length) && length == 0 &&
          u32(b, 0) == 100000 && u32(b, 4) == 100000 && b[8] == 1);
    /* 35 SYSTEM_KERNEL_DEBUGGER_INFORMATION: two BOOLEANs, BOOLEAN alignment */
    sizes(35, 2, 0, 2);
    CHECK(!NtQuerySystemInformation(35, b + 1, 2, &length) && b[1] == 0 && b[2] == 1);
    /* 37 SYSTEM_REGISTRY_QUOTA_INFORMATION, at least 0x0C */
    sizes(37, 0x0c, 0, 0x0c);
    CHECK(!NtQuerySystemInformation(37, b, 0x0c, &length) && u32(b, 0) == 0x2000000 && u32(b, 4) == 0x200000);
    /* 58 SystemRecommendedSharedDataAlignment: a ULONG */
    sizes(58, 4, 0, 4);
    CHECK(!NtQuerySystemInformation(58, b, 4, &length) && u32(b, 0) == 64);
    puts("PASS fx-gtasysinfo fixed classes 0 1 2 8 21 23 28 35 37 58 62 63: XP sizes, offsets, ReturnLength, canaries");
}
static void time_of_day(void) {
    uint8_t b[0x40] __attribute__((aligned(8)));
    ULONG length = STALE;
    /* XP fills up to 0x30 bytes, ReturnLength the bytes filled; larger is a
     * mismatch with ReturnLength 0 (Wine info.c test_query_timeofday). */
    CHECK(!NtQuerySystemInformation(3, b, 0, &length) && length == 0);
    memset(b, 0xa5, sizeof(b));
    CHECK(!NtQuerySystemInformation(3, b, 24, &length) && length == 24 && b[24] == 0xa5);
    CHECK(!NtQuerySystemInformation(3, b, 32, &length) && length == 32 && u32(b, 0x18) == 0 && b[32] == 0xa5);
    length = STALE;
    CHECK(NtQuerySystemInformation(3, b, 49, &length) == MISMATCH && length == 0);
    CHECK(!NtQuerySystemInformation(3, b, 0x30, &length) && length == 0x30);
    CHECK(i64(b, 0x08) == NOW && i64(b, 0x00) == NOW - (int64_t)UPTIME_TICKS * 10000 &&
          i64(b, 0x10) == -36000000000ll && u32(b, 0x18) == 0 && u32(b, 0x1c) == 0 && !i64(b, 0x20) && !i64(b, 0x28));
    /* Before the shared page is published: NtQuerySystemTime, bias 0. */
    kuser_page.tick_count_multiplier = 0;
    CHECK(!NtQuerySystemInformation(3, b, 0x30, &length) && i64(b, 8) == NOW && i64(b, 0) == NOW && !i64(b, 0x10));
    kuser_page.tick_count_multiplier = CIUKI_W32_KUSER_TICK_MULTIPLIER;
    puts("PASS fx-gtasysinfo class 3 time of day: partial fills, XP's 0 on oversize, KUSER boot/current/bias");
}
static const char *const module_paths[] = {
    "\\WINDOWS\\system32\\ntoskrnl.exe", "\\WINDOWS\\system32\\hal.dll",
};
static void modules(void) {
    uint8_t b[0x4000] __attribute__((aligned(8)));
    ULONG length = STALE, needed;
    CHECK(NtQuerySystemInformation(11, 0, 0, &length) == MISMATCH);
    needed = length;
    CHECK(needed > 4 && (needed - 4) % 0x11c == 0);
    uint32_t count = (needed - 4) / 0x11c;
    CHECK(count >= 40 && needed <= sizeof(b));
    /* The count once it fits; each whole entry that fits (ReactOS, Chappell). */
    memset(b, 0xa5, sizeof(b));
    length = STALE;
    CHECK(NtQuerySystemInformation(11, b, 4, &length) == MISMATCH && length == needed && u32(b, 0) == count && b[4] == 0xa5);
    memset(b, 0xa5, sizeof(b));
    CHECK(NtQuerySystemInformation(11, b, 4 + 0x11c + 0x100, &length) == MISMATCH && length == needed &&
          u32(b, 0) == count && !strcmp((char *)b + 4 + 0x1c, module_paths[0]) && b[4 + 0x11c] == 0xa5);
    memset(b, 0xa5, sizeof(b));
    length = STALE;
    CHECK(!NtQuerySystemInformation(11, b, needed, &length) && length == needed && b[needed] == 0xa5);
    for (uint32_t i = 0; i < count; i++) {
        const uint8_t *m = b + 4 + i * 0x11c;
        const char *path = (const char *)m + 0x1c, *file = strrchr(path, '\\');
        CHECK(!u32(m, 0) && !u32(m, 4) && u32(m, 8) && u32(m, 0x0c) && !u32(m, 0x10));
        CHECK(u16(m, 0x14) == i && u16(m, 0x16) == 0 && u16(m, 0x18) == 1);
        CHECK(u16(m, 0x1a) == (file ? (uint16_t)(file - path + 1) : 0));
        CHECK(strlen(path) < 256 && !strstr(path, "secdrv"));
        if (i < 2) CHECK(!strcmp(path, module_paths[i]));
    }
    CHECK(u32(b, 4 + 8) == 0x804d7000u && u16(b, 4 + 0x1a) == 18);
    CHECK(!strcmp((char *)b + 4 + (count - 1) * 0x11c + 0x1c, "\\SystemRoot\\System32\\Drivers\\Fastfat.SYS"));
    /* The Secdrv shim: the SCM's running Secdrv kernel driver is loaded. */
    shim.mask |= W32_SHIM_BIT(W32_SH_SECDRV);
    CHECK(NtQuerySystemInformation(11, 0, 0, &length) == MISMATCH && length == needed + 0x11c);
    CHECK(!NtQuerySystemInformation(11, b, needed + 0x11c, &length) && u32(b, 0) == count + 1);
    const uint8_t *last = b + 4 + count * 0x11c;
    CHECK(!strcmp((const char *)last + 0x1c, "\\SystemRoot\\system32\\DRIVERS\\secdrv.sys"));
    CHECK(u16(last, 0x14) == count && u16(last, 0x1a) == 29 && u32(last, 0x0c));
    shim.mask = 0;
    puts("PASS fx-gtasysinfo class 11 RTL_PROCESS_MODULES: needed size on every mismatch, count and whole entries, XP SP2 list, secdrv.sys with the shim");
}
/* 5 / 57: XP's records; XP returns ReturnLength 0 when the list does not fit. */
static void processes(ULONG kind) {
    const ULONG thread_size = kind == 57 ? 0x60 : 0x40;
    uint8_t b[0x2000] __attribute__((aligned(8)));
    ULONG length = STALE;
    CHECK(NtQuerySystemInformation(kind, 0, 0, &length) == MISMATCH && length == 0);
    length = STALE;
    memset(b, 0xa5, sizeof(b));
    CHECK(NtQuerySystemInformation(kind, b, 0x100, &length) == MISMATCH && length == 0 && b[0x100] == 0xa5);
    /* idle: 0xB8 + 1 thread; CIUKIVMM 8 chars, explorer 12, gta3 8 (+NUL, 8-aligned) */
    ULONG expected = (0xb8 + thread_size) + (0xb8 + thread_size + 24) + (0xb8 + 2 * thread_size + 32) +
                     (0xb8 + 3 * thread_size + 24);
    memset(b, 0xa5, sizeof(b));
    length = STALE;
    CHECK(NtQuerySystemInformation(kind, b, expected - 1, &length) == MISMATCH && length == 0);
    /* Whole records that fit are written; nothing past the buffer. */
    CHECK(u32(b, 0x44) == 0 && u32(b, 4) == 1 && b[expected - 1] == 0xa5);
    memset(b, 0xa5, sizeof(b));
    length = STALE;
    CHECK(!NtQuerySystemInformation(kind, b, expected, &length) && length == expected && b[expected] == 0xa5);
    const uint8_t *p = b;
    /* The idle process. */
    CHECK(u32(p, 0) == 0xb8 + thread_size && u32(p, 4) == 1 && u32(p, 0x44) == 0 && u32(p, 0x48) == 0 &&
          u16(p, 0x38) == 0 && u16(p, 0x3a) == 0 && u32(p, 0x3c) == 0 && u32(p, 0x40) == 0 &&
          i64(p, 0x30) == (int64_t)IDLE_TICKS * 10000);
    CHECK(u32(p, 0xb8 + 0x20) == 0 && u32(p, 0xb8 + 0x24) == 0 && i64(p, 0xb8) == (int64_t)IDLE_TICKS * 10000);
    const int64_t boot = NOW - (int64_t)UPTIME_TICKS * 10000;
    const uint32_t want_threads[] = {1, 2, 3};
    const uint32_t tids[3][3] = {{1}, {20, 21}, {28 * 4, 41, 42}};
    for (unsigned i = 0; i < 3; i++) {
        p += u32(p, 0);
        const struct fixture_process *f = &fixture_processes[i];
        CHECK(((uintptr_t)(p - b) & 7) == 0);
        CHECK(u32(p, 0) == (i == 2 ? 0 : 0xb8 + want_threads[i] * thread_size + ((2 * (strlen(f->name) + 1) + 7) & ~7u)));
        CHECK(u32(p, 4) == want_threads[i] && u32(p, 0x44) == f->pid && u32(p, 0x48) == f->parent && u32(p, 0x40) == 8);
        CHECK(i64(p, 0x20) == boot + (int64_t)f->start * 10000 && i64(p, 0x28) == (int64_t)f->cpu * 10000 && !i64(p, 0x30));
        CHECK(u32(p, 0x68) == f->pages * 4096u && u32(p, 0x84) == f->pages * 4096u && !u32(p, 0x4c) && !u32(p, 0x50));
        for (unsigned t = 0; t < want_threads[i]; t++) {
            const uint8_t *th = p + 0xb8 + t * thread_size;
            CHECK(u32(th, 0x20) == f->pid && u32(th, 0x24) == tids[i][t] && u32(th, 0x28) == 8 && u32(th, 0x2c) == 8);
        }
        const uint8_t *name = p + 0xb8 + want_threads[i] * thread_size;
        CHECK(u16(p, 0x38) == 2 * strlen(f->name) && u16(p, 0x3a) == ((2 * (strlen(f->name) + 1) + 7) & ~7u));
        CHECK(u32(p, 0x3c) == (uint32_t)(uintptr_t)name);
        for (unsigned c = 0; c <= strlen(f->name); c++) CHECK(u16(name, 2 * c) == (uint8_t)f->name[c]);
    }
    CHECK(!snapshots_open && !vm_live);
    printf("PASS fx-gtasysinfo class %u %s: XP records, idle process, threads, names, times; ReturnLength 0 when short (XP)\n",
           (unsigned)kind, kind == 57 ? "SYSTEM_EXTENDED_PROCESS_INFORMATION" : "SYSTEM_PROCESS_INFORMATION");
}
static void statuses(void) {
    uint8_t b[0x40] __attribute__((aligned(8)));
    ULONG length;
    /* Classes XP keeps without an implementation, and classes it does not have. */
    const ULONG not_implemented[] = {4, 10, 14, 15, 25, 29};
    for (unsigned i = 0; i < 6; i++) {
        length = STALE;
        CHECK(NtQuerySystemInformation(not_implemented[i], b, sizeof(b), &length) == (NTSTATUS)0xc0000002 && length == 0);
    }
    length = STALE;
    CHECK(NtQuerySystemInformation(6, b, sizeof(b), &length) == (NTSTATUS)0xc00000bb && length == 0);
    const ULONG unknown[] = {73, 76, 77, 88, 99, 105, 149, 1000, 0xffffffffu};  /* 16 44 64: fx-w32user */
    for (unsigned i = 0; i < sizeof(unknown) / sizeof(unknown[0]); i++) {
        length = STALE;
        memset(b, 0xa5, sizeof(b));
        CHECK(NtQuerySystemInformation(unknown[i], b, sizeof(b), &length) == INVALID_CLASS && length == 0 && b[0] == 0xa5);
        CHECK(NtQuerySystemInformation(unknown[i], 0, 0, 0) == INVALID_CLASS);
    }
    /* ProbeForWrite before the class: ULONG alignment (BOOLEAN for 35),
     * then the range; ReturnLength is probed and zeroed next. */
    length = STALE;
    CHECK(NtQuerySystemInformation(0, b + 1, 0x2c, &length) == (NTSTATUS)0x80000002 && length == STALE);
    CHECK(NtQuerySystemInformation(99, b + 2, 4, &length) == (NTSTATUS)0x80000002 && length == STALE);
    CHECK(NtQuerySystemInformation(99, 0, 4, &length) == (NTSTATUS)0xc0000005 && length == STALE);
    CHECK(NtQuerySystemInformation(0, (void *)0x10000, 0x2c, &length) == (NTSTATUS)0xc0000005 && length == STALE);
    CHECK(NtQuerySystemInformation(0, b, 0x2c, (ULONG *)(b + 0x31)) == (NTSTATUS)0x80000002);
    CHECK(NtQuerySystemInformation(0, b, 0x2c, (ULONG *)0x10000) == (NTSTATUS)0xc0000005);
    CHECK(!NtQuerySystemInformation(0, b, 0x2c, 0));
    puts("PASS fx-gtasysinfo statuses: XP NOT_IMPLEMENTED/NOT_SUPPORTED classes, unknown classes with ReturnLength 0, probe order and alignment");
}
static void records(void) {
    uint8_t b[0x40] __attribute__((aligned(8)));
    ULONG length;
    NtCurrentTeb()->LastErrorValue = 0x4321;
    notes = 0;
    CHECK(NtQuerySystemInformation(11, b, 4, &length) == MISMATCH);
    CHECK(notes == 1 && !strcmp(last_note, "NtQuerySystemInformation:class-0000000b:status-c0000004"));
    CHECK(!NtQuerySystemInformation(0, b, 0x2c, &length));
    CHECK(notes == 2 && !strcmp(last_note, "NtQuerySystemInformation:class-00000000:status-00000000"));
    CHECK(NtQuerySystemInformation(99, b, 4, &length) == INVALID_CLASS);
    CHECK(notes == 3 && !strcmp(last_note, "NtQuerySystemInformation:class-00000063:status-c0000003"));
    CHECK(NtCurrentTeb()->LastErrorValue == 0x4321);
    puts("PASS fx-gtasysinfo protect records: one numeric record per call (site, class, status), last error kept");
}
/* ---- fx-w32user ---- */
/* 16 / 64: Wine 10.0 dlls/ntdll/unix/system.c (SystemHandleInformation,
 * SystemExtendedHandleInformation) over server/handle.c get_system_handles;
 * dlls/ntdll/tests/info.c test_query_handle(_ex). */
static void handles(ULONG kind) {
    const ULONG header = kind == 16 ? 4 : 8, entry = kind == 16 ? 16 : 28;
    uint8_t b[0x800] __attribute__((aligned(8)));
    ULONG length, needed = header + 8 * entry;
    unsigned before = vm_allocs;
    /* Below the header and one entry: a mismatch with ReturnLength 0. */
    length = STALE;
    CHECK(NtQuerySystemInformation(kind, 0, 0, &length) == MISMATCH && length == 0);
    memset(b, 0xa5, sizeof(b));
    length = STALE;
    CHECK(NtQuerySystemInformation(kind, b, header + entry - 1, &length) == MISMATCH && length == 0 && b[0] == 0xa5);
    /* "A SystemInformationLength greater than one struct sets ReturnLength":
     * the size the list needs, nothing written. */
    length = STALE;
    CHECK(NtQuerySystemInformation(kind, b, header + entry, &length) == MISMATCH && length == needed && b[0] == 0xa5);
    length = STALE;
    CHECK(NtQuerySystemInformation(kind, b, needed - 1, &length) == MISMATCH && length == needed && b[0] == 0xa5);
    CHECK(NtQuerySystemInformation(kind, 0, needed, &length) == (NTSTATUS)0xc0000005);
    /* The list: count, then one entry per kernel row; Object stays 0. */
    memset(b, 0xa5, sizeof(b));
    length = STALE;
    CHECK(!NtQuerySystemInformation(kind, b, needed + 20, &length) && length == needed && b[needed] == 0xa5);
    CHECK(u32(b, 0) == 8 && (kind == 16 || u32(b, 4) == 0));
    for (unsigned i = 0; i < 8; i++) {
        const uint8_t *e = b + header + i * entry;
        const struct ciuki_w32_handle_entry *f = &fixture_handles[i];
        if (kind == 16)
            CHECK(u32(e, 0) == f->pid && e[4] == fixture_handle_types[i] && e[5] == f->attributes &&
                  u16(e, 6) == f->handle && u32(e, 8) == 0 && u32(e, 12) == f->access);
        else
            CHECK(u32(e, 0) == 0 && u32(e, 4) == f->pid && u32(e, 8) == f->handle && u32(e, 12) == f->access &&
                  u16(e, 16) == 0 && u16(e, 18) == fixture_handle_types[i] && u32(e, 20) == f->attributes &&
                  u32(e, 24) == 0);
    }
    /* Handles opened between the count and the rows: read again. */
    handle_growth = 20;
    unsigned calls = handle_calls;
    ULONG grown = header + 28 * entry;
    memset(b, 0xa5, sizeof(b));
    length = STALE;
    CHECK(!NtQuerySystemInformation(kind, b, grown, &length) && length == grown && u32(b, 0) == 28 && b[grown] == 0xa5);
    CHECK(handle_calls == calls + 3);
    const uint8_t *last = b + header + 27 * entry;
    CHECK(kind == 16 ? u32(last, 0) == 28 && u16(last, 6) == 0x100 + 4 * 27 && last[4] == 8
                     : u32(last, 4) == 28 && u32(last, 8) == 0x100 + 4 * 27 && u16(last, 18) == 8);
    /* ... and past the caller's buffer: the size it needs, nothing written. */
    handle_rows = 8;
    handle_growth = 20;
    memset(b, 0xa5, sizeof(b));
    length = STALE;
    CHECK(NtQuerySystemInformation(kind, b, needed, &length) == MISMATCH && length == grown && b[0] == 0xa5);
    handle_rows = 8;
    CHECK(vm_allocs > before && vm_allocs == vm_frees && !vm_live);
    printf("PASS fx-w32user class %u %s: Wine's sizes and ReturnLength, owner/value/type/access/attributes per kernel row, Object 0, a table that grows\n",
           (unsigned)kind, kind == 16 ? "SystemHandleInformation" : "SystemExtendedHandleInformation");
}
/* 44: Wine 10.0 SystemCurrentTimeZoneInformation, RTL_TIME_ZONE_INFORMATION
 * (172 bytes) from the zone record, as kernel32 GetTimeZoneInformation. */
static int wide_is(const uint8_t *at, const char *text) {
    for (unsigned i = 0;; i++) {
        if (u16(at, 2 * i) != (uint8_t)text[i]) return 0;
        if (!text[i]) return 1;
    }
}
static void time_zone(void) {
    uint8_t b[0x100] __attribute__((aligned(8)));
    ULONG length = STALE;
    CHECK(NtQuerySystemInformation(44, 0, 0, &length) == MISMATCH && length == 172);
    memset(b, 0xa5, sizeof(b));
    length = STALE;
    CHECK(NtQuerySystemInformation(44, b, 171, &length) == MISMATCH && length == 172 && b[0] == 0xa5);
    unsigned calls = zone_calls;
    length = STALE;
    CHECK(!NtQuerySystemInformation(44, b, 200, &length) && length == 172 && b[172] == 0xa5 && zone_calls == calls + 1);
    /* Bias, StandardName, StandardDate, StandardBias, DaylightName, DaylightDate, DaylightBias */
    CHECK((int32_t)u32(b, 0) == -60 && wide_is(b + 4, "W. Europe Standard Time") && wide_is(b + 88, "W. Europe Daylight Time"));
    const uint16_t standard[8] = {0, 10, 0, 5, 3, 0, 0, 0}, daylight[8] = {0, 3, 0, 5, 2, 0, 0, 0};
    for (unsigned i = 0; i < 8; i++) CHECK(u16(b, 68 + 2 * i) == standard[i] && u16(b, 152 + 2 * i) == daylight[i]);
    CHECK(u32(b, 84) == 0 && (int32_t)u32(b, 168) == -60);
    /* Daylight saving switched off: no transition dates. */
    zone_flags = 0;
    CHECK(!NtQuerySystemInformation(44, b, 172, &length) && (int32_t)u32(b, 0) == -60 && !u32(b, 168));
    for (unsigned i = 0; i < 8; i++) CHECK(!u16(b, 68 + 2 * i) && !u16(b, 152 + 2 * i));
    zone_flags = CIUKI_TIME_AUTO_DST;
    /* Without the service: UTC. */
    zone_down = 1;
    memset(b, 0xa5, sizeof(b));
    CHECK(!NtQuerySystemInformation(44, b, 172, &length) && length == 172 && !u32(b, 0) &&
          wide_is(b + 4, "Coordinated Universal Time") && !u16(b, 88) && !u32(b, 168) && b[172] == 0xa5);
    zone_down = 0;
    puts("PASS fx-w32user class 44 SystemCurrentTimeZoneInformation: 172 bytes, ReturnLength 172, bias/names/dates as GetTimeZoneInformation, UTC without the service");
}
/* NtQueryInformationProcess(ProcessVmCounters, 3): Wine 10.0
 * dlls/ntdll/unix/process.c accepts VM_COUNTERS or VM_COUNTERS_EX; the
 * figures are call 70's resident set (as the class 5 records). */
extern NTSTATUS W32API NtQueryInformationProcess(void *, ULONG, void *, ULONG, ULONG *);
static uintptr_t word(const uint8_t *b, unsigned index) { uintptr_t v; memcpy(&v, b + index * sizeof(v), sizeof(v)); return v; }
static void vm_counters(void) {
    const ULONG w = sizeof(void *), plain = 11 * w, ex = 12 * w;
    uint8_t b[0x80] __attribute__((aligned(8)));
    ULONG length;
    const ULONG wrong[] = {0, 1, 24, plain - 1, plain + 1, ex - 1, ex + 1, 2 * ex};
    for (unsigned i = 0; i < sizeof(wrong) / sizeof(wrong[0]); i++) {
        memset(b, 0xa5, sizeof(b));
        length = STALE;
        CHECK(NtQueryInformationProcess((void *)0x40, 3, b, wrong[i], &length) == MISMATCH && length == STALE && b[0] == 0xa5);
    }
    length = STALE;
    CHECK(NtQueryInformationProcess((void *)0x40, 3, 0, ex, &length) == (NTSTATUS)0xc0000005 && length == STALE);
    CHECK(NtQueryInformationProcess((void *)0x99, 3, b, ex, &length) == (NTSTATUS)0xc0000008 && length == STALE);
    CHECK(NtQueryInformationProcess((void *)0x88, 3, b, ex, &length) == (NTSTATUS)0xc0000022 && length == STALE);
    CHECK(NtQueryInformationProcess((void *)0x40, 3, b + 2, plain, &length) == (NTSTATUS)0x80000002 && length == STALE);
    const uintptr_t set = 300u * 4096u;  /* explorer.exe's resident pages in call 70 */
    for (int extended = 0; extended < 2; extended++) {
        ULONG size = extended ? ex : plain;
        memset(b, 0xa5, sizeof(b));
        length = STALE;
        CHECK(!NtQueryInformationProcess((void *)0x40, 3, b, size, &length) && length == size && b[size] == 0xa5);
        /* Peak/Virtual, PageFaultCount, Peak/WorkingSet, four quotas, Pagefile/Peak, PrivateUsage */
        CHECK(word(b, 0) == set && word(b, 1) == set && u32(b, 2 * w) == 0 && word(b, 3) == set && word(b, 4) == set);
        CHECK(!word(b, 5) && !word(b, 6) && !word(b, 7) && !word(b, 8) && word(b, 9) == set && word(b, 10) == set);
        if (extended) CHECK(word(b, 11) == set);
    }
    CHECK(!NtQueryInformationProcess((void *)0x41, 3, b, ex, &length) && length == ex);
    for (unsigned i = 0; i < 12; i++) CHECK(!word(b, i) || i == 2);
    CHECK(!u32(b, 2 * w));
    puts("PASS fx-w32user NtQueryInformationProcess class 3 VmCounters: 44/48 bytes only, statuses and ReturnLength as the other classes, call 70 resident set");
}
static int probe_only;
static void *run(void *arg) {
    (void)arg;
    struct w32_teb teb = {0};
    w32_model_teb = &teb;
    teb.Tib.StackLimit = 0;
    teb.Tib.StackBase = (void *)~(uintptr_t)0;
    kstore(&kuser_page.system_time, NOW);
    kstore(&kuser_page.interrupt_time, (int64_t)UPTIME_TICKS * 10000);
    kstore(&kuser_page.time_zone_bias, -36000000000ll);
    kuser_page.tick_count_multiplier = CIUKI_W32_KUSER_TICK_MULTIPLIER;
    kuser_page.number_of_physical_pages = 65536;
    if (probe_only) exit(probe_then_allocate() ? 2 : 0);
    fixed_classes();
    time_of_day();
    modules();
    processes(5);
    processes(57);
    handles(16);
    handles(64);
    time_zone();
    vm_counters();
    statuses();
    records();
    CHECK(!probe_then_allocate());
    CHECK(memory_calls && gate_calls && !snapshots_open);
    CHECK(vm_allocs && vm_allocs == vm_frees && !vm_live);
    printf("PASS fx-gtasysinfo scratch pages: %u per-call allocations, all released\n", vm_allocs);
    puts("PASS fx-gtasysinfo NtQuerySystemInformation");
    return 0;
}
int main(int argc, char **argv) {
    probe_only = argc > 1 && !strcmp(argv[1], "probe");
    /* The snapshot transport carries 32-bit addresses: run on a low stack. */
    size_t bytes = 1 << 20;
    void *stack = mmap(0, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT, -1, 0);
    CHECK(stack != MAP_FAILED);
    pthread_attr_t attr;
    pthread_t thread;
    CHECK(!pthread_attr_init(&attr) && !pthread_attr_setstack(&attr, stack, bytes));
    CHECK(!pthread_create(&thread, &attr, run, 0) && !pthread_join(thread, 0));
    return 0;
}
