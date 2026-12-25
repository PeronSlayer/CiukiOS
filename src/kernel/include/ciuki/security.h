/* Immutable subjects and bounded security sessions; no user token setters.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_SECURITY_H
#define CIUKI_SECURITY_H
#include <ciuki/process.h>
struct security_subject;
void security_init(struct process *supervisor);
int security_process_prepare(struct process *child, const struct process *parent);
void security_process_release(struct process *p);
void security_process_stopping(struct process *p);
const struct ciuki_credential *security_credential(const struct process *p);
bool security_system(const struct process *p);
bool security_admin(const struct process *p);
bool security_process_live(const struct process *p);
/* Internal worker restrictions, checked before any native syscall dispatch. */
bool security_syscall_permitted(const struct process *p, uint32_t nr);
/* Kernel-only: strip ambient authority before the private resize worker has
 * a thread. No public credential setter or new ABI is exposed. */
int security_resize_prepare(struct process *p);
bool security_same(const struct process *a, const struct process *b);
int security_subject_get(struct security_subject *subject);
/* A session-owned resource retains credentials beyond the mounting process,
 * with no process role/endpoint authority; revoked when that session ends. */
int security_subject_session_copy(const struct security_subject *, struct security_subject **);
void security_subject_put(struct security_subject *subject);
bool security_subject_live(const struct security_subject *subject);
bool security_subject_matches(const struct security_subject *subject, const struct process *p);
const struct ciuki_credential *security_subject_credential(const struct security_subject *subject);
int security_query_process(struct process *caller, uint32_t pid, struct ciuki_credential *out);
int security_session_create(const struct ciuki_credential *credential,
                            const struct ciuki_security_profile *profile, uint32_t *id);
/* Kernel-only observation: creation time of the active console session.
 * Remote sessions and the trusted logon screen do not satisfy this. */
bool security_console_created(uint64_t *ms);
int security_session_query(struct process *caller, uint32_t id, uint32_t *state);
int security_session_end(uint32_t id, bool begin, uint32_t *state);
/* fx-reboot-busy: the credential of an active or recently ended session. */
int security_session_credential(uint32_t id, struct ciuki_credential *out);
int security_session_attach(struct process *child, uint32_t id);
int security_session_profile(uint32_t id, struct ciuki_security_profile *out);
/* fx-instacc round 5 (D1): the committed profile of a transient path-check
 * subject (CIUKI_SECURITY_PATH_CHECK), -ESRCH for any other subject. */
int security_subject_home(const struct security_subject *subject, struct ciuki_security_profile *out);
int security_syscall(struct trap_frame *tf);
/* k02 adapter: verifies a committed resolved owner binding; absent => EIO.
 * No caller can register an adapter through a syscall. */
int security_owner_verify(const struct ciuki_security_profile *profile);
/* k03 resolves, authorizes and freezes the executable in one operation under
 * the child's retained subject; a separate pathname precheck is insufficient.
 * Missing enforcement denies cross-credential launch. */
int security_exec_open(struct process *child, const char *path, struct ciuki_file *out);
/* Internal bootstrap only. No executable name in public spawn grants SYSTEM. */
int security_bootstrap_desktop(struct process *child);
int proc_spawn_credential(uint32_t spawn, uint32_t session, uint32_t outer, uint32_t *pid);
/* fx-ota ssh (review): the remote administrator session. */
int security_credential_attach(struct process *p, const struct ciuki_credential *c);
int proc_spawn_remote(uint32_t spawn, const struct ciuki_credential *c, uint32_t outer, uint32_t credential_va, uint32_t session,
                      uint32_t *pid, const char **why);
/* fx-sshcmd (docs/design/ssh-admin.md 5.7): the REMOTE logon session.
 * security_remote_profile: the committed profile of a remote administrator
 * (OWNER's record in the native layout, else /Windows/Profiles/u<hex>).
 * security_remote_join: makes a PREPARING child (already attached with the
 * remote template) a member of REMOTE session id; caller must be the
 * session's creating connection or its SYSTEM lineage. */
int security_remote_profile(uint32_t uid, struct ciuki_security_profile *out, const char **why);
int security_remote_join(struct process *child, const struct process *caller, uint32_t id, const char **why);
/* 1 when id names a live (ACTIVE or CLOSING) REMOTE session. */
bool security_remote_session(uint32_t id);
/* fx-sshfix L7: a member of REMOTE session id was published (proc_spawn_remote);
 * the session then ends when its last process exits. */
void security_remote_member_started(uint32_t id);
/* fx-sshfix M2: the logon session of p for the process list (call 70
 * CIUKI_PROC_LIST_SESSIONS): its id, and *kind 0 (none),
 * CIUKI_SECURITY_SESSION_KIND_CONSOLE or _REMOTE. */
uint32_t security_process_session(const struct process *p, uint32_t *kind);
/* The kernel's own account lookup (fs/owner_system.c, the ACCOUNT store
 * accounts.db): the record's ACCT_* flags and type. */
#define SECURITY_ACCOUNT_ENABLED 1u /* ACCT_ENABLED, apps/accounts/accounts.h */
#define SECURITY_ACCOUNT_ADMIN 3u   /* ACCT_ADMIN */
int owner_system_account(uint32_t uid, uint32_t *groups, uint32_t *flags);
/* The remote template and the kernel's own account check (enabled
 * administrator in the ACCOUNT store); *why names a refusal. */
int security_remote_account(const struct ciuki_credential *c, const char **why);
/* True for the interim administrator session of a first boot only. */
bool security_session_bootstrap(uint32_t id);
/* Retains the actual endpoint and subject across asynchronous service work. */
struct security_peer {
    struct proc_object *endpoint;
    struct security_subject *subject;
    uint32_t generation;
};
int channel_peer_get(struct process *p, int32_t fd, struct security_peer *out);
bool channel_peer_live(const struct security_peer *peer);
void channel_peer_put(struct security_peer *peer);
void channel_fd_closed(struct process *p, struct proc_object *object);
int channel_process_prepare(struct process *child);
void channel_process_publish(struct process *child);
/* fx-pollherd round 2 (proc/channel.c): who serves a service changed (a
 * role holder became live, a Win32 registration); every listening
 * descriptor's poll re-tests its role. Weak: fixtures without channels. */
void channel_service_roles_changed(void) __attribute__((weak));
void channel_process_abort(struct process *child);
/* Internal role bootstrap. Only PID 1's fixed manifest uses this interface. */
uint32_t security_role(const struct process *p);
uint32_t security_process_generation(const struct process *p);
uint32_t security_role_generation(const struct process *p);
bool security_logon(const struct process *p);
bool security_sshd_lineage(const struct process *p); /* fx-ota ssh */
bool security_subject_ssh_profile(const struct security_subject *);
const char *security_role_image(uint32_t role);
int security_role_prepare(struct process *parent, struct process *child, uint32_t role, const char *image);
struct process *security_service_server(uint32_t service, uint32_t session);
struct process *security_session_desktop(uint32_t session);
bool security_roles_active(void); /* sticky after first LOGON reservation */
int security_service_allowed(const struct process *client, uint32_t service);
int security_subject_acquire_endpoint(struct process *, int32_t, uint32_t, struct security_subject **);
/* Private service seam: 1 for the same live endpoint/process lease, 0 for
 * different live links, -EACCES for missing/non-link subjects, -ESRCH revoked.
 * Separate acquisitions may have different reference addresses. */
int security_subject_same_link(const struct security_subject *, const struct security_subject *);
/* action = (service << 16) | operation; scope = required peer session (0 = any).
 * This checks transport liveness and role routes; servers additionally check
 * account/object permissions under this retained credential. */
int security_subject_check(const struct security_subject *, uint32_t action, uint32_t scope);
uint32_t security_subject_role(const struct security_subject *);
uint32_t security_subject_pid(const struct security_subject *);
uint32_t security_subject_process_generation(const struct security_subject *);
uint32_t security_session_generation(uint32_t session);
int channel_endpoint_handoff(struct process *, int32_t, struct process *, int32_t *, bool);
int channel_security_link(struct process *, uint32_t operation, const struct ciuki_security_link *,
                          struct ciuki_security_link *, uint32_t *result);
int channel_kernel_receive(struct process *, int32_t, struct ciuki_message *);
/* fx-xf5 round 3: call 101 CIUKI_SECURITY_SERVICE_FILE's link slots. */
int channel_security_file_put(struct process *, int32_t endpoint_fd, uint32_t slot, struct proc_object *, uint32_t access);
int channel_security_file_take(struct process *, int32_t endpoint_fd, uint32_t slot, int32_t *fd, uint32_t *access);
int channel_control_bind(struct process *, int32_t);
int channel_control_install(struct process *, struct proc_object *);
void channel_security_revoke(struct process *);
void channel_security_poll(void);
uint32_t channel_peer_service(const struct security_peer *);
/* k07 installs the backend only after qualifying fences/maps/leases. Missing
 * adapter fails closed. prepare installs fresh session console/stdio and
 * purpose grants; it must never duplicate the caller's descriptions. All
 * prepare/trusted may yield. conceal/activate are nonblocking console
 * transitions, called with interrupts masked; conceal masks presentation/input
 * and starts fences, returning EBUSY while they drain. No device wait or
 * allocation belongs in these two callbacks. */
struct security_grant_ops {
    int (*prepare)(struct process *, uint32_t purpose, struct ciuki_security_launch *);
    int (*conceal)(uint32_t session, uint32_t grant_generation);
    int (*activate)(uint32_t session, uint32_t grant_generation);
    void (*release)(uint32_t session);
    int (*trusted)(struct process *); /* LOGON_UI private console/input/display */
};
void security_set_grant_ops(const struct security_grant_ops *ops);
int security_trusted_prepare(struct process *p);
int security_launch_resources(struct process *, struct ciuki_security_launch *);
int security_launch_environment(struct proc_strings *, const struct ciuki_security_launch *);
int proc_security_launch_prepare(struct process *parent, struct ciuki_security_launch *, struct process **);
void security_launch_preparation_done(uint32_t session);
int security_console_attention(uint32_t reason); /* kernel physical input/resume only */
/* --- sec-k07 (begin): real secure-console backend (proc/secure_console.c) ---
 * security_init installs secure_console_ops when linked. Physical secure
 * attention arms only once a LOGON role exists; until sec-user-03 ships
 * LOGON/LOGON_UI the interim desktop keeps Ctrl+Alt+Del as Task Manager.
 * secure_console_poll runs in PID 1: deferred attention, the neutral frame
 * and session drain (DOS VMs, Win32 session objects/reports). */
extern const struct security_grant_ops secure_console_ops;
bool security_attention_armed(void);
void security_attention_physical(void);
/* sec-k08 (U4-3): a firmware-initiated suspend/resume (core/power_source.c). */
void security_attention_resume(void);
void secure_console_poll(void);
unsigned secure_session_retained(uint32_t session);
void secure_service_notify(uint32_t session);
/* fx-sessionr3 (contract "Forced session end and contained leftovers"):
 * forced ends, the outstanding leftover entries and their per-kind sums
 * (processes still in a kernel call, contained DOS VMs whose resources wait,
 * retained Win32 objects), entries released and logons refused. */
struct secure_console_stats { uint32_t attention_pending; uint64_t attention_handled, drain_passes; int attention_result;
    uint32_t forced_ends, leftover_sessions, leftover_processes, leftover_dos_vms, leftover_win32_objects;
    uint32_t leftovers_released, logon_refusals, logon_delays; bool leftover_overflow; };
void secure_console_stats(struct secure_console_stats *out);
/* fx-sessionr3: nonblocking, from security.c. uncontained: DOS VMs of the
 * session whose guest may still run or that hold the full screen or input;
 * leaked: the DEAD transition of a forced end (members still STOPPING);
 * admit: 0, -EBUSY (records held by ordinary holders: retry) or -ENOSPC
 * (leftovers are the cause: restart required), counted and logged. */
unsigned secure_session_uncontained(uint32_t session);
void secure_session_leaked(uint32_t session, unsigned processes);
int secure_session_admit(unsigned free_slots, unsigned transient_held);
bool secure_session_leftover(uint32_t session);
unsigned security_session_members(uint32_t session);
unsigned security_session_reinterrupt(uint32_t session, unsigned *processes);
#define SECURE_LEFTOVER_SESSIONS 8u
#define SECURE_LEFTOVER_PROCESSES 8u
#define SECURE_LEFTOVER_DOS_VMS 2u      /* half of DOSVM_LIMIT */
#define SECURE_LEFTOVER_WIN32 1024u     /* one eighth of W32_OBJECT_MAX */
int channel_kernel_endpoint(struct process *child, int32_t *child_fd, struct proc_object **kernel_end);
int channel_kernel_notify(struct proc_object *end, const void *data, uint32_t length);
/* --- sec-k07 (end) --- */
void security_tick(void); /* bounded deadline wake; no I/O or waits */
void security_poll(void); /* PID 1 maintenance: deadlines and pair failures */
/* Committed per-profile TZ loader. Absent key => UTC0; absent adapter may use
 * UTC0, never the SYSTEM process environment. EIO/corruption fails launch. */
int security_profile_timezone(const struct security_subject *, const struct ciuki_security_profile *, char *, uint32_t);
#endif
