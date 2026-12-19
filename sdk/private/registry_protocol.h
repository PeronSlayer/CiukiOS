/* Private REGISTRY service schema; not a public SDK ABI. SPDX-License-Identifier: MIT */
#ifndef CIUKI_PRIVATE_REGISTRY_PROTOCOL_H
#define CIUKI_PRIVATE_REGISTRY_PROTOCOL_H
#include <stddef.h>
#include <stdint.h>
#define RB_BODY_MAX 8192u
#define RB_PAGE 8128u
#define RB_ROOT_MAX (256u*1024u)
#define RB_LINK_MAX 8u
enum { RB_NATIVE_READ=1, RB_NATIVE_PAGE, RB_NATIVE_BEGIN, RB_NATIVE_PART,
       RB_NATIVE_COMMIT, RB_NATIVE_ABORT, RB_MACHINE_ID, RB_WIN32=16, RB_WIN32_BEGIN,
       RB_WIN32_PART, RB_WIN32_COMMIT, RB_WIN32_READ };
enum { RB_SYSTEM=1, RB_PROGRAMS, RB_USERS };
/* RB_WIN32 takes one complete request (<=RB_BODY_MAX) and dispatches once.
 * A reply that fits is returned directly (>=sizeof(w32r_reply), 40 bytes).
 * Otherwise return the existing 32-byte COMMIT descriptor: version=1,
 * total length at +12, all other words zero. Fetch the retained reply with
 * RB_WIN32_READ, without resending the request. A pending upload/reply
 * refuses another operation with EBUSY; the final READ or disconnect frees
 * it. Clients must close on transport failure, never replay a mutation. */
/* sec-sysvc2: Registry Checker in the SYSTEM broker (apps/registry/checker.c,
 * apps/sysrecovery/regcheck.c). Requests: 32-byte header (u32 version=1, the
 * rest zero) and a tail: BACKUP char comment[40], RESTORE char name[16].
 * Replies: 32-byte header (u32 version=1, u32 word) and a tail. LIST (word:
 * count, then count 80-byte records), BACKUP (word 1, record), RESTORE (the
 * next start restores it), FIX (word: roots restored, then from[16]): the
 * administrators. DAILY (word: 1 made, then the record): every session, a
 * SYSTEM job. STATUS (word: damaged roots, +8 restored at this start, then
 * from[16], applied[16], pending[16]): every session. */
enum { RB_CHECKER_LIST=32, RB_CHECKER_BACKUP, RB_CHECKER_RESTORE, RB_CHECKER_FIX,
       RB_CHECKER_DAILY, RB_CHECKER_STATUS };
/* ST-14 immutable Registry Checker export. BEGIN: 32 bytes, version=1,
 * remainder zero. READ/END: version, offset, length, reserved=0, token u64,
 * reserved u64=0. READ length <= RB_BODY_MAX-64, contiguous offsets only.
 * Reply: version, total, offset, length; token u64; source volume u64;
 * account generation u64; machine SID[3]; reserved[3]=0; then data.
 * BEGIN captures one CRB in broker-owned memory. fx-w32fix round 4: it
 * commits no hive; the registry is copied from the broker's memory when
 * BEGIN is taken and a worker adds the configuration files, so BEGIN's
 * reply comes when the image is ready (other links are served meanwhile).
 * Every page revalidates the retained administrator, account generation,
 * machine and volume. A token is bound to one live link, never authority.
 * END/disconnect wipes it. This is the machine-registry component only;
 * it does not snapshot ACCOUNT credentials or kernel ownership records. */
enum { RB_SNAPSHOT_BEGIN=40, RB_SNAPSHOT_READ, RB_SNAPSHOT_END };
#define RB_SNAPSHOT_HEADER 64u
/* fx-bc-st2: System Recovery capture (apps/registry/recovery.c), the
 * administrators. CAPTURE: 32 bytes, version=1, u32 drive 2..25 (C..Z),
 * rest zero; reply 32 bytes version=1; EBUSY while one runs. The broker
 * writes the set itself (no path from the request); fx-w32fix round 4:
 * CAPTURE commits no hive, the registry part is copied from the broker's
 * memory while the account barrier is held. fx-sfix-r7: drive 2
 * (C:) only, at C:\System\SysBckup\SYSTEM.CRS (SYSTEM-only); any other
 * drive is EACCES (readable by every user; the set holds the verifiers).
 * STATUS: 32 bytes version=1, rest zero; reply 64 bytes: version, state
 * (0 idle, 1 running, 2 done, 3 failed), error (negative errno), drive,
 * files archived, reserved, bytes u64 @24, set transaction u64 @32. */
enum { RB_RECOVERY_CAPTURE=43, RB_RECOVERY_STATUS };
/* fx-instacc round 2: the owned restart journals (apps/registry/restart_work.c,
 * docs/validation/fx-instacc.md). Served to a session's DESKTOP link only
 * (kernel peer role 6); w32srv and every other role are refused (EPERM).
 * Requests: 32 bytes, u32 version=1, u32 argument, the rest zero. Replies:
 * 32 bytes, u32 version=1 and the words below.
 * ADMIT (argument: the EWX flags of the restart or shut down): an
 *   administrator's machine work (WININIT.INI [rename]/[DIRNUL], HKLM
 *   RunServicesOnce/RunOnce/RunOnceEx) and the caller's HKCU RunOnce enter
 *   machine.v2 / personal.v2. Words: machine jobs, personal jobs, machine
 *   inputs left pending (caller not an administrator), refused, flags.
 * STATUS: program jobs pending for the caller, held machine jobs (pending
 *   for another or no longer authorized initiator), uncertain hand-offs of
 *   the caller, machine inputs not admitted, flags.
 * NEXT (argument 0 begin, 1 next, 2 end): state (0 a command follows, 1
 *   nothing left, 2 work was admitted meanwhile: next again), queue (0
 *   RunServicesOnce, 1 HKLM RunOnce, 2 HKCU RunOnce, 3 RunOnceEx), values
 *   handed since begin, command bytes with the NUL; then the command.
 * APPROVE (administrators): every pending machine job of another initiator
 *   is re-queued under the caller (rj_reapprove) and the pending inputs are
 *   admitted with the caller's identity. Words: re-queued, admitted.
 * flags: 1 the caller is an administrator. EAGAIN until the boot step ran.
 * fx-instacc round 3 (uncertain hand-offs: HANDED persisted, its launch
 * not confirmed before a crash; contract A1-8 "explicit reconciliation"):
 * UNCERTAIN (argument: index) the index-th uncertain job of the caller
 *   (machine jobs it initiated while it is an enabled administrator, then
 *   its personal ones). Words: state (0 found, 1 none), scope (1 personal,
 *   2 machine), kind (1 a command, 2 a value consumed without a process),
 *   job id u64 @16, command bytes with the NUL @24, total uncertain @28;
 *   then the command.
 * RECONCILE (argument: 1 it finished, 2 run it again; job id u64 @8,
 *   scope u32 @16, the rest zero): rj_reconcile by the job's initiator.
 * fx-instacc round 4 (review findings, docs/validation/fx-instacc.md):
 * ADMIT argument bit RB_ADMIT_LOGON (0x20): the logon's admission of the
 *   caller's raw HKCU RunOnce values only, once per logon session.
 * STATUS word @24: the caller's personal jobs ready (the personal phase).
 * NEXT argument 1 hands machine jobs only (synchronous phases); argument 3
 *   hands the caller's personal jobs (HKCU RunOnce, after Run/StartUp). A
 *   command reply: @16 command bytes, @20 image bytes (both with the NUL),
 *   @24 job id u64; then the command and the bound image (the file the
 *   launch must open: CreateProcess lpApplicationName). EBUSY while this
 *   link holds an unacknowledged hand-off.
 * DONE (argument: 1 finished (synchronous) or started (personal phase),
 *   2 the launch failed; job id u64 @8, scope u32 @16, Win32 error u32 @20,
 *   the rest zero): the job-specific acknowledgement of this link's
 *   outstanding hand-off (rj_acknowledge); any other job or link: EINVAL.
 * fx-instacc round 5 (D6, D7): DONE argument 3 releases the outstanding
 *   hand-off without a result (the desktop could not learn it: the job
 *   stays HANDED and is asked about); a repeat of the link's last
 *   committed DONE answers 0. The NEXT reply's command and image are
 *   CP1252 (the RunOnce launcher's A API); the journal keeps UTF-8. */
enum { RB_RESTART_ADMIT=45, RB_RESTART_STATUS, RB_RESTART_NEXT, RB_RESTART_APPROVE,
       RB_RESTART_UNCERTAIN, RB_RESTART_RECONCILE, RB_RESTART_DONE };
#define RB_RESTART_RECORD 32u
#define RB_ADMIT_LOGON 0x20u
#define RB_DONE_ABANDON 3u   /* fx-instacc round 5: DONE without a result */
/* Driver-store preparation only, no live effects. BEGIN: version=1,total,
 * zero[6]. PART: version,total,offset,bytes,zero[4], then <=8160 bytes.
 * PREPARE/ABORT: BEGIN header. Upload: 32-byte header version,removing(0/1),
 * manifest_bytes,source_bytes,zero[4], then manifest (or ndp_device for
 * removal), source paths (192 bytes/file), NUL-terminated absolute root.
 * PREPARE opens authenticated kernel snapshots and verifies actual INF effects.
 * Reply 64 bytes: version, snapshot flags, next/old effect counts, plan/owned
 * counts, zero[2], plan digest[32]. EXECUTE uses PREPARE's header and uploaded
 * selection, then synchronously drives the trusted durable transaction. No
 * client plan/ownership/checkpoint bytes or recovery decision are accepted. */
enum { RB_NDP_BEGIN=52,RB_NDP_PART,RB_NDP_PREPARE,RB_NDP_ABORT,RB_NDP_EXECUTE,
       /* fx-ndis round 13 (device co-installers). CAPTURE: PREPARE's header
        * and upload of a package with CoInstallers32 helpers (NDP v7, no
        * capture seal); opens the one capture session (EBUSY while another
        * exists) over detached copies of the live hives, retained by this
        * link. Reply 64 bytes: version, snapshot flags, helper count, zero,
        * the 16-byte join token, the package seal. ndhelper.exe joins with
        * W32R_DRIVER_CAPTURE. CAPTURE_END (BEGIN header, no upload):
        * computes the co-installers' net registry changes; reply 64 bytes:
        * version, global effect count, private change count, request count,
        * the other component's instance GUID or zero[4] (round 33), the
        * capture record's seal. The next EXECUTE of the same
        * package by this link applies exactly that record (dropped after
        * it, on CAPTURE_ABORT, or when this link closes). */
       RB_NDP_CAPTURE,RB_NDP_CAPTURE_END,RB_NDP_CAPTURE_ABORT };
/* fx-ndis round 33 (agent D, lead decision 5): an installation upload's mode
 * word bit: a companion package follows (two-package transaction; header
 * words 16, 20, 24, 28: the initiator's root length, the companion's
 * manifest, sources and root lengths). CAPTURE_END's reply bytes 16-31 are
 * then the instance GUID of the other component whose notify object wrote
 * settings (zero: none); its package is EXECUTE's companion. */
#define RB_NDP_COMPANION 0x100u
#define RB_NDP_STAGE 0x4e4450u
/* Native bodies: 32-byte LE header (version=1, root, offset, length,
 * expected generation u64, reserved u64=0), then <=8128 bytes. Replies
 * have the same header, generation/total length and optional page bytes.
 * Offsets are contiguous on upload; pages are generation checked on read.
 * One staged root per connection, dropped on disconnect/revocation. */
uint32_t rb_get32(const void *);
uint64_t rb_get64(const void *);
void rb_put32(void *,uint32_t);
void rb_put64(void *,uint64_t);
#endif
