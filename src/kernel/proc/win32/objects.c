/* Generational handles and refcounted, ledger-visible Win32 objects.
 * Names/handles are independent of native descriptors and PID slot reuse.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/w32_objects.h>
#include <ciuki/files.h>
#include <ciuki/security.h>
#pragma weak px_retain /* core host fixtures omit the file namespace */
extern void w32_snapshot_destroy(struct w32_object *);
extern void w32_find_destroy(struct w32_object *) __attribute__((weak));
extern void w32_change_destroy(struct w32_object *) __attribute__((weak));
extern void w32_file_handle_close(struct process *,struct w32_object *) __attribute__((weak));
void w32_apc_contexts_cleanup(struct proc_thread *t);
struct w32_account w32_accounts;
struct w32_object *w32_objects;
/* Only these types carry thread-owned state. A sliced walker must never
 * retain a file cursor: doing so could defer CloseHandle's final publication
 * and lose its filesystem error, or run an unrelated destructor in a slice. */
static struct w32_object *thread_objects;
struct kwait w32_changed;
static struct w32_process *w32_processes;
#include "cpu_window.inc"
#pragma weak w32_status_process
#pragma weak w32_status_forget
#pragma weak w32_status_unmap
/* fx-q3msg: process flags of every queue status page, from w32_changed_wake
 * (one descriptor lookup and poll per Win32 process with a page). */
void w32_status_refresh(void)
{
    if (!w32_status_process) return;
    uint32_t f = irq_save();
    for (struct w32_process *s = w32_processes; s; s = s->next)
        if (s->status_frame) w32_status_process(s->owner);
    irq_restore(f);
}
struct process *w32_process_for_memory(struct uaddr *u)
{
    for (struct w32_process *s = w32_processes; s; s = s->next)
        if (s->owner->memory == u)
            return s->owner;
    return 0;
}
/* The production heap accepts at most 2040 payload bytes. Larger vectors
 * and 64 KiB relay payloads use PMM runs through the existing direct map. */
void *w32_alloc(uint32_t n)
{
    void *p = 0;
    if (n <= KHEAP_MAX_REQUEST)
        p = kzalloc(n);
    else if (n <= UINT32_MAX - (PAGE_SIZE - 1)) {
        uint32_t pages = PAGE_ALIGN_UP(n) / PAGE_SIZE, phys = pmm_alloc_contig(pages);
        if (phys) {
            p = P2V(phys);
            memset(p, 0, pages * PAGE_SIZE);
            if (ledger_promise)
                ledger_promise(MM_KERNEL, 0, (int32_t)pages);
        }
    }
    if (p)
        w32_accounts.metadata_bytes += n;
    return p;
}
void w32_free(void *p, uint32_t n)
{
    if (!p)
        return;
    w32_accounts.metadata_bytes -= n;
    if (n <= KHEAP_MAX_REQUEST)
        kfree(p);
    else {
        uint32_t pages = PAGE_ALIGN_UP(n) / PAGE_SIZE, phys = V2P(p);
        for (unsigned i = 0; i < pages; i++)
            mm_free(phys + i * PAGE_SIZE, MM_KERNEL);
        if (ledger_promise)
            ledger_promise(MM_KERNEL, 0, -(int32_t)pages);
    }
}
void w32_snapshot(struct w32_account *out) { *out = w32_accounts; }
uint64_t w32_now(void)
{
    uint32_t f = irq_save();
    uint64_t n = g_ticks;
    irq_restore(f);
    return n;
}
struct w32_object *w32_object_new(uint32_t type)
{
    if (type < W32_OBJ_PROCESS || type > W32_OBJ_CHANGE || w32_accounts.objects >= W32_OBJECT_MAX)
        return 0;
    struct w32_object *o = w32_alloc(sizeof(*o));
    if (!o)
        return 0;
    if (w32_accounts.objects >= W32_OBJECT_MAX) {
        w32_free(o, sizeof(*o));
        return 0;
    }
    o->type = type;
    o->refs = 1;
    o->exit_code = 259;
    o->next = w32_objects;
    if (o->next)
        o->next->prev = o;
    w32_objects = o;
    if (type == W32_OBJ_MUTEX || type == W32_OBJ_TIMER) {
        o->thread_next = thread_objects;
        if (thread_objects)
            thread_objects->thread_prev = o;
        thread_objects = o;
    }
    w32_accounts.objects++;
    return o;
}
void w32_retain(struct w32_object *o)
{
    if (o)
        o->refs++;
}
static int w32_retire(struct w32_object *o)
{
    if (!o || --o->refs)
        return 0;
    int error = 0;
    if (o->prev)
        o->prev->next = o->next;
    else
        w32_objects = o->next;
    if (o->next)
        o->next->prev = o->prev;
    if (o->type == W32_OBJ_MUTEX || o->type == W32_OBJ_TIMER) {
        if (o->thread_prev)
            o->thread_prev->thread_next = o->thread_next;
        else
            thread_objects = o->thread_next;
        if (o->thread_next)
            o->thread_next->thread_prev = o->thread_prev;
    }
    if (o->type == W32_OBJ_PROCESS) w32_free(o->u.process.info,sizeof(struct ciuki_w32_process_info));
    if (o->type == W32_OBJ_SNAPSHOT) w32_snapshot_destroy(o);
    if (o->type == W32_OBJ_FIND && w32_find_destroy) w32_find_destroy(o);
    if (o->type == W32_OBJ_CHANGE && w32_change_destroy) w32_change_destroy(o);
    if (o->type == W32_OBJ_SECTION)
        w32_section_destroy(o);
    if (o->type == W32_OBJ_QUEUE)
        w32_queue_destroy(o);
    if (o->type == W32_OBJ_FILE && o->u.file.description)
        error = file_description_close(o->u.file.description);
    if (o->name) {
        uint32_t words = 1;
        while (o->name[words - 1])
            words++;
        w32_free(o->name, words * 2);
    }
    w32_accounts.objects--;
    w32_free(o, sizeof(*o));
    return error;
}
void w32_release(struct w32_object *o)
{
    (void)w32_retire(o);
}
int w32_process_init(struct process *p)
{
    if (p->w32)
        return 0;
    struct w32_process *s = w32_alloc(sizeof(*s));
    if (!s)
        return -ENOMEM;
    s->identity = w32_object_new(W32_OBJ_PROCESS);
    if (!s->identity) {
        w32_free(s, sizeof(*s));
        return -ENOMEM;
    }
    s->identity->id = p->pid;
    s->identity->u.process.parent = p->creators[0];
    s->identity->u.process.peb = p->w32_peb;
    s->identity->u.process.priority = 8;
    s->identity->u.process.info = w32_alloc(sizeof(struct ciuki_w32_process_info));
    if (!s->identity->u.process.info) {
        w32_release(s->identity);w32_free(s,sizeof(*s));return -ENOMEM;
    }
    s->identity->u.process.info->creation_time = w32_system_time();
    s->owner = p;
    s->priority_class=0x20;
    s->cpu.start = (uint32_t)g_ticks;
    s->next = w32_processes;
    w32_processes = s;
    p->w32 = s;
    w32_process_metadata(p,s->identity->u.process.info);
    w32_win16_process_init(p); /* f5-19b P6: membership from the spawner */
    return 0;
}
int w32_thread_objects_init(struct proc_thread *t)
{
    if (t->w32)
        return 0;
    if (w32_process_init(t->process))
        return -ENOMEM;
    struct w32_thread *s = w32_alloc(sizeof(*s));
    if (!s)
        return -ENOMEM;
    s->identity = w32_object_new(W32_OBJ_THREAD);
    if (!s->identity) {
        w32_free(s, sizeof(*s));
        return -ENOMEM;
    }
    s->identity->id = t->tid;
    const struct ciuki_credential *creator=security_credential(t->process);
    if (creator) s->identity->u.thread.creator=*creator;
    t->w32 = s;
    return 0;
}
/* q3exec: a handle value is (slot + 1) * 4, from 4 to 0x4000, as on Windows
 * 95/98 and NT, where a kernel handle is a small multiple of four indexing
 * the process handle table and a closed handle's value is reused by the next
 * handle created in that slot. Win16-derived code keeps HFILEs in 16-bit
 * fields: the MindVision VISE 3.x stub of the Quake III Arena demo installer
 * stores its _lopen/_lcreat handles in WORDs and sign-extends them (movswl)
 * before _hread/_hwrite, so any value of 0x8000 or more names another
 * handle. The former generation bits (generation << 14) gave every reused
 * slot such a value. */
static uint32_t handle_value(unsigned slot) { return (slot + 1) << 2; }
static struct w32_handle_entry *entry(struct process *p, uint32_t h)
{
    if (!p->w32 || !h || (h & 3) || h > handle_value(64 * 64 - 1))
        return 0;
    uint32_t slot = (h >> 2) - 1;
    struct w32_handle_entry *chunk = p->w32->chunks[slot / 64];
    struct w32_handle_entry *e = chunk ? &chunk[slot % 64] : 0;
    return e && e->object ? e : 0;
}
/* fx-xf5 round 3 (fdtable.c file_handover_object, call 101
 * CIUKI_SECURITY_SERVICE_FILE): the open file behind Win32 file handle `h`
 * of process p, retained; NULL for any other kind of handle. */
struct file_description *w32_file_description(struct process *p, uint32_t h)
{
    struct w32_handle_entry *e = p ? entry(p, h) : 0;
    struct w32_object *o = e ? e->object : 0;
    struct file_description *d = o && o->type == W32_OBJ_FILE ? o->u.file.description : 0;
    if (d) d->object.retain(&d->object);
    return d;
}
struct w32_object *w32_lookup(struct proc_thread *t, uint32_t h, uint32_t type)
{
    struct w32_object *o = 0;
    if (h == W32_CURRENT_PROCESS && t->process->w32)
        o = t->process->w32->identity;
    else if (h == W32_CURRENT_THREAD && t->w32)
        o = t->w32->identity;
    else {
        struct w32_handle_entry *e = entry(t->process, h);
        if (e)
            o = e->object;
    }
    if (o && o->type == W32_OBJ_TOKEN) {
        uint32_t state = 0;
        const struct ciuki_credential *c = security_credential(t->process);
        if (!c || !security_process_live(t->process) ||
            c->uid != o->security_uid || c->session_id != o->security_session ||
            (o->u.token.session_id && (security_session_query(t->process,
                o->u.token.session_id, &state) || state != CIUKI_SECURITY_SESSION_ACTIVE)))
            return 0;
    }
    return o && (!type || o->type == type) ? o : 0;
}
bool w32_handle_access(struct proc_thread *t, uint32_t h, uint32_t rights)
{
    if (h == W32_CURRENT_PROCESS || h == W32_CURRENT_THREAD) return true;
    struct w32_handle_entry *e = entry(t->process, h);
    return e && (e->access & rights) == rights;
}
uint32_t w32_handle_install(
    struct process *p, struct w32_object *o, uint32_t access, bool inherit, uint32_t *h)
{
    if (o->type == W32_OBJ_TOKEN) {
        const struct ciuki_credential *c=security_credential(p);
        if(inherit||!c||!security_process_live(p)||c->uid!=o->security_uid||c->session_id!=o->security_session)return 5;
    }
    if (!p->w32 && w32_process_init(p))
        return 8;
    if (p->w32->closing || p->state == PROC_STOPPING || p->state == PROC_ZOMBIE)
        return 5;
    for (unsigned c = 0; c < 64; c++) {
        if (!p->w32->chunks[c]) {
            struct w32_handle_entry *chunk = w32_alloc(64 * sizeof(*chunk));
            if (!chunk)
                return 8;
            if (!p->w32 || p->w32->closing || p->state==PROC_STOPPING || p->state==PROC_ZOMBIE) {
                w32_free(chunk,64*sizeof(*chunk));return 5;
            }
            if (p->w32->chunks[c])
                w32_free(chunk, 64 * sizeof(*chunk));
            else
                p->w32->chunks[c] = chunk;
        }
        for (unsigned i = 0; i < 64; i++) {
            struct w32_handle_entry *e = &p->w32->chunks[c][i];
            if (e->object)
                continue;
            *h = handle_value(c * 64 + i);
            e->object = o;
            e->access = access;
            e->inherit = inherit;
            w32_retain(o);
            p->w32->handles++;
            if(p->w32->handles>p->w32->peak_handles)p->w32->peak_handles=p->w32->handles;
            w32_accounts.handles++;
            return 0;
        }
    }
    return 4; /* ERROR_TOO_MANY_OPEN_FILES */
}
uint32_t w32_handle_close(struct process *p, uint32_t h)
{
    struct w32_handle_entry *e = entry(p, h);
    if (!e)
        return W32_ERROR_INVALID_HANDLE;
    struct w32_object *o = e->object;
    e->object = 0;
    p->w32->handles--;
    w32_accounts.handles--;
    if (o->type==W32_OBJ_FILE && w32_file_handle_close) w32_file_handle_close(p,o);
    /* The table entry is already gone, including when the final filesystem
     * retirement fails. Duplicate handles/section references defer retirement
     * naturally; only its final owner receives the publication error. */
    int error=w32_retire(o);
    switch (error) {
    case 0: return 0;
    case -EIO: return 1117; /* ERROR_IO_DEVICE */
    case -ENOSPC: return 112;
    case -EROFS: return 19;
    default: return w32_last_error(w32_status(error));
    }
}
uint32_t w32_handles_inherit(struct process *child, const struct process *parent)
{
    if (child->personality != PROC_WIN32 || !parent->w32)
        return 0;
    if (!security_same(child, parent)) return 5;
    if (w32_process_init(child))
        return 8;
    /* Transactional: provision all chunks before installing any reference. */
    for (unsigned c = 0; c < 64; c++)
        if (parent->w32->chunks[c]) {
            bool needed = false;
            for (unsigned i = 0; i < 64; i++)
                needed |= parent->w32->chunks[c][i].object && parent->w32->chunks[c][i].inherit;
            if (!needed)
                continue;
            if (child->w32->chunks[c])
                return 87;
            struct w32_handle_entry *chunk = w32_alloc(64 * sizeof(*chunk));
            if (!chunk)
                return 8;
            if (!child->w32 || child->w32->closing || !parent->w32 || parent->w32->closing) {
                w32_free(chunk,64*sizeof(*chunk));return 5;
            }
            child->w32->chunks[c] = chunk;
        }
    for (unsigned c = 0; c < 64; c++)
        if (child->w32->chunks[c] && parent->w32->chunks[c])
            for (unsigned i = 0; i < 64; i++) {
                const struct w32_handle_entry *s = &parent->w32->chunks[c][i];
                if (!s->object || !s->inherit)
                    continue;
                child->w32->chunks[c][i] = *s;
                w32_retain(s->object);
                child->w32->handles++;
                if(child->w32->handles>child->w32->peak_handles)child->w32->peak_handles=child->w32->handles;
                w32_accounts.handles++;
            }
    return 0;
}
static const uint16_t *flat_name(const uint16_t *n)
{
    if (!n)
        return 0;
    static const uint16_t global[] = { 'G', 'l', 'o', 'b', 'a', 'l', '\\', 0 },
                          local[] = { 'L', 'o', 'c', 'a', 'l', '\\', 0 };
    unsigned i = 0;
    while (global[i] && n[i] == global[i])
        i++;
    if (!global[i])
        return n + i;
    i = 0;
    while (local[i] && n[i] == local[i])
        i++;
    return !local[i] ? n + i : n;
}
static bool name_equal(const uint16_t *a, const uint16_t *b)
{
    if (!a || !b)
        return false;
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}
uint32_t w32_named_create(struct process *p, uint32_t type, const uint16_t *name, uint32_t access,
    bool inherit, struct w32_object **out, uint32_t *h, bool *existing)
{
    name = flat_name(name);
    if (name && !*name)
        name = 0;
    unsigned len = 0;
    if (name) {
        while (len <= 260 && name[len])
            len++;
        if (len > 260)
            return 206;
    }
    const struct ciuki_credential *credential = security_credential(p);
    if (!credential || !security_process_live(p)) return 5;
    *existing = false;
    struct w32_object *o = 0;
    for (struct w32_object *it = w32_objects; name && it; it = it->next)
        if (it->security_session == credential->session_id && name_equal(it->name, name)) {
            o = it;
            break;
        }
    if (o) {
        if (o->type != type)
            return 6;
        if (type == W32_OBJ_SECTION && !o->section_limit)
            return 170;
        *existing = true;
        w32_retain(o);
    } else {
        o = w32_object_new(type);
        if (!o)
            return 8;
        o->security_uid = credential->uid;
        o->security_session = credential->session_id;
        if (name) {
            o->name = w32_alloc((len + 1) * 2);
            if (!o->name) {
                w32_release(o);
                return 8;
            }
            memcpy(o->name, name, (len + 1) * 2);
        }
    }
    uint32_t error = w32_handle_install(p, o, access, inherit, h);
    *out = error ? 0 : o;
    w32_release(o);
    return error;
}
static uint32_t copy_name(uint32_t va, uint16_t name[261])
{
    if (!va) {
        name[0] = 0;
        return 0;
    }
    for (unsigned i = 0; i <= 260; i++) {
        if (va > UINT32_MAX - i * 2 || copy_from_user(&name[i], va + i * 2, 2))
            return 998;
        if (!name[i])
            return 0;
    }
    return 206;
}
static struct process *process_handle(struct proc_thread *t, uint32_t h)
{
    struct w32_object *o = w32_lookup(t, h, W32_OBJ_PROCESS);
    if (!o || o->signalled)
        return 0;
    struct process *p = proc_find(o->id);
    return p && p->w32 && p->w32->identity == o ? p : 0;
}
static uint32_t duplicate(struct proc_thread *t, struct ciuki_w32_object_args *a)
{
    struct process *src = process_handle(t, a->source), *dst = process_handle(t, a->target);
    if (!src) return 6;
    if (!security_same(t->process, src) || (dst && !security_same(t->process, dst)) ||
        !w32_handle_access(t, a->source, 0x40) ||
        (dst && !w32_handle_access(t, a->target, 0x40))) return 5;
    struct w32_handle_entry *e = entry(src, a->handle);
    struct w32_object *o = e ? e->object : 0;
    if (src == t->process && (a->handle == W32_CURRENT_PROCESS || a->handle == W32_CURRENT_THREAD))
        o = w32_lookup(t, a->handle, 0);
    uint32_t access = e ? e->access : UINT32_MAX, error = 0;
    /* fx-w32files item 1: a file handle holds specific rights (W32_F_OPEN
     * maps GENERIC_*); the requested access is mapped the same way before
     * the subset check (Wine 10.0 server/handle.c duplicate_handle:
     * "access = obj->ops->map_access( obj, access )"). */
    uint32_t requested = o && o->type == W32_OBJ_FILE ? w32_file_map_access(a->access) : a->access;
    if (!o) error = 6;
    else if (!(a->flags & W32_DUP_SAME_ACCESS) && (requested & ~access)) return 5;
    else if (o->type == W32_OBJ_TOKEN && (src != dst || a->value)) return 5;
    else {
        w32_retain(o);
        if (!dst)
            error = a->target ? 6 : (a->flags & W32_DUP_CLOSE_SOURCE ? 0 : 6);
        else
            error = w32_handle_install(
                dst, o, (a->flags & W32_DUP_SAME_ACCESS) ? access : requested, !!a->value, &a->result);
        w32_release(o);
    }
    if (a->flags & W32_DUP_CLOSE_SOURCE)
        w32_handle_close(src, a->handle);
    return error;
}
uint32_t w32_object_call(struct proc_thread *t, struct ciuki_w32_object_args *a)
{
    uint32_t error = 0;
    struct w32_object *o = 0;
    if (!security_process_live(t->process)) { a->error=5; return 0; }
    if (a->action == W32_OBJ_CLOSE)
        error = w32_handle_close(t->process, a->handle);
    else if (a->action == W32_OBJ_DUPLICATE) {
        if (a->flags & ~3u)
            error = 87;
        else
            error = duplicate(t, a);
    } else if (a->action == W32_OBJ_CREATE || a->action == W32_OBJ_OPEN) {
        uint16_t name[261];
        error = copy_name(a->name, name);
        if (error)
            goto done;
        if (a->type == W32_OBJ_TOKEN) {
            struct process *target = process_handle(t, a->source);
            struct ciuki_credential c;
            if (a->action != W32_OBJ_CREATE || a->access != 8 || a->flags ||
                !target || (!w32_handle_access(t,a->source,0x400)&&!w32_handle_access(t,a->source,0x1000)) ||
                security_query_process(t->process, target->pid, &c)) { error=5; goto done; }
            uint32_t target_pid=target->pid,target_generation=security_process_generation(target);
            o=w32_object_new(W32_OBJ_TOKEN);
            if (!o) { error=8; goto done; }
            if(proc_find(target_pid)!=target||security_process_generation(target)!=target_generation||
               target->state!=PROC_LIVE||!security_process_live(target)){
                w32_release(o);error=6;goto done;
            }
            const struct ciuki_credential *owner=security_credential(t->process);
            o->security_uid=owner->uid; o->security_session=owner->session_id;
            o->u.token=c;
            error=w32_handle_install(t->process,o,8,false,&a->result);
            w32_release(o);
        } else if (a->type == W32_OBJ_PROCESS || a->type == W32_OBJ_THREAD) {
            struct process *p = proc_find(a->value);
            if (a->type == W32_OBJ_PROCESS)
                o = p && p->w32 ? p->w32->identity : 0;
            else
                for (unsigned i = 0; i < CIUKI_THREAD_MAX; i++) {
                    struct proc_thread *v = proc_thread_slot(i);
                    if (v && v->tid == a->value && v->w32) {
                        o = v->w32->identity; p=v->process;
                    }
                }
            struct ciuki_credential queried;
            if (o && (!p || security_query_process(t->process,p->pid,&queried) ||
                (!security_same(t->process,p) &&
                 (a->type != W32_OBJ_PROCESS || (a->access & ~(0x400u|0x1000u|1u|0x100000u))))))
                error=5;
            else error = o ? w32_handle_install(t->process, o, a->access, !!a->flags, &a->result) : 6;
        } else if (a->type == W32_OBJ_FILE) {
            struct file_description *d = file_fd(t->process, (int32_t)a->source);
            if (!d)
                error = 6;
            else {
                o = w32_object_new(W32_OBJ_FILE);
                if (!o)
                    error = 8;
                else {
                    o->u.file.description = d;
                    d->object.retain(&d->object);
                    /* fx-w32files item 1: a file object holds specific
                     * rights, as W32_F_OPEN stores them (the handle checks
                     * test FILE_READ_DATA, FILE_WRITE_DATA...). */
                    uint32_t rights = w32_file_map_access(a->access);
                    o->u.file.access = rights;
                    o->u.file.share = a->maximum;
                    o->signalled = true;
                    error = w32_handle_install(t->process, o, rights, !!a->flags, &a->result);
                    w32_release(o);
                }
            }
        } else if (a->type == W32_OBJ_SECTION && a->action == W32_OBJ_OPEN) {
            /* fx-hlrun: OpenFileMapping. Sections are created and named by the
             * W32_SECTION record (CreateFileMapping); opening finds the named
             * object in the caller's security session, as creation does. A section
             * still being constructed is busy, as in w32_named_create. */
            for (struct w32_object *it = w32_objects; name[0] && it; it = it->next)
                if (it->security_session == security_credential(t->process)->session_id &&
                    name_equal(it->name, flat_name(name))) {
                    o = it;
                    break;
                }
            error = !name[0] ? 87
                : !o ? 2
                : o->type != W32_OBJ_SECTION ? 6
                : !o->u.section || !o->section_limit ? 170
                : w32_handle_install(t->process, o, a->access, !!a->flags, &a->result);
        } else if (a->type == W32_OBJ_EVENT || a->type == W32_OBJ_MUTEX || a->type == W32_OBJ_SEMAPHORE
            || a->type == W32_OBJ_TIMER || a->type == W32_OBJ_WINSTATION) {
            if (a->type == W32_OBJ_SEMAPHORE
                && (!a->maximum || a->maximum > INT32_MAX || a->value > a->maximum)) {
                error = 87;
                goto done;
            }
            bool exists = false;
            if (a->action == W32_OBJ_OPEN) {
                for (struct w32_object *it = w32_objects; it; it = it->next)
                    if (it->security_session == security_credential(t->process)->session_id &&
                        name_equal(it->name, flat_name(name))) {
                        o = it;
                        break;
                    }
                error = !o ? 2
                    : o->type != a->type
                    ? 6
                    : w32_handle_install(t->process, o, a->access, !!a->flags, &a->result);
            } else {
                error = w32_named_create(t->process, a->type, name[0] ? name : 0, a->access, !!(a->flags & 1),
                    &o, &a->result, &exists);
                if (!error && !exists) {
                    o->manual = !!a->maximum;
                    o->signalled = !!a->value;
                    if (o->type == W32_OBJ_MUTEX) {
                        o->signalled = false;
                        /* fx-exitq3b: a thread admitted for termination
                         * never returns to user mode; owning a new mutex
                         * would block its waiters until the call drains. */
                        if (a->value && !(t->w32 && t->w32->terminate_requested)) {
                            o->u.mutex.owner = t->tid;
                            o->u.mutex.recursion = 1;
                            w32_retain(o);
                        }
                    }
                    if (o->type == W32_OBJ_SEMAPHORE)
                        o->u.semaphore.count = a->value, o->u.semaphore.maximum = a->maximum;
                }
                if (!error && exists)
                    error = 183;
            }
        } else
            error = 87;
    } else {
        o = w32_lookup(t, a->handle, 0);
        if (!o) {
            error = 6;
            goto done;
        }
        if(a->action==W32_OBJ_QUERY&&a->type==W32_OBJ_TOKEN&&o->type!=W32_OBJ_TOKEN){error=6;goto done;}
        /* ntdll supplies a required object type. A mismatched release
         * must never operate on a different kind of synchronizer. */
        if (a->type && a->type != o->type &&
            (a->action == W32_OBJ_SET || a->action == W32_OBJ_RESET ||
             a->action == W32_OBJ_PULSE || a->action == W32_OBJ_RELEASE))
            return 0xc0000024u; /* STATUS_OBJECT_TYPE_MISMATCH */
        uint32_t right = (a->action == W32_OBJ_SET || a->action == W32_OBJ_RESET ||
            a->action == W32_OBJ_PULSE || a->action == W32_OBJ_RELEASE ||
            a->action == W32_OBJ_TIMER_SET || a->action == W32_OBJ_TIMER_CANCEL) ?
            (o->type == W32_OBJ_MUTEX ? 1u : 2u) : 0;
        if (right && !w32_handle_access(t,a->handle,right)) { error=5; goto done; }
        switch (a->action) {
        case W32_OBJ_SET:
        case W32_OBJ_RESET:
        case W32_OBJ_PULSE:
            if (o->type != W32_OBJ_EVENT) {
                error = 6;
                break;
            }
            if (a->type) a->result = o->signalled;
            o->signalled = a->action != W32_OBJ_RESET;
            w32_wait_pump();
            if (a->action == W32_OBJ_PULSE)
                o->signalled = false;
            break;
        case W32_OBJ_RELEASE:
            if (o->type == W32_OBJ_MUTEX) {
                if (o->u.mutex.owner != t->tid) {
                    error = 288;
                    break;
                }
                if (a->type) a->result = 1u - o->u.mutex.recursion;
                if (!--o->u.mutex.recursion) {
                    o->u.mutex.owner = 0;
                    w32_release(o);
                }
                w32_wait_pump();
            } else if (o->type == W32_OBJ_SEMAPHORE) {
                if (!a->value || a->value > o->u.semaphore.maximum - o->u.semaphore.count) {
                    error = 298;
                    break;
                }
                a->result = o->u.semaphore.count;
                o->u.semaphore.count += a->value;
                w32_wait_pump();
            } else
                error = 6;
            break;
        case W32_OBJ_QUERY: {
            if (o->type == W32_OBJ_TOKEN) {
                a->result=sizeof(struct ciuki_credential);a->type=W32_OBJ_TOKEN;a->access=8;a->flags=0;
                if (!w32_handle_access(t,a->handle,8)) error=5;
                else if (a->maximum < sizeof(struct ciuki_credential)) error=122;
                else if (copy_to_user(a->name,&o->u.token,sizeof(o->u.token))) error=998;
                else {
                    bool admin=o->u.token.uid==CIUKI_UID_SYSTEM;
                    for (unsigned i=0;i<o->u.token.group_count;i++)
                        admin |= o->u.token.groups[i]==CIUKI_GID_ADMINISTRATORS;
                    a->value=(o->u.token.session_id || o->u.token.uid==CIUKI_UID_SYSTEM ? 1u : 0u) |
                        (admin ? 6u : 0u);
                }
                break;
            }
            struct w32_handle_entry *e = entry(t->process, a->handle);
            a->access = e ? e->access : UINT32_MAX;
            a->flags = e ? e->inherit : 0;
            a->type = o->type;
            a->result = o->exit_code;
            /* Stable identity for self-termination through duplicated handles.
             * Keep result as the exit code for GetExitCodeThread/Process. */
            a->value = o->type == W32_OBJ_THREAD ? o->id : 0;
            break;
        }
        case W32_OBJ_SET_INHERIT: {
            struct w32_handle_entry *e = entry(t->process, a->handle);
            if (!e) error = 6;
            else if (o->type == W32_OBJ_TOKEN && a->value) error=5;
            else e->inherit = !!a->value;
            break;
        }
        case W32_OBJ_TIMER_SET:
            if (o->type != W32_OBJ_TIMER) {
                error = 6;
                break;
            }
            {
                int64_t due = (int64_t)(((uint64_t)a->maximum << 32) | a->value);
                uint64_t now = w32_now(), delta;
                if (due < 0)
                    delta = ((uint64_t)(-(due + 1)) + 1 + 9999) / 10000;
                else {
                    uint64_t sys = w32_system_time();
                    delta = (uint64_t)due > sys ? ((uint64_t)due - sys + 9999) / 10000 : 0;
                }
                if (a->extra > INT32_MAX) {
                    error = 87;
                    break;
                }
                o->u.timer.due = now + delta;
                o->u.timer.period = a->extra;
                o->u.timer.routine = a->source;
                o->u.timer.argument = a->target;
                o->u.timer.tid = t->tid;
                o->u.timer.armed = true;
                o->signalled = false;
                w32_timer_changed();
            }
            break;
        case W32_OBJ_TIMER_CANCEL:
            if (o->type != W32_OBJ_TIMER)
                error = 6;
            else
                o->u.timer.armed = false;
            break;
        default:
            error = 87;
            break;
        }
    }
done:
    a->error = error;
    w32_changed_wake();
    return 0;
}
/* The thread's Win32 identity ends: its thread object is signalled with the
 * exit code, the mutexes it owns are abandoned and its timer APCs dropped.
 * The signal is published once; the mutex pass is repeated by
 * w32_thread_died, so a mutex acquired after w32_thread_terminated is still
 * abandoned at the real death.
 * R1: 32 visits at a conservative 20 us/visit (including a final named
 * mutex retirement) is 640 us. See docs/validation/fx-exitq3c.md. */
enum { THREAD_EXIT_OBJECT_SLICE = 32 };
static void thread_identity_end(struct proc_thread *t, uint32_t code, bool sliced)
{
    if (!t->w32->identity->signalled) {
        t->w32->identity->signalled = true;
        t->w32->identity->exit_code = code;
    }
    /* A draining peer may finish and be reaped at a safe point. Keep only
     * its value identity, and retain the list cursor while other tasks run.
     * Those tasks may close handles and unlink any unretained list node. */
    uint32_t tid = t->tid;
    unsigned work = 0;
    if (sliced)
        kpreempt_point();
    struct w32_object *o = thread_objects;
    w32_retain(o);
    while (o) {
        if (o->type == W32_OBJ_MUTEX && o->u.mutex.owner == tid) {
            o->u.mutex.owner = 0;
            o->u.mutex.recursion = 0;
            o->abandoned = true;
            w32_release(o);
        } else if (o->type == W32_OBJ_TIMER && o->u.timer.tid == tid)
            o->u.timer.routine = 0;
        struct w32_object *next = o->thread_next;
        w32_retain(next);
        w32_release(o);
        o = next;
        if (sliced && ++work == THREAD_EXIT_OBJECT_SLICE) {
            work = 0;
            kpreempt_point();
        }
    }
    if (sliced && work)
        kpreempt_point();
    w32_changed_wake();
}
/* fx-exitq3b: logical termination of a thread ExitProcess admitted that is
 * still inside a kernel call (system.c exit_threads). It can never return to
 * user mode, so it is terminated for every Win32 observer now (Microsoft,
 * ExitProcess remarks, step 2: the threads "become signaled" before the
 * DLL_PROCESS_DETACH notifications): WaitForSingleObject on its handle
 * returns, GetExitCodeThread reports the code, its mutexes are abandoned.
 * Its kernel state (send records, queue, stack, TEB) is released only when
 * the call returns and the thread really dies (w32_thread_died), because
 * that call may still be using it. */
void w32_thread_terminated(struct proc_thread *t, uint32_t code)
{
    if (!t->w32 || t->w32->ending || t->w32->identity->signalled)
        return;
    thread_identity_end(t, code, true);
}
bool w32_thread_signalled(const struct proc_thread *t)
{
    return t->w32 && (t->w32->ending || t->w32->identity->signalled);
}
extern void w32_fail_flush(struct task *) __attribute__((weak)); /* fx-scrun: files.c */
void w32_thread_died(struct proc_thread *t)
{
    if (!t->w32 || t->w32->ending)
        return;
    if (w32_fail_flush)
        w32_fail_flush(t->task);
    w32_messages_thread_died(t);
    /* Retired threads keep contributing to ProcessTimes. Live queries skip
     * ending threads, so this transfer is counted exactly once. */
    uint32_t flags=irq_save();
    if (t->process->w32 && t->task) {
        struct ciuki_w32_process_info *info = t->process->w32->identity->u.process.info;
        info->kernel_time += t->task->kernel_ticks * 10000u;
        info->user_time += t->task->user_ticks * 10000u;
    }
    t->w32->ending = true;
    irq_restore(flags);
    thread_identity_end(t, t->value, false);
}
/* Snapshot the executable's NT object name before the source/cwd go away.
 * Device numbers enumerate mounted volumes of each class in drive order,
 * matching NT's volume-vs-CD namespace rather than returning a DOS alias.
 * No traversal, disk I/O or scheduling occurs while reading this inventory. */
void w32_process_metadata(struct process *p,struct ciuki_w32_process_info *info)
{
    if(info->image[0])return; /* Executable identity survives rename/unmount/exit. */
    const char *source=p->w32_source_name,*tail=source,*prefix="";
    char nt[sizeof(p->w32_source_name)+40];unsigned number=0;
    if(source[0] && source[1]==':') {
        unsigned d=(unsigned)((source[0]>='a'&&source[0]<='z'?source[0]-32:source[0])-'A');
        struct px_node *cwd=px_retain&&p->cwd_retain==px_retain?p->cwd:0;
        struct vfs *v=cwd&&cwd->space?cwd->space->vfs:0;
        bool optical=false;
        if(v&&d<26) {
            struct fs_ro_volume *ro=v->ro_volumes[d];
            optical=vfs_drive_slot(v,d)==VFS_SLOT_OPTICAL || (ro&&
                (path_equal(ro->ops->name,"CDFS")||path_equal(ro->ops->name,"ISO9660")));
            for(unsigned i=0;i<d;i++) {
                ro=v->ro_volumes[i];
                bool cd=vfs_drive_slot(v,i)==VFS_SLOT_OPTICAL || (ro&&
                    (path_equal(ro->ops->name,"CDFS")||path_equal(ro->ops->name,"ISO9660")));
                if(optical?cd:(!cd&&(v->volumes[i]||ro)))number++;
            }
        }
        prefix=optical?"\\Device\\CdRom":"\\Device\\HarddiskVolume";
        if(!optical)number++;
        tail=source+2;
    } else if(source[0]=='\\'&&source[1]=='\\') {prefix="\\Device\\Mup";tail=source+1;}
    unsigned at=(unsigned)strlen(prefix);memcpy(nt,prefix,at);
    if(tail==source+2){
        char digits[10];unsigned n=0;do{digits[n++]=(char)('0'+number%10);number/=10;}while(number);
        while(n)nt[at++]=digits[--n];
    }
    unsigned bytes=(unsigned)strlen(tail);memcpy(nt+at,tail,bytes+1);
    for(unsigned i=0;i<at+bytes;i++)if(nt[i]=='/')nt[i]='\\';
    memset(info->image,0,sizeof(info->image));
    uint16_t image[288];unsigned chars=0;
    if(!path_to_ucs2(nt,image,287,&chars)){image[chars]=0;memcpy(info->image,image,(chars+1)*2);}
}
/* fx-vcachefix: the process's last thread is gone and its teardown begins.
 * Its process object is NOT signalled here: Windows signals it only after
 * every handle of the process is closed and its address space (the EXE and
 * DLL image views) is cleaned (Microsoft ExitProcess remarks, steps 6-8:
 * handles closed, exit status set, then the object signalled; ReactOS
 * PspExitThread: ObKillProcess, MmCleanProcessAddressSpace, KeSetProcess;
 * Wine server process_killed: close_process_handles, free_mapped_views,
 * wake_up). A waiter that deletes the program's EXE, a DLL or the folder it
 * ran in (an installer's temporary tree) must find none of them in use. The
 * signal used to be set here, before w32_views_cleanup, the handle table,
 * the native descriptors, the current directories and ua_destroy; the woken
 * installer ran at the reaper's first scheduling point (B6 image 2bcc4822:
 * DeleteFile error 5, RemoveDirectory error 170 once fx-vcache let its
 * preceding DeleteFile complete without a durability wait). The object is
 * kept here and signalled by w32_process_ended at the end of the teardown. */
void w32_process_died(struct process *p)
{
    if (!p->w32)
        return;
    p->w32->identity->u.process.peb = p->w32_peb;
    p->w32->identity->u.process.priority = p->w32->priority_class == 0x40 ? 4 : p->w32->priority_class == 0x80 ? 13 : 8;
    struct ciuki_w32_process_info *info = p->w32->identity->u.process.info;
    if (!info->exit_time) info->exit_time = w32_system_time();
    w32_process_metadata(p,info);
    w32_diagnostic_exit(p);
    if (!p->w32_ending) {
        p->w32_ending = p->w32->identity;
        w32_retain(p->w32_ending);
    }
}
/* fx-vcachefix: process.c, after close_resources and release_threads (every
 * handle, view, descriptor, current directory and the address space are
 * released): the exit status leaves STILL_ACTIVE and waiters are released. */
void w32_process_ended(struct process *p)
{
    struct w32_object *o = p->w32_ending;
    if (!o)
        return;
    p->w32_ending = 0;
    o->exit_code = (uint32_t)p->raw_exit;
    o->signalled = true;
    w32_changed_wake();
    w32_release(o);
}
void w32_thread_objects_cleanup(struct proc_thread *t)
{
    struct w32_thread *s = t->w32;
    if (!s)
        return;
    w32_thread_died(t);
    while (s->head) {
        struct w32_apc_node *n = s->head;
        s->head = n->next;
        w32_free(n, sizeof(*n));
        w32_accounts.apcs--;
    }
    w32_free(s->context, sizeof(*s->context));
    w32_apc_contexts_cleanup(t);
    if (w32_status_forget) w32_status_forget(t);   /* fx-q3msg */
    w32_release(s->queue);
    w32_release(s->identity);
    w32_free(s, sizeof(*s));
    t->w32 = 0;
}
#pragma weak w32_image_cache_process_exit
#pragma weak w32_file_load_exit
void w32_process_cleanup(struct process *p)
{
    if (!p->w32)
        return;
    p->w32->closing = true;
    for (unsigned i = 0; i < CIUKI_THREAD_MAX; i++) {
        struct proc_thread *t = proc_thread_slot(i);
        if (t && t->process == p) {
            if (t->task)
                ua_cancel_pins(p->memory, t->task);
            w32_thread_objects_cleanup(t);
        }
    }
    w32_process_died(p);
    w32_win16_process_cleanup(p); /* f5-19b P6: ledger, attached members, the LDT */
    w32_diagnostic_cleanup(p);
    for(unsigned d=0;d<26;d++)if(p->w32->drive_cwd[d]&&p->cwd_release)p->cwd_release(p->w32->drive_cwd[d]);
    /* fx-w32files item 5: the logical current directory records. */
    for (unsigned d = 0; d < 26; d++) {
        struct w32_cwd_text *text = p->w32->cwd_text[d];
        p->w32->cwd_text[d] = 0;
        if (text && p->cwd_release) p->cwd_release(text->node);
        if (text) w32_free(text, sizeof(*text));
    }
    w32_services_cleanup(p);
    if (w32_image_cache_process_exit) w32_image_cache_process_exit(p); /* fx-dllcache: held headers */
    w32_views_cleanup(p);
    for (unsigned c = 0; c < 64; c++)
        if (p->w32->chunks[c]) {
            for (unsigned i = 0; i < 64; i++) {
                struct w32_handle_entry *e = &p->w32->chunks[c][i];
                if (e->object)
                    w32_handle_close(p, handle_value(c * 64 + i));
            }
            w32_free(p->w32->chunks[c], 64 * sizeof(struct w32_handle_entry));
        }
    if (w32_file_load_exit) w32_file_load_exit(p);
    w32_cpu_drain(p->w32, 0);
    if (w32_status_unmap) w32_status_unmap(p);   /* fx-q3msg */
    struct w32_process **at = &w32_processes;
    while (*at && *at != p->w32)
        at = &(*at)->next;
    if (*at)
        *at = p->w32->next;
    w32_release(p->w32->identity);
    w32_free(p->w32, sizeof(*p->w32));
    p->w32 = 0;
}
