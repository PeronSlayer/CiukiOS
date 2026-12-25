/* PE spawn handoff, kernel-owned TEBs and private emergency stacks.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/w32_objects.h>
#include <ciuki/files.h>
#include <ciuki/supervisor.h> /* fx-w32first2: the session desktop */
#pragma weak w32_status_map
/* fx-w32first2: weak for the personality RAM fixtures (no scheduler). */
extern void task_start_boost(const struct process *, uint64_t) __attribute__((weak));
extern bool task_process_foreground(const struct process *) __attribute__((weak));
/* sec-k03: weak for the personality RAM fixtures; the kernel links fdtable.c. */
extern int file_image_open_as(struct px_node *, const struct security_subject *, const char *, bool,
                              struct ciuki_file *) __attribute__((weak));
/* fx-dllcache imagecache.c: weak for the fixtures without the image cache. */
extern int w32_image_cache_builtin(struct process *, const char *, struct w32_image *, bool *) __attribute__((weak));
extern bool w32_image_cache_file(const struct ciuki_file *) __attribute__((weak));
extern int w32_image_cache_exec_map(struct process *, const struct ciuki_file *, const struct w32_image *) __attribute__((weak));
extern int w32_image_cache_exec_retain(struct process *, const struct ciuki_file *) __attribute__((weak));

static int copy_string(struct uaddr *u, uint32_t dst, const struct proc_strings *s,
                       uint32_t offset, uint32_t *bytes)
{
    *bytes = 0;
    while (offset < s->used) {
        char c = ((const char *)P2V(s->pages[offset / PAGE_SIZE]))[offset % PAGE_SIZE];
        int err = ua_write(u, dst + *bytes, &c, 1);
        if (err) return err;
        offset++; (*bytes)++;
        if (!c) return 0;
    }
    return -EINVAL;
}

int w32_thread_init(struct proc_thread *t, bool main)
{
    if(w32_thread_objects_init(t))return -ENOMEM;
    struct process *p = t->process;
    if(p->live_threads>p->w32->peak_threads)p->w32->peak_threads=p->live_threads;
    struct uaddr *u = p->memory;
    uint32_t reserve = t->w32_reserve ? t->w32_reserve : p->w32_stack_reserve ? p->w32_stack_reserve : 1024 * 1024;
    uint32_t commit = main || !t->stack_bytes ? p->w32_stack_commit : t->stack_bytes;
    if (!commit) commit = PAGE_SIZE;
    uint32_t available = CIUKI_W32_APP_LIMIT - CIUKI_W32_LOW;
    if (reserve > available || commit > available - 2 * PAGE_SIZE) return -EINVAL;
    commit = PAGE_ALIGN_UP(commit);
    if (reserve < commit + 2 * PAGE_SIZE) reserve = commit + 2 * PAGE_SIZE;
    reserve = (reserve + 65535) & ~65535u;
    struct ciuki_w32_vm a = { .bytes = reserve, .flags = W32_MEM_RESERVE, .protect = W32_PAGE_READWRITE };
    uint32_t status = w32_vm_alloc(u, &a);
    if (status) return status == W32_STATUS_NO_MEMORY ? -ENOMEM : -EINVAL;
    t->stack_base = a.address; t->stack_bytes = a.bytes;
    uint32_t top = a.address + a.bytes;
    t->stack_limit = top - commit; t->stack_guard = t->stack_limit - PAGE_SIZE;
    for (struct ua_extent *e = ua_find(u, a.address); e && e->w32_allocation == a.address; e = e->next) e->owner = t->tid;
    int err = ua_w32_change(u, t->stack_limit, commit, W32_VM_ALLOC, W32_PAGE_READWRITE, PROT_READ | PROT_WRITE, true);
    if (!err) err = ua_w32_change(u, t->stack_guard, PAGE_SIZE, W32_VM_ALLOC, W32_PAGE_READWRITE | W32_PAGE_GUARD, 0, true);
    if (!err) err = w32_map_system(u, CIUKI_W32_TEB_SIZE, t->tid, &t->teb);
    if (!err) err = w32_map_system(u, 2 * PAGE_SIZE, t->tid, &t->emergency);
    if (err) return err;
    uint32_t prefix[14] = { UINT32_MAX, top, t->stack_limit, 0, 0x1e00, 0,
        t->teb, 0, p->pid, t->tid, 0, 0, p->w32_peb, 0 };
    err = ua_write(u, t->teb, prefix, sizeof(prefix));
    return err;
}

void w32_thread_cleanup(struct proc_thread *t)
{
    w32_thread_objects_cleanup(t);
    while (t->w32_delivery) {
        struct w32_delivery *d = t->w32_delivery;
        t->w32_delivery = d->next;
        if (d != &t->first_delivery) kfree(d);
    }
}

/* fx-is5win16: an InstallShield 5 stub runs on the Win16 host; the
 * substitute bootstrap (is5boot.h) is the logged fallback. */
#include "is5boot.h"
#include "dosagent.h"
/* f5-19b P6: the single process-creation choke point classifies every MZ
 * image (w32_win16_classify, f5-19a names). A Windows NE started through
 * CreateProcess (Explorer, the Run dialog, any Win32 program) starts the
 * builtin host image (also the retained snapshot ntdll binds as the EXE,
 * fx-is5win16b); its image path stays the NE's, so the host opens the NE
 * through W32_LOADER; the kernel marks the process as the host of a new
 * group and reserves the arena before anything else is mapped.
 * fx-win16beta: that includes a launch by a member of a group (a PE child
 * of a Win16 program): it starts its own group as Wine 10.0's
 * CreateProcessInternalW starts a new winevdm for every Win16 image
 * (dlls/kernelbase/process.c create_vdm_process); WinExec between Win16
 * tasks stays inside the host (sdk/win16/host/run.c). A missing host image
 * keeps the Win16 refusal dialog (fx-autorun) by name. */
#define W16_HOST_IMAGE "/System/Win16/win16host.exe"
int w32_spawn(struct process *p, const struct ciuki_file *file, const struct proc_strings *s, uint64_t mask)
{
    if (!s->argc || s->argc > 2) return -EINVAL;
    /* fx-dosfromwin: an MS-DOS program (plain MZ, LE/LX, NE for OS/2,
     * .COM, .PIF, .BAT) starts as the DOS agent before any Win16 or PE rule
     * can refuse it with error 193 or 11. It runs before the IS5 admission:
     * an IS5 stub is always a Windows NE (target OS 2), which
     * w32_dos_kind() never names a DOS program. */
    int bootstrap = dos_redirect(p, file, s, mask);
    if (bootstrap != 1) return bootstrap;
    /* fx-is5win16 (win16-subsystem-contract.md, original-execution gate):
     * an admitted InstallShield 5 stub (SETUP.INS and an _INST32?.EX_
     * beside a Windows NE, or _ISDEL.EXE with its cleanup record) is a
     * Win16 program like any other. The substitute bootstrap starts only
     * when this kernel cannot hand the stub to the Win16 host (refused
     * image, no host image); the host itself falls back
     * when a builtin import is missing (win16 main.c). Either way one
     * record names the path: [win32] is5 path=win16|fallback reason=... */
    int is5 = is5_admitted(p, file, s);
    if (is5 < 0) return is5;
    const char *rule = 0;
    int kind = w32_win16_classify(file, &rule);
    if (!is5) {
        const char *reason = 0;
        struct ciuki_file probe = {0};
        const struct ciuki_file_ops *probe_ops = proc_get_file_ops();
        if (kind != W32_W16_CLASS_NE_WINDOWS) reason = "win16-refused";
        else if (!probe_ops || (file_image_open_as ? file_image_open_as(p->cwd, p->subject, W16_HOST_IMAGE, false, &probe) :
                 probe_ops->open(p->cwd, W16_HOST_IMAGE, &probe))) reason = "win16-host-missing";
        if (probe.close) probe.close(probe.cookie);
        if (reason) {
            klog("[win32] is5 path=fallback reason=%s rule=%s pid=%u", reason, rule ? rule : "-", p->pid);
            bootstrap = is5_redirect(p, file, s, mask);
            return bootstrap == 1 ? -ENOEXEC : bootstrap;
        }
        klog("[win32] is5 path=win16 pid=%u", p->pid);
    }
    if (kind == W32_W16_CLASS_REFUSED) {
        klog("[win32] load check=%s error=193", rule);
        w32_refusal_queue(p,W32_REFUSE_IMAGE,p->name,193);
        return -ENOEXEC;
    }
    bool win16 = kind == W32_W16_CLASS_NE_WINDOWS;
    struct ciuki_file host = {0};
    const struct ciuki_file *image = file;
    if (win16) {
        const struct ciuki_file_ops *ops = proc_get_file_ops();
        int e = !ops ? -ENOENT : file_image_open_as ? file_image_open_as(p->cwd, p->subject, W16_HOST_IMAGE, false, &host) :
            ops->open(p->cwd, W16_HOST_IMAGE, &host);
        if (e) {
            klog("[win32] load check=win16-host-missing error=193 image=%s", W16_HOST_IMAGE);
            w32_refusal_queue(p,W32_REFUSE_WIN16,p->name,193);
            return -ENOEXEC;
        }
        image = &host;
    }
    uint32_t scratch = pmm_alloc();
    if (!scratch) { if (host.close) host.close(host.cookie); return -ENOMEM; }
    struct w32_image *im = P2V(scratch);
    _Static_assert(sizeof(*im) <= PAGE_SIZE, "PE metadata scratch");
    int err = w32_pe_validate(image, im);
    if (err) { klog("[win32] load check=%s error=193", im->failure ? im->failure : "read");
        w32_refusal_queue(p,im->failure&&(!strncmp(im->failure,"machine-not-i386",17)||!strncmp(im->failure,"unsupported-subsystem",21)||!strncmp(im->failure,"optional-magic-not-pe32",23)||!strncmp(im->failure,"unsupported-runtime",20))?W32_REFUSE_RUNTIME:W32_REFUSE_IMAGE,p->name,193);goto done; }
    /* fx-autorun: a DLL started as a program gets the same "not a valid
     * Win32 application" dialog as any other image refusal, so a refused
     * spawn (-ENOEXEC) is always reported to the user in words. */
    if (im->flags & 0x2000) { klog("[win32] load check=expected-executable error=193");w32_refusal_queue(p,W32_REFUSE_IMAGE,p->name,193);err = -ENOEXEC; goto done; }
    p->personality = PROC_WIN32; p->memory->win32 = true;
    err = w32_process_init(p);
    if (err) goto done;
    if (win16) {
        const char *check = 0;
        err = w32_win16_host_prepare(p, &check);
        /* fx-win16beta: the group table (16 groups) or the arena reservation
         * is exhausted: CreateProcess fails with 8 and the user reads Windows'
         * "not enough memory" message (Windows 3.1 WinExec answers 0, out of
         * memory, in the same case), instead of a silent failure. Review r1
         * F8: any other failure (-EINVAL "win16-host-record", an internal
         * state error) is no memory shortage: CreateProcess fails with 31
         * (ERROR_GEN_FAILURE, -EIO through w32_status) and the user reads
         * that the program's 16-bit environment could not be created. */
        if (err) {
            uint32_t code = w32_win16_prepare_error(err);
            klog("[win32] load pid=%u check=%s error=%u", p->pid, check, code);
            w32_refusal_queue(p,W32_REFUSE_WIN16,p->name,code);
            err = code == 8u ? -ENOMEM : -EIO; goto done;
        }
    }
    p->w32->gui = im->subsystem == 2;
    err=w32_diagnostic_image(p,im->timestamp,im->bytes);if(err)goto done;
    p->w32_image = im->base; p->w32_stack_reserve = im->stack_reserve; p->w32_stack_commit = im->stack_commit;
    /* fx-dllcache2: an EXE served by the image cache (its open read and
     * hashed it at most once) maps its seed view from the cached section;
     * any other image is hashed and seeded from its snapshot as before. */
    bool cached = w32_image_cache_file && w32_image_cache_file(image);
    err = cached ? w32_image_cache_exec_map(p, image, im) : w32_image_map(p, image, im, false);
    if (err) {klog("[win32] load check=image-address-range error=193");goto done;}
    const struct ciuki_file_ops *ops = proc_get_file_ops();
    struct ciuki_file loader = {0};
    /* fx-dllcache: a cached ntdll version is mapped without reading or
     * hashing it (authorized as this process all the same); -ENOSYS: not
     * cacheable here, the snapshot path. opened: the image was found (a
     * later error is the image's, reported as below). */
    bool opened = false;
    err = w32_image_cache_builtin ? w32_image_cache_builtin(p, "/System/Win32/ntdll.dll", im, &opened) : -ENOSYS;
    if (err == -ENOSYS) {
        /* sec-k03: the builtin loader is read as the process it will run in. */
        err = !ops ? -ENOENT : file_image_open_as ? file_image_open_as(p->cwd, p->subject, "/System/Win32/ntdll.dll", false, &loader) :
            ops->open(p->cwd, "/System/Win32/ntdll.dll", &loader);
        opened = !err;
        if (!err) err = w32_pe_validate(&loader, im);
        if (!err && !(im->flags & 0x2000)) err = -ENOEXEC;
        if (!err) err = w32_image_map(p, &loader, im, true);
    }
    if (!opened) { klog("[win32] load pid=%u check=missing-dll error=126",p->pid);w32_refusal_queue(p,W32_REFUSE_MISSING_DLL,"ntdll.dll",126); goto done; }
    uint32_t entry = 0;
    if(!err)err=w32_bootstrap_entry(p,im,&entry);
    if(err)klog("[win32] load pid=%u check=builtin-entry error=193",p->pid);
    if (loader.close) loader.close(loader.cookie);
    if (err) goto done;
    err = w32_map_system(p->memory, PAGE_SIZE, 0, &p->w32_peb);
    uint32_t parameters = 0;
    if (!err) err = w32_map_system(p->memory, PAGE_ALIGN_UP(s->used + CIUKI_PATH_MAX + 64), 0, &parameters);
    if (err) goto done;
    struct ciuki_w32_parameters_v2 extended = { .core = { .version = 2, .size = sizeof(extended) }, .desktop_endpoint=UINT32_MAX, .w32srv_endpoint=UINT32_MAX };
    struct ciuki_w32_parameters *params = &extended.core;
    uint32_t at = parameters + sizeof(extended), bytes;
    params->image_path = at;
    err = copy_string(p->memory, at, s, s->argv[0], &bytes); at += bytes;
    params->command_line = at;
    if (!err && s->argc == 2) err = copy_string(p->memory, at, s, s->argv[1], &bytes);
    else { bytes = 1; } /* zero backing supplies the empty command line */
    at += bytes;
    params->environment = at;
    for (unsigned i = 0; !err && i < s->envc; i++) {
        err = copy_string(p->memory, at, s, s->envp[i], &bytes); at += bytes;
    }
    at += s->envc ? 1 : 2; /* double NUL */
    params->directory = at;
    /* Cwd is retained by the native spawn transaction. */
    char *path = P2V(scratch); /* image metadata no longer needed */
    if (!err && p->cwd) {
        struct px_node *cwd = p->cwd;
        vfs_lock(cwd->space->vfs,0);
        err = px_getcwd_locked(cwd, path);
        vfs_unlock(cwd->space->vfs);
    }
    else { path[0] = '/'; path[1] = 0; }
    if (!err) err = ua_write(p->memory, at, path, (uint32_t)strlen(path) + 1);
    uint32_t endpoints[2];
    if(!err)err=w32_services_attach(p,endpoints);
    if(!err){extended.desktop_endpoint=endpoints[0];extended.w32srv_endpoint=endpoints[1];}
    /* fx-is5win16b: the retained one-shot source is the image this spawn
     * validated and mapped as the main module. ntdll's CiukiProcessStart
     * loads the image path as its EXE through W32_LDR_OPEN and binds the
     * returned bytes to the seed view; for a Win16 host that is the host
     * PE, never the NE (whose bytes failed the PE check with error 193:
     * no Win16 program had ever started on the real kernel). The image
     * path stays the NE's, so the host finds its program in ImagePathName
     * and reads it through an ordinary, authorized W32_LDR_OPEN. */
    /* fx-dllcache2: a cached EXE is retained as its cache entry (the same
     * bytes, never copied); imagecache.c states the unchanged semantics. */
    if(!err)err=cached?w32_image_cache_exec_retain(p,image):w32_loader_snapshot(p,image,&p->w32_source);
    if(!err)p->w32_source_bytes=cached?0:image->bytes;
    if(!err){
        unsigned n=0;
        do{err=ua_read(p->memory,p->w32_source_name+n,params->image_path+n,1);if(err)break;}
        while(p->w32_source_name[n++] && n<sizeof(p->w32_source_name));
        if(!err && p->w32_source_name[n-1])err=-ENAMETOOLONG;
    }
    if (!err) err = ua_write(p->memory, parameters, &extended, sizeof(extended));
    if (!err) err = ua_write(p->memory, p->w32_peb + 8, &p->w32_image, 4);
    if (!err) err = ua_write(p->memory, p->w32_peb + 0x10, &parameters, 4);
    /* XP x86 uses the remainder of the PEB page for the initial vector.
     * The RTL publishes the count once the first heap exists. */
    uint32_t heaps[2] = {(PAGE_SIZE - 0x210) / 4, p->w32_peb + 0x210};
    if (!err) err = ua_write(p->memory, p->w32_peb + 0x8c, heaps, sizeof(heaps));
    uint32_t version[4] = {4, 10, 2222, 1};
    if (!err) err = ua_write(p->memory, p->w32_peb + 0xa4, version, sizeof(version));
    if(!err)err=w32_shared_map(p);
    if(!err && w32_status_map)err=w32_status_map(p);   /* fx-q3msg: queue status page */
    struct proc_thread *t = 0;
    if (!err) err = proc_thread_prepare(p, entry, p->w32_peb, 0, 0, 0, mask, true, &t);
    if (!err) {
        uint32_t top = t->stack_base + t->stack_bytes - 8;
        uint32_t frame[2] = {0, p->w32_peb};
        err = ua_write(p->memory, top, frame, sizeof(frame));
        if (!err) task_native_frame(t->task, top);
    }
done:
    if (!err && p->w32) {
        p->w32->launch_feedback_until = w32_now() + 5000;
        /* fx-w32first2: a program started by the user (from the session's
         * desktop, by the foreground program or one still starting, or by a
         * program the desktop started less than the bound ago: Control
         * Panel's applet launcher before its own window has the focus) runs
         * at the foreground base until its first frame or input idle. */
        struct process *creator = proc_find(p->ppid);
        uint32_t desktop = supervisor_desktop_pid();
        bool user_started = creator && desktop && (creator->pid == desktop ||
            (creator->ppid == desktop && g_ticks - creator->start_tick < TASK_START_BOOST_MAX));
        if (task_start_boost && creator && (user_started || task_process_foreground(creator)))
            task_start_boost(p, p->w32->launch_feedback_until);
    }
    if (host.close) host.close(host.cookie);
    pmm_free(scratch);
    return err;
}
