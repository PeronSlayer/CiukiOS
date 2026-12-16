/* User-mode loader transport over immutable snapshots and f5-04 sections.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/w32_objects.h>
#include <ciuki/files.h>
/* Translate only the loader's Windows namespace; native open stays unchanged.
 * /mnt/<letter> is the existing VFS view, never a hardcoded disk identity. */
/* fx-inst-msi: no image is refused by its name. Windows Installer is the
 * reused Wine 10.0 MSI.DLL/MSIEXEC.EXE (Windows Installer 2.0); an .msi
 * package is a document opened through its Msi.Package association, and a
 * file that is not an image fails the PE checks like any other. */
/* sec-k03: weak only for the personality RAM fixtures, which model their
 * own image store; the kernel links fdtable.c (H04 checks it). */
extern int file_image_open_as(struct px_node *, const struct security_subject *, const char *, bool,
                              struct ciuki_file *) __attribute__((weak));
extern int file_image_authorize(struct px_node *, const struct security_subject *, const char *) __attribute__((weak));
static int loader_native_path(struct process *p, const char *name, char path[CIUKI_PATH_MAX]);
extern void proc_update_image_used(struct process *,const char *) __attribute__((weak));
/* fx-dllcache (imagecache.c); weak for the fixtures linking this file alone. */
extern int w32_image_cache_headers(struct process *, const char *, uint32_t *, uint32_t *, uint32_t *) __attribute__((weak));
extern int w32_image_cache_image(struct process *, uint32_t, uint32_t, uint32_t *, uint32_t, bool *,
                                 const char **) __attribute__((weak));
/* fx-commitwait (sections.c): a section commitment of this task was refused
 * after the pagefile wait since the counter read `before`. */
extern uint32_t w32_commit_refusals __attribute__((weak));
extern bool w32_commit_refused_since(uint32_t before) __attribute__((weak));
static uint32_t commit_refusals(void) { return &w32_commit_refusals ? w32_commit_refusals : 0; }
static bool commit_refused(uint32_t before) { return w32_commit_refused_since && w32_commit_refused_since(before); }
/* fx-commitwait round 2 (review F4): a load failure without a named check:
 * a refused commitment, a base that is taken (the only collision), memory,
 * else the generic image step. */
static const char *load_failure(int err, uint32_t refusals)
{
    return commit_refused(refusals) ? "commit" : err == -EEXIST ? "relocation-base-collision"
                                               : err == -ENOMEM ? "memory" : "image";
}
/* Round 2 (review item 9): the Win32 error the application gets, as the SDK
 * loader maps the status (sdk/win32/ldr/loader.c): ERROR_NOT_ENOUGH_MEMORY
 * (8) for STATUS_NO_MEMORY, as Windows' LoadLibrary reports a refused
 * commitment; ERROR_BAD_EXE_FORMAT (193) otherwise. */
static uint32_t load_error(int err) { return w32_status(err) == W32_STATUS_NO_MEMORY ? 8u : 193u; }
/* fx-dllcache2 (imagecache.c); weak as above. */
extern int w32_image_cache_exec_open(struct px_node *, const struct security_subject *, const char *,
                                     struct ciuki_file *) __attribute__((weak));
extern bool w32_image_cache_source_held(const struct process *) __attribute__((weak));
extern int w32_image_cache_source_headers(struct process *, uint32_t *, uint32_t *, uint32_t *) __attribute__((weak));
extern int w32_image_cache_source_open(struct process *, const char *, struct ciuki_file *) __attribute__((weak));
/* Every image/DLL open is authorized as the loading process (READ|EXEC on
 * the resolved object) before a snapshot exists. */
int w32_loader_open(struct process *p, const char *name, struct ciuki_file *out) {
    const struct ciuki_file_ops *ops = proc_get_file_ops();
    if (!ops)
        return -ENOENT;
    char path[CIUKI_PATH_MAX];
    int err = loader_native_path(p, name, path);
    if (err)
        return err;
    if(proc_update_image_used)proc_update_image_used(p,path);
    if (file_image_open_as)
        return file_image_open_as(p->cwd, p->subject, path, false, out);
    return ops->open(p->cwd, path, out);
}
/* fx-dllcache2: the same open for an image a spawn will run (Win32
 * CreateProcess and its search path, the DOS agent): resolved and
 * authorized identically, served from the image cache when its content
 * version is cached (see imagecache.c), else the snapshot as before. */
int w32_loader_exec_open(struct process *p, const char *name, struct ciuki_file *out) {
    const struct ciuki_file_ops *ops = proc_get_file_ops();
    if (!w32_image_cache_exec_open)
        return w32_loader_open(p, name, out);
    if (!ops)
        return -ENOENT;
    char path[CIUKI_PATH_MAX];
    int err = loader_native_path(p, name, path);
    if (err)
        return err;
    if(proc_update_image_used)proc_update_image_used(p,path);
    err = w32_image_cache_exec_open(p->cwd, p->subject, path, out);
    if (err != -ENOSYS)
        return err;
    if (file_image_open_as)
        return file_image_open_as(p->cwd, p->subject, path, false, out);
    return ops->open(p->cwd, path, out);
}
static int loader_native_path(struct process *p, const char *name, char path[CIUKI_PATH_MAX]) {
    char cwd[CIUKI_PATH_MAX], normal[FS_PATH_BYTES];
    unsigned drive = p->cwd ? ((struct px_node *)p->cwd)->drive : 2;
    if (drive >= 26)
        drive = 2;
    if (!name[0] || ((name[0] == '\\' || name[0] == '/') && (name[1] == '\\' || name[1] == '/')))
        return -ENOENT;
    if (p->cwd) {
        struct px_node *node = p->cwd;
        vfs_lock(node->space->vfs, 0);
        int e = px_getcwd_locked(node, cwd);
        vfs_unlock(node->space->vfs);
        if (e)
            return e;
    } else
        memcpy(cwd, "/", 2);
    const char *relative = cwd;
    if (cwd[0] == '/' && !strncmp(cwd, "/mnt/", 5) && cwd[5] && cwd[6] == '/')
        relative = cwd + 6;
    int err = path_normalize(name, drive, relative, &drive, normal);
    if (err)
        return -ENOENT;
    /* Trim Win32 trailing spaces/dots, excluding the root. */
    unsigned at = 0;
    if (drive != 2) {
        memcpy(path, "/mnt/", 5);
        path[5] = (char)('A' + drive);
        at = 6;
    }
    for (const char *q = normal; *q;) {
        if (at + 1 >= CIUKI_PATH_MAX)
            return -ENAMETOOLONG;
        path[at++] = '/';
        while (*q == '/')
            q++;
        const char *start = q;
        while (*q && *q != '/')
            q++;
        unsigned n = (unsigned)(q - start);
        while (n && (start[n - 1] == ' ' || start[n - 1] == '.'))
            n--;
        if (at + n >= CIUKI_PATH_MAX)
            return -ENAMETOOLONG;
        memcpy(path + at, start, n);
        at += n;
    }
    path[at] = 0;
    return 0;
}
struct loader_snapshot {
    struct uaddr *u;
    uint32_t base;
};
static int loader_read(void *cookie, uint32_t offset, void *dst, uint32_t bytes) {
    struct loader_snapshot *s = cookie;
    return ua_read(s->u, dst, s->base + offset, bytes);
}
/* fx-w32first2: the start's loader cost (w32_start_finished reports it).
 * Weak: the personality RAM fixtures link this file without the scheduler
 * and the time-stamp counter calibration (as file_image_open_as above). */
extern uint64_t ktime_cycles(void) __attribute__((weak));
extern uint64_t g_tsc_per_ms __attribute__((weak));
extern void task_start_boost_end(const struct process *) __attribute__((weak));
static uint64_t loader_cycles(void) { return ktime_cycles ? ktime_cycles() : 0; }
static uint32_t loader_cost_open(struct process *p, uint32_t bytes, uint64_t start) {
    if (p->w32) { p->w32->ldr_opens++; p->w32->ldr_open_kib += (bytes + 1023u) / 1024u; p->w32->ldr_open_cycles += loader_cycles() - start; }
    return 0;
}
void w32_start_finished(struct process *p) {
    if (!p || !p->w32) return;
    p->w32->launch_feedback_until = 0;
    /* Every later input idle passes here too: only the first one works. */
    if (p->w32->start_reported) return;
    p->w32->start_reported = true;
    if (task_start_boost_end) task_start_boost_end(p);
    uint64_t per_ms = &g_tsc_per_ms && g_tsc_per_ms ? g_tsc_per_ms : 1;
    /* fx-dllcache: hits= headers served from the image cache (no read, no
     * hash), misses= files read and hashed once (miss_kib), headers_ms=
     * their time; cached= images mapped from the cache (relocated= at a
     * relocated base); hit=1 when the start read no image file at all. */
    const struct w32_process *w = p->w32;
    klog("[win32] loader pid=%u opens=%u open_kib=%u open_ms=%u images=%u image_ms=%u hits=%u misses=%u "
         "miss_kib=%u headers_ms=%u cached=%u relocated=%u hit=%u", p->pid,
         w->ldr_opens, w->ldr_open_kib, (uint32_t)(w->ldr_open_cycles / per_ms),
         w->ldr_images, (uint32_t)(w->ldr_image_cycles / per_ms), w->ldr_hits, w->ldr_misses, w->ldr_miss_kib,
         (uint32_t)(w->ldr_headers_cycles / per_ms), w->ldr_cached_images, w->ldr_relocated,
         w->ldr_hits && !w->ldr_misses && !w->ldr_opens ? 1u : 0u);
}
uint32_t w32_loader_call(struct proc_thread *t, struct ciuki_w32_loader_args *a) {
    struct process *p = t->process;
    uint64_t cost_start = loader_cycles();
    if (a->action == W32_LDR_UNMAP) {
        struct ciuki_w32_view_args v = {.action = W32_VIEW_UNMAP, .address = a->address};
        uint32_t status = w32_view_call(t, &v);
        return status ? status : v.error ? W32_STATUS_INVALID_PARAMETER : 0;
    }
    if (a->action == W32_LDR_IMAGE && (a->flags & W32_LDR_CACHED)) {
        const char *failure = 0;
        uint32_t refusals = commit_refusals();
        bool relocated = false;
        int err = w32_image_cache_image
            ? w32_image_cache_image(p, a->source, a->bytes, &a->address, a->flags, &relocated, &failure)
            : -EINVAL;
        if (!err && relocated)
            a->flags |= W32_LDR_RELOCATED;
        /* The image itself was validated at its miss. fx-commitwait: the step
         * that failed, as im->failure names the uncached check (a refused
         * commitment was reported as relocation-base-collision before). */
        if (err)
            klog("[win32] load pid=%u check=%s error=%u", p->pid, failure ? failure : load_failure(err, refusals),
                 load_error(err));
        if (p->w32) { p->w32->ldr_images++; p->w32->ldr_image_cycles += loader_cycles() - cost_start; }
        return w32_status(err);
    }
    if (a->action == W32_LDR_IMAGE) {
        if (!a->bytes || a->bytes > 512u * 1024 * 1024 ||
            !ua_range(p->memory, a->source, a->bytes, PROT_READ))
            return W32_STATUS_ACCESS_VIOLATION;
        struct ua_pin pin;
        int err = ua_pin(p->memory, &pin, a->source, a->bytes, false);
        if (err)
            return w32_status(err);
        /* Pin first: pinning may wait/yield. Pins prevent release/protect, but
         * only private backing also excludes writes through shared aliases. */
        for (uint32_t at = a->source; at < pin.end;) {
            struct ua_extent *e = ua_find(p->memory, at);
            if (!ua_extent_private(e) || (e->prot & PROT_WRITE)) {
                ua_unpin(p->memory, &pin);
                return W32_STATUS_ACCESS_DENIED;
            }
            at = e->end;
        }
        struct loader_snapshot snapshot = {p->memory, a->source};
        struct ciuki_file file = {&snapshot, a->bytes, loader_read, 0};
        struct w32_image *im = w32_alloc(sizeof(*im));
        if (!im)
            err = -ENOMEM;
        else {
            uint32_t refusals = commit_refusals();
            err = w32_pe_validate(&file, im);
            if (!err)
                err = w32_loader_image(p, &file, im, &a->address, a->flags);
            /* fx-commitwait: a refused commitment is named, not a collision. */
            if (err)
                klog("[win32] load pid=%u check=%s error=%u", p->pid,
                     im->failure ? im->failure : load_failure(err, refusals), load_error(err));
            w32_free(im, sizeof(*im));
        }
        ua_unpin(p->memory, &pin);
        if (p->w32) { p->w32->ldr_images++; p->w32->ldr_image_cycles += loader_cycles() - cost_start; }
        return w32_status(err);
    }
    char path[FS_PATH_BYTES];
    unsigned n = 0;
    int err = 0;
    do {
        err = copy_from_user(&path[n], a->path + n, 1);
        if (err)
            return w32_status(err);
    } while (path[n++] && n < sizeof(path));
    if (path[n - 1])
        return W32_STATUS_INVALID_PARAMETER;
    bool source_name = !strncmp(path, p->w32_source_name, sizeof(p->w32_source_name));
    if (a->action == W32_LDR_HEADERS) {
        /* fx-dllcache2: the image path while the spawn's source is retained
         * binds exactly that source: a retained snapshot through OPEN
         * (NOT_IMPLEMENTED sends the loader there), a retained cache entry
         * here, once, re-authorized as OPEN re-authorizes the snapshot. */
        if (source_name && p->w32_source)
            return W32_STATUS_NOT_IMPLEMENTED;
        char native[CIUKI_PATH_MAX];
        err = loader_native_path(p, path, native);
        if (!err && proc_update_image_used) proc_update_image_used(p, native);
        if (!err && source_name && w32_image_cache_source_held && w32_image_cache_source_held(p)) {
            err = file_image_authorize ? file_image_authorize(p->cwd, p->subject, native) : 0;
            if (!err)
                err = w32_image_cache_source_headers(p, &a->address, &a->bytes, &a->source);
            return w32_status(err);
        }
        if (!err)
            err = w32_image_cache_headers ? w32_image_cache_headers(p, native, &a->address, &a->bytes, &a->source)
                                          : -ENOSYS;
        return w32_status(err);
    }
    if (!p->w32_source && source_name && w32_image_cache_source_held && w32_image_cache_source_held(p)) {
        /* fx-dllcache2: OPEN of the image path while a cached source is
         * retained: the file only if it is still that version. */
        char native[CIUKI_PATH_MAX];
        struct ciuki_file file = {0};
        err = loader_native_path(p, path, native);
        if (!err && proc_update_image_used) proc_update_image_used(p, native);
        if (!err) err = w32_image_cache_source_open(p, native, &file);
        if (err)
            return w32_status(err);
        uint32_t address = 0;
        err = w32_loader_snapshot(p, &file, &address);
        if (file.close)
            file.close(file.cookie);
        if (err)
            return w32_status(err);
        a->address = address;
        a->bytes = file.bytes;
        return loader_cost_open(p, file.bytes, cost_start);
    }
    if (p->w32_source && source_name) {
        /* sec-k03: the retained source snapshot is bytes, not a grant: the
         * path is authorized again as this process before it is handed out. */
        char native[CIUKI_PATH_MAX];
        err = loader_native_path(p, path, native);
        if (!err && file_image_authorize) err = file_image_authorize(p->cwd, p->subject, native);
        if (err)
            return w32_status(err);
        a->address = p->w32_source;
        a->bytes = p->w32_source_bytes;
        p->w32_source = 0;
        return 0;
    }
    struct ciuki_file file = {0};
    err = w32_loader_open(p, path, &file);
    if (err)
        return w32_status(err);
    uint32_t address = 0;
    err = w32_loader_snapshot(p, &file, &address);
    if (file.close)
        file.close(file.cookie);
    if (err)
        return w32_status(err);
    a->address = address;
    a->bytes = file.bytes;
    return loader_cost_open(p, file.bytes, cost_start);
}

int w32_loader_snapshot(struct process *p, const struct ciuki_file *file, uint32_t *address) {
    int err = 0;
    struct ciuki_w32_vm vm = {.bytes = file->bytes ? file->bytes : 1,
                              .flags = W32_MEM_RESERVE | W32_MEM_COMMIT,
                              .protect = W32_PAGE_READWRITE};
    uint32_t status = file->bytes > 512u * 1024 * 1024 ? W32_STATUS_INVALID_IMAGE_FORMAT
                                                       : w32_vm_alloc(p->memory, &vm);
    uint32_t scratch = status ? 0 : pmm_alloc();
    if (!status && !scratch)
        status = W32_STATUS_NO_MEMORY;
    for (uint32_t offset = 0; !status && offset < file->bytes;) {
        uint32_t take = file->bytes - offset;
        if (take > PAGE_SIZE)
            take = PAGE_SIZE;
        err = file->read(file->cookie, offset, P2V(scratch), take);
        if (!err)
            err = ua_write(p->memory, vm.address + offset, P2V(scratch), take);
        if (err)
            status = w32_status(err);
        offset += take;
        kpreempt_point();
    }
    if (scratch)
        pmm_free(scratch);
    if (!status) {
        struct ciuki_w32_vm ro = {
            .address = vm.address, .bytes = vm.bytes, .protect = W32_PAGE_READONLY};
        status = w32_vm_protect(p->memory, &ro);
    }
    if (status) {
        if (vm.address)
            ua_w32_release(p->memory, vm.address, true);
        return status == W32_STATUS_NO_MEMORY ? -ENOMEM : -EIO;
    }
    *address = vm.address;
    return 0;
}
