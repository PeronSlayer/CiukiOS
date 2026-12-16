/* Credential/session foundation. State transitions have no scheduling points;
 * all allocation, owner verification and output pinning precede publication.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/security.h>
#include <ciuki/power_system.h>   /* fx-sshfix round 2: security_power_console */
#include <ciuki/boot_info.h>
#include <ciuki/signal.h>
#include <ciuki/setup_mode.h>
#include <ciuki/print_consent.h>   /* fx-pointprint continuation 17 */
#include "../fs/native_layout_names.h"
#include "../fs/resize_program.h"
#include "../../shared/profile_legacy.h"
#pragma weak desktop_close
#include <ciuki/desktop.h>
extern struct ciuki_boot_info g_boot __attribute__((weak));
#pragma weak klog /* sec-user-06 records; host harnesses link no log sink */

extern int security_owner_verify(const struct ciuki_security_profile *) __attribute__((weak));
extern void channel_fd_closed(struct process *,struct proc_object *) __attribute__((weak));
extern int channel_peer_get(struct process *, int32_t, struct security_peer *) __attribute__((weak));
extern bool channel_peer_live(const struct security_peer *) __attribute__((weak));
extern void channel_peer_put(struct security_peer *) __attribute__((weak));
extern int proc_spawn_credential(uint32_t, uint32_t, uint32_t, uint32_t *) __attribute__((weak));
extern int proc_spawn_remote(uint32_t, const struct ciuki_credential *, uint32_t, uint32_t, uint32_t, uint32_t *, const char **) __attribute__((weak));

struct security_session {
    struct ciuki_credential credential;
    struct ciuki_security_profile profile;
    uint32_t state, refs;
    uint64_t created_ms; /* internal console-session timing, never a credential */
    bool bootstrap, initial_activation, constructing;
    uint32_t generation;
    struct ciuki_security_console console;
    struct ciuki_security_launch launches[2];
    uint64_t deadlines[2];
    struct proc_object *control_objects[2];
    struct security_subject *controllers[2];
    struct proc_object *child_objects[2][5];
    bool fencing, fence_pending;
    uint32_t attention_reason; /* physical SAS retained until a usable gate exists */
    /* fx-sessionr2: the end deadline of a CLOSING session (security_poll). */
    uint64_t closing_since;
    bool closing_seen, end_killed, end_forced;
    /* fx-sessionr3 G: the DEAD transition is running (it may yield in the
     * grant detach); a concurrent END_COLLECT reports CLOSING meanwhile. */
    bool dead_transition;
};
struct security_subject {
    struct ciuki_credential credential;
    struct security_session *session;
    uint32_t refs;
    bool live;
    bool session_resource;
    bool resize_worker;
    uint32_t pid, process_generation, role, role_generation;
    struct security_peer peer; /* only endpoint-acquired worker leases */
    struct security_subject *origin;
    /* fx-instacc round 5 (D1): a transient path-check subject's committed
     * profile (CIUKI_SECURITY_PATH_CHECK); 0 for every other subject, whose
     * profile is its session's. */
    const struct ciuki_security_profile *home;
};
_Static_assert(sizeof(struct security_subject) <= 2040, "subject fits kernel heap");
static struct security_session security_sessions[CIUKI_SECURITY_SESSION_MAX];
static struct security_subject system_subject;
static struct proc_fd owner_endpoint_fds[CIUKI_OPEN_MAX];
static uint32_t session_high_water, process_high_water = 1, launch_high_water;
static uint32_t role_generations[CIUKI_SECURITY_ROLE_PRINT+1];
/* A sequence, not registry authority or data. Only the two sealed publishers
 * can change it. No scheduling points occur in these state transitions. */
static uint32_t registry_cache_epoch = 1, registry_cache_ready, registry_cache_writing;
static void registry_cache_advance(void)
{
    if (registry_cache_epoch == UINT32_MAX) registry_cache_epoch = 0;
    else if (registry_cache_epoch) registry_cache_epoch++;
}
static uint32_t registry_cache_bit(uint32_t role)
{ return role == CIUKI_SECURITY_ROLE_ACCOUNT ? 1 : role == CIUKI_SECURITY_ROLE_REGISTRY ? 2 : 0; }
static const struct security_grant_ops *security_grants;
static struct ciuki_security_console boot_console = { .version=1, .size=64,
    .console_generation=1, .grant_generation=1, .state=CIUKI_SECURITY_CONSOLE_TRUSTED,
    .console_epoch=1, .authentication_epoch=1 };
static uint64_t cookie_high_water;
static uint32_t console_logon_generation;
static void security_role_stopping(struct process *);
static void remote_creator_stopping(const struct process *);   /* fx-sshcmd */
static void session_conceal(struct security_session *);
static void session_controls_close(struct security_session *);
static void launch_snapshot(struct security_session *, unsigned, struct ciuki_security_launch *);
extern void channel_security_poll(void) __attribute__((weak));
extern uint32_t channel_peer_service(const struct security_peer *) __attribute__((weak));
extern int channel_security_link(struct process *, uint32_t, const struct ciuki_security_link *,
    struct ciuki_security_link *, uint32_t *) __attribute__((weak));
extern int channel_kernel_receive(struct process *, int32_t, struct ciuki_message *) __attribute__((weak));
extern int channel_control_install(struct process *,struct proc_object *) __attribute__((weak));
extern void channel_security_revoke(struct process *) __attribute__((weak));
/* fx-xf5 round 3: CIUKI_SECURITY_SERVICE_FILE (channel.c slots, fdtable.c source). */
extern int channel_security_file_put(struct process *, int32_t, uint32_t, struct proc_object *, uint32_t) __attribute__((weak));
extern int channel_security_file_take(struct process *, int32_t, uint32_t, int32_t *, uint32_t *) __attribute__((weak));
extern int file_handover_object(struct process *, uint32_t, bool, struct proc_object **, uint32_t *) __attribute__((weak));
/* fx-instacc round 4: CIUKI_SECURITY_PATH_CHECK's walk (posixpath.c). */
extern int px_path_check(struct process *, const char *, const struct security_subject *,
                         struct ciuki_security_path_check *) __attribute__((weak));
/* fx-instacc round 5 (D2): the restart pins' marking generation (posixpath.c). */
extern int px_path_pins(uint32_t action, uint32_t *count) __attribute__((weak));
extern int proc_security_launch_prepare(struct process *, struct ciuki_security_launch *, struct process **) __attribute__((weak));
/* sec-k07: the real device backend and the session drain, when linked. */
#pragma weak secure_console_ops
#pragma weak secure_session_retained
#pragma weak secure_console_stats
/* fx-sessionr3: forced-end containment, leftover accounting and admission
 * (secure_console.c; contract "Forced session end and contained leftovers"). */
#pragma weak secure_session_uncontained
#pragma weak secure_session_leaked
#pragma weak secure_session_admit
#pragma weak proc_stop_reinterrupt
#pragma weak grants_session_detach
#pragma weak secure_session_leftover
#pragma weak proc_signal_post /* fx-sshcmd: REMOTE session end; host harnesses link no signal.c */
#pragma weak g_ticks /* fx-sshcmd: storage harnesses link power_end.c without the clock */

/* The input producer switches domains before PID 1 commits physical SAS.
 * A UI relay cannot reuse the old trusted cookie in that interval. */
static bool physical_attention_waiting(void)
{
    if (!secure_console_stats) return false;
    struct secure_console_stats st;
    secure_console_stats(&st);
    return st.attention_pending!=0;
}

void security_init(struct process *p)
{
    registry_cache_epoch=1; registry_cache_ready=registry_cache_writing=0;
    system_subject = (struct security_subject){
        .credential = { .version = 1, .size = 64, .uid = CIUKI_UID_SYSTEM,
            .primary_gid = CIUKI_GID_SYSTEM, .group_count = 1 },
        .refs = 1, .live = true, .pid=p->pid, .process_generation=1,
        .role=CIUKI_SECURITY_ROLE_OWNER, .role_generation=1 };
    role_generations[CIUKI_SECURITY_ROLE_OWNER]=1;
    p->fds=owner_endpoint_fds;
    p->subject = &system_subject;
    if (&secure_console_ops) security_grants=&secure_console_ops; /* sec-k07 */
}
const struct ciuki_credential *security_credential(const struct process *p)
{ return p && p->subject ? &p->subject->credential : 0; }
const struct ciuki_credential *security_subject_credential(const struct security_subject *s)
{ return s ? &s->credential : 0; }
bool security_system(const struct process *p)
{
    const struct ciuki_credential *c = security_credential(p);
    return c && c->uid == CIUKI_UID_SYSTEM && !c->session_id;
}
bool security_admin(const struct process *p)
{
    if (security_system(p)) return true;
    const struct ciuki_credential *c = security_credential(p);
    if (!c) return false;
    for (unsigned i = 0; i < c->group_count; i++)
        if (c->groups[i] == CIUKI_GID_ADMINISTRATORS) return true;
    return false;
}
/* fx-sshfix L1: a member of a REMOTE logon session is live only while that
 * session is ACTIVE, as a console member is only while its console session
 * is: once the end begins its programs keep running for the grace (SIGTERM
 * handlers) but hold no rights. A REMOTE member is a credential with a
 * session id, the remote template's flags (never CIUKI_CRED_INTERACTIVE) and
 * no console session record; a console credential is always interactive
 * (credential_template); endpoint leases follow their origin. Once its
 * REMOTE record is gone every member is STOPPING (its subject revoked by
 * proc_stop): the record decides only while it exists. */
static bool remote_member_subject(const struct security_subject *s)
{
    return s && !s->session && !s->origin && s->credential.session_id && !(s->credential.flags & CIUKI_CRED_INTERACTIVE);
}
static bool remote_closing(uint32_t id);
static bool remote_resource_live(uint32_t id);
bool security_subject_live(const struct security_subject *s)
{ return s && s->live && (!s->session || s->session->state == CIUKI_SECURITY_SESSION_ACTIVE) &&
    (!remote_member_subject(s) || !remote_closing(s->credential.session_id)) &&
    (!s->origin || (security_subject_live(s->origin) && channel_peer_live && channel_peer_live(&s->peer))) &&
    (!s->session_resource || s->session || remote_resource_live(s->credential.session_id)); }
bool security_process_live(const struct process *p)
{ return p && security_subject_live(p->subject); }
bool security_subject_matches(const struct security_subject *s, const struct process *p)
{
    const struct ciuki_credential *c = security_credential(p);
    return s && c && !memcmp(&s->credential, c, sizeof(*c));
}
bool security_same(const struct process *a, const struct process *b)
{ return a && security_subject_matches(a->subject, b); }
int security_subject_get(struct security_subject *s)
{
    if (!s) return -EACCES;
    if (s->refs == UINT32_MAX) return -EAGAIN;
    s->refs++;
    return 0;
}
void security_subject_put(struct security_subject *s)
{
    if (!s || !s->refs || --s->refs) return;
    if (s->origin) {
        channel_peer_put(&s->peer);
        security_subject_put(s->origin);
    }
    if (s->session) {
        struct security_session *session = s->session;
        session->refs--;
        if (!session->refs && session->state == CIUKI_SECURITY_SESSION_DEAD)
            memset(session, 0, sizeof(*session));
    }
    if (s != &system_subject) kfree(s);
}
int security_process_prepare(struct process *child, const struct process *parent)
{
    if (!security_process_live(parent)) return -EACCES;
    struct security_subject *s = kzalloc(sizeof(*s));
    if (!s) return -ENOMEM;
    if (!security_process_live(parent)) { kfree(s); return -EACCES; }
    if (parent->subject->session && parent->subject->session->refs == UINT32_MAX) {
        kfree(s);
        return -EAGAIN;
    }
    if (process_high_water == UINT32_MAX) { kfree(s); return -EAGAIN; }
    s->pid = child->pid;
    s->process_generation = ++process_high_water;
    s->credential = *security_credential(parent);
    s->resize_worker = parent->subject->resize_worker;
    s->session = parent->subject->session;
    s->refs = 1;
    s->live = true;
    if (s->session) s->session->refs++;
    child->subject = s;
    return 0;
}
int security_resize_prepare(struct process *p)
{
    if (!p || p->published || p->state != PROC_PREPARING || p->threads ||
        !security_system(p) || !security_process_live(p) || p->subject->refs != 1 ||
        p->subject->session || p->subject->role || p->subject->origin || !p->fds)
        return -EACCES;
    /* proc_prepare creates a fresh descriptor table. Refuse an unexpected
     * inherited capability rather than silently carrying it into the worker. */
    for (unsigned i = 0; i < CIUKI_OPEN_MAX; i++)
        if (p->fds[i].object) return -EACCES;
    p->subject->credential = (struct ciuki_credential){
        .version = 1, .size = sizeof(struct ciuki_credential),
        .uid = CIUKI_UID_GUEST, .primary_gid = CIUKI_GID_GUESTS,
        .group_count = 1, .groups = { CIUKI_GID_GUESTS } };
    p->subject->resize_worker = true;
    void *cwd = p->cwd;
    p->cwd = 0;
    if (cwd && p->cwd_release) p->cwd_release(cwd);
    p->cwd_retain = 0;
    p->cwd_release = 0;
    return 0;
}
bool security_syscall_permitted(const struct process *p, uint32_t nr)
{
    if (!p || !p->subject || !p->subject->resize_worker) return true;
    if (!security_process_live(p)) return nr == CIUKI_SYS_EXIT;
    switch (nr) {
    case CIUKI_SYS_EXIT:
    case CIUKI_SYS_BRK:
    case CIUKI_SYS_MMAP:
    case CIUKI_SYS_MUNMAP:
    case CIUKI_SYS_WAIT_WORD:
    case CIUKI_SYS_WAKE_WORD:
    case CIUKI_SYS_BLOCK_JOB:
        return true;
    default:
        return false;
    }
}
void security_process_stopping(struct process *p)
{
    if (!p->subject || !p->subject->live) return;
    p->subject->live = false;
    security_role_stopping(p);
    if (security_system(p)) remote_creator_stopping(p);   /* fx-sshcmd: the connection's REMOTE session ends with it */
    if (channel_security_revoke) channel_security_revoke(p);
}
void security_process_release(struct process *p)
{
    struct security_subject *s = p->subject;
    if (s && !p->published && s->session && s->session->bootstrap && s->session->refs == 1 &&
        s->session->state == CIUKI_SECURITY_SESSION_ACTIVE)
        s->session->state = CIUKI_SECURITY_SESSION_DEAD;
    if (s && s->role && !p->published) security_role_stopping(p);
    p->subject = 0;
    security_subject_put(s);
}
int security_query_process(struct process *caller, uint32_t pid, struct ciuki_credential *out)
{
    struct process *target = proc_find(pid);
    if (!target || target->state != PROC_LIVE) return -ESRCH;
    const struct ciuki_credential *a = security_credential(caller), *b = security_credential(target);
    if (!a || !b) return -EACCES;
    if (!security_system(caller) && (security_system(target) ||
        (!security_admin(caller) && (a->uid != b->uid || a->session_id != b->session_id))))
        return -EACCES;
    *out = *b;
    return 0;
}
static struct security_session *session_find(uint32_t id)
{
    for (unsigned i = 0; i < CIUKI_SECURITY_SESSION_MAX; i++)
        if (security_sessions[i].state && security_sessions[i].credential.session_id == id)
            return &security_sessions[i];
    return 0;
}
static int credential_template(const struct ciuki_credential *c)
{
    if (c->version != 1) return -EOPNOTSUPP;
    if (c->size != 64 || c->session_id || c->reserved ||
        !(c->flags & CIUKI_CRED_INTERACTIVE) ||
        (c->flags & ~(CIUKI_CRED_INTERACTIVE | CIUKI_CRED_SAFE_RECOVERY)) ||
        !c->group_count || c->group_count > 8) return -EINVAL;
    if ((c->flags & CIUKI_CRED_SAFE_RECOVERY) &&
        (c->uid != CIUKI_UID_ADMINISTRATOR || !&g_boot || !(g_boot.flags & CBI_F_SAFE_MODE))) return -EINVAL;
    for (unsigned i = c->group_count; i < 8; i++) if (c->groups[i]) return -EINVAL;
    bool ordinary = c->uid >= CIUKI_UID_FIRST_USER && c->uid <= CIUKI_UID_LAST_USER;
    if (c->uid == CIUKI_UID_GUEST)
        return c->primary_gid == 546 && c->group_count == 1 && c->groups[0] == 546 ? 0 : -EINVAL;
    if (!ordinary && c->uid != CIUKI_UID_ADMINISTRATOR) return -EINVAL;
    if (c->primary_gid != 545) return -EINVAL;
    if (c->group_count == 2 && c->groups[0] == 544 && c->groups[1] == 545) return 0;
    return ordinary && c->group_count == 1 && c->groups[0] == 545 ? 0 : -EINVAL;
}
/* fx-ota ssh (review): the credential of a remote administrator session.
 * Administrators only (lead decision 2026-11-09), no console session, no
 * interactive flag: the kernel's file policy then treats the remote shell
 * exactly as that administrator at the console (PROFILE of any user, SEALED
 * read-only, SECRET refused), and the desktop/display rules see no session. */
static int remote_credential_template(const struct ciuki_credential *c)
{
    if (c->version != 1) return -EOPNOTSUPP;
    if (c->size != 64 || c->session_id || c->reserved || c->flags) return -EINVAL;
    for (unsigned i = 2; i < 8; i++) if (c->groups[i]) return -EINVAL;
    bool ordinary = c->uid >= CIUKI_UID_FIRST_USER && c->uid <= CIUKI_UID_LAST_USER;
    if (!ordinary && c->uid != CIUKI_UID_ADMINISTRATOR) return -EINVAL;
    if (c->primary_gid != CIUKI_GID_USERS || c->group_count != 2 ||
        c->groups[0] != CIUKI_GID_ADMINISTRATORS || c->groups[1] != CIUKI_GID_USERS) return -EINVAL;
    return 0;
}
/* fx-ota ssh (second re-review): the kernel confirms the account itself in
 * the ACCOUNT role's published store (owner_system_account reads
 * accounts.db, the records AUTH and LOOKUP answer from) before a remote
 * credential is attached: the uid exists, is enabled and has the
 * Administrator type (Guest and standard accounts are other types). The
 * service's own lookup is never trusted. */
extern int owner_system_account(uint32_t, uint32_t *, uint32_t *) __attribute__((weak));
int security_remote_account(const struct ciuki_credential *c, const char **why)
{
    int err = remote_credential_template(c);
    if (err) { *why = "credential is not a sessionless Administrators+Users template"; return err; }
    uint32_t groups = 0, flags = 0;
    err = owner_system_account ? owner_system_account(c->uid, &groups, &flags) : -ENOENT;
    if (err == -ENOENT) { *why = "no such account in the account store"; return -EACCES; }
    if (err) { *why = "account store unreadable or busy"; return err; }
    if (!(flags & SECURITY_ACCOUNT_ENABLED)) { *why = "account disabled"; return -EACCES; }
    if (groups != SECURITY_ACCOUNT_ADMIN) { *why = "not an administrator account"; return -EACCES; }
    return 0;
}
/* fx-sshcmd (docs/design/ssh-admin.md 5.2-5.7, lead decision 7.4): the
 * REMOTE logon session of an authenticated SSH administrator. Windows names a
 * logon session per authenticated logon (LsaLogonUser: Interactive, Network,
 * RemoteInteractive) and gives each Terminal Services connection its own
 * session id beside the console's (WTS sessions); OpenSSH for Windows runs
 * the user's shell in a session of its own (Network logon, no desktop).
 * Here: a separate table, never the ACTIVE console session (K5 unchanged),
 * ids from the console's own counter (never reused), no console record, no
 * display/input lease, no desktop role, no interactive flag. Membership is
 * the credential's session id: every process the session starts inherits
 * it. The session ends when its creating connection exits, when its last
 * process exits, on END or at shut down: SIGTERM to every member, SIGKILL
 * after CIUKI_SECURITY_REMOTE_END_GRACE_MS (security_poll). */
struct remote_session {
    struct ciuki_credential credential;
    struct ciuki_security_profile profile;
    uint32_t state, creator_pid, creator_generation;
    uint64_t started, closing_since;
    bool had_members, termed, killed;
    const char *reason;
    char peer[CIUKI_SECURITY_REMOTE_PEER_MAX];
};
/* fx-sshfix M1: CIUKI_SECURITY_REMOTE_SESSION_MAX ACTIVE sessions (the SSH
 * service's own cap) and as many again that are ending. A session that is
 * ending never refuses a new logon (a disconnected Windows session never
 * blocks a new one): with every slot taken, the oldest CLOSING session is
 * ended by force at once (remote_reclaim). */
#define REMOTE_SLOTS (2u * CIUKI_SECURITY_REMOTE_SESSION_MAX)
/* fx-sshfix M1: the console path's escalation (session_overdue), with the
 * REMOTE grace: SIGTERM when the end begins; at
 * CIUKI_SECURITY_REMOTE_END_GRACE_MS SIGKILL to every member still LIVE or
 * PREPARING and a new interruption of every thread of a STOPPING member
 * still inside a kernel call; REMOTE_END_HUNG_MS later the end is forced:
 * the session goes DEAD and frees its slot, a member still STOPPING is a
 * contained leftover (subject revoked, never back in user mode) that
 * security_poll interrupts again about every REMOTE_LEFTOVER_REINTERRUPT_MS
 * until its kernel call unwinds (secure_console.c leftovers_poll). */
#define REMOTE_END_HUNG_MS 5000u
#define REMOTE_LEFTOVER_REINTERRUPT_MS 5000u
#define REMOTE_LEFTOVER_RECORD_MS 60000u
static struct remote_session remote_sessions[REMOTE_SLOTS];
static uint64_t remote_now(void) { return &g_ticks ? g_ticks : 0; }
static const struct process *lineage_parent(const struct process *p);
static struct remote_session *remote_find(uint32_t id)
{
    for (unsigned i = 0; id && i < REMOTE_SLOTS; i++)
        if (remote_sessions[i].state && remote_sessions[i].credential.session_id == id) return &remote_sessions[i];
    return 0;
}
static bool remote_closing(uint32_t id)
{
    struct remote_session *r = remote_find(id);
    return r && r->state != CIUKI_SECURITY_SESSION_ACTIVE;
}
bool security_remote_session(uint32_t id) { return remote_find(id) != 0; }
static bool remote_resource_live(uint32_t id)
{
    struct remote_session *r=remote_find(id);
    return r && r->state==CIUKI_SECURITY_SESSION_ACTIVE;
}
int security_subject_session_copy(const struct security_subject *from, struct security_subject **out)
{
    if (!out) return -EINVAL;
    *out=0;
    if (!security_subject_live(from) || !from->credential.session_id ||
        (!from->session && !remote_resource_live(from->credential.session_id))) return -EACCES;
    struct security_subject *s=kzalloc(sizeof(*s)); if (!s) return -ENOMEM;
    if (!security_subject_live(from) || (from->session && from->session->refs==UINT32_MAX)) {
        kfree(s); return -EAGAIN;
    }
    s->credential=from->credential; s->session=from->session;
    s->refs=1; s->live=true; s->session_resource=true;
    if (s->session) s->session->refs++;
    *out=s; return 0;
}
/* fx-sshfix L4: audit lines any process can cause (operation 19 and 20
 * refusals, service 7 refusals) are rate limited as Linux's printk_ratelimit
 * (lib/ratelimit.c ___ratelimit: a burst per interval, then one line with
 * the count suppressed). The first line of every burst is kept. */
#define AUDIT_LIMIT_MS 5000u
#define AUDIT_LIMIT_BURST 10u
struct audit_limit { uint64_t begin; unsigned lines, suppressed; };
static struct audit_limit remote_audit_limit, bridge_audit_limit;
static void audit_limit_flush(struct audit_limit *l, uint64_t now)
{
    if (l->lines && now - l->begin < AUDIT_LIMIT_MS) return;
    if (l->suppressed && klog) {
        if (l == &bridge_audit_limit) klog("[security] console bridge refused: %u lines suppressed in %u ms", l->suppressed, AUDIT_LIMIT_MS);
        else klog("[security] remote session audit: %u lines suppressed in %u ms", l->suppressed, AUDIT_LIMIT_MS);
    }
    l->begin = now; l->lines = l->suppressed = 0;
}
static bool audit_allowed(struct audit_limit *l)
{
    uint64_t now = remote_now();
    audit_limit_flush(l, now);
    if (l->lines < AUDIT_LIMIT_BURST) { l->lines++; return true; }
    if (l->suppressed != UINT32_MAX) l->suppressed++;
    return false;
}
/* The committed profile of a remote administrator (formerly computed inline
 * by proc_spawn_remote): the u<hex> root, or OWNER's committed record in the
 * native layout (fx-layout R3-6). */
int security_remote_profile(uint32_t uid, struct ciuki_security_profile *out, const char **why)
{
    struct ciuki_security_profile profile = { .version = 1, .size = 112, .uid = uid };
    static const char root[] = "/Windows/Profiles/u";
    memcpy(profile.path, root, sizeof(root) - 1);
    for (unsigned i = 0; i < 8; i++) profile.path[sizeof(root) - 1 + i] = "0123456789abcdef"[(uid >> (28 - 4 * i)) & 15];
    profile.path_bytes = (uint32_t)strlen(profile.path) + 1;
    extern bool native_layout_active(void) __attribute__((weak));
    extern int owner_system_profile(uint32_t, struct ciuki_security_profile *) __attribute__((weak));
    if (native_layout_active && native_layout_active()) {
        *why = "profile not committed";
        if (!owner_system_profile || owner_system_profile(uid, &profile)) return -EACCES;
    }
    *out = profile;
    return 0;
}
/* The ACTIVE console session and its user, or 0/CIUKI_UID_INVALID. */
static struct security_session *console_session_record(void)
{
    for (unsigned i = 0; i < CIUKI_SECURITY_SESSION_MAX; i++)
        if (security_sessions[i].state == CIUKI_SECURITY_SESSION_ACTIVE) return &security_sessions[i];
    return 0;
}
bool security_console_created(uint64_t *ms)
{
    struct security_session *s = console_session_record();
    if (!s) return false;
    *ms = s->created_ms;
    return true;
}
static void console_session_active(uint32_t *id, uint32_t *uid)
{
    struct security_session *s = console_session_record();
    *id = s ? s->credential.session_id : 0; *uid = s ? s->credential.uid : CIUKI_UID_INVALID;
}
/* fx-sshfix L5: the console of a console session as the bridge and QUERY see
 * it: TRUSTED while the trusted gate is up (locked, the logon, unlock or
 * Ctrl+Alt+Del screen, not yet activated), USER while the user's desktop
 * shows. The interim desktop of an image without LOGON (bootstrap session)
 * has no kernel gate: its own G32 gate is the desktop's (console_bridge.c). */
static uint32_t console_session_state(const struct security_session *s)
{
    if (!s) return 0;
    return s->bootstrap || s->console.state == CIUKI_SECURITY_CONSOLE_USER ? CIUKI_SECURITY_CONSOLE_USER :
        CIUKI_SECURITY_CONSOLE_TRUSTED;
}
/* fx-sshfix round 2 (power_system.c): the console session for the system
 * power manager, whatever its user and console state: its role desktop
 * (power_system.c finds the interim desktop of a bootstrap session, which
 * has no role) and whether any console session is ending. */
void security_power_console(struct power_console *out)
{
    memset(out, 0, sizeof(*out));
    out->uid = CIUKI_UID_INVALID;
    for (unsigned i = 0; i < CIUKI_SECURITY_SESSION_MAX; i++)
        if (security_sessions[i].state == CIUKI_SECURITY_SESSION_CLOSING) out->changing = true;
    struct security_session *s = console_session_record();
    if (!s) return;
    out->session = s->credential.session_id; out->uid = s->credential.uid; out->state = console_session_state(s);
    out->bootstrap = s->bootstrap;
    out->desktop = security_session_desktop(out->session);
}
unsigned security_session_members(uint32_t id);
static unsigned remote_leftovers;
static uint64_t remote_leftover_reinterrupt, remote_leftover_record;
/* fx-sshfix L2: the last REMOTE sessions that ended, so that a spawn into
 * one of them answers ESRCH (ended: the SSH service retries with a fresh
 * session) instead of EINVAL (never a REMOTE session); M1: the leftovers of
 * these sessions are interrupted again. A leftover of an older session is
 * still contained (STOPPING, subject revoked), only no longer re-interrupted. */
#define REMOTE_ENDED 64u
static uint32_t remote_ended[REMOTE_ENDED];
static unsigned remote_ended_next;
static bool remote_recently_ended(uint32_t id)
{
    for (unsigned i = 0; id && i < REMOTE_ENDED; i++) if (remote_ended[i] == id) return true;
    return false;
}
/* A process of a REMOTE session whose record is gone (DEAD): session ids
 * are never reused, so the credential still names the ended session. */
static bool remote_leftover(const struct process *p)
{
    const struct security_subject *s = p ? p->subject : 0;
    return remote_member_subject(s) && p->state != PROC_ZOMBIE && !remote_find(s->credential.session_id) &&
        remote_recently_ended(s->credential.session_id);
}
/* PID 1 (security_poll): the contained leftovers of forced REMOTE ends. */
static void remote_leftovers_poll(void)
{
    if (!remote_leftovers) return;
    uint64_t now = remote_now();
    unsigned processes = 0, threads = 0;
    bool again = now >= remote_leftover_reinterrupt;
    for (unsigned i = 1; i < CIUKI_PROCESS_MAX; i++) {
        struct process *p = proc_reserved_at_slot(i);
        if (!remote_leftover(p)) continue;
        processes++;
        if (again && p->state == PROC_STOPPING && proc_stop_reinterrupt) threads += proc_stop_reinterrupt(p);
        /* A leftover cannot run user code; one that is not STOPPING yet is
         * ended now (it cannot have started after its session ended). */
        else if (again && p->state != PROC_STOPPING) proc_stop(p, 0, SIGKILL);
    }
    if (!processes) {
        if (klog) klog("[security] remote session leftovers released");
        remote_leftovers = 0;
        return;
    }
    remote_leftovers = processes;
    if (!again) return;
    remote_leftover_reinterrupt = now + REMOTE_LEFTOVER_REINTERRUPT_MS;
    if (now >= remote_leftover_record) {
        remote_leftover_record = now + REMOTE_LEFTOVER_RECORD_MS;
        if (klog) klog("[security] remote session leftovers re-interrupted processes=%u threads_in_call=%u", processes, threads);
    }
}
static void remote_dead(struct remote_session *r)
{
    uint32_t id = r->credential.session_id;
    unsigned left = security_session_members(id);
    if (klog) klog("[security] remote session end: uid=%u session=%u reason=%s", r->credential.uid,
                   id, r->reason ? r->reason : "ended");
    memset(r, 0, sizeof(*r));
    remote_ended[remote_ended_next++ % REMOTE_ENDED] = id;
    if (left) {
        uint64_t now = remote_now();
        if (klog) klog("[security] remote session %u ended with leftovers processes=%u", id, left);
        if (!remote_leftovers) { remote_leftover_reinterrupt = now + REMOTE_LEFTOVER_REINTERRUPT_MS; remote_leftover_record = now + REMOTE_LEFTOVER_RECORD_MS; }
        remote_leftovers += left;
    }
}
static void remote_end(struct remote_session *r, const char *reason)
{
    if (r->state != CIUKI_SECURITY_SESSION_ACTIVE) return;
    r->state = CIUKI_SECURITY_SESSION_CLOSING;
    r->reason = reason;
    r->closing_since = remote_now();
    if (!security_session_members(r->credential.session_id)) { remote_dead(r); return; }
    proc_notify();
}
/* SIGKILL to the members still LIVE or PREPARING, a new interruption of the
 * STOPPING ones; one line per member, as session_overdue. */
static unsigned remote_kill(struct remote_session *r, uint64_t ms)
{
    uint32_t id = r->credential.session_id;
    unsigned left = 0;
    for (unsigned i = 1; i < CIUKI_PROCESS_MAX; i++) {
        struct process *p = proc_reserved_at_slot(i);
        if (!p || !p->subject || p->subject->credential.session_id != id || p->state == PROC_ZOMBIE) continue;
        left++;
        unsigned state = (unsigned)p->state, in_call = 0;
        bool stopping = p->state == PROC_STOPPING;
        if (!stopping) proc_stop(p, 0, SIGKILL);
        else if (proc_stop_reinterrupt) in_call = proc_stop_reinterrupt(p);
        if (klog) klog("[security] remote session %u end overdue ms=%llu pid=%u process=%s state=%u threads_in_call=%u: %s", id,
                       (unsigned long long)ms, p->pid, p->name[0] ? p->name : "-", state, in_call,
                       stopping ? "still in a kernel call: interrupted again" : "not responding: ended");
    }
    r->killed = true;
    proc_notify();
    return left;
}
/* PID 1's poll: last member gone, creator gone, SIGTERM, SIGKILL, forced end. */
static void remote_step(struct remote_session *r)
{
    uint32_t id = r->credential.session_id;
    unsigned members = security_session_members(id);
    if (r->state == CIUKI_SECURITY_SESSION_ACTIVE) {
        /* fx-sshfix L7: membership is recorded when a member starts
         * (security_remote_member_started), not by this poll. */
        struct process *creator = proc_find(r->creator_pid);
        if (!creator || creator->state != PROC_LIVE || security_process_generation(creator) != r->creator_generation)
            remote_end(r, "connection closed");
        else if (r->had_members && !members) remote_end(r, "last process exited");
        return;
    }
    if (r->state != CIUKI_SECURITY_SESSION_CLOSING) return;
    if (!members) { remote_dead(r); return; }
    uint64_t ms = remote_now() - r->closing_since;
    if (!r->termed) {
        for (unsigned i = 1; i < CIUKI_PROCESS_MAX; i++) {
            struct process *p = proc_reserved_at_slot(i);
            if (!p || !p->subject || p->subject->credential.session_id != id || p->state != PROC_LIVE) continue;
            if (proc_signal_post) proc_signal_post(p, 0, SIGTERM, 0);
            /* Harnesses without signal.c: the default action of SIGTERM. */
            else if (!p->actions || p->actions[SIGTERM].handler != SIG_IGN) proc_stop(p, 0, SIGTERM);
        }
        r->termed = true;
        proc_notify();
    }
    if (ms < CIUKI_SECURITY_REMOTE_END_GRACE_MS) return;
    if (!r->killed) { (void)remote_kill(r, ms); return; }
    if (ms < CIUKI_SECURITY_REMOTE_END_GRACE_MS + REMOTE_END_HUNG_MS) return;
    if (klog) klog("[security] remote session %u end forced ms=%llu processes=%u", id, (unsigned long long)ms, members);
    remote_dead(r);
}
/* fx-sshfix M1: a new logon finds every slot taken: the oldest CLOSING
 * session ends at once (SIGKILL, interruption, forced end), its slot is the
 * new session's. NULL when every slot holds an ACTIVE session. */
static struct remote_session *remote_reclaim(void)
{
    struct remote_session *oldest = 0;
    for (unsigned i = 0; i < REMOTE_SLOTS; i++) {
        struct remote_session *r = &remote_sessions[i];
        if (r->state == CIUKI_SECURITY_SESSION_CLOSING && (!oldest || r->closing_since < oldest->closing_since)) oldest = r;
    }
    if (!oldest) return 0;
    uint64_t ms = remote_now() - oldest->closing_since;
    unsigned left = remote_kill(oldest, ms);
    if (klog) klog("[security] remote session %u end forced ms=%llu processes=%u: slot reclaimed for a new logon",
                   oldest->credential.session_id, (unsigned long long)ms, left);
    remote_dead(oldest);
    return oldest;
}
static int remote_create(struct process *caller, const struct ciuki_credential *c, const char *peer, uint32_t *id,
                         const char **why)
{
    int err = security_remote_account(c, why);
    if (err) return err;
    struct remote_session *slot = 0;
    unsigned active = 0;
    for (unsigned i = 0; i < REMOTE_SLOTS; i++) {
        struct remote_session *r = &remote_sessions[i];
        if (!r->state) { if (!slot) slot = r; continue; }
        if (r->state != CIUKI_SECURITY_SESSION_ACTIVE) continue;
        active++;
        if (r->creator_pid == caller->pid && r->creator_generation == security_process_generation(caller))
            { *why = "this connection already has a remote session"; return -EBUSY; }
    }
    /* Only ACTIVE sessions count against the SSH service's cap. */
    if (active >= CIUKI_SECURITY_REMOTE_SESSION_MAX) { *why = "remote session limit reached"; return -EAGAIN; }
    struct ciuki_security_profile profile;
    if ((err = security_remote_profile(c->uid, &profile, why))) return err;
    if (session_high_water == UINT32_MAX) { *why = "session ids exhausted"; return -EAGAIN; }
    if (!slot) slot = remote_reclaim();
    if (!slot) { *why = "remote session limit reached"; return -EAGAIN; }
    memset(slot, 0, sizeof(*slot));
    slot->credential = *c;
    slot->credential.session_id = ++session_high_water;
    slot->profile = profile;
    slot->creator_pid = caller->pid;
    slot->creator_generation = security_process_generation(caller);
    slot->started = remote_now();
    memcpy(slot->peer, peer, sizeof(slot->peer));
    slot->state = CIUKI_SECURITY_SESSION_ACTIVE;
    *id = slot->credential.session_id;
    if (klog) klog("[security] remote session start: uid=%u session=%u peer=%s by pid=%u", c->uid, *id,
                   slot->peer[0] ? slot->peer : "-", caller->pid);
    return 0;
}
int security_remote_join(struct process *child, const struct process *caller, uint32_t id, const char **why)
{
    struct remote_session *r = remote_find(id);
    *why = "session is not an active remote session";
    if (!r || r->state != CIUKI_SECURITY_SESSION_ACTIVE) return -ESRCH;
    *why = "session belongs to another connection";
    const struct process *at = caller;
    bool own = false;
    for (unsigned depth = 0; at && depth < 4 && !own; depth++) {
        if (!security_system(at)) break;
        own = at->pid == r->creator_pid && security_process_generation(at) == r->creator_generation;
        if (!own) at = lineage_parent(at);
    }
    if (!own) return -EPERM;
    *why = "credential does not match the session";
    if (!child || !child->subject || child->published || child->state != PROC_PREPARING || child->subject->session ||
        child->subject->credential.session_id || child->subject->credential.uid != r->credential.uid) return -EINVAL;
    child->subject->credential.session_id = id;
    return 0;
}
/* fx-sshfix L7: a member was published (proc_spawn_remote): from now on the
 * session ends when its last process exits, however short the command. */
void security_remote_member_started(uint32_t id)
{
    struct remote_session *r = remote_find(id);
    if (r && r->state == CIUKI_SECURITY_SESSION_ACTIVE) r->had_members = true;
}
/* fx-sshfix M2: the logon session of a process for the process list. */
uint32_t security_process_session(const struct process *p, uint32_t *kind)
{
    const struct security_subject *s = p ? p->subject : 0;
    uint32_t id = s ? s->credential.session_id : 0;
    *kind = !id ? 0 : remote_member_subject(s) ? CIUKI_SECURITY_SESSION_KIND_REMOTE : CIUKI_SECURITY_SESSION_KIND_CONSOLE;
    return id;
}
static void remote_creator_stopping(const struct process *p)
{
    for (unsigned i = 0; i < REMOTE_SLOTS; i++) {
        struct remote_session *r = &remote_sessions[i];
        if (r->state == CIUKI_SECURITY_SESSION_ACTIVE && r->creator_pid == p->pid &&
            r->creator_generation == security_process_generation(p)) remote_end(r, "connection closed");
    }
}
static void remote_fill(struct ciuki_security_remote *o, uint32_t id, uint32_t self_uid)
{
    memset(o, 0, sizeof(*o));
    o->version = 1; o->size = sizeof(*o);
    console_session_active(&o->console_session_id, &o->console_uid);
    o->console_state = console_session_state(console_session_record());   /* fx-sshfix L5 */
    o->session_id = id;
    struct remote_session *r = remote_find(id);
    struct security_session *s = 0;
    for (unsigned i = 0; id && !r && i < CIUKI_SECURITY_SESSION_MAX; i++)
        if (security_sessions[i].state && security_sessions[i].credential.session_id == id) s = &security_sessions[i];
    if (r) {
        o->kind = CIUKI_SECURITY_SESSION_KIND_REMOTE; o->uid = r->credential.uid; o->state = r->state;
        o->creator_pid = r->creator_pid; o->members = security_session_members(id);
        o->started_ms_lo = (uint32_t)r->started; o->started_ms_hi = (uint32_t)(r->started >> 32);
        memcpy(o->peer, r->peer, sizeof(o->peer));
    } else if (s) {
        o->kind = CIUKI_SECURITY_SESSION_KIND_CONSOLE; o->uid = s->credential.uid; o->state = s->state;
        o->members = security_session_members(id);
    } else {
        o->uid = self_uid;   /* sessionless: kind 0 */
    }
}
int security_credential_attach(struct process *p, const struct ciuki_credential *c)
{
    int err = remote_credential_template(c);
    if (err) return err;
    if (!p || p->published || p->state != PROC_PREPARING || !p->subject || p->subject->refs != 1 || p->threads)
        return -EINVAL;
    if (p->subject->session) { p->subject->session->refs--; p->subject->session = 0; }
    p->subject->credential = *c;
    /* Cross-credential cwd and descriptors are never inherited (the remote
     * spawn hands its pipes over afterwards, channel_endpoint_handoff). */
    for (unsigned i = 0; i < CIUKI_OPEN_MAX; i++) {
        struct proc_object *o = p->fds[i].object;
        p->fds[i] = (struct proc_fd){ 0 };
        if (o) {
            if (channel_fd_closed) channel_fd_closed(p,o);
            o->release(o);
        }
    }
    void *cwd = p->cwd;
    p->cwd = 0;
    if (cwd && p->cwd_release) p->cwd_release(cwd);
    p->cwd_retain = 0;
    p->cwd_release = 0;
    return security_process_live(p) ? 0 : -EACCES;
}
static int profile_template(const struct ciuki_security_profile *p, uint32_t uid)
{
    if (p->version != 1) return -EOPNOTSUPP;
    if (p->size != 112 || p->uid != uid || p->flags || p->reserved ||
        !(p->volume_id_lo | p->volume_id_hi) ||
        !(p->owner_key_lo | p->owner_key_hi) ||
        !(p->owner_generation_lo | p->owner_generation_hi) ||
        !p->path_bytes || p->path_bytes > 64) return -EINVAL;
    for (unsigned i = 0; i < 64; i++) {
        if (i < p->path_bytes - 1) { if (!p->path[i]) return -EINVAL; }
        else if (p->path[i]) return -EINVAL;
    }
    /* Syntax alone grants nothing: session creation still independently
     * verifies this complete descriptor through security_owner_verify. */
    if(nl_name_native_root(p->path) || nl_legacy_profile_id(p->path,NULL)) return 0;
    /* k02 resolves retained G32 numeric roots as well as the new u<hex> form. */
    static const char prefix[] = "/Windows/Profiles/";
    unsigned n = sizeof(prefix) - 1;
    if (memcmp(p->path, prefix, n)) return -EINVAL;
    if (p->path[n] == 'u') {
        if (p->path_bytes != n + 10) return -EINVAL;
        for (unsigned i = n + 1; i < n + 9; i++)
            if (!((p->path[i] >= '0' && p->path[i] <= '9') ||
                  (p->path[i] >= 'a' && p->path[i] <= 'f'))) return -EINVAL;
    } else {
        if (p->path_bytes <= n + 1) return -EINVAL;
        for (unsigned i = n; i < p->path_bytes - 1; i++)
            if (p->path[i] < '0' || p->path[i] > '9') return -EINVAL;
    }
    return 0;
}
static int session_reserve(const struct ciuki_credential *c,
                           const struct ciuki_security_profile *p, uint32_t *id)
{
    struct security_session *slot = 0;
    unsigned free_slots = 0, transient_held = 0;
    for (unsigned i = 0; i < CIUKI_SECURITY_SESSION_MAX; i++) {
        struct security_session *s = &security_sessions[i];
        if (s->state == CIUKI_SECURITY_SESSION_ACTIVE || s->state == CIUKI_SECURITY_SESSION_CLOSING)
            return -EBUSY;
        if (!s->state) { slot = s; free_slots++; }
        /* A DEAD record still referenced by an ordinary holder (a DOS
         * identity being released, a channel peer, a settings store) goes
         * away by itself; one held by a forced-end leftover may not. */
        else if (!(secure_session_leftover && secure_session_leftover(s->credential.session_id))) transient_held++;
    }
    if (session_high_water == UINT32_MAX) return -EAGAIN;
    /* fx-sessionr3 (re-review C): no reserve. Outstanding leftovers past
     * their limits, or a table whose only non-free records are held by
     * leftovers, refuse until restart (ENOSPC, "restart required"); a table
     * filled by ordinary holders answers EBUSY and LOGON retries. */
    int admit = secure_session_admit ? secure_session_admit(free_slots, transient_held) :
        !free_slots ? (transient_held ? -EBUSY : -ENOSPC) : 0;
    if (admit) return admit;
    if (!slot) return -EAGAIN;
    slot->credential = *c;
    slot->credential.session_id = ++session_high_water;
    slot->profile = *p;
    slot->bootstrap = false;
    slot->generation = 1;
    slot->console = boot_console;
    slot->console.session_id = session_high_water;
    slot->console.session_generation = 1;
    slot->console.authentication_required = 0;
    slot->initial_activation = true;
    slot->created_ms = g_ticks;
    slot->state = CIUKI_SECURITY_SESSION_ACTIVE;
    *id = session_high_water;
    return 0;
}
static int security_session_create_for(struct process *caller, const struct ciuki_credential *c,
                                       const struct ciuki_security_profile *p, uint32_t *id)
{
    int err = credential_template(c);
    if (!err) err = profile_template(p, c->uid);
    if (!err) err = security_owner_verify ? security_owner_verify(p) : -EIO;
    if (!err && caller && (!security_process_live(caller) || caller->state != PROC_LIVE)) err = -EACCES;
    return err ? err : session_reserve(c, p, id);
}
int security_session_create(const struct ciuki_credential *c,
                            const struct ciuki_security_profile *p, uint32_t *id)
{ return security_session_create_for(0, c, p, id); }
int security_session_attach(struct process *p, uint32_t id)
{
    struct security_session *s = session_find(id);
    if (!s || s->state != CIUKI_SECURITY_SESSION_ACTIVE) return -ESRCH;
    if (!p || p->published || p->state != PROC_PREPARING || !p->subject || p->subject->refs != 1 || p->threads)
        return -EINVAL;
    if (s->refs == UINT32_MAX) return -EAGAIN;
    if (p->subject->session) p->subject->session->refs--;
    p->subject->session = s;
    p->subject->credential = s->credential;
    s->refs++;
    /* Cross-credential cwd and descriptors are never inherited. */
    for (unsigned i = 0; i < CIUKI_OPEN_MAX; i++) {
        struct proc_object *o = p->fds[i].object;
        p->fds[i] = (struct proc_fd){ 0 };
        if (o) {
            if (channel_fd_closed) channel_fd_closed(p,o);
            o->release(o);
        }
    }
    void *cwd = p->cwd;
    p->cwd = 0;
    if (cwd && p->cwd_release) p->cwd_release(cwd);
    p->cwd_retain = 0;
    p->cwd_release = 0;
    return security_process_live(p) ? 0 : -EACCES;
}
bool security_session_bootstrap(uint32_t id)
{
    struct security_session *s = id ? session_find(id) : 0;
    return s && s->bootstrap && s->state == CIUKI_SECURITY_SESSION_ACTIVE;
}
int security_session_profile(uint32_t id, struct ciuki_security_profile *out)
{
    struct remote_session *r = remote_find(id);   /* fx-sshcmd: the remote administrator's committed profile */
    if (r) {
        if (r->state != CIUKI_SECURITY_SESSION_ACTIVE) return -ESRCH;
        *out = r->profile;
        return 0;
    }
    struct security_session *s = session_find(id);
    if (!s || s->state != CIUKI_SECURITY_SESSION_ACTIVE) return -ESRCH;
    *out = s->profile;
    return 0;
}
/* fx-instacc round 5 (D1): the committed profile a transient path-check
 * subject carries (native_namespace.c native_layout_map); -ESRCH for every
 * other subject (their profile is their session's). */
int security_subject_home(const struct security_subject *s, struct ciuki_security_profile *out)
{
    if (!s || !out || !s->home) return -ESRCH;
    if (s->home->uid != s->credential.uid) return -EACCES;
    *out = *s->home;
    return 0;
}
int security_session_query(struct process *caller, uint32_t id, uint32_t *state)
{
    if (!id || id > session_high_water) return -ESRCH;
    struct security_session *s = session_find(id);
    const struct ciuki_credential *c = security_credential(caller);
    struct remote_session *r = remote_find(id);   /* fx-sshcmd */
    if (r) {
        if (!security_system(caller) && (!c || (!security_admin(caller) && c->session_id != id))) return -EACCES;
        *state = r->state;
        return 0;
    }
    if (!security_system(caller) && (!s || !c ||
        (!security_admin(caller) && c->session_id != id))) return -EACCES;
    *state = s ? s->state : CIUKI_SECURITY_SESSION_DEAD;
    return 0;
}
/* fx-reboot-busy: the user of a session, active or one of the last ended
 * (LOGON carries out an ended session's Restart/Shut Down; core/power.c
 * checks that user's shutdown right). */
#define ENDED_CREDENTIALS 8u
static struct { uint32_t id; struct ciuki_credential credential; } ended_credentials[ENDED_CREDENTIALS];
static unsigned ended_credential_next;
int security_session_credential(uint32_t id, struct ciuki_credential *out)
{
    if (!id || !out) return -ESRCH;
    struct security_session *s = session_find(id);
    if (s) { *out = s->credential; return 0; }
    struct remote_session *r = remote_find(id);   /* fx-sshcmd */
    if (r) { *out = r->credential; return 0; }
    for (unsigned i = 0; i < ENDED_CREDENTIALS; i++)
        if (ended_credentials[i].id == id) { *out = ended_credentials[i].credential; return 0; }
    return -ESRCH;
}
static void session_remember(const struct security_session *s)
{
    uint32_t id = s->credential.session_id;
    for (unsigned i = 0; i < ENDED_CREDENTIALS; i++) if (ended_credentials[i].id == id) return;
    unsigned slot = ended_credential_next++ % ENDED_CREDENTIALS;
    ended_credentials[slot].id = id; ended_credentials[slot].credential = s->credential;
}
/* fx-sshfix L4: the reason a REMOTE session ended through this path is
 * its caller's: power_end.c at shut down, LOGON's operation 6 otherwise. */
static int session_end_as(uint32_t id, bool begin, uint32_t *state, const char *remote_reason);
int security_session_end(uint32_t id, bool begin, uint32_t *state)
{ return session_end_as(id, begin, state, "system shut down"); }
static int session_end_as(uint32_t id, bool begin, uint32_t *state, const char *remote_reason)
{
    if (!id || id > session_high_water) return -ESRCH;
    struct remote_session *r = remote_find(id);
    if (r) {   /* fx-sshcmd: a REMOTE session (power_end.c ends every session at shut down) */
        if (begin) remote_end(r, remote_reason);
        r = remote_find(id);
        *state = r ? r->state : CIUKI_SECURITY_SESSION_DEAD;
        return 0;
    }
    struct security_session *s = session_find(id);
    if (!s) { *state = CIUKI_SECURITY_SESSION_DEAD; return 0; }
    if (begin && s->state == CIUKI_SECURITY_SESSION_ACTIVE) {
        s->state = CIUKI_SECURITY_SESSION_CLOSING;
        s->initial_activation = false;
        s->console.restore_cookie_lo = s->console.restore_cookie_hi = 0;
        if (s->generation != UINT32_MAX) s->generation++;
        session_conceal(s);
        session_controls_close(s);
        for (unsigned i = 1; i < CIUKI_PROCESS_MAX; i++) {
            struct process *p = proc_reserved_at_slot(i);
            if (p && p->subject && p->subject->session == s) proc_stop(p, 0, 0);
        }
        proc_notify();
    }
    if (s->state == CIUKI_SECURITY_SESSION_CLOSING) {
        bool draining = false;
        unsigned stuck = 0;
        /* fx-sessionr3 (contract "Forced session end and contained
         * leftovers"): past the forced end (security_poll) a member still
         * STOPPING (a thread inside a kernel call that never unwinds) is a
         * contained leftover L1: its subject is revoked and it can never
         * return to user mode. A LIVE or PREPARING member never is. */
        for (unsigned i = 1; i < CIUKI_PROCESS_MAX; i++) {
            struct process *p = proc_reserved_at_slot(i);
            if (!p || !p->subject || p->subject->session != s || p->state == PROC_ZOMBIE) continue;
            if (s->end_forced && p->state == PROC_STOPPING) stuck++;
            else draining = true;
        }
        /* sec-k07: DOS VMs (kernel tasks, not processes) and Win32 session
         * objects/reports are drained by PID 1; nonblocking query here. */
        if (!s->end_forced && secure_session_retained && secure_session_retained(id)) draining = true;
        /* fx-sessionr3: a forced end still waits for containment. Every DOS
         * VM of the session must be stopped, out of the full screen, without
         * input focus and revoked (L2); retained Win32 objects (L3) and the
         * resources of contained VMs are counted, not waited for. */
        if (s->end_forced && secure_session_uncontained && secure_session_uncontained(id)) draining = true;
        /* Unpublished children fence admission. Revoked subject snapshots
         * retain the DEAD record but cannot keep an old desktop executing.
         * A console fence that never completes (a display that cannot show
         * a neutral picture) keeps the session CLOSING: fail closed. */
        if (!draining && !s->fence_pending && !s->fencing && !s->constructing && !s->dead_transition) {
            /* fx-sessionr3 G: the detach below may yield (grant_release ->
             * fbdev_scanout_home takes the presenter mutex). Mark the
             * transition first so a concurrent END_COLLECT cannot run it a
             * second time, and keep the record referenced across the yield. */
            s->dead_transition = true;
            if (s->end_forced && stuck && grants_session_detach && s->refs != UINT32_MAX) {
                s->refs++;
                for (unsigned i = 1; i < CIUKI_PROCESS_MAX; i++) {
                    struct process *p = proc_reserved_at_slot(i);
                    if (!p || !p->subject || p->subject->session != s || p->state != PROC_STOPPING) continue;
                    unsigned detached = grants_session_detach(p, id);
                    if (detached && klog) klog("[security] session %u leftover pid=%u grants detached=%u", id, p->pid, detached);
                }
                s->refs--;
            }
            /* Counted before release: the backend's drain record holds the
             * DOS/Win32 split of its last pass. */
            if (s->end_forced && secure_session_leaked) secure_session_leaked(id, stuck);
            s->state = CIUKI_SECURITY_SESSION_DEAD;
            boot_console = s->console;
            boot_console.session_id = boot_console.session_generation = 0;
            boot_console.authentication_required = 0;
            boot_console.restore_cookie_lo = boot_console.restore_cookie_hi = 0;
            /* sec-k07: the backend releases kernel-held endpoints whose last
             * subject reference may be this session's; keep the record alive
             * until its state has been reported. */
            if (security_grants && security_grants->release && s->refs != UINT32_MAX) {
                s->refs++;
                security_grants->release(id);
                s->refs--;
            }
            s->dead_transition = false;
        }
    }
    *state = s->state;
    if (s->state == CIUKI_SECURITY_SESSION_DEAD) session_remember(s);
    if (s->state == CIUKI_SECURITY_SESSION_DEAD && !s->refs) memset(s, 0, sizeof(*s));
    return 0;
}

/* One interim interactive identity, minted internally, never a token setter.
 * Replaced by the trusted logon gate in sec-user-03. */
int security_bootstrap_desktop(struct process *p)
{
    if (!p || p->published || p->state != PROC_PREPARING || !p->subject || p->subject->refs != 1 || p->threads)
        return -EINVAL;
    for (unsigned i = 0; i < CIUKI_SECURITY_SESSION_MAX; i++)
        if (security_sessions[i].state == CIUKI_SECURITY_SESSION_ACTIVE && security_sessions[i].bootstrap)
            return security_session_attach(p, security_sessions[i].credential.session_id);
    struct ciuki_credential c = { .version = 1, .size = 64, .uid = 1000,
        .primary_gid = 545, .group_count = 2, .groups = {544, 545}, .flags = CIUKI_CRED_INTERACTIVE };
    struct ciuki_security_profile profile = { .version = 1, .size = 112, .uid = 1000 };
    /* sec-own: once OWNER has committed uid 1000's profile (CiukiUser on a
     * ready image, Setup's first administrator), the interim session carries
     * that committed descriptor; until then it has none (k05 legacy stores). */
    extern int owner_system_profile(uint32_t, struct ciuki_security_profile *) __attribute__((weak));
    struct ciuki_security_profile committed;
    if (owner_system_profile && !owner_system_profile(1000, &committed) &&
        !profile_template(&committed, 1000) && security_owner_verify && !security_owner_verify(&committed)) profile = committed;
    /* end sec-own */
    uint32_t id;
    int err = session_reserve(&c, &profile, &id);
    if (!err) session_find(id)->bootstrap = true;
    return err ? err : security_session_attach(p, id);
}

/* Role metadata is assigned only by fixed internal preparation paths. Public
 * spawn inherits the credential, never role or service generations. */
uint32_t security_role(const struct process *p) { return p && p->subject ? p->subject->role : 0; }
uint32_t security_process_generation(const struct process *p) { return p && p->subject ? p->subject->process_generation : 0; }
uint32_t security_role_generation(const struct process *p) { return p && p->subject ? p->subject->role_generation : 0; }
uint32_t security_subject_role(const struct security_subject *s) { return s ? s->role : 0; }
uint32_t security_subject_pid(const struct security_subject *s) { return s ? s->pid : 0; }
uint32_t security_subject_process_generation(const struct security_subject *s) { return s ? s->process_generation : 0; }
bool security_logon(const struct process *p)
{ return security_system(p) && security_role(p) == CIUKI_SECURITY_ROLE_LOGON && security_process_live(p); }
/* fx-ota ssh: the SSH service's lineage (the SYSTEM service and its
 * per-connection sessions, then the remote shell and the programs it starts,
 * which run under the authenticated administrator's own credential) may ask
 * for the reboot/shutdown and the screen snapshot, as an administrator at the
 * console may. Every hop must be a live administrator or SYSTEM process and
 * the chain must reach the SYSTEM role process: a standard or Guest
 * credential never inherits the authority, and only the SYSTEM hops may start
 * a remote session (CIUKI_SECURITY_SPAWN_REMOTE, spawn.c). */
static const struct process *lineage_parent(const struct process *p)
{
    if (!p->ppid) return 0;
    for (unsigned i = 1; i < CIUKI_PROCESS_MAX; i++) {
        const struct process *q = proc_reserved_at_slot(i);
        if (q && q->pid == p->ppid && q->state == PROC_LIVE) return q;
    }
    return 0;
}
bool security_sshd_lineage(const struct process *p)
{
    /* Each hop is a live SYSTEM process (the service, its per-connection
     * session) or an administrator-credential process started by the remote
     * spawn (the shell and what it runs); the chain must reach the role. */
    for (unsigned depth = 0; p && depth < 4; depth++) {
        if (!security_process_live(p) || !security_admin(p)) return false;
        if (security_system(p) && security_role(p) == CIUKI_SECURITY_ROLE_SSHD) return true;
        p = lineage_parent(p);
    }
    return false;
}
bool security_subject_ssh_profile(const struct security_subject *s)
{
    if (!security_subject_live(s)) return false;
    struct process *p=proc_find(security_subject_pid(s));
    return p && p->subject==s && security_system(p) &&
        !security_credential(p)->session_id && security_sshd_lineage(p);
}
const char *security_role_image(uint32_t role)
{
    static const char *const paths[] = {0, "/System/Services/logon", "/System/Services/logon-ui",
        "/System/Services/accounts", 0, "/System/Services/registry", "/Programs/desktop",
        "/System/Win32/w32srv", "/Programs/setup", "/System/Services/sshd", "/System/Services/printbroker"};
    return role < ARRAY_SIZE(paths) ? paths[role] : 0;
}
static struct process *role_process(uint32_t role, uint32_t session, bool preparing)
{
    for (unsigned i=1; i<CIUKI_PROCESS_MAX; i++) {
        struct process *p=proc_reserved_at_slot(i);
        const struct ciuki_credential *c=security_credential(p);
        if (c && c->session_id==session && security_role(p)==role && security_process_live(p) &&
            (p->state==PROC_LIVE || (preparing && p->state==PROC_PREPARING))) return p;
    }
    return 0;
}
int security_role_prepare(struct process *parent, struct process *child, uint32_t role, const char *image)
{
    const char *fixed=security_role_image(role);
    if (!fixed || !image || strncmp(image,fixed,strlen(fixed)+1)) return -EACCES;
    if (!child || child->published || child->state!=PROC_PREPARING || !child->subject ||
        child->subject->role || child->subject->refs!=1) return -EINVAL;
    const struct ciuki_credential *c=security_credential(child);
    bool user=role==CIUKI_SECURITY_ROLE_DESKTOP || role==CIUKI_SECURITY_ROLE_W32SRV;
    if (user) {
        if (!security_logon(parent) || !c->session_id) return -EPERM;
    } else {
        if (parent!=proc_supervisor() || child->ppid!=parent->pid || !security_system(child)) return -EPERM;
        if (role==CIUKI_SECURITY_ROLE_SETUP && (!&g_boot || !setup_mode_parse(g_boot.flags,g_boot.options,sizeof(g_boot.options)))) return -EPERM;
    }
    if (role_process(role,c->session_id,true)) return -EBUSY;
    if (role_generations[role]==UINT32_MAX) return -EAGAIN;
    child->subject->role=role;
    child->subject->role_generation=++role_generations[role];
    return 0;
}
static uint32_t service_role(uint32_t service)
{
    static const uint32_t roles[]={0,3,3,4,5,1,7,6,CIUKI_SECURITY_ROLE_PRINT};
    return service<ARRAY_SIZE(roles) ? roles[service] : 0;
}
/* fx-sshcmd: the console session the console bridge (SERVICE_DESKTOP) of
 * session serves: the session itself when it is an ACTIVE console session,
 * or, for a member of an ACTIVE REMOTE session, the ACTIVE console session
 * of the same user (same-user console bridge). 0 otherwise. */
static uint32_t bridge_console(uint32_t session)
{
    if (!session) return 0;
    struct security_session *s=session_find(session);
    if (s) return s->state==CIUKI_SECURITY_SESSION_ACTIVE ? session : 0;
    struct remote_session *r=remote_find(session);
    if (!r || r->state!=CIUKI_SECURITY_SESSION_ACTIVE) return 0;
    uint32_t id, uid; console_session_active(&id,&uid);
    return id && uid==r->credential.uid ? id : 0;
}
struct process *security_service_server(uint32_t service, uint32_t session)
{
    if (service==CIUKI_SECURITY_SERVICE_OWNER) return proc_supervisor();
    if (service==CIUKI_SECURITY_SERVICE_DESKTOP) {
        uint32_t console=bridge_console(session);
        return console ? role_process(CIUKI_SECURITY_ROLE_DESKTOP,console,false) : 0;
    }
    uint32_t role=service_role(service);
    return role ? role_process(role,service==6 ? session : 0,false) : 0;
}
struct process *security_session_desktop(uint32_t session)
{ return session ? role_process(CIUKI_SECURITY_ROLE_DESKTOP,session,false) : 0; }
bool security_roles_active(void) { return role_generations[CIUKI_SECURITY_ROLE_LOGON]!=0; }
int security_service_allowed(const struct process *p, uint32_t service)
{
    if (!security_process_live(p)) return -EACCES;
    uint32_t r=security_role(p);
    switch (service) {
    case 1: return security_system(p) && (r==1 || r==2) ? 0 : -EPERM;
    case 2: case 4: return 0;
    case 3: return security_system(p) && (r==3 || r==8) ? 0 : -EPERM;
    case 5: return (security_system(p) && (r==2 || r==3)) ||
        (r==6 && security_credential(p)->session_id) ? 0 : -EPERM;
    case 6: return security_credential(p)->session_id ? 0 : -EACCES;
    case CIUKI_SECURITY_SERVICE_DESKTOP: {
        /* fx-sshcmd: a member of the console session, or of a REMOTE session
         * of the console session's own user (PsExec -i style: the program
         * starts in the interactive session of that user only). */
        const struct ciuki_credential *c=security_credential(p);
        uint32_t console=bridge_console(c->session_id);
        /* fx-sshfix L5: never while the trusted gate is up (locked, the
         * logon, unlock or Ctrl+Alt+Del screen). Only the client is
         * refused: the desktop keeps listening (security_service_server)
         * and refuses a request already connected (console_bridge.c). */
        if (console && console_session_state(session_find(console))==CIUKI_SECURITY_CONSOLE_USER) return 0;
        const char *why=console ? "the console is locked or at the logon screen" : !c->session_id ? "no session" :
            remote_find(c->session_id) ? "the console session belongs to another user or nobody is logged on" : "not an active session";
        if (klog && audit_allowed(&bridge_audit_limit))   /* fx-sshfix L4: any process can cause it */
            klog("[security] console bridge refused: uid=%u session=%u pid=%u: %s",c->uid,c->session_id,p->pid,why);
        return -EACCES;
    }
    case CIUKI_SECURITY_SERVICE_PRINT: {
        /* fx-pointprint continuation 17: any live process of a console session. The broker itself refuses Guest from
         * the kernel-retained credential; the consent record (operation 25) is what authorizes an installation. */
        const struct ciuki_credential *c=security_credential(p);
        return c->session_id && session_find(c->session_id) ? 0 : -EACCES;
    }
    default: return -EINVAL;
    }
}
int security_subject_acquire_endpoint(struct process *p, int32_t fd, uint32_t generation,
                                      struct security_subject **out)
{
    if (!out) return -EINVAL;
    struct security_subject *s=kzalloc(sizeof(*s));
    if (!s) return -ENOMEM;
    int err=channel_peer_get ? channel_peer_get(p,fd,&s->peer) : -EBADF;
    if (!err && generation!=s->peer.generation) err=-EAGAIN;
    if (!err && !channel_peer_live(&s->peer)) err=-ESRCH;
    if (!err) err=security_subject_get(s->peer.subject);
    if (err) { if (s->peer.endpoint) channel_peer_put(&s->peer); kfree(s); return err; }
    struct security_subject *origin=s->peer.subject;
    s->credential=origin->credential;
    s->pid=origin->pid; s->process_generation=origin->process_generation;
    s->role=origin->role; s->role_generation=origin->role_generation;
    s->origin=origin; s->refs=1; s->live=true;
    *out=s;
    return 0;
}
int security_subject_same_link(const struct security_subject *a, const struct security_subject *b)
{
    if (!a || !b || !a->origin || !b->origin || !a->peer.endpoint || !b->peer.endpoint)
        return -EACCES;
    /* The leases pin both endpoint and origin, so neither identity can be
     * recycled beneath this comparison. No allocation, wait or callback. */
    if (!security_subject_live(a) || !security_subject_live(b)) return -ESRCH;
    return a->origin == b->origin && a->pid == b->pid &&
        a->process_generation == b->process_generation &&
        a->role_generation == b->role_generation &&
        a->peer.endpoint == b->peer.endpoint && a->peer.subject == b->peer.subject &&
        a->peer.generation == b->peer.generation;
}
int security_subject_check(const struct security_subject *s, uint32_t action, uint32_t scope)
{
    if (!s) return -EACCES;
    if (!security_subject_live(s)) return -ESRCH;
    if (scope && s->credential.session_id!=scope) return -EACCES;
    uint32_t service=action>>16, op=action&65535u, r=s->role;
    if (!service) return action ? -EINVAL : 0;
    if (!s->origin || !channel_peer_service || channel_peer_service(&s->peer)!=service) return -EACCES;
    /* sec-own: OWNER query operations 8..14 (fs/owner_system.h). */
    if (!op || (service==2 && op>13) || (service==3 && op>14)) return -EOPNOTSUPP;
    /* fx-bc-st2: ACCOUNTS 10..13 are the ST-14 recovery capture, REGISTRY only. */
    if (service==2 && op>=10 && r!=CIUKI_SECURITY_ROLE_REGISTRY) return -EPERM;
    /* sec-user-04: AUTH ENROLL_SOURCE=8 (LOGON), LOGON ENROLL_SOURCE=10 (LOGON_UI). */
    if (service==1) return r==1 ? (op>=1 && op<=8 ? 0 : -EOPNOTSUPP) :
        r==2 && op==1 ? 0 : -EPERM;
    if (service==5) {
        if ((r==3 && op==1) || (r==2 && (op==2 || op==3 || op==4 || op==6 || op==7 || op==8 || op==10)) ||
            (r==6 && (op==5 || op==9) && scope && s->credential.session_id==scope)) return 0; /* sec-user-03: 8, 9 */
        return -EPERM;
    }
    if (service==3 && r!=3 && r!=8) return -EPERM;
    return service>=2 && service<=CIUKI_SECURITY_SERVICE_PRINT ? 0 : -EINVAL;
}
uint32_t security_session_generation(uint32_t id)
{ struct security_session *s=session_find(id); return s ? s->generation : remote_find(id) ? 1u : 0; }
void security_set_grant_ops(const struct security_grant_ops *ops) { security_grants=ops; }
int security_trusted_prepare(struct process *p)
{
    if (security_role(p)!=CIUKI_SECURITY_ROLE_LOGON_UI) return -EPERM;
    int err=security_grants && security_grants->trusted ? security_grants->trusted(p) : -EIO;
    if (!err) for (unsigned i=0;i<CIUKI_OPEN_MAX;i++) if (p->fds[i].object) {
        p->fds[i].object->inheritable=false;
        p->fds[i].flags|=FD_CLOEXEC;
    }
    return err;
}
static int console_advance(struct ciuki_security_console *c, bool enter)
{
    if (c->console_epoch==UINT32_MAX || c->console_generation==UINT32_MAX ||
        c->grant_generation==UINT32_MAX || (enter && c->authentication_epoch==UINT32_MAX)) return -EAGAIN;
    c->console_epoch++; c->console_generation++; c->grant_generation++;
    if (enter) c->authentication_epoch++;
    return 0;
}
static void session_conceal(struct security_session *s)
{
    uint32_t flags=irq_save();
    s->console.state=CIUKI_SECURITY_CONSOLE_TRUSTED;
    s->initial_activation=false;
    s->console.restore_cookie_lo=s->console.restore_cookie_hi=0;
    /* An unpublished/no-grant session has nothing to fence. Keep a failed
     * device fence in CLOSING; a later logon must not reuse that console. */
    if (!s->launches[0].state && !s->launches[1].state && !s->constructing) { irq_restore(flags); return; }
    s->fence_pending=true;
    if (s->fencing) { irq_restore(flags); return; }
    s->fencing=true; s->refs++;
    int err=security_grants && security_grants->conceal ?
        security_grants->conceal(s->credential.session_id,s->console.grant_generation) : -EIO;
    s->refs--; s->fencing=false;
    if (!err) s->fence_pending=false;
    irq_restore(flags);
}
static void security_role_stopping(struct process *p)
{
    uint32_t role=security_role(p);
    if (!role) return;
    /* A failed private preparation retires its reservation, not a live gate. */
    if (!p->published) { p->subject->role=0; return; }
    uint32_t cache_bit=registry_cache_bit(role);
    if (cache_bit) {
        registry_cache_ready&=~cache_bit; registry_cache_writing&=~cache_bit;
        registry_cache_advance();
    }
    if (role_generations[role]!=UINT32_MAX) role_generations[role]++;
    if (role==1 || role==2 || role==3) {
        for (unsigned i=0;i<CIUKI_SECURITY_SESSION_MAX;i++) {
            struct security_session *s=&security_sessions[i];
            if (s->state!=CIUKI_SECURITY_SESSION_ACTIVE) continue;
            session_conceal(s);
            s->console.authentication_required=1;
            (void)console_advance(&s->console,true);
            s->console.restore_cookie_lo=s->console.restore_cookie_hi=0;
            if (s->generation!=UINT32_MAX) s->generation++;
        }
        (void)console_advance(&boot_console,true);
        boot_console.restore_cookie_lo=boot_console.restore_cookie_hi=0;
        console_logon_generation=0;
    }
    if (role==6 || role==7) {
        struct security_session *s=p->subject->session;
        if (s && s->state==CIUKI_SECURITY_SESSION_ACTIVE) {
            if (klog) klog("[security] critical-role role=%s pid=%u session=%u status=%d raw=%d signal=%u action=close-session",
                          role==CIUKI_SECURITY_ROLE_DESKTOP ? "desktop" : "w32srv",p->pid,s->credential.session_id,
                          p->status,p->raw_exit,(uint32_t)p->status&0x7f);
            s->state=CIUKI_SECURITY_SESSION_CLOSING;
            session_conceal(s);
            for (unsigned i=0;i<2;i++) if (s->launches[i].pid==p->pid) {
                s->launches[i].state=CIUKI_SECURITY_LAUNCH_FAILED;
                s->launches[i].error=-ESRCH;
            }
            session_controls_close(s);
            if (s->generation!=UINT32_MAX) s->generation++;
            /* Stop the paired process without recursing into ACTIVE again. */
            for (unsigned i=1;i<CIUKI_PROCESS_MAX;i++) {
                struct process *other=proc_reserved_at_slot(i);
                if (other && other!=p && other->subject && other->subject->session==s) proc_stop(other,0,0);
            }
        }
    }
}
static int console_enter_locked(struct process *logon, uint32_t id, const struct ciuki_security_console *in,
                         struct ciuki_security_console *out, bool physical)
{
    struct security_session *s=id ? session_find(id) : 0;
    if (!id) {
        for (unsigned i=0;i<CIUKI_SECURITY_SESSION_MAX;i++)
            if (security_sessions[i].state==CIUKI_SECURITY_SESSION_ACTIVE ||
                security_sessions[i].state==CIUKI_SECURITY_SESSION_CLOSING) return -EBUSY;
        if (in->session_generation || in->reason!=4) return -EINVAL;
    } else if (!s || s->state!=CIUKI_SECURITY_SESSION_ACTIVE) return -ESRCH;
    else if (in->session_generation!=s->generation) return -EAGAIN;
    struct ciuki_security_console *c=s ? &s->console : &boot_console;
    if (s && physical) s->attention_reason=in->reason;
    if (!physical && physical_attention_waiting()) return -EBUSY;
    if (s && s->fencing) return -EBUSY;
    uint32_t binding=security_role_generation(logon);
    uint32_t required=c->authentication_required || (in->reason!=4);
    if (!physical && (!s || !s->attention_reason) && c->state==1 && c->reason==in->reason && required==c->authentication_required &&
        binding && console_logon_generation==binding && (c->restore_cookie_lo || c->restore_cookie_hi)) {
        *out=*c; out->session_generation=s ? s->generation : 0; return 0;
    }
    /* Conceal first, including exhaustion/fence failure; never expose on error. */
    c->state=1; c->authentication_required=required;
    c->restore_cookie_lo=c->restore_cookie_hi=0;
    if (s) s->initial_activation=false;
    uint32_t epoch_before=c->console_epoch, auth_before=c->authentication_epoch;
    if (s) { s->refs++; s->fencing=true; s->fence_pending=true; }
    int fence=security_grants && security_grants->conceal ?
        security_grants->conceal(id,c->grant_generation) : -EIO;
    if (s) { s->refs--; s->fencing=false; if (!fence) s->fence_pending=false; }
    if ((logon && (!security_logon(logon) || logon->state!=PROC_LIVE ||
         security_role_generation(logon)!=binding)) ||
        (s && s->state!=CIUKI_SECURITY_SESSION_ACTIVE) ||
        c->console_epoch!=epoch_before || c->authentication_epoch!=auth_before) return -EAGAIN;
    c->restore_cookie_lo=c->restore_cookie_hi=0;
    int err=(s && s->generation==UINT32_MAX) || cookie_high_water==UINT64_MAX ?
        -EAGAIN : console_advance(c,true);
    if (err) return err;
    if (s) s->generation++;
    c->reason=in->reason;
    c->session_generation=s ? s->generation : 0;
    console_logon_generation=binding;
    if (fence) return fence;
    uint64_t cookie=++cookie_high_water;
    c->restore_cookie_lo=(uint32_t)cookie; c->restore_cookie_hi=(uint32_t)(cookie>>32);
    if (s) s->attention_reason=0;
    *out=*c;
    return 0;
}
/* sec-user-06: one record per completed trusted-gate transition, also in
 * quiet boots: an entry that issued a fresh restoration cookie (retries
 * that only drained a fence, and idempotent re-entries, write none) and a
 * leave that activated the session. Reasons are the frozen
 * CIUKI_SECURITY_SECURE_* values; no secret or name. */
static const char *console_reason(uint32_t r)
{ return r==1 ? "lock" : r==2 ? "saver" : r==3 ? "resume" : r==4 ? "attention" : "other"; }
static int console_enter(struct process *logon, uint32_t id, const struct ciuki_security_console *in,
                         struct ciuki_security_console *out, bool physical)
{
    uint32_t flags=irq_save();
    uint64_t cookie=cookie_high_water;
    int err=console_enter_locked(logon,id,in,out,physical);
    bool fresh=!err && cookie_high_water!=cookie;
    uint32_t required=fresh ? out->authentication_required : 0;
    irq_restore(flags);
    if (fresh && klog) klog("[security] console enter session=%u reason=%s authentication=%u%s",id,console_reason(in->reason),
                    required,physical ? " physical=1" : "");
    return err;
}
extern bool network_logon_ready(uint32_t) __attribute__((weak));
static bool launch_pair_ready(struct security_session *s)
{ return s->launches[0].state>=2 && s->launches[0].state<=3 && s->launches[1].state>=2 && s->launches[1].state<=3; }
static int console_activate(struct security_session *s)
{
    if (!launch_pair_ready(s) || (network_logon_ready && !network_logon_ready(s->credential.session_id))) return -EBUSY;
    if (s->fencing || s->fence_pending || s->attention_reason || physical_attention_waiting()) return -EBUSY;
    if (s->generation==UINT32_MAX || s->console.console_epoch==UINT32_MAX ||
        s->console.console_generation==UINT32_MAX || s->console.grant_generation==UINT32_MAX) return -EAGAIN;
    if (!security_grants || !security_grants->activate) return -EIO;
    int err=security_grants->activate(s->credential.session_id,s->console.grant_generation+1);
    if (err) { session_conceal(s); return err; }
    /* activate is nonblocking; this commit interval cannot yield. */
    (void)console_advance(&s->console,false);
    s->generation++;
    s->console.session_generation=s->generation;
    s->console.state=2; s->console.authentication_required=0;
    s->console.restore_cookie_lo=s->console.restore_cookie_hi=0;
    s->initial_activation=false;
    s->launches[0].state=s->launches[1].state=3;
    return 0;
}
int security_console_attention(uint32_t reason)
{
    if (reason!=CIUKI_SECURITY_SECURE_ATTENTION && reason!=CIUKI_SECURITY_SECURE_RESUME) return -EINVAL;
    struct process *logon=role_process(1,0,false);
    for (unsigned i=0;i<CIUKI_SECURITY_SESSION_MAX;i++) {
        struct security_session *s=&security_sessions[i];
        if (s->state!=1) continue;
        struct ciuki_security_console in={.reason=reason,.session_generation=s->generation}, out;
        int err=console_enter(logon,s->credential.session_id,&in,&out,true);
        if (logon) kwait_wake_all(&logon->changed);
        proc_notify();
        return err;
    }
    struct ciuki_security_console in={.reason=CIUKI_SECURITY_SECURE_ATTENTION},out;
    int err=console_enter(logon,0,&in,&out,true);
    if (logon) kwait_wake_all(&logon->changed);
    proc_notify();
    return err;
}
static int console_leave_locked(struct process *p, uint32_t id, const struct ciuki_security_console *in,
                         struct ciuki_security_console *out)
{
    if (!id) return -EACCES;
    struct security_session *s=session_find(id);
    if (!s || s->state!=1) return -ESRCH;
    if (s->console.state!=CIUKI_SECURITY_CONSOLE_TRUSTED) return -EAGAIN;
    struct ciuki_security_console expected=s->console;
    expected.session_generation=s->generation; expected.state=0;
    if (console_logon_generation!=security_role_generation(p) ||
        !(in->restore_cookie_lo|in->restore_cookie_hi) || memcmp(in,&expected,sizeof(*in))) return -EAGAIN;
    /* The registered LOGON alone consumes the matching AUTH_OUTCOME. Neither
     * desktop nor UI has a syscall field that can manufacture that proof. */
    int err=console_activate(s);
    if (!err) *out=s->console;
    return err;
}
static int console_leave(struct process *p, uint32_t id, const struct ciuki_security_console *in,
                         struct ciuki_security_console *out)
{
    uint32_t flags=irq_save();
    int err=console_leave_locked(p,id,in,out);
    irq_restore(flags);
    if (!err && klog) klog("[security] console leave session=%u",id);   /* sec-user-06 */
    return err;
}
static void launch_fds_clear(struct ciuki_security_launch *l)
{
    l->control_fd=l->child_ready_fd=l->child_console_fd=l->child_display_fd=l->child_input_fd=l->child_service_fd=-1;
}
static void session_controls_close(struct security_session *s)
{
    for (unsigned i=0;i<2;i++) {
        struct proc_object *o=s->control_objects[i];
        struct security_subject *controller=s->controllers[i];
        s->control_objects[i]=0; s->controllers[i]=0;
        for (unsigned j=0;j<5;j++) {
            struct proc_object *child=s->child_objects[i][j];
            s->child_objects[i][j]=0;
            if (child) child->release(child);
        }
        if (!o) { launch_fds_clear(&s->launches[i]); continue; }
        struct process *p=proc_find(security_subject_pid(controller));
        int32_t fd=s->launches[i].control_fd;
        if (p && p->subject==controller && p->fds && fd>=0 && fd<CIUKI_OPEN_MAX && p->fds[fd].object==o && desktop_close)
            desktop_close(p,fd);
        o->release(o);
        security_subject_put(controller);
        launch_fds_clear(&s->launches[i]);
    }
}
static void launch_failed(struct security_session *s, unsigned which, int error)
{
    struct ciuki_security_launch *l=&s->launches[which];
    l->state=4; l->error=error;
    launch_fds_clear(l);
    uint32_t state;
    (void)security_session_end(s->credential.session_id,true,&state);
}
void security_tick(void)
{
    /* The reaper otherwise sleeps when no process exits; readiness and
     * reassembly deadlines must not depend on a cooperative LOGON poll.
     * fx-fsload: the PIT queues this every 100 ticks (pic_pit.c). */
    proc_notify();
}
/* fx-sessionr2 (fx-shutdownfix gap 4), amended by fx-sessionr3 (contract
 * "Forced session end and contained leftovers"): a session the kernel never
 * finishes draining must still end. Windows 98 asks each program to end and
 * ends the ones that do not (ExitWindowsEx: WaitToKillAppTimeout 20000 ms,
 * then HungAppTimeout 5000 ms, docs/validation/fx-reboot-busy.md); the
 * resources of an ended Win32 program are freed with it (Resource Kit
 * ch. 25, wrkc25_5.htm). SESSION_END_KILL_MS after the session entered
 * CLOSING every member still LIVE or PREPARING is killed (SIGKILL, as
 * power_end.c kill_rest). END_BEGIN already made every member STOPPING,
 * where proc_stop returns at once (fx-sessionr3 review finding 5), so the
 * same step interrupts and wakes again every thread still inside a kernel
 * call (proc_stop_reinterrupt). SESSION_END_HUNG_MS later the end is
 * forced: contained leftovers (STOPPING members, stopped DOS VMs whose
 * resources wait for a call, retained Win32 objects) no longer keep the
 * session, which goes DEAD at its next query once every DOS VM is contained
 * and the console fence is done; the leftovers are counted and limit later
 * logons (secure_console.c). Session ids are never reused (session_reserve),
 * so a retained object of the dead session matches no later credential. */
#define SESSION_END_KILL_MS 20000u
#define SESSION_END_HUNG_MS 5000u
static void session_overdue(struct security_session *s)
{
    /* fx-sessionr3: a start at tick 0 (host clocks) must not read as an
     * end overdue by 2^64-1 ms. */
    if (!s->closing_seen) { s->closing_seen=true; s->closing_since=g_ticks; return; }
    uint64_t ms=g_ticks-s->closing_since;
    if (ms<SESSION_END_KILL_MS || s->end_forced) return;
    uint32_t id=s->credential.session_id;
    unsigned left=0;
    for (unsigned i=1;i<CIUKI_PROCESS_MAX;i++) {
        struct process *p=proc_reserved_at_slot(i);
        if (!p || !p->subject || p->subject->session!=s || p->state==PROC_ZOMBIE) continue;
        left++;
        if (s->end_killed) continue;
        unsigned state=(unsigned)p->state;
        bool stopping=p->state==PROC_STOPPING;
        unsigned in_call=0;
        if (!stopping) proc_stop(p,0,SIGKILL);
        else if (proc_stop_reinterrupt) in_call=proc_stop_reinterrupt(p);
        if (klog) klog("[security] session %u end overdue ms=%llu pid=%u process=%s state=%u threads_in_call=%u: %s",id,
                       (unsigned long long)ms,p->pid,p->name[0] ? p->name : "-",state,in_call,
                       stopping ? "still in a kernel call: interrupted again" : "not responding: ended");
    }
    if (!s->end_killed) { s->end_killed=true; proc_notify(); return; }
    if (ms<SESSION_END_KILL_MS+SESSION_END_HUNG_MS) return;
    s->end_forced=true;
    unsigned retained=secure_session_retained ? secure_session_retained(id) : 0;
    unsigned uncontained=secure_session_uncontained ? secure_session_uncontained(id) : 0;
    if (klog) klog("[security] session %u end forced ms=%llu processes=%u retained=%u uncontained=%u fence=%d",id,
                   (unsigned long long)ms,left,retained,uncontained,(int)(s->fence_pending || s->fencing));
    proc_notify();
}
/* fx-sessionr3 E: PID 1 repeats the interruption of a leftover's threads
 * that are still inside a kernel call (secure_console.c leftovers_poll,
 * about every 5 s). Returns those threads; nonblocking. */
unsigned security_session_reinterrupt(uint32_t id, unsigned *processes)
{
    unsigned threads=0, n=0;
    for (unsigned i=1;id && i<CIUKI_PROCESS_MAX;i++) {
        struct process *p=proc_reserved_at_slot(i);
        if (!p || !p->subject || p->subject->credential.session_id!=id || p->state!=PROC_STOPPING) continue;
        n++;
        if (proc_stop_reinterrupt) threads+=proc_stop_reinterrupt(p);
    }
    if (processes) *processes=n;
    return threads;
}
/* fx-sessionr3: the members of a session that are not collected yet, by
 * credential (a DEAD record may already be gone). PID 1's leftover recount
 * (secure_console.c); nonblocking. */
unsigned security_session_members(uint32_t id)
{
    unsigned n=0;
    if (!id) return 0;
    for (unsigned i=1;i<CIUKI_PROCESS_MAX;i++) {
        struct process *p=proc_reserved_at_slot(i);
        if (p && p->subject && p->subject->credential.session_id==id && p->state!=PROC_ZOMBIE) n++;
    }
    return n;
}
void security_poll(void)
{
    if (channel_security_poll) channel_security_poll();
    for (unsigned i=0;i<REMOTE_SLOTS;i++)   /* fx-sshcmd */
        if (remote_sessions[i].state) remote_step(&remote_sessions[i]);
    remote_leftovers_poll();   /* fx-sshfix M1 */
    audit_limit_flush(&remote_audit_limit,remote_now()); audit_limit_flush(&bridge_audit_limit,remote_now());   /* fx-sshfix L4 */
    for (unsigned i=0;i<CIUKI_SECURITY_SESSION_MAX;i++) {
        struct security_session *s=&security_sessions[i];
        if (s->state==CIUKI_SECURITY_SESSION_CLOSING) session_overdue(s);
        if (s->state==CIUKI_SECURITY_SESSION_CLOSING && s->fence_pending) session_conceal(s);
        if (s->state!=1 || s->constructing) continue;
        /* A physical entry can meet an in-flight restore/present fence.
         * Complete it even if LOGON_UI has already consumed ATTENTION.
         * Nonphysical retries reuse a completed cookie rather than retiring
         * it again; LOGON's own successful ENTER also consumes this work. */
        if (s->attention_reason) {
            struct process *logon=role_process(1,0,false);
            struct ciuki_security_console in={.reason=s->attention_reason,.session_generation=s->generation}, out;
            if (logon) (void)console_enter(logon,s->credential.session_id,&in,&out,false);
        }
        for (unsigned j=0;j<2;j++) {
            struct ciuki_security_launch *l=&s->launches[j];
            if (!l->state || l->state==4) continue;
            struct process *p=proc_find(l->pid);
            if (!p || p->state!=PROC_LIVE || security_process_generation(p)!=l->process_generation) {
                launch_failed(s,j,-ESRCH); break;
            }
            if (l->state==1 && g_ticks>=s->deadlines[j]) { launch_failed(s,j,-ETIMEDOUT); break; }
        }
    }
}
int security_launch_resources(struct process *p, struct ciuki_security_launch *l)
{
    if (!security_grants || !security_grants->prepare) return -EIO;
    return security_grants->prepare(p,l->purpose,l);
}
void security_launch_preparation_done(uint32_t id)
{
    struct security_session *s=session_find(id);
    if (!s || !s->constructing) return;
    s->constructing=false; s->refs--;
    if (!s->refs && s->state==CIUKI_SECURITY_SESSION_DEAD) memset(s,0,sizeof(*s));
}
/* sec-user-06: one serial record per published session program, also in
 * quiet boots. On LOGON images PID 1 no longer spawns the desktop, so this
 * is the runner's desktop milestone (scripts/test/run.py, acceptance.py),
 * and it carries the credential the program runs with (contract 10.1
 * SU-01: uid, groups, never SYSTEM). Ids only; no name or secret. */
static void launch_record(const struct security_session *s, unsigned which, const struct process *child)
{
    if (!klog) return;
    const struct ciuki_credential *c=security_credential(child);
    char groups[8*11+2]; unsigned used=0;
    for (unsigned i=0;c && i<c->group_count && i<8;i++) {
        char digits[10]; unsigned n=0; uint32_t v=c->groups[i];
        do { digits[n++]=(char)('0'+v%10); v/=10; } while (v && n<sizeof(digits));
        if (i) groups[used++]=',';
        while (n) groups[used++]=digits[--n];
    }
    if (!used) groups[used++]='-';
    groups[used]=0;
    klog("[security] session %u %s pid=%u pgid=%u uid=%u gid=%u groups=%s",s->credential.session_id,
         which ? "w32srv" : "desktop",child->pid,child->pgid,c ? c->uid : CIUKI_UID_INVALID,
         c ? c->primary_gid : CIUKI_GID_INVALID,groups);
}
static int session_launch(struct process *parent, const struct ciuki_security_launch *in,
                          struct ciuki_security_launch *out, bool poll)
{
    struct security_session *s=session_find(in->session_id);
    if (!s || (s->state!=1 && !(poll && s->state==CIUKI_SECURITY_SESSION_CLOSING))) return -ESRCH;
    if (in->session_generation!=s->generation) return -EAGAIN;
    if (in->purpose<1 || in->purpose>2) return -EINVAL;
    unsigned which=in->purpose-1;
    struct ciuki_security_launch *l=&s->launches[which];
    if (poll) {
        if (!l->state || l->launch_id!=in->launch_id || l->launch_generation!=in->launch_generation) return -EAGAIN;
        if (s->control_objects[which] && s->controllers[which]!=parent->subject &&
            !security_subject_live(s->controllers[which])) {
            int err=security_subject_get(parent->subject);
            if (err) return err;
            int fd=channel_control_install ? channel_control_install(parent,s->control_objects[which]) : -EIO;
            if (fd<0) { security_subject_put(parent->subject); return fd; }
            security_subject_put(s->controllers[which]);
            s->controllers[which]=parent->subject; l->control_fd=fd;
        }
        security_poll();
        if (l->state==1) {
            struct ciuki_message ready;
            bool original=s->controllers[which]==parent->subject && l->control_fd>=0 &&
                parent->fds[l->control_fd].object==s->control_objects[which];
            int err=!original ? -ESRCH : channel_kernel_receive ? channel_kernel_receive(parent,l->control_fd,&ready) : -EIO;
            if (err==-EAGAIN) { /* no handshake yet */ }
            else if (err!=1) launch_failed(s,which,err<0 ? err : -ESRCH);
            else {
                uint32_t words[4]; memcpy(words,ready.data,16);
                if (ready.length!=16 || ready.fd_count || words[0]!=1 || words[1]!=l->launch_id ||
                    words[2]!=l->launch_generation || (int32_t)words[3]>0 || ready.sender_pid!=l->pid)
                    launch_failed(s,which,-EINVAL);
                else if ((int32_t)words[3]<0) launch_failed(s,which,(int32_t)words[3]);
                else l->state=2;
            }
        }
        uint32_t flags=irq_save();
        if (which==0 && launch_pair_ready(s) && s->initial_activation && !s->console.authentication_required &&
            (!network_logon_ready || network_logon_ready(s->credential.session_id)) &&
            l->activation_console_epoch==s->console.console_epoch &&
            l->activation_authentication_epoch==s->console.authentication_epoch) {
            int err=console_activate(s);
            if (err) { irq_restore(flags); return err; }
        }
        irq_restore(flags);
        launch_snapshot(s,which,out); out->session_generation=s->generation;
        out->grant_generation=s->console.grant_generation;
        return 0;
    }
    if (l->state || s->constructing) return -EBUSY;
    if (launch_high_water==UINT32_MAX || s->generation==UINT32_MAX) return -EAGAIN;
    struct ciuki_security_launch next=*in;
    launch_fds_clear(&next);
    next.launch_id=++launch_high_water; next.launch_generation=next.launch_id;
    next.state=1; next.grant_generation=s->console.grant_generation;
    next.session_generation=s->generation+1;
    next.activation_console_epoch=s->console.console_epoch;
    next.activation_authentication_epoch=s->console.authentication_epoch;
    s->constructing=true; s->refs++;
    struct process *child=0;
    int err=proc_security_launch_prepare ? proc_security_launch_prepare(parent,&next,&child) : -EIO;
    security_launch_preparation_done(in->session_id);
    if (!err && (!security_logon(parent) || parent->state!=PROC_LIVE ||
        !security_process_live(child) || s->state!=1 || in->session_generation!=s->generation)) err=-EAGAIN;
    if (err) {
        if (child) proc_discard(child);
        if (next.control_fd>=0) desktop_close(parent,next.control_fd);
        if (!s->refs && s->state==CIUKI_SECURITY_SESSION_DEAD) memset(s,0,sizeof(*s));
        return err;
    }
    int retain=security_subject_get(parent->subject);
    if (retain) { proc_discard(child); desktop_close(parent,next.control_fd); return retain; }
    s->controllers[which]=parent->subject;
    s->control_objects[which]=parent->fds[next.control_fd].object;
    s->control_objects[which]->retain(s->control_objects[which]);
    int32_t child_fds[]={next.child_ready_fd,next.child_console_fd,next.child_display_fd,
        next.child_input_fd,next.child_service_fd};
    for (unsigned i=0;i<ARRAY_SIZE(child_fds);i++) if (child_fds[i]>=0) {
        struct proc_object *o=child->fds[child_fds[i]].object;
        s->child_objects[which][i]=o; o->retain(o);
    }
    next.pid=child->pid; next.process_generation=security_process_generation(child);
    next.service_generation=security_role_generation(child);
    next.session_generation=++s->generation;
    *l=next;
    s->deadlines[which]=g_ticks+CIUKI_SECURITY_LAUNCH_TIMEOUT_MS;
    proc_publish(child,CIUKI_SPAWN_NEW_GROUP);
    launch_record(s,which,child);   /* sec-user-06 */
    *out=*l;
    return 0;
}

static void launch_snapshot(struct security_session *s, unsigned which, struct ciuki_security_launch *out)
{
    *out=s->launches[which];
    struct process *p=proc_find(out->pid);
    int32_t *fds[]={&out->child_ready_fd,&out->child_console_fd,&out->child_display_fd,
        &out->child_input_fd,&out->child_service_fd};
    for (unsigned i=0;i<ARRAY_SIZE(fds);i++) if (*fds[i]>=0 &&
        (!p || security_process_generation(p)!=out->process_generation || !p->fds ||
         p->fds[*fds[i]].object!=s->child_objects[which][i])) *fds[i]=-1;
    struct process *controller=proc_find(security_subject_pid(s->controllers[which]));
    if (out->control_fd>=0 && (!controller || controller->subject!=s->controllers[which] ||
        !controller->fds || controller->fds[out->control_fd].object!=s->control_objects[which])) out->control_fd=-1;
}

static bool record_zero(const void *record, uint32_t bytes)
{
    const uint8_t *p=record;
    for (uint32_t i=0;i<bytes;i++) if (p[i]) return false;
    return true;
}
static int security_span(uint32_t at, uint32_t bytes)
{
    if (!at || at > UINT32_MAX - bytes) return -EFAULT;
    return at & 3 ? -EINVAL : 0;
}
static bool security_overlap(uint32_t a, uint32_t an, uint32_t b, uint32_t bn)
{ return a < b + bn && b < a + an; }
struct remote_audit { uint32_t operation, uid; const char *why; uint32_t session; };
static int security_call(struct trap_frame *tf, struct remote_audit *audit);
/* fx-sshcmd (ssh-admin.md 5.7): operations 19..21, the REMOTE session.
 * Unused fields are zero; records are copied whole and checked. */
static int remote_session_call(struct process *p, uint32_t args_va, struct ciuki_security_args *a, struct remote_audit *audit)
{
    if (!security_process_live(p)) return -EACCES;
    if (a->flags || a->target_pid || a->endpoint_fd || a->profile_address) return -EINVAL;
    const uint32_t bytes = sizeof(struct ciuki_security_remote);
    int err;
    if (a->operation == CIUKI_SECURITY_REMOTE_SESSION_CREATE) {
        audit->why = "caller is not a SYSTEM process of the SSH service";
        if (!security_sshd_lineage(p) || !security_system(p)) return -EPERM;
        audit->why = "arguments";
        if (a->session_id || !a->credential_address || !a->spawn_address || a->output_address || a->output_bytes) return -EINVAL;
        if ((err = security_span(a->credential_address, 64)) || (err = security_span(a->spawn_address, bytes))) return err;
        if (security_overlap(args_va, 64, a->credential_address, 64) || security_overlap(args_va, 64, a->spawn_address, bytes) ||
            security_overlap(a->credential_address, 64, a->spawn_address, bytes)) return -EINVAL;
        struct ciuki_credential c; struct ciuki_security_remote in;
        if ((err = copy_from_user(&c, a->credential_address, 64)) || (err = copy_from_user(&in, a->spawn_address, bytes))) return err;
        audit->uid = c.uid;
        audit->why = "session record";
        if (in.version != 1) return -EOPNOTSUPP;
        char peer[CIUKI_SECURITY_REMOTE_PEER_MAX];
        memcpy(peer, in.peer, sizeof(peer));
        memset(in.peer, 0, sizeof(in.peer));
        in.version = 0;
        if (in.size != bytes) return -EINVAL;
        in.size = 0;
        bool terminated = false;
        for (unsigned i = 0; i < sizeof(peer); i++) if (!peer[i]) { terminated = true; break; }
        if (!record_zero(&in, bytes) || !terminated) return -EINVAL;
        for (unsigned i = 0; i < sizeof(peer) && peer[i]; i++)   /* log text only: no control bytes reach the log */
            if ((unsigned char)peer[i] < 0x20 || (unsigned char)peer[i] > 0x7e || peer[i] == ' ') peer[i] = '.';
        if ((err = remote_create(p, &c, peer, &a->result, &audit->why))) return err;
        return copy_to_user(args_va, a, 64);
    }
    if (a->operation == CIUKI_SECURITY_REMOTE_SESSION_END) {
        /* fx-sshfix L4: every refusal is audited (security_syscall). */
        audit->session = a->session_id;
        audit->uid = security_credential(p)->uid;
        audit->why = "arguments";
        if (!a->session_id || a->credential_address || a->spawn_address || a->output_address || a->output_bytes) return -EINVAL;
        audit->why = "no such session";
        if (a->session_id > session_high_water) return -ESRCH;
        struct remote_session *r = remote_find(a->session_id);
        if (r) {
            bool creator = p->pid == r->creator_pid && security_process_generation(p) == r->creator_generation;
            audit->why = "caller is neither the creating connection, LOGON nor the system";
            if (!creator && !security_logon(p) && p != proc_supervisor()) return -EPERM;
            remote_end(r, creator ? "ended by the SSH service" : security_logon(p) ? "ended by the logon service" : "ended by the system");
            r = remote_find(a->session_id);
        } else if (session_find(a->session_id)) {   /* a console session ends through LOGON (op 6) */
            audit->why = "a console session"; return -EINVAL;
        }
        a->state = r ? r->state : CIUKI_SECURITY_SESSION_DEAD;
        return copy_to_user(args_va, a, 64);
    }
    /* QUERY */
    if (a->credential_address || a->spawn_address || !a->output_address || a->output_bytes != bytes) return -EINVAL;
    if ((err = security_span(a->output_address, bytes))) return err;
    if (security_overlap(args_va, 64, a->output_address, bytes)) return -EINVAL;
    const struct ciuki_credential *c = security_credential(p);
    uint32_t id = a->session_id ? a->session_id : c->session_id;
    if (id && !remote_find(id) && !session_find(id)) return -ESRCH;
    if (id && !security_system(p) && !security_admin(p) && c->session_id != id) return -EACCES;
    struct ciuki_security_remote out;
    remote_fill(&out, id, c->uid);
    a->state = out.state;
    if ((err = copy_to_user(a->output_address, &out, bytes))) return err;
    return copy_to_user(args_va, a, 64);
}
/* fx-xf5 round 3: operation 22, an open file handed over a service link
 * (abi.h CIUKI_SECURITY_SERVICE_FILE). The record is copied whole and
 * checked; the argument and output pages are pinned before a TAKE installs
 * a descriptor, so the caller always learns the descriptor it was given. */
static int service_file_call(struct process *p, uint32_t args_va, struct ciuki_security_args *a)
{
    if (a->operation != CIUKI_SECURITY_SERVICE_FILE) return -EINVAL;
    if (!security_process_live(p)) return -EACCES;
    const uint32_t bytes = sizeof(struct ciuki_security_file);
    if (a->flags || a->credential_address || a->session_id || a->target_pid || a->endpoint_fd || a->profile_address ||
        !a->spawn_address || !a->output_address || a->output_bytes != bytes) return -EINVAL;
    int err;
    if ((err = security_span(a->spawn_address, bytes)) || (err = security_span(a->output_address, bytes))) return err;
    if (security_overlap(args_va, 64, a->spawn_address, bytes) || security_overlap(args_va, 64, a->output_address, bytes) ||
        security_overlap(a->spawn_address, bytes, a->output_address, bytes)) return -EINVAL;
    struct ciuki_security_file r;
    if ((err = copy_from_user(&r, a->spawn_address, bytes))) return err;
    if (r.version != CIUKI_SECURITY_FILE_VERSION) return -EOPNOTSUPP;
    bool give = r.action == CIUKI_SECURITY_FILE_GIVE, take = r.action == CIUKI_SECURITY_FILE_TAKE;
    if (r.size != bytes || r.slot >= CIUKI_SECURITY_FILE_SLOTS || r.access || (!give && !take) ||
        (give && ((r.flags & ~CIUKI_SECURITY_FILE_WIN32) || (r.file == CIUKI_SECURITY_FILE_NONE && r.flags))) ||
        (take && (r.flags || r.file))) return -EINVAL;
    if (r.endpoint_fd < 0 || r.endpoint_fd >= CIUKI_OPEN_MAX) return -EBADF;
    struct ua_pin args_pin = {0}, out_pin = {0};
    if ((err = ua_pin(p->memory, &args_pin, args_va, 64, true))) return err;
    if ((err = ua_pin(p->memory, &out_pin, a->output_address, bytes, true))) { ua_unpin(p->memory, &args_pin); return err; }
    if (!security_process_live(p)) err = -EACCES;
    else if (give) {
        struct proc_object *o = 0; uint32_t access = 0;
        if (r.file != CIUKI_SECURITY_FILE_NONE)
            err = file_handover_object ? file_handover_object(p, r.file, r.flags & CIUKI_SECURITY_FILE_WIN32, &o, &access) : -EBADF;
        if (!err) err = channel_security_file_put ? channel_security_file_put(p, r.endpoint_fd, r.slot, o, access) : -EIO;
        if (err && o) o->release(o);
        a->result = 0;
    } else {
        int32_t fd = -1;
        err = channel_security_file_take ? channel_security_file_take(p, r.endpoint_fd, r.slot, &fd, &r.access) : -EIO;
        if (!err) { r.file = (uint32_t)fd; a->result = (uint32_t)fd; }
    }
    if (!err) err = copy_to_user(a->output_address, &r, bytes);
    if (!err) err = copy_to_user(args_va, a, 64);
    ua_unpin(p->memory, &out_pin);
    ua_unpin(p->memory, &args_pin);
    return err;
}
/* fx-instacc round 4: operation 23, the resolved access decision for a path as
 * an account (abi.h CIUKI_SECURITY_PATH_CHECK). Only the REGISTRY service (a
 * live SYSTEM process with that role) asks; the record is copied whole and
 * checked; the walk runs as a transient subject holding the given
 * uid/groups and (round 5, D1) the account's committed profile, without a
 * session (it is never published or retained). An account without a
 * committed profile on a native-layout volume is refused (result EACCES,
 * decision only). */
static int path_check_call(struct process *p, uint32_t args_va, struct ciuki_security_args *a)
{
    if (a->operation != CIUKI_SECURITY_PATH_CHECK) return -EINVAL;
    if (!security_process_live(p)) return -EACCES;
    if (!security_system(p) || security_role(p) != CIUKI_SECURITY_ROLE_REGISTRY) return -EPERM;
    const uint32_t bytes = sizeof(struct ciuki_security_path_check);
    if (a->flags || a->credential_address || a->session_id || a->target_pid || a->endpoint_fd || a->profile_address ||
        !a->spawn_address || !a->output_address || a->output_bytes != bytes) return -EINVAL;
    int err;
    if ((err = security_span(a->spawn_address, bytes)) || (err = security_span(a->output_address, bytes))) return err;
    if (security_overlap(args_va, 64, a->spawn_address, bytes) || security_overlap(args_va, 64, a->output_address, bytes) ||
        security_overlap(a->spawn_address, bytes, a->output_address, bytes)) return -EINVAL;
    struct ciuki_security_path_check *r = kzalloc(sizeof(*r));
    struct security_subject *as = kzalloc(sizeof(*as));
    struct ciuki_security_profile *home = kzalloc(sizeof(*home));
    if (!r || !as || !home) { kfree(r); kfree(as); kfree(home); return -ENOMEM; }
    err = copy_from_user(r, a->spawn_address, bytes);
    if (!err && r->version != CIUKI_SECURITY_PATH_CHECK_VERSION) err = -EOPNOTSUPP;
    if (!err) {
        bool terminated = false;
        for (unsigned i = 0; i < sizeof(r->path); i++) if (!r->path[i]) { terminated = true; break; }
        const uint32_t known = CIUKI_SECURITY_PATH_CHECK_MISSING | CIUKI_SECURITY_PATH_CHECK_PIN | CIUKI_SECURITY_PATH_CHECK_PIN_PARENT;
        if (r->size != bytes || (r->flags & ~known) || (r->access & ~0xffu) ||
            (r->parent_access & ~0xffu) || !r->group_count || r->group_count > CIUKI_SECURITY_GROUP_MAX ||
            r->uid == CIUKI_UID_SYSTEM || r->uid == CIUKI_UID_INVALID || r->kind || r->result || r->profile_uid ||
            !record_zero(r->object, 32) || !record_zero(r->parent, 32) || r->state || r->reserved ||
            !record_zero(r->physical, sizeof(r->physical)) || !terminated || r->path[0] != '/')
            err = -EINVAL;
        for (unsigned i = r->group_count; !err && i < CIUKI_SECURITY_GROUP_MAX; i++) if (r->groups[i]) err = -EINVAL;
    }
    if (!err) {
        const char *why = 0;
        if (security_remote_profile(r->uid, home, &why)) {
            /* D1: no committed profile, no namespace to evaluate the account in */
            r->kind = CIUKI_PATH_KIND_ABSENT; r->result = -EACCES; r->profile_uid = CIUKI_UID_INVALID;
        } else {
            as->credential = (struct ciuki_credential){ .version = CIUKI_SECURITY_VERSION, .size = 64, .uid = r->uid,
                .primary_gid = r->groups[0], .group_count = r->group_count };
            memcpy(as->credential.groups, r->groups, sizeof(r->groups));
            as->refs = 1; as->live = true; as->home = home;
            err = px_path_check ? px_path_check(p, r->path, as, r) : -ENOSYS;
        }
    }
    if (!err) err = copy_to_user(a->output_address, r, bytes);
    if (!err) { a->result = 0; err = copy_to_user(args_va, a, 64); }
    kfree(r); kfree(as); kfree(home);
    return err;
}
/* fx-instacc round 5 (D2): operation 24, the restart pins' marking
 * generation (abi.h CIUKI_SECURITY_PATH_PINS). REGISTRY only. */
static int path_pins_call(struct process *p, uint32_t args_va, struct ciuki_security_args *a)
{
    if (a->operation != CIUKI_SECURITY_PATH_PINS) return -EINVAL;
    if (!security_process_live(p)) return -EACCES;
    if (!security_system(p) || security_role(p) != CIUKI_SECURITY_ROLE_REGISTRY) return -EPERM;
    const uint32_t bytes = sizeof(struct ciuki_security_path_pins);
    if (a->flags || a->credential_address || a->session_id || a->target_pid || a->endpoint_fd || a->profile_address ||
        !a->spawn_address || !a->output_address || a->output_bytes != bytes) return -EINVAL;
    int err;
    if ((err = security_span(a->spawn_address, bytes)) || (err = security_span(a->output_address, bytes))) return err;
    if (security_overlap(args_va, 64, a->spawn_address, bytes) || security_overlap(args_va, 64, a->output_address, bytes) ||
        security_overlap(a->spawn_address, bytes, a->output_address, bytes)) return -EINVAL;
    struct ciuki_security_path_pins r;
    if ((err = copy_from_user(&r, a->spawn_address, bytes))) return err;
    if (r.version != CIUKI_SECURITY_PATH_PINS_VERSION) return -EOPNOTSUPP;
    if (r.size != bytes || r.count || (r.action != CIUKI_SECURITY_PATH_PINS_BEGIN && r.action != CIUKI_SECURITY_PATH_PINS_COMMIT))
        return -EINVAL;
    err = px_path_pins ? px_path_pins(r.action, &r.count) : -ENOSYS;
    if (!err) err = copy_to_user(a->output_address, &r, bytes);
    if (!err) { a->result = 0; err = copy_to_user(args_va, a, 64); }
    return err;
}
/* fx-pointprint continuation 17: operation 25, the Point and Print consent record (abi.h
 * CIUKI_SECURITY_PRINT_CONSENT; the table logic is ciuki/print_consent.h). */
static struct print_consent_table print_consents;
static bool print_consent_live(void *ctx, const struct print_consent_subject *s)
{
    (void)ctx;
    struct security_session *x = session_find(s->session);
    return x && x->state == CIUKI_SECURITY_SESSION_ACTIVE && x->generation == s->session_generation;
}
static int print_consent_call(struct process *p, uint32_t args_va, struct ciuki_security_args *a)
{
    if (a->operation != CIUKI_SECURITY_PRINT_CONSENT) return -EINVAL;
    if (!security_process_live(p)) return -EACCES;
    const uint32_t bytes = sizeof(struct ciuki_security_print_consent);
    if (a->flags || a->credential_address || a->session_id || a->target_pid || a->endpoint_fd || a->profile_address ||
        !a->spawn_address || !a->output_address || a->output_bytes != bytes) return -EINVAL;
    int err;
    if ((err = security_span(a->spawn_address, bytes)) || (err = security_span(a->output_address, bytes))) return err;
    if (security_overlap(args_va, 64, a->spawn_address, bytes) || security_overlap(args_va, 64, a->output_address, bytes) ||
        security_overlap(a->spawn_address, bytes, a->output_address, bytes)) return -EINVAL;
    struct ciuki_security_print_consent r;
    if ((err = copy_from_user(&r, a->spawn_address, bytes))) return err;
    if (r.version != CIUKI_SECURITY_PRINT_CONSENT_VERSION) return -EOPNOTSUPP;
    bool terminated = false;
    for (unsigned i = 0; i < sizeof(r.target); i++) if (!r.target[i]) { terminated = true; break; }
    if (r.size != bytes || r.profile_bytes || !record_zero(r.profile, sizeof(r.profile)) || !terminated || !record_zero(&r.target[strlen(r.target)], sizeof(r.target) - strlen(r.target)) ||
        r.action < CIUKI_PRINT_CONSENT_GRANT || r.action > CIUKI_PRINT_CONSENT_CHECK) return -EINVAL;
    uint64_t ticket = (uint64_t)r.ticket_lo | (uint64_t)r.ticket_hi << 32;
    struct print_consent_env env = { &g_ticks ? g_ticks : 0, print_consent_live, 0 };
    if (r.action == CIUKI_PRINT_CONSENT_CHECK) {
        if (r.flags & ~CIUKI_PRINT_CONSENT_CONSUME) return -EINVAL;
        if (!security_system(p) || security_role(p) != CIUKI_SECURITY_ROLE_PRINT) return -EPERM;
        if (!ticket || !print_consent_target_valid(r.target)) return -EINVAL;
        struct security_peer peer = {0};
        err = channel_peer_get ? channel_peer_get(p, r.endpoint_fd, &peer) : -EBADF;
        if (err) return err;
        if (!channel_peer_live(&peer) || channel_peer_service(&peer) != CIUKI_SECURITY_SERVICE_PRINT) err = -EACCES;
        if (!err) {
            const struct ciuki_credential *c = security_subject_credential(peer.subject);
            struct print_consent_subject who = { c->uid, c->session_id, security_session_generation(c->session_id) };
            err = c->session_id ? print_consent_check(&print_consents, &env, &who, ticket, r.target, r.manifest,
                                                      (r.flags & CIUKI_PRINT_CONSENT_CONSUME) != 0) : -EACCES;
            struct ciuki_security_profile profile;
            if (!err) err = security_session_profile(c->session_id, &profile);
            if (!err && (!profile.path_bytes || profile.path_bytes > sizeof(r.profile))) err = -EIO;
            if (!err) { memcpy(r.profile, profile.path, profile.path_bytes); r.profile_bytes = profile.path_bytes; }
        }
        channel_peer_put(&peer);
    } else {
        if (r.flags || r.endpoint_fd) return -EINVAL;
        const struct ciuki_credential *c = security_credential(p);
        if (security_system(p) || !c->session_id || !(c->flags & CIUKI_CRED_INTERACTIVE) || c->uid == CIUKI_UID_GUEST ||
            c->uid == CIUKI_UID_INVALID || c->primary_gid == CIUKI_GID_GUESTS) return -EACCES;
        for (unsigned i = 0; i < c->group_count && i < CIUKI_SECURITY_GROUP_MAX; i++)
            if (c->groups[i] == CIUKI_GID_GUESTS) return -EACCES;
        struct print_consent_subject who = { c->uid, c->session_id, security_session_generation(c->session_id) };
        if (!print_consent_live(0, &who)) return -EACCES;
        if (r.action == CIUKI_PRINT_CONSENT_GRANT) {
            if (ticket) return -EINVAL;
            err = print_consent_grant(&print_consents, &env, &who, r.target, r.manifest, &ticket);
            r.ticket_lo = (uint32_t)ticket; r.ticket_hi = (uint32_t)(ticket >> 32);
        } else {
            if (!ticket) return -EINVAL;
            err = print_consent_revoke(&print_consents, &who, ticket);
        }
    }
    if (!err) err = copy_to_user(a->output_address, &r, bytes);
    if (!err) { a->result = 0; err = copy_to_user(args_va, a, 64); }
    return err;
}
/* fx-ota ssh (second re-review): every refused SPAWN_REMOTE call leaves one
 * audit line, whichever step refused it (record, lineage, template, account,
 * spawn). */
int security_syscall(struct trap_frame *tf)
{
    struct remote_audit audit = { 0, CIUKI_UID_INVALID, "arguments", 0 };
    int err = security_call(tf, &audit);
    if (err && audit.operation == CIUKI_SECURITY_SPAWN_REMOTE && klog) {
        struct process *p = proc_current();
        klog("[security] remote session refused: uid=%u by pid=%u error=%d: %s", audit.uid, p ? p->pid : 0, err, audit.why);
    }
    /* fx-sshfix L4: any process can ask for operations 19 and 20: the
     * refusal lines they cause are rate limited (audit_allowed); those of
     * the SSH service itself (one per refused authenticated logon) are not. */
    if (err && audit.operation == CIUKI_SECURITY_REMOTE_SESSION_CREATE && klog) {   /* fx-sshcmd */
        struct process *p = proc_current();
        bool service = p && security_system(p) && security_sshd_lineage(p);
        if (service || audit_allowed(&remote_audit_limit))
            klog("[security] remote session start refused: uid=%u by pid=%u error=%d: %s", audit.uid, p ? p->pid : 0, err, audit.why);
    }
    if (err && audit.operation == CIUKI_SECURITY_REMOTE_SESSION_END && klog && audit_allowed(&remote_audit_limit)) {
        struct process *p = proc_current();
        klog("[security] remote session end refused: session=%u uid=%u by pid=%u error=%d: %s", audit.session, audit.uid,
             p ? p->pid : 0, err, audit.why);
    }
    return err;
}
static int security_call(struct trap_frame *tf, struct remote_audit *audit)
{
    struct process *p = proc_current();
    if (!p) return -ENOSYS;
    if (tf->ecx != 64 || tf->edx || tf->esi || tf->edi || tf->ebp) return -EINVAL;
    int err = security_span(tf->ebx, 64);
    if (err) return err;
    struct ciuki_security_args a;
    if ((err = copy_from_user(&a, tf->ebx, 64))) return err;
    audit->operation = a.operation;
    if (a.version != 1) return -EOPNOTSUPP;
    if (a.size != 64 || a.result || a.state || a.reserved[0] || a.reserved[1]) return -EINVAL;
    if (a.operation < 1 || a.operation > CIUKI_SECURITY_PRINT_CONSENT) return -EINVAL;
    if (a.operation == CIUKI_SECURITY_SERVICE_FILE) return service_file_call(p, tf->ebx, &a);   /* fx-xf5 round 3 */
    if (a.operation == CIUKI_SECURITY_PATH_CHECK) return path_check_call(p, tf->ebx, &a);   /* fx-instacc round 4 */
    if (a.operation == CIUKI_SECURITY_PATH_PINS) return path_pins_call(p, tf->ebx, &a);     /* fx-instacc round 5 */
    if (a.operation == CIUKI_SECURITY_PRINT_CONSENT) return print_consent_call(p, tf->ebx, &a);   /* fx-pointprint c17 */
    if (a.operation >= CIUKI_SECURITY_REMOTE_SESSION_CREATE) return remote_session_call(p, tf->ebx, &a, audit);
    bool cache_query = a.operation == CIUKI_SECURITY_REGISTRY_CACHE_QUERY;
    bool cache_publish = a.operation == CIUKI_SECURITY_REGISTRY_CACHE_PUBLISH;
    bool extended = a.operation >= 8 && a.operation <= 15;
    bool query = a.operation <= CIUKI_SECURITY_QUERY_PEER;
    bool create = a.operation == CIUKI_SECURITY_SESSION_CREATE;
    bool spawn = a.operation == CIUKI_SECURITY_SPAWN_CREDENTIAL;
    bool end = a.operation == CIUKI_SECURITY_SESSION_END;
    bool remote = a.operation == CIUKI_SECURITY_SPAWN_REMOTE; /* fx-ota ssh */
    if ((create || spawn || end || (a.operation>=8 && a.operation<=11)) && !security_logon(p)) return -EPERM;
    if (remote && !security_sshd_lineage(p)) { audit->why = "caller is not the SSH service"; return -EPERM; }
    if (!security_process_live(p)) return -EACCES;
    if ((a.flags && !end && !cache_publish) || (cache_publish && a.flags>1) ||
        ((cache_query || cache_publish) && a.session_id) ||
        (end && a.flags != CIUKI_SECURITY_END_BEGIN && a.flags != CIUKI_SECURITY_END_COLLECT) ||
        (!create && !remote && (a.credential_address || a.profile_address)) || (remote && a.profile_address) ||
        (!spawn && !remote && !extended && a.spawn_address) ||
        (a.operation != CIUKI_SECURITY_QUERY_PROCESS && a.target_pid) ||
        (a.operation != CIUKI_SECURITY_QUERY_PEER && !cache_query && a.endpoint_fd) ||
        ((query || create) && a.session_id) || (!query && !extended && (a.output_address || a.output_bytes))) return -EINVAL;
    if (query && a.output_bytes != 64) return -EINVAL;
    if (a.operation == CIUKI_SECURITY_QUERY_PROCESS && (!a.target_pid || a.target_pid > INT32_MAX)) return -EINVAL;
    if ((a.operation == CIUKI_SECURITY_QUERY_PEER || cache_query) &&
        (a.endpoint_fd < 0 || a.endpoint_fd >= CIUKI_OPEN_MAX)) return -EBADF;
    if (end && !a.session_id) return -EINVAL;
    union {
        struct ciuki_security_launch launch;
        struct ciuki_security_console console;
        struct ciuki_security_link link;
    } input={0}, output={0};
    uint32_t record_bytes=0;
    bool extended_output=extended && a.operation!=CIUKI_SECURITY_SERVICE_CANCEL;
    if (extended) {
        bool launch=a.operation<=9, console=a.operation==10 || a.operation==11;
        record_bytes=launch ? 96 : 64;
        if (a.flags || a.target_pid || a.endpoint_fd || a.credential_address || a.profile_address ||
            (a.operation>=12 && a.session_id) ||
            (extended_output ? a.output_bytes!=record_bytes : (a.output_bytes || a.output_address))) return -EINVAL;
        if ((err=security_span(a.spawn_address,record_bytes))) return err;
        if (security_overlap(tf->ebx,64,a.spawn_address,record_bytes)) return -EINVAL;
        if ((err=copy_from_user(&input,a.spawn_address,record_bytes))) return err;
        if (input.link.version!=1) return -EOPNOTSUPP;
        if (input.link.size!=record_bytes) return -EINVAL;
        if (extended_output) {
            if ((err=security_span(a.output_address,record_bytes))) return err;
            if (security_overlap(a.output_address,record_bytes,tf->ebx,64) ||
                security_overlap(a.output_address,record_bytes,a.spawn_address,record_bytes)) return -EINVAL;
        }
        /* Compare against a selector-only record. This rejects every unused
         * field, including signed fds, padding, copied outputs and reserved. */
        output=input;
        if (launch) {
            if (input.launch.session_id!=a.session_id || input.launch.purpose<1 || input.launch.purpose>2) return -EINVAL;
            output.launch.purpose=output.launch.session_id=output.launch.session_generation=0;
            if (a.operation==9) output.launch.launch_id=output.launch.launch_generation=0;
        } else if (console) {
            if (input.console.session_id!=a.session_id || input.console.reason<1 || input.console.reason>4) return -EINVAL;
            if (a.operation==10) {
                output.console.session_id=output.console.session_generation=output.console.reason=0;
            } else {
                /* LEAVE uses the whole current tuple, except state/reserved. */
                if (input.console.state || !record_zero(input.console.reserved,12)) return -EINVAL;
                memset(&output,0,sizeof(output)); output.link.version=1; output.link.size=64;
            }
        } else {
            if (input.link.service<1 || input.link.service>CIUKI_SECURITY_SERVICE_PRINT) return -EINVAL;
            output.link.service=0;
            if (a.operation==14) {
                if (!(input.link.request_id_lo|input.link.request_id_hi) || !input.link.endpoint_generation) return -EINVAL;
                output.link.endpoint_fd=0; output.link.endpoint_generation=0;
                output.link.request_id_lo=output.link.request_id_hi=0;
            }
        }
        output.link.version=output.link.size=0;
        if (!record_zero(&output,record_bytes)) return -EINVAL;
        memset(&output,0,sizeof(output));
    }
    struct ciuki_credential credential = {0};
    struct ciuki_security_profile profile;
    if (create) {
        if ((err = security_span(a.credential_address, 64)) || (err = security_span(a.profile_address, 112))) return err;
        if (security_overlap(tf->ebx, 64, a.credential_address, 64) ||
            security_overlap(tf->ebx, 64, a.profile_address, 112) ||
            security_overlap(a.credential_address, 64, a.profile_address, 112)) return -EINVAL;
        if ((err = copy_from_user(&credential, a.credential_address, 64)) ||
            (err = copy_from_user(&profile, a.profile_address, 112))) return err;
    }
    if (remote) {
        if (!a.credential_address || !a.spawn_address) return -EINVAL;
        /* fx-sshcmd: session_id names a REMOTE session; proc_spawn_remote
         * checks it belongs to this connection (security_remote_join). */
        if (a.session_id && !remote_find(a.session_id)) {
            /* fx-sshfix L2: an id that never was a REMOTE session is invalid;
             * one that has ended since the SSH service checked it answers
             * ESRCH, and the service retries with a fresh session. */
            if (!remote_recently_ended(a.session_id)) { audit->why = "session is not a remote session"; return -EINVAL; }
            audit->why = "session is not an active remote session"; return -ESRCH;
        }
        if ((err = security_span(a.credential_address, 64))) return err;
        if (security_overlap(tf->ebx, 64, a.credential_address, 64)) return -EINVAL;
        if ((err = copy_from_user(&credential, a.credential_address, 64))) return err;
        audit->uid = credential.uid;
    }
    if (query) {
        if ((err = security_span(a.output_address, 64))) return err;
        if (security_overlap(tf->ebx, 64, a.output_address, 64)) return -EINVAL;
    }
    struct ua_pin args_pin = {0}, out_pin = {0};
    if ((err = ua_pin(p->memory, &args_pin, tf->ebx, 64, true))) return err;
    if ((query || extended_output) && (err = ua_pin(p->memory, &out_pin, a.output_address,
        query ? 64 : record_bytes, true))) goto done;
    if (!security_process_live(p)) { err = -EACCES; goto done; }
    switch (a.operation) {
    case CIUKI_SECURITY_REGISTRY_CACHE_QUERY: {
        struct security_peer peer = {0};
        err = channel_peer_get ? channel_peer_get(p,a.endpoint_fd,&peer) : -EBADF;
        if (!err) {
            if (!channel_peer_live(&peer) || security_subject_role(peer.subject)!=CIUKI_SECURITY_ROLE_REGISTRY)
                err=-EACCES;
            else {
                a.state=peer.generation;
                a.result=registry_cache_ready==3 && !registry_cache_writing ? registry_cache_epoch : 0;
            }
            channel_peer_put(&peer);
        }
        break;
    }
    case CIUKI_SECURITY_REGISTRY_CACHE_PUBLISH: {
        uint32_t bit=registry_cache_bit(security_role(p));
        if (!security_system(p) || !bit) { err=-EPERM; break; }
        if (a.flags) {
            if (registry_cache_writing & bit) { err=-EBUSY; break; }
            registry_cache_writing|=bit;
        } else {
            if (!(registry_cache_writing & bit)) { err=-EINVAL; break; }
            registry_cache_writing&=~bit; registry_cache_ready|=bit;
        }
        registry_cache_advance();
        break;
    }
    case CIUKI_SECURITY_QUERY_SELF: credential = *security_credential(p); break;
    case CIUKI_SECURITY_QUERY_PROCESS: err = security_query_process(p, a.target_pid, &credential); break;
    case CIUKI_SECURITY_QUERY_PEER: {
        struct security_peer peer = {0};
        err = channel_peer_get ? channel_peer_get(p, a.endpoint_fd, &peer) : -EBADF;
        if (!err) {
            if (!channel_peer_live(&peer)) err = -ESRCH;
            else { credential = *security_subject_credential(peer.subject); a.result=peer.generation; }
            channel_peer_put(&peer);
        }
        break;
    }
    case CIUKI_SECURITY_SESSION_CREATE: err = security_session_create_for(p, &credential, &profile, &a.result); break;
    case CIUKI_SECURITY_SPAWN_CREDENTIAL:
        err = proc_spawn_credential ? proc_spawn_credential(a.spawn_address, a.session_id, tf->ebx, &a.result) : -ENOSYS;
        break;
    case CIUKI_SECURITY_SPAWN_REMOTE:
        err = proc_spawn_remote ? proc_spawn_remote(a.spawn_address, &credential, tf->ebx, a.credential_address, a.session_id, &a.result, &audit->why) : -ENOSYS;
        break;
    case CIUKI_SECURITY_SESSION_END:
        err = session_end_as(a.session_id, a.flags == CIUKI_SECURITY_END_BEGIN, &a.state, "ended by the logon service"); break;
    case CIUKI_SECURITY_SESSION_QUERY:
        err = security_session_query(p, a.session_id, &a.state);
        if (!err) a.result=security_session_generation(a.session_id);
        break;
    case CIUKI_SECURITY_SESSION_LAUNCH: case CIUKI_SECURITY_LAUNCH_POLL:
        err=session_launch(p,&input.launch,&output.launch,a.operation==9); break;
    case CIUKI_SECURITY_SECURE_ENTER:
        err=console_enter(p,a.session_id,&input.console,&output.console,false); break;
    case CIUKI_SECURITY_SECURE_LEAVE:
        err=console_leave(p,a.session_id,&input.console,&output.console); break;
    case CIUKI_SECURITY_SERVICE_CONNECT: case CIUKI_SECURITY_SERVICE_ACCEPT: case CIUKI_SECURITY_SERVICE_CANCEL:
    case CIUKI_SECURITY_SERVICE_LISTEN: /* fx-acceptwake */
        err=channel_security_link ? channel_security_link(p,a.operation,&input.link,&output.link,&a.result) : -EIO;
        break;
    }
    if (!err) {
        if (query) err = copy_to_user(a.output_address, &credential, 64);
        if (!err && extended_output) err=copy_to_user(a.output_address,&output,record_bytes);
        if (!err) err = copy_to_user(tf->ebx, &a, 64);
    }
done:
    if (query || extended_output) ua_unpin(p->memory, &out_pin);
    ua_unpin(p->memory, &args_pin);
    return err;
}
