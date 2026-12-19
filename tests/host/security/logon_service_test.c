/* H10 (sec-user-03): the production LOGON coordinator (apps/logon) with the
 * production account service (apps/accounts server + kernel adapter) on the
 * kernel host harness: k01 sessions/launch/secure console (security.c,
 * spawn.c), the k07 backend (secure_console.c, grants.c), channels and the
 * merged native input queue (secure_input_queue.c). LOGON_UI and the session
 * desktop are role processes whose requests go through the production CSC1
 * client (apps/logon/logon_proto.c). Fakes stand only at the boundaries:
 * RAM/scheduler, framebuffer, executable bytes, session console device,
 * OWNER/protected storage (H03 fake) and the power provider.
 * Usage: logon_service <ready|setup|safe|restart>
 * SPDX-License-Identifier: GPL-2.0-only */
#define CIUKI_DESKTOP_REAL_INPUT
#define CIUKI_DESKTOP_HOST_MAIN logon_unused_desktop_main
#include "../proc/desktop_test.c"
#undef main
#include <stdarg.h>
#include <ciuki/fwinput.h>
#include <ciuki/init.h>
#include "../../../src/kernel/proc/secure_console.c"
#include "accounts.h"
#include "kernel_adapter.h"
#include "kernel_sys.h"
#include "server.h"
#include "fake.h"
#include "logon.h"
#include "../../../apps/logon/ui.h"
#include "wire.h"

void secure_test_native(bool firmware, gen_t generation);

/* ---- boundary fakes (as H09) --------------------------------------------- */
static int verbose;
/* fx-secfix: the ACCOUNT service records (acct_sys_log) for a replayed suite case. */
static int service_records;
void klog(const char *fmt, ...)
{
    char record[256]; va_list ap; va_start(ap, fmt);
    kvsnprintf(record, sizeof(record), fmt, ap); va_end(ap);
    if (verbose && strstr(record, "[security]")) printf("  kernel: %s\n", record);
}
void klog_periodic(const char *fmt, ...) __attribute__((alias("klog")));
bool drivers_input_firmware(void) { return false; }
bool gen_matches(gen_t current, gen_t supplied) { return supplied && current == supplied; }
bool display_fullscreen_active(void) { return false; }
static bool present_busy;
bool display_present_active(void) { return present_busy; }
void display_worker_wake(void) {}
static unsigned console_changes;
void display_console_changed(void) { console_changes++; }
bool dosvm_fullscreen_input(uint16_t type, uint16_t code, int32_t value) { (void)type; (void)code; (void)value; return false; }
unsigned dosvm_session_revoke(uint32_t session) { (void)session; return 0; }
/* fx-shutdownfix: a Win32 session object that never drains (retained).
 * present_busy above models a user present in flight that only another
 * task can retire (grants.c user_draining). */
static unsigned w32_retained;
unsigned w32_session_revoke(uint32_t session) { (void)session; return w32_retained; }
struct console_object { struct proc_object object; unsigned refs; };
static unsigned consoles;
static void console_retain(struct proc_object *o) { ((struct console_object *)o)->refs++; }
static void console_release(struct proc_object *o)
{ struct console_object *c = (struct console_object *)o; if (!--c->refs) { consoles--; kfree(c); } }
int files_session_console(struct process *p, int32_t *console)
{
    for (unsigned i = 0; i < 4; i++) if (p->fds[i].object) return -EBUSY;
    struct console_object *c = kzalloc(sizeof(*c));
    if (!c) return -ENOMEM;
    c->object = (struct proc_object){ console_retain, console_release, false }; c->refs = 4; consoles++;
    for (unsigned i = 0; i < 4; i++) p->fds[i] = (struct proc_fd){ &c->object, 0 };
    *console = 3;
    return 0;
}
int security_profile_timezone(const struct security_subject *subject, const struct ciuki_security_profile *profile,
                              char *out, uint32_t bytes)
{ (void)subject; (void)profile; (void)out; (void)bytes; return -ENOENT; }
static char last_profile[64];
int security_exec_open(struct process *p, const char *path, struct ciuki_file *out)
{
    CHECK(!p->published && p->state == PROC_PREPARING && security_credential(p)->session_id);
    CHECK(!strcmp(path, "/Programs/desktop") || !strcmp(path, "/System/Win32/w32srv"));
    *out = fixture_file(); return 0;
}
static unsigned owner_verifies;
int security_owner_verify(const struct ciuki_security_profile *p)
{ owner_verifies++; memcpy(last_profile, p->path, sizeof(last_profile)); return 0; }
int px_security_cwd(struct process *p, const char *path)
{ CHECK(p->state == PROC_PREPARING && !p->published && strstr(path, "/Documents")); return 0; }

/* ---- process bindings ------------------------------------------------------ */
#define U_ARGS (CIUKI_IMAGE_BASE + PAGE_SIZE + 0x100)
#define U_OUT (U_ARGS + 0x100)
#define U_IN (U_ARGS + 0x200)
#define U_MSG (U_ARGS + 0x300)
#define INBUF (CIUKI_IMAGE_BASE + PAGE_SIZE + 0x800)
static void park(void) { if (g_current != &controller) g_current->state = T_READY; g_current = &controller; }
static struct proc_thread *thread_of(struct process *p)
{
    for (unsigned i = 0; i < CIUKI_THREAD_MAX; i++)
        if (proc_thread_slot(i) && proc_thread_slot(i)->process == p) return proc_thread_slot(i);
    CHECK(false); return 0;
}
struct bind { struct proc_thread *t; };
static int b_security(void *ctx, struct ciuki_security_args *a, const void *in, uint32_t in_bytes, void *out, uint32_t out_bytes)
{
    struct bind *b = ctx; struct process *p = b->t->process;
    desktop_select(b->t);
    struct ciuki_security_args c = *a;
    if (a->operation == CIUKI_SECURITY_SESSION_CREATE) {
        CHECK(in && in_bytes == 176); CHECK(!ua_write(p->memory, U_IN, in, 176));
        c.credential_address = U_IN; c.profile_address = U_IN + 64;
    } else if (in) { CHECK(in_bytes <= 0xc0); CHECK(!ua_write(p->memory, U_IN, in, in_bytes)); c.spawn_address = U_IN; }
    if (out) { c.output_address = U_OUT; c.output_bytes = out_bytes; }
    CHECK(!ua_write(p->memory, U_ARGS, &c, 64));
    struct trap_frame tf = { .eax = 101, .ebx = U_ARGS, .ecx = 64 };
    desktop_select(b->t);
    int e = proc_syscall(&tf);
    if (!e) {
        CHECK(!ua_read(p->memory, &c, U_ARGS, 64));
        if (a->operation == CIUKI_SECURITY_SESSION_CREATE) {
            uint64_t created;
            CHECK(security_console_created(&created) && created == g_ticks);
        }
        a->result = c.result; a->state = c.state;
        if (out) CHECK(!ua_read(p->memory, out, U_OUT, out_bytes));
    }
    park();
    return e;
}
static int b_send(void *ctx, int fd, const struct ciuki_message *m)
{
    struct bind *b = ctx; struct process *p = b->t->process;
    desktop_select(b->t); CHECK(!ua_write(p->memory, U_MSG, m, sizeof(*m)));
    int e = channel_send(p, fd, U_MSG, DONTWAIT);
    park(); return e;
}
static int b_recv(void *ctx, int fd, struct ciuki_message *m)
{
    struct bind *b = ctx; struct process *p = b->t->process;
    desktop_select(b->t);
    int r = channel_recv(p, fd, U_MSG, DONTWAIT);
    if (r == 1) CHECK(!ua_read(p->memory, m, U_MSG, sizeof(*m)));
    park(); return r;
}
static int b_close(void *ctx, int fd)
{ struct bind *b = ctx; desktop_select(b->t); int e = desktop_close(b->t->process, fd); park(); return e; }
static uint64_t b_now(void *ctx) { (void)ctx; return g_ticks; }

/* LOGON's seam. */
static struct bind logon_bind;
static uint32_t boot_flags_value;
static unsigned power_calls; static unsigned power_last; static int power_result;
static int power_progress;
static int l_power_query(void *ctx) { (void)ctx; return power_progress; }
static int l_wait(void *ctx, const int *fds, unsigned count, unsigned ms) { (void)ctx; (void)fds; (void)ms; return (int)count; }
static int l_boot_flags(void *ctx, uint32_t *flags) { (void)ctx; *flags = boot_flags_value; return 0; }
static uint32_t power_session_last;
static int l_power(void *ctx, unsigned action, uint32_t session)
{ (void)ctx; power_calls++; power_last = action; power_session_last = session; return power_result; }
static int l_pids(void *ctx, uint32_t *pids, unsigned capacity)
{
    (void)ctx; unsigned n = 0;
    for (unsigned i = 1; i < CIUKI_PROCESS_MAX && n < capacity; i++) {
        struct process *p = proc_at_slot(i);
        if (p && p->state == PROC_LIVE) pids[n++] = p->pid;
    }
    return (int)n;
}
static unsigned logon_logs;
static char volume_failure[160];
/* fx-secfix: LOGON's interactive refusal records (sec-user-06), by status. */
static unsigned refused_eacces, refused_eagain, refused_other;
#ifdef CIUKI_H12_ACCOUNTS
/* fx-secusers: LOGON's automatic-logon decisions (sec-users su-01/12/13 match these records). */
static unsigned autologon_requested, autologon_not_applicable;
#endif
static void l_log(void *ctx, const char *line) {
    (void)ctx; logon_logs++;
#ifdef CIUKI_H12_ACCOUNTS
    if (!strcmp(line, "[logon] automatic logon requested")) autologon_requested++;
    if (!strncmp(line, "[logon] automatic logon not applicable ", 39)) autologon_not_applicable++;
#endif
    if (!strncmp(line, "[logon] authentication refused ", 31)) {
        if (!strcmp(line, "[logon] authentication refused action=2 status=-13")) refused_eacces++;
        else if (!strcmp(line, "[logon] authentication refused action=2 status=-11")) refused_eagain++;
        else refused_other++;
    }
    if (strstr(line,"session start failed:") && strstr(line,"C: read-only"))
        snprintf(volume_failure,sizeof(volume_failure),"%s",line);
    if (verbose) printf("  %s\n", line);
}
static const char *readonly_cause;
static int l_volume_readonly(void *ctx,char *cause,unsigned bytes)
{ (void)ctx; if (!readonly_cause) return 0; snprintf(cause,bytes,"%s",readonly_cause); return 1; }
/* sec-k08 (U4-3): call-73 firmware resume/critical counts LOGON samples. */
static uint32_t fw_resumes;
static int l_resumes(void *ctx, uint32_t *count) { (void)ctx; *count = fw_resumes; return 0; }
static int recovery_pending;   /* fx-bc-st2: System Recovery's lease or first-start import */
static int l_recovery_blocked(void *ctx) { (void)ctx; return recovery_pending; }
/* fx-bc-net7 round 3: the boot-time LMHOSTS #PRE preload (lead decision:
 * the SYSTEM logon service runs it). The first attempts find no network. */
static unsigned preload_calls, preload_down;
static int l_netbios_preload(void *ctx, unsigned *loaded)
{ (void)ctx; preload_calls++; if (preload_down) { preload_down--; return -ENETDOWN; } *loaded = 3; return 0; }
/* fx-diskresize: C:'s online repair (call 99 SCAN_PROGRESS) and the boot
 * repair request, as the storage worker would answer them. */
static unsigned scan_starts, scan_queries, scan_schedules;
static int scan_start_error, scan_schedule_error;
static uint32_t scan_state_value, scan_percent_value;
static int l_scan(void *ctx,unsigned action,uint32_t *state,uint32_t *percent,int32_t *result)
{
    (void)ctx;
    if (action==CIUKI_SCAN_START) {
        scan_starts++;
        if (scan_start_error) return scan_start_error;
        scan_state_value=CIUKI_SCAN_CHECKING; scan_percent_value=0;
    } else { CHECK(action==CIUKI_SCAN_QUERY); scan_queries++; }
    *state=scan_state_value; *percent=scan_percent_value; *result=scan_state_value==CIUKI_SCAN_FAILED ? -EROFS : 0;
    return 0;
}
static int l_scan_schedule(void *ctx) { (void)ctx; scan_schedules++; return scan_schedule_error; }
static struct lgn_sys logon_sys = { &logon_bind, b_security, b_send, b_recv, b_close, l_wait, b_now,
                                          l_boot_flags, l_power, l_pids, l_log, l_resumes, l_power_query, l_recovery_blocked,
                                          l_netbios_preload, l_volume_readonly, l_scan, l_scan_schedule, NULL };
static struct lgn logon;
static struct process *logon_p, *ui_p, *account_p;

/* ACCOUNT's seam (kernel_sys.h), as sec-int-01. */
static struct proc_thread *account_thread;
static int in_responder;
static void account_responder(void);
int acct_sys_security(struct ciuki_security_args *a, const void *in, uint32_t in_bytes, void *out, uint32_t out_bytes)
{
    struct bind b = { account_thread };
    return b_security(&b, a, in, in_bytes, out, out_bytes);
}
int acct_sys_channel_send(int fd, const struct ciuki_message *m) { struct bind b = { account_thread }; return b_send(&b, fd, m); }
int acct_sys_channel_recv(int fd, struct ciuki_message *m, int wait) { (void)wait; struct bind b = { account_thread }; return b_recv(&b, fd, m); }
int acct_sys_close(int fd) { struct bind b = { account_thread }; return b_close(&b, fd); }
/* ACCOUNT waits for LOGON's AUTH_OUTCOME acknowledgment: LOGON runs meanwhile. */
int acct_sys_wait_readable(const int *fds, unsigned count, unsigned timeout_ms)
{
    (void)fds; (void)timeout_ms;
    g_ticks += 1;
    if (!in_responder) { in_responder = 1; account_responder(); in_responder = 0; }
    return (int)count;
}
uint32_t acct_sys_pid(void) { return account_thread->process->pid; }
int acct_sys_pids(uint32_t *pids, unsigned capacity) { return l_pids(NULL, pids, capacity); }
uint64_t acct_sys_monotonic_ms(void) { return g_ticks; }
static unsigned entropy_counter;
static int entropy_busy; /* fx-safefirst: the kernel pool is still initialising (EAGAIN) */
int acct_sys_entropy(void *buffer, size_t bytes)
{ if (entropy_busy) return -EAGAIN; uint8_t *b = buffer; for (size_t i = 0; i < bytes; i++) b[i] = (uint8_t)(++entropy_counter * 7u); return 0; }
int acct_sys_boot_flags(uint32_t *flags) { *flags = boot_flags_value; return 0; }
int acct_sys_bootstrap_material(uint64_t volume, void *buffer, size_t bytes)
{ if (!volume) return -EINVAL; return acct_sys_entropy(buffer,bytes); }
int acct_sys_file_present(const char *path) { return strstr(path, "/System/Assets/AccountPictures/") != NULL; }
void acct_sys_log(const char *line) { if (verbose || service_records) printf("  %s\n", line); }
static struct acct_server acct_srv;
static struct fake fake;
static void account_step(void)
{
    if (!acct_srv.opened) (void)acct_server_open(&acct_srv, g_ticks);
    acct_server_accept(&acct_srv);
    int fds[ACCT_KERNEL_LINKS]; unsigned n = acct_kernel_adapter_fds(&acct_srv.kernel, fds, ACCT_KERNEL_LINKS);
    for (unsigned i = 0; i < n; i++) acct_server_serve(&acct_srv, fds[i]);
    (void)acct_server_work(&acct_srv, 250);
    acct_server_sweep(&acct_srv);
}
static void account_responder(void) { if (logon_bind.t) lgn_pass(&logon); }

/* PID 1's pass and the session children's readiness. */
static void pid1(void) { g_current = &controller; security_poll(); secure_console_poll(); proc_collect(); }
static int auto_ready = 1, ready_status, w32_ready_status;
static uint32_t readied[2];
static void ready_child(const struct ciuki_security_launch *l, int status)
{
    struct process *p = proc_find(l->pid); CHECK(p);
    desktop_select(thread_of(p));
    struct ciuki_message m = { .length = 16 }; uint32_t words[] = { 1, l->launch_id, l->launch_generation, (uint32_t)status };
    memcpy(m.data, words, 16); CHECK(!ua_write(p->memory, U_OUT, &m, sizeof(m)));
    CHECK(!channel_send(p, l->child_ready_fd, U_OUT, DONTWAIT));
    park();
}
static void children(void)
{
    if (!auto_ready || logon.session.phase != LGN_POLL) return;
    for (unsigned i = 0; i < 2; i++) {
        const struct ciuki_security_launch *l = &logon.session.launch[i];
        if (!l->launch_id || readied[i] == l->launch_id || l->state != CIUKI_SECURITY_LAUNCH_PREPARING) continue;
        if (i == 0 && readied[1] != logon.session.launch[1].launch_id) continue; /* w32srv first */
        ready_child(l, i == 0 ? ready_status : w32_ready_status); readied[i] = l->launch_id;
    }
}
static int world_depth;
static void world(void)
{
    if (world_depth++) { world_depth--; return; }
    account_step();
    if (logon_bind.t) lgn_pass(&logon);
    children();
    pid1();
    g_ticks += 5;
    world_depth--;
}
#define RUN_UNTIL(cond, steps) do { unsigned _n = 0; while (!(cond)) { CHECK(++_n < (steps)); world(); } } while (0)

/* ---- clients through the production CSC1 client ------------------------- */
#ifdef CIUKI_RUNTIME_UI
static unsigned ui_ticking, ui_tick_waits;   /* fx-logonframe: LOGON passes a LOGON_UI tick waited for */
#define UI_TICK_WAIT() do { if (ui_ticking) ui_tick_waits++; } while (0)
#else
#define UI_TICK_WAIT() do { } while (0)
#endif
#ifdef CIUKI_RUNTIME_UI
/* fx-logonframe round 2: the kernel's service exchanges (channel.c) held full
 * until this many client waits have passed (0: not held). */
static unsigned exchanges_held_waits; static uint32_t exchanges_saved;
static void exchanges_wait(void)
{
    if (exchanges_held_waits && !--exchanges_held_waits) service_exchanges = exchanges_saved;
}
#define EXCHANGES_WAIT() exchanges_wait()
#else
#define EXCHANGES_WAIT() do { } while (0)
#endif
static int c_wait(void *ctx, int fd, unsigned ms) { (void)ctx; (void)fd; (void)ms; UI_TICK_WAIT(); EXCHANGES_WAIT(); world(); return 1; }
static struct bind ui_bind, desk_bind;
static const struct lgn_client_sys ui_sys = { &ui_bind, b_security, b_send, b_recv, c_wait, b_close, b_now };
static const struct lgn_client_sys desk_sys = { &desk_bind, b_security, b_send, b_recv, c_wait, b_close, b_now };
static struct lgn_client ui_logon, ui_auth, desk_logon;
static int call(struct lgn_client *c, uint32_t op, uint64_t generation, const void *body, size_t n, void *reply,
                size_t cap, size_t *used)
{
    int status = 0;
    for (unsigned attempt = 0;; attempt++) {
        int e = lgn_client_call(c, op, generation, body, n, reply, cap, used, &status, 20000);
        if (!e) return status;
        if (verbose) printf("  client op=%u transport=%d\n", op, e);
        CHECK(attempt < 3);        /* a link to a dead LOGON is reconnected once */
        world();
    }
}
static struct lgn_state ui_state(uint32_t command, uint32_t session, uint32_t console, int *status)
{
    struct lgn_ui_command c = { command, session, console }; uint8_t body[32], reply[96]; size_t used = 0;
    CHECK(!lgn_ui_command_encode(&c, body, 32));
    int s = call(&ui_logon, LGN_OP_UI_STATE, 0, body, 32, reply, sizeof(reply), &used);
    if (status) *status = s; else CHECK(!s);
    struct lgn_state st; memset(&st, 0, sizeof(st));
    if (!s) { CHECK(used == 96); CHECK(!lgn_state_decode(&st, reply, 96)); }
    return st;
}
static struct lgn_state state(void) { return ui_state(LGN_CMD_QUERY, 0, 0, NULL); }
static int ui_event(uint32_t op, uint32_t action, uint32_t session, uint32_t console, struct lgn_progress *p)
{
    uint8_t body[32] = { 0 }, reply[16]; size_t used = 0;
    uint32_t words[4] = { 1, action, session, console }; memcpy(body, words, 16);
    int s = call(&ui_logon, op, 0, body, 32, reply, 16, &used);
    if (!s) { CHECK(used == 16 && !lgn_progress_decode(p, reply, 16)); }
    return s;
}
static int ui_begin(uint32_t action, uint32_t uid, const char *name, uint32_t session, uint32_t console, uint8_t challenge[64])
{
    struct acct_begin b; memset(&b, 0, sizeof(b));
    b.action = action; b.session = session; b.console = console; b.selector = name ? 2 : 1; b.uid = name ? 0 : uid;
    if (name) strcpy(b.name, name);
    uint8_t body[64]; size_t used = 0;
    CHECK(!acct_begin_encode(&b, 0, body, 64));
    int s = call(&ui_logon, LGN_OP_BEGIN_AUTH, 0, body, 64, challenge, 64, &used);
    if (!s) CHECK(used == 64);
    return s;
}
static int ui_submit(const uint8_t challenge[64], const char *name, const char *secret, struct lgn_progress *p)
{
    uint8_t body[LGN_SUBMIT_BYTES], reply[16]; size_t used = 0;
    CHECK(!lgn_submit_encode(challenge, name, secret, "", body));
    int s = call(&ui_logon, LGN_OP_SUBMIT_AUTH, 0, body, LGN_SUBMIT_BYTES, reply, 16, &used);
    lgn_wipe(body, sizeof(body));
    if (!s) CHECK(used == 16 && !lgn_progress_decode(p, reply, 16));
    return s;
}
/* One complete Welcome/unlock exchange; returns the progress disposition. */
static struct lgn_progress authenticate(uint32_t action, uint32_t uid, const char *name, const char *secret)
{
    struct lgn_state st = state();
    uint8_t challenge[64]; struct lgn_progress p = { 0, 0, 0 };
    int s = ui_begin(action, uid, name, action == 3 ? st.session : 0, action == 3 ? st.console : 0, challenge);
    if (s) { p.disposition = LGN_FAILED; p.status = s; return p; }
    CHECK(a32(challenge + 16) && a32(challenge + 16) != CIUKI_UID_INVALID);
    CHECK(!ui_submit(challenge, name && action == 2 ? name : "", secret, &p));
    lgn_wipe(challenge, sizeof(challenge));
    return p;
}
static unsigned ui_list(char names[ACCT_MAX][32])
{
    uint8_t reply[16 + 144 * ACCT_MAX]; size_t used = 0;
    CHECK(!call(&ui_auth, LGN_AUTH_LIST, 0, NULL, 0, reply, sizeof(reply), &used));
    unsigned n = a32(reply + 4); CHECK(used == 16 + 144 * n);
    for (unsigned i = 0; i < n; i++) memcpy(names[i], reply + 16 + 144 * i + 16, 32);
    return n;
}
static void desk_connect(void)
{
    struct process *d = proc_find(logon.session.launch[0].pid); CHECK(d);
    desk_bind.t = thread_of(d);
    lgn_client_close(&desk_logon);
    lgn_client_init(&desk_logon, &desk_sys, LGN_SERVICE_LOGON, LGN_ROLE_LOGON);
}
static struct lgn_session_event desk_event(uint32_t notice)
{
    struct lgn_session_notice n = { notice, logon.session.id }; uint8_t body[32], reply[64]; size_t used = 0;
    CHECK(!lgn_notice_encode(&n, body, 32));
    CHECK(!call(&desk_logon, LGN_OP_SESSION_EVENT, 0, body, 32, reply, 64, &used));
    struct lgn_session_event ev; CHECK(used == 64 && !lgn_event_decode(&ev, reply, 64));
    return ev;
}
static int desk_lock(struct lgn_progress *p)
{
    struct acct_ui_event ev = { 1, logon.session.id, 0, 0 }; uint8_t body[32], reply[16]; size_t used = 0;
    CHECK(!acct_event_encode(5, 0, &ev, body, 32));
    int s = call(&desk_logon, LGN_OP_SESSION_LOCK, 0, body, 32, reply, 16, &used);
    if (!s) CHECK(used == 16 && !lgn_progress_decode(p, reply, 16));
    return s;
}

/* ---- fixture ------------------------------------------------------------- */
static struct proc_thread *role_fixture(uint32_t role, struct process **out)
{
    CHECK(!proc_prepare(proc_supervisor(), out));
    CHECK(!security_role_prepare(proc_supervisor(), *out, role, security_role_image(role)));
    struct ciuki_file f = fixture_file(); struct proc_strings *s = proc_strings_new();
    CHECK(s && !proc_strings_add(s, "role", 5, false)); CHECK(!prepare_image(*out, &f, s, 0)); proc_strings_free(s);
    if (role == CIUKI_SECURITY_ROLE_LOGON_UI) CHECK(!security_trusted_prepare(*out));
    proc_publish(*out, 0);
    (*out)->actions[SIGCHLD].handler = SIG_IGN;
    return thread_of(*out);
}
static void ui_start(void)
{
    ui_bind.t = role_fixture(CIUKI_SECURITY_ROLE_LOGON_UI, &ui_p);
    lgn_client_init(&ui_logon, &ui_sys, LGN_SERVICE_LOGON, LGN_ROLE_LOGON);
    lgn_client_init(&ui_auth, &ui_sys, LGN_SERVICE_AUTH, LGN_ROLE_ACCOUNT);
    int32_t input = -1;
    for (int32_t fd = 0; fd < CIUKI_OPEN_MAX; fd++) {
        struct desktop_description *d = desktop_fd(ui_p, fd);
        if (d && d->kind == DESKTOP_INPUT) input = fd;
    }
    CHECK(input >= 0 && !desktop_fcntl(ui_p, input, F_SETFL, O_NONBLOCK));
}
static void logon_start(void)
{
    logon_bind.t = role_fixture(CIUKI_SECURITY_ROLE_LOGON, &logon_p);
    CHECK(!lgn_init(&logon, &logon_sys));
}
static void boot(int ready)
{
    fake_provision(&fake, ready);
    struct acct_store store = fake_store(&fake);
    CHECK(!acct_server_init(&acct_srv, &store, 1));
    account_thread = role_fixture(CIUKI_SECURITY_ROLE_ACCOUNT, &account_p);
    logon_start();
    ui_start();
    CHECK(security_attention_armed());
}
static const struct ciuki_credential *desktop_credential(void)
{
    struct process *d = proc_find(logon.session.launch[0].pid); CHECK(d);
    return security_credential(d);
}
static bool gate_trusted(void) { struct grants_console_state st; grants_console_snapshot(&st); return st.trusted; }
static uint64_t key_tick = 1000;
static void usb_key(uint16_t code, int value) { input_usb_event(INPUT_KEY, code, value, 71, ++key_tick); }
/* Physical Ctrl+Alt+Del: consumed by the kernel queue, PID 1 enters the
 * trusted console, LOGON_UI reads ATTENTION and relays it (UI_STATE). */
static struct lgn_state attention(void)
{
    usb_key(0x1d, 1); usb_key(0x38, 1); usb_key(0x153, 1);
    pid1();
    usb_key(0x153, 0); usb_key(0x38, 0); usb_key(0x1d, 0);
    int32_t input = -1;
    for (int32_t fd = 0; fd < CIUKI_OPEN_MAX; fd++) { struct desktop_description *d = desktop_fd(ui_p, fd); if (d && d->kind == DESKTOP_INPUT) input = fd; }
    struct ciuki_input_event e[16]; bool seen = false;
    desktop_select(ui_bind.t); int n = grant_input_read(ui_p, input, INBUF, 16);
    if (n > 0) CHECK(!ua_read(ui_p->memory, e, INBUF, (unsigned)n * sizeof(e[0])));
    park();
    for (int i = 0; i < n; i++) seen |= e[i].type == CIUKI_INPUT_ATTENTION && e[i].code == CIUKI_SECURITY_SECURE_ATTENTION;
    CHECK(seen && gate_trusted());
    return ui_state(LGN_CMD_ATTENTION, 0, 0, NULL);
}
static void desktop_exit(void)
{
    struct process *d = proc_find(logon.session.launch[0].pid); CHECK(d);
    lgn_client_close(&desk_logon); desk_bind.t = NULL;
    stop_collect(d);
}
static void active(void)
{
    readied[0] = readied[1] = 0;
    RUN_UNTIL(logon.session.phase == LGN_ACTIVE && logon.mode == LGN_MODE_HIDDEN, 4000);
    CHECK(!gate_trusted() && grants_display_pid() == logon.session.launch[0].pid);
    desk_connect();
}
static void welcome(void) { RUN_UNTIL(!logon.session.phase && logon.mode == LGN_MODE_WELCOME, 4000); CHECK(gate_trusted()); }

#ifdef CIUKI_RUNTIME_UI
/* sec-runtime1: the production Welcome UI and both real service peers. */
static uint64_t runtime_ui_now(void *p){(void)p;return g_ticks;}
static int runtime_ui_call(void *p,unsigned service,uint32_t op,const void *body,size_t n,void *reply,size_t cap,size_t *used,int *status)
{
    (void)p;CHECK(service==LGN_SERVICE_AUTH||service==LGN_SERVICE_LOGON);
    *status=call(service==LGN_SERVICE_AUTH?&ui_auth:&ui_logon,op,0,body,n,reply,cap,used);return 0;
}
static void runtime_tile_click(struct lui *u)
{
    static uint32_t pixels[LUI_W*LUI_H];struct du_canvas c={pixels,LUI_W,LUI_H,{0,0,LUI_W,LUI_H}};
    lui_paint(u,&c);lui_presented(u,0);int found=0,x=0,y=0;
    for(unsigned i=0;i<u->item_count;i++)if(u->items[i].action==LUI_TILE&&u->items[i].index==0){
        x=u->items[i].box.x+2;y=u->items[i].box.y+2;found=1;break;
    }
    CHECK(found);struct ciuki_input_event e={.type=CIUKI_INPUT_MOTION,.value=x,.value2=y};lui_input(u,&e);
    e=(struct ciuki_input_event){.type=CIUKI_INPUT_BUTTON,.code=CIUKI_BUTTON_LEFT,.value=1};lui_input(u,&e);
    e.value=0;lui_input(u,&e);
}
static void runtime_logoff(void)
{
    struct lgn_state st=attention();(void)ui_state(LGN_CMD_LOGOFF,st.session,st.console,NULL);
    CHECK(desk_event(LGN_NOTICE_QUERY).action==LGN_ACT_LOGOFF);
    (void)desk_event(LGN_NOTICE_LOGOFF);desktop_exit();welcome();
}
static void scenario_welcome_tile(void)
{
    boot(1);active();runtime_logoff();
    static const struct lui_host host={NULL,runtime_ui_now,runtime_ui_call,NULL,NULL,NULL,NULL};struct lui u;
    lui_init(&u,&host,NULL,0);lui_tick(&u);
    CHECK(u.view==LUI_VIEW_LIST&&u.count==1&&u.accounts[0].uid==1000&&u.accounts[0].blank_logon);
    uint32_t previous=logon.session.id;readied[0]=readied[1]=0;runtime_tile_click(&u);
    RUN_UNTIL(logon.session.phase==LGN_ACTIVE&&logon.mode==LGN_MODE_HIDDEN,4000);desk_connect();
    CHECK(logon.session.id>previous&&logon.session.blank&&desktop_credential()->uid==1000&&!u.password[0]);
    lui_wipe(&u);runtime_logoff();
    /* A protected fixture record: the list must stop advertising the hint. */
    CHECK(!acct_set_password(&acct_srv.service,&acct_srv.service.db.records[2],"password1"));
    lui_init(&u,&host,NULL,0);lui_tick(&u);
    CHECK(u.count==1&&!u.accounts[0].blank_logon);runtime_tile_click(&u);
    CHECK(u.view==LUI_VIEW_PASSWORD&&!logon.session.phase);lui_wipe(&u);
    puts("runtime Welcome tile: blank authenticated, protected prompts PASS");
}

/* fx-logonframe: the session start behind the Welcome tile, with LOGON_UI's
 * state poll through the production CSC1 client. LOGON creates the session
 * and launches W32SRV and the desktop synchronously inside its pass (here:
 * world()); a blocking poll runs those passes inside the UI's tick (on the
 * T23 one dissolve frame waited 470-487 ms for them). With the poll's two
 * halves (lgn_client_post/lgn_client_receive, ui_main.c async_send and
 * async_collect) no tick waits, and the UI still follows LOADING to HIDDEN. */
static unsigned runtime_post_refused;   /* fx-logonframe round 2: posts the kernel refused for backpressure */
static int runtime_poll_send(void *p,uint32_t op,const void *body,size_t n)
{ (void)p; int e=lgn_client_post(&ui_logon,op,0,body,n,20000); runtime_post_refused+=e==-EAGAIN; return e; }
static int runtime_poll_collect(void *p,void *reply,size_t cap,size_t *used,int *status,int wait)
{ (void)p; return lgn_client_receive(&ui_logon,reply,cap,used,status,wait); }
static unsigned runtime_session_start(const struct lui_host *host, unsigned *loading_ticks)
{
    struct lui u; lui_init(&u,host,NULL,0);
    for (unsigned i=0;i<400 && !(u.state_valid && u.state.mode==LGN_MODE_WELCOME && u.count==1);i++) { lui_tick(&u); world(); }
    CHECK(u.state.mode==LGN_MODE_WELCOME && u.count==1 && u.accounts[0].blank_logon);
    readied[0]=readied[1]=0; runtime_tile_click(&u);   /* the blank account: authenticated at once */
    ui_tick_waits=0; *loading_ticks=0;
    unsigned n=0;
    while (!(logon.session.phase==LGN_ACTIVE && logon.mode==LGN_MODE_HIDDEN && u.state_valid && u.state.mode==LGN_MODE_HIDDEN)) {
        CHECK(++n<4000);
        ui_ticking=1; lui_tick(&u); ui_ticking=0;
        if (u.state_valid && u.state.mode==LGN_MODE_LOADING) (*loading_ticks)++;
        world();
    }
    CHECK(!u.query_pending || u.state.mode==LGN_MODE_HIDDEN);
    unsigned waits=ui_tick_waits;
    lui_wipe(&u); desk_connect(); runtime_logoff();
    return waits;
}
static void scenario_async_poll(void)
{
    boot(1);active();runtime_logoff();
    static const struct lui_host blocking={NULL,runtime_ui_now,runtime_ui_call,NULL,NULL,NULL,NULL};
    static const struct lui_host async={NULL,runtime_ui_now,runtime_ui_call,NULL,NULL,runtime_poll_send,runtime_poll_collect};
    unsigned loading[2]={0,0};
    unsigned waited=runtime_session_start(&blocking,&loading[0]);
    CHECK(waited>0 && loading[0]>0);   /* reproduction: the UI's tick ran LOGON's create/launch passes */
    unsigned async_waited=runtime_session_start(&async,&loading[1]);
    CHECK(async_waited==0 && loading[1]>0);
    printf("fx-logonframe session start: blocking poll waited %u LOGON passes inside UI ticks, asynchronous poll %u; "
           "loading seen in %u and %u ticks PASS\n",waited,async_waited,loading[0],loading[1]);
}

/* fx-logonframe round 2: every CIUKI_SECURITY_SERVICE_PENDING_MAX service
 * exchange of the kernel is taken (channel.c refuses a new request's first
 * fragment with -EAGAIN). LOGON_UI's state poll is refused at once and sent
 * again on later ticks; no tick waits. A synchronous call keeps its waiting
 * retries and completes when the exchanges free up. */
static void scenario_async_backpressure(void)
{
    boot(1);active();runtime_logoff();
    static const struct lui_host async={NULL,runtime_ui_now,runtime_ui_call,NULL,NULL,runtime_poll_send,runtime_poll_collect};
    struct lui u; lui_init(&u,&async,NULL,0);
    for (unsigned i=0;i<400 && !(u.state_valid && u.state.mode==LGN_MODE_WELCOME && u.count==1 && !u.query_pending);i++) { lui_tick(&u); world(); }
    CHECK(u.state.mode==LGN_MODE_WELCOME && u.count==1 && !u.query_pending);
    uint32_t saved=service_exchanges;
    service_exchanges=CIUKI_SECURITY_SERVICE_PENDING_MAX;
    runtime_post_refused=0; ui_tick_waits=0; u.next_query=0;
    for (unsigned i=0;i<20;i++) { ui_ticking=1; lui_tick(&u); ui_ticking=0; }
    unsigned refused=runtime_post_refused, waited=ui_tick_waits;
    CHECK(refused==20 && !waited && !u.query_pending && !ui_logon.pending && ui_logon.fd>=0);
    service_exchanges=saved;
    unsigned n=0;
    do { ui_ticking=1; lui_tick(&u); ui_ticking=0; world(); } while (++n<400 && (u.query_pending || u.next_query==0));
    CHECK(!u.query_pending && u.state_valid && u.state.mode==LGN_MODE_WELCOME && !ui_tick_waits && runtime_post_refused==refused);
    /* A synchronous request (an action) under the same pressure waits. */
    exchanges_saved=service_exchanges; service_exchanges=CIUKI_SECURITY_SERVICE_PENDING_MAX; exchanges_held_waits=5;
    int status=0; struct lgn_state st=ui_state(LGN_CMD_QUERY,0,0,&status);
    CHECK(!status && st.mode==LGN_MODE_WELCOME && !exchanges_held_waits);
    lui_wipe(&u);
    printf("fx-logonframe round 2 backpressure: %u state polls refused by the kernel's full service exchanges, %u UI tick waits; "
           "the poll went out once they freed; a synchronous call waited for them PASS\n",refused,waited);
}

static unsigned runtime_view_records;
static void runtime_view_log(void *p,const char *line)
{ (void)p; if(strstr(line,"[logon-ui] view"))runtime_view_records++; }
static void scenario_attention_restore(void)
{
    boot(1);active();
    uint32_t session=logon.session.id, desktop=logon.session.launch[0].pid;
    static uint32_t pixels[LUI_W*LUI_H];
    struct du_canvas c={pixels,LUI_W,LUI_H,{0,0,LUI_W,LUI_H}};
    static const struct lui_host host={NULL,runtime_ui_now,runtime_ui_call,runtime_view_log,NULL,NULL,NULL};
    struct lui u;lui_init(&u,&host,NULL,0);lui_tick(&u);
    CHECK(u.state.mode==LGN_MODE_HIDDEN);
    /* Restoration's display lease is still in flight when the physical
     * chord arrives. Keep it draining longer than a UI query interval. */
    present_busy=true;
    usb_key(0x1d,1);usb_key(0x38,1);usb_key(0x153,1);pid1();
    CHECK(attention_result==-EBUSY && gate_trusted());
    usb_key(0x153,0);usb_key(0x38,0);usb_key(0x1d,0);
    struct ciuki_input_event att={.type=CIUKI_INPUT_ATTENTION,.code=CIUKI_SECURITY_SECURE_ATTENTION};
    lui_input(&u,&att);
    CHECK(logon.enter_reason && logon.enter_mode==LGN_MODE_SECURITY);
    CHECK(logon.mode==LGN_MODE_HIDDEN && u.state.mode==LGN_MODE_HIDDEN);
    struct ciuki_input_event esc={.type=CIUKI_INPUT_KEY,.code=DU_KEY_ESC,.value=1};
    lui_input(&u,&esc);
    for(unsigned i=0;i<150;i++){world();lui_tick(&u);}
    CHECK(logon.mode==LGN_MODE_HIDDEN && runtime_view_records==0 && gate_trusted());
    present_busy=false;
    RUN_UNTIL(!logon.enter_reason && logon.mode==LGN_MODE_SECURITY,1000);
    lui_wake(&u);lui_tick(&u);
    CHECK(u.state.console==logon.session.console.console_generation);
    CHECK(logon.session.console.restore_cookie_lo || logon.session.console.restore_cookie_hi);
    lui_paint(&u,&c);lui_presented(&u,-EBUSY);lui_input(&u,&esc);
    CHECK(runtime_view_records==0 && gate_trusted());
    lui_paint(&u,&c);lui_presented(&u,0);
    CHECK(runtime_view_records==1 && u.input_ready);
    lui_input(&u,&esc);
    CHECK(logon.mode==LGN_MODE_HIDDEN && !gate_trusted());
    CHECK(logon.session.id==session && logon.session.launch[0].pid==desktop);
    /* No deferred kernel retry may reopen the menu after Cancel. */
    for(unsigned i=0;i<150;i++)world();
    CHECK(logon.mode==LGN_MODE_HIDDEN && !gate_trusted());lui_wipe(&u);
    puts("H10 SAS restore: busy restore queued, no premature screen/view, pre-ready Esc discarded, ready Esc returns same session PASS");
}

#endif

/* ---- scenarios ------------------------------------------------------------ */
/* fx-t31-ui review: INPUT_POINTER_TRACK through grant_input_devctl reaches
 * the tracker (it was numbered as INPUT_FORCE_CONTROL and refused). */
static unsigned track_publications;
static struct ciuki_pointer_track track_seen;
int pointer_track_publish(const struct ciuki_pointer_track *t)
{ track_publications++; track_seen=*t; return t->size==sizeof(*t) || t->size==CIUKI_POINTER_TRACK_V1_SIZE ? 0 : -EINVAL; }
static int track_call(struct process *p, struct ciuki_pointer_track *t, unsigned bytes)
{
    int32_t input=-1;
    for (int32_t fd=0;fd<CIUKI_OPEN_MAX;fd++) {
        struct desktop_description *d=desktop_fd(p,fd);
        if (d && d->kind==DESKTOP_INPUT) input=fd;
    }
    CHECK(input>=0);
    desktop_select(thread_of(p));
    CHECK(!ua_write(p->memory,U_OUT,t,sizeof(*t)));
    int e=grant_input_devctl(p,input,INPUT_POINTER_TRACK,U_OUT,bytes);
    park();
    return e;
}
/* fx-dinputdirect: INPUT_LEASE_ROUTE through grant_input_devctl reaches
 * proc/lease_input.c only for the active session desktop's input grant. */
static unsigned lease_routes;
int lease_input_route(struct process *desktop, struct ciuki_input_lease *s)
{ (void)desktop; lease_routes++; s->flags|=CIUKI_INPUT_LEASE_ARM; return 0; }
static int lease_route_call(struct process *p, struct ciuki_input_lease *s, unsigned bytes)
{
    int32_t input=-1;
    for (int32_t fd=0;fd<CIUKI_OPEN_MAX;fd++) {
        struct desktop_description *d=desktop_fd(p,fd);
        if (d && d->kind==DESKTOP_INPUT) input=fd;
    }
    CHECK(input>=0);
    desktop_select(thread_of(p));
    CHECK(!ua_write(p->memory,U_OUT,s,sizeof(*s)));
    int e=grant_input_devctl(p,input,INPUT_LEASE_ROUTE,U_OUT,bytes);
    park();
    return e;
}
static int pointer_call(struct process *p, uint32_t op, struct ciuki_pointer_position *pos, unsigned bytes)
{
    int32_t input=-1;
    for (int32_t fd=0;fd<CIUKI_OPEN_MAX;fd++) {
        struct desktop_description *d=desktop_fd(p,fd);
        if (d && d->kind==DESKTOP_INPUT) input=fd;
    }
    CHECK(input>=0);
    desktop_select(thread_of(p));
    CHECK(!ua_write(p->memory,U_OUT,pos,sizeof(*pos)));
    int e=grant_input_devctl(p,input,op,U_OUT,bytes);
    if (!e && op==INPUT_POINTER_GET) CHECK(!ua_read(p->memory,pos,U_OUT,sizeof(*pos)));
    park();
    return e;
}
static void scenario_ready(void)
{
    /* This service harness otherwise needs no physical framebuffer. */
    device.width=640; device.height=480; device.generation=1;
    boot(1);
    active();
    CHECK(logon.autologon_done && logon.session.blank && !strcmp(logon.session.name, "CiukiUser"));
    const struct ciuki_credential *c = desktop_credential();
    CHECK(c->uid == 1000 && c->primary_gid == 545 && c->group_count == 2 && c->groups[0] == 544 && c->groups[1] == 545 &&
          c->session_id == logon.session.id && c->flags == CIUKI_CRED_INTERACTIVE);
    CHECK(!strcmp(last_profile, "/Windows/Profiles/u000003e8") && owner_verifies == 1);
    /* The session desktop keeps the interim desktop's termination authority (spawn.c). */
    struct process *dp = proc_find(logon.session.launch[0].pid); int authority = 0;
    /* fx-t23desk: the session desktop's input/compositor thread has the
     * interim desktop's compositor class (supervisor.c), not P_NORMAL. */
    CHECK(dp && thread_of(dp) && thread_of(dp)->task->prio == P_INTERACTIVE);
    CHECK(thread_of(ui_p)->task->prio != P_INTERACTIVE);
    struct ciuki_pointer_position pos={.size=sizeof(pos)};
    CHECK(!pointer_call(dp,INPUT_POINTER_GET,&pos,sizeof(pos)));
    pos.x=31;pos.y=27;
    CHECK(!pointer_call(dp,INPUT_POINTER_SET,&pos,sizeof(pos)));
    device.width=device.height=16;
    CHECK(!pointer_call(dp,INPUT_POINTER_GET,&pos,sizeof(pos)) && pos.x==15 && pos.y==15);
    device.width=640; device.height=480;
    CHECK(!pointer_call(dp,INPUT_POINTER_GET,&pos,sizeof(pos)) && pos.x==31 && pos.y==27);
    pos.size--;
    CHECK(pointer_call(dp,INPUT_POINTER_GET,&pos,sizeof(pos))==-EINVAL);
    pos.size++;
    CHECK(pointer_call(ui_p,INPUT_POINTER_GET,&pos,sizeof(pos))==-EBUSY);
    CHECK(pointer_call(ui_p,INPUT_POINTER_SET,&pos,sizeof(pos))==-EBUSY);
    CHECK(pointer_call(dp,INPUT_POINTER_SET,&pos,sizeof(pos)-1)==-EINVAL);
    pos.generation++;
    CHECK(pointer_call(dp,INPUT_POINTER_SET,&pos,sizeof(pos))==-EAGAIN);
    pos.generation--;pos.x=-1;
    CHECK(pointer_call(dp,INPUT_POINTER_SET,&pos,sizeof(pos))==-EINVAL);
    {   /* fx-t31-ui review: the pointer tracker's publication */
        struct ciuki_pointer_track t={.size=sizeof(t),.generation=1,.flags=CIUKI_POINTER_TRACK_ARMED,.sequence=7,.x=31,.y=27,.speed=8};
        CHECK(INPUT_POINTER_TRACK!=INPUT_FORCE_CONTROL);
        CHECK(!track_call(dp,&t,sizeof(t)) && track_publications==1 && track_seen.x==31 && track_seen.sequence==7);
        CHECK(track_call(dp,&t,sizeof(t)-4)==-EINVAL && track_publications==1);
        CHECK(track_call(ui_p,&t,sizeof(t))==-EBUSY && track_publications==1);
        /* fx-gamecursor2: the record before the map fields (60 bytes) still
         * passes; its size field must say so. */
        t.size=CIUKI_POINTER_TRACK_V1_SIZE;
        CHECK(!track_call(dp,&t,CIUKI_POINTER_TRACK_V1_SIZE) && track_publications==2 && track_seen.size==60);
        CHECK(track_call(dp,&t,sizeof(t))==-EINVAL && track_publications==2);
        t.size=sizeof(t);
    }
    {   /* fx-dinputdirect: the mouse route to the full-screen lease holder */
        struct ciuki_input_lease r={.size=sizeof(r),.flags=CIUKI_INPUT_LEASE_ARM,.holder=99,.width=640,.height=480,.speed=8,.scale=1};
        CHECK(!lease_route_call(dp,&r,sizeof(r)) && lease_routes==1);
        CHECK(lease_route_call(dp,&r,sizeof(r)-4)==-EINVAL && lease_routes==1);
        CHECK(lease_route_call(ui_p,&r,sizeof(r)) && lease_routes==1);   /* the trusted UI's grant never routes */
    }
    for (unsigned i = 0; i < CIUKI_OPEN_MAX; i++) authority += dp->fds[i].object && proc_authority_object(dp->fds[i].object);
    CHECK(authority == 1);
    struct lgn_state st = state();
    CHECK(st.mode == LGN_MODE_HIDDEN && st.owner_uid == 1000 && !strcmp(st.owner_name, "CiukiUser") &&
          (st.flags & LGN_STATE_BLANK) && (st.flags & LGN_STATE_SESSION) && !(st.flags & LGN_STATE_SAFE));
    struct lgn_session_event ev = desk_event(LGN_NOTICE_QUERY);
    CHECK(ev.action == LGN_ACT_NONE && ev.uid == 1000 && !strcmp(ev.name, "CiukiUser") && ev.flags == LGN_EVENT_BLANK);
    CHECK((state().flags & LGN_STATE_DESKTOP) && console_changes);
    /* w32srv's end-session writer: the desktop's call-101 service-6 link is
     * attested by the ACCEPT record (peer role DESKTOP, its session, its pid). */
    {
        struct process *w = proc_find(logon.session.launch[1].pid); CHECK(w);
        struct bind wb = { thread_of(w) };
        struct ciuki_security_link in = { .version = 1, .size = 64, .service = CIUKI_SECURITY_SERVICE_W32SRV }, out;
        struct ciuki_security_args a = { .version = 1, .size = 64, .operation = CIUKI_SECURITY_SERVICE_CONNECT };
        CHECK(!b_security(&desk_bind, &a, &in, 64, &out, 64) && out.server_role == CIUKI_SECURITY_ROLE_W32SRV);
        int32_t client = out.endpoint_fd;
        a = (struct ciuki_security_args){ .version = 1, .size = 64, .operation = CIUKI_SECURITY_SERVICE_ACCEPT };
        CHECK(!b_security(&wb, &a, &in, 64, &out, 64));
        CHECK(out.peer_role == CIUKI_SECURITY_ROLE_DESKTOP && out.peer_pid == logon.session.launch[0].pid &&
              out.session_id == logon.session.id);
        CHECK(!b_close(&wb, out.endpoint_fd) && !b_close(&desk_bind, client));
    }
    puts("H10 ready boot: autologon of password-less CiukiUser through AUTOLOGON, SESSION_CREATE, w32srv then desktop launch, initial activation; uid 1000, groups 544+545, profile u000003e8 PASS");
    /* The #PRE preload ran at start; a network still down is retried after 5 s, then never again. */
    CHECK(preload_calls >= 1 && logon.preload_done);
    {
        unsigned before = preload_calls;
        logon.preload_done = 0; logon.preload_tries = 0; logon.preload_at = 0; preload_down = 1;
        lgn_step(&logon, 0); CHECK(preload_calls == before + 1 && !logon.preload_done && logon.preload_at == g_ticks + 5000);
        lgn_step(&logon, 0); CHECK(preload_calls == before + 1);
        g_ticks += 5000; lgn_step(&logon, 0); CHECK(preload_calls == before + 2 && logon.preload_done);
        g_ticks += 60000; lgn_step(&logon, 0); CHECK(preload_calls == before + 2);
        CHECK(logon_p->subject && security_subject_credential(logon_p->subject)->uid == CIUKI_UID_SYSTEM);   /* it runs as SYSTEM */
    }
    puts("fx-bc-net7 boot #PRE preload: once at start by the SYSTEM logon service, retried while the network is down PASS");

    /* Lock of a password-less owner: guidance, never a false lock. */
    struct lgn_progress p;
    CHECK(!desk_lock(&p) && p.status == LGN_STATUS_NO_PASSWORD && !gate_trusted() && logon.mode == LGN_MODE_HIDDEN);
    /* Secure attention -> security menu; Cancel restores the same session. */
    uint32_t session = logon.session.id;
    st = attention();
    CHECK(st.mode == LGN_MODE_SECURITY && st.session == session && gate_trusted());
    CHECK(!pointer_call(ui_p,INPUT_POINTER_GET,&pos,sizeof(pos)) && pos.x==31 && pos.y==27);
    pos.x=13;pos.y=17;
    CHECK(!pointer_call(ui_p,INPUT_POINTER_SET,&pos,sizeof(pos)));
    CHECK(pointer_call(dp,INPUT_POINTER_SET,&pos,sizeof(pos))==-EBUSY);
    CHECK(!ui_event(LGN_OP_LOCK_EVENT, LGN_EVENT_MENU_RETURN, st.session, st.console, &p) && !p.status);
    CHECK(!gate_trusted() && logon.mode == LGN_MODE_HIDDEN && logon.session.id == session);
    CHECK(!pointer_call(dp,INPUT_POINTER_GET,&pos,sizeof(pos)) && pos.x==13 && pos.y==17);
    puts("H10 pointer hand-over: desktop/trusted/desktop position, inactive owners, generation and bounds PASS");
    /* Task Manager: back to the desktop, which receives the action once. */
    st = attention();
    st = ui_state(LGN_CMD_TASKMGR, st.session, st.console, NULL);
    CHECK(st.mode == LGN_MODE_HIDDEN && !gate_trusted());
    CHECK(desk_event(LGN_NOTICE_QUERY).action == LGN_ACT_TASKMGR && desk_event(LGN_NOTICE_QUERY).action == LGN_ACT_NONE);
    /* Lock from the menu for a blank owner: guidance, the menu stays. */
    st = attention();
    CHECK(!ui_event(LGN_OP_LOCK_EVENT, LGN_EVENT_LOCK, st.session, st.console, &p) && p.status == LGN_STATUS_NO_PASSWORD);
    st = state(); CHECK(st.mode == LGN_MODE_SECURITY && st.message == LGN_MSG_BLANK_LOCK && gate_trusted());
    int status = 0;
    (void)ui_state(LGN_CMD_LOGOFF, st.session, st.console + 1, &status); CHECK(status == -EAGAIN);
    (void)ui_state(LGN_CMD_LOGOFF, st.session + 1, st.console, &status); CHECK(status == -EACCES);
    /* Log Off from the menu: the desktop runs its query/veto, then ends. */
    st = ui_state(LGN_CMD_LOGOFF, st.session, st.console, NULL);
    CHECK(st.mode == LGN_MODE_HIDDEN && desk_event(LGN_NOTICE_QUERY).action == LGN_ACT_LOGOFF);
    CHECK(desk_event(LGN_NOTICE_LOGOFF).action == LGN_ACT_NONE && logon.session.end == LGN_END_LOGOFF);
    desktop_exit();
    welcome();
    st = state(); CHECK(st.message == LGN_MSG_NONE && !(st.flags & LGN_STATE_SESSION));
    for (unsigned i = 0; i < 400; i++) world();
    CHECK(!logon.session.phase && logon.mode == LGN_MODE_WELCOME); /* no automatic logon after Log Off */
    puts("H10 ready session: blank lock guidance, Ctrl+Alt+Del menu Cancel/Task Manager/Lock guidance, stale and foreign console refused, menu Log Off through the desktop, Welcome without autologon PASS");

    /* Welcome: enabled accounts only; disabled/unknown names refused. */
    char names[ACCT_MAX][32];
    CHECK(ui_list(names) == 1 && !strcmp(names[0], "CiukiUser"));
    uint8_t challenge[64];
    /* Generic refusal; the account service then holds every authentication
     * request for its bounded 1 s retry delay (contract 3.2). fx-secfix
     * (su-03): each refused interactive attempt writes LOGON's record, also
     * when ACCOUNT refuses the name at the challenge (no outcome follows). */
    refused_eacces = refused_eagain = refused_other = 0;
    CHECK(ui_begin(2, 0, "Guest", 0, 0, challenge) == -EACCES);
    CHECK(refused_eacces == 1 && !refused_eagain && !refused_other);
    CHECK(ui_begin(2, 0, "CiukiUser", 0, 0, challenge) == -EAGAIN);
    CHECK(refused_eacces == 1 && refused_eagain == 1 && !refused_other);
    g_ticks += 1000;
    CHECK(ui_begin(2, 0, "CiukiAdministrator", 0, 0, challenge) == -EACCES);
    g_ticks += 1000;
    CHECK(ui_begin(2, 0, "Nobody", 0, 0, challenge) == -EACCES);
    g_ticks += 1000;
    CHECK(ui_begin(2, 501, NULL, 0, 0, challenge) == -EACCES);
    g_ticks += 1000;
    CHECK(refused_eacces == 4 && refused_eagain == 1 && !refused_other);
    struct acct_begin bad = { .action = 2, .selector = 2 }; strcpy(bad.name, "bad/name"); uint8_t body[64];
    /* fx-accounts2: spaces are allowed in names; '/' never is (MS-SAMR). */
    CHECK(acct_begin_encode(&bad, 0, body, 64) == -EINVAL && !lgn_name_syntax("bad/name") && lgn_name_syntax("good name"));
    CHECK(!logon.session.phase && gate_trusted());
    p = authenticate(2, 1000, NULL, "wrongpassword");
    CHECK(p.disposition == LGN_FAILED && p.status == -EACCES && p.retry_after_ms == 1000 && !logon.session.phase);
    CHECK(refused_eacces == 5 && !refused_other);   /* the wrong password: the outcome's record, once */
    CHECK(authenticate(2, 1000, NULL, "").status == -EAGAIN && !logon.session.phase);
    g_ticks += 1000;
    p = authenticate(2, 0, "ciukiuser", "");
    CHECK(p.disposition == LGN_AUTHENTICATED && !p.status);
    active();
    CHECK(logon.session.id == session + 1 && logon.session.blank && desktop_credential()->uid == 1000);
    /* fx-vmpolish: the name typed as "ciukiuser" finds the account; the session,
     * the Start menu's notice and the lock screen carry the stored spelling. */
    CHECK(!strcmp(logon.session.name, "CiukiUser") && !strcmp(state().owner_name, "CiukiUser"));
    CHECK(!strcmp(desk_event(LGN_NOTICE_QUERY).name, "CiukiUser"));
    /* The desktop crashes: trusted gate, session collected, notice. */
    desktop_exit();
    /* fx-logon-latency: LOGON_UI asks right after the kernel concealed the
     * session. The answer already names the trusted screen; before, LOGON
     * answered HIDDEN until its next WATCH_MS turn and the UI then waited
     * LUI_HIDDEN_QUERY_MS (T23: trusted_ms=2150 on every logoff). */
    CHECK(logon.mode == LGN_MODE_HIDDEN && logon.session.phase == LGN_ACTIVE);
    logon.session.next_poll = g_ticks + 100000;   /* no scheduled turn can help */
    st = state(); CHECK(st.mode == LGN_MODE_ENDING || st.mode == LGN_MODE_WELCOME);
    welcome();
    st = state(); CHECK(st.message == LGN_MSG_SESSION_ENDED);
    st = ui_state(LGN_CMD_ACKNOWLEDGE, 0, 0, NULL); CHECK(st.message == LGN_MSG_NONE);
    puts("H10 Welcome: list hides disabled Guest/500, typed Guest/500/unknown names and uid 501 refused, wrong password bounded retry, typed name case-insensitive logon with the stored spelling shown, desktop crash ends the session with a notice PASS");

    /* Logon-screen power: fixed request, orderly path. A refusal returns to
     * Welcome with a notice; EBUSY (a storage flush in progress, nothing
     * changed) is retried every 250 ms for up to 5 s, as the desktop does
     * (acc-installshield5, 2026-10-29: startup-log EBUSY left the PC on). */
    power_result = -EPERM;
    CHECK(ui_event(LGN_OP_POWER_EVENT, LGN_EVENT_SHUTDOWN, 0, st.console + 1, &p) == -EAGAIN);
    CHECK(!ui_event(LGN_OP_POWER_EVENT, LGN_EVENT_SHUTDOWN, 0, st.console, &p) && !p.status);
    RUN_UNTIL(power_calls == 1, 300); /* bounded wait for a missing power frame */
    CHECK(power_last == LGN_EVENT_SHUTDOWN && !power_session_last);   /* the logon screen: no session */
    RUN_UNTIL(logon.mode == LGN_MODE_WELCOME, 100);
    CHECK(state().message == LGN_MSG_POWER_FAILED && power_calls == 1);
    power_result = -EBUSY;                   /* busy for the whole window: gives up with the notice */
    st = state();
    CHECK(!ui_event(LGN_OP_POWER_EVENT, LGN_EVENT_SHUTDOWN, 0, st.console, &p) && !p.status);
    RUN_UNTIL(logon.mode == LGN_MODE_WELCOME, 1300);
    CHECK(power_calls >= 1 + 20 && power_calls <= 1 + 22 && state().message == LGN_MSG_POWER_FAILED);
    unsigned before = power_calls;
    st = state();                            /* busy twice, then the restart goes through */
    CHECK(!ui_event(LGN_OP_POWER_EVENT, LGN_EVENT_RESTART, 0, st.console, &p) && !p.status);
    RUN_UNTIL(power_calls == before + 2, 400);
    CHECK(logon.mode == LGN_MODE_POWER);
    power_result = 0;
    RUN_UNTIL(power_calls == before + 3, 100);
    for (unsigned i = 0; i < 100; i++) world();
    CHECK(power_calls == before + 3 && power_last == LGN_EVENT_RESTART && logon.mode == LGN_MODE_POWER);
    puts("H10 logon-screen power: Shut Down/Restart through LOGON's orderly call, refused call returns to Welcome with a notice, EBUSY retried for 5 s, stale console refused PASS");
}

static void scenario_power_terminal(int progress, unsigned action)
{
    boot(0); welcome();
    struct lgn_state st=state();
    struct lgn_progress p;
    power_result=-EBUSY; power_progress=progress;
    CHECK(!ui_event(LGN_OP_POWER_EVENT,action,0,st.console,&p) && !p.status);
    RUN_UNTIL(power_calls==1,300);
    for (unsigned j=0;j<1300;j++) world();
    st=state();
    CHECK(power_calls==1 && st.mode==LGN_MODE_POWER && st.error==-EBUSY);
    CHECK(st.flags&(progress==CIUKI_POWER_STOPPED ? LGN_STATE_POWER_STOPPED : LGN_STATE_POWER_UNCERTAIN));
    st=ui_state(LGN_CMD_ACKNOWLEDGE,0,0,NULL);
    CHECK(st.error==-EBUSY && st.mode==LGN_MODE_POWER);
    CHECK(ui_event(LGN_OP_POWER_EVENT,action,0,st.console,&p)==-EBUSY);
    p=authenticate(2,0,"Alice","password");
    CHECK(p.disposition==LGN_FAILED && !logon.session.phase);
    puts("H10 terminal power: QUERY progress retained, no retry or logon after irreversible progress PASS");
}

/* fx-hlautorun (beta-img13 trial): the logon screen's Shut Down ended with
 * "Shutdown could not complete (error 16)" and no name for the device.
 * QUERY's component bits (8-23) reach UI_STATE: the terminal case keeps
 * them; a refusal notice carries them until it is acknowledged. */
static void scenario_power_refused(void)
{
    const uint32_t disk_ata1=CIUKI_POWER_COMPONENT_DISK<<CIUKI_POWER_REFUSED_SHIFT|1u<<CIUKI_POWER_INSTANCE_SHIFT;
    CHECK(LGN_STATE_REFUSED_MASK==(CIUKI_POWER_REFUSED_MASK|CIUKI_POWER_INSTANCE_MASK));
    CHECK(LGN_STATE_REFUSED_SHIFT==CIUKI_POWER_REFUSED_SHIFT && LGN_STATE_INSTANCE_SHIFT==CIUKI_POWER_INSTANCE_SHIFT);
    boot(0); welcome();
    struct lgn_state st=state();
    struct lgn_progress p;
    power_result=-EIO; power_progress=(int)(CIUKI_POWER_COMPONENT_PROVIDER<<CIUKI_POWER_REFUSED_SHIFT);
    CHECK(!ui_event(LGN_OP_POWER_EVENT,LGN_EVENT_SHUTDOWN,0,st.console,&p) && !p.status);
    RUN_UNTIL(power_calls==1,300);
    RUN_UNTIL(logon.mode==LGN_MODE_WELCOME,100);
    st=state();
    CHECK(st.message==LGN_MSG_POWER_FAILED && st.error==-EIO);
    CHECK((st.flags&LGN_STATE_REFUSED_MASK)==CIUKI_POWER_COMPONENT_PROVIDER<<CIUKI_POWER_REFUSED_SHIFT);
    st=ui_state(LGN_CMD_ACKNOWLEDGE,0,0,NULL);
    CHECK(st.message==LGN_MSG_NONE && !(st.flags&LGN_STATE_REFUSED_MASK));
    /* The trial: EBUSY after the irreversible stage, ata1 refused. */
    power_result=-EBUSY; power_progress=(int)(CIUKI_POWER_UNCERTAIN|disk_ata1);
    CHECK(!ui_event(LGN_OP_POWER_EVENT,LGN_EVENT_SHUTDOWN,0,st.console,&p) && !p.status);
    RUN_UNTIL(power_calls==2,300);
    for (unsigned j=0;j<200;j++) world();
    st=state();
    CHECK(power_calls==2 && st.mode==LGN_MODE_POWER && st.error==-EBUSY && (st.flags&LGN_STATE_POWER_UNCERTAIN));
    CHECK((st.flags&LGN_STATE_REFUSED_MASK)==disk_ata1);
    st=ui_state(LGN_CMD_ACKNOWLEDGE,0,0,NULL);
    CHECK((st.flags&LGN_STATE_REFUSED_MASK)==disk_ata1);   /* terminal: kept for the screen */
    puts("H10 power refusal component: QUERY bits reach UI_STATE, notice cleared on acknowledge, terminal case keeps ata1 PASS");
}

static void scenario_setup(void)
{
    boot(0);
    welcome();
    CHECK(logon.autologon_done && !logon.session.phase);
    char names[ACCT_MAX][32];
    CHECK(ui_list(names) == 1 && !strcmp(names[0], "Alice"));
    struct lgn_progress p = authenticate(2, 0, "Alice", "password");
    CHECK(p.disposition == LGN_AUTHENTICATED);
    active();
    uint32_t session = logon.session.id, desktop = logon.session.launch[0].pid;
    CHECK(!logon.session.blank && desk_event(LGN_NOTICE_QUERY).flags == 0);
    /* Start > Lock: SESSION_LOCK from the session desktop. */
    CHECK(!desk_lock(&p) && !p.status && gate_trusted());
    RUN_UNTIL(!logon.enter_reason, 100);   /* an EBUSY entry completes after PID 1's neutral frame */
    CHECK(logon.mode==LGN_MODE_LOCKED);
    CHECK(!desk_lock(&p) && !p.status);                     /* coalesced */
    struct lgn_state st = state();
    CHECK(st.mode == LGN_MODE_LOCKED && st.owner_uid == 1000 && !strcmp(st.owner_name, "Alice"));
    CHECK(ui_event(LGN_OP_LOCK_EVENT, LGN_EVENT_MENU_RETURN, st.session, st.console, &p) == -EACCES);
    CHECK(gate_trusted());
    st = attention(); CHECK(st.mode == LGN_MODE_LOCKED);  /* attention never lowers a lock */
    p = authenticate(3, 1000, NULL, "wrongpassword");
    CHECK(p.disposition == LGN_FAILED && p.status == -EACCES && gate_trusted() && logon.mode == LGN_MODE_LOCKED);
    g_ticks += 1000;
    p = authenticate(3, 1000, NULL, "");
    CHECK(p.disposition == LGN_FAILED && gate_trusted());
    g_ticks += 1000;
    p = authenticate(3, 1000, NULL, "password");
    CHECK(p.disposition == LGN_AUTHENTICATED && !p.status && !gate_trusted() && logon.mode == LGN_MODE_HIDDEN);
    CHECK(logon.session.id == session && logon.session.launch[0].pid == desktop && grants_display_pid() == desktop);
    puts("H10 lock: Start > Lock conceals, duplicate coalesced, menu return and attention cannot lower it, wrong and empty passwords stay locked, owner password restores the same session and desktop PASS");

    /* LOGON_UI dies: the session locks (A2-3); the new UI shows it. */
    lgn_client_close(&ui_logon); lgn_client_close(&ui_auth);
    stop_collect(ui_p);
    RUN_UNTIL(logon.mode == LGN_MODE_LOCKED && !logon.enter_reason, 400);
    CHECK(gate_trusted());
    ui_start();
    st = state(); CHECK(st.mode == LGN_MODE_LOCKED && st.message == LGN_MSG_SERVICE_RESTART);
    p = authenticate(3, 1000, NULL, "password");
    CHECK(p.disposition == LGN_AUTHENTICATED && logon.mode == LGN_MODE_HIDDEN && !gate_trusted());
    puts("H10 LOGON_UI restart: concealed and locked, fresh owner authentication restores the session PASS");

    /* Security menu Shut Down: the desktop's save/veto, then LOGON powers off. */
    st = attention();
    st = ui_state(LGN_CMD_SHUTDOWN, st.session, st.console, NULL);
    CHECK(st.mode == LGN_MODE_HIDDEN && desk_event(LGN_NOTICE_QUERY).action == LGN_ACT_SHUTDOWN);
    /* A veto keeps the same session and identity: nothing happens. */
    for (unsigned i = 0; i < 100; i++) world();
    CHECK(logon.session.phase == LGN_ACTIVE && logon.session.id == session && desktop_credential()->uid == 1000);
    CHECK(desk_event(LGN_NOTICE_SHUTDOWN).action == LGN_ACT_NONE);
    power_result = 0;
    desktop_exit();
    RUN_UNTIL(power_calls == 1, 4000);
    CHECK(power_last == LGN_EVENT_SHUTDOWN && logon.mode == LGN_MODE_POWER && !logon.session.phase);
    CHECK(power_session_last == session);   /* fx-reboot-busy: the ended session's user is the kernel's check */
    puts("H10 shutdown: security menu Shut Down handed to the desktop, veto keeps the session, after its notice the session is collected and LOGON powers off PASS");
}

static void scenario_safe(void)
{
    boot_flags_value = CIUKI_BOOT_SAFE_MODE; g_boot.flags |= CBI_F_SAFE_MODE;
    boot(0);
    welcome();
    CHECK(logon.safe && (state().flags & LGN_STATE_SAFE));
    char names[ACCT_MAX][32]; unsigned n = ui_list(names); int admin = 0;
    for (unsigned i = 0; i < n; i++) admin |= !strcmp(names[i], "CiukiAdministrator");
    CHECK(n == 2 && admin);
    struct lgn_progress p = authenticate(2, 0, "CiukiAdministrator", "wrongpassword");
    CHECK(p.disposition == LGN_FAILED && !logon.session.phase);
    g_ticks += 1000;
    p = authenticate(2, 0, "CiukiAdministrator", "password");
    CHECK(p.disposition == LGN_AUTHENTICATED);
    active();
    const struct ciuki_credential *c = desktop_credential();
    CHECK(c->uid == 500 && c->flags == (CIUKI_CRED_INTERACTIVE | CIUKI_CRED_SAFE_RECOVERY) && c->group_count == 2);
    CHECK(desk_event(LGN_NOTICE_QUERY).flags == LGN_EVENT_RECOVERY);
    puts("H10 Safe Mode: no automatic logon, disabled CiukiAdministrator listed and logged on with its password as SAFE_RECOVERY PASS");
}

static void scenario_ready_boot_safe(void)
{
    /* A ready image in Safe Mode never logs on automatically. */
    boot_flags_value = CIUKI_BOOT_SAFE_MODE; g_boot.flags |= CBI_F_SAFE_MODE;
    boot(1);
    welcome();
    for (unsigned i = 0; i < 200; i++) world();
    CHECK(!logon.session.phase && logon.autologon_done);
    char names[ACCT_MAX][32]; CHECK(ui_list(names) == 1 && !strcmp(names[0], "CiukiUser")); /* unset 500 hidden */
    uint8_t challenge[64]; CHECK(ui_begin(2, 0, "CiukiAdministrator", 0, 0, challenge) == -EACCES);
    puts("H10 Safe Mode ready image: no autologon, unset CiukiAdministrator stays hidden and refused PASS");
}

/* fx-safefirst (QEMU acc-safe-restart-shutdown, image 080f5cac): a Safe
 * Mode first boot whose provisioning keeps being refused transiently (the
 * entropy pool, a lost OWNER reply) for longer than LGN_UNAVAILABLE_MS.
 * ACCOUNT answers EAGAIN ("starting") while it retries, never EIO; LOGON
 * keeps the starting screen with the accounts-being-prepared text instead of
 * the dead "Logon is not available" screen, and shows Welcome once the
 * first boot commits. Before the fix ACCOUNT answered EIO and LOGON showed
 * "unavailable" after 30 s. */
static void scenario_safe_first_boot(void)
{
    boot_flags_value = CIUKI_BOOT_SAFE_MODE; g_boot.flags |= CBI_F_SAFE_MODE;
    entropy_busy = 1;
    boot(0);
    uint64_t start = g_ticks; int replies = 0, unavailable = 0;
    while (g_ticks - start < LGN_UNAVAILABLE_MS + 15000u) {
        world();
        unavailable |= logon.mode == LGN_MODE_UNAVAILABLE;
        replies |= logon.preparing_at != 0;
    }
    CHECK(!acct_srv.opened && acct_srv.firstboot_pending && acct_server_closed_status(&acct_srv) == -EAGAIN);
    CHECK(replies && !unavailable && logon.mode == LGN_MODE_STARTING && logon.error == -EAGAIN);
    struct lgn_state st = state();
    CHECK(st.mode == LGN_MODE_STARTING && st.error == -EAGAIN);
    /* The provisioning step now succeeds: Welcome with the recovery account. */
    entropy_busy = 0;
    welcome();
    CHECK(acct_srv.opened && logon.safe && !logon.preparing_at && !logon.error);
    char names[ACCT_MAX][32]; unsigned n = ui_list(names); int admin = 0;
    for (unsigned i = 0; i < n; i++) admin |= !strcmp(names[i], "CiukiAdministrator");
    CHECK(n == 2 && admin);
    /* A definitive refusal still reaches the unavailable screen. */
    acct_srv.opened = 0; acct_srv.last_open_error = -EIO; acct_srv.next_open = UINT64_MAX;
    CHECK(acct_server_closed_status(&acct_srv) == -EIO);
    logon.accounts_ready = 0; logon.autologon_done = 0; logon.next_list = 0; logon.mode = LGN_MODE_STARTING;
    RUN_UNTIL(logon.mode == LGN_MODE_UNAVAILABLE, 20000);
    CHECK(logon.error == -EIO && !logon.preparing_at);
    puts("H10 Safe Mode first boot: ACCOUNT answers EAGAIN while provisioning retries, LOGON stays starting (accounts being prepared) past 30 s, Welcome after the commit, EIO still unavailable PASS");
}

/* fx-bc-st2: while System Recovery is pending the logon gate waits: no
 * automatic logon this boot, a logon is refused with the recovery notice;
 * once the account service has finished the import a logon proceeds. */
static void scenario_recovery(void)
{
    recovery_pending = 1;
    boot(1);
    welcome();
    for (unsigned i = 0; i < 200; i++) world();
    CHECK(!logon.session.phase && logon.autologon_done && logon.message == LGN_MSG_RECOVERY);
    CHECK(state().message == LGN_MSG_RECOVERY);   /* the Welcome screen shows the notice */
    uint8_t challenge[64]; CHECK(ui_begin(2, 0, "CiukiUser", 0, 0, challenge) == -EBUSY);
    CHECK(!logon.session.phase);
    recovery_pending = 0;
    struct lgn_progress p = authenticate(2, 0, "CiukiUser", "");
    CHECK(p.disposition == LGN_AUTHENTICATED);
    active();
    CHECK(desktop_credential()->uid == 1000);
    puts("H10 System Recovery pending: automatic logon withheld, logon refused with the recovery notice, logon after the import PASS");
}

static void scenario_safe_power(int ready, unsigned notice)
{
    boot_flags_value = CIUKI_BOOT_SAFE_MODE; g_boot.flags |= CBI_F_SAFE_MODE;
    boot(ready);
    welcome();
    CHECK(logon.safe && !logon.session.phase && !power_calls);
    struct lgn_progress p = authenticate(2, 0, ready ? "CiukiUser" : "CiukiAdministrator", ready ? "" : "password");
    CHECK(p.disposition == LGN_AUTHENTICATED);
    active();
    const struct ciuki_credential *c = desktop_credential();
    CHECK(c->uid == (ready ? 1000u : 500u) && c->group_count == 2 && c->groups[0] == 544 && c->groups[1] == 545);
    CHECK(c->flags == (CIUKI_CRED_INTERACTIVE | (ready ? 0 : CIUKI_CRED_SAFE_RECOVERY)));
    uint32_t session = logon.session.id;
    /* Until the desktop's save/veto phase sends its notice and exits,
     * neither Safe Mode identity may cause LOGON to call the power provider. */
    for (unsigned i = 0; i < 100; i++) world();
    CHECK(logon.session.phase == LGN_ACTIVE && logon.session.id == session && !power_calls);
    CHECK(desk_event(notice).action == LGN_ACT_NONE);
    CHECK(logon.session.end == (notice == LGN_NOTICE_RESTART ? LGN_END_RESTART : LGN_END_SHUTDOWN));
    for (unsigned i = 0; i < 100; i++) world();
    CHECK(!power_calls && logon.session.id == session);
    desktop_exit();
    RUN_UNTIL(power_calls == 1, 4000);
    CHECK(power_last == (notice == LGN_NOTICE_RESTART ? LGN_EVENT_RESTART : LGN_EVENT_SHUTDOWN));
    CHECK(power_session_last == session);
    CHECK(logon.mode == LGN_MODE_POWER && !logon.session.phase);
    for (unsigned i = 0; i < 100; i++) world();
    CHECK(power_calls == 1);
    printf("H10 Safe Mode power: uid=%u notice=%u session collected before the single orderly power request PASS\n",
           ready ? 1000u : 500u, notice);
}

/* fx-shutdownfix (T23 upd12f 9d1552db1, owner 2026-11-19 22:35): Shut Down
 * stayed on "Saving your settings" for ever. The hung run logged, after the
 * desktop's notice and exit, PID 1's "session drained" before LOGON's
 * "screen ending" (the good run at 22:40 has the opposite order), then
 * nothing. These cases drive the production end-session -> LOGON -> power
 * path through every order and stall that can keep an agreed end from
 * completing:
 *   order 0: LOGON sees the exit first (the good run);
 *   order 1: PID 1 drains before LOGON's next watch (the hung run's order);
 *   order 2: the desktop sends its notice and never exits (a w32srv flush
 *            that never returns, a desktop stuck in its exit);
 *   order 3: the desktop exits but a Win32 session object is never drained
 *            (the session stays CLOSING).
 * Log Off returns to Welcome; Shut Down and Restart make exactly one power
 * request for the ended session's user; Stand by locks and keeps the session.
 * Old code: orders 2 and 3 never reach the power request or Welcome. */
static const char *notice_name(unsigned notice)
{
    return notice==LGN_NOTICE_LOGOFF ? "Log Off" : notice==LGN_NOTICE_SHUTDOWN ? "Shut Down" :
           notice==LGN_NOTICE_RESTART ? "Restart" : "Stand by";
}
static void scenario_end_order(unsigned notice, unsigned order)
{
    boot(1);
    active();
    uint32_t session = logon.session.id, desktop = logon.session.launch[0].pid;
    struct lgn_state st;
    if (notice == LGN_NOTICE_STANDBY) {
        /* Stand by: the desktop's notice before the firmware call; a blank
         * owner keeps the saver's concealment only (no false lock). The
         * session, its desktop and the power provider are untouched. */
        CHECK(!desk_event(LGN_NOTICE_STANDBY).action);
        for (unsigned i = 0; i < 4000; i++) world();
        CHECK(logon.session.phase == LGN_ACTIVE && logon.session.id == session && !power_calls);
        CHECK(proc_find(desktop) && proc_find(desktop)->state == PROC_LIVE && !logon.session.notice_at);
        st = state(); CHECK(st.mode == LGN_MODE_HIDDEN);
        puts("H10 end order Stand by: notice keeps the session, no end deadline, no power request PASS");
        return;
    }
    st = attention();
    uint32_t command = notice == LGN_NOTICE_LOGOFF ? LGN_CMD_LOGOFF : notice == LGN_NOTICE_SHUTDOWN ? LGN_CMD_SHUTDOWN : LGN_CMD_RESTART;
    uint32_t action = notice == LGN_NOTICE_LOGOFF ? LGN_ACT_LOGOFF : notice == LGN_NOTICE_SHUTDOWN ? LGN_ACT_SHUTDOWN : LGN_ACT_RESTART;
    st = ui_state(command, st.session, st.console, NULL);
    CHECK(st.mode == LGN_MODE_HIDDEN && desk_event(LGN_NOTICE_QUERY).action == action);
    power_result = 0;
    CHECK(desk_event(notice).action == LGN_ACT_NONE);
    uint64_t noticed = g_ticks;
    if (order == 3) w32_retained = 1;
    if (order != 2) {
        struct process *d = proc_find(desktop); CHECK(d);
        lgn_client_close(&desk_logon); desk_bind.t = NULL;
        g_current = &controller;
        (void)proc_stop(d, 0, 0);          /* exit(0): security_role_stopping closes the session */
        if (order == 1) {
            /* PID 1 runs first: "session drained" before LOGON's watch. */
            for (unsigned i = 0; i < 8; i++) pid1();
            uint32_t state_value = 0;
            CHECK(!security_session_query(proc_supervisor(), session, &state_value) &&
                  state_value == CIUKI_SECURITY_SESSION_CLOSING);
            CHECK(logon.session.phase == LGN_ACTIVE);   /* LOGON has not looked yet */
        }
    } else {
        /* The desktop never exits: before the deadline nothing ends it. */
        while (g_ticks - noticed + 5 < LGN_END_NOTICE_MS) world();
        CHECK(logon.session.phase == LGN_ACTIVE && proc_find(desktop) && proc_find(desktop)->state == PROC_LIVE && !power_calls);
        lgn_client_close(&desk_logon); desk_bind.t = NULL;
    }
    if (notice == LGN_NOTICE_LOGOFF) {
        if (order == 3) {
            /* Log Off is no power request: LOGON shows "Logging off" until the
             * kernel lets the session go. fx-sessionr2: the Win32 object is
             * never released here; the kernel's end deadline (security.c
             * session_overdue: 20 s kill + 5 s hung) forces the end, as
             * Windows 98 ends programs that do not end. Old code: "Logging
             * off" for ever. */
            uint64_t closing_from = g_ticks;
            for (unsigned i = 0; i < 4000; i++) world();
            CHECK(logon.session.phase == LGN_ENDING && logon.mode == LGN_MODE_ENDING && !power_calls);
            RUN_UNTIL(!logon.session.phase && logon.mode == LGN_MODE_WELCOME, 12000);
            CHECK(w32_retained == 1 && g_ticks - closing_from >= 25000 && g_ticks - closing_from < 27000);
            w32_retained = 0;
        }
        RUN_UNTIL(!logon.session.phase && logon.mode == LGN_MODE_WELCOME, 12000);
        CHECK(!power_calls && gate_trusted());
    } else {
        RUN_UNTIL(power_calls == 1, 12000);
        CHECK(power_last == (notice == LGN_NOTICE_RESTART ? LGN_EVENT_RESTART : LGN_EVENT_SHUTDOWN));
        CHECK(power_session_last == session && logon.mode == LGN_MODE_POWER && !logon.session.phase);
        for (unsigned i = 0; i < 100; i++) world();
        CHECK(power_calls == 1);
        if (order == 3) {
            /* The kernel's power request ends what is left (power_end.c);
             * here the drain completes and the session is collected. */
            uint32_t closing = 0;
            CHECK(!security_session_query(proc_supervisor(), session, &closing) && closing == CIUKI_SECURITY_SESSION_CLOSING);
            w32_retained = 0;
            g_current = &controller;
            for (unsigned i = 0; i < 100 && !security_session_end(session, false, &closing) &&
                 closing != CIUKI_SECURITY_SESSION_DEAD; i++) pid1();
        }
    }
    uint32_t state_value = 0;
    int q = security_session_query(proc_supervisor(), session, &state_value);
    CHECK(q == -ESRCH || (!q && state_value == CIUKI_SECURITY_SESSION_DEAD));
    printf("H10 end order %s order=%u: notice -> desktop end -> LOGON -> %s in %llu ms PASS\n", notice_name(notice), order,
           notice == LGN_NOTICE_LOGOFF ? "Welcome" : "one power request", (unsigned long long)(g_ticks - noticed));
}
/* fx-shutdownfix: the T23 freeze itself. After the desktop's Shut Down
 * notice and exit the session is CLOSING with its console fence pending;
 * while a user present is still in flight the conceal answers EBUSY and
 * calls proc_notify, so every PID 1 pass re-arms the next. The kernel is not
 * preemptible: before this fix supervisor_main looped without a scheduling
 * point, the presenter never ran, and nothing else did either (LOGON, the
 * log writers, the periodic records). The production supervisor_step must
 * give the CPU away on every pass; the "other task" here retires the present
 * once it has run twice. Old loop body: zero scheduling points, the fence
 * never completes (CHECK below). */
static unsigned other_task_runs;
/* fx-sessionr3: Log Off of a session whose desktop is stuck inside a kernel
 * call that never unwinds. The kernel forces the end at 25 s with the
 * desktop as a contained leftover (security.c, secure_console.c); LOGON
 * returns to Welcome. Returns the stuck thread. */
static struct proc_thread *stuck_logoff(void)
{
    uint32_t session = logon.session.id;
    struct process *d = proc_find(logon.session.launch[0].pid); CHECK(d);
    struct proc_thread *t = thread_of(d);
    struct lgn_state st = attention();
    st = ui_state(LGN_CMD_LOGOFF, st.session, st.console, NULL);
    CHECK(st.mode == LGN_MODE_HIDDEN && desk_event(LGN_NOTICE_QUERY).action == LGN_ACT_LOGOFF);
    CHECK(desk_event(LGN_NOTICE_LOGOFF).action == LGN_ACT_NONE);
    lgn_client_close(&desk_logon); desk_bind.t = NULL;
    g_current = &controller;
    t->in_syscall = true; t->task->state = T_BLOCKED;
    (void)proc_stop(d, 0, 0);
    uint64_t from = g_ticks;
    RUN_UNTIL(!logon.session.phase && logon.mode == LGN_MODE_WELCOME, 12000);
    CHECK(g_ticks - from >= 25000 && d->state == PROC_STOPPING && gate_trusted());
    uint32_t state_value = 0;
    CHECK(!security_session_query(proc_supervisor(), session, &state_value) && state_value == CIUKI_SECURITY_SESSION_DEAD);
    return t;
}
static void scenario_restart_required(void)
{
    boot(1);
    active();
    struct secure_console_stats cs;
    struct proc_thread *stuck[4];
    for (unsigned i = 0; i < 4; i++) {
        stuck[i] = stuck_logoff();
        secure_console_stats(&cs);
        CHECK(cs.leftover_sessions == i + 1 && cs.leftover_processes == i + 1 && cs.forced_ends == i + 1);
        CHECK(state().message == LGN_MSG_NONE);
        g_ticks += 1000;
        struct lgn_progress p = authenticate(2, 0, "CiukiUser", "");
        CHECK(p.disposition == LGN_AUTHENTICATED && !p.status);
        if (i < 3) {
            /* A next logon while leftovers exist: admitted below the limits
             * (one slot in reserve), with a working desktop. */
            active();
            CHECK(desktop_credential()->uid == 1000);
            continue;
        }
        /* Four DEAD sessions held by stuck calls fill the session table:
         * the kernel refuses with ENOSPC and LOGON shows "restart
         * required" on Welcome; no desktop is started. */
        welcome();
        struct lgn_state st = state();
        CHECK(st.message == LGN_MSG_RESTART_REQUIRED && !logon.session.phase && !(st.flags & LGN_STATE_SESSION));
        secure_console_stats(&cs); CHECK(cs.logon_refusals == 1);
    }
    puts("H10 fx-sessionr3 restart required: four Log Offs with a desktop stuck in a kernel call end by force at 25 s (contained leftovers counted), the next logons are admitted while leftovers exist, the fifth is refused with the restart-required message and no desktop PASS");
    /* The stuck calls unwind: PID 1 releases the entries, logons work again. */
    g_current = &controller;
    for (unsigned i = 0; i < 4; i++) { stuck[i]->in_syscall = false; task_kill(stuck[i]->task, 0); }
    proc_collect(); pid1();
    secure_console_stats(&cs); CHECK(!cs.leftover_sessions && cs.leftovers_released == 4);
    (void)ui_state(LGN_CMD_ACKNOWLEDGE, 0, 0, NULL);
    g_ticks += 1000;
    struct lgn_progress p = authenticate(2, 0, "CiukiUser", "");
    CHECK(p.disposition == LGN_AUTHENTICATED && !p.status);
    active();
    puts("H10 fx-sessionr3 restart required: once the stuck calls unwind the leftovers are released and the next logon starts a desktop PASS");
}
/* fx-sessionr3 C: ordinary kernel holders (a DOS identity being released,
 * a channel peer) keep an ended session's record for a moment. Six Log
 * Off/logon cycles with SYSTEM holding each old session's subject, released
 * a little later: LOGON retries the EBUSY of a full table within its create
 * window and the user never sees "restart required". Old code (the slot
 * reserve): ENOSPC and the restart message with three such records. */
static struct security_subject *slot_held[4];
static unsigned slot_count, slot_release_at;
static void slot_holder_step(void)
{
    if (slot_count == 4 && ++slot_release_at > 40) {
        security_subject_put(slot_held[0]);
        memmove(slot_held, slot_held + 1, 3 * sizeof(slot_held[0])); slot_count = 3; slot_release_at = 0;
    }
}
static void scenario_slot_holders(void)
{
    boot(1);
    active();
    struct secure_console_stats cs0, cs; secure_console_stats(&cs0);
    for (unsigned cycle = 0; cycle < 6; cycle++) {
        struct process *d = proc_find(logon.session.launch[0].pid); CHECK(d);
        CHECK(!security_subject_get(d->subject)); slot_held[slot_count++] = d->subject;
        struct lgn_state st = attention();
        st = ui_state(LGN_CMD_LOGOFF, st.session, st.console, NULL);
        CHECK(desk_event(LGN_NOTICE_QUERY).action == LGN_ACT_LOGOFF && desk_event(LGN_NOTICE_LOGOFF).action == LGN_ACT_NONE);
        desktop_exit();
        welcome();
        CHECK(state().message == LGN_MSG_NONE);
        g_ticks += 1000;
        struct lgn_progress p = authenticate(2, 0, "CiukiUser", "");
        CHECK(p.disposition == LGN_AUTHENTICATED && !p.status);
        slot_release_at = 0;
        unsigned n = 0;
        while (!(logon.session.phase == LGN_ACTIVE && logon.mode == LGN_MODE_HIDDEN)) {
            CHECK(++n < 4000 && logon.mode != LGN_MODE_WELCOME); world(); slot_holder_step();
        }
        readied[0] = readied[1] = 0; desk_connect();
        CHECK(state().message == LGN_MSG_NONE && desktop_credential()->uid == 1000);
    }
    secure_console_stats(&cs);
    CHECK(cs.logon_refusals == cs0.logon_refusals && cs.logon_delays > cs0.logon_delays && !cs.leftover_sessions);
    while (slot_count) security_subject_put(slot_held[--slot_count]);
    puts("H10 fx-sessionr3 slot holders: six Log Off/logon cycles while SYSTEM briefly holds the old subject; a full table is retried (EBUSY) and no restart-required message appears PASS");
}
static void other_task(void) { if (++other_task_runs >= 2) present_busy = false; }
static void scenario_pid1_fence(unsigned notice)
{
    boot(1);
    active();
    uint32_t session = logon.session.id, desktop = logon.session.launch[0].pid;
    struct lgn_state st = attention();
    st = ui_state(notice == LGN_NOTICE_RESTART ? LGN_CMD_RESTART : notice == LGN_NOTICE_LOGOFF ? LGN_CMD_LOGOFF : LGN_CMD_SHUTDOWN,
                  st.session, st.console, NULL);
    CHECK(desk_event(LGN_NOTICE_QUERY).action);
    power_result = 0;
    CHECK(desk_event(notice).action == LGN_ACT_NONE);
    present_busy = true;   /* a present is in flight when the desktop exits */
    struct process *d = proc_find(desktop); CHECK(d);
    lgn_client_close(&desk_logon); desk_bind.t = NULL;
    g_current = &controller;
    (void)proc_stop(d, 0, 0);
    struct security_session *ss = session_find(session); CHECK(ss);
    CHECK(ss->state == CIUKI_SECURITY_SESSION_CLOSING && ss->fence_pending);
    /* PID 1 alone (LOGON cannot run while PID 1 holds the CPU). */
    other_task_runs = 0;
    on_schedule = other_task;
    unsigned steps = 0, fenced = 0;
    for (; steps < 64 && session_find(session) && session_find(session)->fence_pending; steps++) {
        unsigned before = other_task_runs;
        supervisor_step();
        CHECK(other_task_runs > before);   /* every pass ends at a scheduling point */
    }
    on_schedule = 0;
    fenced = !session_find(session) || !session_find(session)->fence_pending;
    CHECK(fenced && !present_busy && steps <= 2 + 4 * 2);
    printf("H10 PID 1 fence: %s exit with a present in flight, %u PID 1 passes, %u scheduling points, fence complete PASS\n",
           notice_name(notice), steps, other_task_runs);
    if (notice == LGN_NOTICE_LOGOFF) {
        RUN_UNTIL(!logon.session.phase && logon.mode == LGN_MODE_WELCOME, 4000);
        CHECK(!power_calls);
    } else {
        RUN_UNTIL(power_calls == 1, 4000);
        CHECK(power_session_last == session && power_last == (notice == LGN_NOTICE_RESTART ? LGN_EVENT_RESTART : LGN_EVENT_SHUTDOWN));
    }
    printf("H10 PID 1 fence %s: LOGON collected the session and %s PASS\n", notice_name(notice),
           notice == LGN_NOTICE_LOGOFF ? "returned to Welcome" : "made the single power request");
}
static void scenario_power_frame(int acknowledge)
{
    boot(0); welcome();
    struct lgn_state st=state();
    int status=0;
    struct lgn_progress p;
    uint64_t start=g_ticks;
    CHECK(!ui_event(LGN_OP_POWER_EVENT,LGN_EVENT_RESTART,0,st.console,&p) && !p.status);
    CHECK(logon.mode==LGN_MODE_POWER && !power_calls);
    for (unsigned i=0;i<20;i++) world();
    CHECK(!power_calls);
    if (!acknowledge) {
        RUN_UNTIL(power_calls==1,300);
        CHECK(g_ticks-start>=1000 && g_ticks-start<1100);
        puts("H10 power frame timeout: missing UI releases the power request after one second PASS");
        return;
    }
    st=state(); CHECK(st.mode==LGN_MODE_POWER && (st.flags&LGN_STATE_RESTART));
    (void)ui_state(LGN_CMD_POWER_PRESENTED,0,st.console+1,&status);
    CHECK(status==-EAGAIN && !power_calls);
    (void)ui_state(LGN_CMD_POWER_PRESENTED,0,st.console,NULL);
    RUN_UNTIL(power_calls==1,20);
    CHECK(power_last==LGN_EVENT_RESTART);
    for (unsigned i=0;i<250;i++) world();
    CHECK(power_calls==1);
    (void)ui_state(LGN_CMD_POWER_PRESENTED,0,st.console,&status);
    CHECK(status==-EBUSY && power_calls==1);
    puts("H10 power frame: restart waits for the presented frame, wrong console rejected, one call after acknowledgement PASS");
}
static void scenario_readonly(void)
{
    readonly_cause="fat_copies; cluster=3; file=volume";
    boot(1); welcome();
    RUN_UNTIL(logon.accounts_ready && logon.own_generation,4000);
    CHECK(!logon.session.id && logon.autologon_done);
    struct lgn_state st=state();
    CHECK(st.message==LGN_MSG_RO_COPIES && st.error==-EROFS);
    st=ui_state(LGN_CMD_ACKNOWLEDGE,0,0,NULL);
    CHECK(st.message==LGN_MSG_RO_COPIES); /* persistent, including acknowledgements */
    uint8_t challenge[64];
    for (unsigned i=0;i<3;i++) {
        CHECK(ui_begin(2,1000,NULL,0,0,challenge)==-EROFS);
        for (unsigned j=0;j<60;j++) world();
        CHECK(!logon.session.phase && !logon.session.id && state().message==LGN_MSG_RO_COPIES);
    }
    readonly_cause=NULL;
    for (unsigned i=0;i<60;i++) world();
    CHECK(state().message==LGN_MSG_NONE);
    auto_ready=0;
    struct lgn_progress p=authenticate(2,1000,NULL,"");
    CHECK(p.disposition==LGN_AUTHENTICATED);
    RUN_UNTIL(logon.session.phase==LGN_POLL,4000);
    /* Storage becomes read-only while a service starts and reports failure. */
    readonly_cause="write_error; cluster=4; file=SERVICE.CRS"; w32_ready_status=-EROFS; auto_ready=1;
    RUN_UNTIL(logon.session.phase==LGN_ENDING || (!logon.session.phase && logon.message),4000);
    welcome(); CHECK(state().message==LGN_MSG_RO_IO && state().error==-EROFS);
    CHECK(strstr(volume_failure,"C: read-only cause=write_error"));
    for (unsigned i=0;i<200;i++) world();
    CHECK(!logon.session.phase && state().message==LGN_MSG_RO_IO);
    puts("H10 read-only C: persistent cause, autologon withheld, repeated logon refused before session creation, service failure collected with serial cause PASS");
}
/* fx-diskresize (owner lockout 2026-11-16): a read-only C: is never a dead
 * end. The cause is named, "Run ScanDisk now" repairs online with progress
 * and logon then proceeds; a failed repair offers "Restart and repair",
 * which schedules the boot ScanDisk and restarts through the power frame. */
static void scenario_readonly_repair(void)
{
    readonly_cause="unproved_tails; cluster=0; file=volume";
    boot(1); welcome();
    RUN_UNTIL(logon.accounts_ready && logon.own_generation,4000);
    struct lgn_state st=state();
    CHECK(st.message==LGN_MSG_RO_CHECK && st.error==-EROFS && (st.flags&LGN_STATE_SCANDISK) && !(st.flags&LGN_STATE_REPAIR));
    uint8_t challenge[64];
    CHECK(ui_begin(2,1000,NULL,0,0,challenge)==-EROFS);
    int status=0;
    (void)ui_state(LGN_CMD_SCANDISK_RESTART,0,0,&status); CHECK(status==-EBUSY && !scan_schedules); /* not offered yet */
    st=ui_state(LGN_CMD_SCANDISK,0,0,NULL);
    CHECK(scan_starts==1 && st.message==LGN_MSG_RO_SCANNING && !st.progress && !(st.flags&(LGN_STATE_SCANDISK|LGN_STATE_REPAIR)));
    scan_percent_value=42;
    for (unsigned i=0;i<60;i++) world();
    st=state(); CHECK(st.message==LGN_MSG_RO_SCANNING && st.progress==42 && scan_queries);
    CHECK(ui_begin(2,1000,NULL,0,0,challenge)==-EROFS && !logon.session.phase);
    /* The worker finished: C: is writable and logon proceeds. */
    scan_state_value=CIUKI_SCAN_READY; scan_percent_value=100; readonly_cause=NULL;
    for (unsigned i=0;i<60;i++) world();
    st=state(); CHECK(st.message==LGN_MSG_NONE && !st.progress && !(st.flags&(LGN_STATE_SCANDISK|LGN_STATE_REPAIR)));
    auto_ready=0;
    struct lgn_progress p=authenticate(2,1000,NULL,"");
    CHECK(p.disposition==LGN_AUTHENTICATED);
    RUN_UNTIL(logon.session.phase>=LGN_POLL,4000);
    puts("H10 read-only C: Run ScanDisk now repairs online with progress, logon then proceeds PASS");
}
static void scenario_readonly_restart_repair(void)
{
    readonly_cause="fat_copies; cluster=3; file=volume";
    boot(1); welcome();
    RUN_UNTIL(logon.accounts_ready && logon.own_generation,4000);
    struct lgn_state st=state();
    CHECK(st.message==LGN_MSG_RO_COPIES && (st.flags&LGN_STATE_SCANDISK));
    st=ui_state(LGN_CMD_SCANDISK,0,0,NULL);
    CHECK(scan_starts==1 && st.message==LGN_MSG_RO_SCANNING);
    /* The census cannot reconcile FAT copies: the online check fails. */
    scan_state_value=CIUKI_SCAN_FAILED;
    for (unsigned i=0;i<60;i++) world();
    st=state(); CHECK(st.message==LGN_MSG_RO_REPAIR && (st.flags&LGN_STATE_REPAIR) && !(st.flags&LGN_STATE_SCANDISK));
    int status=0;
    (void)ui_state(LGN_CMD_SCANDISK,0,0,&status); CHECK(status==-EBUSY && scan_starts==1);
    scan_schedule_error=-ENODEV;
    (void)ui_state(LGN_CMD_SCANDISK_RESTART,0,0,&status); CHECK(status==-ENODEV && scan_schedules==1 && !power_calls);
    CHECK(logon.mode==LGN_MODE_WELCOME);
    scan_schedule_error=0;
    st=ui_state(LGN_CMD_SCANDISK_RESTART,0,0,NULL);
    CHECK(scan_schedules==2 && st.mode==LGN_MODE_POWER && (st.flags&LGN_STATE_RESTART));
    (void)ui_state(LGN_CMD_POWER_PRESENTED,0,st.console,NULL);
    RUN_UNTIL(power_calls==1,300);
    CHECK(power_last==LGN_EVENT_RESTART && !power_session_last);
    puts("H10 read-only C: failed online repair offers Restart and repair: boot ScanDisk scheduled, then restart PASS");
}
static void scenario_readonly_unmounted(void)
{
    /* A start refused by the kernel (C: not mounted) and a fixed cause. */
    readonly_cause="mount_failed; cluster=0; file=volume";
    boot(1); welcome();
    RUN_UNTIL(logon.accounts_ready && logon.own_generation,4000);
    struct lgn_state st=state();
    CHECK(st.message==LGN_MSG_RO_REPAIR && (st.flags&LGN_STATE_REPAIR) && !scan_starts);
    readonly_cause="write_protected; cluster=0; file=volume";
    for (unsigned i=0;i<60;i++) world();
    st=state(); CHECK(st.message==LGN_MSG_RO_PROTECTED && !(st.flags&(LGN_STATE_SCANDISK|LGN_STATE_REPAIR)));
    readonly_cause="dirty; cluster=0; file=volume"; scan_start_error=-EBUSY;
    for (unsigned i=0;i<60;i++) world();
    st=ui_state(LGN_CMD_SCANDISK,0,0,NULL);
    CHECK(scan_starts==1 && st.message==LGN_MSG_RO_REPAIR && (st.flags&LGN_STATE_REPAIR));
    puts("H10 read-only C: unmounted C: offers Restart and repair, fixed causes offer nothing, a refused start offers the boot repair PASS");
}
static void scenario_restart(void)
{
    boot(1);
    /* A desktop that reports failure: trusted error, no session. */
    ready_status = -EIO;
    RUN_UNTIL(logon.session.phase == LGN_ENDING || (logon.session.phase == LGN_NONE && logon.message), 4000);
    welcome();
    CHECK(state().message == LGN_MSG_START_FAILED);
    ready_status = 0;
    struct lgn_progress p = authenticate(2, 1000, NULL, "");
    CHECK(p.disposition == LGN_AUTHENTICATED);
    active();
    uint32_t session = logon.session.id;
    puts("H10 start failure: negative desktop readiness ends the session, Welcome shows the notice, logon afterwards PASS");

    /* LOGON restarts: the kernel conceals and raises authentication; the new
     * instance adopts the locked session. A blank owner cannot unlock with an
     * empty password; only a confirmed end of the session is offered. */
    lgn_client_close(&desk_logon);
    stop_collect(logon_p);
    CHECK(gate_trusted());
    memset(&logon, 0, sizeof(logon));
    logon_start();
    RUN_UNTIL(logon.session.phase == LGN_ACTIVE && logon.mode == LGN_MODE_LOCKED && logon.accounts_ready && logon.own_generation &&
              logon.session.console_valid && !logon.enter_reason, 4000);
    CHECK(logon.session.adopted && logon.session.id == session && logon.session.uid == 1000);
    struct lgn_state st = state();
    CHECK(st.mode == LGN_MODE_LOCKED && st.message == LGN_MSG_SERVICE_RESTART && !strcmp(st.owner_name, "CiukiUser"));
    p = authenticate(3, 1000, NULL, "");
    CHECK(p.disposition == LGN_FAILED && p.status == -EPERM && gate_trusted());
    st = state(); CHECK(st.message == LGN_MSG_NO_EMPTY_UNLOCK && (st.flags & LGN_STATE_BLANK));
    int status = 0;
    (void)ui_state(LGN_CMD_LOGOFF, st.session, st.console, &status); CHECK(status == -EBUSY);
    st = ui_state(LGN_CMD_FORCE_LOGOFF, st.session, st.console, NULL);
    CHECK(st.mode == LGN_MODE_ENDING);
    welcome();
    CHECK(state().message == LGN_MSG_NO_EMPTY_UNLOCK || state().message == LGN_MSG_NONE);
    puts("H10 LOGON restart: session adopted locked, empty-password unlock refused for the blank owner, confirmed end of session returns to Welcome PASS");
}

static int domain_bind_released,domain_fence;static unsigned domain_bind_calls;
bool network_logon_ready(uint32_t session) {CHECK(session);return !domain_fence;}
static int domain_bind_fixture(void *ctx,uint32_t uid,uint32_t session,uint64_t attempt)
{
    CHECK(ctx==&logon_bind && uid==1000 && session==logon.session.id && attempt);
    struct ciuki_credential c;CHECK(!security_session_credential(session,&c) && c.uid==uid);
    CHECK(!logon.session.launch[0].state && !logon.session.launch[1].state);domain_bind_calls++;
    return domain_bind_released ? 0 : -EAGAIN;
}
static void scenario_network_logon(void)
{
    logon_sys.network_bind=domain_bind_fixture;domain_fence=1;
    boot(1);RUN_UNTIL(logon.session.phase==LGN_NETWORK && domain_bind_calls>2,4000);
    struct lgn_state st=state();CHECK(st.mode==LGN_MODE_LOADING && gate_trusted());
    CHECK(!logon.session.launch[0].state && !logon.session.launch[1].state);
    domain_bind_released=1;
    RUN_UNTIL(logon.session.phase==LGN_POLL && logon.session.launch[0].state==2,4000);
    for(unsigned i=0;i<100;i++)world();
    CHECK(logon.session.phase==LGN_POLL && gate_trusted());
    domain_fence=0;active();CHECK(desktop_credential()->uid==1000);
    CHECK(desk_event(LGN_NOTICE_LOGOFF).action==LGN_ACT_NONE);desktop_exit();welcome();
    puts("H10 domain logon: ACCOUNT attempt bound to actual uid/session off coordinator, UI answers while pending, synchronous script fence waits without failing launch, user activation and logoff PASS");
}

/* --- sec-user-04 block: H12 scenarios (test_account_controls.py builds this
 * harness with -DCIUKI_H12_ACCOUNTS and the Control Panel's client). --- */
#ifdef CIUKI_H12_ACCOUNTS
#include "users.h"
#include "account_controls_test.inc"
#else
static int h12_scenario(const char *name) { (void)name; return 0; }
#endif
/* --- end sec-user-04 block --- */
int main(int argc, char **argv)
{
    setvbuf(stdout, 0, _IONBF, 0);
    CHECK(argc >= 2);
    verbose = argc > 2;
    ram = calloc(HOST_PAGES, PAGE_SIZE); CHECK(ram);
    controller.state = T_RUNNING; g_current = &controller;
    proc_init();
    desktop_resource.state = RS_ACTIVE;
    secure_test_native(false, 9);
    fake_init(&fake);
#ifdef CIUKI_RUNTIME_UI
    if (!strcmp(argv[1], "welcome-tile")) scenario_welcome_tile();
    else if (!strcmp(argv[1], "async-poll")) scenario_async_poll();   /* fx-logonframe */
    else if (!strcmp(argv[1], "async-backpressure")) scenario_async_backpressure();   /* fx-logonframe round 2 */
    else if (!strcmp(argv[1], "attention-restore")) scenario_attention_restore();
    else
#endif
    if (!strcmp(argv[1], "network-logon")) scenario_network_logon();
    else if (!strcmp(argv[1], "network-safe")) {logon_sys.network_bind=domain_bind_fixture;scenario_safe();CHECK(!domain_bind_calls);}
    else if (!strcmp(argv[1], "ready")) scenario_ready();
    else if (!strcmp(argv[1], "setup")) scenario_setup();
    else if (!strcmp(argv[1], "power-stopped-off")) scenario_power_terminal(CIUKI_POWER_STOPPED, LGN_EVENT_SHUTDOWN);
    else if (!strcmp(argv[1], "power-stopped-restart")) scenario_power_terminal(CIUKI_POWER_STOPPED, LGN_EVENT_RESTART);
    else if (!strcmp(argv[1], "power-uncertain-off")) scenario_power_terminal(CIUKI_POWER_UNCERTAIN, LGN_EVENT_SHUTDOWN);
    else if (!strcmp(argv[1], "power-uncertain-restart")) scenario_power_terminal(CIUKI_POWER_UNCERTAIN, LGN_EVENT_RESTART);
    else if (!strcmp(argv[1], "power-both-off")) scenario_power_terminal(CIUKI_POWER_STOPPED|CIUKI_POWER_UNCERTAIN, LGN_EVENT_SHUTDOWN);
    else if (!strcmp(argv[1], "power-both-restart")) scenario_power_terminal(CIUKI_POWER_STOPPED|CIUKI_POWER_UNCERTAIN, LGN_EVENT_RESTART);
    else if (!strcmp(argv[1], "power-query-failed-off")) scenario_power_terminal(-EIO, LGN_EVENT_SHUTDOWN);
    else if (!strcmp(argv[1], "power-query-failed-restart")) scenario_power_terminal(-EIO, LGN_EVENT_RESTART);
    else if (!strcmp(argv[1], "power-refused")) scenario_power_refused();
    else if (!strcmp(argv[1], "pid1-fence-shutdown")) scenario_pid1_fence(LGN_NOTICE_SHUTDOWN);   /* fx-shutdownfix */
    else if (!strcmp(argv[1], "pid1-fence-restart")) scenario_pid1_fence(LGN_NOTICE_RESTART);
    else if (!strcmp(argv[1], "pid1-fence-logoff")) scenario_pid1_fence(LGN_NOTICE_LOGOFF);
    else if (!strncmp(argv[1], "end-order-", 10)) {   /* fx-shutdownfix: end-order-<logoff|shutdown|restart|standby>-<0..3> */
        const char *n = argv[1] + 10, *dash = strrchr(n, '-');
        CHECK(dash && dash[1] >= '0' && dash[1] <= '3' && !dash[2]);
        size_t len = (size_t)(dash - n);
        unsigned notice = !strncmp(n, "logoff", len) && len == 6 ? LGN_NOTICE_LOGOFF :
                          !strncmp(n, "shutdown", len) && len == 8 ? LGN_NOTICE_SHUTDOWN :
                          !strncmp(n, "restart", len) && len == 7 ? LGN_NOTICE_RESTART :
                          !strncmp(n, "standby", len) && len == 7 ? LGN_NOTICE_STANDBY : 0;
        CHECK(notice);
        scenario_end_order(notice, (unsigned)(dash[1] - '0'));
    }
    else if (!strcmp(argv[1], "power-frame")) scenario_power_frame(1);
    else if (!strcmp(argv[1], "power-frame-timeout")) scenario_power_frame(0);
    else if (!strcmp(argv[1], "safe")) scenario_safe();
    else if (!strcmp(argv[1], "ready-safe")) scenario_ready_boot_safe();
    else if (!strcmp(argv[1], "safe-first-boot")) scenario_safe_first_boot();   /* fx-safefirst */
    else if (!strcmp(argv[1], "recovery")) scenario_recovery();   /* fx-bc-st2 */
    else if (!strcmp(argv[1], "safe-ready-restart")) scenario_safe_power(1, LGN_NOTICE_RESTART);
    else if (!strcmp(argv[1], "safe-ready-shutdown")) scenario_safe_power(1, LGN_NOTICE_SHUTDOWN);
    else if (!strcmp(argv[1], "safe-recovery-restart")) scenario_safe_power(0, LGN_NOTICE_RESTART);
    else if (!strcmp(argv[1], "safe-recovery-shutdown")) scenario_safe_power(0, LGN_NOTICE_SHUTDOWN);
    else if (!strcmp(argv[1], "restart")) scenario_restart();
    else if (!strcmp(argv[1], "restart-required")) scenario_restart_required();   /* fx-sessionr3 */
    else if (!strcmp(argv[1], "slot-holders")) scenario_slot_holders();   /* fx-sessionr3 C */
    else if (!strcmp(argv[1], "readonly")) scenario_readonly();
    else if (!strcmp(argv[1], "readonly-repair")) scenario_readonly_repair();   /* fx-diskresize */
    else if (!strcmp(argv[1], "readonly-restart-repair")) scenario_readonly_restart_repair();
    else if (!strcmp(argv[1], "readonly-unmounted")) scenario_readonly_unmounted();
    else if (h12_scenario(argv[1])) {}   /* sec-user-04 */
    else CHECK(false);
    /* Teardown: every session, service and link is released. */
    lgn_client_close(&ui_logon); lgn_client_close(&ui_auth); lgn_client_close(&desk_logon);
    if (logon.session.id && logon.session.phase) {
        uint32_t state_value;
        g_current = &controller;
        (void)security_session_end(logon.session.id, true, &state_value);
        for (unsigned i = 0; i < 100 && security_session_end(logon.session.id, false, &state_value) == 0 &&
             state_value != CIUKI_SECURITY_SESSION_DEAD; i++) pid1();
    }
    lgn_close(&logon);
    acct_server_close(&acct_srv);
    stop_collect(ui_p); stop_collect(logon_p); stop_collect(account_p);
    pid1();
    CHECK(!desktop_objects.channels && !desktop_objects.messages && !desktop_objects.grants);
    CHECK(!consoles && logon_logs);
    fake_destroy(&fake);
    printf("H10 logon service %s: PASS checks=%u\n", argv[1], checks);
    return 0;
}
