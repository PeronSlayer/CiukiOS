/* SPDX-License-Identifier: MIT
 * Private LOGON service protocol (sec-user-03), shared by the sealed LOGON
 * service, LOGON_UI and the session desktop. Not an SDK ABI.
 *
 * The LOGON endpoint (call-101 service 5) keeps operations 1..7 of the main
 * contract (section 4.1) unchanged. sec-user-03 adds two private operations,
 * each authorized by the kernel-retained role of the connected peer:
 *
 *   UI_STATE=8       LOGON_UI only. 32-byte command, 96-byte state reply.
 *   SESSION_EVENT=9  same-session DESKTOP only. 32-byte notice, 64-byte reply.
 *
 * All bodies are little-endian, zero-padded, schema 1, without attachments.
 * Neither operation authenticates, unlocks or creates a session: UI_STATE
 * reports the trusted screen LOGON wants shown and relays the secure-console
 * menu choices that need the user's own desktop; SESSION_EVENT hands those
 * choices to the desktop of the same session (veto-aware Log Off, Task
 * Manager, Shut Down, Restart, password page) and lets it tell LOGON why its
 * session is ending. SESSION_LOCK=5 keeps its 32-byte body; its 16-byte
 * progress reply carries result_status LGN_STATUS_NO_PASSWORD (-EPERM) when
 * the session owner has no password (set-password guidance, no false lock).
 */
#ifndef CIUKI_LOGON_PROTO_H
#define CIUKI_LOGON_PROTO_H
#include <errno.h>
#include <stddef.h>
#include <stdint.h>

#define LGN_SERVICE_AUTH 1u
#define LGN_SERVICE_LOGON 5u
#define LGN_ROLE_LOGON 1u
#define LGN_ROLE_UI 2u
#define LGN_ROLE_ACCOUNT 3u
#define LGN_ROLE_DESKTOP 6u

/* LOGON service operations (1..7 frozen in the main contract). */
enum lgn_operation {
    LGN_OP_AUTH_OUTCOME = 1, LGN_OP_LOCK_EVENT = 2, LGN_OP_POWER_EVENT = 3, LGN_OP_BEGIN_AUTH = 4,
    LGN_OP_SESSION_LOCK = 5, LGN_OP_SUBMIT_AUTH = 6, LGN_OP_ENROLL_PLAN = 7,
    LGN_OP_UI_STATE = 8, LGN_OP_SESSION_EVENT = 9
};
/* AUTH (service 1) operations used by LOGON and LOGON_UI. */
enum lgn_auth_operation {
    LGN_AUTH_LIST = 1, LGN_AUTH_LOGON = 2, LGN_AUTH_UNLOCK = 3, LGN_AUTH_ENROLL = 4,
    LGN_AUTH_CHALLENGE = 5, LGN_AUTH_AUTOLOGON = 6, LGN_AUTH_ENROLL_PLAN = 7
};
/* Trusted UI event actions (contract 4.1, 32-byte events). */
#define LGN_EVENT_LOCK 1u
#define LGN_EVENT_MENU_RETURN 2u
#define LGN_EVENT_SHUTDOWN 3u
#define LGN_EVENT_RESTART 4u
/* AUTH_OUTCOME dispositions. */
#define LGN_AUTHENTICATED 1u
#define LGN_ENROLL_STAGED 2u
#define LGN_ENROLL_COMMITTED 3u
#define LGN_FAILED 4u

/* Screens LOGON asks LOGON_UI to show (UI_STATE reply mode). */
enum lgn_mode {
    LGN_MODE_STARTING = 1,   /* waiting for the account service / automatic logon */
    LGN_MODE_WELCOME = 2,    /* Welcome: enabled accounts and typed names */
    LGN_MODE_LOADING = 3,    /* authenticated: profile and session starting */
    LGN_MODE_HIDDEN = 4,     /* the user's desktop owns the console */
    LGN_MODE_LOCKED = 5,     /* the session is locked; owner password required */
    LGN_MODE_SECURITY = 6,   /* secure attention menu of an unlocked session */
    LGN_MODE_ENDING = 7,     /* the session is ending (logging off) */
    LGN_MODE_UNAVAILABLE = 8,/* logon is not available (account service) */
    LGN_MODE_POWER = 9       /* shutting down or restarting */
};
/* UI_STATE flags. */
#define LGN_STATE_BLANK 1u      /* the session owner has no password */
#define LGN_STATE_SAFE 2u       /* this boot is Safe Mode */
#define LGN_STATE_SESSION 4u    /* an interactive session exists */
#define LGN_STATE_DESKTOP 8u    /* the session's desktop answers SESSION_EVENT */
#define LGN_STATE_RESTART 16u   /* LGN_MODE_POWER: restarting, not shutting down */
#define LGN_STATE_POWER_STOPPED 64u     /* terminal: devices stopped, safe manual power off */
#define LGN_STATE_POWER_UNCERTAIN 128u  /* terminal: stop proof failed or unavailable, reset required */
/* fx-hlautorun: bits 8-15 name the component that refused the last
 * shutdown/restart and bits 16-23 its instance, exactly call 73 QUERY's
 * CIUKI_POWER_REFUSED_MASK and CIUKI_POWER_INSTANCE_MASK (component codes
 * CIUKI_POWER_COMPONENT_*); zero when nothing refused. */
#define LGN_STATE_REFUSED_MASK 0x00ffff00u
#define LGN_STATE_REFUSED_SHIFT 8u
#define LGN_STATE_INSTANCE_SHIFT 16u
/* UI_STATE message codes: a one-shot notice for the trusted screen. */
enum lgn_message {
    LGN_MSG_NONE = 0,
    LGN_MSG_SESSION_ENDED = 1,   /* the desktop stopped unexpectedly */
    LGN_MSG_START_FAILED = 2,    /* the session could not be started */
    LGN_MSG_PROFILE_FAILED = 3,  /* the profile/session could not be prepared */
    LGN_MSG_POWER_FAILED = 4,    /* shutdown/restart was refused */
    LGN_MSG_BLANK_LOCK = 5,      /* lock refused: set a password first */
    LGN_MSG_NO_EMPTY_UNLOCK = 6, /* a passwordless owner cannot unlock */
    LGN_MSG_SERVICE_RESTART = 7  /* a trusted service restarted: locked */
};
/* UI_STATE commands (request u32@4). */
enum lgn_command {
    LGN_CMD_QUERY = 0,
    LGN_CMD_ATTENTION = 1,       /* CIUKI_INPUT_ATTENTION observed on the trusted grant */
    LGN_CMD_LOGOFF = 2,          /* security menu: veto-aware Log Off by the desktop */
    LGN_CMD_TASKMGR = 3,         /* security menu: Task Manager on the desktop */
    LGN_CMD_FORCE_LOGOFF = 4,    /* confirmed: end the session without asking programs */
    LGN_CMD_SET_PASSWORD = 5,    /* security menu: the desktop opens the password page */
    LGN_CMD_ACKNOWLEDGE = 6,     /* the screen showed the one-shot message */
    LGN_CMD_SHUTDOWN = 7,        /* security menu: veto-aware Shut Down by the desktop */
    LGN_CMD_RESTART = 8          /* security menu: veto-aware Restart by the desktop */
};
/* SESSION_EVENT actions for the desktop (reply u32@8). */
enum lgn_action {
    LGN_ACT_NONE = 0, LGN_ACT_LOGOFF = 1, LGN_ACT_TASKMGR = 2, LGN_ACT_SHUTDOWN = 3,
    LGN_ACT_RESTART = 4, LGN_ACT_SET_PASSWORD = 5
};
/* SESSION_EVENT notices from the desktop (request u32@4). */
enum lgn_notice {
    LGN_NOTICE_QUERY = 0,
    LGN_NOTICE_LOGOFF = 1,       /* its own query/veto finished: the session ends now */
    LGN_NOTICE_SHUTDOWN = 2,     /* ...then LOGON shuts the machine down */
    LGN_NOTICE_RESTART = 3,      /* ...then LOGON restarts the machine */
    LGN_NOTICE_PASSWORD = 4      /* the owner set a password (sec-user-04 hook) */
};
/* SESSION_EVENT reply flags. */
#define LGN_EVENT_BLANK 1u
#define LGN_EVENT_RECOVERY 2u

/* ---- sec-user-04 block (private schema 1, contract amendment
 * "G32 enrollment source and account controls (sec-user-04)") -------------
 *
 * - LOGON op ENROLL_SOURCE=10 (LOGON_UI only, empty request): LOGON relays
 *   AUTH ENROLL_SOURCE=8 (LOGON only) unchanged. The reply lists the
 *   protected G32 source an upgrade must enroll: 32-byte header (version
 *   u32@0=1, count u32@4 0..16, flags u32@8 bit0 plan staged, staged mask
 *   u32@12 by catalogue index, plan generation u64@16, reserved[8]@24=0)
 *   and count 48-byte rows (old id u32@0, flags u32@4 bit0 replacement
 *   label required, staged uid u32@8 or 0, reserved u32@12=0, G32
 *   name[32]@16). Names and ids only: never a salt, verifier or path.
 * - SESSION_EVENT notices SAVER=5 (a password-protected saver is being
 *   dismissed: SECURE_ENTER(SAVER)) and STANDBY=6 (arm password-on-resume
 *   before Stand by, or lock at an unarmed resume: SECURE_ENTER(RESUME)).
 *   A blank owner gets LGN_EVENT_BLANK and no lock; LGN_EVENT_LOCKED is set
 *   once the session's trusted gate is up (no entry still draining).
 * - UI_STATE commands OVERRIDE=9 / OVERRIDE_CANCEL=10 (LOGON_UI, LOCKED
 *   screen): arm or disarm an administrator's log-off of the locked
 *   session (Windows XP WlxWkstaLockedSAS FORCE_LOGOFF). While armed, a
 *   LOGON BEGIN_AUTH (action 2, typed name) authenticates an administrator
 *   without creating a session; success ends the locked session (forced,
 *   confirmed) and returns to Welcome, where the administrator logs on
 *   afresh. A non-administrator fails with -EACCES and nothing changes.
 */
#define LGN_OP_ENROLL_SOURCE 10u
#define LGN_AUTH_ENROLL_SOURCE 8u
#define LGN_MODE_ENROLL 10u            /* G32 upgrade: accounts must be enrolled first */
#define LGN_STATE_OVERRIDE 32u         /* an administrator's log-off of the locked session is armed */
#define LGN_MSG_ADMIN_ENDED 8u         /* an administrator ended the locked session */
#define LGN_MSG_NOT_ADMIN 9u           /* the typed account is not an administrator */
#define LGN_MSG_ENROLLED 10u           /* the converted accounts were committed */
#define LGN_MSG_RECOVERY 11u           /* fx-bc-st2: System Recovery is still finishing */
#define LGN_MSG_RO_DISK 12u
#define LGN_MSG_RO_COPIES 13u
#define LGN_MSG_RO_DURABILITY 14u
#define LGN_MSG_RO_PROTECTED 15u
#define LGN_MSG_RO_CHECK 16u
#define LGN_MSG_RO_PENDING 17u
#define LGN_MSG_RO_REQUEST 18u
#define LGN_MSG_RO_IO 19u
#define LGN_MSG_RO_STATUS 20u
/* fx-diskresize: C: read-only is never a dead end. RO_SCANNING: the
 * online repair started by "Run ScanDisk now" is running (progress in
 * UI_STATE u32@36, 0..100). RO_REPAIR: it could not repair C: online; the
 * screen offers "Restart and repair" (thorough ScanDisk before start). */
#define LGN_MSG_RO_SCANNING 21u
#define LGN_MSG_RO_REPAIR 22u
/* fx-sessionr3: SESSION_CREATE answered ENOSPC: earlier sessions that had
 * to be ended by force left processes, DOS VMs or Win32 objects the kernel
 * still holds (an EBUSY from ordinary holders is retried instead). No logon is
 * admitted until the computer restarts (contract "Forced session end and
 * contained leftovers"). */
#define LGN_MSG_RESTART_REQUIRED 23u
#define LGN_MSG_NETWORK_REQUIRED 24u
#define LGN_MSG_RO_LAST LGN_MSG_RO_REPAIR
#define LGN_MSG_LAST LGN_MSG_NETWORK_REQUIRED /* fx-sessionr3: the highest UI_STATE message */
/* UI_STATE flags (bits 24-31 were reserved). SCANDISK: the welcome screen
 * offers "Run ScanDisk now" (online repair of C:). REPAIR: it offers
 * "Restart and repair" (the boot ScanDisk is scheduled, then Restart). */
#define LGN_STATE_SCANDISK 0x01000000u
#define LGN_STATE_REPAIR 0x02000000u
/* UI_STATE commands (welcome screen, no session): start the online repair,
 * or schedule the boot repair and restart through the power frame. */
#define LGN_CMD_SCANDISK 12u
#define LGN_CMD_SCANDISK_RESTART 13u
#define LGN_CMD_OVERRIDE 9u
#define LGN_CMD_OVERRIDE_CANCEL 10u
/* fx-reboot43: LOGON_UI successfully presented the terminal power frame.
 * session=0, console=current trusted console; no authority is granted. */
#define LGN_CMD_POWER_PRESENTED 11u
#define LGN_NOTICE_SAVER 5u
#define LGN_NOTICE_STANDBY 6u
#define LGN_EVENT_LOCKED 4u
#define LGN_SOURCE_MAX 16u
#define LGN_SOURCE_BYTES(n) (32u + 48u * (n))
#define LGN_SOURCE_REPLACE 1u
#define LGN_SOURCE_PLAN 1u
struct lgn_source {
    uint32_t count, flags, staged;
    uint64_t generation;
    struct { uint32_t old_id, flags, uid; char name[32]; } rows[LGN_SOURCE_MAX];
};
int lgn_source_encode(const struct lgn_source *, void *, size_t, size_t *);
int lgn_source_decode(struct lgn_source *, const void *, size_t);
/* ---- end sec-user-04 block ---------------------------------------------- */

/* Progress result_status of SESSION_LOCK/LOCK_EVENT for a passwordless owner. */
#define LGN_STATUS_NO_PASSWORD (-EPERM)
#define LGN_UI_COMMAND_BYTES 32u
#define LGN_UI_STATE_BYTES 96u
#define LGN_SESSION_NOTICE_BYTES 32u
#define LGN_SESSION_EVENT_BYTES 64u
#define LGN_PROGRESS_BYTES 16u
/* Version 3: room for 127 four-byte UTF-8 scalars in each secret. */
#define LGN_SUBMIT_BYTES (80u + 2u * LGN_SECRET_BYTES)
#define LGN_SECRET_BYTES 512u

struct lgn_ui_command { uint32_t command, session, console; };
struct lgn_state {
    uint32_t mode, flags, session, console, owner_uid, message;
    int32_t error;
    uint32_t progress; /* u32@36: RO_SCANNING percent, else 0 */
    uint64_t generation;
    char owner_name[32];
};
struct lgn_session_notice { uint32_t notice, session; };
struct lgn_session_event { uint32_t action, flags, uid, session; char name[32]; };
struct lgn_progress { uint32_t disposition; int32_t status; uint32_t retry_after_ms; };

int lgn_ui_command_encode(const struct lgn_ui_command *, void *, size_t);
int lgn_ui_command_decode(struct lgn_ui_command *, const void *, size_t);
int lgn_state_encode(const struct lgn_state *, void *, size_t);
int lgn_state_decode(struct lgn_state *, const void *, size_t);
int lgn_notice_encode(const struct lgn_session_notice *, void *, size_t);
int lgn_notice_decode(struct lgn_session_notice *, const void *, size_t);
int lgn_event_encode(const struct lgn_session_event *, void *, size_t);
int lgn_event_decode(struct lgn_session_event *, const void *, size_t);
int lgn_progress_encode(const struct lgn_progress *, void *, size_t);
int lgn_progress_decode(struct lgn_progress *, const void *, size_t);
/* LGN_SUBMIT_BYTES-byte SUBMIT_AUTH (contract 4.1, version 3) from a
 * decoded 64-byte challenge; name empty for a UID selector. Secrets are
 * copied; the caller wipes. */
int lgn_submit_encode(const void *challenge64, const char *name, const char *secret,
                      const char *new_secret, void *out);
/* The account service's name rule (apps/accounts/account_rules.h): a stored
 * name of 1-31 bytes of UTF-8 without " / \ [ ] : | < > + = ; ? , * or
 * controls. A typed name failing it is refused before any request. */
int lgn_name_syntax(const char *);
/* A new name (enrollment): also at most 20 characters. */
int lgn_new_name_syntax(const char *);
/* Printable UTF-8, at most 127 characters, empty allowed (acct_password_valid). */
int lgn_secret_syntax(const char *);
void lgn_wipe(void *, size_t);

/* ---- CSC1 client (UI and desktop) over call 101 links ---------------- */
struct ciuki_security_args;
struct ciuki_message;
/* System seam: the target binds it to the SDK (logon_client_ciuki.c), the
 * host harness to the kernel host harness. 0/-errno as the SDK calls. */
struct lgn_client_sys {
    void *ctx;
    int (*security)(void *, struct ciuki_security_args *, const void *in, uint32_t in_bytes, void *out, uint32_t out_bytes);
    int (*send)(void *, int fd, const struct ciuki_message *);
    int (*recv)(void *, int fd, struct ciuki_message *); /* nonblocking: 1, 0 end, -EAGAIN, -errno */
    int (*wait)(void *, int fd, unsigned timeout_ms);    /* >0 readable, 0 timeout, -errno */
    int (*close)(void *, int fd);
    uint64_t (*now_ms)(void *);
};
struct lgn_client {
    const struct lgn_client_sys *sys;
    int fd;
    uint32_t service, server_role, endpoint_generation, service_generation, peer_pid, session;
    uint64_t next_id;
    /* fx-logonframe: the request lgn_client_send left awaiting its reply */
    int pending;
    uint32_t pending_op;
    uint64_t pending_id, deadline;
    size_t got, total;
};
void lgn_client_init(struct lgn_client *, const struct lgn_client_sys *, uint32_t service, uint32_t server_role);
/* CONNECT once; 0, -ESRCH while the server is not registered, -errno. */
int lgn_client_connect(struct lgn_client *);
void lgn_client_close(struct lgn_client *);
/* One request/reply. reply_status is the frame status (0 or -errno); the
 * return value is the transport result (0, -ETIMEDOUT, -ESRCH...). The
 * request body is never kept; the frame copy is wiped. */
int lgn_client_call(struct lgn_client *, uint32_t operation, uint64_t generation, const void *body, size_t bytes,
                    void *reply, size_t capacity, size_t *used, int *reply_status, unsigned timeout_ms);
/* fx-logonframe: the same exchange in two halves. send connects and queues
 * the request, one at a time per link (a send over an unanswered request
 * reconnects the link). receive collects its reply, into the same buffer on
 * every call: -EAGAIN while it has not arrived and wait is 0, -ETIMEDOUT
 * past the send's deadline, -ENOENT with nothing pending; otherwise as
 * call. */
int lgn_client_send(struct lgn_client *, uint32_t operation, uint64_t generation, const void *body, size_t bytes,
                    unsigned timeout_ms);
/* fx-logonframe round 2: send without waiting. A request the kernel
 * refuses for backpressure (all CIUKI_SECURITY_SERVICE_PENDING_MAX
 * service exchanges busy) returns -EAGAIN at once with the link kept and
 * nothing pending: post it again later. One fragment at most
 * (CIUKI_SECURITY_SERVICE_FRAGMENT_MAX bytes, else -EINVAL); a CONNECT
 * refusal is returned as is. lgn_client_send keeps waiting up to
 * timeout_ms for a slot, for synchronous callers. */
int lgn_client_post(struct lgn_client *, uint32_t operation, uint64_t generation, const void *body, size_t bytes,
                    unsigned timeout_ms);
int lgn_client_receive(struct lgn_client *, void *reply, size_t capacity, size_t *used, int *reply_status, int wait);
#endif
