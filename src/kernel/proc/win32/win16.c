/* f5-19b (fx-bc-w16rt): the Win16 host's kernel side, win16-subsystem-contract.md
 * P1 (one LDT per host, 16-bit descriptors only, the blocking RUN call that
 * returns every 16-bit event to the flat caller, vm86(2) shape) and P6 (NE
 * launch classification, host creation, the group ledger).
 *
 * Sources: Intel SDM Vol. 3A 3.4.5 (segment descriptors), 3.5 (LDT), 5.5
 * (privilege checks), 6.12 (exceptions, #GP error code n*8+2 for INT n at
 * CPL 3 through a DPL 0 gate); vm86(2) for the run-until-event model; Wine
 * dlls/krnl386.exe16/selector.c and libs/wine/ldt.c as reference behaviour
 * (huge-block limits, selector = index << 3 | 7), never copied.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/w32_objects.h>
#include <ciuki/w32_core.h>
#include <ciuki/uaddr.h>
#include "../../../../sdk/win16/rt/desc16.h"

#define W16_GROUPS_MAX 16u
#define W16_ARENA_BASE 0x10000u
#define W16_ARENA_BYTES 0x90000u /* 10000h-9FFFFh, nothing committed (P3) */
#define W16_HOST_IMAGE "/System/Win16/win16host.exe"

static struct w16_group w16k_groups[W16_GROUPS_MAX];
static uint32_t w16k_group_ids;

static inline bool w16k_is_host(const struct process *p) { return p && p->w32 && p->w32->w16_host; }
bool w32_win16_member(const struct process *p) { return p && p->w32 && p->w32->w16_group; }
bool w32_win16_host(const struct process *p) { return w16k_is_host(p); }

/* ---- selectors and the LDT ---- */
static inline bool w16k_decode(const struct w16_host *h, uint32_t selector, uint32_t *index)
{
    if (!h->ldt || (selector & 7u) != 7u || selector > 0xffffu) return false;
    *index = selector >> 3;
    return *index < h->capacity;
}
static inline void w16k_words(const struct w16_host *h, uint32_t index, uint32_t *low, uint32_t *high)
{
    uint64_t d = h->ldt[index];
    *low = (uint32_t)d; *high = (uint32_t)(d >> 32);
}
struct w16k_mapped_cookie { struct process *p; };
static bool w16k_mapped(void *cookie, uint32_t start, uint32_t bytes, bool write)
{
    struct process *p = ((struct w16k_mapped_cookie *)cookie)->p;
    return ua_range(p->memory, start, bytes, PROT_READ | (write ? PROT_WRITE : 0));
}
/* Lookup for the frame checks: allocated entry of the live LDT, TI=1, RPL 3. */
static bool w16k_lookup(void *cookie, uint16_t selector, uint32_t *low, uint32_t *high)
{
    const struct w16_host *h = cookie;
    uint32_t index;
    if (!w16k_decode(h, selector, &index) || !h->allocated[index]) return false;
    w16k_words(h, index, low, high);
    return true;
}
static bool w16k_frame_ok(const struct w16_host *h, uint16_t cs, uint32_t eip, uint16_t ss, uint32_t esp,
                     uint16_t ds, uint16_t es, uint16_t fs, uint16_t gs)
{
    void *c = (void *)h;
    return w16_frame_code_ok(cs, eip, w16k_lookup, c) && w16_frame_stack_ok(ss, esp, w16k_lookup, c) &&
           w16_frame_data_ok(ds, w16k_lookup, c) && w16_frame_data_ok(es, w16k_lookup, c) &&
           w16_frame_data_ok(fs, w16k_lookup, c) && w16_frame_data_ok(gs, w16k_lookup, c);
}

const void *w32_win16_ldt(const struct task *t, unsigned *entries)
{
    const struct w16_host *h = t ? t->w16_host : 0;
    if (!h || !h->ldt) { *entries = 0; return 0; }
    *entries = h->capacity;
    return h->ldt;
}
void w32_win16_thread_created(struct proc_thread *t)
{
    if (t && t->task && w16k_is_host(t->process)) t->task->w16_host = t->process->w32->w16_host;
}
bool w32_win16_thread_limit(const struct process *p)
{
    return w16k_is_host(p) && p->threads >= W32_WIN16_THREADS_MAX;
}

static uint32_t w16k_ldt_create(struct process *p, struct w16_host *h, uint32_t capacity)
{
    if (h->ldt) return W32_LDT_ERROR_ALREADY_EXISTS;
    if (capacity < W32_LDT_CAPACITY_MIN || capacity > W32_LDT_CAPACITY_MAX) return W32_LDT_ERROR_INVALID_PARAMETER;
    /* fx-wormsw16: the tables come from w32_alloc, which serves requests
     * above the small heap's 2040-byte payload (kheap_limits.h) from PMM
     * runs. kzalloc refused the 8 KiB table of the host's 1,024 entries
     * (W32_LDT_CAPACITY_DEFAULT), so every Win16 host on the real kernel
     * failed W32_LDT_CREATE with 8 before its program ran. */
    uint64_t *ldt = w32_alloc(capacity * (uint32_t)sizeof(uint64_t));
    uint8_t *allocated = ldt ? w32_alloc(capacity) : 0;
    if (!allocated) { if (ldt) w32_free(ldt, capacity * (uint32_t)sizeof(uint64_t)); return W32_LDT_ERROR_NO_MEMORY; }
    h->ldt = ldt; h->allocated = allocated; h->capacity = capacity;
    h->generation = 1; h->allocated_count = 0;
    /* Every thread of the host already points at the record; the running one
     * loads the LDT now, the others at their next switch (dosvm_task_switch). */
    uint32_t flags = irq_save();
    if (g_current && g_current->w16_host == h) arch_ldt_load_plain(ldt, capacity); /* no selector 40h */
    irq_restore(flags);
    klog("[win32] win16 ldt create pid=%u capacity=%u", p->pid, capacity);
    return 0;
}
static uint32_t w16k_ldt_alloc(struct w16_host *h, uint32_t count, uint32_t *selector)
{
    if (!h->ldt) return W32_LDT_ERROR_INVALID_HANDLE;
    if (count < 1 || count > W32_LDT_RUN_MAX) return W32_LDT_ERROR_INVALID_PARAMETER;
    uint32_t run = 0;
    for (uint32_t i = 0; i < h->capacity; i++) {
        run = h->allocated[i] ? 0 : run + 1;
        if (run == count) {
            uint32_t first = i + 1 - count;
            for (uint32_t j = 0; j < count; j++) { h->allocated[first + j] = 1; h->ldt[first + j] = 0; }
            h->allocated_count += count;
            *selector = (first << 3) | 7u;
            return 0;
        }
    }
    return W32_LDT_ERROR_NO_MEMORY; /* nothing marked: atomic */
}
static uint32_t w16k_ldt_free(struct w16_host *h, uint32_t selector, uint32_t count)
{
    uint32_t index;
    if (count < 1 || count > W32_LDT_RUN_MAX) return W32_LDT_ERROR_INVALID_PARAMETER;
    if (!w16k_decode(h, selector, &index)) return h->ldt ? W32_LDT_ERROR_INVALID_PARAMETER : W32_LDT_ERROR_INVALID_HANDLE;
    if (count > h->capacity - index) return W32_LDT_ERROR_INVALID_PARAMETER;
    for (uint32_t j = 0; j < count; j++) if (!h->allocated[index + j]) return W32_LDT_ERROR_INVALID_HANDLE;
    for (uint32_t j = 0; j < count; j++) { h->allocated[index + j] = 0; h->ldt[index + j] = 0; }
    h->allocated_count -= count;
    h->generation++;
    return 0;
}
static uint32_t w16k_ldt_set(struct process *p, struct w16_host *h, uint32_t selector, uint32_t low, uint32_t high)
{
    uint32_t index;
    if (!w16k_decode(h, selector, &index)) return h->ldt ? W32_LDT_ERROR_INVALID_PARAMETER : W32_LDT_ERROR_INVALID_HANDLE;
    if (!h->allocated[index]) return W32_LDT_ERROR_INVALID_HANDLE;
    struct w16k_mapped_cookie cookie = { p };
    uint32_t error = w16_desc_check(low, high, CIUKI_W32_LOW, CIUKI_W32_APP_LIMIT, w16k_mapped, &cookie);
    if (error) return error;
    h->ldt[index] = ((uint64_t)high << 32) | low;
    h->generation++;
    return 0;
}
static uint32_t w16k_ldt_get(const struct w16_host *h, uint32_t selector, uint32_t *low, uint32_t *high)
{
    uint32_t index;
    if (!w16k_decode(h, selector, &index)) return h->ldt ? W32_LDT_ERROR_INVALID_PARAMETER : W32_LDT_ERROR_INVALID_HANDLE;
    if (!h->allocated[index]) return W32_LDT_ERROR_INVALID_HANDLE;
    w16k_words(h, index, low, high);
    return 0;
}
uint32_t w32_ldt_call(struct proc_thread *t, struct ciuki_w32_ldt_args *a)
{
    struct process *p = t->process;
    if (!w16k_is_host(p)) { a->error = W32_LDT_ERROR_ACCESS_DENIED; return W32_STATUS_ACCESS_DENIED; }
    struct w16_host *h = p->w32->w16_host;
    switch (a->action) {
    case W32_LDT_CREATE: a->error = w16k_ldt_create(p, h, a->count); break;
    case W32_LDT_ALLOC: a->error = w16k_ldt_alloc(h, a->count, &a->selector); break;
    case W32_LDT_FREE: a->error = w16k_ldt_free(h, a->selector, a->count); break;
    case W32_LDT_SET: a->error = w16k_ldt_set(p, h, a->selector, a->low, a->high); break;
    case W32_LDT_GET: a->error = w16k_ldt_get(h, a->selector, &a->low, &a->high); break;
    default: a->error = W32_LDT_ERROR_INVALID_PARAMETER; break;
    }
    return 0;
}

void w32_win16_stack_words(struct process *p, uint16_t ss, uint32_t sp, uint32_t stack[8], uint32_t *valid)
{
    uint32_t low, high;
    const struct w16_host *h = p->w32 ? p->w32->w16_host : 0;
    *valid = 0;
    if (!h || !h->ldt || !(ss & 4u) || !w16k_lookup((void *)h, ss, &low, &high) || !w16_desc_present(high)) return;
    uint32_t at = w16_desc_base(low, high) + (w16_desc_big(high) ? sp : (sp & 0xffffu));
    for (unsigned i = 0; i < 8; i++)
        if (at <= UINT32_MAX - 4u * i - 3u && ua_range(p->memory, at + 4u * i, 4, PROT_READ) &&
            !ua_read(p->memory, &stack[i], at + 4u * i, 4)) *valid |= 1u << i;
}
/* ---- RUN ---- */
static __attribute__((noreturn)) void w16k_terminate(struct proc_thread *t, struct trap_frame *tf, const char *name)
{
    struct process *p = t->process;
    const struct w16_group *g = p->w32 ? p->w32->w16_group : 0;
    klog("[win32] win16 fault pid=%u tid=%u name=%s vector=%u err=%08x cs=%04x ip=%04x ss=%04x sp=%04x ds=%04x es=%04x group=%u gen=%u",
         p->pid, t->tid, name, tf->vector, tf->err, tf->cs & 0xffffu, tf->eip & 0xffffu,
         tf->user_ss & 0xffffu, tf->user_esp & 0xffffu, tf->ds & 0xffffu, tf->es & 0xffffu,
         g ? g->id : 0, g ? g->generation : 0);
    t->task->w16_run = false;
    t->task->fault_vector = tf->vector; t->task->fault_err = tf->err; t->task->fault_eip = tf->eip;
    p->fault_vector = tf->vector; p->fault_error = tf->err; p->fault_eip = tf->eip;
    p->fault_address = t->task->fault_cr2;
    /* The Win16 crash record (P6/f5-16): selectors, group and generation;
     * the NE module is the program's base name (the segment and the last
     * thunk are runtime knowledge, 0 here). */
    struct ciuki_w32_win16_fault r = { .version = 1, .vector = tf->vector, .error_code = tf->err,
        .address = tf->vector == 14 ? t->task->fault_cr2 : (tf->eip & 0xffffu),
        .cs = (uint16_t)tf->cs, .ip = (uint16_t)tf->eip, .ss = (uint16_t)tf->user_ss, .sp = (uint16_t)tf->user_esp,
        .ds = (uint16_t)tf->ds, .es = (uint16_t)tf->es, .group = g ? g->id : 0, .generation = g ? g->generation : 0 };
    {
        const char *base = p->name;
        for (const char *c = p->name; *c; c++) if (*c == '/' || *c == '\\' || *c == ':') base = c + 1;
        for (unsigned i = 0; i < 8 && base[i] && base[i] != '.'; i++)
            r.module[i] = base[i] >= 'a' && base[i] <= 'z' ? (char)(base[i] - 32) : base[i];
    }
    uint32_t regs[9] = { tf->eax, tf->ebx, tf->ecx, tf->edx, tf->esi, tf->edi, tf->ebp, tf->user_esp, tf->eflags };
    uint32_t stack[8] = { 0 }, valid = 0;
    w32_win16_stack_words(p, (uint16_t)tf->user_ss, tf->user_esp, stack, &valid);
    w32_win16_crash_report(t, &r, sizeof r, (tf->vector & 0xffu) | (tf->err & 0xffffffu) << 8, tf->eip,
                           r.address, regs, stack, valid);
    klog("[win32] win16 crash record pid=%u name=%s module=%s group=%u gen=%u", p->pid, name, r.module, r.group, r.generation);
    proc_stop(p, (int)W32_STATUS_ACCESS_VIOLATION, 0);
    task_exit((int)W32_STATUS_ACCESS_VIOLATION);
}
uint32_t w32_win16_call(struct proc_thread *t, struct ciuki_w32_win16_args *a, struct trap_frame *tf, bool *replaced)
{
    struct process *p = t->process;
    if (!w16k_is_host(p)) { a->error = W32_LDT_ERROR_ACCESS_DENIED; return W32_STATUS_ACCESS_DENIED; }
    struct w16_host *h = p->w32->w16_host;
    if (a->action != W32_W16_RUN) { a->error = W32_LDT_ERROR_INVALID_PARAMETER; return 0; }
    if (!h->ldt) { a->error = W32_LDT_ERROR_INVALID_HANDLE; return 0; }
    struct task *task = t->task;
    if (task->w16_run || !w16k_frame_ok(h, a->cs, a->eip, a->ss, a->esp, a->ds, a->es, a->fs, a->gs)) {
        a->error = W32_LDT_ERROR_INVALID_PARAMETER; return 0;
    }
    task->w16_saved = *tf;                 /* EBX/ECX: the record's address and size */
    task->w16_run = true;
    tf->eax = a->eax; tf->ebx = a->ebx; tf->ecx = a->ecx; tf->edx = a->edx;
    tf->esi = a->esi; tf->edi = a->edi; tf->ebp = a->ebp;
    tf->eip = a->eip; tf->eflags = (a->eflags & W32_WIN16_FLAGS) | 0x202u;
    tf->cs = a->cs; tf->user_ss = a->ss; tf->user_esp = a->esp;
    tf->ds = a->ds; tf->es = a->es; tf->fs = a->fs; tf->gs = a->gs;
    *replaced = true;
    return 0;
}
/* Ends RUN: the 16-bit state and the event go to the caller's record, the
 * saved flat frame comes back with EAX = STATUS_SUCCESS. Interrupts enabled. */
static void w16k_run_end(struct proc_thread *t, struct trap_frame *tf, uint32_t event, uint32_t vector,
                    uint32_t error_code, uint32_t address)
{
    struct task *task = t->task;
    struct ciuki_w32_win16_args r = {
        .header = { 1, sizeof(r), W32_WIN16, 0 }, .action = W32_W16_RUN,
        .eax = tf->eax, .ebx = tf->ebx, .ecx = tf->ecx, .edx = tf->edx,
        .esi = tf->esi, .edi = tf->edi, .ebp = tf->ebp, .esp = tf->user_esp,
        .eip = tf->eip, .eflags = tf->eflags,
        .cs = (uint16_t)tf->cs, .ss = (uint16_t)tf->user_ss, .ds = (uint16_t)tf->ds,
        .es = (uint16_t)tf->es, .fs = (uint16_t)tf->fs, .gs = (uint16_t)tf->gs,
        .event = event, .vector = vector, .error_code = error_code, .address = address, .error = 0 };
    uint32_t va = task->w16_saved.ebx, bytes = task->w16_saved.ecx;
    struct trap_frame sixteen = *tf;
    *tf = task->w16_saved;
    tf->eax = W32_STATUS_SUCCESS;
    task->w16_run = false;
    bool entered = t->in_syscall;
    t->in_syscall = true;                  /* a sleeping pager must unwind on exit */
    int err = bytes != sizeof(r) ? -EINVAL : ua_write(t->process->memory, va, &r, sizeof(r));
    t->in_syscall = entered;
    if (err) {
        *tf = sixteen;
        w16k_terminate(t, tf, W32_WIN16_FAULT_COPY_OUT);
    }
}
bool w32_win16_trap(struct trap_frame *tf, uint32_t cr2)
{
    struct task *task = g_current;
    struct proc_thread *t = proc_thread_for(task);
    if (!t || !t->process->w32) return false;
    bool ldt_cs = (tf->cs & 4u) != 0;
    if (ldt_cs && !task->w16_run) w16k_terminate(t, tf, W32_WIN16_FAULT_OUTSIDE_RUN);
    if (!ldt_cs && task->w16_run) w16k_terminate(t, tf, W32_WIN16_FAULT_FLAT_TRANSFER);
    uint32_t address = 0;
    if (tf->vector == 14) {
        address = cr2;
        bool saved = t->in_syscall;
        t->in_syscall = true;
        int page = ua_fault(t->process->memory, address, tf->err);
        t->in_syscall = saved;
        if (t->process->state == PROC_STOPPING) task_exit(t->process->raw_exit);
        if (!page) return true;                         /* resolved: resume 16-bit code */
        task->fault_cr2 = address;
    }
    if (tf->vector == 0x80) w16k_run_end(t, tf, W32_W16_SYSCALL_GATE, 0x80, 0, 0);
    else w16k_run_end(t, tf, W32_W16_EXCEPTION, tf->vector, tf->err, address);
    return true;
}
void w32_win16_resume(struct trap_frame *tf)
{
    struct task *task = g_current;
    if (!task || !task->w16_run || !task->w16_host) return;
    if (w16k_frame_ok(task->w16_host, (uint16_t)tf->cs, tf->eip, (uint16_t)tf->user_ss, tf->user_esp,
                 (uint16_t)tf->ds, (uint16_t)tf->es, (uint16_t)tf->fs, (uint16_t)tf->gs)) return;
    struct proc_thread *t = proc_thread_for(task);
    if (!t) { task->w16_run = false; return; }
    sti();
    w16k_run_end(t, tf, W32_W16_STALE_FRAME, 0, 0, 0);
    cli();
}

/* ---- P6: classification, host creation, ledger ---- */
static int w16k_read_bytes(const struct ciuki_file *f, uint32_t off, void *dst, uint32_t n)
{
    if (off > f->bytes || f->bytes - off < n) return -EINVAL;
    return f->read(f->cookie, off, dst, n);
}
static inline uint16_t w16k_le16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
/* f5-19a F4 names (sdk/win16/ne/ne.h NE_RULES): a PE keeps the Win32 path, a
 * Windows NE (target 2, or 4 for Win386-marked images) is a Win16 launch,
 * OS/2 and other targets and LE/LX images are refused by name. An MZ file
 * without a new header keeps the PE validator's current refusal. */
int w32_win16_classify(const struct ciuki_file *f, const char **rule)
{
    uint8_t dos[64], hdr[64];
    *rule = 0;
    if (w16k_read_bytes(f, 0, dos, 64)) { *rule = "dos-header-truncated"; return W32_W16_CLASS_REFUSED; }
    if (w16k_le16(dos) != 0x5a4d) { *rule = "dos-magic"; return W32_W16_CLASS_REFUSED; }
    uint32_t off = (uint32_t)w16k_le16(dos + 60) | (uint32_t)w16k_le16(dos + 62) << 16;
    if (off < 64 || w16k_read_bytes(f, off, hdr, 2)) return W32_W16_CLASS_PE; /* pe-header-bounds, by the PE validator */
    if (hdr[0] == 'P' && hdr[1] == 'E') return W32_W16_CLASS_PE;
    if (hdr[0] == 'L' && (hdr[1] == 'E' || hdr[1] == 'X')) { *rule = "image-is-le-lx"; return W32_W16_CLASS_REFUSED; }
    if (hdr[0] != 'N' || hdr[1] != 'E') return W32_W16_CLASS_PE;    /* ne-signature: the PE validator's name */
    if (w16k_read_bytes(f, off, hdr, 64)) { *rule = "ne-header-bounds"; return W32_W16_CLASS_REFUSED; }
    uint8_t target = hdr[54];
    if (target == 1) { *rule = "target-os2"; return W32_W16_CLASS_REFUSED; }
    if (target != 2 && target != 4) { *rule = "target-not-windows"; return W32_W16_CLASS_REFUSED; }
    return W32_W16_CLASS_NE_WINDOWS;
}
static struct w16_group *w16k_group_new(void)
{
    for (unsigned i = 0; i < W16_GROUPS_MAX; i++) {
        struct w16_group *g = &w16k_groups[i];
        if (g->used) continue;
        g->used = true; g->dying = false;
        g->id = ++w16k_group_ids; g->generation++;
        g->members = g->attached = 0; g->host_pid = 0;
        return g;
    }
    return 0;
}
static void w16k_group_release(struct w16_group *g)
{
    if (g->used && !g->members && !g->host_pid) g->used = false;
}
/* Host creation (called by w32_spawn after the host's process record exists
 * and before its image, stacks and heaps are w16k_mapped): a new group, the host
 * record, and the arena reservation 10000h-9FFFFh with nothing committed. */
int w32_win16_host_prepare(struct process *p, const char **check)
{
    *check = 0;
    if (!p->w32 || p->w32->w16_host) { *check = "win16-host-record"; return -EINVAL; }
    /* fx-win16beta: a Win16 launch by a member of a group (a PE program a
     * Win16 task started, or its descendants) starts a group of its own,
     * exactly as a launch by a non-member does: Wine 10.0
     * dlls/kernelbase/process.c CreateProcessInternalW hands every Win16
     * image, whoever the caller, to create_vdm_process (a new winevdm
     * process). The membership the spawn inherited (w32_win16_process_init)
     * is given back first; attachment comes only after the spawn, so an
     * attached member cannot reach this point. */
    if (p->w32->w16_group) {
        if (p->w32->w16_attached) { *check = "win16-host-record"; return -EINVAL; }
        struct w16_group *inherited = p->w32->w16_group;
        inherited->members--; p->w32->w16_group = 0;
        w16k_group_release(inherited);
    }
    struct w16_group *g = w16k_group_new();
    if (!g) { *check = "win16-group-limit"; return -EAGAIN; }
    struct w16_host *h = kzalloc(sizeof(*h));
    if (!h) { w16k_group_release(g); *check = "win16-host-memory"; return -ENOMEM; }
    struct ciuki_w32_vm arena = { .address = W16_ARENA_BASE, .bytes = W16_ARENA_BYTES,
                                  .flags = W32_MEM_RESERVE, .protect = W32_PAGE_READWRITE };
    uint32_t status = w32_vm_alloc(p->memory, &arena);
    if (status || arena.address != W16_ARENA_BASE) {
        if (!status) ua_w32_release(p->memory, arena.address, true);
        kfree(h); w16k_group_release(g);
        *check = "win16-arena-reserve"; return -ENOMEM;
    }
    g->host_pid = p->pid; g->members = 1;
    p->w32->w16_group = g; p->w32->w16_host = h; p->w32->w16_attached = false;
    for (unsigned i = 0; i < CIUKI_THREAD_MAX; i++) {
        struct proc_thread *t = proc_thread_slot(i);
        if (t && t->process == p && t->task) t->task->w16_host = h;
    }
    klog("[win32] win16 host pid=%u group=%u gen=%u arena=%08x+%x", p->pid, g->id, g->generation,
         W16_ARENA_BASE, W16_ARENA_BYTES);
    return 0;
}
/* Review r1 F8: the Win32 error a failed w32_win16_host_prepare gives the
 * creator. The group table (-EAGAIN) or memory (-ENOMEM: host record, arena
 * reservation) exhausted is ERROR_NOT_ENOUGH_MEMORY (8), as Windows 3.1
 * WinExec answers 0 (out of memory) when it cannot start a task; any other
 * failure (-EINVAL, an internal state error) is ERROR_GEN_FAILURE (31). */
uint32_t w32_win16_prepare_error(int err)
{
    return err == -EAGAIN || err == -ENOMEM ? 8u : 31u;
}
/* Membership is set only at spawn: a process spawned by a member is a member
 * (a Win16 host it spawns leaves that group for its own, w32_win16_host_prepare). */
void w32_win16_process_init(struct process *p)
{
    if (!p->w32 || p->w32->w16_group) return;
    struct process *parent = p->ppid ? proc_find(p->ppid) : 0;
    if (!parent || !parent->w32 || !parent->w32->w16_group || parent->w32->w16_group->dying) return;
    p->w32->w16_group = parent->w32->w16_group;
    p->w32->w16_group->members++;
}
bool w32_win16_attach(struct process *child, struct process *parent)
{
    if (!w16k_is_host(parent) || !child->w32 || child->w32->w16_group != parent->w32->w16_group ||
        child->w32->w16_attached) return false;
    child->w32->w16_attached = true;
    child->w32->w16_group->attached++;
    return true;
}
void w32_win16_process_cleanup(struct process *p)
{
    struct w16_group *g = p->w32 ? p->w32->w16_group : 0;
    struct w16_host *h = p->w32 ? p->w32->w16_host : 0;
    if (h) {
        w32_win16_dos_cleanup(p);
        bool abnormal = p->w32->exit_reason != W32_EXIT_NORMAL;
        if (g) {
            g->dying = true; g->host_pid = 0;
            klog("[win32] win16 host-exit pid=%u group=%u gen=%u reason=%s attached=%u",
                 p->pid, g->id, g->generation, abnormal ? "abnormal" : "normal", g->attached);
            if (abnormal)
                for (unsigned i = 0; i < CIUKI_PROCESS_MAX; i++) {
                    struct process *m = proc_at_slot(i);
                    if (m && m != p && m->w32 && m->w32->w16_group == g && m->w32->w16_attached &&
                        m->state == PROC_LIVE) {
                        klog("[win32] win16 attached-kill pid=%u by=%u", m->pid, p->pid);
                        proc_stop(m, 1, 9);
                    }
                }
        }
        for (unsigned i = 0; i < CIUKI_THREAD_MAX; i++) {
            struct proc_thread *t = proc_thread_slot(i);
            if (t && t->task && t->task->w16_host == h) { t->task->w16_host = 0; t->task->w16_run = false; }
        }
        if (h->ldt) w32_free(h->ldt, h->capacity * (uint32_t)sizeof(uint64_t));
        if (h->allocated) w32_free(h->allocated, h->capacity);
        kfree(h);
        p->w32->w16_host = 0;
    }
    if (g) {
        if (p->w32->w16_attached) g->attached--;
        g->members--;
        p->w32->w16_group = 0; p->w32->w16_attached = false;
        w16k_group_release(g);
    }
}
