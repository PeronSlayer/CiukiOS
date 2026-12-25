/* SPDX-License-Identifier: MIT
 * fx-sshcmd round 2 (docs/design/ssh-admin.md 5.7, lead decision 7.4): the
 * same-user console bridge. The console desktop serves call-101 service 7
 * (CIUKI_SECURITY_SERVICE_DESKTOP) for its own session; the kernel admits a
 * member of a REMOTE session whose uid is this session's uid (or a member of
 * this console session), and the desktop checks the peer's credential again
 * (QUERY_PEER: same uid) before it reads a request.
 *
 * What a request does is what the desktop already does for its own clients,
 * the way Windows lets a remote administrator act on the interactive session
 * (PsExec -i starts a program in the interactive session,
 * learn.microsoft.com/sysinternals/downloads/psexec) and a settings change
 * reaches the running shell through WM_SETTINGCHANGE
 * (learn.microsoft.com/windows/win32/winmsg/wm-settingchange;
 * SystemParametersInfo with SPIF_UPDATEINIFILE | SPIF_SENDCHANGE writes the
 * user profile and broadcasts it,
 * learn.microsoft.com/windows/win32/api/winuser/nf-winuser-systemparametersinfoa):
 *   LAUNCH        desk_task_launch, the Start menu's and the scheduler's path,
 *                 or (program "shell-open") the shell's open of a path, as a
 *                 double-click: shortcuts (CiukiOS and Microsoft .lnk), Win32
 *                 and DOS programs, PIF files, documents by association
 *                 (fx-sshfix L6); the reply waits for the launch's outcome
 *   RELOAD        DESK_SETTINGS_RELOAD: re-read the user's desktop.cfg (which
 *                 the client has just written with cfg_format) and apply it
 *   SOUND_RELOAD  DESK_SETTINGS_SOUND_RELOAD (sound scheme saved by the client)
 *   DISPLAY       DESK_SETTINGS_DISPLAY: a VBE mode id, persisted after the frame
 *   VOLUME        DESK_SETTINGS_MASTER: master volume left, right, mute
 *   POWER         Stand by and Hibernate (the system power request's own
 *                 desktop sequence, fx-sshfix round 2) and Log Off's Yes
 *   QUERY         the live display mode and master volume
 *   FONTS         the Fonts folder service (list, install, remove)
 *   JOYSTICK      the Game Controllers broker (DESK_JOYSTICK record)
 * Framing is the call-101 service frame (CSC1, as every service link: a
 * 64-byte header, body fragments of at most CIUKI_SECURITY_SERVICE_FRAGMENT_MAX
 * bytes, the kernel checks and re-fragments it): the header's op is the
 * bridge op, the body one desk_bridge_request, the reply body one
 * desk_bridge_reply carrying the request's serial and op. The client is
 * lgn_client_call (apps/logon/logon_proto.c) over service 7; CONNECT carries
 * no session: the kernel maps the caller's REMOTE session to the ACTIVE
 * console session of the same uid and refuses (EACCES, audited) otherwise. Every request is audited by the desktop:
 *   [desktop] console bridge <op> uid=<uid> pid=<pid> result=<n>
 * fx-sshfix L5: no request is carried out while the console is locked or at
 * the logon screen (the kernel refuses CONNECT then; the desktop refuses a
 * request already connected, EACCES, through io.available). */
#ifndef CIUKI_DESKTOP_CONSOLE_BRIDGE_H
#define CIUKI_DESKTOP_CONSOLE_BRIDGE_H
#include <stddef.h>
#include <stdint.h>
#include <ciuki/abi.h>

#define DESK_BRIDGE_MAGIC 0x42435343u   /* "CSCB" */
#define DESK_BRIDGE_VERSION 2u   /* fx-sshrun: older servers must refuse vector requests */
#define DESK_BRIDGE_PROGRAM 48u
#define DESK_BRIDGE_ARGUMENT 176u
#define DESK_BRIDGE_TEXT 208u
#define DESK_BRIDGE_TIMEOUT_MS 15000u
/* fx-sshfix L6: a deferred LAUNCH (its spawn or shell open still running) is
 * answered when it completes, or ETIMEDOUT after this, before the client's
 * own DESK_BRIDGE_TIMEOUT_MS. */
#define DESK_BRIDGE_DEFER_MS (DESK_BRIDGE_TIMEOUT_MS - 1000u)
#define DESK_BRIDGE_SHELL_OPEN "shell-open"
/* fx-sshrun: LAUNCH values[0] selects a vector instead of a single file.
 * values[1] words, values[2] bytes including each NUL, values[3] zero.
 * Same word limit as Run's registered-program path. */
#define DESK_BRIDGE_LAUNCH_ARGV 1u
#define DESK_BRIDGE_ARGC_MAX 6u
enum desk_bridge_op {
    DESK_BRIDGE_LAUNCH = 1,       /* program, argument (file, or ARGV mode above); result: pid. program "shell-open":
                                   * argument an absolute path (/..., X:...) or an http(s) URL (fx-sshfix L6) */
    DESK_BRIDGE_RELOAD = 2,
    DESK_BRIDGE_SOUND_RELOAD = 3,
    DESK_BRIDGE_DISPLAY = 4,      /* values[0] VBE mode id, values[1] refresh (mHz, 0 default) */
    DESK_BRIDGE_VOLUME = 5,       /* values[0] left, [1] right (0..100), [2] mute */
    DESK_BRIDGE_POWER = 6,        /* values[0] DESK_BRIDGE_POWER_*, values[1] 0 or DESK_BRIDGE_POWER_FORCE */
    DESK_BRIDGE_QUERY = 7,        /* reply values: width, height, bpp, volume, muted, mode id */
    DESK_BRIDGE_FONTS = 8,        /* values[0] DESK_BRIDGE_FONTS_*, values[1] list start; argument path/name */
    DESK_BRIDGE_JOYSTICK = 9,     /* argument: struct ciuki_joystick_control; reply text: the record */
    DESK_BRIDGE_ANIMATION_TRACE = 10, /* values[0]: next N motions, zero cancels */
    DESK_BRIDGE_OPS
};
#define DESK_BRIDGE_POWER_STANDBY 1u
#define DESK_BRIDGE_POWER_HIBERNATE 2u
#define DESK_BRIDGE_POWER_LOGOFF 3u
/* fx-sshfix round 3: Stand by or Hibernate without asking programs
 * (SHUTDOWN /H /F): PBT_APMSUSPEND only; not with LOGOFF. */
#define DESK_BRIDGE_POWER_FORCE 1u
#define DESK_BRIDGE_FONTS_LIST 0u      /* reply: text lines, values[0] next start (0 = end), values[1] total */
#define DESK_BRIDGE_FONTS_INSTALL 1u
#define DESK_BRIDGE_FONTS_REMOVE 2u
struct desk_bridge_request {
    uint32_t magic, version, op, serial;
    uint32_t values[4];
    char program[DESK_BRIDGE_PROGRAM];
    char argument[DESK_BRIDGE_ARGUMENT];
};
struct desk_bridge_reply {
    uint32_t magic, version, op, serial;
    int32_t result;
    uint32_t values[7];
    char text[DESK_BRIDGE_TEXT];
};
_Static_assert(sizeof(struct desk_bridge_request) == 256, "one channel message");
_Static_assert(sizeof(struct desk_bridge_reply) == 256, "one channel message");
_Static_assert(sizeof(struct ciuki_joystick_control) <= DESK_BRIDGE_ARGUMENT, "joystick record fits");

/* The audit name of an op ("launch", "reload", ...); "?" when unknown. */
const char *desk_bridge_op_name(uint32_t op);
/* 0 when the request is well formed (magic, version, op, terminated strings,
 * a program name without a folder for LAUNCH or "shell-open" with an
 * absolute path, ...), else -EINVAL. */
int desk_bridge_validate(const struct desk_bridge_request *);
/* Pack/decode the vector payload. The request's framing is set by the
 * caller. Decode returns the word count or -errno; pointers borrow q. */
int desk_bridge_pack_args(struct desk_bridge_request *, const char *const *, unsigned);
int desk_bridge_unpack_args(const struct desk_bridge_request *, const char **, unsigned);
struct desktop;
/* Desktop's LAUNCH provider; vector mode shares Run's launcher. */
int desk_console_bridge_launch(struct desktop *, const struct desk_bridge_request *);

/* ---- the service (console_bridge.c) ----
 * The worker thread owns the listening descriptor and the connections; the
 * frame thread applies requests (desk_bridge_drain) through apply(), which is
 * the desktop's own code (console_bridge_desktop.c). io->sys is the call-101
 * and channel seam (apps/logon/logon_proto.h struct lgn_client_sys; the
 * target binding is lgn_client_ciuki, host tests bind fakes). */
struct lgn_client_sys;
struct desk_bridge_io {
    void *ctx;
    const struct lgn_client_sys *sys;
    /* Frame thread: carry out one validated request; reply->result is 0, a
     * pid, or -errno. */
    void (*apply)(void *ctx, const struct desk_bridge_request *, struct desk_bridge_reply *);
    void (*log)(void *ctx, const char *line);
    void (*wake)(void *ctx);   /* ask the frame thread to drain soon (may be NULL) */
    /* fx-sshfix L5: 0 while the console desktop may act, else -errno
     * (EACCES: locked or at the logon screen). Called on the worker thread
     * before every request (worker ops included) and on the frame thread
     * again before apply(). NULL: always. */
    int (*available)(void *ctx);
    /* Ops (bit 1 << op) that apply() handles on the worker thread at once
     * because they wait for another service and touch no desktop state. */
    uint32_t worker_ops;
};
#define DESK_BRIDGE_CLIENTS 4u
#define DESK_BRIDGE_QUEUE 4u
struct desk_bridge;
struct desk_bridge *desk_bridge_create(const struct desk_bridge_io *);
/* Registers the listener (SERVICE_LISTEN) and reads this process's uid
 * (QUERY_SELF). 0 or -errno. */
int desk_bridge_listen(struct desk_bridge *);
/* One worker step: accepts waiting connections (refusing a peer whose uid is
 * not ours), reads requests, queues them for the frame thread, and sends the
 * replies the frame thread produced. Returns the number of things done. */
int desk_bridge_step(struct desk_bridge *);
/* The descriptors the worker waits on (listener and connections). */
unsigned desk_bridge_fds(struct desk_bridge *, int *fds, unsigned cap);
/* Frame thread: applies every queued request; returns how many. */
unsigned desk_bridge_drain(struct desk_bridge *);
/* fx-sshfix L6, frame thread, inside apply(): the token of the request being
 * applied, and its deferral: its reply waits for desk_bridge_complete(token)
 * (DESK_BRIDGE_DEFER_MS at most, then ETIMEDOUT). A completion that arrives
 * during apply() itself is kept. 0 outside apply(). */
uint32_t desk_bridge_token(struct desk_bridge *);
void desk_bridge_defer(struct desk_bridge *);
void desk_bridge_complete(struct desk_bridge *, uint32_t token, int32_t result);
/* Starts the worker thread (native); 0 or -errno. */
int desk_bridge_start(struct desk_bridge *);
void desk_bridge_destroy(struct desk_bridge *);
uint32_t desk_bridge_uid(const struct desk_bridge *);
/* console_bridge_desktop.c: started beside the Task Scheduler once the shell
 * is up; the frame tick applies queued requests. */
struct desktop;
int desk_console_bridge_start(struct desktop *);
void desk_console_bridge_tick(struct desktop *);
/* fx-sshfix L6: the outcome of a LAUNCH the bridge deferred
 * (desk_launch_completed, origin DESK_LAUNCH_BRIDGE, serial = token). */
void desk_console_bridge_completed(struct desktop *, uint32_t token, int result);
#endif
