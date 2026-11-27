# SYSTEM account service core

This private service implements sec-user-01 through Lead amendment 3. The core
links `crypto.c`, `codec.c`, `owner.c`, `bootstrap.c`, `protocol.c`, `store.c`,
`service.c`, `migration.c`, `persist.c`, `results.c`, `auth.c`, `enrollment.c`,
`manifest.c`, `checkpoint.c`, `logon.c`, repository SHA-256 and G32's read-only
decoder. No source is vendored or included through a `.c` include.

`acct_service_open(..., host_test=0)` requires real sealed kernel, OWNER and
protected storage adapters. Only sealed boot code supplies these tables; host
tests explicitly select test mode. No fake endpoint is installed at runtime.

## Image binding (sec-int-01)

`build_accounts.py` links the core with `kernel_adapter.c`, `server.c`,
`kernel_sys_ciuki.c`, `owner_kernel.c` and `tree_posix.c` (sec-own; the image
no longer links `owner_interim.c`), `storage_posix.c`, `main.c` and the
private `sdk/private/accounts_link.c` into `/System/Services/accounts`, the
kernel's fixed ACCOUNT role image. PID 1 starts it from the sealed manifest and
respawns it with a fresh role generation; `main.c` never exits on its own.
G32 desktop logon and the interim uid-1000 desktop are unchanged.

- `kernel_adapter.c` binds every `acct_kernel` callback to call 101 and the
  kernel service channels. The lease is QUERY_SELF (SYSTEM, session 0) plus a
  self CONNECT to ACCOUNTS whose server must be this process with the ACCOUNT
  role; Safe Mode is this start's kernel boot flag and an unreadable flag fails
  the lease. A retained subject is a lease on an accepted endpoint descriptor
  kept open until its last lease and exchange are gone (retirement is deferred
  until then), revalidated through QUERY_PEER generation equality. `same_link`
  (`ciuki_accounts_same_link`, decision u01-D1) compares the kernel's
  never-reused pair generation, peer incarnation and service of two live
  leases, never the handles. `active_uid` and `enrollment_authorized` scan the
  issued session ids with SESSION_QUERY; a live session's owner is the uid of
  its live processes (QUERY_PROCESS), and a live session without a process
  counts as busy for every uid. `auth_binding` checks the retained LOGON
  instance, both role generations and, for UNLOCK, an ACTIVE session whose
  owner becomes the locked uid; console/authentication epochs and the UI->LOGON
  generation are LOGON's attestation (the kernel exposes them to LOGON only).
  `gate_state` is LOGON-only (EPERM); `session_lock` is SECURE_ENTER(LOCK),
  which the kernel grants to LOGON only. `auth_outcome` sends AUTH_OUTCOME=1 on
  the ACCOUNT->LOGON link and waits up to 5000 ms for LOGON's acknowledgment.
- `server.c` accepts AUTH/ACCOUNTS links, feeds complete kernel-delivered
  requests to `acct_frame`, answers requests it cannot admit (EIO while the
  service is closed) with a status-only CSC1 reply, retires revoked links,
  retries a refused open every 30 s and closes/reopens after a storage fault.
  Admitted management EAGAIN retries on the worker's 100 ms timer. The same
  caller, successful salt/KDF, candidate, reserved G/uid and exact OWNER batch
  survive; partial durable writes and snapshot renames retain their publication
  phase. The result journal becomes terminal after resolution. Transient
  refusals leave the database open; actual I/O/corruption errors retain recovery.
  `manage-detail` names each refusal's sub-step separately from the stable
  management audit. OWNER diagnostics distinguish a server status reply from
  a transport failure (opcode, phase, result and elapsed time).
  CANCEL is a client operation; the server drops partial exchanges with
  `acct_transport_drop` instead.
- `owner_kernel.c` (sec-own) is the production OWNER adapter: the role-bound
  OWNER link (call 101 SERVICE_CONNECT, service 3) to the kernel supervisor
  (PID 1, OWNER role) carries the contract 3.5 batch operations 1..7 and the
  query operations 8..14 (`src/kernel/fs/owner_system.h`: IDENTITY, GENERATION,
  BINDING, ROOT_OCCUPIED, SNAPSHOT, RECOVER_ORPHANS, CHECKPOINT_FLOOR). `main.c`
  takes the system volume identity (partition LBA << 32 | FAT serial, the value
  the builder and Setup stage) from IDENTITY. Staging builds each binding's
  tree below `/System/Security/Staging/g<G>/p<uid>` (a fresh profile gets the
  shell-folder skeleton and `Settings`; a retained G32 root is copied from its
  proven old root; KEEP/RETIRE bindings an empty tree), hashes it with the same
  canonical stream as the kernel's `owner_vfs_tree_digest`, and prunes earlier
  generations that hold only empty directories. SNAPSHOT images come back
  through the SYSTEM-only `/System/Security/Owner/snapshot` file, checked against
  the reply's size and digest. `tree_posix.c` binds the native file access.
  After every open with a published database, `server.c` moves old machine DOS
  title data (`/System/DOS/SAVES`) into the first administrator's
  `<profile>/Settings/DOS` (sec-k05 layout); an entry already present at the
  destination, or still open, stays where it is.
- `owner_interim.c` stood in for sec-k02 (decision u01-D2): every owner-store
  operation returns ENOSYS. The image no longer uses it; the host adapter test
  keeps exercising it as the fail-closed table of a kernel without OWNER.
- `storage_posix.c` stores the protected files below `/System/Security`;
  absolute names must lie below it (the OWNER staging tree) and get their
  missing directories created; barriers commit the base and every changed
  directory; rename never replaces.

- `firstboot.c` (sec-user-02) runs around every open in `server.c`.
  `acct_firstboot_prepare`, under the lease and before open, protects a G32
  upgrade: when `/System/Settings/users.dat` exists and no v2 evidence does, it
  copies users.dat/users.new/users.lock to SYSTEM-only `migration.*` evidence,
  writes `migration.marker`, stages an origin-3 UNPROVISIONED `bootstrap.state`
  bound to the evidence digest and removes the shared originals; every step is
  restartable from the marker, and a G32 file beside v2 evidence fails closed.
  `acct_firstboot_promote`, after an open that found no published database,
  promotes an origin 1/2 `provision.seed` (staged by the image builder or
  Setup) through `acct_service_bootstrap` and then removes the residual seed,
  or hands the origin-3 evidence to `acct_enrollment_source`. It never creates
  a seed, password or account. `firstboot_posix.c` binds the G32 directory.
  A first boot cut after the allocation watermark and before the account
  intent resumes with the same SID intent at the next generation (`store.c`,
  marked sec-user-02); any other prior reservation stays closed.

`tests/host/security/test_account_adapter.py` runs this binding against the
kernel host harness (call 101 through `proc_syscall`, kernel channels/sessions,
LOGON and LOGON_UI as registered roles, a LOGON acknowledgment responder).

`adapter.h` follows the frozen call-101 operations 8..14 and 64-byte link record.
Retained peer `role_generation` identifies the remote registered role instance;
it is distinct from the connected server's `service_generation`. ACCOUNT trusts
the retained LOGON role to relay the actual UI->LOGON endpoint generation. It
never substitutes the LOGON->ACCOUNT generation. Kernel attestation supplies
roles, credentials, Safe Mode, active sessions, epochs and service generations;
request uid/name/environment fields grant no authority. `subject_get` retains a
link subject across exchanges; `peer_alive` must check its original process/link
revocation generation. Registration and all authority fds remain nontransferable.
The required private `same_link(ctx, a, b)` adapter returns 1 only when both
retained subjects denote the same live link and process/revocation generations,
0 for different links and negative errno on failure. It must consult the kernel
link identity (see Image binding above); comparing opaque reference handles is
insufficient.
Both ACCOUNT verification and LOGON submission use this check, including when
separate acquisitions produce different handles. Missing bindings refuse open.

The private codecs are little-endian, with canonical padding and no attachments:

- BEGIN_AUTH 64; challenge 64; CHALLENGE relay 128; UI submission 208;
  verification relay 272; correlated AUTH_OUTCOME 304; public progress 16 bytes.
- Management 312, including client_operation_id at 304; filtered public records
  144; successful mutation generation 8; RESERVE request/reply 48/16; STATUS
  request/reply 32/80; authorized PROFILE 272 bytes.
- OWNER batch request 160+128*N and reply 96+32*N; checkpoint requests are 160
  bytes with zero bindings. Every binding's request locator is zero.

AUTH LIST permits LOGON_UI or LOGON. All challenge, verification, enrollment and
AUTOLOGON operations require LOGON. ACCOUNT retains each resolved selector,
challenge, snapshot and original LOGON subject, consumes it once and reports
success or failure to LOGON with the complete challenge. Errors carry zero
identity/profile/name. ENROLL_STAGED/COMMITTED also carry zero identity: a fresh
LOGON challenge is required. Cancellation, timeout, changed epochs, target,
account/service generations or a different connection cannot authorize a result.
`auth_binding` must validate LOGON's cross-connection UI attestation against its
retained attempt, not infer it from ACCOUNT's endpoint. `auth_outcome` sends on
the private ACCOUNT->LOGON connection and waits for acknowledgment while the
receiver continues draining outcomes independently of verification replies.

`logon.c` supplies the private coordinator's selector/challenge/submission/outcome
correlation and one-shot autologon latch. Its outcome generation argument must
come from trusted current ACCOUNT state, never a UI assertion. The later LOGON
event loop binds transport, invalidation on cancellation/disconnect, secure
attention, and actual session creation/launch/unlock. SESSION_LOCK accepts only
a retained same-session DESKTOP and calls the current trusted lock backend; it
cannot release a gate or expose its cookie. Blank-owner guidance belongs to the
trusted UI. ACCOUNT has no session creation, process launch or SECURE_LEAVE hook.
LOGON allocates attempts as `(registered_logon_generation << 32) | counter`,
with a nonzero 32-bit counter that refuses to wrap. Each respawn must use its
new kernel-registered role generation and keep this coordinator for its lifetime.
ENROLL_COMMITTED retains its original challenge correlation but validates the
trusted current ACCOUNT generation against `resulting_accounts_generation`.
Its zero-credential/profile/name rule still requires a fresh LOGON challenge.

Both ACCOUNT and LOGON consume AUTOLOGON eligibility before issuing a challenge.
It requires the exact retained ready tuple, CONSUMED bootstrap, normal boot and
both singleton role generations=1. The coordinator clears eligibility on Log
Off/Lock; either role restart suppresses it for that boot. Persistent retirement
is monotonic (fx-accounts2: a second enabled account, or renaming or retyping
CiukiUser, retires it; CiukiUser keeps its empty password). Ordinary password-first operations replace blank CiukiUser: set
its password, enable another configured administrator, change active session,
then disable/demote it. There is no atomic replacement operation or wire codec.
Last-admin and active-account checks apply after each operation.

`results.c` issues durable monotonic client IDs and records caller uid, operation
and the SHA-256 of operation||management-with-zero-id. Client recovery state
persists the id/digest/non-secret selectors before sending; it never persists
plaintext secrets. PENDING precedes mutation effects. Exact retries return their
retained result before stale-generation checks and never repeat a KDF or CREATE.
Same-uid reconnect STATUS is permitted; admin membership does not expose another
uid's receipt. IDs above the watermark return ESRCH; discarded IDs return EXPIRED
without owner/result information, and old mutations return EAGAIN. EXPIRED never
means rollback. Before COMMIT_REQUIRED a revoked request can abort; afterward
explicit SYSTEM recovery finishes it and suppresses delivery to the dead link.

Result checkpoints retain at most 1024 receipts, compact proactively at 768 and
keep 256 terminal results when possible. An independent two-slot operation-id
watermark prevents reuse after a lost reservation reply. Full snapshots include
database hash/generation and allocation watermarks; candidate/previous files are
validated before forward recovery. PENDING recovery compares the unique planned
G with the recovered coherent database; no new caller authority is inferred.
One unsubmitted reservation per uid may be replaced; a pending writer blocks it.
No plaintext secret is stored in the result journal.

Ownership-neutral passwords, pictures, labels, roles and enablement use a full
ACCOUNT-only local intent and verify existing committed bindings. They allocate
no OWNER receipt. That intent includes the complete target database and retired
bootstrap flag, so interruption cannot restore an acknowledged password or blank
exception. CREATE/RETIRE/mapping changes use one full OWNER batch, including the
three bootstrap bindings or all sixteen G32 profiles plus both built-ins.
Before allocating a CREATE uid, the required OWNER `root_occupied` adapter
checks the candidate numeric root on this volume, including retained imported
and retired mappings and live reservations (1 occupied, 0 free, negative errno).
Conflicting uids are durably consumed through the allocation watermarks and
allocation retries the next uid. The pending client receipt is durably replanned
to the actual commit generation after skips. OWNER still resolves/reserves the
destination; this read-only query never supplies a key, locator or other identity.
On a layout-1 (native) system volume the folder is named after the login instead
(`acct_profile_root`, the one root writer; fx-layout R3-6): the stored spelling
below the native users folder, or the login followed by `-` and the eight
lowercase hex digits of the uid when the login is a DOS device name or
`root_occupied` reports the folder taken (any case, any existing, reserved or
retired folder). An occupied fallback refuses the request with EEXIST before
any reservation; no uid is skipped, a rename keeps the folder and a retired
folder is never reused. ACCOUNT learns the layout from OWNER's IDENTITY reply
on the role-bound link (`acct_owner.layout`), never from a directory or the
environment. Retained roots of imported G32 profiles keep their legacy spelling.
Storage faults close queued authentication and invalidate all outstanding
attempts; close/open recovery is required before verification resumes.

ACCOUNT stages exact CIUKISTG bytes at the deterministic destination path,
validates its target uid/legacy map and independently checks canonical tree
hashes. OWNER independently reads/hashes those same bytes and resolves its own
objects. `stage`/`tree_digest` are protected destination-I/O seams; they never
return locators. RESERVE alone persists nonreused locators/keys/owner generation,
fences the objects/ancestors/aliases and manifest/tree, and reserves one receipt
slot including an early ABORT. PREPARE requires RESERVED. UNKNOWN ABORT allocates
nothing. COMMIT_REQUIRED is durable before OWNER COMMIT. Retired data and roots
remain protected and consume permanent profile capacity.

`checkpoint.c` checks OWNER's versioned CIUKIOCP snapshot codec: 160-byte header,
112-byte sorted full-map records (including retired roots), and length-prefixed
canonical request/reply pairs for the latest 256 terminal receipts. Header fields
are version/header/counts at 8/12/16/20, SID at 24, volume/floor/accounts G at
40/48/56, database digest at 64, committed/reserved owner generations at 96/104,
permanent key/locator watermarks at 112/120, and ACCOUNT G/uid watermarks at
128/136 (zero padding through 160). ACCOUNT verifies maps, results,
generations and hashes before publishing its protected marker. The exact
192-byte pending request/watermark record is first journaled as
`owner.checkpoint.pending` after the snapshot is flushed and before sending
OWNER CHECKPOINT. Recovery replays that exact request, durably publishes the
matching `owner.checkpoint` marker, completes COMPACT, and durably removes the
pending journal before admitting account changes. OWNER CHECKPOINT
retains the previous store; COMPACT requires that durable marker before installing
its floor and trimming prefixes. Recovery completes the same pair, including an
interruption after floor publication but before trim. G<=floor cannot execute,
even with changed request bytes; STATUS returns CHECKPOINTED. The real k02 adapter
must share/bind this private snapshot codec; no kernel owner store is delivered
here. `recover_orphans` aborts reserved batches lacking an ACCOUNT intent.

`enrollment.c` durably stages a protected source, confirmed plan, old-id/new-uid
map, provisional catalogue and selected verifiers. Changed plans retire prior
uids/attempts and reserve a fresh G. Imported old secrets, including short ones,
are verified only here; blank/fresh records and recovery 500 require an empty old
secret plus the confirmed gate. Every replacement must satisfy the password rule
(fx-accounts2: 0..127 bytes of printable UTF-8, blank allowed; `account_rules.h`).
Only the complete batch enables accounts. `enrollment_authorized` requires the
confirmed protected workflow and no conflicting ordinary session. user-02 owns
actual source protection/removal, destination relocation and UI confirmation.

`protocol.c` accepts contiguous CSC1 fragments of at most 192 bytes, 8192 per
logical body, one exchange/link and eight globally. The channel boundary rejects
attachments. `exchange_begin` spends request ids at first server admission;
CANCEL=14 returns 1 only with proven pre-dequeue queue removal, otherwise 0
(irrevocable-or-unknown). Neither result undoes a prior same-id operation. Reply
delivery rechecks the original link/request and keeps its subject until final
drain; stale replies cannot reach a reused fd/session. All temporary secrets,
worker buffers and allocated snapshots are wiped before release.

ACCOUNT accepts no client environment/stdin/settings/fds. LOGON/k01 generates
LC_ALL=C, validated committed TZ, CIUKI_PROFILE_SETTINGS and purpose-specific
launch/descriptor labels. PROFILE uses the actual committed owner root, adds
`/Documents` for home and returns `/Programs/terminal`; it never infers a root
from uid. Ordinary/Guest callers get their own mapping, administrators and
retained LOGON/ACCOUNT roles may query others. The main contract governs policy.

H03/H10 link production code with faulting boundary adapters, independent Python
wire/PBKDF2/hash oracles, >2048-result/owner-window streams and persistence-cut
fixtures. RUS retains the unchanged G32 regression. Exact results, research and
remaining integration work are in `build/codex/sec-user01-report.md`.
