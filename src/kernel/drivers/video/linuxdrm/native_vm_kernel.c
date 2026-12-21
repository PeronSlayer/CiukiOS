/* Lazy CPU/GTT mappings for a retained native display owner. GEM supplies
 * every frame and its cache attributes; this file never programs a GPU.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "native_vm_kernel.h"
#include <ciuki/kernel.h>
#include <ciuki/mm.h>
#include <ciuki/abi.h>
#include <ciuki/cpu.h>
#include <ciuki/task.h>

extern int w32_render3d_locked(int (*)(void *), void *);

#if __STDC_HOSTED__
/* The fixture replaces CPU transport only; page and scope policy are real. */
uint32_t ldn_test_irq_save(void);
void ldn_test_irq_restore(uint32_t);
uint32_t ldn_test_cr2(void);
#define LDN_SAVE() ldn_test_irq_save()
#define LDN_RESTORE(f) ldn_test_irq_restore(f)
#define LDN_CR2() ldn_test_cr2()
#else
#define LDN_SAVE() irq_save()
#define LDN_RESTORE(f) irq_restore(f)
#define LDN_CR2() read_cr2()
#endif

struct native_alias {
    struct native_alias *next;
    struct linuxdrm_native *owner;
    struct linuxdrm_mapping *mapping;
    struct vmm_alias view;
    int writable;
};
static struct native_alias *aliases;
struct execution {
    struct execution *outer;
    struct linuxdrm_native *owner;
    struct task *task;
    unsigned irq_depth;
    int (*fn)(void *);
    void *arg;
    int resolving, error;
    uint32_t flags;
};
/* A scope is on its caller's stack. The existing display service reservation
 * excludes other tasks, including across sleeping GEM fault handlers. */
static struct execution *running;
static unsigned irq_depth;
void linuxdrm_native_kernel_irq_enter(void) { irq_depth++; }
void linuxdrm_native_kernel_irq_leave(void) { if (irq_depth) irq_depth--; }

static int owner_ready(struct linuxdrm_native *n)
{
    if (!n || !n->device || !n->generation || !n->access || !n->alloc || !n->free) return -ENODEV;
    int e = n->access(n->ctx, n->device, n->generation);
    if (e) return e;
    if (linuxdrm_quarantined(n->device) || linuxdrm_owner_lost(n->device)) return -EIO;
    return linuxdrm_device_held(n->device) ? -EBUSY : 0;
}
static struct native_alias *find(struct linuxdrm_native *n, struct linuxdrm_mapping *mapping)
{
    for (struct native_alias *a = aliases; a; a = a->next)
        if (a->owner == n && a->mapping == mapping) return a;
    return NULL;
}
static void revoke_owner(struct linuxdrm_native *n)
{
    for (struct native_alias *a = aliases; a; a = a->next)
        if (a->owner == n) vmm_alias_revoke(&a->view, 0, a->view.pages);
}
static int reserve(void *ctx, struct linuxdrm_mapping *mapping, const void *space,
                   linuxdrm_u64 offset, uint32_t pages, int writable, unsigned long *address)
{
    struct linuxdrm_native *n = ctx;
    (void)space; (void)offset; /* the existing DRM VMA owns both identities */
    int e = owner_ready(n);
    if (e) return e;
    if (!mapping || !address || !pages || (writable != 0 && writable != 1) ||
        linuxdrm_map_size(mapping) != pages || find(n, mapping)) return -EINVAL;
    struct native_alias *a = n->alloc(n->ctx, sizeof(*a));
    if (!a) return -ENOMEM;
    memset(a, 0, sizeof(*a));
    e = vmm_alias_reserve(&a->view, pages);
    if (e) { n->free(n->ctx, a); return e; }
    a->owner = n; a->mapping = mapping; a->writable = writable;
    a->next = aliases; aliases = a;
    *address = a->view.address;
    return 0;
}
static void revoke(void *ctx, struct linuxdrm_mapping *mapping, uint32_t first, uint32_t pages)
{
    struct native_alias *a = find(ctx, mapping);
    if (a) vmm_alias_revoke(&a->view, first, pages);
}
static int release(void *ctx, struct linuxdrm_mapping *mapping)
{
    struct linuxdrm_native *n = ctx;
    struct native_alias **link = &aliases;
    while (*link && ((*link)->owner != n || (*link)->mapping != mapping)) link = &(*link)->next;
    if (!*link) return -EINVAL;
    struct native_alias *a = *link;
    /* The DRM layer permits release during an ioctl's own error unwind.
     * No ownership probe or GEM call is appropriate in this CPU-only exit. */
    if (running && running->resolving && running->owner == n) return -EBUSY;
    int e = vmm_alias_release(&a->view);
    if (e) return e;
    *link = a->next;
    n->free(n->ctx, a);
    return 0;
}
int linuxdrm_native_kernel_mapper(struct linuxdrm_native *n, struct linuxdrm_file_mapper *out)
{
    if (!n || !out) return -EINVAL;
    *out = (struct linuxdrm_file_mapper){ .ctx = n, .map = reserve, .revoke = revoke, .release = release };
    return 0;
}
static int execute_callback(void *arg)
{
    struct execution *e = arg;
    e->outer = running;
    running = e;
    int ret = e->fn(e->arg);
    running = e->outer;
    return ret;
}
static int execute_locked(void *arg)
{
    struct execution *e = arg;
    int ret = owner_ready(e->owner);
    if (ret) return ret;
    e->task = g_current; e->irq_depth = irq_depth;
    /* A nested scope may belong only to the same retained device. */
    if (running && (running->task != e->task || running->owner != e->owner ||
                    running->irq_depth != irq_depth)) return -EBUSY;
    if (e->owner->executions == UINT32_MAX) return -EOVERFLOW;
    e->owner->executions++;
    struct execution *outer = running;
    ret = linuxdrm_execute(e->owner->device, execute_callback, e);
    /* An unwind skipped execute_callback's ordinary exit. Its frame and
     * driver allocations stay contained; never leave a stack scope linked. */
    running = outer;
    bool contained = linuxdrm_quarantined(e->owner->device) || linuxdrm_owner_lost(e->owner->device);
    if (contained) revoke_owner(e->owner);
    ret = e->owner->result ? e->owner->result(e->owner->ctx, ret) : ret;
    if (!contained && (linuxdrm_quarantined(e->owner->device) || linuxdrm_owner_lost(e->owner->device))) {
        contained = true; revoke_owner(e->owner);
    }
    /* Preserve a specific publication/retirement errno from the owner's
     * completion hook before converting an otherwise successful callback. */
    if (contained && ret >= 0) ret = -EIO;
    e->owner->executions--;
    return ret;
}
int linuxdrm_native_kernel_call(struct linuxdrm_native *n, int (*fn)(void *), void *arg)
{
    if (!n || !fn || !g_current || irq_depth) return -EINVAL;
    uint32_t flags = LDN_SAVE();
    LDN_RESTORE(flags);
    if (!(flags & 0x200u)) return -EACCES;
    struct execution e = { .owner = n, .fn = fn, .arg = arg };
    return w32_render3d_locked(execute_locked, &e);
}
/* IRET, then unwind the innermost DRM frame. Same-CPL IRET cannot restore
 * ESP through user_esp; its current stack is intentionally discarded by
 * the existing __builtin_longjmp boundary. IF/DF are restored explicitly. */
static void __attribute__((noreturn, force_align_arg_pointer)) fault_return(void)
{
    struct execution *e = running;
    uint32_t flags = e->flags;
    int error = e->error;
    e->error = 0;
    LDN_RESTORE(flags & ~(0x100u | 0x400u));
    linuxdrm_execution_fault(e->owner->device, error);
}
bool linuxdrm_native_kernel_exception(struct trap_frame *tf)
{
    struct execution *e = running;
    if (!tf || tf->vector != 14 || (tf->cs & 3) || (tf->eflags & 0x20000u) ||
        !(tf->eflags & 0x200u) || (tf->err & (4u | 8u | 16u)) ||
        !e || e->task != g_current || e->irq_depth != irq_depth || e->resolving ||
        !linuxdrm_execution_active(e->owner->device)) return false;
    uint32_t address = LDN_CR2();
    struct native_alias *a;
    for (a = aliases; a; a = a->next)
        if (a->owner == e->owner && address >= a->view.address &&
            (address - a->view.address) / PAGE_SIZE < a->view.pages) break;
    if (!a) return false;
    e->resolving = 1;
    /* The thread is preemptible just as for ua_shared faults. The service
     * reservation remains held, including through a sleeping GEM wait. */
    uint32_t interrupted = LDN_SAVE();
    LDN_RESTORE(tf->eflags & ~(0x100u | 0x400u));
    int ret = owner_ready(e->owner);
    struct linuxdrm_map_page page = {0};
    uint32_t index = (address - a->view.address) / PAGE_SIZE;
    if (!ret && ((tf->err & 1u) || ((tf->err & 2u) && !a->writable))) ret = -EACCES;
    if (!ret) ret = linuxdrm_map_pages(a->mapping, index, 1, &page);
    if (!ret && (!page.valid || page.frame > UINT32_MAX)) ret = -EFAULT;
    if (!ret) ret = vmm_alias_insert(&a->view, index, (uint32_t)page.frame,
                                     page.caching, !!page.ram, !!a->writable);
    LDN_RESTORE(interrupted);
    e->resolving = 0;
    if (ret) {
        revoke_owner(e->owner);
        e->error = ret; e->flags = tf->eflags;
        tf->eip = (uint32_t)(uintptr_t)fault_return;
        tf->eflags &= ~(0x200u | 0x100u | 0x400u);
    }
    return true;
}
