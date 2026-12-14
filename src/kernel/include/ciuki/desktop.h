/* F2 desktop objects. Public constants/layouts live only in abi.h.
 * All object/queue mutations use the non-preemptible UP kernel boundary.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_DESKTOP_H
#define CIUKI_DESKTOP_H
#include <ciuki/process.h>
#include "ckm_export.h"   /* fx-kmod K2: CKM_EXPORT, any include path */
#include <ciuki/fbdev.h>
#include <ciuki/input.h>

struct surface;
struct channel;
enum desktop_kind { DESKTOP_SURFACE, DESKTOP_CHANNEL, DESKTOP_DISPLAY, DESKTOP_INPUT, DESKTOP_LISTEN };
struct desktop_description {
    struct proc_object object;
    enum desktop_kind kind;
    uint32_t references, flags, maximum, owner;
    void *display_fences;
    uint64_t display_sequence;
    union {
        struct surface *surface;
        struct { struct channel *channel; unsigned side; } endpoint;
        /* fx-acceptwake: a service's listening descriptor (no queue). */
        struct { uint32_t service; bool w32; } listen;
    } u;
    /* sec-k07: grant domain (trusted logon UI or one session's desktop). */
    bool grant_trusted;
    uint32_t grant_session;
    /* fx-picfreeze round 2: a surface description a display grant has
     * presented from (the desktop's output, a DOS window's direct surface);
     * its release from the session desktop's table is always recorded. */
    bool presented;
};
struct desktop_ledger { uint32_t descriptions, surfaces, pages, channels, messages, grants; };
extern struct desktop_ledger desktop_objects; /* internal object accounting */
void desktop_snapshot(struct desktop_ledger *out);
struct desktop_activity { uint64_t presents, input_events; };
void desktop_activity_snapshot(struct desktop_activity *out);
struct desktop_description *desktop_description_new(enum desktop_kind kind, uint32_t flags);
struct desktop_description *desktop_fd(const struct process *p, int32_t fd);
int desktop_fd_slot(const struct process *p, unsigned start);
int desktop_fd_install(struct process *p, struct desktop_description *d, uint32_t flags);
bool desktop_object_is_channel(const struct proc_object *o);
int desktop_close(struct process *p, int32_t fd);
int desktop_dup(struct process *p, int32_t fd, int32_t target, bool exact, uint32_t flags);
int desktop_fcntl(struct process *p, int32_t fd, uint32_t cmd, uint32_t arg);
/* Release hooks used exclusively by the description's last reference. */
void channel_release(struct desktop_description *d);
void grant_release(struct desktop_description *d);

int surface_create(struct process *p, uint32_t width, uint32_t height, uint32_t format);
int surface_reopen(struct process *, uint32_t base);
int32_t surface_map(struct process *p, int32_t fd, uint32_t prot);
int surface_info(struct process *p, int32_t fd, struct ciuki_surface_info *out);
int surface_attachment(struct process *p, int32_t fd, struct desktop_description **out);
void surface_retain(struct surface *s);
void surface_release(struct surface *s);
int surface_write(struct surface *, uint32_t offset, const void *, uint32_t bytes);
int surface_read(struct surface *s, uint32_t offset, void *out, uint32_t bytes);
const struct ciuki_surface_info *surface_geometry(const struct surface *s);
struct swdib_target;
int surface_batch_target(struct desktop_description *, uint32_t, struct swdib_target *);
int surface_batch_reserve(struct surface *);
void surface_batch_unreserve(struct surface *);
int grant_batch_request(struct process *, int32_t, uint32_t, bool);
void grant_batch_close(struct desktop_description *);
int grant_batch_authorized(struct process *, struct desktop_description *);
void grant_batch_busy(bool);
bool grant_batch_ram(const struct process *, uint32_t, uint32_t);
CKM_EXPORT void *desktop_buffer_alloc(uint32_t bytes, enum mm_owner);
CKM_EXPORT void desktop_buffer_free(void *, uint32_t bytes, enum mm_owner);

int channel_pair(struct process *p, int32_t fds[2]);
int channel_pipe_pair(struct process *p, int32_t fds[2]);
bool channel_is_pipe(const struct desktop_description *);
int channel_pipe_rw(struct process *,struct desktop_description *,uint32_t,uint32_t,bool);
/* fx-bc-dospipe: kernel-buffer transfer for a holder of the pipe end (DOS VM standard handles). */
int channel_pipe_kernel_rw(struct desktop_description *,void *,uint32_t,bool,bool (*)(void *),void *);
bool channel_pipe_end(const struct desktop_description *,bool write,const struct process *);
/* fx-bc-ax8 round 4: call 102, Win32 named pipes (channel_npipe.inc). */
int npipe_syscall(struct process *p, uint32_t record);
/* fx-gap61 w32r3: call 105, Win32 mailslots (channel_mailslot.inc). */
int mailslot_syscall(struct process *p, uint32_t record);
int channel_poll_events(struct desktop_description *d);
bool channel_service_pending(struct process *, uint32_t service);
bool channel_connected(const struct process *a, const struct process *b);
int channel_send(struct process *p, int32_t fd, uint32_t message, uint32_t flags);
int channel_recv(struct process *p, int32_t fd, uint32_t message, uint32_t flags);
uint32_t channel_peer_pid(struct process *p, int32_t fd); /* fx-q3ping: diagnostic */
/* fx-acceptwake: listening descriptors. POSIX accept(): a listening socket
 * is readable while a connection is pending. LISTEN installs a
 * noninheritable, close-on-exec descriptor for the caller's registered
 * service; poll reports POLLIN exactly when ACCEPT would return a link. A
 * new connection wakes poll waiters like a message (net_fd_changed). */
int channel_service_listen(struct process *p, uint32_t service, bool w32, int32_t *fd);
int channel_listen_poll_events(struct process *p, const struct desktop_description *d);
/* The Win32 service namespace (proc/win32/service.c); weak in channel.c. */
bool w32_service_listen_ready(struct process *p, uint32_t service);
/* Wakes the servers of that namespace (w32: the Win32 service namespace)
 * and service after a link is published (fx-pollherd round 2: per service). */
void channel_service_offered(bool w32, uint32_t service);
/* fx-w32wake: names the Win32 service link (proc/win32/service.c) whose
 * waiters read the readiness of `end`; `watch` NULL clears it. A change of
 * that readiness (message queued, peer closed, an end revoked) then calls
 * w32_endpoint_changed(watch, kind); unwatched channels call nothing. */
void channel_w32_watch(struct proc_object *end, void *watch, unsigned kind);

/* No public syscall can install a grant. Caller is the bootstrap controller. */
int grants_install(struct process *p, int32_t fds[2]);
/* --- sec-k07 (begin): secure console domains (proc/grants.c) ---
 * install_trusted: LOGON_UI's private pair; install_session: suspended
 * SESSION_LAUNCH desktop pair. conceal/activate/release are nonblocking and
 * IRQ-safe (called by the k01 console coordinator); conceal returns EBUSY
 * until every user pixel source is fenced and the neutral frame is painted
 * by grants_console_neutral (thread context, PID 1). */
struct grants_console_state {
    uint32_t trusted_owner, user_owner, user_session, active_session;
    bool trusted, neutral_pending, draining;
    uint64_t neutral_frames;
};
int grants_install_trusted(struct process *p, int32_t fds[2]);
int grants_install_session(struct process *p, uint32_t session, int32_t fds[2]);
int grants_console_conceal(uint32_t session);
int grants_console_activate(uint32_t session);
void grants_console_release(uint32_t session);
/* fx-sessionr3: detach a force-ended member's user grant pair (L1). */
unsigned grants_session_detach(struct process *p, uint32_t session);
int grants_console_neutral(void);
bool grants_console_trusted(void);
void grants_console_snapshot(struct grants_console_state *out);
/* sec-user-06: trusted-gate latency of this boot (contract 4.3; self-test
 * security.lock_latency). A concealment that hid a visible session runs
 * from grants_console_conceal to the neutral black frame (neutral_ms) and
 * to the trusted UI's first presented frame (trusted_ms); a restoration
 * from grants_console_activate to the session's first frame (restore_ms).
 * Milliseconds of g_ticks; *_max over the boot, last_* the latest. */
struct grants_console_timing {
    uint32_t concealments, restorations;
    uint32_t last_neutral_ms, last_trusted_ms, last_restore_ms;
    uint32_t max_neutral_ms, max_trusted_ms, max_restore_ms;
};
void grants_console_timing(struct grants_console_timing *out);
/* --- sec-k07 (end) --- */
int grant_display_info(struct process *p, int32_t fd, struct ciuki_framebuffer_info *out);
int grant_present(struct process *p, int32_t display, int32_t surface, const struct ciuki_rect *rect);
/* Syscall entry: includes descriptor/user-copy admission in the first-attempt record. */
int grant_present_syscall(struct process *p, int32_t display, int32_t surface, uint32_t rectangle);
/* fx-picfreeze round 2 (grants.c): a slot of the session desktop's
 * descriptor table that names a surface, display or input description is
 * closed, replaced or overwritten, or such a description is freed while
 * that table still names it. One rate-limited `[display] desc-release`
 * record names the path, the slot, the closing task, its user EIP/ESP (and
 * on a close/dup2 system call the top four user stack words and four
 * return addresses of the saved-EBP chain) and the kernel call site. A null description is the slot's own (callers that
 * pass none call before emptying the slot). Weak: file-only harnesses
 * link no grants. */
enum fd_note_path {
    FD_NOTE_CLOSE = 1,      /* close() system call (file_close, desktop syscall close) */
    FD_NOTE_DUP2,           /* dup2()/F_DUPFD replacing the slot's previous object */
    FD_NOTE_KERNEL,         /* desktop_close() from a kernel path */
    FD_NOTE_INSTALL_OVER,   /* a kernel install found the slot still occupied */
    FD_NOTE_FREED,          /* final release while the desktop's table still names it */
};
void fd_release_note(struct process *p, int32_t fd, struct desktop_description *d, unsigned path,
                     uintptr_t site) __attribute__((weak));
int desktop_close_path(struct process *p, int32_t fd, unsigned path);
int grant_accel(struct process *p, int32_t display, const struct ciuki_accel_request *request);
int grant_accel_info(struct process *, int32_t, const struct ciuki_accel_request *, struct ciuki_accel_info *);
int grant_input_read(struct process *p, int32_t fd, uint32_t events, uint32_t capacity);
/* fx-lockspin: poll readiness of an input grant. True only when the merged
 * queue holds events the grant's domain may dequeue now; a suspended domain
 * (the trusted console owns input, or the session is not active) is never
 * readable, so its poller sleeps instead of waking on the other domain's
 * events. Called with interrupts masked or not. */
bool grant_input_readable(const struct desktop_description *d);
int grant_input_devctl(struct process *, int32_t, uint32_t command, uint32_t address, uint32_t bytes);
int desktop_clip(const struct ciuki_surface_info *s, const struct fb_device *d,
                  const struct ciuki_rect *r, struct ciuki_rect *out);
void desktop_input_event(const struct input_event *in, uint32_t lost, uint32_t buttons,
                          struct ciuki_input_event *out);
int32_t desktop_syscall(struct trap_frame *tf);
/* f2-03 dispatch delegates recognized desktop fds to this helper. */
bool desktop_fd_syscall(struct trap_frame *tf);
#endif
