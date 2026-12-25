/* SPDX-License-Identifier: MIT
 * Sealed SYSTEM LOGON coordinator (/System/Services/logon), sec-user-03.
 *
 * PID 1 starts it with the kernel LOGON role (sec-k01). It owns the trusted
 * gate: the boot secure console, the frozen AUTH relay to ACCOUNT through
 * apps/accounts/logon.c, session creation and launch (SESSION_CREATE,
 * SESSION_LAUNCH w32srv then desktop, LAUNCH_POLL), lock/unlock
 * (SECURE_ENTER/SECURE_LEAVE), secure attention, Log Off collection
 * (SESSION_END) and the logon screen's fixed power requests. It is a single
 * nonblocking event loop: no call waits for a client, ACCOUNT's AUTH_OUTCOME
 * is accepted while an AUTH request of its own is outstanding, and every
 * kernel call it makes is nonblocking (call 101) except the final power call.
 *
 * Not an SDK ABI. The system seam lets the host harness drive the production
 * loop over the kernel host harness (tests/host/security/logon_service_test.c).
 */
#ifndef CIUKI_LOGON_H
#define CIUKI_LOGON_H
#include "logon_proto.h"
#include "../accounts/accounts.h"
#include <ciuki/abi.h>

#define LGN_LINKS 16u
#define LGN_BODY_MAX ACCT_AUTH_BODY_BYTES /* AUTH relay, including full UTF-8 secrets */
#define LGN_REPLY_MAX (16u + 144u * 18u) /* largest AUTH reply: LIST */
#define LGN_QUEUE 4u
#define LGN_POLL_MS 20u
#define LGN_COLLECT_MS 50u
#define LGN_LIST_RETRY_MS 250u
#define LGN_POWER_RETRY_MS 250u          /* EBUSY power request: retry interval, as the desktop */
#define LGN_POWER_RETRY_TOTAL_MS 5000u   /* and its total window */
#define LGN_UNAVAILABLE_MS 30000u
/* fx-shutdownfix: an agreed end of session always completes. The desktop
 * sends its LOGOFF/SHUTDOWN/RESTART notice only after every program agreed
 * (the query/veto is over); it then waits at most 10 s for its w32srv's
 * registry flush and exits (desktop/logon_session.c W32_EXIT_MS). Windows
 * ends an application that has not finished WaitToKillAppTimeout (default
 * 20000 ms) after WM_ENDSESSION: LOGON ends a session whose desktop is still
 * running that long after its notice (SESSION_END stops its processes). A
 * session still closing LGN_END_POWER_MS after that end began no longer
 * holds an agreed Shut Down or Restart: the kernel's power request ends
 * what is left of it (proc/power_end.c end_sessions/drain_sessions) before
 * its storage flush and soft-off, as Windows 98 completes Shut Down. */
#define LGN_END_NOTICE_MS 20000u
#define LGN_END_POWER_MS 10000u
/* fx-safefirst: ACCOUNT answers EAGAIN while its first-boot provisioning is
 * still in progress (apps/accounts/server.c acct_server_closed_status): the
 * screen stays "starting" and says the accounts are being prepared. Its
 * single service loop is busy for one bounded first-boot step at a time
 * (an OWNER work request may take up to 60 s, owner_kernel.c), so silence
 * this long after an EAGAIN answer is not unavailability; after it, the
 * ordinary LGN_UNAVAILABLE_MS rule applies again. */
#define LGN_PREPARING_SILENCE_MS 120000u
#define LGN_CREATE_BUSY_MS 10000u
#define LGN_SUBMIT_MS 30000u

/* System seam. security() places in/out like the account service's seam
 * (spawn_address/output_address); SESSION_CREATE passes credential[64]
 * followed by profile[112] as in (credential_address/profile_address). */
struct lgn_sys {
    void *ctx;
    int (*security)(void *, struct ciuki_security_args *, const void *in, uint32_t in_bytes, void *out, uint32_t out_bytes);
    int (*send)(void *, int fd, const struct ciuki_message *);
    int (*recv)(void *, int fd, struct ciuki_message *);   /* nonblocking: 1, 0 end, -EAGAIN, -errno */
    int (*close)(void *, int fd);
    int (*wait)(void *, const int *fds, unsigned count, unsigned timeout_ms);
    uint64_t (*now_ms)(void *);
    int (*boot_flags)(void *, uint32_t *);
    /* LGN_EVENT_SHUTDOWN/RESTART: orderly path; session: the logged-off
     * session whose Restart/Shut Down this is (its user's shutdown right is
     * the kernel's check, fx-reboot-busy), 0 from the logon screen. */
    int (*power)(void *, unsigned action, uint32_t session);
    int (*pids)(void *, uint32_t *, unsigned capacity);    /* live pids */
    void (*log)(void *, const char *);
    /* sec-k08 (lead decision U4-3): call 73 EVENTS resume and critical
     * suspend counts (firmware power events); NULL: none known. */
    int (*resumes)(void *, uint32_t *count);
    int (*power_query)(void *);                           /* call 73 QUERY bits, or -errno */
    /* fx-bc-st2: 1 while System Recovery holds the system volume (its lease
     * or the first start's pending account/profile import, sr_logon_blocked);
     * NULL: never. A logon waits; an unlock of a running session does not. */
    int (*recovery_blocked)(void *);
    /* fx-bc-net7 round 3 (lead decision): the boot-time LMHOSTS #PRE
     * preload, run by this SYSTEM service as Windows 98 loads #PRE entries
     * at start (NBTSTAT -R semantics); 0 and *loaded, or -errno. NULL: none. */
    int (*netbios_preload)(void *, unsigned *loaded);
    /* Live copied inventory, no disk I/O: 1 and cause for read-only C:,
     * 0 writable, or -errno. NULL only for host fixtures without storage. */
    int (*volume_readonly)(void *, char *cause, unsigned bytes);
    /* fx-diskresize: C:'s live integrity check (call 99 SCAN_PROGRESS,
     * drive 2) with CIUKI_SCAN_QUERY or CIUKI_SCAN_START: 0 and the state,
     * percent and result, or -errno. NULL: no online repair is offered. */
    int (*scan)(void *, unsigned action, uint32_t *state, uint32_t *percent, int32_t *result);
    /* Schedule the thorough boot ScanDisk for the next start (call 99
     * RECOVERY_SET request bits, selective-startup classes kept): 0 or
     * -errno. NULL: "Restart and repair" is not offered. */
    int (*scan_schedule)(void *);
    /* Nonblocking bind/poll of ACCOUNT's authenticated network attempt. */
    int (*network_bind)(void *,uint32_t uid,uint32_t session,uint64_t attempt);
};

/* Accepted LOGON endpoint (service 5), one exchange at a time. */
struct lgn_link {
    int fd, occupied, retiring;
    unsigned refs;
    uint32_t serial, endpoint_generation, peer_role, peer_pid, peer_process_generation, session_id, service_generation;
    uint8_t header[64], body[LGN_BODY_MAX];
    uint32_t received, total, operation;
    uint64_t request_id, last_request, frame_generation, pending_since, attempt;
    int receiving, pending;
    uint32_t auth_action;   /* fx-secfix: BEGIN_AUTH's action of `attempt`, for its refusal record */
};
/* Queued LOGON -> ACCOUNT AUTH request. */
struct lgn_auth_request {
    uint32_t operation, bytes, purpose, link;
    uint32_t answered; /* fx-safefirst: set when ACCOUNT itself sent the status (not a transport failure) */
    uint64_t generation, attempt;
    uint8_t body[LGN_BODY_MAX];
};
enum lgn_purpose { LGN_PURPOSE_LIST = 1, LGN_PURPOSE_CHALLENGE, LGN_PURPOSE_VERIFY, LGN_PURPOSE_PLAN,
                   LGN_PURPOSE_SOURCE, LGN_PURPOSE_PROBE, LGN_PURPOSE_PASSWORD };
struct lgn_auth {
    int fd;
    unsigned refs;
    uint32_t serial, endpoint_generation, service_generation, peer_pid, peer_process_generation;
    uint64_t next_id;
    int busy, draining;
    struct lgn_auth_request active, queue[LGN_QUEUE];
    unsigned queued;
    uint64_t id, sent_at;
    uint8_t reply[LGN_REPLY_MAX];
    uint32_t got, total;
    int32_t status;
};

enum lgn_phase { LGN_NONE = 0, LGN_CREATE, LGN_NETWORK, LGN_LAUNCH_W32, LGN_LAUNCH_DESKTOP, LGN_POLL, LGN_ACTIVE, LGN_ENDING };
enum lgn_end { LGN_END_CRASH = 0, LGN_END_LOGOFF, LGN_END_SHUTDOWN, LGN_END_RESTART, LGN_END_FAILED, LGN_END_FORCED };
struct lgn_session {
    uint32_t phase, id, generation, uid, end, pending_action;
    int blank, recovery, adopted, end_begun;
    char name[32];
    uint8_t credential[64], profile[112];
    struct ciuki_security_launch launch[2];   /* index = purpose - 1: desktop, w32srv */
    struct ciuki_security_console console;
    int console_valid;
    uint64_t started, next_poll, create_until, network_attempt;
    uint64_t notice_at, ending_at;   /* fx-shutdownfix: the desktop's end notice, SESSION_END BEGIN (0: none) */
};
/* Pending verification from a UI link (or the internal autologon, link=~0). */
struct lgn_verify { uint64_t attempt; uint32_t link, action; int empty_secret, outcome_seen, occupied; uint64_t started; };

struct lgn {
    const struct lgn_sys *sys;
    struct acct_logon correlation;          /* apps/accounts/logon.c; .kernel is LOGON's binding (links.c) */
    struct lgn_link links[LGN_LINKS];
    struct lgn_auth auth;
    struct lgn_session session;
    struct lgn_verify verify[4];
    struct ciuki_security_console boot;     /* session-0 trusted gate */
    int boot_valid, safe, autologon_done, logged_off, accounts_ready, list_pending, power_issued, autologon_candidate;
    uint32_t own_generation, serial, mode, message, enter_reason, power_action, power_session;
    uint32_t enter_mode; /* target screen deferred until SECURE_ENTER completes */
    int32_t error;
    uint64_t state_generation, accounts_generation, started, next_list, next_auth_connect, next_enter, unavailable_since;
    /* EBUSY with QUERY confirming no shutdown progress is
     * retried every LGN_POWER_RETRY_MS until power_deadline, as the desktop. */
    uint64_t power_next, power_deadline;
    uint64_t power_present_until;
    int power_presented;
    uint32_t power_progress;             /* terminal LGN_STATE_POWER_* flags */
    uint32_t power_refused;              /* fx-hlautorun: QUERY's refusing component bits (LGN_STATE_REFUSED_MASK) */
    char log_line[160];
    uint64_t volume_next;
    uint32_t volume_message;
    char volume_reason[80];
    /* fx-diskresize: the read-only C: offer. scan: the online repair this
     * screen started is running (percent); repair: it failed or cannot run,
     * so "Restart and repair" is offered instead. */
    int volume_scan, volume_repair;
    uint32_t volume_percent;
    /* sec-user-04: the armed administrator log-off of the locked session
     * (UI_STATE OVERRIDE), the G32 enrollment workflow (LIST ENOENT or a
     * provisional catalogue, confirmed by ENROLL_SOURCE) and its probe. */
    int override, enrolling, probe_pending;
    uint64_t next_probe;
    /* sec-k08 (U4-3): the firmware power events seen by the last watch, and
     * until when a gate moved by the kernel counts as that event's. */
    uint32_t resumes_seen;
    uint64_t resume_until;
    /* sec-user-06: a self-test boot (fx-selftest, boot flag bit 23): the
     * first security menu returns by itself (self-test security.lock_latency). */
    int selftest, selftest_returned;
    unsigned selftest_tries;
    uint64_t selftest_return_at;
    int listener;   /* fx-acceptwake: service-5 listening descriptor + 1 (0: none yet) */
    /* fx-bc-net7: the #PRE preload, once per start; retried while the
     * network is not up yet (every 5 s, at most 12 attempts). */
    int preload_done;
    unsigned preload_tries;
    uint64_t preload_at;
    /* fx-safefirst: when ACCOUNT last answered "first boot in progress"
     * (EAGAIN to LIST); 0 after a definitive answer. */
    uint64_t preparing_at;
};
#define LGN_BOOT_SELF_TEST 0x00800000u   /* CBI_F_SELF_TEST in this start's CIUKI_BOOT_* flags */

int lgn_init(struct lgn *, const struct lgn_sys *);
/* One pass: accept, receive, advance timers, then wait at most idle_ms. */
void lgn_step(struct lgn *, unsigned idle_ms);
/* Nonblocking part of a pass (the host harness interleaves other roles). */
void lgn_pass(struct lgn *);
/* Current screen for LOGON_UI (UI_STATE reply). */
void lgn_state(const struct lgn *, struct lgn_state *);
void lgn_close(struct lgn *);

/* links.c: endpoints, CSC1 frames and LOGON's acct_kernel binding. */
int lgn_links_bind(struct lgn *);
void lgn_links_accept(struct lgn *);
void lgn_links_receive(struct lgn *);
int lgn_reply(struct lgn *, unsigned link, int status, const void *body, size_t bytes);
int lgn_retain(struct lgn *, unsigned link, struct acct_subject *);
int lgn_retain_auth(struct lgn *, struct acct_subject *);
void lgn_link_release(struct lgn *, unsigned link);
int lgn_auth_connect(struct lgn *);
void lgn_auth_drop(struct lgn *);
int lgn_auth_queue(struct lgn *, uint32_t operation, uint64_t generation, const void *body, size_t bytes,
                   uint32_t purpose, uint32_t link, uint64_t attempt);
void lgn_auth_pump(struct lgn *);
void lgn_auth_poll(struct lgn *);   /* drain AUTH replies, then send the next request */
int lgn_link_live(struct lgn *, unsigned link);
/* fx-acceptwake: the service-5 listening descriptor (call 101
 * SERVICE_LISTEN, created on first use): poll reports POLLIN on it while a
 * connection waits for ACCEPT. 0 or -errno (accepting then only at passes). */
int lgn_links_listen(struct lgn *);
/* Accepted links, the AUTH client link and, while a link slot is free, the
 * listening descriptor: a new connection ends the wait at once. */
unsigned lgn_wait_fds(const struct lgn *, int *fds, unsigned capacity);
int lgn_security(struct lgn *, uint32_t operation, uint32_t session, uint32_t flags,
                 const void *in, uint32_t in_bytes, void *out, uint32_t out_bytes, struct ciuki_security_args *result);

/* coordinator.c: dispatch of complete requests and AUTH replies. */
void lgn_request(struct lgn *, unsigned link);
void lgn_auth_reply(struct lgn *, const struct lgn_auth_request *, int status, const void *body, size_t bytes);
void lgn_link_lost(struct lgn *, unsigned link, uint32_t role);
void lgn_auth_lost(struct lgn *);
void lgn_note(struct lgn *, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
#endif
