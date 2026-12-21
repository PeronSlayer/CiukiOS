/* Manifest stubs for 3D add-in boards (DM12, fx-kmod integration).
 * A binding pins every retained descriptor. Each callback holds an entry;
 * core unbind fences and drains entries before the board is stopped.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#include <ciuki/arch.h>
#include <ciuki/display_addin.h>
#include <ciuki/kmod.h>

struct entry {
    const char *stub_id;
    uint32_t token;
    const struct display_addin *ops;
    struct kmod_binding binding;
};
static struct entry entries[] = {
    {.stub_id="voodoo", .token=CIUKI_DRM_VOODOO_TOKEN, .binding=KMOD_BINDING_NONE},
};
static struct entry *binding_entry(struct kmod_binding b)
{
    for (unsigned i=0;i<ARRAY_SIZE(entries);i++)
        if (entries[i].binding.index==b.index && entries[i].binding.generation==b.generation && entries[i].ops)
            return &entries[i];
    return NULL;
}
static int verify(uint32_t provider, const void *ops, const struct kmod_device *dev, const char **field)
{
    (void)dev;
    const struct display_addin *d=ops;
    const struct kmod_manifest *m=kmod_manifest();
    for (unsigned i=0;i<ARRAY_SIZE(entries);i++)
        if (!strncmp(entries[i].stub_id,m->providers[provider].id,CKM_ID_BYTES) && !strncmp(d->id,entries[i].stub_id,CKM_ID_BYTES) &&
            d->token==entries[i].token && d->bind && d->query && d->stop) return 0;
    *field="addin";
    return -1;
}
static int query(struct kmod_binding b, const char **reason)
{
    struct entry *e=binding_entry(b);
    return e ? e->ops->query(reason) : 0;
}
static int fence(struct kmod_binding b, const char **reason)
{
    /* An entry admitted before the core fence could have opened a session
     * after query. Recheck after every entry has drained, still reversible. */
    return query(b,reason) ? KMOD_FENCE_REFUSED : KMOD_FENCE_OK;
}
static int stop(struct kmod_binding b, const char **reason)
{
    struct entry *e=binding_entry(b);
    int r=e ? e->ops->stop() : 0;
    if (r) *reason="stop";
    return r;
}
static void clear(struct kmod_binding b)
{
    struct entry *e=binding_entry(b);
    if (e) { e->ops=NULL; e->binding=KMOD_BINDING_NONE; }
}
static unsigned slots(uint32_t lo, uint32_t hi)
{
    unsigned n=0;
    for (unsigned i=0;i<ARRAY_SIZE(entries);i++) {
        uintptr_t p=(uintptr_t)entries[i].ops;
        if (p>=lo && p<hi) n++;
    }
    return n;
}
static bool matches(const struct kmod_manifest_device *d, const struct pci_func *p)
{
    return d->kind==CKM_META_PCI && d->vendor==p->vendor && d->device==p->device &&
        (d->subvendor==CKM_ANY16 || d->subvendor==p->sub_vendor) &&
        (d->subdevice==CKM_ANY16 || d->subdevice==p->sub_device) &&
        (p->class_code&d->class_mask)==d->class_code &&
        (p->subclass&d->subclass_mask)==d->subclass && (p->prog_if&d->prog_if_mask)==d->prog_if;
}
static int bind_candidates(const struct kmod_device *dev, struct kmod_error *err, uint32_t context)
{
    if (dev && dev->kind!=KMOD_DEVICE_PCI) return -ENODEV;
    const struct kmod_manifest *m=kmod_manifest();
    if (!m || !m->header) return -ENODEV;
    int result=-ENODEV;
    for (unsigned i=0;i<ARRAY_SIZE(entries);i++) {
        struct entry *e=&entries[i];
        if (e->ops) continue;
        for (unsigned pi=0;pi<m->header->provider_count;pi++) {
            const struct kmod_manifest_provider *pr=&m->providers[pi];
            if (pr->class_id!=CKM_ADDIN || strncmp(pr->id,e->stub_id,CKM_ID_BYTES)) continue;
            for (unsigned pci=0;pci<pci_count();pci++) {
                const struct pci_func *p=pci_get(pci);
                if (!p || (dev && (dev->bus!=p->bus || dev->dev!=p->dev || dev->fn!=p->fn))) continue;
                bool found=false;
                for (unsigned di=0;di<m->header->device_count;di++)
                    if (m->devices[di].provider==pi && matches(&m->devices[di],p)) found=true;
                if (!found) continue;
                const struct kmod_device candidate={.kind=KMOD_DEVICE_PCI, .bus=p->bus, .dev=p->dev, .fn=p->fn,
                    .vendor=p->vendor, .device=p->device};
                const void *ops=NULL;
                struct kmod_binding b;
                int r=kmod_bind(pi,&candidate,context,&b,&ops,err);
                if (r) { result=r; continue; }
                const struct display_addin *d=ops;
                r=d->bind(p);
                if (r) { kmod_binding_reject(b,"addin_bind"); result=r; continue; }
                e->binding=b; e->ops=d;
                kmod_binding_commit(b);
                kmod_binding_activated(b);
                result=0;
                break;
            }
            if (e->ops) break;
        }
    }
    return result;
}
static int rebind(const struct kmod_device *dev, struct kmod_error *err)
{ return bind_candidates(dev,err,KMOD_CONTEXT_WORKER); }
static const struct kmod_class_ops class_ops={.verify=verify, .query=query, .fence=fence, .stop=stop, .clear=clear,
    .slot_references=slots, .rebind=rebind};
void display_addin_boot(void)
{
    kmod_class_register(CKM_ADDIN,&class_ops);
    struct kmod_error err;
    (void)bind_candidates(NULL,&err,KMOD_CONTEXT_DRIVERS_INIT);
}
/* Tokens stay recognized while the optional module is absent: clients get
 * ENODEV rather than sending a private protocol to the primary display. */
bool display_addin_route(struct proc_thread *t, struct ciuki_w32_render3d_args *a, uint32_t *result)
{
    if (a->action!=CIUKI_R3D_DRM) return false;
    for (unsigned i=0;i<ARRAY_SIZE(entries);i++) {
        struct entry *e=&entries[i];
        if (a->token!=e->token) continue;
        *result=0;
        if (a->result || a->error || (a->bytes && (!a->address || (uint64_t)a->address+a->bytes>UINT32_MAX))) {
            a->error=EINVAL; return true;
        }
        struct kmod_binding b=e->binding;
        if (!e->ops || !kmod_enter(b)) { a->error=ENODEV; return true; }
        const struct display_addin *d=e->ops;
        if (d->call) *result=d->call(t,a); else a->error=ENODEV;
        kmod_leave(b);
        return true;
    }
    return false;
}
void display_addin_process_exit(struct process *p)
{
    for (unsigned i=0;i<ARRAY_SIZE(entries);i++) {
        struct kmod_binding b=entries[i].binding;
        if (!entries[i].ops || !kmod_enter(b)) continue;
        if (entries[i].ops->process_exit) entries[i].ops->process_exit(p);
        kmod_leave(b);
    }
}
void display_addin_display_event(uint32_t pid, const char *reason)
{
    for (unsigned i=0;i<ARRAY_SIZE(entries);i++) {
        struct kmod_binding b=entries[i].binding;
        if (!entries[i].ops || !kmod_enter(b)) continue;
        if (entries[i].ops->display_event) entries[i].ops->display_event(pid,reason);
        kmod_leave(b);
    }
}
bool display_addin_user_fault(struct proc_thread *t, struct trap_frame *tf, uint32_t *address,
                              struct user_trap_page *resolve)
{
    bool done=false;
    /* An add-in that claimed the fault may instead name the exception the
     * instruction raised (tf->vector, ciuki/user_trap.h); none is asked after.
     * Part 13 (review r1 finding 13): the method is read only inside the
     * binding (kmod_enter), never from an entry being unloaded. */
    for (unsigned i=0;i<ARRAY_SIZE(entries) && !done && tf->vector==14;i++) {
        struct kmod_binding b=entries[i].binding;
        if (!entries[i].ops || !kmod_enter(b)) continue;
        if (entries[i].ops->user_fault) done=entries[i].ops->user_fault(t,tf,address,resolve);
        kmod_leave(b);
    }
    return done;
}
int display_addin_user_step(struct proc_thread *t, struct trap_frame *tf, uint32_t *cr2, struct user_trap_page *resolve)
{
    int done=0;
    /* fx-tdfxfin Part 12: the board whose window armed the copy completes it */
    for (unsigned i=0;i<ARRAY_SIZE(entries) && !done && tf->vector==1;i++) {
        struct kmod_binding b=entries[i].binding;
        if (!entries[i].ops || !kmod_enter(b)) continue;
        if (entries[i].ops->user_step) done=entries[i].ops->user_step(t,tf,cr2,resolve);
        kmod_leave(b);
    }
    return done;
}
int display_addin_user_access(struct uaddr *u, uint32_t va, void *buffer, uint32_t bytes, bool write, uint32_t *done)
{
    int result=-EFAULT;
    /* fx-tdfxfin Part 13 (review r1 finding 5): the board whose trapped
     * window holds [va, va + bytes) moves a syscall buffer's bytes */
    for (unsigned i=0;i<ARRAY_SIZE(entries) && result==-EFAULT;i++) {
        struct kmod_binding b=entries[i].binding;
        if (!entries[i].ops || !kmod_enter(b)) continue;
        if (entries[i].ops->user_access) result=entries[i].ops->user_access(u,va,buffer,bytes,write,done);
        kmod_leave(b);
    }
    return result;
}
/* fx-tdfxfin Part 14 (review r2 finding 1): a kernel copy of more than
 * USER_TRAP_ELEMENTS window operands from a caller under a preemption hold
 * (proc/uaddr.c trap_access) was refused: named once, so the caller that
 * holds a lock across a copy into a trapped window is found. */
void display_addin_user_access_refused(uint32_t va, uint32_t bytes, uint32_t operands, uint32_t holds)
{
    static bool logged;
    if (logged) return;
    logged=true;
    klog("[display] addin user_access refused va=%08x bytes=%u operands=%u holds=%u",va,bytes,operands,holds);
}
void display_addin_power_down(void)
{
    for (unsigned i=0;i<ARRAY_SIZE(entries);i++) {
        struct kmod_binding b=entries[i].binding;
        if (!entries[i].ops || !kmod_enter(b)) continue;
        if (entries[i].ops->power_down) entries[i].ops->power_down();
        kmod_leave(b);
    }
}
