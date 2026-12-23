/* Additive f5-04 transport and kernel object interfaces.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_W32_OBJECTS_H
#define CIUKI_W32_OBJECTS_H
#include <ciuki/w32_transport.h>
#include <ciuki/arch.h>
#include <ciuki/w32_win16.h>
#include <ciuki/win32.h>
#include <ciuki/ledger.h>
#include <ciuki/w32_diagnostics.h>
#include <ciuki/cost_probe.h>
#include <ciuki/kheap_limits.h>
struct w32_diagnostic_state;
struct w32_object;
struct w32_process;
struct w32_thread;
struct w32_wait;
struct w32_view;
struct px_node;
struct file_description;
/* Private, interval accounting of one Win32 file object and caller PID.
 * Protected by the description's namespace lock; never part of the ABI. */
struct w32_file_profile {
    uint32_t pid, sequence, first_ms, last_ms;
    uint32_t reads, seeks, errors, wall_ms, max_ms;
    uint32_t kernel_ms, blocked_ms;
    uint64_t bytes, requested, seek_bytes, high_position;
    uint64_t hits, chain_steps, fat_reads, wait_us;
    /* fx-gtatexconv: where the interval's reads landed ([win32]
     * file-load-pattern): the last two distinct (offset, size) pairs read,
     * most recent first, with their reads in this interval. The pairs
     * survive the interval's reset, their counts do not. 32 bytes: the
     * object stays in the kernel heap's 256-byte class ("object heap
     * class" below). */
    uint64_t pair_offset[2];
    uint32_t pair_bytes[2], pair_reads[2];
};
/* Private cumulative file-service work across all threads and handles.
 * IRQ exclusion protects updates/snapshots; no allocation or VFS traversal. */
struct w32_file_totals {
    uint64_t calls, opens, reads, seeks, errors;
    uint64_t bytes, requested, seek_bytes, wall_us, kernel_ms, blocked_ms;
    uint64_t hits, chain_steps, fat_reads, lookups, barriers, wait_us;
    uint64_t reported_calls;
    uint64_t idle_reported_calls;
    uint32_t first_ms, last_ms, report_ms, sequence, in_flight;
};
struct w32_account {
    uint32_t objects, handles, sections, views, pages, cow_credits, messages, apcs, endpoints;
    uint32_t metadata_bytes, private_bytes;
};
#define W32_CREATE_SLOTS 16u /* fx-gtatexconv round 2: distinct paths per process with a file-create record */
struct w32_handle_entry {
    struct w32_object *object;
    uint32_t access;
    bool inherit;
};
/* Inclusive task CPU. Reserved classes survive a full syscall table. */
enum w32_cpu_class {
    W32_CPU_DB, W32_CPU_BP, W32_CPU_UD, W32_CPU_GP, W32_CPU_PF, W32_CPU_SEH,
    W32_CPU_DR_READ, W32_CPU_DR_WRITE, W32_CPU_GET_DR, W32_CPU_SET_DR,
    W32_CPU_GET, W32_CPU_SET, W32_CPU_PROTECT, W32_CPU_QUERY, W32_CPU_OTHER,
    W32_CPU_CLASSES
};
struct w32_cpu_cost { uint64_t cycles; uint32_t count; };
struct w32_cpu_window {
    uint32_t start, used;
    bool active;
    struct w32_cpu_cost fixed[W32_CPU_CLASSES];
    struct w32_cpu_call_cost {
        uint64_t cycles;
        uint32_t count;
        uint16_t op, action;
    } calls[32];
};
void w32_cpu_event(struct proc_thread *, enum w32_cpu_class, uint64_t);
void w32_cpu_call(struct proc_thread *, uint32_t, uint32_t);
void w32_cpu_poll(void);
struct w32_process {
    bool desktop_ready;
    char native_image[260]; /* resolved executable, assigned before publication */
    struct w32_process *next;
    struct process *owner;
    struct w32_handle_entry *chunks[64];
    struct w32_object *identity;
    struct w32_view *views;
    struct px_node *drive_cwd[26];
    uint32_t handles, private_bytes, apc_dispatcher;
    uint32_t endpoint[2], service, diagnostic_count, priority_class;
    uint32_t error_mode; /* fx-peimage round 2: SetErrorMode (W32_S_ERROR_MODE) */
    uint32_t peak_handles, peak_threads, exit_reason;
    struct w32_diagnostic_state *diagnostics;
    /* fx-safedisc round 5 (lead decision): the process's configured shim set
     * (W32_DIAG_CONFIGURE, set once before the program's code runs) holds
     * secdrv@1, so files.c stores the SafeDisc 2 title's own secdrv.sys. */
    bool secdrv;
    /* fx-safedisc round 6: created by a secdrv@1 or traced process (the
     * SafeDisc cleanup child): its "[win32] protect" records are logged. */
    bool protect_trace;
    /* fx-safedisc round 7: the version shim answers Windows NT 4.0, 2000 or
     * XP (W32_DIAG_CONFIGURE): int 2Dh/2Eh behave as NT's gates. */
    bool nt_version;
    bool closing, gui, input_idle;
    /* fx-q3msg: the queue status page at CIUKI_W32_QUEUE_STATUS (its
     * section, retained until w32_process_cleanup, and its frame; the frame
     * is cleared with interrupts off before the section is released). */
    struct w32_object *status;
    uint32_t status_frame;
    bool service_pending; /* accepted client retired: server must drain its hangup */
    uint64_t launch_feedback_until; /* monotonic ms; zero after presentation/idle */
    /* fx-w32first2: the loader's work until the start ended (first frame,
     * first input idle or the AppStarting bound): W32_LDR_OPEN snapshots
     * (file bytes read and copied) and W32_LDR_IMAGE maps (hash, section
     * lookup or seed, view), in kernel cycles; one "[win32] loader" record. */
    uint32_t ldr_opens, ldr_images, ldr_open_kib;
    uint64_t ldr_open_cycles, ldr_image_cycles;
    /* fx-dllcache: W32_LDR_HEADERS served by the image cache (hits) or
     * after reading the file once (misses, miss_kib), their time, and the
     * images mapped from it (cached_images, relocated: a variant at a
     * non-preferred base). pending: entries whose headers the process
     * holds, until its W32_LDR_IMAGE|W32_LDR_CACHED (imagecache.c). */
    uint32_t ldr_hits, ldr_misses, ldr_miss_kib, ldr_cached_images, ldr_relocated;
    uint64_t ldr_headers_cycles;
    struct w32_image_pending { void *entry; uint32_t address, bytes; } ldr_pending[4];
    uint32_t ldr_pending_next;
    /* fx-dllcache2: the spawn's cached EXE, retained instead of a copy of
     * the file until ntdll binds it (W32_LDR_HEADERS of the image path). */
    void *ldr_source;
    bool start_reported;
    struct vfs_table *find_table; /* one idle Win32 directory search table */
    struct w32_file_totals file_totals;
    /* fx-gtatexconv round 2: the "[win32] file-create" records (files.c) of
     * the files the program created or truncated in its own folder: the
     * path hashes and create counts of up to W32_CREATE_SLOTS distinct
     * paths, then one file-create-limit record. */
    uint32_t create_keys[W32_CREATE_SLOTS], create_counts[W32_CREATE_SLOTS];
    uint32_t create_paths;
    bool create_limited;
    /* f5-19b P6: group ledger reference (members only), the host record (the
     * group's Win16 host only) and the attached flag (a PE child the host
     * spawned with W32_SPAWN_WIN16_ATTACH: it dies with an abnormal host end). */
    struct w16_group *w16_group;
    struct w16_host *w16_host;
    bool w16_attached;
    struct w32_cpu_window cpu;
    /* fx-w32files item 5 (ntfsreparse review F8): the text of a current
     * directory entered through a junction or symbolic link, per logical
     * drive, as Windows keeps the current directory as text
     * (RTL_USER_PROCESS_PARAMETERS CurrentDirectory.DosPath). A record is
     * valid while its node (retained with cwd_retain) is still that drive's
     * directory: p->cwd for cwd_drive, drive_cwd[d] for any other drive.
     * Released by w32_process_cleanup. */
    struct w32_cwd_text *cwd_text[26];
    uint8_t cwd_drive;
};
/* fx-w32files item 5: text is the native form of the logical path ("/a/b"
 * on C:, "/mnt/E/a/b" on another drive), what px_getcwd_locked gives for a
 * folder reached without a link. */
struct w32_cwd_text {
    struct px_node *node;
    char text[CIUKI_PATH_MAX];
};
/* f5-19b P1: one LDT per Win16 host, 16-bit descriptors only. */
struct w16_host {
    uint64_t *ldt;              /* capacity entries, kernel memory charged to the host */
    uint8_t *allocated;         /* one byte per entry: 1 allocated */
    uint32_t capacity, generation, allocated_count;
    struct w16_dos_session *dos;
};
uint32_t w32_win16_dos_call(struct proc_thread *,struct ciuki_w32_win16_dos_args *);
void w32_win16_dos_cleanup(struct process *);
/* f5-19b P6: kernel-private group ledger entry. */
struct w16_group {
    uint32_t id, generation, host_pid, members, attached;
    bool dying, used;
};

struct vfs;
struct vfs_watch;
struct w32_apc_node {
    struct w32_apc_node *next;
    uint32_t routine, argument, low, high;
};
struct w32_thread {
    struct w32_object *identity, *queue;
    struct w32_apc_node *head, *tail;
    struct ciuki_w32_context *context, *apc_context;
    struct trap_frame *frame;
    uint32_t suspend, apcs;
    bool safe, ending, terminate_requested;
    bool session_pending;
    bool font_pending;
    bool shell_pending;
    uint32_t status_slot; /* fx-q3msg: queue status record + 1, 0: none */
    uint32_t terminate_code;
    int32_t relative_priority;
    /* fx-q3kernel: the file-cost-window's breakdown (w32_file_call): kernel
     * cycles per cost phase, calls per action (index W32_F_*, 0 = other),
     * and the PMM and lock work of the window's calls. */
    uint64_t file_cycles[COST_PHASES];
    uint16_t file_actions[24];
    uint32_t file_pmm_runs, file_pmm_words, file_locks, file_donations, file_scopes;
    /* fx-q3load: the window's ReadFile/SetFilePointer calls served by the
     * cached path, and those it handed to the complete path. */
    uint32_t file_cached, file_handed;
};
struct w32_object {
    struct w32_object *next;
    struct w32_object *prev; /* O(1) unlink during bounded exit sweeps */
    struct w32_object *thread_next, *thread_prev; /* mutex/timer lifecycle list */
    uint32_t refs, type, id, exit_code;
    uint32_t section_limit, section_protect;
    uint32_t security_uid, security_session;
    uint16_t *name;
    bool manual, signalled, abandoned;
    union {
        /* Process identity outlives the process's address space and reap. */
        struct {
            uint32_t parent, peb;
            int32_t priority;
            struct ciuki_w32_process_info *info;
        } process;
        struct {
            /* Identity and isolation survive task/process reap. */
            struct ciuki_credential creator;
            bool debug_hidden; /* ThreadHideFromDebugger */
        } thread;
        struct {
            uint32_t owner, recursion;
        } mutex;
        struct {
            uint32_t count, maximum;
        } semaphore;
        struct {
            uint64_t due;
            uint32_t period, tid, routine, argument;
            bool armed;
        } timer;
        struct {
            void *head, *tail;
            uint32_t count, bits, tid, classes[8], changed, synthetic, quit_code;
            bool quit;
        } queue;
        struct {
            struct file_description *description;
            uint32_t access, share;
            /* fx-gtatexconv round 2: opened with FILE_FLAG_OVERLAPPED (NT's
             * file object without FO_SYNCHRONOUS_IO): a positioned read or
             * write leaves the file pointer alone. A synchronous object's
             * positioned I/O moves it to offset + bytes (files.c). */
            bool overlapped;
            uint32_t comm_timeouts[5], comm_mask, comm_outputs;
            struct w32_file_profile profile;
        } file;
        struct ciuki_credential token;
        struct { struct vfs *vfs; struct vfs_watch *watch; } change; /* W32_OBJ_CHANGE */
        void *section;
    } u;
};
_Static_assert(sizeof(struct w32_object) <= 512, "object budget");
#if defined(__i386__)
/* fx-gtatexconv: every object is one kernel heap block; on the target it
 * stays in the 256-byte class with its header (204 bytes before the
 * file-load pattern, 236 with it, 240 with round 2's overlapped flag). A
 * larger object doubles the block. */
_Static_assert(sizeof(struct w32_object) + KHEAP_HEADER_BYTES <= 256, "object heap class");
#endif
void *w32_alloc(uint32_t bytes);
void w32_free(void *p, uint32_t bytes);
void w32_snapshot(struct w32_account *out);
extern struct w32_account w32_accounts;
extern struct w32_object *w32_objects;
extern struct kwait w32_changed;
uint64_t w32_now(void);
uint64_t w32_system_time(void);
void w32_changed_wake(void);
void w32_fonts_changed(void);
struct process *w32_process_for_memory(struct uaddr *u);
int w32_shared_map(struct process *p);
/* Physical frame of the page every Win32 process maps at CIUKI_W32_SHARED;
 * 0 while no process maps it (sections.c). Published by w32_shared_publish. */
extern uint32_t w32_shared_frame;
void w32_shared_publish(void);
/* fx-safedisc round 6: Windows XP's KUSER_SHARED_DATA fields of the shared
 * page (abi.h struct ciuki_w32_kuser): the fixed ones when the page is mapped,
 * TimeZoneBias outside the PIT interrupt, and the millisecond count of a
 * tick (GetTickCount's value) that TickCountLow and TickCount carry. */
void w32_shared_init(void *base);
void w32_shared_zone(void);
uint64_t w32_shared_ms(uint64_t ticks);
int w32_process_init(struct process *p);
int w32_thread_objects_init(struct proc_thread *t);
void w32_process_cleanup(struct process *p);
void w32_file_load_poll(void); /* changed totals at busy/idle boundaries */
void w32_file_load_exit(struct process *p); /* final snapshot before state retirement */
void w32_thread_objects_cleanup(struct proc_thread *t);
void w32_thread_died(struct proc_thread *t);
void w32_thread_terminated(struct proc_thread *t, uint32_t code); /* fx-exitq3b: signalled, still draining a kernel call */
bool w32_thread_signalled(const struct proc_thread *t);
uint32_t w32_changed_generation(void);      /* bumped by every w32_changed_wake */
/* fx-w32wake: targeted wakes of watched service-link ends (channel.c
 * channel_w32_changed -> w32_endpoint_changed, service.c). */
void w32_service_wake(void);                /* registered servers' W32_SVC_WAIT, through their predicate */
void w32_wait_endpoint(struct process *p);  /* p's desktop endpoint: its W32_WAIT_SERVICES waits and status page */
void w32_endpoint_changed(void *watch, unsigned kind);
void w32_unpark(struct proc_thread *t);     /* resume of a thread parked at user return */
void w32_services_desktop_died(uint32_t desktop_pid); /* retire the dead desktop's window server */
void w32_process_died(struct process *p);
void w32_process_metadata(struct process *p, struct ciuki_w32_process_info *info);
/* fx-vcachefix: signals the process object once its teardown released
 * every handle, view, descriptor, current directory and the address space. */
void w32_process_ended(struct process *p);
/* fx-w32first2: the program's start ended (first frame, first input idle,
 * LAUNCH_IDLE): AppStarting feedback off, start boost off, loader record. */
void w32_start_finished(struct process *p);
/* fx-dllcache: the Win32 image cache (imagecache.c). headers: W32_LDR_HEADERS
 * for a native path; image: W32_LDR_IMAGE|W32_LDR_CACHED; builtin: the
 * personality's ntdll seed view; trim: the reclaim worker under pressure
 * (pages released). Negative -ENOSYS: not cacheable, use W32_LDR_OPEN. */
int w32_image_cache_headers(struct process *p, const char *native, uint32_t *address, uint32_t *bytes,
                            uint32_t *file_bytes);
/* fx-commitwait: *failure names the step that failed (static string):
 * "commit", "copy", "map", "relocate", "relocation-base-collision" (only a
 * base that is taken), "image", "address", and (round 2) "process" or
 * "source" for the early refusals; untouched on success. *relocated reports
 * a view with completed fixups, including a reused variant. */
int w32_image_cache_image(struct process *p, uint32_t source, uint32_t bytes, uint32_t *address, uint32_t flags,
                          bool *relocated, const char **failure);
int w32_image_cache_builtin(struct process *p, const char *native, struct w32_image *im, bool *opened);
void w32_image_cache_process_exit(struct process *p);
/* fx-dllcache2: the EXE from the same cache (imagecache.c). exec_open: a
 * spawn's image open (-ENOSYS: not cacheable here, open the snapshot); the
 * file it returns may be a cached one (w32_image_cache_file: only the PE
 * headers are readable), which w32_spawn maps (exec_map) and retains as the
 * process's source (exec_retain); source_*: that retained entry for
 * W32_LDR_HEADERS / W32_LDR_OPEN of the image path and W32_COMPAT action 1. */
struct security_subject;
int w32_image_cache_exec_open(struct px_node *cwd, const struct security_subject *subject, const char *native,
                              struct ciuki_file *out);
bool w32_image_cache_file(const struct ciuki_file *f);
int w32_image_cache_exec_map(struct process *p, const struct ciuki_file *f, const struct w32_image *im);
int w32_image_cache_exec_retain(struct process *p, const struct ciuki_file *f);
bool w32_image_cache_source_held(const struct process *p);
int w32_image_cache_source_headers(struct process *p, uint32_t *address, uint32_t *bytes, uint32_t *file_bytes);
int w32_image_cache_source_open(struct process *p, const char *native, struct ciuki_file *out);
int w32_image_cache_source_identity(struct process *p, char hex[65], uint32_t *timestamp, uint32_t *image_size,
                                    uint32_t *file_size);
/* fx-peimage round 2: W32_COMPAT action 3. The Windows compatibility
 * attributes of a PE (headers and version resource only) read through
 * `read` over an image (offsets are RVAs) or a file snapshot; -EIO on a read
 * error, -ENOEXEC for no PE32. The retained entry's, not consumed. */
int w32_compat_attributes(int (*read)(void *, uint32_t, void *, uint32_t), void *cookie, uint32_t bytes, bool image,
                          uint32_t file_size, struct ciuki_w32_compat_attributes *out);
int w32_image_cache_source_attributes(struct process *p, struct ciuki_w32_compat_attributes *out);
/* fx-peimage round 2 (diagnostics.c): the "insert the disk" prompt for t's
 * process (w32_diagnostics.h W32_REPORT_HARD_ERROR); waits for the desktop's
 * answer: W32_HARD_ERROR_RETRY or W32_HARD_ERROR_CANCEL (also without a
 * desktop or under SEM_FAILCRITICALERRORS). */
uint32_t w32_hard_error(struct proc_thread *t, uint32_t status, unsigned drive, uint32_t serial, bool serial_known,
                        const char *label);
/* fx-peimage round 2 (sections.c): a page of the paged image view at va could
 * not be read because its medium is gone: prompt for the disk until it is
 * back (0: read the page again) or the user cancels (-ENXIO). */
int w32_paged_media_prompt(struct proc_thread *t, uint32_t va);
/* fx-dllcache2: W32_LOADER's open for a spawn (CreateProcess, the DOS agent):
 * w32_loader_open through the image cache (loader.c). */
int w32_loader_exec_open(struct process *p, const char *name, struct ciuki_file *out);
uint32_t w32_image_cache_trim(void);
uint32_t w32_image_cache_flush(void);
struct w32_object *w32_object_new(uint32_t type);
void w32_retain(struct w32_object *o);
void w32_release(struct w32_object *o);
struct w32_object *w32_lookup(struct proc_thread *t, uint32_t handle, uint32_t type);
bool w32_handle_access(struct proc_thread *, uint32_t handle, uint32_t rights);
uint32_t w32_handle_install(
    struct process *p, struct w32_object *o, uint32_t access, bool inherit, uint32_t *handle);
uint32_t w32_handle_close(struct process *p, uint32_t handle);
uint32_t w32_handles_inherit(struct process *child, const struct process *parent);
uint32_t w32_named_create(struct process *p, uint32_t type, const uint16_t *name, uint32_t access,
    bool inherit, struct w32_object **object, uint32_t *handle, bool *existing);
uint32_t w32_object_call(struct proc_thread *t, struct ciuki_w32_object_args *a);
uint32_t w32_wait_call(struct proc_thread *t, struct ciuki_w32_wait_args *a);
uint32_t w32_wait_try(
    struct proc_thread *t, const uint32_t *handles, unsigned count, bool all, uint32_t mask);
void w32_wait_pump(void);
uint32_t w32_apc_queue(
    struct proc_thread *t, uint32_t routine, uint32_t argument, uint32_t low, uint32_t high);
uint32_t w32_apc_call(
    struct proc_thread *t, struct ciuki_w32_apc_args *a, struct trap_frame *tf, bool *replaced);
bool w32_apc_deliver(struct proc_thread *t, struct trap_frame *tf);
uint32_t w32_context_call(struct proc_thread *t, struct ciuki_w32_context_args *a);
void w32_user_return(struct proc_thread *t, struct trap_frame *tf);
void w32_timer_poll(void);
void w32_timer_changed(void); /* fx-syswait: a waitable timer was armed; waiters recompute their deadline */
bool w32_service_ready(struct proc_thread *, bool desktop);
uint32_t w32_message_call(struct proc_thread *t, struct ciuki_w32_message_args *a);
/* fx-q3msg: queue status page (sections.c maps it, message.c writes it). */
int w32_status_map(struct process *p);
void w32_status_unmap(struct process *p);
void w32_status_thread(struct proc_thread *t);   /* the thread's queue record */
void w32_status_threads(void);                   /* every record (rare latch changes) */
void w32_status_process(struct process *p);      /* desktop, lease and idle flags */
void w32_status_refresh(void);                   /* flags of every process (w32_changed_wake) */
void w32_status_forget(struct proc_thread *t);   /* thread cleanup */
bool w32_status_desktop(struct process *p);      /* service.c: desktop channel needs a read */
void w32_messages_thread_died(struct proc_thread *t);
void w32_queue_destroy(struct w32_object *o);
uint32_t w32_queue_bits(struct proc_thread *t);
uint32_t w32_queue_changed(struct proc_thread *t);
uint32_t w32_section_call(struct proc_thread *t, struct ciuki_w32_section_args *a);
uint32_t w32_view_call(struct proc_thread *t, struct ciuki_w32_view_args *a);
void w32_section_destroy(struct w32_object *o);
void w32_views_cleanup(struct process *p);
int w32_view_access(struct uaddr *u, uint32_t va, bool write);
/* fx-safedisc round 8: private copy of a COW view page for ua_pin_private. */
int w32_view_private(struct uaddr *u, uint32_t va);
bool w32_view_contains(struct uaddr *u, uint32_t va);
/* fx-peimage: va lies in a view of a demand-paged image section, whose
 * page-in failures raise STATUS_IN_PAGE_ERROR (exception.c). */
bool w32_view_paged(struct uaddr *u, uint32_t va);
uint32_t w32_view_protect(struct uaddr *u, struct ciuki_w32_vm *a);
int w32_image_section_map(struct process *, const struct ciuki_file *, const struct w32_image *, bool);
int ua_w32_bind(struct uaddr *u, uint32_t va, uint32_t phys, uint32_t prot, bool shared);
/* fx-peimage: the shared section frame phys bound at va by ua_w32_bind.
 * revoke=false: 1 when it is bound there and was referenced since the last
 * probe (the accessed bit, cleared now), -EBUSY when va is pinned, else 0.
 * revoke=true: the translation is removed (a discarded clean image page).
 * Never yields; private copy-on-write pages are never touched. */
int ua_w32_shared_frame(struct uaddr *u, uint32_t va, uint32_t phys, bool revoke);
int w32_file_sync(struct px_node *node);
void w32_file_changed(struct px_node *node, uint64_t off, const void *buffer, uint32_t bytes);
uint32_t w32_service_call(struct proc_thread *t, struct ciuki_w32_service_args *a);
bool w32_service_desktop_client(struct process *, uint32_t pid);
uint32_t w32_native_desktop(struct process *child);
void w32_service_delegate(struct process *parent, struct process *child, const char *path);
int w32_services_attach(struct process *p, uint32_t endpoints[2]);
void w32_services_cleanup(struct process *p);
int channel_connect(struct process *client, struct process *server, int32_t fds[2]);
uint32_t w32_compat_call(struct proc_thread *, struct ciuki_w32_compat_args *);
uint32_t w32_report_call(struct proc_thread *, struct ciuki_w32_report_args *);
void w32_diagnostic_record(struct proc_thread *, struct ciuki_w32_diagnostic *);
/* fx-safedisc round 6: "[win32] protect" records (diagnostics.c). */
bool w32_protect_traced(const struct process *);
void w32_trace_trap(struct proc_thread *,const struct ciuki_w32_exception *,const struct ciuki_w32_context *);
void w32_protect_note(struct proc_thread *, bool fault, const char *site, const char *detail);
void w32_protect_file(struct proc_thread *,uint32_t handle,uint32_t action,uint32_t drive,uint64_t file,
                      uint64_t offset,uint32_t requested,uint32_t bytes,uint32_t error,uint32_t duration);
void w32_protect_fault(struct proc_thread *, uint32_t vector, uint32_t error, uint32_t code, uint32_t address);
void w32_protect_spawn(struct proc_thread *, uint32_t flags, uint32_t error, uint32_t child);
void w32_diagnostic_exit(struct process *);
void w32_diagnostic_cleanup(struct process *);
void w32_crash_capture(struct proc_thread *, const struct ciuki_w32_context *, uint32_t, const char *, uint32_t);
bool w32_io_emulate(struct proc_thread *, struct trap_frame *, const uint8_t *, unsigned);
uint32_t w32_initial_cw(struct process *);
void w32_log(const char *, ...);
void w32_refusal_queue(struct process *, uint32_t, const char *, uint32_t);
int w32_diagnostic_image(struct process *,uint32_t,uint32_t);
/* f5-19b (win16.c): the Win16 host's LDT and RUN operations, the trap and
 * resume rules, the scheduler's LDT choice, launch classification and the
 * group ledger (win16-subsystem-contract.md P1, P6). */
struct ciuki_file;
uint32_t w32_ldt_call(struct proc_thread *, struct ciuki_w32_ldt_args *);
uint32_t w32_win16_call(struct proc_thread *, struct ciuki_w32_win16_args *, struct trap_frame *, bool *replaced);
bool w32_win16_trap(struct trap_frame *, uint32_t cr2); /* ring-3 trap of a thread in RUN or with an LDT CS */
void w32_win16_resume(struct trap_frame *);    /* frame re-check before every return to a 16-bit frame */
void w32_win16_thread_created(struct proc_thread *); /* task.w16_host for a new host thread */
const void *w32_win16_ldt(const struct task *, unsigned *entries); /* scheduler hook (dosvm_task_switch) */
bool w32_win16_thread_limit(const struct process *); /* true: no more threads for this host */
void w32_win16_process_init(struct process *);    /* membership from the spawner (P6) */
void w32_win16_process_cleanup(struct process *); /* ledger and LDT teardown */
/* Eight dwords at SS:SP of a Win16 host's 16-bit stack (LDT translated). */
void w32_win16_stack_words(struct process *p, uint16_t ss, uint32_t sp, uint32_t stack[8], uint32_t *valid);
void w32_win16_crash_report(struct proc_thread *t, const void *record, uint32_t bytes, uint32_t code, uint32_t ip,
                            uint32_t address, const uint32_t registers[9], const uint32_t stack[8], uint32_t valid);
bool w32_win16_attach(struct process *child, struct process *parent); /* host-private spawn flag */
enum w32_win16_class { W32_W16_CLASS_PE = 1, W32_W16_CLASS_NE_WINDOWS, W32_W16_CLASS_REFUSED };
int w32_win16_classify(const struct ciuki_file *, const char **rule);
int w32_win16_host_prepare(struct process *, const char **check); /* group, host record, arena */
uint32_t w32_win16_prepare_error(int err); /* review r1 F8: 8 for exhaustion, else 31 */
bool w32_win16_member(const struct process *);
bool w32_win16_host(const struct process *);
/* fx-w32files item 1: the access mask of CreateFile. Microsoft Learn "File
 * Security and Access Rights" and "File Access Rights Constants" give the
 * specific rights and FILE_GENERIC_READ (READ_CONTROL, FILE_READ_DATA,
 * FILE_READ_ATTRIBUTES, FILE_READ_EA, SYNCHRONIZE), FILE_GENERIC_WRITE
 * (READ_CONTROL, FILE_WRITE_DATA, FILE_WRITE_ATTRIBUTES, FILE_WRITE_EA,
 * FILE_APPEND_DATA, SYNCHRONIZE) and FILE_GENERIC_EXECUTE (READ_CONTROL,
 * FILE_READ_ATTRIBUTES, FILE_EXECUTE, SYNCHRONIZE); "Generic Access Rights":
 * "Each type of securable object maps these bits to a set of its standard
 * and object-specific access rights". Wine 10.0 server/file.c file_type
 * maps GENERIC_ALL to FILE_ALL_ACCESS, and advapi32/tests/security.c
 * test_file_security (run on Windows) shows the handles: GENERIC_ALL is
 * FILE_ALL_ACCESS, CreateFile with 0 is FILE_READ_ATTRIBUTES | SYNCHRONIZE
 * (kernelbase adds both) and its ReadFile fails ERROR_ACCESS_DENIED. A file
 * handle keeps the mapped specific rights; each call checks its own. */
#define W32_FILE_READ_DATA 0x0001u
#define W32_FILE_WRITE_DATA 0x0002u
#define W32_FILE_APPEND_DATA 0x0004u
#define W32_FILE_READ_EA 0x0008u
#define W32_FILE_WRITE_EA 0x0010u
#define W32_FILE_EXECUTE 0x0020u
#define W32_FILE_DELETE_CHILD 0x0040u
#define W32_FILE_READ_ATTRIBUTES 0x0080u
#define W32_FILE_WRITE_ATTRIBUTES 0x0100u
#define W32_DELETE 0x00010000u
#define W32_READ_CONTROL 0x00020000u
#define W32_WRITE_DAC 0x00040000u
#define W32_WRITE_OWNER 0x00080000u
#define W32_SYNCHRONIZE 0x00100000u
#define W32_ACCESS_SYSTEM_SECURITY 0x01000000u
#define W32_MAXIMUM_ALLOWED 0x02000000u
#define W32_GENERIC_ALL 0x10000000u
#define W32_GENERIC_EXECUTE 0x20000000u
#define W32_GENERIC_WRITE 0x40000000u
#define W32_GENERIC_READ 0x80000000u
#define W32_FILE_ALL_ACCESS 0x001f01ffu
#define W32_FILE_GENERIC_READ 0x00120089u
#define W32_FILE_GENERIC_WRITE 0x00120116u
#define W32_FILE_GENERIC_EXECUTE 0x001200a0u
/* Every bit a file request may carry; any other is ERROR_INVALID_PARAMETER,
 * as before (no file right defines it). */
#define W32_FILE_VALID_ACCESS (W32_FILE_ALL_ACCESS | W32_ACCESS_SYSTEM_SECURITY | W32_MAXIMUM_ALLOWED | \
                               W32_GENERIC_ALL | W32_GENERIC_EXECUTE | W32_GENERIC_WRITE | W32_GENERIC_READ)
/* The data classes the description enforces (O_ACCMODE) and the share
 * classes (Wine 10.0 server/fd.c check_sharing: read FILE_READ_DATA |
 * FILE_EXECUTE, write FILE_WRITE_DATA | FILE_APPEND_DATA, delete DELETE;
 * "if access mode is 0, sharing mode is ignored"). */
#define W32_CLASS_WRITE_DATA (W32_FILE_WRITE_DATA | W32_FILE_APPEND_DATA)
#define W32_CLASS_SHARE_READ (W32_FILE_READ_DATA | W32_FILE_EXECUTE)
/* Rights that change a volume: Microsoft fastfat/cdfs, cdprocs.h
 * CdIllegalFcbAccess refuses FILE_WRITE_ATTRIBUTES, FILE_WRITE_DATA,
 * FILE_WRITE_EA, FILE_ADD_FILE, FILE_ADD_SUBDIRECTORY, FILE_APPEND_DATA,
 * FILE_DELETE_CHILD, DELETE and WRITE_DAC with STATUS_ACCESS_DENIED on a
 * CD. The same set meets the write-protected FAT media (19), the protected
 * system folders and the driver refusal here. */
#define W32_CLASS_VOLUME_WRITE (W32_CLASS_WRITE_DATA | W32_FILE_WRITE_ATTRIBUTES | W32_FILE_WRITE_EA | \
                                W32_FILE_DELETE_CHILD | W32_DELETE | W32_WRITE_DAC)
/* Attribute and security changes without data: the description is granted
 * POLICY_META (PX_O_META), checked against the policy at open. */
#define W32_CLASS_META (W32_FILE_WRITE_ATTRIBUTES | W32_FILE_WRITE_EA | W32_WRITE_DAC | W32_WRITE_OWNER)
/* Rights that touch the data of a file: an EFS file without its key or a
 * reparse point opened as itself has none to give (attribute-only handle). */
#define W32_CLASS_DATA (W32_FILE_READ_DATA | W32_CLASS_WRITE_DATA | W32_FILE_EXECUTE)
static inline uint32_t w32_file_map_access(uint32_t access) {
  if (access & W32_GENERIC_READ) access |= W32_FILE_GENERIC_READ;
  if (access & W32_GENERIC_WRITE) access |= W32_FILE_GENERIC_WRITE;
  if (access & W32_GENERIC_EXECUTE) access |= W32_FILE_GENERIC_EXECUTE;
  if (access & W32_GENERIC_ALL) access |= W32_FILE_ALL_ACCESS;
  return access & ~(W32_GENERIC_READ | W32_GENERIC_WRITE | W32_GENERIC_EXECUTE | W32_GENERIC_ALL);
}
/* fx-w32user review: W32_S_HANDLES visibility of TARGET's rows to CALLER
 * (system.c): SYSTEM sees all, administrators all but SYSTEM, others their
 * own uid in their own logon session. */
bool w32_handles_visible(const struct process *caller, const struct process *target);
#endif
