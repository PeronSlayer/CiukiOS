# User security: kernel enforcement contract

Reconciled 2026-10-26 after running `date`; inspected worktree HEAD:
`7f31324b8f2099ee8ade98b3601b12e25857e058`. Authority:
[sec-kernel](../directives/sec-kernel.md),
[sec-contract](../directives/sec-contract.md) and the binding
[lead answers](../directives/sec-lead-decisions.md). M-Q1..M-Q7 identify
model answers; K-Q1..K-Q8 identify kernel answers. This specifies future
implementation, not delivered security. The coordinated
[Implementation plan](user-security-contract.md#implementation-plan) is the
single directive/dependency plan for both halves. No source or public header
changes accompany this document.

## Decisions and precedence

K1. The owner's real-user decision supersedes G32's profile-only security,
Cancel-to-default logon and the Windows 9x model for users/security only.
Native processes, Win32 processes and DOS VMs all operate under kernel-owned
credentials. There is no anonymous desktop when authentication is cancelled.
Drivers, scheduling, storage durability and the V86/DPMI architecture retain
their existing contracts.

The following shared decisions reproduce the lead's directive:

- Identities: 32-bit user ids. 0 = SYSTEM (kernel, boot services, the logon/account service); 500 = CiukiAdministrator; 501 = Guest; 1000 and up = ordinary accounts (CiukiUser or the Setup user is 1000). Ids are never reused.
- Groups (NT well-known RIDs as numbers): 544 Administrators, 545 Users, 546 Guests. Account types shown to the user: Administrator (544+545) and Standard/Limited user (545); Guest (546).
- Each process carries an immutable credential record {uid, group set, session id, flags}; children inherit it; only SYSTEM (the logon service) can create a process with a different credential. No setuid binaries. Administrators run with full administrator rights (Windows XP model, no UAC split token). A "Run as administrator" credential prompt may come later and is out of scope unless the contract finds it needed for installers.
- FAT32 has no ACLs (Windows XP on FAT32 has no file security at all); CiukiOS enforces a **kernel path policy** on its own volumes: rules by path prefix plus owner metadata for profile trees, stored in a SYSTEM-only place. Windows XP default NTFS permissions are the model for what Users/Administrators/Guests may do in the root, Windows/System, Program Files, Documents and Settings (Profiles) and settings directories.
- Account database: SYSTEM-only (path policy), salted PBKDF2-HMAC-SHA-256 verifiers as in G32 (re-tune iterations for a Pentium III if needed and say why), recoverable locking (no stale lock can block management).
- Physical access is out of the threat model (a FAT32 disk is readable from another OS); no disk encryption, no network authentication in this step.
- Existing per-binary "authority" mechanisms (`docs/design/execution-abi.md`, CIUKI_*_AUTHORITY, `--authority-fd`) are inputs: map each to the new model (admin-only, SYSTEM-only, or per-user) rather than keeping two parallel systems.

The binding account defaults are:

| Installation | Accounts and authentication |
| --- | --- |
| Ready-made image, including raw/QEMU/VirtualBox/VMware distribution | Initially CiukiUser uid 1000, Administrators+Users, empty password, direct logon only as the sole enabled interactive account. A1-1 permanently retires this exception by setting a password before another account may be enabled or CiukiUser renamed/demoted (A2-7). |
| Setup installation | Mandatory custom user uid 1000, first administrator; no CiukiUser. Setup asks for the CiukiAdministrator password. |
| Both | CiukiAdministrator uid 500 is built-in, disabled and hidden normally; Safe Mode exposes its password-authenticated recovery logon, or an administrator explicitly enables it. Guest uid 501 exists, disabled by default. |

K2. Four authorization classes are used below: anyone, own-session,
administrator and SYSTEM. "Anyone" means any live process already admitted
by the kernel, including an authenticated Guest; it does not create a logon
route. "Own-session" additionally requires a live matching session and the
specific descriptor/process/VM ownership stated in the row. Sharing a uid
alone never grants control of another session. Administrator means uid 0 or
membership in 544; uid 500 has full administrator rights, not uid 0 rights.
SYSTEM means uid 0 executing a trusted boot/service operation. These are
authorization predicates, not four interchangeable tokens or a blanket
hierarchy overriding device ownership, read-only media or session isolation.

K3. Remove executable-name grants as a source of privilege. Identity decides
administrative rights. A display/input grant or accepted service endpoint
still identifies the actual owner of an exclusive resource; it cannot
increase the holder's credential. Protected service images are started by
PID 1 with explicit noninheritable kernel roles. Public spawn of even the exact same path cannot
manufacture a role. No compatibility fallback may reinstate a former grant.

K4. Kernel enforcement is mandatory for all volume access. Native libc or
desktop disabling a button is not enforcement. Shared VFS entry points need
an explicit retained subject, and operations performed by workers retain
the originating subject. A missing subject on a user-reachable path denies
access; it must never silently become SYSTEM.

K5. One interactive console session is active at a time in this step.
There is no fast user switching, network logon, impersonation API, UAC,
arbitrary ACL editor, executable setuid bit or unrestricted chown/chmod.
Administrative installers can run after logging on with an administrator
account. A credential prompt is not required to make that path work.
Limited users may install into their writable profile; machine installs
must fail access checks rather than elevate automatically.

Round 1: A1-1..A1-11 in the final Decisions table implement
[Lead amendment 1](../directives/sec-contract.md#lead-amendment-1-2026-10-26-1145-cross-review-round-1).
The main half's final delta lists all interfaces changed since 3ddc9de88 for the
already running sec-k01/sec-user-01 implementations. The three original ABI
records keep their sizes/offsets; operations 8..14 and three new records make
launch, secure console and role-bound connections explicit.

Round 2: A2-1..A2-8 in the final Decisions table apply
[Lead amendment 2](../directives/sec-contract.md#lead-amendment-2-2026-10-26-1245-cross-review-round-2).
The main half freezes the complete challenge relay, durable account STATUS,
OWNER-resolved staging/checkpoints, password-first replacement and PROFILE query.
Below, two epoch fields in the launch record and three fields in the console
record replace reserved words without changing record sizes; role routes and
SERVICE_CANCEL semantics are amended relative to f3b388722.

## Primary research and comparison

These sources were consulted on the contract date. General API pages describe
mechanisms; their modern defaults are not treated as XP installation defaults.
Each numbered conclusion below is followed by the CiukiOS decision it informs.

| Ref | Primary source and finding | Decision |
| --- | --- | --- |
| R1 | Microsoft [well-known SIDs](https://learn.microsoft.com/en-us/windows/win32/secauthz/well-known-sids) distinguishes account RIDs, builtin groups and logon identities. | Use the lead's numeric uid/group assignments. These numbers are not complete Windows SIDs and uid 0 is not RID 500. |
| R2 | Microsoft [access tokens](https://learn.microsoft.com/en-us/windows/win32/secauthz/access-tokens) associates user, groups and logon identity with processes; [privilege constants](https://learn.microsoft.com/en-us/windows/win32/secauthz/privilege-constants) distinguishes system privileges from object rights. | Immutable process credentials; separate resource ownership from administrator membership. No thread impersonation in this step. |
| R3 | Microsoft's [MS02-064 XP root baseline](https://learn.microsoft.com/en-us/security-updates/securitybulletins/2002/ms02-064) permits root folders and creator ownership; root file creation is inherited below root. | M-Q7 adopts creator-owned root folders and explicitly extends the rule to root files for old installers. Protected anchors/other owners are not writable. |
| R4 | Microsoft [gaming with least-privileged accounts](https://learn.microsoft.com/en-us/windows/win32/dxtecharts/gaming-with-least-privileged-user-accounts) gives XP NTFS folder defaults, FAT32's lack of security, read-only HKLM and per-user HKCU storage. | Protect OS/program paths, permit own profile data, provide explicit shared documents, and enforce the policy on FAT ourselves. Games patch machine installs as administrator. |
| R5 | Microsoft [registry key security](https://learn.microsoft.com/en-us/windows/win32/sysinfo/registry-key-security-and-access-rights) checks requested key rights and inherits key security from the parent; [registry structure](https://learn.microsoft.com/en-us/troubleshoot/windows-server/performance/windows-registry-advanced-users) distinguishes HKLM, HKU and HKCU. | Authorize each registry operation against its authenticated client and namespace; protect entire hive backing files against bypass. |
| R6 | The Microsoft [Windows XP Security Guide, chapter 3](https://learn.microsoft.com/ko-kr/security-updates/security/20213971), retained in Korean with English policy names, assigns shutdown to Administrators+Users and clock/driver/volume maintenance to administrators in its client configurations. These are configuration recommendations, not proof of every XP default. | Allow local interactive shutdown/restart; reserve machine configuration and maintenance for administrators. |
| R7 | Microsoft [SetTimeZoneInformation](https://learn.microsoft.com/en-us/windows/win32/api/timezoneapi/nf-timezoneapi-settimezoneinformation) explicitly requires SeSystemtimePrivilege on XP/2000; the separate time-zone privilege applies to later Windows. | Both system clock and system time zone require administrator. Per-process TZ conversion can remain unprivileged. |
| R8 | Microsoft [format/eject removable media policy](https://learn.microsoft.com/en-us/previous-versions/windows/it-pro/windows-server-2012-r2-and-2012/jj852171(v=ws.11)) includes XP and distinguishes use of media from format/eject rights; [media-burning device permissions](https://learn.microsoft.com/en-us/windows/win32/imapi/providing-user-permissions-for-media-burning-devices) identifies XP's extra device permissions. | Ordinary file use is per-session. Formatting/raw snapshots require administrator. Allow safe removal/tray use to the local session as an explicit CiukiOS usability choice. No media-burning permission is implied. |
| R9 | Microsoft [KB814777](https://learn.microsoft.com/en-us/troubleshoot/windows-client/windows-security/access-computer-after-administrator-disabled) documents Safe Mode access to a disabled local administrator in its server/RIS scenario. [Advisory 906574](https://learn.microsoft.com/en-us/security-updates/securityadvisories/2005/906574) explains XP Guest/ForceGuest network behavior. | Follow the owner's explicit CiukiAdministrator/Guest defaults, not an assertion that every XP edition disabled Administrator or that Guest visibility is equivalent to network authentication. |
| R10 | Microsoft-authored XP Resource Kit [Authentication Policy Options](https://flylib.com/books/en/2.922.1.130/1/) (mirror) states that Local Security Policy workstation lockout is disabled by default. | K-Q6 fixes no persistent lockout plus the model's one-second backoff. No exact XP template parity is required. |
| R11 | The Open Group [getuid, SUS Issue 6](https://pubs.opengroup.org/onlinepubs/009695399/functions/getuid.html) returns the calling process's real uid; [access](https://pubs.opengroup.org/onlinepubs/9699919799/functions/access.html) explains why prechecking a path cannot authorize a later operation. | Real/effective ids coincide; authorization belongs inside the actual operation. The getgroups reference was inaccessible (HTTP 403); its planned wrapper contract is specified below without claiming a new POSIX conformance level. |
| R12 | [RFC 8018 sections 4 and 5.2](https://www.rfc-editor.org/rfc/rfc8018.html) specifies salt/iteration parameters and PBKDF2. | Keep G32's algorithm and 10,000 iterations pending target measurement; do not lower cost based on a host benchmark. |

The owner's Windows 98 Resource Kit was read only at
/home/peronslayer/Desktop/CiukiOS/build/rskt: wrkc07_3.htm:10–54 describes
default/named profiles and User.dat; wrkc18_2.htm:10–24 distinguishes local
and network logon. It supplies G32 baseline context only. No book text or
private media is imported. DOS remains a V86/DPMI guest with VMM file
arbitration, not Windows NT NTVDM.

Research limits are explicit: no factory XP security-template dump was
available here. Exact HKU subkey exceptions, XP lockout defaults and
edition-specific Welcome-screen filtering are not inferred from a modern
Server page or community answers. The owner already fixes CiukiOS's logon
behavior. K-Q6 closes these historical-template gaps as nonblocking: the
normative access matrix documents CiukiOS choices rather than exact XP parity.
The Microsoft-authored XP account/Welcome material and lockout evidence in the
main contract's R3/R4/R8 were rechecked during reconciliation. Microsoft
[logon-screen shutdown policy](https://learn.microsoft.com/en-us/previous-versions/windows/it-pro/windows-server-2012-r2-and-2012/jj852274(v=ws.11))
distinguishes client logon-screen power from authenticated user rights; K-Q8
explicitly admits Guest too. [NIST's historical password guidance](https://pages.nist.gov/800-63-3/sp800-63b.html#memsecretver)
is identified as superseded; the approved 8-63-byte bound is a CiukiOS choice.

Round 2 rechecked Microsoft [desktops](https://learn.microsoft.com/en-us/windows/win32/winstation/desktops),
[access tokens](https://learn.microsoft.com/en-us/windows/win32/secauthz/access-tokens)
and [cancellation](https://learn.microsoft.com/en-us/windows/win32/fileio/canceling-pending-i-o-operations).
Only one input domain is active; process identity must accompany work; requesting
cancellation does not itself prove a cancelled result. The exact epochs and
best-effort transport/durable ACCOUNTS STATUS distinction below are CiukiOS
choices. See main section 2.1 for source scope, POSIX fetch limitations and the
current inode counter's unsuitability as an owner locator.

### Repository evidence

File:line references identify the inspected baseline, not future locations.
Read ranges were selected using rg and sed, with no Semble.

| Area | Current implementation and gap |
| --- | --- |
| Process identity | src/kernel/include/ciuki/process.h:35–87 carries pid/ppid/pgid, personality and capability booleans but no uid/groups/security session. src/kernel/proc/process.c:64–101 prepares a child; :126–154 inherits descriptors. A process group is not a security identity. |
| Trusted launch | src/kernel/proc/supervisor.c:136–170 installs mixer/tasks/service authority; :181–207 grants DOS/program/network/DHCP/time/recovery booleans by parent and exact path. Public spawn repeats delegation at src/kernel/proc/spawn.c:363–365. These are to be replaced, not supplemented with uid checks that leave the old escape route active. |
| Common syscall entry | src/kernel/core/syscall.c:142–200 routes native, DOS and Win32 operations. src/kernel/proc/syscalls_file.c:323–365 performs native pathname work; :367–505 routes devctl and fd work. Checking only call 29 misses DOS, Win32, existing descriptions and workers. |
| Native and legacy names | src/kernel/proc/posixpath.c:356–379 validates native names; :453–510 resolves entries and dot components. src/kernel/fs/vfs.c:1647–1662 resolves DOS-style volume paths; :1669 begins open/create. Both namespaces must use the same resolved policy identity. |
| Existing write restriction | src/kernel/proc/fdtable.c:99–105 blocks Win32 writes under C:/System by personality; :314–315 checks that and volume write state. It is neither per-user security nor sufficient protection for other frontends. |
| Raw disk | src/kernel/fs/disklease.c:221–246 admits a nonboot partition editor without a user-role test; :438–459 permits reads without authorization. src/kernel/drivers/disk_dev.c:10–13 passes pid/Setup flag only. Both are explicit security migration items. |
| Maintenance/media | src/kernel/drivers/media_dev.c:137–176 routes format/conversion/defrag from a /dev/media fd with no uid check. Recovery uses path-delegated recovery_capability at src/kernel/proc/syscalls_recovery.c:20–59. |
| Time/network/power | src/kernel/proc/timezone.c:288 checks time_capability; src/kernel/net/lwip/syscalls.c:227–250 checks network/DHCP capabilities. src/kernel/core/power.c:417–423 identifies desktop/Setup; :515–540 makes EVENTS public and POLICY owner-only, unlike the older contract's blanket restriction. |
| DOS | src/kernel/vm/dosvm_client.c:300–365 separates image/game/save queries from management; src/kernel/vm/dos_file_vm.c:99–106 attaches a VM table to native storage; :421–432 routes raw guest sectors through its private logical volume. Guest PSP/VM lock-owner ids are not user credentials. |
| Win32 | src/kernel/proc/win32/syscall.c:30–75 dispatches all families under global call 96. src/kernel/proc/win32/service.c:45–57 delegates service roles by exact path. src/kernel/proc/win32/system.c:21–26 restricts memory copying to self. These narrower checks stay narrow. |
| G32 | apps/desktop/users_io.c:61–75 stores users.dat and an exclusive lock file under /system/settings; :81–101 derives/verifies and saves it. apps/desktop/users.c:135–153 maps profiles to /Windows/Profiles/u%08x or the shared default. The desktop currently owns the verifiers; that responsibility must move to SYSTEM. |
| Native registry | docs/design/registry-contract.md:47–58 places all persistent roots under /System/Registry; :95–128 uses recoverable replacement but requires a single writer. A shared Users.reg or Desktop.reg cannot safely hold private writable user data. |
| Win32 registry | docs/design/win32-personality-contract.md:786–807 specifies one USER.CRG/HKCU=.DEFAULT. docs/design/execution-abi.md:2233–2245 authenticates a service peer PID. A username or uid in request bytes must never choose the effective hive. |
| Setup | docs/design/cd-setup-plan.md:336–384 supplies noninherited Setup leases, :759–777 Setup metadata authority, :798–807 Setup-only CD boot. Account provisioning must precede exposure of the first interactive desktop. |

Contract references read before source inspection:
[execution ABI](execution-abi.md),
[VFS/storage](vfs-storage-contract.md),
[unified DOS](unified-dos-contract.md),
[Win32 personality](win32-personality-contract.md),
[registry](registry-contract.md),
[users/logon](users-and-logon.md) and
[CD Setup](cd-setup-plan.md).
Their old security statements are superseded only as listed here. In
particular, the old execution-ABI display amendment incorrectly said "Call
101"; this reconciliation corrects it to W32_DISPLAY under call 96, matching
abi.h:769 and proc/win32/syscall.c:73–74. The distinct new SECURITY call 101
follows the allocation rule; it does not rename or move the Win32 transport.
The "90 reserved ENOSYS" prose at lines 2678–2683 is also superseded by the
implemented call-90 amendment at lines 2725–2733.

## Process credentials, sessions and trusted services

### Credential lifetime

Each process MUST retain one immutable credential value before publication:
uid, primary group, bounded sorted unique supplementary group set, security
session id and kernel-validated flags. Eight group slots are fixed;
group-set overflow is an error, never truncation. An ordinary administrator
has primary gid 545 and groups 544+545; standard users have 545; Guest has
primary/group 546. SYSTEM has uid/gid 0 and the explicit SYSTEM predicate.
Admin status is derived from group membership, never a caller-supplied flag.
The kernel must reject uid/group combinations reserved for builtin accounts
when creating ordinary logon sessions.

proc_prepare, public spawn, Win32 CreateProcess, loader helpers, DOS launch
workers and every native thread MUST receive the same originating credential.
The record may be held by reference internally; refcounts must not wrap.
An exec replacement retains the credential and session and drops service
roles/privileged descriptors unless SYSTEM explicitly re-establishes a trusted
service. The current native ABI has spawn but no public exec syscall; this
rule also applies to libc's implementation and any future exec entry.
Orphan adoption by PID 1 changes ppid, never credential or session.

Only the kernel-established SYSTEM LOGON role may use the frozen
SPAWN_CREDENTIAL operation. It prepares a
new unpublished child with the selected live session's immutable credential,
checks executable access as that child, sanitizes cwd/environment/stdio and
descriptor sources, reserves resources, then publishes atomically. It MUST
NOT rewrite an already running process's uid or give a live process a token
setter. Failure publishes neither a PID nor transferred handles. A normal
parent cannot supply alternate credentials in spawn flags, environment,
argv, PE parameters, guest memory, inherited descriptors or RPC data.

Cross-credential spawn MUST discard all caller descriptors by default,
including 0–2, cwd and service links. Only explicitly created safe stdio,
same-session application channels and copied nonsecret launch data may enter
the child. An account-service database fd, writable system file, raw-disk
lease, input/display grant or SYSTEM endpoint can never be inherited through
this path. PID 1 bootstrap assigns sealed service roles; session desktop/w32srv launch
uses the explicit SESSION_LAUNCH operation below, never an arbitrary executable
path or a role inherited from a parent.

Account role/password changes update the database for future logons.
Existing credentials remain immutable. Role/type changes, disablement and
deletion of the active account return EBUSY before writes; log off first, then
retry. SYSTEM session termination handles crash/recovery, not in-place token
editing. This adopts the model half's conservative active-account rule (M-Q3).
Password change alone need not revoke the owner's active session. Only SYSTEM may add/remove groups in the database;
the service accepts such management requests only from an administrator.
A user changing their own password must authenticate the old password.

### Sessions and logoff

Session 0 is reserved for boot and SYSTEM services. A monotonically allocated
nonzero 32-bit id identifies each logon during a boot; it is unrelated to
PGID, VM generation or the joystick boot discriminator. It is never reused
during that boot. Exhaustion returns EAGAIN. Only one console session may be
ACTIVE; bounded provisional/closing records may coexist. Persistent uid
allocation and its high-water mark survive deletion/restart and fail with
ENOSPC at exhaustion, without wrapping or recycling ids.

After account/password verification, ACCOUNT sends a retained-link result to
LOGON, which creates the session and uses SESSION_LAUNCH/LAUNCH_POLL for its
desktop and w32srv. Only LOGON may create/spawn/end sessions or hand off the
secure console; uid 0 alone does not qualify. The logon
UI and account service are separate from that desktop. A child of an
administrator is an administrator automatically, including an installer.
A standard user's child remains standard even if named setup, control or
w32srv. Ready-image autologon uses the same session path with CiukiUser's
explicit empty-password verifier and persisted autologon choice, only while it
is the sole enabled interactive account. A1-1 in the main contract permanently
retires this exception when its password is first set (A2-7); enabling another
account while it is blank/enabled is refused, including Guest. Replacement is
password-first through ordinary single-target operations, never an atomic swap.
Reboot never restores retired autologon.

Logoff retains G3's application save/veto protocol:

1. The desktop queries only applications in its session. A veto keeps the
   session ACTIVE; no user/profile binding changes yet.
2. After confirmation SYSTEM changes the session to CLOSING under the session
   lock. New spawn, service links and new user I/O for that session are refused.
   The kernel snapshots all session members, including detached/orphaned
   children, native threads, Win32 processes and DOS VMs.
3. Stop execution, revoke input/display/presentation leases, destroy queued
   attachments and cancel waits. Drain already issued I/O using the storage
   deadline/quarantine rules, then close descriptions and release locks/maps.
   Service replies arriving after closure are discarded using the session id
   and retained generation. No descriptor or mapping is rebound to the next user.
4. SYSTEM services finish already accepted bounded saves tagged to the old
   session, flush that user's settings, then retire their peer links/hive state.
   A failed save is reported; it does not resurrect user execution or change
   the destination uid. The secure UI takes exclusive input/display as soon as
   CLOSING begins.
   Only after teardown is complete does the session become DEAD and the UI
   permit a fresh logon; it never leaves a draining desktop in control.

No wait for a client or disk may hold the session lock. Closure is idempotent.
An issued write may complete to its original object during draining; there is
no false promise of undoing committed disk bytes. If a device cannot be
fenced, retain its buffers and deny a new interactive session until containment
is established. Error/status is recoverable, never a new panic.

#### Forced session end and contained leftovers (fx-sessionr3 amendment, 2026-11-20)

This amends step 4's last sentence ("Only after teardown is complete...") and the sec-k07 note
under the secure-console transition table. Windows 98 ends the programs of a logoff that do not
end by themselves (ExitWindowsEx: WaitToKillAppTimeout 20000 ms, then HungAppTimeout 5000 ms;
docs/validation/fx-reboot-busy.md) and frees what an ended Win32 program owned (Resource Kit
ch. 25). CiukiOS keeps that bounded end but never trades containment for it:

1. **Deadlines.** T is the moment the session entered CLOSING. At T+20 s the kernel kills every
   member still LIVE or PREPARING (SIGKILL) and re-interrupts every thread of a STOPPING member
   that is still inside a kernel call: its word wait is cancelled and a blocked task is made
   runnable again, so a wake-up lost before the thread blocked is repeated. At T+25 s the end is
   *forced*.
2. **A forced end does not skip containment.** The session stays CLOSING until all of these hold:
   (a) the console fence is complete: no restore or present lease of the session is pending, and
   a failed fence keeps the neutral kernel-owned screen and the session CLOSING
   (SECURE_ENTER rule above; point 6); (b) no member is LIVE or PREPARING and no child is under
   construction; (c) every DOS VM of the session is contained: its guest is stopped (state
   STOPPING or DEAD, guest task ended), it does not own the full screen, its input focus is
   withdrawn and its binding is marked revoked, so the owner's in-flight call releases it when
   it returns and no later call, Alt+Enter or full-screen entry can reach it. A VM still being
   created has its boot cancelled: `dosvm_boot` re-checks the cancellation and the identity's
   liveness with interrupts off at the commit to BOOTING, so no guest of an ended session ever
   starts or takes the input focus.
3. **Leftovers that may outlive DEAD**, after a forced end only:
   - L1: a member process in STOPPING whose thread is still inside a kernel call. Its subject is
     revoked (no authority check passes) and it can never return to user mode. Every user-domain
     grant description of the session it holds is detached at the DEAD transition, whatever its
     owner pid, so it holds no console grant and cannot block the next session's launch. PID 1
     repeats the interruption of its in-call threads about every 5 s.
   - L2: a contained DOS VM (point 2c), including one still inside its creating call, whose
     address space, private disk overlay and binding wait for the owner's in-flight call to
     return or for a retryable destroy.
   - L3: Win32 session objects tagged with the dead session id that are still referenced.
     Session ids are never reused, so they match no later credential.
   The subject references of L1 (the process) and L2 (the VM's identity) keep the DEAD session
   record, one of the `CIUKI_SECURITY_SESSION_MAX` slots, until they go. Nothing else may
   outlive DEAD.
4. **Accounting.** At the DEAD transition of a forced end the kernel records one leftover entry
   (session id; processes, DOS VMs and Win32 objects left) and counts the forced end. PID 1
   repeats the drain of every entry on its passes; an entry whose three counts reach zero is
   cleared. If the entry table is full the forced end is not tracked and an overflow flag is
   set; it stays set until restart. `secure_console_stats` exposes the forced ends, the
   outstanding entries and their per-kind sums, the overflow flag, the entries released, the
   logons refused and the logons delayed. A query about a DEAD or unknown session (the
   power-end drain, for example) never creates a drain record.
5. **Admission.** There is no reserved slot. Besides EBUSY while any session is ACTIVE or
   CLOSING, a new interactive session (SESSION_CREATE and the interim bootstrap):
   - is refused with ENOSPC, "restart required", when leftovers are the cause: the overflow flag
     is set, the outstanding leftovers reach a limit (8 entries, 8 processes, 2 DOS VMs = half of
     `DOSVM_LIMIT`, 1024 Win32 objects = one eighth of `W32_OBJECT_MAX`), or there is no free
     session slot and every DEAD record in the table is held by a leftover;
   - answers EBUSY when there is no free slot because ordinary holders still reference DEAD
     records (a DOS identity being released, a channel peer, a settings store). These go away
     by themselves; LOGON retries EBUSY within its create window and shows no restart message.
   The refusal lasts until PID 1 clears enough entries or the machine restarts. LOGON shows the
   restart-required message (English and Italian) only for ENOSPC, on the trusted logon screen
   whose top bar keeps Turn Off Computer with Restart and Shut Down, and never starts a desktop
   for that logon.
6. **The neutral picture of an orphaned present lease.** When a full-screen lease outlives its
   desktop, the kernel returns the display itself and releases the lease (and with it the
   fence) only after a neutral picture is proven inside the recovery transaction, while the
   switch is held: a direct-colour graphics mode is filled black by the CPU and read back; a
   palette mode, a banked mode (its mapping is a RAM shadow) or a read-back that stays non-black
   is no proof, and the recovery goes at once to VGA text, whose notice the CPU writes and reads
   back cell by cell. The old desktop's mode is never set under a later desktop. What the user
   sees and can do:
   - graphics proven: the black frame, then LOGON's trusted screen (Welcome, with Restart and
     Shut Down in its top bar);
   - text proven: the kernel's notice, in English and Italian together (the kernel has no session
     language at this point and reads no settings inside the transaction), saying that the
     session has ended, graphics could not be restored and the computer must be restarted with
     its power or reset button; no program draws or reads input meanwhile;
   - nothing proven (even VGA text fails): the fence stays for good. The display hardware keeps
     whatever it last showed, no program can draw, all input stays in the trusted domain and
     LOGON remains in "Logging off". The only way out is the computer's power or reset button,
     as with any display the firmware cannot drive. The kernel retries the return every 5 s and
     releases the fence if a later attempt proves a picture.

Lock-screen operation does not mint a new credential or session: SYSTEM
owns the secure input/display transition and verifies unlock credentials.
An untrusted desktop overlay alone is insufficient protection.

### Queries and IPC subjects

QUERY_SELF returns the complete public immutable credential. libc supplies
32-bit uid_t/gid_t, getuid=geteuid=uid and getgid=getegid=primary gid.
getgroups(0,NULL) reports the required supplementary count; a negative or
insufficient count fails EINVAL without partial output. The supplementary
list includes the primary gid and is sorted: SYSTEM [0], administrator
[544,545], Standard [545], Guest [546]. Identity
setters are unsupported/EPERM, including requests from administrator uid 500;
they do not become setuid gateways.

Win32 OpenProcessToken/GetTokenInformation/CheckTokenMembership must query
the kernel credential, not an advapi32 or desktop cache that a process can
edit. TokenUser, TokenGroups and session queries are read-only views; requests
to create/assign/adjust credentials are refused. A query token handle is not
an authority transferable to CreateProcessAsUser. The SID/token facade and
privilege view below are frozen with the transport under K-Q2/M-Q3; they cannot change credentials.

QUERY_PROCESS permits an administrator to query other non-SYSTEM processes,
or a process to query its own uid in its own session; SYSTEM can query all.
It returns no password material, environment, command line or file contents.
QUERY_PROCESS on protected PID 1/services requires SYSTEM. Public process
summaries and direct QUERY_PEER on an owned broker link may disclose only the
public SYSTEM credential, without private process details. Regular process listings remain bounded public diagnostic summaries; private
module paths/registers/socket ownership details are filtered as specified below.

Kernel-created IPC links retain the actual peer process and credential/session.
The service can query the link's peer; it must not re-resolve a stale PID after
an asynchronous wait or trust a uid/session in the request. Channel sender_pid
is already overwritten by the kernel (execution-abi.md:1458–1475); preserve
that guarantee. Link closure or session revocation cancels pending work.
SYSTEM brokers carry an explicit immutable request subject to VFS/registry
checks. This is internal request attribution, not thread impersonation or
a user-settable credential handle.

SYSTEM boot/service images, their manifests/configuration, loader seeds and
search paths MUST be protected from administrator replacement through an
indirect route; otherwise an administrator could run arbitrary code as uid 0.
The smallest sealed list includes kernel/loader boot inputs, logon/account
service and security/registry brokers. General application installation remains
administrator-writable. Updating sealed components is a separate SYSTEM-owned
maintenance transaction, never an arbitrary-path account-service RPC.

## Filesystem path policy

### Identity and evaluation

This is a CiukiOS policy over FAT12/FAT16/FAT32 volumes, not an on-disk FAT
ACL or NTFS security descriptor. The system-volume binding uses the mounted
volume identity, not the text "C:" alone. Every /mnt/drive alias, POSIX path,
DOS drive mapping and Win32 path resolves to the same mount/object policy.
Additional fixed volumes are managed data volumes with the same creator-owner
root rule (K-Q3), never aliases that shed the system volume's protection.
Existing ordinary entries without owner records are public-readable and
administrator-writable; new Standard-created root files/folders require a
committed owner record. Missing/corrupt managed metadata denies new root
creation and access to ownership-classified data; it cannot relax policy.

Authorize the resolved object/parent and operation under the existing VFS
namespace synchronization. Prefixes consist of canonical path components
resolved through the filesystem's pinned case comparison, with component
boundaries. "/Systematic" is not "/System". LFN and its 8.3 alias resolve to
the same short-entry identity and policy label; never authorize an input
string such as PROGRA~1 independently. "." and "..", relative cwd, redundant
separators and native drive mounts follow the actual resolver's parents.
Win32 trimming of trailing dots/spaces happens before resolution; native
rejection of those names stays unchanged. Invalid UTF-8 or malformed LFN
chains fail lookup; no permissive fallback or locale-dependent folding.

Check traversal of each real directory before following the next component,
including "..". Do not collapse "other-user/../mine" before checking access
to other-user. Imported aliases, non-ASCII case pairs, trailing-dot Win32
paths and native /mnt aliases must agree. No symlink, junction or alternate
data stream is added here. If later introduced, it must enter this same
resolved-object authorization pipeline before being exposed.

The policy is a bounded component trie/sorted prefix table with inherited
labels cached on resolved nodes. Never allocate an ACL per regular file or
walk the entire on-disk profile tree at every open. Policy updates invalidate
labels by generation. Existing references retain mount/media generation
and the original object identity; deletion/reuse of a FAT directory slot
must not retarget a retained reference.

### Rule table

Paths below use the native system-volume spelling. G32's numeric profile
layout is the canonical new PROFILE(uid) = /Windows/Profiles/u%08x (K-Q1).
Imported numeric roots may retain their old spelling through explicit
old-id -> new-uid owner mapping; no suffix is an authority or alias for 500/501.
"Read" includes lookup/stat/enumeration and loading executable bytes when the
object is executable by existing format rules. "Modify" includes create,
write, delete, rename, truncate, attributes and timestamps, subject to the
separate parent rules. All ordinary accesses still obey FAT read-only bits,
share/range locks, mount state and the device lease rules.

| Prefix / object | Standard Users | Guest | Administrators | SYSTEM / special rule |
| --- | --- | --- | --- | --- |
| Every managed fixed-volume root | Read; create new ordinary files and folders, creator full control; other Users read/execute | Read only | Full ordinary-data control | M-Q7/K-Q3: commit creator metadata before publication; sealed installed anchors cannot be replaced. |
| /Windows, /Windows/System, /Windows/System32, /Windows/Fonts | Read | Read | Read/modify application/shared files | More specific sealed/security/profile rules win. No global writable TEMP exception. |
| /System and /Programs, /Program Files, Common Files, bundled game binaries | Read | Read | Read/modify ordinary program content | Protect the sealed executable/boot-input subset separately. K-Q4 replaces the extra Win32 all-C:/System write denial with this common prefix policy; F5 builtin-store protections remain. |
| Kernel/boot inputs, SYSTEM service images and security policy manifests | Read executable/nonsecret content only | Same | Read only | SYSTEM maintenance only; path ancestors cannot be renamed or replaced. Includes files consumed as privileged code/configuration during the next boot. |
| /System/Security, account verifiers, owner map, security journal/backup/temp/locks | No access | No access | No direct access | SYSTEM only. Parent enumeration must not disclose file contents; account management uses the authenticated broker. |
| /Windows/Profiles container | Enumerate nonsecret account directory names, traverse only an allowed profile | Same | Read | SYSTEM creates/removes/relocates profile root anchors. A user's name is not their ownership proof. |
| PROFILE(uid), including Documents, Desktop, Favorites, Start Menu, application data, settings and Temp | Owner read/modify; others no access | Only Guest's own profile | Read/modify other profiles' ordinary data | SYSTEM maintains root ownership. Security subtrees remain SYSTEM-only even to a profile owner. |
| Default profile template | Read only | Read only | Read/modify template data | SYSTEM creates each private profile by copy under its new owner. The template never creates an anonymous session. |
| All Users/common Start Menu and desktop | Read | Read | Read/modify | Shared executable launch configuration cannot be changed by ordinary users. |
| /Programs/Installers and bundled desktop reference anchors | Read/execute | Read/execute | Read/modify | Protected installer namespace and ancestors, absolute shortcut target/cwd, no user DLL planting; main section 8.3 inventory and sec-user-02 build migration. |
| /Documents (legacy default/shared documents) | Read/modify shared data except protected presentation anchors | Read only | Read/modify | Explicit shared-data choice; never the automatic private Documents path for uid 1000. No SYSTEM service executes code/configuration from here. K-Q1 keeps it shared; migration never assigns it to the next logon. |
| /system/settings and /System/Registry machine settings | Read nonsecret values; no direct modification | Same | Read/modify ordinary machine settings | Security records excluded; Hardware is read-only inventory; broker-owned hive/journal files excluded. Private Desktop/Users/Programs preferences move under PROFILE(uid); authoritative machine-registry files are broker-only. |
| Personal restart journal at PROFILE(uid)/Settings/Restart and machine restart journal under /System/Security/Restart | No direct access | No direct access | No direct access | SYSTEM broker writes only authenticated jobs; same-user replay, machine admin authorization, no .DEFAULT/next-user inheritance; main section 6.2. Protect anchor ancestors. |
| Authoritative registry hive backing files, transaction slots and journals | No direct access | No direct access | No direct access | SYSTEM registry broker only, including personal hive persistence under PROFILE(uid)/Settings/Registry; session w32srv uses scoped requests. Old SYSTEM.CRG/USER.CRG are protected migration inputs. |
| Non-authoritative per-profile native libreg preferences outside Settings/Registry | Owner read/modify | Owner only | Read/modify | May contain only that user's preferences, never account roles, machine policy or another user's data. |
| Pagefile, disk/security logs and retained crash-register reports | No direct read/write | No direct read/write | Read nonsecret diagnostics via API; no raw backing access | SYSTEM-owned; stale paging bytes must not be readable through raw disk or file opens. Per-user crash reports may instead be placed in the owning profile. |
| Additional fixed-volume existing ordinary data | Read/execute; new root entries follow creator rule | Read only | Read/modify | Same root policy and 256-entry owner bound per volume; never import authority from foreign FAT labels/maps. |
| Unmanaged removable FAT/USB/floppy | Local active session read/modify ordinary files | Read only | Local active session read/modify | Shared media has no cross-user confidentiality promise; no trust in foreign owner maps, autorun or service registration. |
| CD/ISO, read-only NTFS and write-protected media | Read | Read | Read | Mutations remain EROFS for every identity. |
| VM private logical disk/COW and saved game overlay | VM owner's session only | Own VM only | Own VM; other users' saved data only through explicit administrative file management | Kernel provider mediates sectors. Persistent saves are under the owning profile, not a machine-global writable COW. |

Creator-owned root entries are ordinary files or folders, up to 256 per
volume, with ownership inherited by descendants. The creator and administrators
may modify/delete their ordinary content; other Users read/execute, Guest
read-only. Read/execute is not permission to modify an unowned child. Installed
system/boot/profile anchors remain protected even from their nominal creator.
Unlike the former kernel draft, these roots are shared-readable, not private;
private data belongs in PROFILE(uid). Unlike the former model draft, Users may
create `C:\GAME` and root files. Microsoft's R3 baseline allows root folders;
root files are the lead-approved compatibility extension, not exact XP parity.
Every creation/rename/deletion commits its bounded side record atomically with
namespace publication or remains inaccessible pending recovery. Exhaustion
returns ENOSPC before any directory/file appears; no fallback to an ownerless
writable entry. No general NTFS ACL inheritance is introduced.

### Owner metadata and consistency

Store profile/root-owner metadata under the sealed SYSTEM security directory.
Each record contains schema version, installation/managed-volume identifier,
canonical root locator, uid, policy kind, generation and integrity checksum.
Names displayed at logon, directory spelling, FAT owner-less attributes and
recyclable exported file indices are never the sole owner identity.
Register root anchors from resolved entries at mount/provision time and
check their generation. Account deletion leaves the old uid's tree owned
by that retired uid. A new account or recreated directory with the same
name does not inherit those files or their policy record.

Only SYSTEM provisioning may create/remove/rebind a profile ownership anchor.
User rename/delete of a profile or hive anchor, sealed prefix, its ancestor
or managed-volume alias is refused. Creator-owned ordinary root files/folders
can be renamed/deleted by their owner or administrators, with the kernel
transactionally updating/retiring the side record and fencing retained handles;
this exception does not permit changing the recorded uid. Renaming content
inside an ownership root is permitted if both sides authorize it. Profile renames update the
account display name, not the numeric storage root.

Use bounded records, checksums, generation and the registry contract's
intent/new/backup durability protocol; checksum is corruption detection,
not authentication against physical tampering. Provision in a deny-first
state, fsync metadata and directories/volume, then publish the account/root.
On uncertain recovery, keep the affected root inaccessible and retain the
old committed metadata. A stale/missing owner map must never turn a profile
into publicly writable data. Exhausted bounds return ENOSPC/ENOMEM. Mounting
or logon can enter authenticated recovery; no new panic or default profile.
The account/owner RESERVE/PREPARE/COMMIT/ABORT/STATUS and CHECKPOINT/COMPACT
protocol, OWNER-issued root identities/shared manifest, durable uid reservation
and cross-store recovery order are in the main contract section 3.5. The
kernel-registered OWNER endpoint is service 3 with ACCOUNT/boot-SETUP role
checks, full batch codec, durable receipts and STATUS retention in main section
3.5; no per-binding generations or claimed uid authorization. It is not a public
credential setter. SESSION_CREATE validates only committed
owner keys/generations through the frozen profile descriptor.
The account-service lock is a kernel-owned mutex/endpoint lifetime lock;
death releases ownership and wakes waiters. Persistent intent is recoverable
transaction state, never an immortal exclusive .lock file.

#### System-volume binding and OWNER queries (sec-own amendment, 2026-10-27)

Implementation record and decisions: `docs/validation/sec-own.md`.

- **Volume identity.** The managed system volume is identified by its FAT32
  partition's first LBA << 32 | BPB volume serial (`ciuki_provision_volume_id`),
  the same value the image builder and Setup stage in `bootstrap.state`. The
  kernel computes it from the mounted C: and gives it to ACCOUNT through OWNER
  IDENTITY; a superfloppy, non-FAT32 or Setup-mode C: is not managed.
- **Binding at boot** (`fs/owner_system.c`, before PID 1 starts any service or
  desktop): with `/System/Security/machine.sid` the existing OWNER store opens
  (recovery included), the OWNER service binds it, and the volume's
  `policy_volume` with its OWNER lease is bound. With neither SID nor store the
  volume stays unmanaged (the sec-k03 interim rule) until the first account
  batch. A SID without a store, or an unreadable store, closes the account
  service; the volume stays unmanaged so the interim administrator desktop
  keeps booting.
- **Fresh provisioning gate.** Only the first RESERVE of the ACCOUNT role may
  create the store, and only when the destination's own durable evidence
  shows an UNPROVISIONED installation: `bootstrap.state` valid and
  UNPROVISIONED for this volume with no replacement candidates, `machine.sid`
  and ACCOUNT's `bootstrap.sid` intent naming the request's SID, volume, origin
  and seed digest, the staged `provision.seed` (origins 1/2) matching that
  digest, no published database and no OWNER store. The policy and lease are
  bound as soon as that store is open.
- **ACCOUNT evidence** for the OWNER core is read by the kernel itself under
  `/System/Security`, never written: `accounts.db` (generation, whole-file
  digest), the `acct.commit`/`acct.abort` phase markers plus the
  `accounts.db.txn` intent of the exact request digest (COMMIT_REQUIRED), the
  `owner.checkpoint` blob (exact CHECKPOINT header and watermarks) and the
  `enrollment.catalogue` map (retained G32 roots).
- **Query operations 8..14** on service 3 (same ACCOUNT/boot-SETUP admission,
  fixed 160-byte request and reply, layout in `fs/owner_system.h`): IDENTITY,
  GENERATION, BINDING (committed live record: key, generation, root; retired or
  pending EACCES, none ENOENT), ROOT_OCCUPIED, SNAPSHOT (the candidate
  checkpoint image is written to the SYSTEM-only `/System/Security/Owner/snapshot`
  and named by size and digest, because it can exceed a service body),
  RECOVER_ORPHANS (an owner batch ACCOUNT no longer carries is finished from
  ACCOUNT's durable intent) and CHECKPOINT_FLOOR.
- **Transactions in flight.** `owner_store.busy` is the single-writer
  admission of OWNER transactions, not unavailable metadata: label and policy
  readers keep using committed records while a batch or creator-root operation
  is in flight (the in-flight names stay fenced by the pending records and
  root intent; the kernel is non-preemptible, so the in-memory map changes
  only between yield points).
- **Interim session.** The bootstrap desktop session (uid 1000) carries the
  committed profile descriptor of uid 1000 once OWNER has it, so k05's DOS data
  roots move from the legacy machine store into that profile.

#### SYSTEM services for administrator operations and logs (sec-sysvc amendment, 2026-10-28)

Implementation record, research and the complete inventory:
`docs/validation/sec-sysvc.md`. K-Q4 keeps the sealed boot/service set and the
security/log trees SYSTEM-only; administrators reach them only through these
typed kernel services of call 99 (`CIUKI_SYS_RECOVERY`, records in `abi.h`;
the same model as SCANDISK and the media maintenance broker). Each service
checks the caller's retained subject (an administrator, or SYSTEM outside any
session) before its first side effect, then acts on fixed SYSTEM targets
through a kernel VFS table. A caller-chosen input (a driver package folder, the
original of a system file) is read through the caller's own namespace and
subject, so a service never carries a file the caller could not read. No
SYSTEM descriptor is handed out and the rule table is unchanged, except that
`/System/SFC.LST` (the restore service's trust input) joins the sealed set.

| Service | Who | What the kernel does as SYSTEM |
| --- | --- | --- |
| BOOT_CONFIG (5) SET | Administrators | Rewrites `C:\SYSTEM\BOOT.CFG` (printable text, the loader's 127 bytes), restoring the previous text after a failed write. Startup menu/selective startup stay RECOVERY SET/ENABLE. |
| LOG (6) LIST/READ, MACHINE | Administrators | Lists and reads `C:\SYSTEM\LOGS` (Event Viewer model: SYSTEM-owned logs, administrators read through the service; standard users and Guest EPERM; no direct file access for anyone). |
| LOG APPEND, MACHINE | Administrators | Appends the maintenance reports `SCANDISK.LOG` and `SFC.LOG` only; every other system log is written by SYSTEM itself. |
| LOG LIST/READ/APPEND/REPLACE, USER | Every interactive user | The caller's own logs, `<profile>\Local Settings\Application Data\CiukiOS\Logs` (A1-10), opened as the caller; a session without a committed profile (only the interim administrator session of a first boot) holds them in `C:\SYSTEM\LOGS\Users\u<uid>`. Names are 8.3; APPEND starts the file over past its limit. |
| DRIVER_PACK (7) INSTALL/REMOVE | Administrators | Stages `C:\SYSTEM\DRIVERS\<package>.stage`, copies the sealed manifest's files from the caller's folder hashing every byte, verifies with the NDIS gate's `ndp_verify`, renames into place; removal records `remove.ndp` before `manifest.ndp` goes and finishes interrupted removals. Qualified packages need the lead qualification and a stopped host. |
| SFC_RESTORE (8) | Administrators | Restores a file of the sealed baseline `C:\SYSTEM\SFC.LST` from the caller's original (size and SHA-256 checked), after copying the current file to `C:\SYSTEM\Helpdesk\SFC`, with one replacing rename. |
| FONT (11) INSTALL/CHECK/REMOVE/NOTIFY/AUTHORIZE | Administrators or SYSTEM | Frozen source read as the retained caller; exclusive TrueType copy to `C:\WINDOWS\FONTS\<leaf>`, or validation for no-copy registration. REMOVE accepts only a leaf in that install store; `/System/fonts` is never a target. The existing REGISTRY broker separately checks HKLM writes. NOTIFY wakes every live Win32 UI thread, which posts WM_FONTCHANGE to its top-level windows. See [font installation](font-installation.md); H16 `test_fonts` and `fonts_install_test.c`. |

Programs that are not SYSTEM never write `C:\SYSTEM\LOGS`: NetSurf's log and
the crash reports of a session's programs (`CRASHn.TXT` native, `WCRASHn.TXT`
Win32) are that user's own logs; the Log Viewer shows the user's logs and, to
administrators, the system logs. Per-user crash reports follow the rule
table's "may instead be placed in the owning profile".

#### SYSTEM jobs, sealed boot settings and Registry Checker (sec-sysvc2 amendment, 2026-10-28)

Implementation record, Windows XP research and evidence:
`docs/validation/sec-sysvc2.md`.

- **One per-user log location.** A session's own logs and crash reports
  (`NETSURF.LOG`, `CRASHn.TXT`, `WCRASHn.TXT`) live only in
  `<profile>\Local Settings\Application Data\CiukiOS\Logs`, the LOG service's
  USER scope; sec-user-05's `Local Settings\Application Data\{NetSurf,Crash}`
  folders are not used. Without the service (ENOSYS, ENODEV) a profile
  session's programs write that same folder, and only the profile-less
  bootstrap desktop writes the machine folders.
- **SYSTEM jobs.** Scheduled system maintenance runs as SYSTEM whoever is
  logged on. JOB (call 99 op 9, record `ciuki_system_job`) is open to every
  live session subject and SYSTEM; STARTUP_REPORT appends each ScanDisk check
  of this start to `C:\SYSTEM\LOGS\SCANDISK.LOG` once, formatted by the kernel
  from its own record (no caller data). The daily Registry Checker backup is
  the registry broker's SYSTEM job (below).
- **Sealed boot settings.** The rule table's "files consumed as privileged
  configuration during the next boot" now covers `C:\SYSTEM\HWPROF.CFG` and,
  in `C:\SYSTEM\SETTINGS`, `performance.cfg`, `hwprofiles.cfg` and the display
  attempt files (`accel*.cfg` and every registered driver's declared attempt
  file): SEALED by name in `policy_child`, like the hive slots, without a trie
  node. Administrators change HWPROF.CFG, performance.cfg and the DM8 retry
  request through SETTING (call 99 op 10, record `ciuki_system_setting`),
  which validates the text the loader and kernel accept and rewrites the file
  as SYSTEM; the kernel alone writes the attempt markers.
- **Registry Checker.** `C:\SYSTEM\SYSBCKUP` is SECRET (one trie rule, 30 of
  32 nodes). Registry Checker runs in the SYSTEM registry broker
  (`RB_CHECKER_*` of the private registry protocol): backups hold the broker's
  machine registry (native System and Programs roots, the committed Win32
  machine hive slot), BOOT.CFG, HWPROF.CFG and the settings files; LIST, BACKUP, RESTORE
  and FIX are for administrators; DAILY (once a local day by the broker's
  clock) and STATUS for every session. A restore is recorded and applied by the
  broker at its next start, before any root or hive is loaded; a damaged root,
  and a machine hive without a valid slot, are restored there too.

#### Coverage audit follow-ups (sec-k08 amendment, 2026-10-28)

Implementation record, research and figures: `docs/validation/sec-k08.md`.

- **Two more sealed machine settings** (lead decisions S2-5, U4-6). In
  `C:\SYSTEM\SETTINGS`, `clock.cfg` (the time zone service's store, read at
  boot) and `power.cfg` (the machine's power-button and lid actions, read by
  every session's desktop) are SEALED by name like the boot inputs above.
  Administrators change them through SETTING (`CIUKI_SYSTEM_SETTING_CLOCK` 4,
  a complete `lib/tzrule.c` record of at most 511 bytes;
  `CIUKI_SYSTEM_SETTING_POWER` 5, exactly the `power_button=`/`power_lid=`
  lines of at most 127 bytes); the time zone service keeps writing
  `clock.cfg` as SYSTEM. In a LOGON session the desktop applies `power.cfg`
  over the user's own settings; schemes, alarms, the meter and the resume
  preference stay per user. CiukiOS has no hibernation, so there is no
  hibernation setting to move.
- **Unknown policy kinds deny.** `policy_check` refuses a label whose kind is
  outside `enum policy_kind` for every subject, SYSTEM included (corrupt
  metadata is never a public object); unknown access bits already did.
- **Firmware-initiated suspend** (lead decision U4-3). An APM Critical System
  Suspend (0008h, acknowledged by the kernel itself), a Critical Resume
  (0004h) and a resume notification that is not the echo of a call-73 Stand
  by raise the trusted gate through PID 1, as a physical secure attention does,
  before the session's desktop runs again. LOGON's watch sees the moved gate
  and the call-73 resume/critical counts: an owner with a password is locked
  (`SECURE_ENTER` RESUME), a passwordless owner is restored (no false lock).
  ACPI sleeping states are entered only by OSPM and CiukiOS enters none.
- **Census.** Every published selector (native calls, call-101 operations,
  call-99 services and sub-actions, channel services/operations, call-69
  device commands, VFS access bits and policy kinds) is derived from the
  sources by H13 and has exactly one policy class and covering test
  (`tests/host/security/policy_census.py`); each dispatcher's default denies.

### Enforcement points and retained handles

| Operation | Required checks before first side effect |
| --- | --- |
| Open existing | Traverse parents; authorize READ and/or WRITE against the resolved object, not just open flags. O_TRUNC additionally requires truncate permission before clearing data. |
| Create / mkdir | Traverse and authorize ADD_FILE/ADD_DIR on the actual parent; select the child's inherited policy and reserve all owner metadata before publication. Reject an attempt to create a reserved/sealed root name, including aliases. |
| Read / pread / directory enumeration / stat | Check the retained subject, live session, object label and rights; hide private directory contents. A direct path query of inaccessible data returns EACCES rather than authorizing existence probes. Public account-name enumeration uses the account service. |
| Write / pwrite / append / truncate | Require an existing writable description and current subject permission. Recheck at admission/commit after waits or namespace/policy-generation changes. A read-only fd never becomes writable because its holder is an administrator. |
| Unlink / rmdir | Authorize removal on the parent and the child; preserve anchor, open-directory, sharing and busy checks. Being allowed to add a file cannot authorize removal of a sealed child. |
| Rename / replacement | Check source object+parent, destination parent and any replaced object; reserve both namespace sides under the normal ordering. Check the destination policy, not just write permission on the source. No path visibility changes before the complete check. |
| Move between owner/policy roots | Ordinary users receive EACCES even if they can write both roots; use copy then delete with independent checks instead. Administrator/SYSTEM may relocate ordinary content only after destination classification and handle invalidation are reserved. Profile/sealed anchors never move through ordinary rename; the explicit
creator-owned root-entry rename transaction described above is permitted. Different volumes retain EXDEV. |
| Exec / ELF or PE snapshot / DLL load / DOS EXEC/overlay | Authorize the actual executable/source read before snapshot or cache hit. A shared image cache retains bytes, not an authorization grant. Execute access is checked again when creating a process; shared code pages cannot disclose a denied file through query/debug routes. |
| mmap / section/view | Native anonymous mmap remains unchanged (no file-backed native API). Win32 file mappings require the file's read/write rights; new views and flush/writeback use the retained subject. Writable mappings cannot survive session teardown or a policy-boundary move without revocation. |
| Attribute / timestamp / FAT readonly clear | Require MODIFY_METADATA on the resolved object, including Setup FAT attrib, native FILE_INFO_SET and Win32/DOS equivalents. FAT readonly is an additional check, not administrator authorization. |
| fsync / close / delete-on-close / worker writeback | Sync/close can release an owned resource after revocation. Already committed dirty bytes flush under the original admitted request. A newly deferred delete requires its previously authorized intent and current object identity; no post-logoff path lookup may delete a new user's replacement. |
| Dup / inheritance / section handles / IPC attachment | Rights may only be reduced. Cross-session/credential descriptor transfer is refused except explicit SYSTEM-created safe channels; no privileged-file fd can bypass a path policy or session boundary. |

Resolved labels on live handles are generation checked without another FAT
lookup. A move across a policy boundary marks the affected subtree as moving,
blocks new operations, drains issued requests and invalidates all related
descriptions/views before committing; inability to revoke a live mapping
returns EBUSY without moving. Reopen uses the new destination label.
Neither a retained writable fd nor a cached parent pointer preserves old
rights after that move. Within-root renames retain labels and sharing semantics.
This is intentionally stricter than Windows/POSIX open-handle semantics.
An unlink retains a tombstoned object label until last close, independently
of a later directory-slot reuse.

No policy lock spans filesystem I/O. Acquire a bounded authorization lease
on the immutable subject/session, policy generation and involved objects;
recheck while holding the namespace commit guard. A policy change/closure
prevents new leases and drains old ones. A write admitted before closure
may finish, but no fresh request receives the old user's authority.

### Removable media, DOS and Win32

**Owner amendment, fx-dosrebase (2026-11-15):**
[fx-dosrebase](../directives/fx-dosrebase.md) supersedes the read-only D:/E:
host-view statements below and historical A1-7. User VM host-file operations
receive the user's native VFS permissions on the retained subject-bound table,
including writes, creates, deletes, renames and directory changes. The shared
VFS/cache provides native/DOS coherence. SEALED/SECRET and foreign-profile
denials map to DOS 05h; Guest and read-only-media limits remain. Internal VMs
retain read-only views. Raw-sector denial and private C: isolation remain.
See [the validation record](../validation/fx-dosrebase.md).

Removable media is shared local data: Users may read/write files; enabled
Guest has read-only access (M-Q7). Both may launch programs as themselves,
use CD audio and request safe removal after the existing blockers/flush checks. No media grants
administrator status, trusted driver loading or autorun execution as SYSTEM.
Formatting, conversion, defrag, volume-wide scanning and raw floppy snapshots
remain administrator operations. A removable drive holding a managed system
volume retains its protected policy; reclassification as "USB" cannot bypass it.
Surprise removal revokes descriptions by mount/media generation as today.

Each VM retains the launching process's credential/session for its entire
lifetime, including all V86/DPMI workers, file/SFT requests and deferred I/O.
Guest PSP changes select DOS sharing/lock ownership only, never a uid.
All bound native file views, INT21 handle/FCB/LFN/find/rename/attribute calls,
redirector callouts, COM/MZ/overlay loads, spool/printer-file paths and
shell helpers enter the same VFS authorization. Denials become DOS error 5
(and the consistent extended error); no local guest FAT fallback.

Keep C: private writable FAT16, D: read-only system view and E: removable
exactly as the unified DOS contract and dos_file_vm.c:189-207. C:\WORK/C:\TEMP
are private provider paths; per-user COW/saves persist under PROFILE(uid),
separately from credential-filtered, read-only D: profile export and its existing
8.3 aliases. Do not map C: to the host system volume. E: still obeys its actual
provider/media writability; Guest policy cannot widen it.

INT25/26 on managed C:/D:/E: **fail** CF=1 AX=0201 with the extra FLAGS stack
word preserved; INT21/7305 valid packets fail CF=1 AX=020C, no transfer/buffer
change. Keep the unified contract's invalid-parameter behavior, never relax these
APIs even to a private disk. BIOS INT13, permitted guest block IOCTLs and DPMI
I/O may reach only VM-private logical disks/COW under the admitted provider. A guest drive number,
partition offset or forged DFV2 control structure cannot name host sectors.
This applies to administrator-owned VMs too. Do not solve a DOS request by
handing it /dev/ataN. The historical Windows 9x V86 model remains intact.
Private save/reset/export is per uid/profile; uninstalling machine-wide
bundled programs is administrator-only. New-user logon must not attach the
old user's COW, printer output, clipboard text or persistent locks.

Win32 file calls primarily reach kernel w32_file_call directly
(src/kernel/proc/win32/syscall.c:56); they do not all pass through w32srv.
Enforce their VFS requests as the Win32 process itself. w32srv operations
that write INI, hives, shortcuts, installer queues or compatibility settings
must retain the authenticated IPC subject and use the same checked VFS/broker
path. HKLM and machine class/startup entries require administrator; HKCU
binds to the caller's uid/session; HKU permits only one's own data unless
administrator/SYSTEM; .DEFAULT is the protected logon/template hive, never
an anonymous writable HKCU. HKCC/Hardware inventory is read-only to users.
Reads/writes/deletes/enumeration/import/export and key-handle reuse must all
apply the same key rights; opening KEY_READ cannot later authorize SET_VALUE.

The binding K-Q5 split keeps per-session w32srv under the user's
credential for USER/clipboard/window work and uses a narrow SYSTEM registry
broker for machine hives. The broker authorizes logical HKLM/HKU operations
as the retained client and owns raw machine and authoritative personal hive
files exclusively. Per-profile hive storage is SYSTEM-only at
PROFILE(uid)/Settings/Registry, protected against ancestor rename/removal.
Personal native libreg preference files outside that subtree may be
owner-writable; they contain no authority or machine settings. Direct client
links, or a registered w32srv with the identical session credential, establish
the broker subject; forwarded uid/pid bytes cannot establish authority.
Per-process-sensitive operations require a direct retained client link.
Sec-k06 converts sdk/libreg/registry.c reads, generation polling, mutations and
import/export to the retained REGISTRY adapter; machine backing files are
service-only. Personal non-authoritative preferences keep their owner-writable
backend. Denial/offline errors never create an empty alternate machine root.
Personal versus machine restart journals, v1 quarantine and authenticated replay
are specified in main section 6.2; SYSTEM never executes queued caller commands. The main contract section 6.2 specifies the same split. Running
the entire desktop/Win32 shell as SYSTEM to make old files writable is forbidden.

### Point and Print broker exception (fx-pointprint, Round 2)

The approved XP-class role rule permits a live Standard user or Administrator
to install a server's Windows 95/98 printer package after explicit consent.
Guest is refused. This is a narrow installer-broker operation, not permission
for Standard clients to write protected files or arbitrary HKLM keys. The
broker retains the authenticated channel subject and session, binds consent
to one queue and metadata generation, revalidates installer-owned bytes and
the signature policy, and rechecks session liveness at the commit fence.
Neither forwarded uid bytes nor a user-writable staging manifest authorizes
publication. A logoff, revoked subject, stale consent or generation mismatch
aborts before publication.

Only the broker writes package-owned files in the protected printer store and
the Windows 4.0 driver registration under Control\\Print. It may not replace
builtin DLLs, install arbitrary services/monitors, run INF commands, or grant
device access. Printer associations, defaults and DOS captures remain scoped
to the initiating profile. Download, driver initialization, configuration and
rendering execute as the initiating user in the ordinary Win16/PE hosts;
SYSTEM never executes a vendor callback or inherits a network password for it.
Ordinary registry/file routes retain their existing administrator checks.

The package root `/System/PrintDrivers` uses the kernel's SEALED policy:
clients, including Administrator, may read but cannot mutate it or its
descendants through native, Win32 or legacy file routes. Resolved 8.3 aliases
carry the same policy. SYSTEM publication still requires the checked broker
operation described above; the path policy alone grants no installation.

This amendment specifies the authorized path; the Point and Print report
must distinguish its tested private components from a connected production
broker and from end-to-end acceptance.

#### Point and Print broker channel (fx-pointprint continuation 17, 2026-11-28)

The broker of the exception above is now a kernel role and a service; implementation record and tests in
[printing-point-and-print.md](printing-point-and-print.md), "Continuation 17".

- **Role and service.** `CIUKI_SECURITY_ROLE_PRINT` (10) is a sealed SYSTEM role image, `/System/Services/printbroker`,
  started by PID 1 beside the registry broker (absent image: the boot goes on without it, `ENOENT`). Service
  `CIUKI_SECURITY_SERVICE_PRINT` (8) is served by that role only (`SERVICE_LISTEN` from any other process is `EPERM`);
  any process of a live console session may connect (`EACCES` without a session). The authority is not the connection:
  the broker takes the subject from the kernel-retained peer credential (`QUERY_PEER`) and refuses Guest, SYSTEM,
  sessionless and non-interactive peers itself.
- **Consent record.** Call 101 operation `CIUKI_SECURITY_PRINT_CONSENT` (25), `struct ciuki_security_print_consent`
  (256 bytes). `GRANT` by a live interactive Standard or Administrator session process (never SYSTEM, never Guest:
  `EACCES`) records the user's confirmation for one queue and one manifest digest, bound by the kernel to the
  caller's uid, session and session generation; it expires after ten minutes and with the session, is replaced by a
  later GRANT of the same target and the table holds sixteen. `REVOKE` by the grantor only. `CHECK` only by the live
  SYSTEM process with role PRINT, for the peer of one of its accepted links (`endpoint_fd`): the record must belong
  to that peer and name the same target and digest (`EACCES`), must not be expired or of a session no longer live
  (`ESTALE`, and the record is dropped), `ENOENT` for no such ticket; with `CIUKI_PRINT_CONSENT_CONSUME` a successful
  CHECK spends it. A successful CHECK returns the peer's committed profile path, the only location the broker reads a
  staged package from. The record is not a secret and not a capability: a ticket is useless to any other subject,
  queue or digest. Windows XP's consent is policy, not an isolation boundary (a program of the same user can press
  the same button); what the record guarantees is that the SYSTEM install can be reached only for a manifest the
  user's session confirmed, and that nothing else of that session's authority is lent.
- **What the broker does as SYSTEM.** Re-opens the staging directory itself, under the consenting user's own profile
  Temp and nowhere else (canonical `pp-<32 hex>` attempt directory below the kernel-reported profile path), hashes
  every byte into its own snapshot against the manifest chain bound to the consented digest, applies the
  signature policy it reads from the registry, publishes into `/System/PrintDrivers/store` and writes exactly one
  registry key, `Environments\Windows 4.0\Drivers\<model>`, through the registry broker. It writes no printer, no
  default and no capture: the user's own process creates the printer in its own profile between the broker's two
  replies, and the broker keeps the journal and the reference table in `/System/Security/PrintDrivers` (SYSTEM only).
  It runs no vendor code.

#### Server-less driver installation (fx-pointprint continuation 21, 2026-11-28)

The same role and consent record carry the installation of a driver from the computer's own media (the Add Printer Wizard's Have Disk and `AddPrinterDriver`),
which has no server: the target is the fixed `\\.\LOCAL` (`PP_LOCAL_TARGET`; a valid consent target because the grammar needs only a host part and a queue part,
and never a network printer because `.` is refused as a server name everywhere else). Windows XP's own rule, which the owner's XP-class roles follow
(user decision 2026-11-27 for Point and Print, here its complement): only Point and Print *from a server* lets a Standard user install a driver; installing one
from local media, or creating a printer on a local port, is an administrator's act. So the service and the commit core refuse a request for `\\.\LOCAL`
from any role but Administrator (`EACCES`, before the stage is read or anything is written; Guest has no consent at all), and a request that says
`PPW_FLAG_DRIVER_ONLY` is accepted for that target only (`EINVAL` otherwise). A driver-only commit publishes the generation, registers
`Environments\Windows 4.0\Drivers\<model>` and ends there: no printer, no FINISH, no reference, the consent is spent at once and the journal ends at
`PP_PHASE_DRIVER_INSTALLED` (5), which recovery treats as complete. A local *printer* (not driver-only) still has the user's own process create it
(machine list, which an administrator may write) after COMMIT/FINISH as for a connection; the port never crosses the wire. No new role, service, syscall
or kernel record: the consent table already accepts the target.

Continuation 22 (2026-11-28): Printers asks the role question *before* the confirmation dialog of a server-less install (the wizard's Have Disk Finish and the
`AddPrinterDriver` relay): a Standard user or a guest is told "Only an administrator can install a printer driver from this computer's disks. Nothing was installed."
and no broker link, consent question or file read happens (the caller of `AddPrinterDriver` gets `ERROR_ACCESS_DENIED`). The service and the commit core still refuse
the request (defence in depth); the check in Printers is a courtesy of the same rule, read from the caller's own `ciuki_security_self` credential.

## Devices, administration and authority migration

No identity gains direct port I/O, MMIO, physical memory mapping, arbitrary
DMA, kernel priority or a new panic-triggering diagnostic interface.
Administrator permission enables a supported management request; existing
lease, quiescence, firmware and recovery checks still decide whether it is safe.

| Existing authority / operation | New authorization and lifecycle |
| --- | --- |
| supervisor/PID 1, internal boot/file-service tasks | SYSTEM/session 0, explicitly assigned at boot. Kernel controller ownership never derives from pid/ppid supplied by a caller. |
| dosvm_capability | Own-session VM creation and management; no path-derived user privilege. Preserve one VM per admitted owner and the current VM generation checks. |
| programs_capability | Administrator for machine game uninstall; own-session for own saved-game query/reset/export. Administrative changes to another user's saves use explicit file management, not an ambiguous current-user SAVE command. |
| network_capability and dhcp_capability | Administrator for SET/RENEW/RELEASE and driver/network configuration, including Terminal DHCP commands. Public status remains anyone. Trusted boot DHCP work runs as SYSTEM. |
| time_capability; CIUKI_TIME_AUTHORITY | Administrator for SET_ZONE/SET_LOCAL/SET_UTC/ACKNOWLEDGE. The AUTHORITY output bit is computed from credential, never accepted as input. GET's automatic DST maintenance is internal SYSTEM clock work, not a user-selected set operation. |
| recovery_capability; CIUKI_RECOVERY_AUTHORITY | Administrator for SET/ENABLE/SCANDISK including read-only scans of a whole protected volume; anyone for bounded status/report. Safe/command-only boots still authenticate; they do not grant terminal uid 0. |
| setup_capability | SYSTEM Setup service, restricted to Setup boot and the one supervisor-created process; noninherited, cleared on exec, revoked on exit. A user-run installer is an administrator application, not OS Setup. |
| CIUKI_TASKS_FD, --authority-fd, task authority object | Compatibility handles may remain parseable during migration but confer zero additional rights. Own uid+session may terminate own nonprotected processes; administrator may terminate other users' nonprotected processes; SYSTEM controls protected services. Validate fd kind where supplied, then authorize from credentials. |
| CIUKI_MIXER_FD, mixer_control, public /dev/mixer | Session desktop may adjust current master/line controls; this is a per-user interactive operation, not a grant to write machine registry files. Persist a user's preference in their profile; device-wide boot defaults require administrator/SYSTEM. Strip the control handle at logoff. |
| Display/input grants, channel FOCUS/UNFOCUS/INPUT hints | Own-session designated compositor/input owner; SYSTEM supplies and revokes the exclusive grants. Surface fd possession never gives input snooping. Secure logon/lock uses SYSTEM-owned display/input while user grants are revoked. |
| w32 service/desktop/native-control launch roles | Own-session endpoint ownership registered by SYSTEM, plus peer/session checks. Native Control Panel access is no longer a privilege for that exact path; administrative RPCs test the requester. A client cannot register a replacement SYSTEM service. |
| Delegated Win32 presentation, accelerated batch/fence, DOS fullscreen | Own-session compositor/VM/presentation holder with exact resource token/generation. No cross-session input, framebuffer, shared object or cursor access. |
| /dev/ataN raw pread | K-Q4: refuse every user, including administrators, on the whole managed system disk until exact readable-sector classification exists. SYSTEM services perform admitted maintenance after an administrator check. Non-system disk raw reads require administrator and existing device checks. |
| /dev/ataN pwrite, DISK_PARTITION_ACQUIRE | K-Q4: refuse user raw writes on the managed system disk; administrator on non-system disks plus exclusive lease; SYSTEM Setup plus Setup mode for the destination boot disk. Never write mounted/pagefile/log disks. Check the actual caller at each raw I/O even for an inherited fd. |
| DISK_LEASE_ACQUIRE/PUBLISH/RECHECK/SET_PHASE | SYSTEM Setup-only transaction as today; check uid 0 in addition to Setup boot/lease ownership. DISK_LEASE_RELEASE/FLUSH require the actual authorized lease holder. |
| Format/partition/convert/ScanDisk/defrag | Administrator check, plus exclusive volume/device admission; on the system disk only the SYSTEM maintenance service executes the operation. Boot repair runs internally as SYSTEM. Read-only public geometry/status queries remain anyone; scans must not expose private filenames or bypass ACL-like policy. |
| Driver installation/loading, hardware profile, BOOT.CFG, startup selection | Administrator requests supported changes; SYSTEM consumes protected boot plans and owns hardware bindings. No dynamic driver-loader syscall exists here; do not invent one. Unimplemented operations keep ENOSYS/EOPNOTSUPP. |
| Shutdown/restart/standby/cancel standby, including FORCE actions | Authenticated active interactive session (Users or enabled Guest), through session owner/normal shutdown protocol; SYSTEM Setup/logon may also act. Direct privileged execution checks session ownership. FORCE retains explicit coordinator confirmation, stopped/DMA proof and bounded existing deadlines. |
| Persistent machine power policy | Administrator; current-session display blanking/DPMS and user preference are own-session. K8-7: call-73 disk POLICY accepts an administrator or the live session desktop, including Standard/Guest, with missing/revoked identities and non-live sessions refused. Hardware status/events are anyone, without consuming another session's input. |
| Display mode/refresh/monitor | Local session's compositor may switch supported modes/DPMS/screen power; ordinary clients request it through the compositor. Installing a driver or changing boot hardware profile is administrator/SYSTEM work. Read-only mode/monitor queries may be public. |
| COM/LPT, joystick, keyboard | Session-owned exclusive device stream/configuration within its existing bounds; permanent machine routing/mouse binding/hardware calibration defaults require administrator. Per-user calibration/preferences use the profile. No access to another VM's or SYSTEM logger's reserved port. |
| Recovery account | CiukiAdministrator is an administrator, not SYSTEM. Safe Mode merely admits its password-authenticated recovery session despite normal disabled/hidden state. Account service and offline CD rescue tools retain their separate trusted roles. |

Local interactive power permission follows the workstation model, not a
remote shutdown right. Guest receives it as an explicit CiukiOS choice when
Guest is enabled; R6's Users group alone does not prove Guest membership.
The secure logon UI may expose only shutdown/restart without giving an
unauthenticated process an interactive credential. Sleep/wake, forced
shutdown and the existing query/end-session protocol remain coordinated;
no arbitrary unprivileged program can obtain a raw reset or firmware-write
primitive through a new call.

Protected processes are PID 1, kernel controller owners and designated SYSTEM
security/boot services. An administrator's Task Manager cannot kill/debug/read
their memory or duplicate privileged handles. Ordinary same-session ownership
may broaden the old descendant-only rule for call 71; call 54 retains PGID
semantics plus the uid/session check. Cross-user termination requires
administrator and a nonprotected target. Same-session peers do not acquire
each other's address spaces; Win32 READ_MEMORY/WRITE_MEMORY/CONTEXT remain
self/same-process as currently supported. No new cross-process debugger is
introduced by this contract.

## Frozen ABI for sec-k01 (not implemented)

K-Q2 delegates the freeze to this reconciliation. Reserve **CIUKI_SYS_SECURITY
= 101**, following the highest native allocation, NET_INFO=100
(abi.h:761–765). Do not fill F6's 92–95 gap. W32_DISPLAY=0x201 is a suboperation
of call **96**, not a global call 101. Native ABI version 1, old syscall numbers,
existing structure prefixes and call 70's 80-byte proc_record stay unchanged.

Call convention: EAX=101, EBX=user address of ciuki_security_args,
ECX=64, EDX=ESI=EDI=EBP=0. Return EAX=0 on success or negative Linux-i386 errno;
results live in copied output fields. This family is available to admitted
native and Win32 processes; guests cannot supply a host syscall subject.
All wire integers are little-endian fixed-width values, scoped pack(4),
alignment 4; addresses are u32 user virtual addresses, never native pointers.

### Constants and bounds

Every identifier in this table is a literal public constant to be added by
sec-k01, with an independent oracle expectation. Shorthand op names below
refer to the exact CIUKI_SECURITY_ names here.

| Constant | Frozen value / meaning |
| --- | --- |
| CIUKI_SYS_SECURITY | 101 |
| CIUKI_SECURITY_VERSION | 1 (all security records below) |
| CIUKI_UID_SYSTEM | 0 |
| CIUKI_UID_ADMINISTRATOR | 500 |
| CIUKI_UID_GUEST | 501 |
| CIUKI_UID_FIRST_USER | 1000 |
| CIUKI_UID_LAST_USER | 0xfffffffe |
| CIUKI_UID_INVALID | 0xffffffff; never allocated |
| CIUKI_GID_SYSTEM | 0 |
| CIUKI_GID_ADMINISTRATORS | 544 |
| CIUKI_GID_USERS | 545 |
| CIUKI_GID_GUESTS | 546 |
| CIUKI_GID_INVALID | 0xffffffff; never a membership |
| CIUKI_SECURITY_GROUP_MAX | 8; no truncation |
| CIUKI_SECURITY_PROFILE_PATH_MAX | 64 bytes, including NUL |
| CIUKI_SECURITY_SESSION_MAX | 4 retained records, including constructing/closing |
| CIUKI_CRED_INTERACTIVE | 0x00000001 |
| CIUKI_CRED_SAFE_RECOVERY | 0x00000002; only uid 500 in kernel-observed Safe Mode |
| CIUKI_SECURITY_QUERY_SELF | 1 |
| CIUKI_SECURITY_QUERY_PROCESS | 2 |
| CIUKI_SECURITY_QUERY_PEER | 3 |
| CIUKI_SECURITY_SESSION_CREATE | 4 |
| CIUKI_SECURITY_SPAWN_CREDENTIAL | 5 |
| CIUKI_SECURITY_SESSION_END | 6 |
| CIUKI_SECURITY_SESSION_QUERY | 7 |
| CIUKI_SECURITY_SESSION_LAUNCH | 8 |
| CIUKI_SECURITY_LAUNCH_POLL | 9 |
| CIUKI_SECURITY_SECURE_ENTER | 10 |
| CIUKI_SECURITY_SECURE_LEAVE | 11 |
| CIUKI_SECURITY_SERVICE_CONNECT | 12 |
| CIUKI_SECURITY_SERVICE_ACCEPT | 13 |
| CIUKI_SECURITY_SERVICE_CANCEL | 14 |
| CIUKI_SECURITY_SERVICE_LISTEN | 15 |
| CIUKI_SECURITY_LAUNCH_DESKTOP | 1 |
| CIUKI_SECURITY_LAUNCH_W32SRV | 2 |
| CIUKI_SECURITY_LAUNCH_PREPARING | 1 |
| CIUKI_SECURITY_LAUNCH_READY | 2 |
| CIUKI_SECURITY_LAUNCH_RUNNING | 3 |
| CIUKI_SECURITY_LAUNCH_FAILED | 4 |
| CIUKI_SECURITY_SECURE_LOCK | 1 |
| CIUKI_SECURITY_SECURE_SAVER | 2 |
| CIUKI_SECURITY_SECURE_RESUME | 3 |
| CIUKI_SECURITY_SECURE_ATTENTION | 4 |
| CIUKI_SECURITY_CONSOLE_TRUSTED | 1 |
| CIUKI_SECURITY_CONSOLE_USER | 2 |
| CIUKI_SECURITY_ROLE_NONE | 0; ordinary processes |
| CIUKI_SECURITY_ROLE_LOGON | 1 |
| CIUKI_SECURITY_ROLE_LOGON_UI | 2 |
| CIUKI_SECURITY_ROLE_ACCOUNT | 3 |
| CIUKI_SECURITY_ROLE_OWNER | 4 |
| CIUKI_SECURITY_ROLE_REGISTRY | 5 |
| CIUKI_SECURITY_ROLE_DESKTOP | 6 |
| CIUKI_SECURITY_ROLE_W32SRV | 7 |
| CIUKI_SECURITY_ROLE_SETUP | 8; boot-only destination staging |
| CIUKI_SECURITY_SERVICE_AUTH | 1 |
| CIUKI_SECURITY_SERVICE_ACCOUNTS | 2 |
| CIUKI_SECURITY_SERVICE_OWNER | 3 |
| CIUKI_SECURITY_SERVICE_REGISTRY | 4 |
| CIUKI_SECURITY_SERVICE_LOGON | 5 |
| CIUKI_SECURITY_SERVICE_W32SRV | 6; scoped to caller's session |
| CIUKI_SECURITY_SERVICE_BODY_MAX | 8192 |
| CIUKI_SECURITY_SERVICE_PENDING_MAX | 8 total exchanges; one per endpoint |
| CIUKI_SECURITY_SERVICE_FRAGMENT_MAX | 192; 64-byte header + fragment <= existing 256-byte channel payload |
| CIUKI_SECURITY_LAUNCH_TIMEOUT_MS | 30000 |
| CIUKI_SECURITY_SERVICE_TIMEOUT_MS | 5000; reassembly/dispatch admission, not durable commit rollback |
| CIUKI_SECURITY_END_BEGIN | 0x00000001 |
| CIUKI_SECURITY_END_COLLECT | 0x00000002; mutually exclusive with BEGIN |
| CIUKI_SECURITY_SESSION_ACTIVE | 1 |
| CIUKI_SECURITY_SESSION_CLOSING | 2 |
| CIUKI_SECURITY_SESSION_DEAD | 3 |

Session 0 is SYSTEM boot/services only, never an interactive session. Allocate
interactive session ids monotonically 1..0xffffffff per boot, without wrap;
exhaustion EAGAIN. A free internal slot is not session id 0 and is not a public
state. Retired slots may be reclaimed only after final references drain;
SYSTEM can query any issued retired id as DEAD using the allocation high-water
mark without an unbounded tombstone list. UID allocation is persistent, with
0xffffffff reserved for libc's invalid-id convention; no uid is reused.

### Records

Each declaration below occupies one field per line in the eventual abi.h and
SDK copy. These tables, including array extents, are the independent layout
specification. No C enum, bitfield, host long or pointer is a wire field.

ciuki_credential: size 64, alignment 4.

| Declaration | Offset | Bytes |
| --- | ---: | ---: |
| uint32_t version | 0 | 4 |
| uint32_t size | 4 | 4 |
| uint32_t uid | 8 | 4 |
| uint32_t primary_gid | 12 | 4 |
| uint32_t group_count | 16 | 4 |
| uint32_t groups[8] | 20 | 32 |
| uint32_t session_id | 52 | 4 |
| uint32_t flags | 56 | 4 |
| uint32_t reserved | 60 | 4 |

Groups include the primary gid, sorted ascending, unique, count 1..8 and zero
unused slots. Accepted session templates are exactly administrator (uid 500 or
ordinary uid, primary 545, groups [544,545]), Standard (ordinary uid, primary
545, groups [545]), or Guest (uid 501, primary 546, groups [546]). Session id
in a create template is zero and INTERACTIVE is required. SAFE_RECOVERY also
requires uid 500 and actual Safe Mode; ordinary enabled uid 500 logon uses
INTERACTIVE only. Reserved uid ranges, SYSTEM templates, unknown flags and
arbitrary group combinations fail EINVAL. SYSTEM queries return uid/primary
0, group_count=1, groups[0]=0, session=0, flags=0. Administrator membership is
derived by the kernel; no caller-set ADMIN/SYSTEM bit exists.

ciuki_security_profile: size 112, alignment 4. This is a descriptor of an
already committed owner binding, not permission to create/rebind one.

| Declaration | Offset | Bytes |
| --- | ---: | ---: |
| uint32_t version | 0 | 4 |
| uint32_t size | 4 | 4 |
| uint32_t uid | 8 | 4 |
| uint32_t flags | 12 | 4 |
| uint32_t volume_id_lo | 16 | 4 |
| uint32_t volume_id_hi | 20 | 4 |
| uint32_t owner_generation_lo | 24 | 4 |
| uint32_t owner_generation_hi | 28 | 4 |
| uint32_t owner_key_lo | 32 | 4 |
| uint32_t owner_key_hi | 36 | 4 |
| uint32_t path_bytes | 40 | 4 |
| uint32_t reserved | 44 | 4 |
| char path[64] | 48 | 64 |

flags/reserved=0; uid matches the template; volume_id identifies the mounted
system volume, not a caller-selected drive letter. Each lo/hi pair encodes one
opaque u64; owner key/generation are nonzero, nonreused committed values.
path_bytes is 1..64 including exactly one terminal NUL, zero padding follows.
The path is the canonical ASCII numeric profile path, including an explicitly
mapped retained G32 numeric root, matching the resolved owner entry exactly.
No relative path, alias, embedded NUL, dot component, arbitrary UTF-8 name or
client-supplied HOME can select a different root. Pending or retired ownership
fails EACCES; generation mismatch EAGAIN; missing/corrupt store EIO. No owner
store I/O occurs on a warm query/read/write path.

ciuki_security_args: size 64, alignment 4.

| Declaration | Offset | Bytes |
| --- | ---: | ---: |
| uint32_t version | 0 | 4 |
| uint32_t size | 4 | 4 |
| uint32_t operation | 8 | 4 |
| uint32_t flags | 12 | 4 |
| uint32_t credential_address | 16 | 4 |
| uint32_t spawn_address | 20 | 4 |
| uint32_t session_id | 24 | 4 |
| uint32_t target_pid | 28 | 4 |
| int32_t endpoint_fd | 32 | 4 |
| uint32_t profile_address | 36 | 4 |
| uint32_t output_address | 40 | 4 |
| uint32_t output_bytes | 44 | 4 |
| uint32_t result | 48 | 4 |
| uint32_t state | 52 | 4 |
| uint32_t reserved[2] | 56 | 8 |

ciuki_security_launch: size 96, alignment 4.

| Declaration | Offset | Bytes |
| --- | ---: | ---: |
| uint32_t version | 0 | 4 |
| uint32_t size | 4 | 4 |
| uint32_t purpose | 8 | 4 |
| uint32_t flags | 12 | 4 |
| uint32_t session_id | 16 | 4 |
| uint32_t session_generation | 20 | 4 |
| uint32_t launch_id | 24 | 4 |
| uint32_t launch_generation | 28 | 4 |
| uint32_t pid | 32 | 4 |
| uint32_t process_generation | 36 | 4 |
| int32_t control_fd | 40 | 4 |
| int32_t child_ready_fd | 44 | 4 |
| int32_t child_console_fd | 48 | 4 |
| int32_t child_display_fd | 52 | 4 |
| int32_t child_input_fd | 56 | 4 |
| int32_t child_service_fd | 60 | 4 |
| uint32_t service_generation | 64 | 4 |
| uint32_t grant_generation | 68 | 4 |
| uint32_t state | 72 | 4 |
| int32_t error | 76 | 4 |
| uint32_t activation_console_epoch | 80 | 4 |
| uint32_t activation_authentication_epoch | 84 | 4 |
| uint32_t reserved[2] | 88 | 8 |

ciuki_security_console: size 64, alignment 4.

| Declaration | Offset | Bytes |
| --- | ---: | ---: |
| uint32_t version | 0 | 4 |
| uint32_t size | 4 | 4 |
| uint32_t session_id | 8 | 4 |
| uint32_t session_generation | 12 | 4 |
| uint32_t console_generation | 16 | 4 |
| uint32_t reason | 20 | 4 |
| uint32_t grant_generation | 24 | 4 |
| uint32_t restore_cookie_lo | 28 | 4 |
| uint32_t restore_cookie_hi | 32 | 4 |
| uint32_t state | 36 | 4 |
| uint32_t authentication_required | 40 | 4 |
| uint32_t console_epoch | 44 | 4 |
| uint32_t authentication_epoch | 48 | 4 |
| uint32_t reserved[3] | 52 | 12 |

ciuki_security_link: size 64, alignment 4.

| Declaration | Offset | Bytes |
| --- | ---: | ---: |
| uint32_t version | 0 | 4 |
| uint32_t size | 4 | 4 |
| uint32_t service | 8 | 4 |
| uint32_t flags | 12 | 4 |
| int32_t endpoint_fd | 16 | 4 |
| uint32_t endpoint_generation | 20 | 4 |
| uint32_t server_role | 24 | 4 |
| uint32_t peer_pid | 28 | 4 |
| uint32_t peer_process_generation | 32 | 4 |
| uint32_t peer_role | 36 | 4 |
| uint32_t session_id | 40 | 4 |
| uint32_t service_generation | 44 | 4 |
| uint32_t request_id_lo | 48 | 4 |
| uint32_t request_id_hi | 52 | 4 |
| uint32_t reserved[2] | 56 | 8 |

### Operations, copying and errors

Input version=1, size=64. Fields not expressly listed as inputs below are zero,
including result/state and endpoint_fd on other operations. Nested record
version/size must be exactly 1 and the specified record size (64, 96 or 112). Unknown versions
return EOPNOTSUPP, unknown operations/flags and wrong sizes EINVAL. Before side
effects copy/validate all input records and nested spawn strings/fd lists,
check overflow and pin all output spans writable. Output credential buffers
must be nonzero, exactly 64 bytes and four-byte aligned. Misalignment EINVAL;
inaccessible/wrapping spans EFAULT. Reject overlapping record/output/nested
input spans with EINVAL, rather than relying on copy ordering. On failure,
user outputs are unchanged and no child/session is published. Pinning failure
cannot follow a successful session mutation. On success unused outputs and
all padding are zero, input selector fields are preserved.

| Operation | Nonzero/meaningful inputs | Authority and output |
| --- | --- | --- |
| QUERY_SELF | output_address, output_bytes=64 | Any admitted process; complete self credential in output. |
| QUERY_PROCESS | target_pid (1..INT32_MAX), output_address, output_bytes=64 | Same uid and session for ordinary targets; administrator may query other nonprotected targets; SYSTEM all. Output is the immutable credential only. Protected SYSTEM targets require SYSTEM; public process-list summaries are separate. |
| QUERY_PEER | endpoint_fd (0..127), output_address, output_bytes=64 | Caller must own the live receiving channel endpoint/accepted service link. Snapshot the kernel-retained peer credential, returning endpoint generation in args.result; never a request uid or PID lookup. An ordinary client may query the public credential of its connected SYSTEM broker; this grants no service role. No token for acting as that peer is returned. |
| SESSION_CREATE | credential_address -> 64-byte template, profile_address -> 112-byte descriptor | SYSTEM LOGON role only; one console session, fully checked committed owner binding. Prepare privately, then publish ACTIVE with fresh id in result. No process is started implicitly; UI remains at the trusted gate until desktop ready. |
| SPAWN_CREDENTIAL | session_id, spawn_address -> existing 32-byte ciuki_spawn_args | SYSTEM LOGON role only; live ACTIVE interactive session. Use its immutable credential; no alternate template/profile fields. Publish one native child, result=pid; standard native spawn path/image/ARG_MAX checks apply. |
| SESSION_END | session_id, flags exactly END_BEGIN or END_COLLECT | SYSTEM LOGON role only. BEGIN idempotently changes ACTIVE to CLOSING and schedules bounded teardown; COLLECT polls cleanup without blocking on disk/client. state=CLOSING or DEAD, result=0; repeat on issued retired id returns DEAD. Never permit session 0. |
| SESSION_QUERY | session_id | Same current session, or administrator for retained nonsecret session state, or SYSTEM for all issued ids. state=ACTIVE/CLOSING/DEAD, result=current nonzero session generation (0 only for a freed DEAD record). Unknown id ESRCH; retired ids are queryable only by SYSTEM after their last record is freed. |

A second ACTIVE console session or a still-unfenced CLOSING one returns EBUSY
on CREATE. Four retained slots include unpublished construction and draining
records; a table without a free slot answers as the forced-end amendment's
admission rule says (EBUSY while ordinary holders reference DEAD records,
ENOSPC when leftovers hold them); id exhaustion returns EAGAIN. A failed spawn leaves the session admitted
but launches nothing; LOGON must end it before returning to
LOGON. GROUP/uid fields are trusted only on the SYSTEM LOGON CREATE route,
never on public spawn/exec/Win32 records. No operation changes a live token.

SPAWN_CREDENTIAL copies the current ciuki_spawn_args (size=32, reserved=0,
flags limited to CIUKI_SPAWN_NEW_GROUP) but requires fd_count=0/fd_list=0:
all caller fds including 0–2 are dropped, cwd becomes that profile's Documents,
envp is an explicit copied allowlist, never an inherited SYSTEM environment.
Accept only USER/LOGNAME (the service-supplied validated 1-31-byte account
label), HOME (profile/Documents), USERPROFILE/CIUKI_PROFILE (profile root),
TEMP/TMP/TMPDIR (profile/Local Settings/Temp), PATH (fixed /Programs:/System),
LC_ALL=C and generated TZ. TZ uses the committed timezone rule validated by
the existing timezone parser and CIUKI_TIME_RULE_MAX bound (UTC0 when absent),
not a caller override or copied SYSTEM variable. Reject an invalid supplied rule.
Profile settings are loaded from the committed descriptor under the target
subject; no caller-selected settings file/path. CIUKI_PROFILE_SETTINGS, when
needed, is generated as profile/Settings/desktop.cfg. Missing generated keys
are installed by the kernel/session adapter, including LC_ALL and TZ. Existing
mixer/task descriptor labels are generated only by purpose-specific launch;
they do not enlarge this general spawn allowlist.
Reject duplicates, unknown keys or mismatching path values with EINVAL; add
missing path values from the committed profile. USER/LOGNAME are labels only,
not authority. Never copy SYSTEM environment/stdio by default.
SPAWN_CREDENTIAL never assigns service roles or console grants.
SESSION_LAUNCH below explicitly installs session roles, endpoints and grants. Public native/Win32 child creation thereafter inherits the credential
and allowed same-session fds normally. Account-store/raw-disk/privileged
service descriptors never enter an ordinary child.

Endpoint identity is retained at service CONNECT/ACCEPT and channel creation;
cross-credential handoff is only an explicit SYSTEM-installed broker channel.
Dup/inheritance do not change its peer, and fd close/reuse cannot retarget a
retained request. Closed/revoked links or dead peer sessions return ESRCH, wrong fd/kind
EBADF; querying another process's fd is impossible. Ordinary same-session
links reject a sender whose credential differs from the bound peer.
(sec-wire, 2026-10-27: close keeps POSIX semantics for an inherited ordinary
endpoint. The bound subject's close revokes its side only when no other live
process with that credential still holds the endpoint, as after the
desktop's pair, spawn-with-fd-3, close(pair[1]) launch; the side then closes
at the last descriptor's release or with the subject's exit. Service links
are revoked at the subject's close as before. QEMU run of image ae977fbe:
every launched program failed with ESRCH.) Services
must hold an actual endpoint/subject reference across asynchronous work;
QUERY_PEER's copied answer alone is not a revocation-proof authorization lease.
Sec-k01 provides retained-subject primitives; later brokers use them.

**fx-instexit round 3 amendment (2026-11-27; design review
`build/codex/instexit-channel-review.md`, findings P2-1 and P2-2), to the
subject-exit rule above ("or with the subject's exit"), for ends of anonymous
pipes (`CIUKI_CHANNEL_PIPE`) only.** Windows keeps a pipe while any process
has a handle to it, and a duplicated or inherited handle is the same object
as its creator's: "An anonymous pipe exists until all pipe handles, both read
and write, have been closed" ([Anonymous Pipe Operations](https://learn.microsoft.com/en-us/windows/win32/ipc/anonymous-pipe-operations));
"A duplicated or inherited handle is a unique value, but it refers to the
same object as the original handle" ([Handle Inheritance](https://learn.microsoft.com/en-us/windows/win32/sysinfo/handle-inheritance)).
The end of the process that created the pipe closes that process's handles
and nothing else.

1. A side of an anonymous pipe is **held** while one of these exists, each
   for the credential the side is bound to (the whole 64-byte credential,
   session id included):
   - a descriptor of the end in another live process with that credential
     (inherited at spawn, or received as a channel attachment);
   - the end queued as a channel attachment on an endpoint that can still
     receive it: open, not revoked, bound subject live. The send admitted it
     only towards an endpoint bound to the end's own credential
     (`execution-abi.md`, fx-instexit amendment);
   - the end retained by a send that still waits for queue space, while the
     sending process is live and not stopping.
2. **Exit.** The bound subject's exit does not revoke a held side. The side
   stays bound to the ended subject: every read, write, inheritance and
   kernel use still requires a live caller with exactly that credential, so
   the exit transfers nothing to another credential or session and widens
   no right. No later close revokes the side (no holder is its bound
   subject); it closes at its last release, and the other side then sees the
   end of file or EPIPE as for any closed pipe.
3. **Revocation kept.** A side that nothing in (1) holds is revoked at the
   exit as before. A process with another credential, a process that is
   stopping, and every member of a session that is CLOSING (not live) are no
   holders, so logoff step 3 and the end of a REMOTE session revoke as
   before. Message endpoints, whose peer identity is one process, and
   service links are revoked at the subject's exit as before. Named pipes and
   mailslots are not on the subject-exit list and are unchanged.
4. **Close.** The close rule (sec-wire above) uses the same holders. A send
   that waits for queue space therefore holds its attached ends against a
   close of the sender's last descriptor, from before it retains the first
   end until the message is queued (the queue holds them) or the send is
   given up (signal, peer gone, sender stopping). When it is given up, an end
   its process holds through no descriptor any more is closed by the close
   rule at that moment: the held-back close takes effect.

Pipe sides handed to a remote shell by `proc_spawn_remote` are bound to that
shell (`channel_endpoint_handoff`), so (2) applies to them too: the shell's
children of the same REMOTE credential keep their standard handles after the
shell ends, until they close them or the REMOTE session ends.
Code: `src/kernel/proc/channel.c` `channel_end_held`, `channel_end_closed`,
`channel_security_revoke`, `pending_sends`. Host tests:
`tests/host/proc/pipe_test.c` `pipe_attachment_waits`, `pipe_creator_exit`;
record: [fx-instexit validation](../validation/fx-instexit.md), Round 3.

Privilege-family denial is EPERM before target-dependent side effects;
object/profile/target-scope denial EACCES, absent permitted pid/session ESRCH,
invalid fd EBADF, malformed record/flags EINVAL, unsupported version
EOPNOTSUPP, invalid span EFAULT, transient generation/slot/id exhaustion
EAGAIN, active/closing session or mapping barrier EBUSY, allocation ENOMEM,
persistent owner capacity ENOSPC, session admission refused until restart because of
forced-end leftovers (fx-sessionr3) ENOSPC, corrupt/unavailable committed metadata EIO.
No silent success, partial record output, uid truncation or new panic path.
All returned values use the existing errno constants, not a private numbering.
Existing file/worker APIs must additionally permit EACCES after revocation;
EROFS continues to mean actual read-only media. Win32 object denial maps to
ERROR_ACCESS_DENIED (5), privilege-required APIs to ERROR_PRIVILEGE_NOT_HELD
(1314), NT transport to STATUS_ACCESS_DENIED; DOS denial is error 5.

### Session launch and secure console (A1-2)

Operations 8..11 require uid 0 **and ROLE_LOGON** installed by PID 1. Other
SYSTEM services, administrators and public spawns of the same binary receive
EPERM. Use args.session_id plus args.spawn_address for a copied input record,
and args.output_address/output_bytes for a disjoint output record of exactly
its specified size. All other args inputs are zero. The record version/size,
zero flags/reserved, span pinning, unchanged-output-on-error and errno rules
above apply. All new output records must be nonzero/aligned/writable and exactly sized,
with the same overlap rejection as credential outputs. No separate unfrozen
supervisor entry may perform these handoffs.

For pre-session authentication LOGON may call SECURE_ENTER with session_id=0,
session_generation=0 and reason=ATTENTION only, querying/establishing the existing
trusted boot gate idempotently; if an interactive session already exists, this
session-0 form returns EBUSY instead. It returns that gate's actual console generation,
epochs and cookie; session 0 never gets user grants. SECURE_LEAVE(session 0) is
EACCES. SESSION_CREATE retains this console coordinator's current epochs rather
than resetting them; readiness activation still needs the authenticated launch
authority. SESSION_QUERY(0) remains outside the interactive-session query. This
is how LOGON binds BEGIN_AUTH before any user session exists.

| Operation | Input record | Result |
| --- | --- | --- |
| SESSION_LAUNCH | launch: version=1, size=96, purpose=DESKTOP or W32SRV, session_id matching args, session_generation from SESSION_QUERY (args.result); all other fields zero | Complete launch record. One child of each purpose per session; duplicates EBUSY. The child is prepared with that session's immutable credential and the fixed sealed-role image (`/Programs/desktop` or `/System/Win32/w32srv`), never an arbitrary spawn path. |
| LAUNCH_POLL | launch: version/size, session id/generation, purpose, launch_id/generation; remaining fields zero | Snapshot PREPARING/READY/RUNNING/FAILED with original pid/process generation, current session/service/grant generations and descriptors; error is zero except FAILED, then negative errno. No wait. A pending handshake returns PREPARING, not an erroneous partial launch. |
| SECURE_ENTER | console: version=1,size=64,session id/generation,reason=LOCK/SAVER/RESUME/ATTENTION; other fields zero | TRUSTED state, console/grant generations, console/authentication epochs, persistent authentication_required (0/1), one-use u64 restore cookie. Transition table below governs idempotence and lock precedence. |
| SECURE_LEAVE | console: exact current id/session/console/grant generations, reason, authentication_required, both epochs and restore cookie; state/reserved zero | USER only after release guards below and LOGON's matching owner authentication when required. Consumes cookie; stale/replayed binding EAGAIN, foreign session EACCES, pair not ready EBUSY. Never mints another session or credential. |

SESSION_CREATE still publishes kernel session ACTIVE, initially generation 1,
while presentation stays trusted. SESSION_QUERY returns current session generation
in args.result (state unchanged); no new session id is needed. Launch admission,
console handoff and CLOSING each advance the nonzero session generation; callers
refresh after a transition. Console, grant, launch, process, service and endpoint
generations and both epochs never wrap/reuse during a boot; exhaustion EAGAIN before mutation.
On a required secure transition, exhaustion keeps the neutral trusted screen
and allows terminal teardown/cleanup without allocating another generation.
A pending launch is bound to the stable session id and its retained object, not
to a user-supplied current PID. Its later POLL uses the current session generation;
the launch id/generation identifies the original child across other launches.

Before any child becomes runnable, SESSION_LAUNCH reserves all resources and
installs its role, session-scoped service registration, private safe console and
stdio, generated environment and descriptor bindings. Stdio 0..2 refers only to
that session's safe console (input EOF until ordinary ownership); it exposes no
SYSTEM log/history fd. child_console_fd is a duplicate session-log description;
child_ready_fd is the private readiness endpoint; desktop alone receives
child_display_fd/child_input_fd with grants initially **suspended**. w32srv alone
gets child_service_fd (accept-notification descriptor) and the scoped W32SRV role.
No authority fds for account/owner/raw disk/registry backing enter either child.
Unused output fds are -1. control_fd belongs to LOGON; all child_* numbers name
that child only and cannot be used as caller fds. Descriptor values are stable
through readiness; POLL returns -1 after failure/closure, never a recycled slot.
All role/readiness/grant/service descriptions are unconditionally noninheritable
and cannot be sent as channel attachments; clearing CLOEXEC cannot change this.
Ordinary children inherit credentials, never these roles or control endpoints.

Readiness uses the existing channel SEND from the child_ready_fd, exactly one
16-byte little-endian payload: version u32=1, launch_id u32, launch_generation
u32, status i32 (0 ready, negative errno failure); zero attachments. The kernel
checks the retained sending process/generation and assigned purpose. LOGON's
LAUNCH_POLL consumes this handshake; claimed uid/pid/purpose bytes cannot spoof
it. The child receives launch id/generation and fd numbers in kernel-generated
CIUKI_SESSION_*/CIUKI_LAUNCH_* environment labels (decimal values), and grant/
service labels appropriate to its purpose. These labels describe installed fds;
editing them grants nothing. Ready means the service registered and loaded the
correct profile/hive and the desktop has a complete concealed first frame.
Both children must be ready. The initial desktop launch captures the kernel's
current console_epoch/authentication_epoch in its two activation fields (caller
inputs zero). Desktop POLL may atomically change the pair to RUNNING and transfer
user presentation **only** if both captured epochs still match, the initial
logon activation grant remains unconsumed, authentication_required=0 and no
subsequent secure entry/service death has superseded it. Otherwise readiness
becomes READY, applications stay concealed and POLL never clears the gate.
w32srv readiness alone stays READY. LOGON must explicitly release the current
gate with SECURE_LEAVE after both are ready; that operation may perform the first
activation with current epochs and a current authentication proof if required.
Start w32srv then desktop, refreshing session generation between launches.
Maximum two launch records per session. Ready states are not unlock authority.

Prepare/copy/resource failure rolls back the unpublished child, role registration,
all endpoints/console/grants and charges, returning unchanged output. Once a child
is published, exit, negative handshake or the 30000 ms monotonic deadline produces
FAILED; stop the entire session pair, revoke descriptors/maps, enter CLOSING and
keep the trusted error gate. LOGON collects teardown before another logon. No
fallback user desktop or SYSTEM restart of a user process. Desktop/w32srv crash
after RUNNING likewise enters trusted presentation and closes that session;
registered role/endpoint generations are retired, never rebound to a new pid.

SECURE_ENTER masks user presentation first, stops user input delivery and drains
or fences every framebuffer mapping, acceleration batch and DOS/Win32 fullscreen
lease before returning success or displaying trusted credentials. A failed fence
keeps a neutral kernel-owned screen and no application input; EBUSY never restores
an exposed desktop. No waiting under the session lock. Application CPU execution,
files and background work continue while locked; only presentation/input is
suspended. Reject screenshot/readback/synthetic unlock routes. Returning from
trusted presentation creates fresh map/lease generations; stale mappings do not
become writable again. LOGON verifies the current owner's password via AUTH
before LEAVE whenever authentication_required=1, regardless of the most recent
reason. ATTENTION can return from the security menu without a password only
when authentication_required=0; a blank account
gets set-password guidance, never a claim of password protection. Kernel-observed
physical Ctrl+Alt+Delete enters this same trusted transition and notifies LOGON;
ordinary input cannot manufacture that event. Resume arms the transition before
restoring a user frame.

#### Secure-console transition table (A2-3)

The kernel session retains state TRUSTED/USER, authentication_required (initially
0), console_epoch and authentication_epoch (nonzero, inherited from the current
boot console coordinator, whose epochs start at 1), plus current
reason/cookie and the initial activation grant. The required bit persists across
trusted menu changes, launch readiness and all service respawns for that session;
it is cleared only by authenticated SECURE_LEAVE or terminal session teardown.
It is not a disk-persistent lock across a reboot; reboot destroys the session.
Every nonidempotent secure entry and LOGON/LOGON_UI/ACCOUNT death advances both
epochs, retires the old cookie and all attempts, and invalidates initial automatic
activation. USER restoration advances console_epoch and grant generation,
consumes the cookie and retires the successful authentication proof. A repeated
entry with the same reason while TRUSTED, same live LOGON binding and unchanged
required bit returns the existing tuple; it cannot reset an epoch or clear a bit.

| Current state / condition | Event | New state and release guard |
| --- | --- | --- |
| New session, pair preparing, required=0 | Both ready, desktop POLL | USER only with unchanged captured epochs and initial activation grant. Otherwise READY/TRUSTED until explicit current LEAVE. |
| USER or initial TRUSTED, required=0 | ATTENTION | TRUSTED, required=0, new epochs/cookie; initial activation revoked. Cancel/menu return requires current LOGON LEAVE and ready pair; it cannot rely on a later POLL. |
| Any live state | LOCK, protected SAVER or armed RESUME | Conceal first, TRUSTED, required=1, new epochs/cookie except same-binding idempotence. Owner authentication for that exact epoch is mandatory. |
| TRUSTED, required=1 (any reason) | ATTENTION / Ctrl+Alt+Delete | TRUSTED, required remains 1, new epochs/cookie. A security-menu Cancel cannot restore USER, even though the latest reason is ATTENTION. |
| TRUSTED, required=1 | Cancel, wrong password, stale outcome/cookie, late ready/POLL | Unchanged concealed state and required=1; no grant transfer. A stale LEAVE fails EAGAIN. |
| TRUSTED, required=1 | Current owner's correlated success and ready pair, current LOGON LEAVE | USER, clear required, consume proof/cookie, fresh console/grants; applications/credential remain the same. Pair not ready: EBUSY, remain concealed; retain only a still-current proof. |
| Any live state | LOGON/LOGON_UI/ACCOUNT death or respawn boundary | TRUSTED, set required=1 for any existing interactive session (boot gate has no owner). Advance epochs, revoke initial activation, attempts and cookie. No respawn/POLL releases presentation. |
| TRUSTED after service replacement | New registered LOGON ENTER | Fresh binding/cookie (even same reason), preserve required; require fresh owner authentication when set. A blank owner can only end the concealed session and use trusted logon/shutdown guidance; no empty-password unlock or false protected-lock claim. |
| Any | END_BEGIN/failed child/session teardown | CLOSING, trusted gate; revoke all restore/activation authority. Only END_COLLECT and new authenticated session admission can proceed. |

An authentication proof is LOGON's consumed AUTH_OUTCOME for the same retained
session/uid, UI endpoint, console generation, authentication_epoch, account and
service generations. Kernel LEAVE trusts only the registered SYSTEM LOGON role
to hold this proof; UI/DESKTOP fields cannot supply it. LOGON checks the tuple
again immediately before LEAVE. ENTER/physical attention/death and LEAVE are
serialized under the same console transition lock, without waiting under it.
A blank-account LOCK request is handled as set-password guidance before arming
a protected lock; physical secure attention can still conceal it. No path
silently treats an empty password as an authenticated unlock.

PID 1 restarts only fixed trusted roles with fresh generations. Service restart
keeps applications running concealed, obtains a new ENTER binding and discards
all old successes. If trusted UI cannot restart, retain neutral error/shutdown
presentation. Session termination uses END_BEGIN/END_COLLECT, not an unlock
shortcut. Sec-k01 supplies operations/state machine and host grant adapter;
sec-k07 qualifies every real display/input backend before a secure-lock claim.
(sec-k07, 2026-10-27, details in [sec-k07](../validation/sec-k07.md): the
merged native input queue consumes physical Ctrl+Alt+Delete only once a LOGON
role exists, so the interim desktop keeps its Task Manager sequence until
sec-user-03; LOGON is notified through LOGON_UI, which receives
CIUKI_INPUT_ATTENTION on its trusted input grant and relays LOCK_EVENT.
Concealing a visible session also waits for a neutral kernel frame; SECURE_ENTER
returns EBUSY until then. END_COLLECT stays CLOSING until PID 1 has ended the
session's DOS VMs and no Win32 object of the session remains. fx-sessionr3: after a
forced end, END_COLLECT may report DEAD with the contained leftovers L1-L3 of
"Forced session end and contained leftovers" above, never before containment.)

Mandatory H01/H09 sequences, repeated with service generations/process/fd reuse:
(1) pending launch -> SECURE_ENTER(LOCK) -> both ready -> LAUNCH_POLL: READY and
concealed, no handoff until current authenticated LEAVE; (2) LOCK -> physical
Ctrl+Alt+Delete -> Cancel: required stays 1, no desktop frame/input; (3) insert
LOGON, LOGON_UI and ACCOUNT restart separately between entry/readiness/Cancel
and between successful AUTH_OUTCOME/LEAVE in those sequences: old attempts,
cookies/epochs and initial activation fail, fresh owner authentication alone
restores the session. Check unchanged application progress and credential.

### Service identities, connection and retained subjects (A1-3)

Boot role images are `/System/Services/logon`, `/System/Services/logon-ui`,
`/System/Services/accounts`, `/System/Services/registry`; OWNER is the kernel
endpoint, SETUP the sealed `/Programs/setup` entry on Setup media. PID 1 installs
LOGON_UI's secure display/input/console descriptions before publication, never
SYSTEM log/history fds. They are unconditionally noninheritable and distinct
from suspended user grants; console transitions activate exactly one domain.
Service restart is fixed-manifest respawn with a fresh role/generation, not
public registration of any path. All listed binaries/configuration/ancestors
are SYSTEM-maintenance-only anchors.

Role is kernel process metadata separate from uid/groups; it is never a writable
credential flag. PID 1 registers one live LOGON, LOGON_UI, ACCOUNT, OWNER and
REGISTRY from the sealed boot manifest (OWNER may be a kernel endpoint), and
boot-only SETUP on installation media. SESSION_LAUNCH alone registers DESKTOP
and W32SRV for an admitted session. Bootstrap/respawn checks protected image,
parents, session and generation before publication; a public copy/spawn/exec gets
ROLE_NONE. No public REGISTER operation, PID/name discovery or administrator role
registration. uid 0 without the required role is denied. Singleton death removes
the registration; only PID 1 can reestablish it with a fresh service generation.
Singleton service generations are scoped by role, start at 1 on first bootstrap
each boot and increase on every death/respawn, without reuse. Both AUTH/ACCOUNTS
use ACCOUNT's same role generation. Initial LOGON=1 and ACCOUNT=1, plus ACCOUNT
and LOGON's consumed in-memory latch, are required for AUTOLOGON; a role restart
cannot lose the latch and then impersonate its first instance. No public boot-id
or autologon-latch operation is added.

| Service id / registered server | Allowed connecting clients and purpose |
| --- | --- |
| 1 AUTH / ACCOUNT | LOGON_UI: LIST only. LOGON: LIST, complete CHALLENGE/verification/ENROLL_PLAN/ENROLL relay and retained-ready-tuple AUTOLOGON. ACCOUNT trusts only LOGON to forward the kernel-observed UI->LOGON endpoint generation; no direct UI verification/session primitive. |
| 2 ACCOUNTS / ACCOUNT | Admitted native/Win32 client: filtered lookup, authorized PROFILE, self-password/picture change, caller-owned RESERVE/STATUS; administrator management checked on each request, not merely CONNECT. LOGON and LOGON_UI can get public state. |
| 3 OWNER / OWNER | ACCOUNT, or boot SETUP only for explicit confirmed repair of an identified installation: full destination batch in main section 3.5. Initial Setup stages data without owner COMMIT; installed ACCOUNT promotes the seed. A uid supplied by a caller is not a subject. |
| 4 REGISTRY / REGISTRY | Admitted native/Win32 clients and registered same-session W32SRV: logical key operations authorized as retained subject, never raw backing paths; machine restart maintenance additionally requires the broker's administrator-checked queue protocol. |
| 5 LOGON / LOGON | ACCOUNT: AUTH_OUTCOME only, success or failure with full attempt correlation. LOGON_UI: ENROLL_PLAN/BEGIN_AUTH/SUBMIT_AUTH and trusted lock/menu/power events. Same-session kernel-established DESKTOP: SESSION_LOCK only, never unlock/authentication/menu-return. Other roles/scopes denied. |
| 6 W32SRV / W32SRV | Admitted same-session clients, native or Win32, for existing supported registry/USER compatibility work; another session cannot choose a target session id. |

SERVICE_CONNECT inputs args.spawn_address -> link (version=1,size=64,service,
other fields zero), output_address/bytes -> disjoint 64-byte link; args.session_id
is zero. Kernel selects the registered role and, for service 6, the caller's
immutable session. It returns caller endpoint_fd, endpoint_generation, server_role,
peer pid/process generation/role, caller session_id and service_generation.
No server: ESRCH. Forbidden role/scope: EPERM/EACCES. SERVICE_ACCEPT uses the same
input/output shape and registered service id; only that server role/generation
may accept. Empty backlog EAGAIN. It returns the server fd and actual retained
client metadata, with server_role naming itself.
SERVICE_LISTEN (15, fx-acceptwake) uses the same input/output shape and the
same registered-server check as ACCEPT. It installs a noninheritable,
close-on-exec listening descriptor and returns it in endpoint_fd, with
service, server_role, session_id and service_generation. Following POSIX
accept()/poll() for a listening socket, poll (call 88) reports POLLIN on it
exactly while ACCEPT would return a link to the polling process, and never
POLLHUP or POLLERR. Its readiness re-checks the role on every poll, so the
descriptor carries no authority. Every CONNECT wakes poll waiters
(`channel_service_offered`), as a delivered message does. A server includes
the descriptor in its wait set while it has a free link slot, accepts in the
pass that poll reports it, and keeps idle timeouts only for its own timers.
The Win32 service namespace has the same descriptor (W32_SVC_LISTEN, 10)
for the registered native desktop/w32srv. Refuse before allocating if no
live registration, slot or capacity. Endpoint pairs are connected and both sides
bound before publication with one shared endpoint_generation per pair,
noninheritable/nontransferable even to a same-uid child.
Clients cannot choose/inherit the server end or clear its restrictions.
QUERY_PEER remains the credential query; link peer_role is kernel output and
services also use the retained internal subject rather than trusting copied bytes.

SERVICE_CANCEL input link includes service, owned endpoint_fd/generation and
nonzero request_id_lo/hi; others zero, no output buffer. This is **best effort
before server admission**, not a durable-state oracle (A2-4). Admission for this
purpose is the first successful dequeue/copy of any fragment of that request to
the server process; channel receive and CANCEL serialize that dequeue against
queue removal. args.result=1 only if no fragment has reached the server and all
queued fragments/reassembly have been discarded atomically. args.result=0 means
**irrevocable-or-unknown**: some fragment was admitted, the request completed,
or it cannot prove pre-admission cancellation. It does not promise a commit or
an abort. A partial admitted body may still fail validation without mutation. result=1
concerns this transport attempt only: cancelling an unadmitted retry does not
undo an earlier same-operation-id commit; STATUS remains authoritative.
No server-side durable admission/completion notification is required: kernel
transport deliberately makes no claim about COMMIT_REQUIRED or service storage.

Close/session revocation/death discards future replies and unadmitted work;
accepted work retains its subject and follows the service's durable recovery
protocol. No cancelled reply/attachment may reach a new endpoint/session.
Revoked subjects cannot admit new effects; an already durable COMMIT_REQUIRED
intent is finished only by ACCOUNT's explicit SYSTEM recovery subject. Clients
resolve uncertain mutations through caller-authorized ACCOUNTS STATUS=7 with
the persisted client_operation_id, not OWNER STATUS (ordinary clients cannot
connect there). Same-id retry never reexecutes a committed/expired operation.
A fresh connection always has a fresh endpoint generation; it cannot continue
an old transport request by reusing its fd/request_id. Durable status does not
restore the revoked session or grant another user's result. H01/H03 race cancel
against first dequeue, durable intent, OWNER COMMIT, reply loss and reconnect.

Reuse `channel_connect` (`channel.c:307-326`) duplex queues/description accounting,
close/wait/poll cleanup, extending it with retained peer credentials/process and
endpoint generations, role registry and enforced no-inherit/no-transfer bits.
Reuse the accepted-link lifecycle from `win32/service.c:191-242`, replacing its
hard-coded global server assumptions with per-session W32SRV lookup. Existing
Win32 service ids 1..2 stay in their old namespace; do **not** reinterpret them as
these call-101 ids or just widen the old range check. Native adapters connect
through call 101. Win32 service-2 registry connection resolves to its registered
session W32SRV; the new direct broker adapter uses SECURITY service 4. Unchanged
legacy dispatch cannot grant a new role or bypass these checks.

Service framing (private protocol schema 1, not a change to ciuki_channel_message):
one channel message <=256 bytes, no attachments, 64-byte header and <=192-byte
fragment. All fields little-endian, no padding:

| Header offset | Field |
| --- | --- |
| 0 | u32 magic=0x31435343 (bytes CSC1) |
| 4 | u32 version=1 |
| 8 | u32 header_bytes=64 |
| 12 | u32 service_id, matching the connected endpoint |
| 16 | u32 operation, endpoint-specific; unknown returns EOPNOTSUPP |
| 20 | u32 flags: REQUEST=1 or REPLY=2, no other bits |
| 24 | u64 request_id, monotonic nonzero per connection |
| 32 | u32 endpoint_generation, matching the kernel endpoint |
| 36 | u32 fragment_bytes (0..192) |
| 40 | u64 expected_service_data_generation (0 only for pure reads/bootstrap) |
| 48 | i32 status: 0 request/success, negative errno failure |
| 52 | u32 total_body_bytes (0..8192) |
| 56 | u32 fragment_offset |
| 60 | u32 reserved=0 |

Fragments must be contiguous/in order, identical header metadata except offset/
fragment length, exact final total; reject overlaps, gaps, replayed request ids,
unknown flags and mismatched actual message size. One exchange per endpoint,
eight globally, at most 8192 bytes reassembly per exchange; reserve before copy,
EAGAIN for queue pressure, ENOMEM for allocation, EINVAL for malformed framing.
Empty body is one zero-fragment frame. Reply has same request/service/endpoint
identity; failure has no body. No request begins until its complete body validates.
Incomplete reassembly or unaccepted dispatch times out at 5000 ms; an accepted KDF
uses its separate one-worker policy, durable I/O uses storage deadlines. Cancel
via call 101, not forged CANCEL message bytes. Reply buffers/queued work retain
the original subject through final drain; late replies are discarded on revocation.
The per-endpoint service body codecs are in the main contract (accounts/owner)
and the registry contract as amended by main section 6.2 (logical key operations).

Internal retained-subject interface delivered by sec-k01:
`security_subject_acquire_endpoint(process, fd, endpoint_generation, &subject)`
retains peer process **generation**, immutable credential/session, role and link
revocation generation; `security_subject_get/put` balances worker lifetimes;
`security_subject_check(subject, action, scope)` revalidates liveness/scope before
side effects; reply delivery checks the original link/request generation. Values
never come from request uid/pid strings. Queued workers carry the reference into
VFS/registry adapters, cannot substitute their SYSTEM credential and cannot use
a copied QUERY_PEER response as a durable authorization lease. Boot owner/registry
maintenance uses a separately explicit kernel subject. Missing or revoked subject
fails EACCES/ESRCH, releases charges and returns normally without panic.

### Read-only token/SID facade and privilege view

Sec-k01 implements native credential queries, not new W32 token opcodes.
Sec-k06 supplies kernel token-object handles and sec-user-05 supplies the SDK
facade using this same credential/query authorization. Query tokens are
noninheritable, closeable, session-bound handles, never transferable authority
or a credential-setter input. The handle retains its immutable subject and
revocation generation; cross-user/session duplication is refused. A live
process exiting invalidates new process queries; a retained query token remains
readable only while its owning session is live, then is revoked at teardown.

Use local account SID S-1-5-21-A-B-C-uid, SYSTEM S-1-5-18 and built-in groups
S-1-5-32-544/545/546. SYSTEM's native group 0 has no fabricated built-in group
SID: TokenPrimaryGroup maps to S-1-5-18. A/B/C come from protected per-install
entropy-backed first-boot state (M-Q6). No network lookup, impersonation,
assignment, ACL editing, SeDebug/SeTcb or automatic elevation is added.

TokenUser and TokenOwner are the account SID; TokenGroups contains the actual
non-SYSTEM membership with attributes SE_GROUP_MANDATORY(1) |
SE_GROUP_ENABLED_BY_DEFAULT(2) | SE_GROUP_ENABLED(4) = 7. For SYSTEM the group
view contains S-1-5-18 with those attributes. TokenPrimaryGroup is Users/Guests
as above; TokenType=TokenPrimary(1); TokenSessionId is the kernel session.
GetTokenInformation supports only these classes and TokenPrivileges, following
the existing 32-bit Windows SDK layouts and required-buffer-size semantics.
No Windows pointer-bearing TOKEN_* record crosses SYS_SECURITY: the SDK
builds caller-local SID/pointer layouts from the retained kernel query handle.
OpenProcessToken accepts TOKEN_QUERY only; changing rights are denied.
CheckTokenMembership(NULL,...) checks the authenticated current user/groups;
an explicit primary-token handle fails ERROR_BAD_TOKEN_TYPE(1349), as required
by the Microsoft API. DuplicateToken/impersonation remain outside this step.

Freeze the privilege names below as CiukiOS's read-only operation view. LUIDs
are local opaque pairs (LowPart listed, HighPart=0), not a claim of Windows
internal LUID numbers. LookupPrivilegeValue resolves only these names for the
local machine; unknown name ERROR_NO_SUCH_PRIVILEGE(1313), unsupported remote
lookup ERROR_NOT_SUPPORTED(50). TokenPrivileges lists granted entries only,
attributes SE_PRIVILEGE_ENABLED_BY_DEFAULT(1) | SE_PRIVILEGE_ENABLED(2) = 3.

| Name / local LUID LowPart | SYSTEM | Administrator | Standard / Guest |
| --- | --- | --- | --- |
| SeShutdownPrivilege / 1 | Granted | Granted in an interactive session | Granted in an interactive session |
| SeSystemtimePrivilege / 2 | Granted | Granted | Absent |
| SeLoadDriverPrivilege / 3 | Granted | Granted to request supported managed driver changes | Absent |

Privilege queries never skip operation scope, exclusive leases, unsupported
loader checks or SYSTEM-only sealed-file maintenance. Local shutdown still
requires the active session/coordinator; driver privilege enables an approved
management request, never arbitrary kernel code or direct ports. There is no
separate SeTimeZonePrivilege in this XP-inspired subset. AdjustTokenPrivileges,
SetTokenInformation, LogonUser, CreateProcessAsUser and thread-token assignment
fail explicitly using existing typed refusal conventions. Authoritative
checks always occur in the kernel/broker, not in client-built SID memory.

### Implementation obligations

Add every new record and public constant, including syscall/version/uid/gid,
array bounds, credential/end flags, all fourteen operations, role/service ids,
launch purposes/states/timeouts and console reasons/states, to
`tests/host/abi_layout_test.c` with independent literal size/alignment/offset/
array-length/value expectations. Keep one field per line in abi.h and public
SDK copies; synchronize kernel/SDK layout extraction and the i686 JSON oracle.
Run the ABI section of `scripts/test/host_kernel_tests.sh` serially under
`nice -n 19`, preserving its existing sanitizer policy, then
`python3 scripts/gen_api_reference.py`. Extend public Win32 record/constant
oracles when sec-k06/sec-user-05 publish token headers. No such command runs in
this documentation-only task. Future vendoring that includes a .c file also
requires an nm duplicate-external-symbol check against linked libraries.

## Bounded cost, errors and authentication storage

Fixed initial limits are at most 32 static policy prefixes, 32 registered
profile roots on the system volume, 256 creator-owned root entries per volume,
eight groups and four
session records including closing/provisional records. These are reviewable
metadata bounds, not a change to process/VM memory caps. At 64 processes,
one inline 64-byte public-shaped credential would cost at most 4096 bytes;
shared internal records can reduce that. Actual node/handle-label and trie
costs must be measured in sec-k02/sec-k03 rather than claimed free.

Permission checks on read/write/fault/writeback are O(1): subject/session
state, granted operation mask, policy generation, mount/media generation
and node label. Prefix selection is bounded by path components and at most
32 static rules at initial resolution. Ownership is inherited from registered
root anchors (32 profiles plus at most 256 creator records per volume), without scanning the owner
database on each open. Permission checks perform no PBKDF2, registry parsing,
disk I/O or whole-profile scan. Existing lookups already read directory
entries; resolving an alias adds no independent security-name scan.
No disk read is added to a warm fd read/write. At most eight group
comparisons are needed at credential creation; an internal precomputed
administrator bit may be cached only as a derived kernel value.

The owner map is loaded/validated once at protected mount/provision and
updated transactionally. No authentication or settings locks on scheduler,
IRQ, sector-transfer or per-pixel paths. Registry/service operations carry
retained subjects, with no account database access per file operation.
Namespace locks protect identity/commit; service locks must be released
before calling into blocking storage. Use timed recoverable synchronization
for new locks so existing lock-cycle assertions do not become new user-
triggerable panic paths.

Account verifiers remain PBKDF2-HMAC-SHA-256, 16-byte fresh getentropy salt
and 32-byte verifier with constant-time comparison and secret erasure.
Keep G32's 10,000 iterations as the initial versioned work factor. The
account format must record algorithm/iterations per verifier, validate a
bounded iteration range before work and support future rehash on successful
authentication. Entropy-not-ready returns a retryable failure; it never
substitutes a tick counter or weak salt. Only the SYSTEM account service
reads database/verifiers, including their temporary/backup/recovery files.
Never send salt/verifier/password in logs, process arguments, environment,
registry exports, crash-report records or a token query.

PBKDF2 runs on one bounded service worker with a bounded request queue.
Cancelled/unknown-user/disabled-account attempts do not bypass scheduling
bounds or leak verifier records. Rate-limit attempts without holding global
locks during derivation. The approved account lockout threshold is
zero: failed guesses never create an indefinite lockout or disable the
recovery account. A delayed retry/backoff is not a persisted account lock.
M-Q5/K-Q6 fix a 1000 ms monotonic retry interval after failure, no persistent
lockout, one active KDF and one pending trusted-gate request; excess work
returns EAGAIN without growing a queue. M-Q2/K-Q7 leave ready-image uid 500
unset and unauthenticatable until an administrator sets an 8-63-byte password.
Custom accounts/Guest also require 8-63 printable ASCII bytes; only the sole
enabled ready-image CiukiUser may have an empty password while its exception
is unretired (A1-1). All lost/corrupt administrator
verifiers require explicit Setup CD repair (main contract section 5.3).

Target acceptance measures derivation on the PIII baseline with the
production SHA-256 implementation and records median/max latency and UI
responsiveness under load. The common target is <=1000 ms per verification,
not a measured result. Do not tune down to that range without lead review;
do not perform KDFs while holding the VFS, session or input/display locks.

| Failure | Required containment |
| --- | --- |
| Unknown/missing credential, malformed service request | Deny before side effects; cleanup temporary allocations; no fallback to SYSTEM or CiukiUser. |
| Account database corrupt/missing after provisioning | Refuse normal/automatic logon and offer authenticated recovery when usable records exist; no auto-recreation of empty-password accounts. |
| Interrupted account/profile transaction | Recover old committed state or complete the authenticated transaction; no account visible with an unprotected root. |
| Account service crash/stale lock | Revoke its endpoint, drop its kernel lock ownership, cancel pending authentication, recover journal, restart through supervisor; untrusted clients cannot claim its role. |
| Session/uid/policy-generation exhaustion | Return bounded error; never wrap/reuse. |
| OOM / full disk / write protection / broken mount | Preserve old policy; refuse publication/mutation; return normal error and keep recovery evidence. |
| Policy change/rename versus open/write/map | Revalidate or refuse EBUSY/EACCES; no previously approved input string reused as authorization. |
| Logoff versus worker/VM/APC/service reply | Subject remains retained until safe drain, then revoked; next session receives no stale data or authority. |
| Corrupt FAT/aliases/foreign owner map | Deny managed-root access or quarantine/read-only per storage contract; do not turn malformed policy into public data. |
| Denial-log flooding | Bounded counters/rate-limited fixed diagnostic records; no paths/passwords/private buffer content in public logs; logging failure does not panic. |

## Complete syscall and action inventory

The tables below inventory callable operations, including device commands
and multiplexed subactions. Geometry, errno, pixel formats, status bits,
event codes and record fields are parameters/results, not additional calls.
They inherit the enclosing row's authorization and cannot be used to bypass
it. Unknown/reserved operations retain their existing rejection.

The native table gives one row for each published CIUKI_SYS_* symbol in
abi.h, including reserved 6–15. The evidence column names the current
entry/implementation; the declaration citation is the exact baseline line.
Current "process/own fd" means there is no uid/session check today; it is
not a statement that credentials already exist.

| Number / symbol | Current authority | Proposed class / condition | Current evidence |
| --- | --- | --- | --- |
| 0 CIUKI_SYS_EXIT | F0 caller; bounded buffers/arguments; no identity role. | anyone; own execution/diagnostic data only | src/kernel/include/ciuki/abi.h:669; docs/design/execution-abi.md:194; src/kernel/core/syscall.c:125 |
| 1 CIUKI_SYS_YIELD | F0 caller; bounded buffers/arguments; no identity role. | anyone; own execution/diagnostic data only | src/kernel/include/ciuki/abi.h:670; docs/design/execution-abi.md:194; src/kernel/core/syscall.c:125 |
| 2 CIUKI_SYS_DEBUG_WRITE | F0 caller; bounded buffers/arguments; no identity role. | anyone; own execution/diagnostic data only | src/kernel/include/ciuki/abi.h:671; docs/design/execution-abi.md:194; src/kernel/core/syscall.c:125 |
| 3 CIUKI_SYS_PROBE_REPORT | F0 caller; bounded buffers/arguments; no identity role. | anyone; own execution/diagnostic data only | src/kernel/include/ciuki/abi.h:672; docs/design/execution-abi.md:194; src/kernel/core/syscall.c:125 |
| 4 CIUKI_SYS_SLEEP_MS | F0 caller; bounded buffers/arguments; no identity role. | anyone; own execution/diagnostic data only | src/kernel/include/ciuki/abi.h:673; docs/design/execution-abi.md:194; src/kernel/core/syscall.c:125 |
| 5 CIUKI_SYS_PROBE_QUERY | F0 caller; bounded buffers/arguments; no identity role. | anyone; own execution/diagnostic data only | src/kernel/include/ciuki/abi.h:674; docs/design/execution-abi.md:194; src/kernel/core/syscall.c:125 |
| 6 CIUKI_SYS_RESERVED_6 | Reserved, ENOSYS. | No class/grant: remain ENOSYS | src/kernel/include/ciuki/abi.h:675; docs/design/execution-abi.md:187 |
| 7 CIUKI_SYS_RESERVED_7 | Reserved, ENOSYS. | No class/grant: remain ENOSYS | src/kernel/include/ciuki/abi.h:676; docs/design/execution-abi.md:187 |
| 8 CIUKI_SYS_RESERVED_8 | Reserved, ENOSYS. | No class/grant: remain ENOSYS | src/kernel/include/ciuki/abi.h:677; docs/design/execution-abi.md:187 |
| 9 CIUKI_SYS_RESERVED_9 | Reserved, ENOSYS. | No class/grant: remain ENOSYS | src/kernel/include/ciuki/abi.h:678; docs/design/execution-abi.md:187 |
| 10 CIUKI_SYS_RESERVED_10 | Reserved, ENOSYS. | No class/grant: remain ENOSYS | src/kernel/include/ciuki/abi.h:679; docs/design/execution-abi.md:187 |
| 11 CIUKI_SYS_RESERVED_11 | Reserved, ENOSYS. | No class/grant: remain ENOSYS | src/kernel/include/ciuki/abi.h:680; docs/design/execution-abi.md:187 |
| 12 CIUKI_SYS_RESERVED_12 | Reserved, ENOSYS. | No class/grant: remain ENOSYS | src/kernel/include/ciuki/abi.h:681; docs/design/execution-abi.md:187 |
| 13 CIUKI_SYS_RESERVED_13 | Reserved, ENOSYS. | No class/grant: remain ENOSYS | src/kernel/include/ciuki/abi.h:682; docs/design/execution-abi.md:187 |
| 14 CIUKI_SYS_RESERVED_14 | Reserved, ENOSYS. | No class/grant: remain ENOSYS | src/kernel/include/ciuki/abi.h:683; docs/design/execution-abi.md:187 |
| 15 CIUKI_SYS_RESERVED_15 | Reserved, ENOSYS. | No class/grant: remain ENOSYS | src/kernel/include/ciuki/abi.h:684; docs/design/execution-abi.md:187 |
| 16 CIUKI_SYS_SPAWN | Parent process; ordinary fd inheritance; path/parent delegation can add roles. | own-session; child inherits credential; alternate credential SYSTEM only | src/kernel/include/ciuki/abi.h:685; src/kernel/proc/spawn.c:329; src/kernel/proc/spawn.c:363 |
| 17 CIUKI_SYS_WAITPID | Direct child wait/reap. | own-session; existing child relation still required | src/kernel/include/ciuki/abi.h:686; docs/design/execution-abi.md:1108 |
| 18 CIUKI_SYS_GETPID | Caller process identifiers. | anyone; self | src/kernel/include/ciuki/abi.h:687; src/kernel/proc/syscalls_proc.c:301 |
| 19 CIUKI_SYS_GETPPID | Caller process identifiers. | anyone; self | src/kernel/include/ciuki/abi.h:688; src/kernel/proc/syscalls_proc.c:301 |
| 20 CIUKI_SYS_THREAD_CREATE | Own process/thread/address space; native personality restrictions. | own-session; self, no credential changes | src/kernel/include/ciuki/abi.h:689; src/kernel/proc/syscalls_proc.c:286 |
| 21 CIUKI_SYS_THREAD_EXIT | Own process/thread/address space; native personality restrictions. | own-session; self, no credential changes | src/kernel/include/ciuki/abi.h:690; src/kernel/proc/syscalls_proc.c:286 |
| 22 CIUKI_SYS_TLS_SET | Own process/thread/address space; native personality restrictions. | own-session; self, no credential changes | src/kernel/include/ciuki/abi.h:691; src/kernel/proc/syscalls_proc.c:286 |
| 23 CIUKI_SYS_WAIT_WORD | Own process/thread/address space; native personality restrictions. | own-session; self, no credential changes | src/kernel/include/ciuki/abi.h:692; src/kernel/proc/syscalls_proc.c:286 |
| 24 CIUKI_SYS_WAKE_WORD | Own process/thread/address space; native personality restrictions. | own-session; self, no credential changes | src/kernel/include/ciuki/abi.h:693; src/kernel/proc/syscalls_proc.c:286 |
| 25 CIUKI_SYS_MMAP | Own process/thread/address space; native personality restrictions. | own-session; self, no credential changes | src/kernel/include/ciuki/abi.h:694; src/kernel/proc/syscalls_proc.c:286 |
| 26 CIUKI_SYS_MUNMAP | Own process/thread/address space; native personality restrictions. | own-session; self, no credential changes | src/kernel/include/ciuki/abi.h:695; src/kernel/proc/syscalls_proc.c:286 |
| 27 CIUKI_SYS_MPROTECT | Own process/thread/address space; native personality restrictions. | own-session; self, no credential changes | src/kernel/include/ciuki/abi.h:696; src/kernel/proc/syscalls_proc.c:286 |
| 28 CIUKI_SYS_BRK | Own process/thread/address space; native personality restrictions. | own-session; self, no credential changes | src/kernel/include/ciuki/abi.h:697; src/kernel/proc/syscalls_proc.c:286 |
| 29 CIUKI_SYS_OPEN | Path/flags/share/mount checks; no uid policy. | own-session plus path policy; administrator/SYSTEM where prefix requires | src/kernel/include/ciuki/abi.h:698; src/kernel/proc/syscalls_file.c:332; src/kernel/proc/fdtable.c:197 |
| 30 CIUKI_SYS_READ | Owned fd/access mode; Win32 System restriction; raw sectors separately routed. | own-session and retained object policy; raw/admin/SYSTEM exceptions below | src/kernel/include/ciuki/abi.h:699; src/kernel/proc/syscalls_file.c:141; src/kernel/proc/fdtable.c:314 |
| 31 CIUKI_SYS_WRITE | Owned fd/access mode; Win32 System restriction; raw sectors separately routed. | own-session and retained object policy; raw/admin/SYSTEM exceptions below | src/kernel/include/ciuki/abi.h:700; src/kernel/proc/syscalls_file.c:141; src/kernel/proc/fdtable.c:314 |
| 32 CIUKI_SYS_PREAD | Owned fd/access mode; Win32 System restriction; raw sectors separately routed. | own-session and retained object policy; raw/admin/SYSTEM exceptions below | src/kernel/include/ciuki/abi.h:701; src/kernel/proc/syscalls_file.c:141; src/kernel/proc/fdtable.c:314 |
| 33 CIUKI_SYS_PWRITE | Owned fd/access mode; Win32 System restriction; raw sectors separately routed. | own-session and retained object policy; raw/admin/SYSTEM exceptions below | src/kernel/include/ciuki/abi.h:702; src/kernel/proc/syscalls_file.c:141; src/kernel/proc/fdtable.c:314 |
| 34 CIUKI_SYS_LSEEK64 | Owned fd/kind/access flags/share/volume state; no uid policy. | own-session and retained policy; close/drain cleanup allowed after revocation | src/kernel/include/ciuki/abi.h:703; src/kernel/proc/syscalls_file.c:235; src/kernel/proc/syscalls_file.c:429 |
| 35 CIUKI_SYS_CLOSE | Owned fd/kind/access flags/share/volume state; no uid policy. | own-session and retained policy; close/drain cleanup allowed after revocation | src/kernel/include/ciuki/abi.h:704; src/kernel/proc/syscalls_file.c:235; src/kernel/proc/syscalls_file.c:429 |
| 36 CIUKI_SYS_FSTAT | Owned fd/kind/access flags/share/volume state; no uid policy. | own-session and retained policy; close/drain cleanup allowed after revocation | src/kernel/include/ciuki/abi.h:705; src/kernel/proc/syscalls_file.c:235; src/kernel/proc/syscalls_file.c:429 |
| 37 CIUKI_SYS_STAT | Caller cwd/path namespace and FAT/share checks; no uid policy. | own-session plus object/parent path policy; administrator/SYSTEM for protected mutations | src/kernel/include/ciuki/abi.h:706; src/kernel/proc/syscalls_file.c:323 |
| 38 CIUKI_SYS_GETDENTS | Owned fd/kind/access flags/share/volume state; no uid policy. | own-session and retained policy; close/drain cleanup allowed after revocation | src/kernel/include/ciuki/abi.h:707; src/kernel/proc/syscalls_file.c:235; src/kernel/proc/syscalls_file.c:429 |
| 39 CIUKI_SYS_MKDIR | Caller cwd/path namespace and FAT/share checks; no uid policy. | own-session plus object/parent path policy; administrator/SYSTEM for protected mutations | src/kernel/include/ciuki/abi.h:708; src/kernel/proc/syscalls_file.c:323 |
| 40 CIUKI_SYS_RMDIR | Caller cwd/path namespace and FAT/share checks; no uid policy. | own-session plus object/parent path policy; administrator/SYSTEM for protected mutations | src/kernel/include/ciuki/abi.h:709; src/kernel/proc/syscalls_file.c:323 |
| 41 CIUKI_SYS_RENAME | Caller cwd/path namespace and FAT/share checks; no uid policy. | own-session plus object/parent path policy; administrator/SYSTEM for protected mutations | src/kernel/include/ciuki/abi.h:710; src/kernel/proc/syscalls_file.c:323 |
| 42 CIUKI_SYS_UNLINK | Caller cwd/path namespace and FAT/share checks; no uid policy. | own-session plus object/parent path policy; administrator/SYSTEM for protected mutations | src/kernel/include/ciuki/abi.h:711; src/kernel/proc/syscalls_file.c:323 |
| 43 CIUKI_SYS_DUP | Owned fd/kind/access flags/share/volume state; no uid policy. | own-session and retained policy; close/drain cleanup allowed after revocation | src/kernel/include/ciuki/abi.h:712; src/kernel/proc/syscalls_file.c:235; src/kernel/proc/syscalls_file.c:429 |
| 44 CIUKI_SYS_DUP2 | Owned fd/kind/access flags/share/volume state; no uid policy. | own-session and retained policy; close/drain cleanup allowed after revocation | src/kernel/include/ciuki/abi.h:713; src/kernel/proc/syscalls_file.c:235; src/kernel/proc/syscalls_file.c:429 |
| 45 CIUKI_SYS_FCNTL | Owned fd/kind/access flags/share/volume state; no uid policy. | own-session and retained policy; close/drain cleanup allowed after revocation | src/kernel/include/ciuki/abi.h:714; src/kernel/proc/syscalls_file.c:235; src/kernel/proc/syscalls_file.c:429 |
| 46 CIUKI_SYS_FSYNC | Owned fd/kind/access flags/share/volume state; no uid policy. | own-session and retained policy; close/drain cleanup allowed after revocation | src/kernel/include/ciuki/abi.h:715; src/kernel/proc/syscalls_file.c:235; src/kernel/proc/syscalls_file.c:429 |
| 47 CIUKI_SYS_FTRUNCATE | Owned fd/kind/access flags/share/volume state; no uid policy. | own-session and retained policy; close/drain cleanup allowed after revocation | src/kernel/include/ciuki/abi.h:716; src/kernel/proc/syscalls_file.c:235; src/kernel/proc/syscalls_file.c:429 |
| 48 CIUKI_SYS_GETCWD | Caller cwd/path namespace and FAT/share checks; no uid policy. | own-session plus object/parent path policy; administrator/SYSTEM for protected mutations | src/kernel/include/ciuki/abi.h:717; src/kernel/proc/syscalls_file.c:323 |
| 49 CIUKI_SYS_CHDIR | Caller cwd/path namespace and FAT/share checks; no uid policy. | own-session plus object/parent path policy; administrator/SYSTEM for protected mutations | src/kernel/include/ciuki/abi.h:718; src/kernel/proc/syscalls_file.c:323 |
| 50 CIUKI_SYS_CLOCK_GETTIME | Clock query / calling thread sleep. | anyone; CPU clock and sleep are self only | src/kernel/include/ciuki/abi.h:719; src/kernel/proc/syscalls_file.c:432 |
| 51 CIUKI_SYS_NANOSLEEP | Clock query / calling thread sleep. | anyone; CPU clock and sleep are self only | src/kernel/include/ciuki/abi.h:720; src/kernel/proc/syscalls_file.c:432 |
| 52 CIUKI_SYS_SIGACTION | Own signal dispositions/mask/frame or own-process TID. | own-session; existing narrower self/thread checks remain | src/kernel/include/ciuki/abi.h:721; docs/design/execution-abi.md:983; docs/design/execution-abi.md:1276 |
| 53 CIUKI_SYS_SIGPROCMASK | Own signal dispositions/mask/frame or own-process TID. | own-session; existing narrower self/thread checks remain | src/kernel/include/ciuki/abi.h:722; docs/design/execution-abi.md:983; docs/design/execution-abi.md:1276 |
| 54 CIUKI_SYS_KILL | Caller PGID only, including signal 0. | own-session and same uid plus existing PGID rule; no SYSTEM targets | src/kernel/include/ciuki/abi.h:723; docs/design/execution-abi.md:979; docs/design/execution-abi.md:1279 |
| 55 CIUKI_SYS_SIGRETURN | Own signal dispositions/mask/frame or own-process TID. | own-session; existing narrower self/thread checks remain | src/kernel/include/ciuki/abi.h:724; docs/design/execution-abi.md:983; docs/design/execution-abi.md:1276 |
| 56 CIUKI_SYS_UNAME | Public copied system information. | anyone; no secret account data | src/kernel/include/ciuki/abi.h:725; src/kernel/proc/syscalls_file.c:38 |
| 57 CIUKI_SYS_SURFACE_CREATE | Owned surface; transferred surfaces read-only. | own-session; retained rights, zero initialization and session namespace | src/kernel/include/ciuki/abi.h:726; src/kernel/proc/syscalls_desktop.c:69; docs/design/execution-abi.md:1402 |
| 58 CIUKI_SYS_SURFACE_MAP | Owned surface; transferred surfaces read-only. | own-session; retained rights, zero initialization and session namespace | src/kernel/include/ciuki/abi.h:727; src/kernel/proc/syscalls_desktop.c:69; docs/design/execution-abi.md:1402 |
| 59 CIUKI_SYS_SURFACE_INFO | Owned surface; transferred surfaces read-only. | own-session; retained rights, zero initialization and session namespace | src/kernel/include/ciuki/abi.h:728; src/kernel/proc/syscalls_desktop.c:69; docs/design/execution-abi.md:1402 |
| 60 CIUKI_SYS_PRESENT | Exclusive owner-bound display/input fd. | own-session compositor/grant owner; SYSTEM secure UI; no admin bypass of ownership | src/kernel/include/ciuki/abi.h:729; src/kernel/proc/syscalls_desktop.c:80; docs/design/execution-abi.md:1393 |
| 61 CIUKI_SYS_INPUT_READ | Exclusive owner-bound display/input fd. | own-session compositor/grant owner; SYSTEM secure UI; no admin bypass of ownership | src/kernel/include/ciuki/abi.h:730; src/kernel/proc/syscalls_desktop.c:80; docs/design/execution-abi.md:1393 |
| 62 CIUKI_SYS_CHANNEL_PAIR | Owned endpoints; copied surface attachments; hints require input grant. | own-session; cross-session links only explicit SYSTEM broker endpoints | src/kernel/include/ciuki/abi.h:731; src/kernel/proc/syscalls_desktop.c:96; docs/design/execution-abi.md:554 |
| 63 CIUKI_SYS_CHANNEL_SEND | Owned endpoints; copied surface attachments and, towards the same credential, ends of anonymous pipes (fx-instexit, execution-abi.md amendment); hints require input grant. | own-session; cross-session links only explicit SYSTEM broker endpoints | src/kernel/include/ciuki/abi.h:732; src/kernel/proc/syscalls_desktop.c:96; docs/design/execution-abi.md:554 |
| 64 CIUKI_SYS_CHANNEL_RECV | Owned endpoints; copied surface attachments and, towards the same credential, ends of anonymous pipes (fx-instexit, execution-abi.md amendment); hints require input grant. | own-session; cross-session links only explicit SYSTEM broker endpoints | src/kernel/include/ciuki/abi.h:733; src/kernel/proc/syscalls_desktop.c:96; docs/design/execution-abi.md:554 |
| 65 CIUKI_SYS_THREAD_JOIN | Own process/thread/address space; native personality restrictions. | own-session; self, no credential changes | src/kernel/include/ciuki/abi.h:734; src/kernel/proc/syscalls_proc.c:286 |
| 66 CIUKI_SYS_THREAD_DETACH | Own process/thread/address space; native personality restrictions. | own-session; self, no credential changes | src/kernel/include/ciuki/abi.h:735; src/kernel/proc/syscalls_proc.c:286 |
| 67 CIUKI_SYS_DISPLAY_INFO | Exclusive owner-bound display/input fd. | own-session compositor/grant owner; SYSTEM secure UI; no admin bypass of ownership | src/kernel/include/ciuki/abi.h:736; src/kernel/proc/syscalls_desktop.c:80; docs/design/execution-abi.md:1393 |
| 68 CIUKI_SYS_THREAD_KILL | Own signal dispositions/mask/frame or own-process TID. | own-session; existing narrower self/thread checks remain | src/kernel/include/ciuki/abi.h:737; docs/design/execution-abi.md:983; docs/design/execution-abi.md:1276 |
| 69 CIUKI_SYS_DEVCTL | Per-device fd/kind/command checks; several operations lack role tests. | Split by EVERY command in device table below | src/kernel/include/ciuki/abi.h:738; src/kernel/proc/syscalls_file.c:369 |
| 70 CIUKI_SYS_PROC_LIST | Anyone may enumerate all bounded process summaries. | anyone for existing nonsecret summary; private detail own-session/admin/SYSTEM | src/kernel/include/ciuki/abi.h:739; src/kernel/proc/syscalls_proc.c:212; docs/design/execution-abi.md:1696 |
| 71 CIUKI_SYS_PROC_TERMINATE | Descendant or delegated task-authority fd; protected desktop/owner groups. | own-session same uid; administrator across users; SYSTEM protected-service control | src/kernel/include/ciuki/abi.h:740; src/kernel/proc/syscalls_proc.c:242; docs/design/execution-abi.md:1711 |
| 72 CIUKI_SYS_DOSVM | Path-derived DOSVM/program-management flags or public query. | Split by all 23 DOSVM operations below | src/kernel/include/ciuki/abi.h:741; src/kernel/vm/dosvm_client.c:300; docs/design/execution-abi.md:1739 |
| 73 CIUKI_SYS_POWER | Live desktop/Setup for actions; STATUS/EVENTS public in implementation. | anyone status; own-session interactive power; disk POLICY administrator or live session desktop (K8-7); administrator machine policy; SYSTEM Setup/logon | src/kernel/include/ciuki/abi.h:742; src/kernel/core/power.c:power_record_call; src/kernel/core/power.c:power_syscall |
| 74 CIUKI_SYS_DISPLAY | QUERY public; display mutations restricted to desktop/grant. | anyone query; own-session compositor mutation; SYSTEM secure UI | src/kernel/include/ciuki/abi.h:743; docs/design/execution-abi.md:2053; src/kernel/include/ciuki/abi.h:2315 |
| 75 CIUKI_SYS_LAUNCH_MARK | STATUS public; BEGIN/CONFIGURE/DAMAGE/FRAME live desktop only. | anyone status; own-session compositor for its child launch marks | src/kernel/include/ciuki/abi.h:744; src/kernel/proc/syscalls_proc.c:88; docs/design/execution-abi.md:2067 |
| 76 CIUKI_SYS_DEVICES | Public read-only inventory. | anyone; no activation or security-state mutation | src/kernel/include/ciuki/abi.h:745; docs/design/execution-abi.md:2116; src/kernel/core/syscall.c:175 |
| 77 CIUKI_SYS_DISPLAY_ACCEL | Owned writable display grant; copied accelerator commands. | own-session compositor, all subcommands below; SYSTEM secure UI | src/kernel/include/ciuki/abi.h:746; src/kernel/proc/syscalls_desktop.c:13; src/kernel/include/ciuki/abi.h:2447 |
| 78 CIUKI_SYS_SOCKET | Owned socket/fd; bounded address, poll and resolver work; no user-role check. | own-session for sockets/resolver; no privilege by low port number; supported families unchanged | src/kernel/include/ciuki/abi.h:747; src/kernel/net/lwip/syscalls.c:104; docs/design/execution-abi.md:2676 |
| 79 CIUKI_SYS_BIND | Owned socket/fd; bounded address, poll and resolver work; no user-role check. | own-session for sockets/resolver; no privilege by low port number; supported families unchanged | src/kernel/include/ciuki/abi.h:748; src/kernel/net/lwip/syscalls.c:104; docs/design/execution-abi.md:2676 |
| 80 CIUKI_SYS_CONNECT | Owned socket/fd; bounded address, poll and resolver work; no user-role check. | own-session for sockets/resolver; no privilege by low port number; supported families unchanged | src/kernel/include/ciuki/abi.h:749; src/kernel/net/lwip/syscalls.c:104; docs/design/execution-abi.md:2676 |
| 81 CIUKI_SYS_LISTEN | Owned socket/fd; bounded address, poll and resolver work; no user-role check. | own-session for sockets/resolver; no privilege by low port number; supported families unchanged | src/kernel/include/ciuki/abi.h:750; src/kernel/net/lwip/syscalls.c:104; docs/design/execution-abi.md:2676 |
| 82 CIUKI_SYS_ACCEPT | Owned socket/fd; bounded address, poll and resolver work; no user-role check. | own-session for sockets/resolver; no privilege by low port number; supported families unchanged | src/kernel/include/ciuki/abi.h:751; src/kernel/net/lwip/syscalls.c:104; docs/design/execution-abi.md:2676 |
| 83 CIUKI_SYS_SENDTO | Owned socket/fd; bounded address, poll and resolver work; no user-role check. | own-session for sockets/resolver; no privilege by low port number; supported families unchanged | src/kernel/include/ciuki/abi.h:752; src/kernel/net/lwip/syscalls.c:104; docs/design/execution-abi.md:2676 |
| 84 CIUKI_SYS_RECVFROM | Owned socket/fd; bounded address, poll and resolver work; no user-role check. | own-session for sockets/resolver; no privilege by low port number; supported families unchanged | src/kernel/include/ciuki/abi.h:753; src/kernel/net/lwip/syscalls.c:104; docs/design/execution-abi.md:2676 |
| 85 CIUKI_SYS_SHUTDOWN | Owned socket/fd; bounded address, poll and resolver work; no user-role check. | own-session for sockets/resolver; no privilege by low port number; supported families unchanged | src/kernel/include/ciuki/abi.h:754; src/kernel/net/lwip/syscalls.c:104; docs/design/execution-abi.md:2676 |
| 86 CIUKI_SYS_SOCKNAME | Owned socket/fd; bounded address, poll and resolver work; no user-role check. | own-session for sockets/resolver; no privilege by low port number; supported families unchanged | src/kernel/include/ciuki/abi.h:755; src/kernel/net/lwip/syscalls.c:104; docs/design/execution-abi.md:2676 |
| 87 CIUKI_SYS_SOCKOPT | Owned socket/fd; bounded address, poll and resolver work; no user-role check. | own-session for sockets/resolver; no privilege by low port number; supported families unchanged | src/kernel/include/ciuki/abi.h:756; src/kernel/net/lwip/syscalls.c:104; docs/design/execution-abi.md:2676 |
| 88 CIUKI_SYS_POLL | Owned socket/fd; bounded address, poll and resolver work; no user-role check. | own-session for sockets/resolver; no privilege by low port number; supported families unchanged | src/kernel/include/ciuki/abi.h:757; src/kernel/net/lwip/syscalls.c:104; docs/design/execution-abi.md:2676 |
| 89 CIUKI_SYS_RESOLVE4 | Owned socket/fd; bounded address, poll and resolver work; no user-role check. | own-session for sockets/resolver; no privilege by low port number; supported families unchanged | src/kernel/include/ciuki/abi.h:758; src/kernel/net/lwip/syscalls.c:104; docs/design/execution-abi.md:2676 |
| 90 CIUKI_SYS_NETCTL | network_capability; dhcp_capability only for RENEW/RELEASE, even GET otherwise gated. | anyone GET; administrator SET/RENEW/RELEASE; SYSTEM boot client | src/kernel/include/ciuki/abi.h:759; src/kernel/net/lwip/syscalls.c:227 |
| 91 CIUKI_SYS_GETENTROPY | Public bounded entropy; EAGAIN if unseeded. | anyone; entropy readiness unchanged | src/kernel/include/ciuki/abi.h:760; docs/design/execution-abi.md:2708; src/kernel/core/syscall.c:158 |
| 96 CIUKI_SYS_W32 | Win32 personality plus individual native service exceptions. | Split by all Win32 families/actions below | src/kernel/include/ciuki/abi.h:769; src/kernel/proc/win32/syscall.c:30; docs/design/execution-abi.md:2167 |
| 97 CIUKI_SYS_TIME | GET public; time_capability for SET_ZONE/LOCAL/UTC/ACKNOWLEDGE. | anyone GET; administrator setters/ack; SYSTEM automatic DST maintenance | src/kernel/include/ciuki/abi.h:762; src/kernel/proc/timezone.c:288; docs/design/execution-abi.md:2815 |
| 98 CIUKI_SYS_FILE_INFO | GET/SET use path/FAT metadata checks; no uid policy. | own-session; GET read policy, SET modify-metadata policy | src/kernel/include/ciuki/abi.h:763; src/kernel/proc/syscalls_file.c:302; src/kernel/include/ciuki/abi.h:2050 |
| 99 CIUKI_SYS_RECOVERY | STATUS/REPORT public; recovery_capability for SET/ENABLE/SCANDISK. | anyone status/report; administrator configuration/scan; SYSTEM boot recovery | src/kernel/include/ciuki/abi.h:764; src/kernel/proc/syscalls_recovery.c:20; docs/design/execution-abi.md:2836 |
| 100 CIUKI_SYS_NET_INFO | Public config/stats/routes and all-socket snapshot. | anyone config/stats/routes; own-session own sockets; administrator all non-SYSTEM sockets | src/kernel/include/ciuki/abi.h:765; src/kernel/net/lwip/syscalls.c:109; src/kernel/include/ciuki/abi.h:3789 |

Numbers 92–95 remain unassigned in the F6 reservation. This contract reserves
101 for SYS_SECURITY as specified above; later calls remain unallocated. The
inventory above describes the existing header; call 101 is future sec-k01 work.

### Native multiplexed actions

Every action in a grouped row has the same authority unless the row explicitly
splits query/mutation. Evidence names the header declaration and current
authority implementation/contract. Numeric parameters do not change the class.

| Family and every action | Current authority / evidence | Proposed class |
| --- | --- | --- |
| fcntl: F_DUPFD, F_GETFD, F_SETFD, F_GETFL, F_SETFL, F_DUPFD_CLOEXEC | Own descriptor; abi.h:388–393; proc/fdtable.c:173 | own-session; never increase retained rights or transfer a SYSTEM-only object. |
| Seek SEEK_SET/SEEK_CUR/SEEK_END; wait WNOHANG; clock REALTIME/MONOTONIC/PROCESS_CPUTIME_ID | Own fd/child/CPU clock or public clock; abi.h:395–415; execution-abi.md:943–994 | same own-session/anyone split as enclosing calls. |
| mmap MAP_PRIVATE/MAP_ANONYMOUS, PROT_NONE/READ/WRITE/EXEC; MAP_SHARED/MAP_FIXED unsupported | Private self memory, W+X restrictions; abi.h:402–410; execution-abi.md:1209–1246 | own-session; file-backed native mapping remains unsupported. |
| Spawn NEW_GROUP, thread DETACHED; signal 0 / supported signals | Own creation, own process/PGID signal checks; abi.h:411–416; execution-abi.md:1079–1138 and :1276 | own-session; PGID/flags never change security session/uid. |
| Channel DONTWAIT and FOCUS/UNFOCUS/INPUT delivery hints | Endpoint, input grant for hints; execution-abi.md:554–565 and :1469 | own-session; hint sender must be the designated input owner in that session. |
| POWER REBOOT(1), OFF(2), STANDBY(5), CANCEL_STANDBY(8), FORCE_REBOOT(9), FORCE_OFF(10) | Desktop/Setup gate; abi.h:1825–1826, :1900–1916; core/power.c:535–560 | own-session interactive owner, or SYSTEM Setup/logon; all existing coordination/device barriers apply. |
| POWER QUERY(3), STATUS(4), EVENTS(7) | QUERY owner-only, cached STATUS/EVENTS public; abi.h:1827, :1836, :1902; core/power.c:515–523 and :543 | anyone; no private peer state. |
| POWER POLICY(6) | Disk timer only; core/power.c:power_record_call | administrator or live session desktop (Standard/Guest included), using security_device_admin or security_device_desktop, never power_authorized (K8-7). Missing/revoked identity and non-live session denied. Machine settings remain administrator-only through call-99 SETTING POWER. |
| DISPLAY QUERY(0), MONITOR(4), REFRESH(5) | QUERY public; additional query routes use display authority; abi.h:2315–2327; execution-abi.md:2053 | anyone for public copied inventory; correct grant required on fd-specific query form. |
| DISPLAY SET(1), SCREEN(2), DPMS(3); SCREEN CONFIG(1)/STATUS(2), PERSIST flag | Desktop owner; abi.h:2317–2320, :2368–2371 | own-session compositor; persistent machine defaults administrator, private preferences owner. |
| LAUNCH STATUS(0), BEGIN(1), CONFIGURE(2), DAMAGE(3), FRAME(4) | Status public, other actions desktop and its child PID; abi.h:772–776; proc/syscalls_proc.c:88–125 | anyone status; own-session compositor/child for markers. |
| NETCTL GET(0), SET(1), RENEW(2), RELEASE(3) | Path-derived network flag, or Terminal DHCP flag for RENEW/RELEASE; abi.h:967–970; net/lwip/syscalls.c:227–250 | anyone GET; administrator SET/RENEW/RELEASE; SYSTEM boot worker. |
| Socket shutdown SHUT_RD/SHUT_WR/SHUT_RDWR; local/peer sockname; get/set sockopt | Own socket description; abi.h:3761–3776; net/lwip/sockets.c:328–386 and :835–841 | own-session; SO_REUSEADDR, SO_BROADCAST, SO_TYPE, SO_ERROR, SO_RCVTIMEO, SO_SNDTIMEO, SO_RX_BYTES preserve supported get/set restrictions. |
| IPv4 resolver synchronous form and START(1)/POLL(2)/CANCEL(3) | Caller-owned resolver request; abi.h:3794–3796; net/lwip/sockets.c:1178–1209 | own-session; another session cannot poll/cancel a retained request. |
| NET_INFO CONFIG(0), STATS(2), ROUTES(3), SOCKETS(1) | Public snapshots; abi.h:3789–3792; net/lwip/syscalls.c:109–133 | anyone config/stats/routes; own-session own socket details; administrator other non-SYSTEM sockets; SYSTEM all. |
| TIME GET(0), SET_ZONE(1), SET_LOCAL(2), SET_UTC(3), ACKNOWLEDGE(4) | Public GET, time flag for others; abi.h:1080–1084; proc/timezone.c:288 | anyone GET; administrator all mutations/acknowledge; automatic DST adjustment attributed internally to SYSTEM. |
| FILE_INFO GET(0), SET(1), attributes/created/accessed/modified masks | Path/FAT checks; abi.h:2050–2067; proc/syscalls_file.c:302–319 | own-session and path read/metadata rights; administrator or SYSTEM where prefix requires. |
| RECOVERY STATUS(0), REPORT(4), SET(1), ENABLE(2), SCANDISK(3), FIX/THOROUGH/FREE_LOST/NO_COPY | Public status/report; flag required for scan/config; abi.h:2100–2120, :2152–2155; proc/syscalls_recovery.c:20–59 | anyone status/report without private findings; administrator all scans and scheduling/repair/config; SYSTEM boot work. |

Here and below, an abbreviated kernel evidence path such as proc/fdtable.c
means src/kernel/proc/fdtable.c; abi.h means
src/kernel/include/ciuki/abi.h.

### Device-control commands (call 69)

Dispatch evidence: proc/syscalls_file.c:369–421. Rights on an open device fd
are still necessary for every command. No command may authorize by fd number
or request bytes alone. Byte read/write paths have the same device/session
checks, including accesses through poll, mmap/sections, dup and inheritance.

| Every command / subaction | Current authority / exact evidence | Proposed class and required condition |
| --- | --- | --- |
| INPUT_HID_GET_CAPS, INPUT_HID_GET_STATE | Input owner; include/ciuki/input_abi.h:6–7, :45; proc/grants.c:349–375 | own-session input owner; clients receive copied input only through that session's compositor. |
| INPUT_HID_CALIBRATE | Input owner, persistent joystick helper; input_abi.h:8; proc/grants.c:376–379 | own-session for current user's calibration; administrator if modifying a machine default. |
| INPUT_JOY_CONTROL: CIUKI_JOY_QUERY, CIUKI_JOY_GET_ROUTE, CIUKI_JOY_NEXT, CIUKI_JOY_SAVE_STATUS, CIUKI_JOY_GET_GAME | Input owner; abi.h:24–35; proc/grants.c:349–379 | own-session input owner, with only that user's route/game preference. |
| INPUT_JOY_CONTROL: CIUKI_JOY_CALIBRATE, CIUKI_JOY_ROUTE, CIUKI_JOY_CONFIGURE, CIUKI_JOY_SAVE_GAME | Input owner, hardware tuple/settings; abi.h:26–31; proc/grants.c:349 | own-session transient/user preference; administrator permanent machine configuration. |
| INPUT_KEYBOARD_SET | Declared input-owner command, handled by proc/grants.c:353; abi.h:2739. The inspected devctl forwarding condition at proc/syscalls_file.c:385 omits this constant. | own-session keyboard policy; audit/fix the routing in sec-k04 (K-Q8), without claiming it works here. |
| COM_GET_LINE, COM_GET_STATUS, COM_GET_OWNER | Correct COM fd/controller generation; abi.h:73, :75, :77; drivers/com.c:578–588 | own-session port owner, or anyone for a separate nonsecret inventory query. |
| COM_SET_LINE, COM_SET_MODEM | Writable COM owner; abi.h:74, :76; drivers/com.c:588 | own-session bounded line/modem control; never another session/VM/SYSTEM logger's port. |
| COM_SET_MOUSE, including OFF/Microsoft/Logitech/Systems/Wheel protocol | Writable owner; abi.h:78–88; drivers/com.c:588–592 | administrator to change machine input binding; SYSTEM serial-mouse provider performs actual binding. |
| LPT_GET_CONFIG, LPT_GET_STATUS | Port fd; abi.h:165, :167; drivers/lpt.c:565–575 | own-session owner/nonsecret inventory. |
| LPT_SET_CONFIG, LPT_INIT | Writable port owner; abi.h:166, :168; drivers/lpt.c:575–578 | own-session stream/init within admitted mode; administrator persistent machine/VM routing. |
| NET_GET_STATE, NET_QUERY_DRIVER_PACK | Public /dev/net query; abi.h:913–914; execution-abi.md:2725–2733 | anyone; pack inspection cannot activate/install drivers. |
| CIUKI_SETUP_FAT_QUERY, CIUKI_SETUP_FAT_ATTRIB | Setup mode plus noninherited Setup flag; abi.h:1028–1029; proc/setup_file.c:24–26 | SYSTEM Setup only; even read metadata retains the Setup transaction boundary. |
| CIUKI_SETUP_CLOCK_SET | Setup mode plus Setup flag; abi.h:1030; proc/setup_clock.c:10–12 | SYSTEM Setup only; no alternate public clock setter. |
| CIUKI_SETUP_NET_QUERY | Declared at abi.h:1031; no special handler in inspected proc/syscalls_file.c:369–421 | Sec-k04 must audit the route (K-Q8); reject it until fixed, then SYSTEM Setup query only. |
| DISPLAY_GET_MONITOR, DISPLAY_GET_REFRESH | Valid display grant; abi.h:2326–2327; proc/syscalls_file.c:370–384 | own-session grant form; public non-fd inventory can use call 74. |
| MEDIA_GET_STATE, MEDIA_GET_VOLUME, MEDIA_GET_SPACE, MEDIA_GET_BLOCKERS | /dev/media; abi.h:1125–1149, :1189; drivers/media_dev.c:137–266 | anyone nonsecret inventory; blocker rows disclose process name/pid only, never private file paths. |
| MEDIA_SAFE_REMOVE, MEDIA_FLOPPY_LOAD | /dev/media, media/generation/blocker checks; abi.h:1126, :1185; drivers/media_dev.c:230 | own-session local media use; refuse busy/protected system media and retain flush/generation checks. |
| MEDIA_GET_LABEL, MEDIA_SET_LABEL | /dev/media, FAT writable-volume checks; abi.h:1209–1210; drivers/media_dev.c:146 | anyone GET; own-session Users (not Guest) SET on unmanaged removable, administrator SET fixed data volume; SYSTEM sealed/system volume identity. |
| MEDIA_GET_FORMAT, MEDIA_GET_CONVERT | /dev/media queries; abi.h:1229, :1301; drivers/media_dev.c:147–176 | anyone geometry/capability query. |
| MEDIA_FORMAT, QUICK/full/LOW_LEVEL choices; MEDIA_CONVERT | /dev/media plus existing exclusive/busy/fixed restrictions; abi.h:1230–1236, :1302; drivers/media_dev.c:147–176 | administrator, including removable format; SYSTEM privileged boot-volume maintenance. Authorization does not enable unsupported fixed-media formatting. |
| MEDIA_FLOPPY_READ, MEDIA_FLOPPY_WRITE | Exclusive raw diskette snapshot via /dev/media; abi.h:1238–1239; drivers/media_dev.c:143 | administrator, correct medium generation; no host raw disk delegation to DOS. |
| MEDIA_DEFRAG_ANALYZE, MEDIA_DEFRAG_STEP, CHECK/STARTUP options | /dev/media invokes volume engine; abi.h:1272–1275; drivers/media_dev.c:155–161 | administrator; SYSTEM startup maintenance; analyze is volume-wide, not a private-file reading bypass. |
| MEDIA_CD_STATE, MEDIA_CD_INFO, MEDIA_CD_TOC, MEDIA_CD_POSITION | /dev/media, CD identity/generation; abi.h:1329–1331, :1336; drivers/media_dev.c:144 | anyone nonsecret media data. |
| MEDIA_CD_READ_AUDIO | CD capability/extent checks; abi.h:1332; drivers/media_cd.c:152 | own-session audio use; data sectors still go through filesystem policy. |
| MEDIA_CD_SCSI (fx-safedisc) | /dev/media, one packet per call, by PIO only, opcode allow-list `atapi_passthrough_allowed` (device-to-host or no data; START STOP UNIT only with byte 4 = 01h; no write, format, MODE SELECT, eject, stop, power condition, tray lock, analog audio transport, key exchange, firmware or vendor command); round 2: a command whose own transfer exceeds 64 KiB (the Maximum Transfer Length WNASPI32's host adapter inquiry declares) is refused (E2BIG), bytes beyond the buffer are drained within that transfer and reported as overrun; round 3 (lead decision, as Windows 98): no per-process channel-time budget, only the fair hand-off of the channel to queued requests (the system disk's among them) between two CD commands, and a read-only command is sent while the drive plays CD audio (the drive may end the play, as on Windows 98; the kernel's play record follows the drive); abi.h:3180; drivers/media_cd.c:180; drivers/media_dev.c:210 | live local interactive credential or SYSTEM (Guest admitted), as CD audio: the readable sectors of a data disc are public removable-media content already readable through the mounted volume; refused opcodes never reach the drive and are logged once per opcode and unit. The refusal of state-changing commands (eject, stop, tray lock, play/pause/stop of the analog audio, writes, format, MODE SELECT, power conditions, vendor and firmware commands) is the CiukiOS user-security rule for this pass-through (fx-safedisc round 3, lead decision): a caller that is not an administrator must not change another session's medium or drive state through it. Those actions have their own owners with their own authority (MEDIA_CD_TRAY, MEDIA_CD_PLAY, MEDIA_CD_PAUSE: own-session media owner, row below). Round 4 (lead decision 2026-12-08 19:10, directive fx-safedisc item 2, as Windows XP's SPTI lets administrators send any command): a caller that `security_storage_admin` admits (the Administrators group, or SYSTEM without a session) sends the full command set through the same call (`media_cd_scsi_devctl`, the role passed by media_dev.c): eject and load (also during CD audio play), stop, tray lock, the analog audio transport (the kernel's play record follows PLAY AUDIO (10)/(12)/MSF and STOP PLAY/SCAN), writes, format, MODE SELECT, vendor and firmware commands; the record's `direction` names a data-out phase, whose bytes are copied into the kernel bounce before the channel is taken; outside the read-only list the caller's buffer bounds the transfer (data-in drained beyond it up to 64 KiB, data-out beyond it a transport failure) and the deadline is the medium deadline (30 s); each opcode outside the list is logged once per unit (`stage=administrator`). Interactive Standard users and Guest keep the read-only list, and a DATA_OUT record from them is EPERM. Accepted risk, as on Windows XP: an administrator's program can eject a mounted disc under open files, leave the tray locked, change the drive's block size (the kernel's reads then fail until the disc is reinserted), end another session's CD audio, write a recordable disc or replace the drive's firmware. The SYSTEM registry broker sends one INQUIRY per drive at its start for the Configuration Manager keys (fx-safedisc D3). Round 5 (2026-12-09, review R2-1/R2-4/R2-6): a listed command's data-in bound follows Linux (its own transfer rounded up to even; every command but READ(10)/(12), READ CD and READ CD MSF may also receive the caller's buffer plus 16 KiB, drained), so a drive that pads an odd allocation or ignores a small one causes no channel reset; an administrator's `timeout_seconds` (SPTI's TimeOutValue) lengthens that command's deadline up to 30 hours (never shortens it), during which the command owns the drive's IDE channel (a system disk on the same channel waits for it, as on Windows XP), and above 30 hours the record is EINVAL for every caller; other callers keep the kernel's deadlines; an administrator's DATA_OUT record without a buffer is a command without data, as XP's SPTI treats DataTransferLength 0; the once-per-opcode log bitmaps are updated in a short irq_save section. |
| MEDIA_CD_TRAY with CIUKI_CD_TRAY_OPEN/CIUKI_CD_TRAY_CLOSE; MEDIA_CD_PLAY, MEDIA_CD_PAUSE with CIUKI_CD_ACTION_PAUSE/CIUKI_CD_ACTION_RESUME/CIUKI_CD_ACTION_STOP | Media fd, serialized CD transport; abi.h:1333–1335, :1360–1366; drivers/media_dev.c:144 | own-session local media owner, no cross-session takeover; retain safe-removal blockers. |
| DISK_GET_INFO, DISK_LEASE_STATE | Public raw node queries; abi.h:1477, :1482; fs/disklease.c:409–413 | anyone bounded geometry/state; no sector contents or security metadata. |
| DISK_GET_PATH | Bounded controller/hardware/channel/unit, taskfile/control ports, media generation and install refusal; disklease.c | Live administrator or SYSTEM at each request, including inherited descriptors. Raw-node open already requires administrator, but an inherited handle conveys no continuing management authority. Setup (SYSTEM) and Disk Management (administrator) retain access; Standard/Guest holders now receive EPERM. Port numbers are controller-management details; querying them grants no port I/O. |
| DISK_LEASE_ACQUIRE | Setup flag and idle disk; abi.h:1478; fs/disklease.c:221–246 | SYSTEM Setup only plus Setup boot and exclusive lease rules. |
| DISK_PARTITION_ACQUIRE | Ordinary process on nonboot idle disk, no uid check; abi.h:1484; fs/disklease.c:224–227 | administrator on non-system disk plus exclusive lease; explicit migration requirement. |
| DISK_LEASE_RELEASE, DISK_FLUSH (also raw fd fsync) | Caller lease authorization; abi.h:1479–1480; fs/disklease.c:76–80 and :258 | administrator authorized nonboot editor or SYSTEM Setup holder; no inherited authorization. |
| DISK_PUBLISH, DISK_SET_PHASE, DISK_RECHECK | Setup flag plus held lease/phase; abi.h:1481, :1483, :1485; fs/disklease.c:404 | SYSTEM Setup transaction only. |
| AUDIO_GET_CAPS, AUDIO_GET_STATUS, AUDIO_GET_PRODUCER | Owned audio stream/caps; abi.h:1596, :1598, :1603; audio/audio_dev.c:997–1020 | own-session stream; public hardware caps may be queried without another user's stream state. |
| AUDIO_SET_FORMAT, AUDIO_SET_GAIN, AUDIO_DRAIN, AUDIO_RESET, AUDIO_REFILL_READ, AUDIO_SET_SOURCE, AUDIO_MIDI_WRITE | Own audio stream/mode; abi.h:1597, :1599–1602, :1643, :1648; audio/audio_dev.c:1023–1142 | own-session; refill hint cannot elevate credential or access another user's source data. |
| AUDIO_CAPTURE_CAPS, AUDIO_CAPTURE_ACQUIRE, AUDIO_CAPTURE_RELEASE, AUDIO_CAPTURE_START, AUDIO_CAPTURE_READ, AUDIO_CAPTURE_STOP | Readable capture fd plus exclusive reservation; abi.h:1604–1607, :1646–1647; audio/audio_dev.c:1020–1081 | own-session active local capture owner; release/revoke at logoff before the next session. |
| MIXER_GET_MASTER, MIXER_GET_DIAGNOSTICS, MIXER_GET_LINE | Public mixer read; abi.h:1638, :1640, :1662; audio/audio_dev.c:1101 and :1163–1171 | anyone nonsecret hardware state. |
| MIXER_SET_MASTER, MIXER_REFRESH_MASTER, MIXER_SET_LINE | Supervisor-installed mixer_control; abi.h:1639, :1641, :1663; audio/audio_dev.c:1102, :1168–1173 | own-session designated mixer owner; administrator/SYSTEM only for persistent machine default. |
| MIXER_SYNTH_CONTROL (fx-midisf) | Designated desktop or SYSTEM identity on a mixer fd; abi.h MIXER_SYNTH_CONTROL; audio/audio_dev.c, audio/midi_service.c | one system synth renderer; clients reach it only through their own MIDI stream or DOS VM; events are copied and bounded; the renderer handle's close restores FM. |
| MIXER_MIDI_INPUT (fx-integfix9 census) | Live caller with a mixer fd; audio/audio_dev.c and audio/midi_input.inc | own-session MIDI RX; enumerate admitted ports, acquire an independent exclusive input owner per description, copy bounded bytes, and release on close/session retirement. Another description cannot read or control the input owner. `tests/host/audio/audiomore_test.c` covers ownership, bounded reads and close during suspend. |
| NET_LOGON_CONTROL (fx-integfix9 census) | Live caller with a net fd; drivers/net_dev.c and fs/vfs_network.c; network-gaps.md Round 2 | sealed SYSTEM ACCOUNT prepares/cancels an attempt; SYSTEM LOGON alone binds its authenticated uid to the new session; QUERY is limited to the caller's own live uid/session. Credentials stay kernel-only and are erased on retirement. `tests/host/net/network_logon_runtime_test.c` covers role, uid/session and dead-caller refusals. |

### Display/accelerator actions (call 77)

The fx-cp-setup application-action census adds `CP_COMPONENT_REMOVE` and
`CP_COMPONENT_ADD` (private Control Panel API). Both require a live administrator
query before preflight and before each file operation, plus the existing VFS
rights on every destination. The catalogue is public inventory, never a grant.
`tests/host/desktop/components_test.c` bypasses the UI and checks Standard-user
refusal for both operations. `tests/host/desktop/control_test.c` also sends a
forged Apply event to the disabled Standard-user controls. Startup Disk's
Create Disk action checks administrator status before confirmation and again
before starting the worker. The worker rechecks authority before opening the
media device. The existing `MEDIA_FLOPPY_WRITE` kernel administrator check,
exact generation/capacity, boot-sector-last publication and readback remain
in force. The payload is the qualified unified kernel; no new raw-write grant
or account-repair bypass is introduced.

All rows currently require the owned writable display grant, including
queries (proc/syscalls_desktop.c:13–67). All proposed rows are own-session
compositor/grant operations, or SYSTEM for the secure UI, with retained
generation and object rights. Administrator status alone cannot acquire
someone else's scanout, input or mapped surface.

| Every action | Declaration evidence | Required object restriction |
| --- | --- | --- |
| CIUKI_ACCEL_QUERY, CIUKI_ACCEL_COPY, CIUKI_ACCEL_FILL, CIUKI_ACCEL_PATTERN | abi.h:2447–2448 | Current display generation; copies cannot read another session's target. |
| CIUKI_ACCEL_CURSOR_SET, CIUKI_ACCEL_CURSOR_MOVE, CIUKI_ACCEL_CURSOR_SHOW | abi.h:2448–2450 | Session's cursor only. |
| CIUKI_ACCEL_WRITE, CIUKI_ACCEL_OFFSCREEN, CIUKI_ACCEL_QUERY_ENGINE | abi.h:2458–2468 | Copied/pinned source or bounded owner-only offscreen region. |
| CIUKI_ACCEL_BATCH, CIUKI_ACCEL_QUERY_COMMANDS, CIUKI_ACCEL_QUERY_SURFACE | abi.h:2473–2476 | All target/surface ids must belong to the caller's session and resource namespace. |
| CIUKI_ACCEL_FENCE; CIUKI_FENCE_STATUS, CIUKI_FENCE_WAIT, CIUKI_FENCE_CANCEL, CIUKI_FENCE_RELEASE | abi.h:2474, :2504–2507 | Fence ownership/generation retained through wait, cancel, logoff and release. |
| CIUKI_CMD_FILL, CIUKI_CMD_COPY, CIUKI_CMD_PATTERN, CIUKI_CMD_WRITE, CIUKI_CMD_MONO, CIUKI_CMD_INVERT, CIUKI_CMD_KEYED, CIUKI_CMD_SCALED, CIUKI_CMD_LINE, CIUKI_CMD_SYNC | abi.h:2520–2529 | Every embedded target/source/clip rectangle checked before batch effects. |
| CIUKI_CMD_CURSOR_MONO_SET, CIUKI_CMD_CURSOR_ARGB_SET, CIUKI_CMD_CURSOR_MOVE, CIUKI_CMD_CURSOR_SHOW | abi.h:2530–2533 | Same owner restriction as direct cursor commands. |

Surface creation formats XRGB8888 and BATCH_RGB565/BGR888/XRGB8888
(abi.h:2517–2519) are own-session allocations. Batch format selection is not
permission to name scanout or another user's video memory. Existing
unsupported user mapping of managed surfaces remains unsupported.

### DOSVM operations (call 72)

Current ordinary VM operations require dosvm_capability and owner key;
public query and programs_capability exceptions are explicit below.
Declaration evidence is abi.h:2800–2834; dispatcher evidence is
vm/dosvm_client.c:300–638. Proposed VM ownership always includes uid/session
and actual native owner, not a guest PSP or matching uid alone.

| Action | Current authority | Proposed class |
| --- | --- | --- |
| CIUKI_DOSVM_CREATE (1) | DOSVM flag, owned writable surface, admission | own-session; credential fixed before guest boot. |
| CIUKI_DOSVM_PRESENT (2) | Flag + owner key/surface | own-session owner. |
| CIUKI_DOSVM_INPUT (3) | Flag + focused owner | own-session focused input; kernel-trusted compositor routing. |
| CIUKI_DOSVM_FOCUS (4) | Flag + owner | own-session designated focus path; no authority over another VM. |
| CIUKI_DOSVM_CLOSE (5) | Flag + owner | own-session owner; SYSTEM session teardown. |
| CIUKI_DOSVM_STATUS (6) | Flag + owner | own-session owner. |
| CIUKI_DOSVM_LAUNCH (7) | Flag + owner/ready VM | own-session; guest file/EXEC paths also authorized. |
| CIUKI_DOSVM_PRESENT_BANDS (8), redraw/scanline choices | Flag + owner | own-session owner/surface. |
| CIUKI_DOSVM_FULLSCREEN (9) | Flag + focused owner/host display handoff | own-session presentation lease; guest never receives host disk/device authority. |
| CIUKI_DOSVM_BACKGROUND (10) | Flag + owner | own-session VM execution preference. |
| CIUKI_DOSVM_WAIT_PRESENT (11) | Flag + owner | own-session; revoked/cancelled at logoff. |
| CIUKI_DOSVM_GAME_QUERY (12) | Public game presence/bytes query | anyone for machine catalogue/nonsecret installation state. |
| CIUKI_DOSVM_GAME_REMOVE (13) | programs_capability | administrator; same active-VM exclusion/transaction. |
| CIUKI_DOSVM_SAVE_QUERY (14) | Public save-state query | own-session current uid's save tree; no other user's names/usage disclosure. |
| CIUKI_DOSVM_SAVE_RESET (15) | programs_capability, idle title | own-session current user's saves and confirmation; never machine-wide implicit deletion. |
| CIUKI_DOSVM_SAVE_EXPORT (16) | programs_capability, idle title | own-session current user's saves; destination must also pass path policy. |
| CIUKI_DOSVM_SAVE_MIGRATE (29) | own-session, idle namespace; 0 desktop or bundled title | fx-dosrebase: file-level migration from a verified retained base; old journal preserved as archive. |
| CIUKI_DOSVM_IMAGE_QUERY (17) | Public verification state | anyone; does not confer image modification permission. |
| CIUKI_DOSVM_TEXT (18) | Flag + owner | own-session; no cross-user screen text. |
| CIUKI_DOSVM_MARK (19) | Flag + owner | own-session. |
| CIUKI_DOSVM_CLIP_REQUEST (20) | Flag + owner/transient request | own-session clipboard namespace. |
| CIUKI_DOSVM_CLIP_COMPLETE (21) | Flag + owner/matching serial | own-session; reject stale reply after logoff. |
| CIUKI_DOSVM_TEXT_CHUNK (22) | Flag + owner | own-session. |
| CIUKI_DOSVM_POLICY (23) | Flag + owner | own-session bounded VM preference; no host policy write. |

### Win32 transport (call 96), including imported ABI families

The additional records in w32_transport.h, w32_core.h, present_abi.h and
w32_diagnostics.h are included here because execution-abi.md makes their
actions normative even though some declarations live outside abi.h.
Current family dispatch: proc/win32/syscall.c:30–120; validation:
proc/win32/records.c. Unless noted, current authorization is Win32
personality plus owned handles and the family's narrower checks, without
uid/session security.

| Every family/action | Current authority / file:line evidence | Proposed class |
| --- | --- | --- |
| W32_IDENTITY (0x1), W32_COUNTER (0x2) | Win32 self/info; abi.h:3307–3308; proc/win32/syscall.c:75–81 | anyone within supported personality, self identity; immutable credential queries use SECURITY/token transport. |
| W32_VM_ALLOC (0x3), VM_FREE (0x4), VM_PROTECT (0x5), VM_QUERY (0x6) | Own Win32 VA; abi.h:3309–3312; proc/win32/syscall.c:82–88 | own-session self; allocation/protection flags never bypass file/view rights. |
| W32_DISPATCHER (0x7), CONTINUE (0x8), RAISE (0x9), THREAD (0xA), DIAGNOSTIC (0xB) | Own validated executable/context/thread/report; abi.h:3313–3317; proc/win32/syscall.c:89–120 | own-session self; malformed CPU state stays contained under the existing exception contract. |
| W32_OBJECT (0x100): CREATE, OPEN | Named/owned Win32 object or process/thread handle; w32_transport.h:6, :71–74; execution-abi.md:2198 | own-session object namespace; acquiring another uid's nonprotected process handle requires administrator and explicit requested rights; SYSTEM objects remain protected. |
| W32_OBJECT: CLOSE, DUPLICATE, INHERIT, SET_INHERIT | Handle/source/target process handles; w32_transport.h:74–75, :81–82 | own-session and rights intersection; cross-credential duplicates/inheritance denied, even via an existing source handle. |
| W32_OBJECT: SET, RESET, PULSE, RELEASE, QUERY, TIMER_SET, TIMER_CANCEL | Object kind/ownership; w32_transport.h:76–84 | own-session and granted access; named-object collision cannot cross sessions. |
| W32_WAIT (0x101): multiple wait, wait-all, alertable, signal-and-wait, own queue mask | Retained handles/current thread; w32_transport.h:7, :87–99; execution-abi.md:2199 | own-session owned objects; signal side requires modify right, not only wait right. |
| W32_APC (0x102): QUEUE, REGISTER, RETURN | Win32 mapped dispatcher/outstanding context; w32_transport.h:8, :101–107; execution-abi.md:2200 | own-session; APC target rights checked, no queue into another uid/SYSTEM. |
| W32_CONTEXT (0x103): SUSPEND, RESUME, GET, SET | Same process and suspended boundary; w32_transport.h:9, :108–120; execution-abi.md:2201 | own-session same process; administrator does not expand supported debugger scope. |
| W32_MESSAGE (0x104): POST, GET, SEND, REPLY, POLL_REPLY, STATUS | Win32 queues, receiver-bound reply tokens; w32_transport.h:10, :122–127; execution-abi.md:2202 | own-session window station; sender/target session checks before payload copy/delivery. |
| W32_MESSAGE: SELECT, MARK, CANCEL, NOTIFY, QUIT, START | Own queue/send token; w32_transport.h:135–140; execution-abi.md:2620–2655 | own-session; cannot mark/reply/cancel another session's token. |
| W32_SECTION (0x105): creation, PAGEFILE/FILE/IMAGE sources | Win32 object/file handle rights; w32_transport.h:11, :49–51, :146–152; execution-abi.md:2203 | own-session and source VFS policy; SYSTEM or admin source fd cannot be laundered into user-readable shared pages. |
| W32_VIEW (0x106): MAP, UNMAP, FLUSH | Own section/view, access flags; w32_transport.h:12, :153–164; execution-abi.md:2204 | own-session; retain source subject, max rights and revocation generation through flush/writeback. |
| W32_LOADER (0x107): OPEN, IMAGE, UNMAP; EXACT/BUILTIN/DATAFILE flags | Win32 immutable snapshots and image arena rules; abi.h:3539–3546; execution-abi.md:2343–2373 | own-session; OPEN checks path permission even on retained/cache hit; BUILTIN cannot rewrite or impersonate trusted SYSTEM image. |
| W32_WORD (0x108): wait/wake | Own private user word; abi.h:3540; execution-abi.md:2375–2380 | own-session self; no cross-process/private-word address alias. |
| W32_FILE (0x109): OPEN, READ, WRITE, SEEK, TRUNCATE, FLUSH, STAT | Win32 file handles/access/share and System-tree restriction; w32_core.h:6, :10–17; execution-abi.md:2425 | own-session plus VFS policy and retained description; raw device names never bypass device authorization. |
| W32_FILE: ATTR, TIMES, DELETE, MOVE, MKDIR, RMDIR, CHDIR | Path/attribute/share checks; w32_core.h:18–24 | own-session plus resolved object/parent/metadata/move policy. |
| W32_FILE: CWD, FULLPATH, FIRST, NEXT, DISK | Caller cwd/find state/volume metadata; w32_core.h:25–29 | own-session query of accessible paths/find entries; anyone nonsecret volume geometry. |
| W32_FILE: LOCK, UNLOCK | VFS range owner; w32_core.h:30–31; execution-abi.md:2659–2664 | own-session retained file identity; lock ownership never substitutes for user authorization. |
| W32_SYSTEM (0x10A): TIME, MEMORY, YIELD, POWER | Win32 public clock/memory/power/current-thread yield; w32_core.h:7, :53–80; proc/win32/system.c:44–81 | anyone nonsecret snapshots; self yield, no machine mutation. |
| W32_SYSTEM: TERMINATE_PROCESS, TERMINATE_THREAD, THREAD_EXIT | Held process/thread handle, self fallback; w32_core.h:56–58; proc/win32/system.c:82–116 | own-session/same uid for other nonprotected targets, administrator across users, SYSTEM protected services; self exit unchanged. |
| W32_SYSTEM: THREAD_PRIORITY, PROCESS_PRIORITY, QUERY_PRIORITY | Handle/priority validation; w32_core.h:60–62; proc/win32/system.c:117 | own-session permitted normal/idle settings; administrator for any already-supported HIGH request; unsupported REALTIME/TIME_CRITICAL stay rejected. |
| W32_SYSTEM: READ_MEMORY, WRITE_MEMORY | Handle must name self; w32_core.h:63–64; proc/win32/system.c:21–26; execution-abi.md:2665 | own-session self only; no new debugger or SYSTEM memory access. |
| W32_SYSTEM: TIME_ZONE | Same call-97 time_capability check; w32_core.h:65–69; proc/win32/system.c:48–60 | anyone GET; administrator setters/acknowledge. |
| W32_SYSTEM: ERROR_MODE (fx-peimage round 2) | Calling process only (SetErrorMode/GetErrorMode); documented SEM_* bits | own process self; a child inherits it at CreateProcess unless CREATE_DEFAULT_ERROR_MODE; no other process's mode. |
| W32_SYSTEM: PROCESS_BASIC (fx-safedisc round 11) | Held process handle with PROCESS_QUERY_INFORMATION (0x400), or the caller's current-process pseudo handle; numeric PID, immutable creator PID, PEB address, exit status, NT base priority | No process opening or authority expansion. OpenProcess still checks security_query_process: SYSTEM targets denied to non-SYSTEM callers including administrators; same-credential ordinary native applications retain the existing grant; cross-credential opens retain the existing administrator/query/terminate/synchronize limits. Cross-process memory remains under its separate, narrower checks. |
| W32_PROCESS (0x10B): CreateProcess/startup/inherit/suspended creation | Existing atomic PE preparation and handle inheritance; w32_core.h:8, :93–99; execution-abi.md:2427 | own-session inherited credential; all startup/image/cwd/handle fields checked as child; no elevation by EXE name. |
| W32_SNAPSHOT (0x10C): create(1), first(2), next(3) | Held immutable Toolhelp snapshot, process/thread/module collection; w32_core.h:9, :100–110; proc/win32/records.c:128–131; proc/win32/snapshot.c:65 and :129 | anyone nonsecret process/thread summaries; module enumeration remains self-only (the existing narrower supported scope); private paths require own-session rights. Administrator status does not add unsupported remote module walking. Filter before storing snapshot. |
| W32_COMPAT (0x10D): action 1 snapshot digest/identity, action 2 copied settings | Own original executable snapshot/shim settings; w32_diagnostics.h:5; execution-abi.md:2569 | own-session self; global AppCompat override writes administrator, immutable builtins SYSTEM. |
| W32_COMPAT: action 3 compatibility attributes (fx-peimage round 2) | Own spawn source only (the retained entry, the snapshot or the caller's own buffer), as action 1; headers and version resource of the caller's own EXE; w32_diagnostics.h `W32_COMPAT_ATTRIBUTES` | own-session self; no other process's image, no file path. |
| W32_REPORT (0x10E): CRASH(1), REFUSE(2), REASON(5) | Caller report/restart reason; w32_diagnostics.h:29–30; execution-abi.md:2570; proc/win32/diagnostics.c:156–159 | own-session self; reason is not permission to restart other users or the machine. |
| W32_REPORT: NEXT(3), CLOSE(4) | Delegated desktop PID; w32_diagnostics.h:29–30; proc/win32/diagnostics.c:143–145 | own-session compositor and faulting target; administrator can request permitted Task Manager termination but cannot silently dequeue another session's registers. SYSTEM may collect trusted diagnostics. |
| W32_REPORT_NATIVE_FAULT (6) | Result kind, explicitly not action; w32_diagnostics.h:26–30 | No callable grant. Native crash records carry the same session privacy as Win32 records. |
| W32_REPORT_HARD_ERROR (8), kind only (fx-peimage round 2) | Queued by the kernel for a faulting thread of the caller's session ("insert the disk"); never an action | No callable grant; the record names the program, drive, volume serial and label only, with the session privacy of crash records. |
| W32_REPORT: ANSWER (9) (fx-peimage round 2) | Delegated desktop PID (as NEXT/CLOSE); the prompt's id; Retry or Cancel only | own-session compositor answering a prompt of a process of the same user (`security_same`); an answer for another user is ACCESS_DENIED; a stale id does nothing. |
| W32_SERVICE (0x200): REGISTER, ACCEPT | Exact path-delegated native role; w32_transport.h:13, :165, :167; proc/win32/service.c:45–57 and :182 | SYSTEM assigns session service role; own-session registered owner operates it. Public REGISTER cannot create the role. |
| W32_SERVICE: CONNECT | Win32, or exact native desktop/control exception; w32_transport.h:166; proc/win32/service.c:215–226 | own-session authenticated peer to the correct service; native programs can request only supported service operations, subject to credentials. |
| W32_SERVICE: PRIORITY | Own normal/idle, high/realtime/time-critical refused; w32_transport.h:168; proc/win32/service.c:243–261 | own-session and same restrictions; no SYSTEM privilege via priority. |
| W32_SERVICE: FOCUS, INPUT | Registered live desktop; w32_transport.h:169–170; proc/win32/service.c:262–283 | own-session compositor to a verified same-session client/TID. |
| W32_DISPLAY (0x201): GRANT, REVOKE | Desktop/accepted client link; present_abi.h:6–8; execution-abi.md:2313–2328 | own-session compositor to same-session connected client, exact pid/token/generation. |
| W32_DISPLAY: FRAME, PALETTE, GAMMA | Presentation lease holder; present_abi.h:9–11 | own-session holder; revocation/logoff drains/rejects pending uploads. |
| W32_RENDER3D (0x202=514): CIUKI_R3D_QUERY, CIUKI_R3D_OPEN, CIUKI_R3D_CLOSE, CIUKI_R3D_RESOURCE, CIUKI_R3D_FREE, CIUKI_R3D_UPLOAD, CIUKI_R3D_READ, CIUKI_R3D_TEXTURE, CIUKI_R3D_SUBMIT, CIUKI_R3D_WAIT, CIUKI_R3D_PRESENT | Admitted Win32 render context/resource handles; abi.h:3378–3390; proc/win32/syscall.c:73 | own-session context/resources; READ cannot expose another context's pixels; PRESENT additionally needs the session's presentation lease. |

Global/private named Win32 objects and window stations are keyed by security
session, not just name. No Global namespace privilege is introduced. Registry
RPC, profile INI leases (PROFILE_ACQUIRE/RELEASE), compatibility reads,
clipboard/format ownership, shell links, installer Run/RunOnce/WININIT queues,
window-class registration and virtual restart are user-space protocols, not
extra syscalls. They must authenticate the kernel peer/session and obey the
filesystem/registry classes above (execution-abi.md:2233–2245, :2657–2674;
win32-personality-contract.md:1058–1107). A standard user's request cannot
cause SYSTEM to write machine settings or execute an installer as SYSTEM.
Virtual restart affects only that session's Win32 processes and permitted
queues. Main section 6.2 defines separate personal/machine schema-2 journals,
same-uid fresh-session replay, v1 unowned quarantine and broker-authorized machine
work; .DEFAULT never becomes the next user's personal queue. It cannot promote
an HKCU Run entry into machine startup.

Library-only helpers such as clock_getres, sbrk, gettimeofday, pthread
mutex/cond wrappers, ELF/libc startup, POSIX/Win32 priority translations and
SIGRETURN/NtContinue trampolines use the listed calls with the caller's
credential. Internal storage_enable_write/test probe checkpoints, firmware
leases, driver activation and kernel scheduler boosts are SYSTEM internal
actions, not user-authorizable APIs (execution-abi.md:538–565, :1207–1274,
:2785–2813). A diagnostic/test selector cannot be set from an ordinary process
to obtain those internal rights.

## Host acceptance and implementation sequence

The [main contract Implementation plan](user-security-contract.md#implementation-plan)
is the single ordered dependency/parallelism plan for sec-k01..k08 and
sec-user-01..06. It assigns files/areas, exact future host commands, acceptance
cases and lead runtime gates. Do not use the two superseded draft sequences.
New security harnesses must exercise production enforcement paths, including
all selectors in the inventory, with spy backends and fault-injected namespace,
endpoint, ownership, raw-I/O and teardown races. Test both errno and unchanged
external state on denial; preserve partial counts only for admitted issued I/O.
No new panic path, test-only privilege fallback or sanitizer relaxation is
permitted. Run suites serially at nice 19. No host suite runs for this design.

## Decisions

Binding sources: [sec-lead-decisions.md](../directives/sec-lead-decisions.md) and
[Lead amendment 1](../directives/sec-contract.md#lead-amendment-1-2026-10-26-1145-cross-review-round-1) and
[Lead amendment 2](../directives/sec-contract.md#lead-amendment-2-2026-10-26-1245-cross-review-round-2).
A1-n/A2-n identify those amendments' numbered decisions; A2 takes precedence.
M-Qn means its sec-model Qn answer; K-Qn means its sec-kernel K-Qn answer.
These close the former open-question tables in both drafts. Interface details
are frozen in the kernel half; account/owner transactions, service storage and
consumer behavior are coordinated in the main half.

| Decision id | Applied decision / location |
| --- | --- |
| M-Q1 | Configured uid 500 may authenticate with its password in Safe Mode while disabled normally; visibility alone is insufficient. Both account tables and recovery flows use this exception. |
| M-Q2 | Ready images leave 500 unset and unable to authenticate until an administrator sets its nonempty password in User Accounts; no distributed recovery password. |
| M-Q3 | One credential/peer ABI, SYSTEM gid/group 0, retained sender identity, active-account EBUSY, coordinated owner/account commit (main section 3.5), service-only authoritative hive files, trusted physical Ctrl+Alt+Delete and session drain. Privilege queries are the frozen read-only view. |
| M-Q4 | Explicit restartable G32 enrollment chooses first administrator; other imported users are Standard with fresh nonreused uids; ordinary boot stops until committed. |
| M-Q5 | 8-63 printable ASCII bytes for custom users/500/Guest; sole enabled blank exception ready-image CiukiUser. Missing unattended secrets fail before writes; secret transport deferred. Historical NIST rationale is identified without a current-compliance claim. |
| M-Q6 | Per-install machine SID from entropy before account publication on first boot, protected, durable and idempotent. Ready clones do not ship one published machine identity. |
| M-Q7 | Standard root files/folders use Creator Owner full control, administrators full ordinary-data control, other Users read/execute, Guest read-only. Approved Guest limits include read-only removable media. Keep personal/machine split, 10,000 KDF pending PIII measurement and no persistent lockout. |
| K-Q1 | Private numeric profiles under /Windows/Profiles, SYSTEM metadata under /System/Security; explicit old-root to uid >=1000 mapping, never 500/501. Shared /Documents stays shared; deletion retires owners permanently. |
| K-Q2 | SYS_SECURITY=101 is frozen in the kernel half with six layouts, fourteen operations, peer fd, profile descriptor, errors/flags/bounds and the read-only SID/token facade. W32_DISPLAY remains under call 96. |
| K-Q3 | 32 policy rules, 32 profile roots, 256 creator-owned root files/folders per volume. Additional fixed volumes follow the same root rule as data volumes, never unprotected system aliases. |
| K-Q4 | Sealed SYSTEM-only boot/service set; all user raw reads/writes on managed system disk refused pending exact sector classification. Maintenance/Setup acts through SYSTEM after admin checks. Common prefix policy replaces Win32 all-/System denial; F5 builtin-store protections remain. |
| K-Q5 | Per-session user w32srv plus SYSTEM machine-registry broker; no SYSTEM desktop. All authoritative hive backing files service-only; HKCU/HKU/.DEFAULT correctly bound; personal non-authoritative libreg preferences may remain owner-writable. |
| K-Q6 | Exact XP default parity is unnecessary; document CiukiOS choices. No persistent lockout, one-second bounded retry. Historical gaps are not implementation blockers. |
| K-Q7 | Ready 500 unset, 8-63-byte custom/Guest passwords, and explicit Setup CD account repair if all administrator credentials/verifiers are lost or corrupt. No implicit empty recovery. |
| K-Q8 | Local shutdown/restart for all interactive users including Guest and on logon screen; mixer/display/input preferences per session, machine defaults admin-only. Sec-k04 audits INPUT_KEYBOARD_SET and CIUKI_SETUP_NET_QUERY and refuses unsupported routes until fixed. |
| A1-1 | Sole-enabled-account blank CiukiUser; A2-7 supersedes password-or-disable/atomic replacement with password-first ordinary operations before another enable/blank rename/demotion. Monotonic auto_logon_retired and reboot/transition tests (main 3.1/3.3/4.2, H03/H10). |
| A1-2 | Call-101 SESSION_LAUNCH/LAUNCH_POLL/SECURE_ENTER/LEAVE require kernel-established SYSTEM LOGON role; exact purpose/descriptor/generation/readiness/rollback/crash contract, apps alive while locked (kernel ABI, H01/H09). |
| A1-3 | Fixed bootstrap roles and service ids, CONNECT/ACCEPT/CANCEL, noninheritable retained peers and bounded framed requests; no claimed-name/uid authority (kernel ABI, main 4.1, H01/H03). |
| A1-4 | One full-vector owner/account batch, one G and reserved owner generation, exact request/reply, durable receipts/STATUS, nonreuse and every commit-order recovery; three-account and sixteen-profile fixtures (main 3.5, H02/H03/H08). |
| A1-5 | Quake III bundled installer and any other shared executable move to protected /Programs/Installers; protected desktop reference/ancestors/cwd, DLL planting coverage; build/catalogue change belongs to sec-user-02 (main 8.3, H08). |
| A1-6 | Exact ready/Setup seed records and persistent bootstrap/SID/consumed codec/state table; only proven unprovisioned origin may initiate blank provisioning; every interruption closes or resumes the same transaction (main 3.6, H03/H08). |
| A1-7 | DOS C: private writable FAT16, D: read-only system view, E: removable; private short work/TEMP and per-user COW separate from filtered profile export; exact INT25/26/7305 failures and private-provider BIOS INT13 (main 8.4, H06). |
| A1-8 | Separate owned personal/machine restart journals, v1 quarantine, current same-uid replay and broker-authorized machine work; logoff/demotion/deletion/crash and Alice-then-Bob cases (main 6.2, sec-k06/H07). |
| A1-9 | sec-k06 owns native libreg reads/generation/import/export/errors adapter, preserves personal preference backend and tests production applets with backing access denied (main 6.2, H07). |
| A1-10 | sec-user-05 migrates console backing/startup, internal logs and temp consumers; generated validated TZ/LC_ALL/profile settings reconcile k01 allowlist (main 8.2, kernel ABI, H01/H11). |
| A1-11 | Remove unsupported XP Home Safe Mode attribution; M-Q1 remains the explicit CiukiOS decision, KB814777's Server/RIS scope is identified (main R4, kernel R9). |

| A2-1 | Main 4.1 freezes selector-bearing BEGIN_AUTH, LOGON-originated CHALLENGE/verification with kernel-observed UI endpoint generation, correlated success/failure outcomes, ENROLL_PLAN/staged/final ENROLL and retained-ready-tuple-only AUTOLOGON. AUTH verification trusts LOGON role only (H01/H03/H10). |
| A2-2 | LOGON service SESSION_LOCK=5 accepts only kernel-established same-session DESKTOP and can request only lock; no unlock/menu-return/authentication authority (kernel service table, main 4.1, H01/H09/H10). |
| A2-3 | Persistent session authentication_required plus console/authentication epochs; ATTENTION cannot lower a lock, POLL/readiness cannot release a newer gate, service death preserves concealment and invalidates old success/cookie (kernel transition table, H01/H09). |
| A2-4 | SERVICE_CANCEL proves cancellation only before first server dequeue; otherwise irrevocable-or-unknown. ACCOUNTS RESERVE/STATUS binds durable client operation ids to original uid/content across reconnection, with bounded expiry/nonreexecution (main 4.1, H01/H03). |
| A2-5 | All request locators zero; OWNER resolves/reserves CREATE roots and existing owner keys itself. Both sides independently validate identical protected destination manifest/tree/map evidence before publication; no stat-derived identity (main 3.5, H02/H03/H08). |
| A2-6 | Metadata/password/unchanged-binding updates use ACCOUNT journal only. OWNER RESERVE includes early ABORTED capacity; CHECKPOINT/COMPACT preserves maps/watermarks/floors with bounded terminal windows and crash recovery, no lifetime management limit (main 3.5/4.1, H02/H03). |
| A2-7 | CiukiUser receives a password before any other interactive account may be enabled. Replacement uses ordinary create/enable then logoff/disable/demote with last-admin protection, no atomic replacement (main 3.1/4.2, H03/H10/H12). |
| A2-8 | Authorized ACCOUNTS PROFILE=8 returns canonical committed root, home and supported shell without uid-derived spelling; closes sec-k01 report question 3 through a service query, no extra syscall (main 4.1/8.4, H03/H11). |

No new policy question remains open in this reconciliation. Lead cross-review,
implementation, target KDF measurements, runtime security/installer evidence and
hardware qualification remain outstanding. The proposed security QEMU suite
still needs the lead's existing policy authorization before execution; this
document grants none. No runtime evidence is claimed by the design.


fx-cp-setup-r2 extends call 99 with CIUKI_RECOVERY_COMPONENT (12; 11 stays CIUKI_RECOVERY_FONT), and the
REMOVE/ADD actions. A live administrator or SYSTEM is required before parsing
and again before mutation. SETUP.LST and SFC.CMP are POLICY_SEALED; direct writes
are refused even to administrators. Round 4 also seals the fixed SFC.PND,
SFC.PNT and SFC.CPN recovery/staging names through the existing fixed-name
policy path without consuming trie slots. The SYSTEM job publishes a
checksummed removal intent before deleting, commits verification afterward,
and replays the retained intent before the next job (including recovery of a
torn CMP). Read-only consumers reconcile pending removal with actual presence.
Caller-owned profile markers retain unfinished shortcut callbacks without
giving the applet baseline-editing privileges. SYSTEM checks membership in the sealed
catalogue and preserves modified files; ADD reads the caller's source using the
retained caller subject and verifies the sealed size and SHA-256. File mutation
and its bounded, catalogue-bound SFC removal bit share the same SYSTEM job.
The applet receives no SYSTEM descriptor or baseline-editing API. Census rows
cover the call, both service actions and both private applet actions. H16 tests
run the production adapter/VFS/policy and SFC scanner together for removal,
re-addition, Standard/Guest refusal, sealed direct routes and invalid state.


### fx-bc cp provider and Dial-Up census

These additive operations keep the existing mandatory logon model; a network
password is not a local account credential or a new elevation path.

| Boundary | Authority and retained data | Verification |
| --- | --- | --- |
| Call 90 DUN GET/CONNECT/DISCONNECT (16..18) | Verified live interactive session; retain the subject through worker cleanup. Generation check; writable result pinned before connect/hangup. Other sessions cannot inspect active or retained previous connection details. Exclusive existing COM lease; no logger/mouse/VM takeover. | `tests/host/lwip/dialup_run.py`; syscall/i686 checks |
| NET_NETBIOS (0x4306) | Any process with a `/dev/net` description: one NCB in the description's own NetBIOS environment (names, sessions, commands end with it); buffers are bounded kernel copies; NCBCANCEL reaches only the same environment. Password-list controls (`CIUKI_NETWORK_CACHE_*` on NET_PROVIDER_CONTROL) act on the caller's own logon session; share passwords (type 6) are never returned. | `tests/host/net/netbios_test.c`, `tests/host/net/network_provider_test.c` |
| NET_PROVIDER_ADMIN (0x4305), GET | Live credential; nonsecret machine client/binding/WINS snapshot. | `tests/host/net/control_admin_run.py` |
| NET_PROVIDER_ADMIN SET | Live SYSTEM or Administrator group. No interactive profile required for SYSTEM machine policy. Check generation and refuse active network resources; persist before publication. Standard/Guest controls are disabled with a reason, and forged events/kernel requests are refused. | native policy write/flush/rename cut fixture and real toolkit |
| NET_PROVIDER_ADMIN PASSWORD | Verified live UID/session; remote provider proves the supplied old secret. Never saved locally; invalidate only matching session/server/user cached credentials after success; no uncertain replay. | real SMB/RAP peer and router fixture |
| Phonebook save/remove and codec properties/install | Own profile for phonebook; no password persisted. Codec helper/installer executes with the existing caller's rights, with no native DLL load or SYSTEM descriptor handed to the panel. | `test_control_extensions.py`, independent authored PE fixture |

Kernel and applet secret copies are erased on completion/page change. Native
machine policy uses the protected C:/system/settings tree and existing FAT
commit/rename transaction. No new account bypass, impersonation interface,
policy opcode or privileged descriptor is created.

## Password list key (fx-pointprint c23)

ACCOUNT derives a 32-byte key from the logon password it has just verified (PBKDF2-HMAC-SHA-256, its own salt, independent of the verifier) and hands it to the kernel with
`NET_LOGON_CONTROL` operation `CIUKI_NETWORK_LOGON_KEY` (8): ACCOUNT role only, `session` 0, the `uid` and `attempt` of the staged logon (the same record `PREPARE` created). The key lives in that
logon record, is bound to the session at BIND, is never returned to any caller and is wiped with the record at logoff, CANCEL or expiry. The kernel seals the user's stored password list
(`/System/Security/PWL<uid>.PWL`, SYSTEM-only by path policy) with it (`src/kernel/fs/pwl_crypt.[ch]`); a session without a key keeps the list in memory only. Details and evidence:
`docs/design/printing-point-and-print.md`, "Continuation 23".

### Re-key on the user's own password change (fx-pointprint c24, journalled in c25)

Windows 98's "Change Windows Password" opens the password list with the old password and locks it with the new one. When a user changes their own password (the old password is proved:
`ACCT_PASSWORD` with `self`), ACCOUNT derives the key of the old password (from the old salt) and of the new one (from the new salt, which `acct_set_password` draws) and sends `NET_LOGON_CONTROL`
operation `CIUKI_NETWORK_LOGON_REKEY` (9): ACCOUNT role only, `session` 0, `uid`, `length` 64, the old key in `data[0..31]` and the new one in `data[32..63]`. **c25: the call is journalled in three phases,
chosen by `flags`**, because ACCOUNT cannot make "verifier committed" and "list re-sealed" one atomic step and a crash between them left the list sealed under a key nobody holds any more:

| phase (`flags`) | when | kernel (`network_pwl_rekey_prepare`, `network_pwl_rekey`, `network_pwl_rekey_abandon`; all under the router lock, which serializes the list's saves) |
| --- | --- | --- |
| `CIUKI_NETWORK_REKEY_PREPARE` 1 | before the new verifier is written (`mutate`, as soon as both keys exist) | opens the list with the old key and seals a copy under the new key into the **journal** `PWL<uid>.RKY` (same atomic temporary-file/commit/rename path as every list write). The list and the live sessions are untouched. No list, or one that does not open under the old key: a stale journal is removed. |
| `CIUKI_NETWORK_REKEY_COMMIT` 2 | after the verifier is durable (`commit_mutation`) | live sessions of the uid take the new key; the list is rewritten under it **from its current content** (a save of the live session between the phases is kept), then the journal is retired. If the list no longer opens under the old key: a list that opens under the new key stays (an earlier COMMIT finished), otherwise the journal becomes the list. |
| `CIUKI_NETWORK_REKEY_ABANDON` 3 | the change is dropped before the verifier was written (validation failure, caller gone) | the journal is removed. A failed commit sends nothing: whether the verifier reached the disk is for the next logon to say. |

**Recovery** (`pwl_open_recovering`, at every logon that has a key) needs no stored key: the key of the *current* password selects the file. The list opens under it: the change did not commit (or the
rewrite finished) and the journal is stale, removed. It does not open but the journal does: the verifier was committed and the finishing rename was lost, the journal becomes the list (one atomic
rename, so after it the list is the journal and a second logon finds nothing to repair). Neither opens: both are unreadable and the journal is removed (the user types the network passwords again).
Crash points covered (host test on the real FAT volume, `network_profile_test.c`, `crash_points`): after PREPARE (before the commit), after the commit and before COMMIT, after COMMIT, after the list rewrite
and before the journal is retired, a stale temporary file, a torn and a bit-flipped journal, a lost list, a repeated PREPARE or COMMIT, ABANDON, another user's files untouched. Not covered by the journal:
a save by the live session in the milliseconds between PREPARE and the crash is lost on recovery (the journal is the list as of PREPARE); it needs a second session of the same user changing their own
password while saving a network password. An administrator's reset has no old password and sends none: the list becomes unreadable, as after a reset in Windows 98. A Standard user's own change goes
through the same path. Source of the behaviour: the Windows 98 Resource Kit's account chapter on the password list and "Change Windows Password"; the journal is this lane's design (write-ahead of the
re-sealed copy under the new key; the commit point is the account database's own).

### fx-safedisc Round 18: CD class requests

The NT CD-ROM class wrappers use MEDIA_CD_CLASS_PACKET (Round 23), a
closed kernel-validated optical command/payload set, for drive-backed queries
and class operations. Arbitrary MEDIA_CD_SCSI packets retain their separate
administrator/read-only policy.
`MEDIA_CD_REMOVAL` (0x4d2a, existing ciuki_media_cd_tray layout, action 0/1)
adds a counted class-driver PREVENT/ALLOW operation. The same live interactive
session or SYSTEM gate applies. Round 23 follows XP class access rules:
there is no administrator requirement for a class lock, DVD session/key,
audio-volume or reservation command admitted by its device-handle rights. Counts belong to
the physical optical slot. Each successful lock/unlock updates the simple
count; only the zero-to-one and one-to-zero transitions issue PREVENT/ALLOW,
and a failed command retains the prior count. Closing or duplicating a handle
and changing the medium generation do not clear it. A different physical
device resets the count. These are physical-device MEDIA_REMOVAL counts,
not EJECTION_CONTROL's protected per-file counts; another admitted caller may
release a simple lock. MEDIA_CD_EJECTION and MEDIA_CD_MCN keep protected
counts tagged by native file description; duplicates/inherited descriptions
share counts, unrelated unlocks are ignored, and final close releases only
that description's counts. Simple and protected locks jointly control the
physical PREVENT state; failed commands retain it and explicit counts. MCN
accepts attribute-only Win32 opens and suspends the optical service's automatic
polling until all owners re-enable it or close. Explicit I/O remains available. Ordinary SPTI
remains literal and administrators retain its full command set. This adds no
arbitrary raw disk, kernel memory or executable-driver access.


### fx-safedisc Round 23: optical class commands

MEDIA_CD_CLASS_PACKET uses the existing 84-byte packet record and the same
local interactive/SYSTEM admission as native audio. It validates captured
MODE SELECT data as one audio page without block descriptors, defined DVD key
formats, read-ahead, reservations and streaming descriptors. Writes to sectors,
firmware, vendor commands and other MODE SELECT pages are refused before ATA
admission. Win32 checks the IOCTL access bits, DVD_SEND_KEY vs SEND_KEY2 types,
and FILE_READ_ATTRIBUTES for protected locks. MEDIA_CD_POLICY persists only
one validated DeviceHotplug bit per optical slot at a fixed machine Settings
path. It has the same live-session/SYSTEM admission, and SET requires the
native file description's write grant. It accepts no caller path, arbitrary
configuration data or registry operation; the FAT/VFS commit reports failures.
Byte writes to /dev/media remain refused, and writable control opens do not
bypass the existing administrator check on disk formatting. No credential is
promoted. No process receives
kernel memory access or a driver-loading capability. Sources and regression
evidence: docs/validation/fx-safedisc.md, Round 23.
