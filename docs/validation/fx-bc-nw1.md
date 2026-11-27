# fx-bc nw1: SMB client and network drives

The review-fix section at the end is the current state. Earlier evidence and
remaining-work lists are preserved as historical records. The full client-row
mandate remains incomplete.

## Reference behaviour and sources

Read the complete `fx-bc.md` directive and the supplied AGENTS instructions.
The directive present at implementation start contains 31 lines and no amendments.
The sibling `fx-bc-big.md` assigns different lanes.

The owner's Windows 98 Resource Kit was consulted read-only at
`/home/peronslayer/Desktop/CiukiOS/build/rskt`:

- `wrkc16_2.htm`, Client for Microsoft Networks: peer and server networks,
  long names and a client distinct from the server.
- `wrkc18_2.htm`, system/network logon and optional password caching.
- `wrkc18_4.htm`, Peer Resource Sharing: Windows 98's Vserver.vxd speaks SMB;
  share security associates a password with a share, while user security
  validates a user against an account server. These are separate modes.
- `wrkc15_3.htm` and `wrkappf_1.htm` supply the TCP/IP and HOSTS context;
  the existing lwIP/socket and LMHOSTS/NBNS services remain the transport base.

Internet primary sources consulted before implementation:

- [MS-CIFS specification](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cifs/d416ff7c-c536-406e-a951-4f04b2fd1d2b)
  and its [command index](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cifs/990c096a-110d-4614-ae4a-b850f532616f).
- [Authentication algorithms, MS-CIFS 3.1.5.2](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cifs/4d1a2cb0-0951-462a-8582-121fd1afe28e):
  separate LM and NT responses to the negotiated challenge.
- [Negotiation response, MS-CIFS 3.2.5.2](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cifs/8ab14111-9b41-4ede-ac94-dbea557451c6):
  retain access mode, challenge, capabilities, session key and buffer size.
- [Session response](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cifs/ab694879-80ac-423e-ad5c-3a603c01f9aa)
  and [tree connection](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cifs/c7cb45aa-f923-4cd4-a9d5-4a1418e41d42).
- [NT create request](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cifs/f2a0f032-7545-41c9-9ceb-aab39852c11a),
  [read response](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cifs/f52bc170-49be-41da-bfcf-5e3019a2307e),
  [write response](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cifs/ab8d9516-8149-4052-ac26-efa9a585580f)
  and [Transaction2 response](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cifs/0402a2b0-0041-47d8-90d6-8c72856cdefa).
- [RFC 1002](https://www.rfc-editor.org/rfc/rfc1002), sections 4.3 and 5.3:
  encoded NetBIOS names and TCP session framing on port 139.
- [WNetAddConnection2](https://learn.microsoft.com/en-us/windows/win32/api/winnetwk/nf-winnetwk-wnetaddconnection2w)
  and [WNetCancelConnection2](https://learn.microsoft.com/en-us/windows/win32/api/winnetwk/nf-winnetwk-wnetcancelconnection2w):
  a letter redirects to a remote resource; remembered connections and active
  connections differ; disconnect without force refuses open files.

## Repository comparison and implementation decisions

At the starting revision `apps/files/vfs.c` implements only local POSIX I/O;
`fm_posix_path` collapses double slashes and rejects backslash UNC input.
`sdk/libciuki/names.c` already resolves LMHOSTS and B-node NBNS names.
The kernel VFS binds FAT and read-only filesystem volumes and has no user
filesystem service interface. Name lookup alone is not a file-sharing client.

Implement the SMB wire engine as private Files sources, without modifying the
kernel ABI or public SDK headers. Use explicit, serialized connection ownership,
bounded messages, deadlines and validated offsets. Request no opportunistic
locks. Do not replay mutations after an uncertain transport failure. Fail
unsupported dialect/security requirements explicitly. Reuse Files' worker for
network operations; never perform a connect or share listing on the UI thread.
Preserve UNC server/share roots during path normalization and parent navigation.
Never save plaintext network passwords to the profile.

Implementation evidence and remaining integration work are recorded below after
the host tests. Host wire fixtures cannot establish Windows 98/Samba or physical
LAN interoperability; the lead must run those checks separately.

## Implementation and host evidence

Implementation checked on 2026-11-06 (date obtained with `date -Is` before
writing this record). Starting revision: `11802710c4083faa183727dfd170550bccd445b0`.

`smb_client.c` and the original MIT-licensed `smb_auth.inc` implement a bounded
SMB1 client, offering NT LM 0.12. No source is vendored. Additional algorithm
references are [MS-NLMP NTLMv1](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-nlmp/464551a8-9fc4-428e-b3d3-bc5bfb2e73a5)
and [FIPS 46-3](https://csrc.nist.gov/pubs/fips/46-3/final). LM is used for
legacy share passwords; user authentication sends separate LM and NTLMv1
responses. Non-ASCII/overlong share passwords, mandatory signing and nonblank
plaintext authentication are explicitly refused. This is a legacy unsigned
client: enabling SMB1 alone on a modern Samba server does not establish that
its authentication policy accepts this client. NTLMv2 and signing remain work.

The engine implements NT/legacy open, large/32-bit Read/Write AndX, short reads
and writes, flush, close, stat, mkdir/rmdir/unlink/rename, truncate, basic
metadata setting, range lock/unlock and FindFirst2/FindNext2/FindClose2.
Requests use at most 32 KiB; data chunks use at most 16 KiB and respect the
server's negotiated buffer. Directory scratch is allocated on the heap to
keep the native 4 KiB stack-frame limit. Replies validate command, PID, MID,
UID/TID, lengths, byte counts, record links and transaction fragment offsets.
Malformed or interrupted streams are poisoned. Mutations are never retried;
an independently initiated operation may establish a new connection only when
no remote handle survives. There are at most eight connections and 64 handles.

`network_vfs.inc` routes the existing Files VFS to SMB for UNC paths and mapped
letters. File copy jobs retain their short-I/O/progress/error paths. TCP sockets
are nonblocking; direct and NetBIOS connection attempts have 3-second deadlines,
SMB operations 10 seconds. DNS uses the existing SDK resolver (its own bounded
policy, not the socket deadline). A late physical mount at a mapped letter
causes EBUSY rather than redirecting an operation to a different device.

`network_ui.inc` adds Map/Disconnect sheets to the File menu, with drive,
folder, user, password, domain and reconnect fields. Connections execute on the
existing scan worker. The toolkit's private `du_widget.secret` masks password
edits and suppresses copy/cut and Undo storage. Password fields and worker
copies are cleared. Targets, users and domains can be saved in the user's
`network-drives.cfg`; passwords cannot. Remembered targets are loaded offline
and connected lazily. A password-protected remembered target requires mapping
again with the password after its owning process exits.

Reviewed actual toolkit frames: Map, an equal-length different password (same
pixels), Disconnect, busy disconnect and invalid C: mapping. Hashes are in
`tests/host/desktop/network-drives-goldens.json`. The dialogs fit, text and
buttons are legible, and the Ciuki portrait remains in the native shell.
The checked frames are host renders, not guest evidence.
The existing 35-frame Files UI suite and the Recycle Bin UI suite also pass.
Only `files-menu-file.xrgb` needed an intentional reviewed golden update for
the two new commands; the other 34 Files frames are unchanged. Both existing
17-item File-menu count assertions now expect 19 items.

Verification commands and exact results are in
`build/codex/fx-bc-nw1-report.md`. The new wire, adapter and UI tests reach all
their PASS assertions with ASan/UBSan, then exit unsuccessfully because
LeakSanitizer cannot operate under this host's ptrace restrictions. Leak
detection stays enabled. This is **not a green sanitizer gate**.
The existing Files model, version and navigation tests pass using their
repository-defined harness configuration. Six changed native translation units
compile with the production i686 compiler and stack-frame limit. The narrow
UNC regression returns 17 (`UNC input missing`) against the starting model and
0 against the changed model. No kernel/public SDK ABI record was changed.

## Inventory disposition and remaining work

This work is a partial nw1 implementation, not completion of the lane.

| Rows | Disposition |
| --- | --- |
| FM-36, NW-12 | Files map/disconnect, private SMB operations and UNC handling implemented with the above host evidence. The Sharing tab/server/browser is nw2. The client is not yet a system-wide redirector. |
| NW-1 | Existing NICs reused. No NDIS miniport qualification added. |
| NW-2, NW-4 | Existing lwIP configuration, DHCP and WinIPCfg reused; not changed. |
| NW-3 | No Network applet client/service/bindings or WINS UI added. Coordinate with cp/nw2. |
| NW-5 | Existing network diagnostics retained. NET USE/map/disconnect command-line integration is not implemented. |
| NW-6 | Existing SDK HOSTS/LMHOSTS/NBNS resolution reused. WINS, remote INCLUDE/alternate groups and boot PRE caching are not added. |
| NW-7 | Existing Winsock retained. No WNet/MPR provider, UNC-aware CreateFile or Win32 directory API integration added. |
| NW-8 | Browser uses its existing network client. Remaining Internet Options and browser features were not implemented in nw1. |
| NW-9 | Existing Find People/address book retained. E-mail/news/LDAP/WAB functionality remains missing. |
| NW-10 | FTP and Telnet clients remain missing. The old exclusion does not satisfy the new fx-bc scope. |
| NW-11 | Dial-Up/PPP/VPN/Direct Cable clients remain missing. The old exclusion does not satisfy the new fx-bc scope. |
| NW-13 | Private SMB NetBIOS session framing on 139 added; this is not a generic NetBIOS API for games. Existing IPX/SPX is unchanged. Generic name/session/datagram APIs and WINS remain open. |

Integration decisions required from the lead:

1. Freeze the system-wide network filesystem/provider contract. The existing
   kernel VFS has no user filesystem service registration. Files-private
   descriptors cannot be passed to ordinary libc, Win32, DOS, mmap/exec or
   other applications. Map/unmap, busy handles, reconnect and drive-letter
   reservations must belong to a session service, not individual processes.
2. Coordinate that service with nw2 browsing/sharing, cp client/binding UI,
   w32b's WNet/MPR API and the printer lane's network printer transport.
   File-menu commands exist; FM-9 toolbar integration is still absent.
3. Finish session credential ownership, prompt/reconnect and cross-process
   profile serialization. Current profile updates are atomic replacements but
   concurrent processes may overwrite each other's remembered map edits.
4. Complete NTLMv2/signing, DFS, OEM codepage conversion and legacy-server
   information-level fallbacks, and qualify the actual dialect/security paths
   against Windows 98 and an independently configured Samba peer. Core
   metadata/truncate/lock APIs also need public file API adapters.

The lead's required runtime checks (none executed here): one canonical image,
existing network smoke and acc-t23 under the repository rules; real SMB1 Samba
and Windows 98 share/user authentication; port 445 and port 139 with LMHOSTS
names and numeric addresses; enumerate enough names for multiple pages and
fragments; long/Unicode filenames; copy in both directions with independent
checksums, rename/delete/read-only/share-lock failures and disk full; disconnect
with an open file; unplug during write without silent replay; reconnect and
logoff credential cleanup; multiple native/Win32/DOS consumers and physical
drive hotplug. Missing public integration must be finished before those last
consumer checks can pass. No QEMU, systemd scopes or image build was run.


## Round 2 — current implementation and decisions

Recorded after `date -Is`: 2026-11-06T03:01:31+01:00. Round-1 text above is
preserved. Its architecture decision 1 is superseded by the supplied lead
choice, implemented in `docs/design/network-provider-contract.md`.

Additional primary research: Resource Kit `wrkc28_5.htm` (IFSMgr and filesystem
redirectors), `wrkc29_2.htm` (Vredir/SMB), `wrkc29_3.htm` (MPR owns persistent
connections), and the existing logon sections. Microsoft
[network redirectors](https://learn.microsoft.com/en-us/windows/win32/fileio/network-redirectors),
[adding a connection](https://learn.microsoft.com/en-us/windows/win32/wnet/adding-a-network-connection),
[WNetCancelConnection2](https://learn.microsoft.com/en-us/windows/win32/api/winnetwk/nf-winnetwk-wnetcancelconnection2w)
and [WNetRestoreConnection](https://learn.microsoft.com/en-us/windows/win32/api/winnetwk/nf-winnetwk-wnetrestoreconnectionw)
were checked. The latter describes NT-family logon integration; it is not used
as evidence of the Windows 98 kernel/logon architecture. For Windows 98 the
Resource Kit is the architectural rule. No NTVDM inference was made.

Decisions applied without asking the lead:

1. Keep remembered-map policy in the MPR-style router, separate from the SMB
   provider. Attach one kernel-owned router to a VFS instance. A callback
   supplied by an application is never a filesystem registration.
2. Key connections and handles by both UID and logon session, with token
   generations that cannot revive a stale handle after letter reuse.
3. Serialize map publication and complete-profile replacement; on save failure
   preserve the prior live map. Never pass passwords to profile storage.
4. An offline restore record reserves its letter without network I/O. A later
   explicit reconnect supplies credentials. Logoff wipes connection secrets.
5. Reserve physical slots, including empty ones, through the host's occupied
   letter mask. Refuse conflicts instead of changing an operation's target.
6. A subfolder map is a root. Normalize the suffix independently; reject `..`
   escaping that root. This is fixed in the actual Files adapter as well as
   the provider router. The reconstructed original branch fails the new test.
7. Refuse busy disconnect without force. Force disconnect invalidates existing
   tokens; reconnect never makes them usable. Disconnect without removing the
   profile entry retains an inactive remembered map in later saves.
8. Preserve mutation failures without automatic wire replay. Provider callbacks
   run without the namespace lock and are serialized by the provider router.

Implemented: `network_provider.[ch]`, `network_smb.[ch]`, `vfs_network.[ch]`,
VFS ownership/destruction and a freestanding kernel copy of the original SMB
wire engine. Host fixtures register and exercise the actual SMB provider over
an authored wire peer. They also cover four concurrent callers, 128 handles,
resource exhaustion, save failure, per-session denial, inactive restore,
force/reconnect and allocation retirement. All eleven native/kernel translation
units compile with production i686 flags and frame limits.

**Production integration is incomplete.** The kernel does not yet register a
live socket transport at boot or dispatch ordinary native, Win32 or DOS file
operations to this router. It has no real per-user provider-profile/logon
backend. Files continues using its private implementation. Tests of callback
policy do not establish those missing paths. Every lane row's final state,
remaining implementation and exact verification command/result appears in the
current round-2 report at `build/codex/fx-bc-nw1-report.md`. NW-1/3/5–13 remain
partial or missing as specified there; NW-2/4 retain their existing host state.
The earlier FTP/PPP exclusions are superseded and do not satisfy fx-bc.

The leak-enabled repository SMB runner still fails at the known ptrace limit.
The explicitly requested direct ASan/UBSan replays use
`ASAN_OPTIONS=detect_leaks=0` and pass, including all five network UI hashes.
Existing Files model/navigation/version, 35 Files frames, Recycle Bin UI and
Cleanup tests pass. Current Map/Disconnect/busy/invalid-drive frames were
visually reviewed. No golden was changed in round 2. `nm` finds no duplicate
external symbol across the new kernel objects or the three installed SDK
archives checked. No public ABI/SDK header was changed, so the conditional ABI
oracle/generator requirement is not triggered. No new panic path was added.

The runtime/independent-peer checklist above still applies. No QEMU, image
build, systemd scope, git staging/commit/merge/push or diary edit was performed.

## Round 3: production frontend integration

The Resource Kit IFS/MPR ownership decision remains binding. The production
backend registers at native filesystem bootstrap, restores the verified
session profile before desktop launch, and drains connections in PID 1's
sleepable session-drain pass. Security state transitions themselves perform
no network waits. Persistent records contain targets and account names, never
passwords. A temporary profile file is committed and replaced using the
existing local FAT rename-replace transaction. A lost server never causes
automatic replay of a mutating request.

Additional primary-source checks:

- [Microsoft MS-DOS Encyclopedia, function 5Fh](https://www.pcjs.org/documents/books/mspl13/msdos/encyclopedia/section5/):
  subfunctions 02/03/04, guest buffer bounds, device type, ASCIIZ target plus
  password, and preservation of the caller's user-data word. This is the
  DOS API description, not a Windows NT NTVDM implementation.
- [lwIP sequential API](https://www.nongnu.org/lwip/2_1_x/group__netconn.html)
  and the pinned upstream 2.2.1 `api.h`, `api_lib.c`, `api_msg.c`: the kernel
  redirector owns its netconns rather than borrowing the first application's
  descriptors. Completion of a nonblocking connect is checked separately
  from an initially clear last-error value. Read/write waits use deadlines.
- [RFC 1002](https://www.rfc-editor.org/info/rfc1002/) and the existing shared
  `name_wire.h` parser: HOSTS/LMHOSTS precede a bounded B-node name-service
  lookup for short server names. Reply ID, question/owner, class, type and
  length are validated; a port-139 session request remains a separate step.
  The UDP broadcast option must be set on lwIP's core thread. This lookup
  does not claim WINS or a generic NetBIOS session/datagram API.
- [Samba smb.conf](https://www.samba.org/samba/docs/current/man-html/smb.conf.5.html):
  an NT1 dialect alone does not guarantee that a peer accepts LM/NTLMv1.
  Independent Windows 98 and Samba peers remain required for qualification.

Native descriptors, legacy VFS handles and INT 21h calls now have shared
provider calldowns. `VFS_PROVIDER_IO` releases namespace and volume mutexes
without requiring a physical-volume reservation. The ordinary FAT macro
retains its existing physical-volume precondition. The host integration
fixture checks the namespace mutex in each provider callback.

This round is not completion of the entire lane. The report gives the exact
tests, remaining implementation gaps and unavailable external qualification.

### User authentication follow-up

[MS-NLMP 3.3.2](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-nlmp/5e550938-91d4-459f-b67d-75d70009e3f3)
defines the NTLMv2 response and session key. The
[Microsoft known-answer example](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-nlmp/fa2bc0f0-9efa-40d7-a165-adfccd7f6da7)
provides an independent proof value. MD5 and HMAC follow the algorithms in
[RFC 1321](https://www.rfc-editor.org/info/rfc1321/) and
[RFC 2104](https://www.rfc-editor.org/info/rfc2104/); the implementation is
original project code, not copied upstream source.

Decision: the production transport supplies fresh nonce bytes from the kernel
entropy service. Encrypted user authentication uses LMv2/NTLMv2 when that
service is provided; share-level servers retain their LM tree password.
Entropy failure is propagated rather than substituting a predictable nonce or
falling back to NTLMv1. The negotiate response supplies the server FILETIME.
The classic session setup does not advertise SPNEGO/extended security; this
change does not claim NTLMSSP, channel binding or mandatory SMB signing.
The private legacy test adapter retains its explicitly selected v1 mode.
Non-ASCII NTLMv2 account uppercasing is rejected until the full Unicode
case-mapping service can be used; UTF-16 passwords and paths remain supported.

The Resource Kit persistent-connection/MPR split and the previously cited
WNetRestoreConnection credential-prompt contract also apply to Files. Restore
must not save a password or block logon waiting for a server. A failed mapped
navigation queries its remembered identity on the existing storage worker;
Files then asks for a password and retries the original folder only after the
user submits it. Reconnect never changes the target/account of an existing
mapping, and a password failure does not silently replace or disconnect it.
Other offline maps for the same authenticated account/server may reuse that
session's password; different UIDs, logon sessions and accounts may not.

The final i686 compile found that the kernel's smaller errno set lacked
`EPROTO`, although the host headers supplied it. The SMB kernel build had
therefore previously collapsed malformed framing into `EIO`. Transport
invalidation must distinguish protocol loss from a server disk I/O error.
Decision: add `EPROTO=71` and its `CIUKI_` alias to the existing Linux-numbered
ABI, matching the primary
[Linux UAPI definition](https://raw.githubusercontent.com/torvalds/linux/master/include/uapi/asm-generic/errno.h),
and add both independent oracle constants before repeating the ABI section
and API-reference generator. Ordinary disk `EIO` remains nonfatal to the
connection; framing loss invalidates its tokens without replay.

### Unified DOS backend audit

Repository comparison found two separate DOS consumers: `dos_file.c` is the
older dispatcher; the canonical image uses `dos_unified_ifs.c` and the pinned
FreeDOS fork's DFV2 callouts. Host evidence from the former cannot establish
the latter. The existing DFV2 direct AH-claim bitmap and local IFS CDS channel
are the integration points; no NTVDM model or new guest wire record is needed.
The shared 5F parser is reused with DFV2 memory checks. Redirected letters are
published through the existing local IFS CDS channel; IOCTL identifies their
network nature, and native tokens still enforce session/force-disconnect
ownership. Native mappings are synchronized before claimed direct file calls.
UNC conversion before FreeDOS's short/LFN resolver remains a separate gap;
an older-dispatcher UNC test is not evidence for that canonical path.

The unified force-removal fixture also exposed a frontend lifetime defect:
canonicalizing `Y:` to UNC before the actual open could select `Z:` when both
mapped the same share. The canonical path is retained for node identity, but
native, legacy, metadata, enumeration and executable calldowns now preserve
the selected mapped spelling. Forced removal of Y must invalidate native,
legacy and unified SFT handles opened through Y while Z remains mapped. The
new test checks all three consumers, rather than fixing the unified caller
alone. A deleted CDS retains an owned tombstone for old SFTs, preventing any
fallthrough into the local FAT dispatcher after force removal.


### Final host evidence for round 3

The exact commands and full row-by-row remainder are in
`build/codex/fx-bc-nw1-report.md`. Direct accepted ASan/UBSan replays pass the
wire, router, registered SMB, Files shared-control, real-toolkit UI, actual
native/Win32/older-DOS/canonical unified backend and FAT profile fixtures.
All seven reviewed frame hashes pass. The independent published NTLMv2
proof/LM/key vector passes. A peer that applies a write and loses its reply
observes exactly one applied write; its old tokens are invalidated.

Reconstructing only the old canonical-only legacy calldown fails the new
Y/Z lifetime assertion; the current integration fixture passes. Reconstructing
only the missing session guard fails its dedicated assertion as well. These
are focused branch regressions, not whole historical-tree comparisons.
All six native and sixteen kernel units compile for i686 with production
flags and the existing kernel frame limit. Both existing DFV2 wire/direct-hook
source checks pass. The ABI section reports 3699 passing target/native checks;
the API reference is regenerated. `nm` finds 59 distinct new production
provider exports and no duplicate with the three installed SDK archives.
Existing Files/local/recycle regressions pass. DOS file-api, continuation,
cache-barrier, admission and i686 groups pass; two unchanged leak-enabled
groups stop at LeakSanitizer shutdown after their assertions.

The repository SMB/integration harness retains leak detection: nine tests,
four failures and three errors at the restricted runner's LeakSanitizer
ptrace fatal exit. Direct replay with the user's accepted `detect_leaks=0`
passes; it is not a leak-enabled gate. No independent Windows 98/Samba peer,
live kernel netconn, canonical image build, QEMU or hardware result is claimed.
Canonical unified short/LFN UNC dispatch, the other remote API gaps and the
remaining NW client rows are still internal unfinished work. Their absence
is not explained away by the external qualification limits.


## Next round: CIFS signing and device-less DOS UNC

Recorded after `date -Is`: 2026-11-06T09:32:43+01:00. The complete local
`fx-bc.md` has 31 lines and no amendments or lead-note section. All prior
uncommitted work is retained.

Primary sources checked before this implementation:
[MS-CIFS receiving/signature verification](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cifs/35839d07-0f69-4d20-af2f-2c45aa7522b3),
[server sequence rules](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cifs/6bfcd3d9-6e61-4e0e-b5b6-1ee893e39f8f),
[Samba upstream signing implementation](https://github.com/samba-team/samba/blob/master/libcli/smb/smb_signing.c),
[WNetOpenEnum](https://learn.microsoft.com/en-us/windows/win32/api/winnetwk/nf-winnetwk-wnetopenenuma),
[WNetEnumResource](https://learn.microsoft.com/en-us/windows/win32/api/winnetwk/nf-winnetwk-wnetenumresourcea),
[WNetConnectionDialog](https://learn.microsoft.com/en-us/windows/win32/api/winnetwk/nf-winnetwk-wnetconnectiondialog).
The read-only Resource Kit chapters 16/18/29 remain the Windows 98 architecture
rule. Repository comparison: the classic client discarded the NTLMv2 session
key and rejected required signing; the canonical IFS accepted only drive paths
and the LFN path resolver rejected UNC even though pinned FreeDOS K2043
`newstuff.c` already sends UNC to the redirector with a sentinel current CDS.

Decisions: sign classic CIFS using MD5(session key || NT response || SMB),
exclude transport framing, verify every response and transaction fragment before
using data or status, and poison the stream on mismatch without replay.
Negotiate optional signing for authenticated user-security sessions as well as
required signing; do not silently downgrade. Share-security/anonymous sessions
have no user signing key and cannot satisfy mandatory signing. Erase keys on
failure, disconnect and provider destruction. The original hash implementation
is reused; no Samba source is copied.

DOS UNC uses a device-less private IFS view and SFT identity, consuming no
letter or CDS. The VFS router still authorizes the retained subject. Mapped
paths retain their mapping lifetime; UNC handles use their own connection
lifetime. DOS cannot select UNC as a current drive; a UNC chdir reports error
3. LFN canonicalization preserves the server/share prefix and applies the
existing OEM conversion and traversal bounds.


### Round 4 implementation evidence and client decisions

The current report is `build/codex/fx-bc-nw1-report.md`; it preserves all earlier
reports and lists exact sequential commands/results. The lane as a whole is
still incomplete. The implementation described here does not stand in for the
remaining client rows. No scope decision is awaited.

The new `mpr.dll` is built into the normal builtin store, replacing its census
placeholder. A/W AddConnection, AddConnection2/3, CancelConnection/2,
GetConnection, OpenEnum, EnumResource, CloseEnum, ConnectionDialog and
DisconnectDialog execute real operations. Native kernel device controls derive
the identity from the retained caller. Device-less connections are temporary;
remote-name cancellation cancels device-less connections and preserves mapped
letters, as specified by
[WNetCancelConnection2](https://learn.microsoft.com/en-us/windows/win32/api/winnetwk/nf-winnetwk-wnetcancelconnection2a).
Busy refusal, force invalidation, persistent removal, remembered offline queries
and default authenticated server credentials share the existing kernel router.
UNC handles have a device-less lifetime independent of a mapped alias. Rename
across two contexts for the same provider/share/account uses the source tree;
a different share/account remains a cross-device error.

Enumeration has independent generation tokens, bounded dynamically allocated
snapshots, exact buffer-size retry without consuming an entry, packed resource
arrays with in-buffer strings, partial batches, end-of-enumeration and stale
handle rejection. W wrappers follow the existing Win98 Unicode-layer/ACP policy
and reject lossy input conversion. ANSI input is converted to UTF-8 at the
provider boundary. The DLL implements its own strict UTF-8 boundary because
the existing kernel32 conversion API does not implement CP_UTF8; no unsupported
65001 conversion is assumed.

Connected/remembered resources come from the session router. Explicit server
containers enumerate actual disk/printer shares over CIFS IPC$ using
[MS-RAP NetShareEnum](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-rap/52a6d420-a400-4d76-97f7-7ac10550e4fe)
and the
[CIFS RAP transaction](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cifs/46fa8691-0d3b-4a4e-91c0-4657250d7514).
The transaction parser is shared with Transaction2, including fragment bounds
and signature verification. RAP's non-resumable overflow fails explicitly,
without presenting a truncated listing as complete. Provider-wide computer
discovery currently exposes known session servers; the full browser service
is the nw2 integration dependency. A direct server enumeration does not require
a pre-existing mapped drive. Network printer share discovery is implemented;
printer connections/spooling are not.

The real USER Map dialog has drive/folder/user/password/reconnect controls and
a Browse button backed by WNet. Its worker supplies a dropdown of server shares.
Cancel returns -1, successful mapping returns 0, and busy disconnect shows the
error in the sheet. The real USER/GDI fixture drives cancellation, successful
map, browsing and busy refusal, compares two different equal-length passwords,
and pins five reviewed 800x600 frames in `mpr-goldens.json`. All labels fit; the
dropdown displays both returned shares. There is no password in snapshots or
persistent mapping records. Native Files' seven previous frames are retained.

Canonical DOS evidence now exercises the actual DFV2 backend: short UNC SFT
open/read/close, direct LFN 716Ch UNC open and SFT I/O, 7160h normalization and
long/short name conversion using server-supplied FIND_BOTH_DIRECTORY_INFO
aliases, plus traversal rejection. A remote directory lookup preserves the
server's alias; it does not fabricate a colliding 8.3 name. Mapped calldowns keep
the selected letter and UNC calldowns preserve their canonical UNC prefix.
Reconstructed pre-fix branches (required-signing refusal and UNC chaining) fail
the new assertions; current sources pass. These are focused branch regressions,
not a claim to execute an entire historical revision.

`NET USE` now lists/queries maps, maps with account/domain/password and an
explicit persistent setting, chooses a free letter for `*`, and disconnects
through the same session control. Password copies are erased. `NETSTAT` uses
service names for the standard ports from the
[IANA registry](https://www.iana.org/assignments/service-names-port-numbers/),
with numeric fallback and unchanged `-n`. Ethernet output includes octets,
unicast/non-unicast packets, discards, errors and unknown EtherTypes through a
new read-only counter snapshot.
[RFC 2863](https://www.rfc-editor.org/info/rfc2863/) supplies the counter model: TX
packet classes count accepted submissions, TX octets count successful
completions, and retriable backpressure is not a discarded packet. RX classes
are measured at ingress. A zero software TX-discard counter means no accepted
frame was discarded by this common layer; driver errors are reported separately.
Eight register/DMA NIC models, read-only control validation and 64-bit snapshots
are exercised; this does not qualify any original NDIS miniport binary.

ABI integration: every `ciuki_net_counters` field is declared on a separate line
and has a literal size/alignment/offset oracle row, as do all new kernel
constants. Both NETRESOURCE records and every public MPR constant have explicit
compile-time oracle checks, including the i386 build. The oracle passes 3720
checks before the known LeakSanitizer shutdown failure. `gen_api_reference.py`
is rerun. No upstream C source is vendored. The existing original SMB source
inclusion is checked with nm against the provider objects and SDK archives.

The i386 runtime probe is killed with SIGSYS (-31). The leak-enabled repository
runners remain unchanged and still fail because LeakSanitizer cannot use ptrace.
The separately authorized `ASAN_OPTIONS=detect_leaks=0` replays exercise ASan and
UBSan and pass; they do not claim leak checking. Real Windows 98/Samba peers,
original media/miniports, guest and hardware qualification remain lead checks.
Missing media/peers did not prevent the authored RAP/signing/API/driver fixtures.

Outstanding internal implementation: client/service/protocol bindings and WINS;
LMHOSTS remote INCLUDE/alternate/PRE and WINS cache; Winsock OOB/wider providers;
broader browser options/authentication/script window coordination; mail/news,
WAB/LDAP integration; FTP/Telnet; modem/PPP/VPN/Direct Cable; generic NetBIOS
registration/session/datagram APIs and SPX II/routing; persistent password cache
and unmapped-UNC prompts; remote volume/complete metadata/section coherency;
NTLMSSP/SPNEGO, non-ASCII account uppercase, DFS and OEM/legacy fallbacks; network
printer connections/spooling. These are unfinished code, not external blockers
and not a new exclusion from the fx-bc mandate. No claim of full nw1 completion
is made.


## Review fix round — 2026-11-06 12:53 CET

Recorded after `date -Is` returned `2026-11-06T12:53:56+01:00`.
The lead review `fx-bc-nw1-review-1220.md` identifies four concrete integration
faults and one incomplete-scope finding. The latter remains open; adding an
FTP client and an NVT Telnet client does not finish all client inventory rows.
No scope exclusion or external blocker is inferred.

Primary sources consulted before the changes:

- Microsoft [WNetGetLastErrorW](https://learn.microsoft.com/en-us/windows/win32/api/winnetwk/nf-winnetwk-wnetgetlasterrorw)
  and [WNetRestoreConnectionW](https://learn.microsoft.com/en-us/windows/win32/api/winnetwk/nf-winnetwk-wnetrestoreconnectionw):
  preserve the actual delayed imports of the shipped shlwapi.dll, restore a
  selected device or all remembered devices, and prompt on authentication
  failure. The provider returns system errors directly, never
  ERROR_EXTENDED_ERROR, so its extended-error record is empty. There is no
  process-global error record shared between threads.
- Microsoft [LockFileEx](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-lockfileex),
  [CIFS application byte-range locking](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cifs/0a200d60-4cfb-47fd-b15d-6c55fc155a6f)
  and [LOCKING_ANDX request](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cifs/b5c6eae7-976b-4444-b52e-c76c68c861ad):
  the retained remote FID owns the lock; shared/exclusive mode and 64-bit ranges
  must reach SMB. The kernel's local FAT identity table cannot identify remote
  objects or exclude another network client. Provider lock conflicts map to
  ERROR_LOCK_VIOLATION, and stale tokens fail without a new wire call.
  The audit distinguishes [CIFS ERRlock/ERRbadshare](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cifs/8f11e0f3-d545-46cc-97e6-f00569e3e1bc)
  and [NTSTATUS lock conflicts](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-erref/596a1078-e883-4972-9bbc-49e60bebca55):
  the wire engine preserves the distinction, and DOS maps record conflicts to
  error 33, including conflicts reported by read/write operations.
- Microsoft [GetDriveType](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-getdrivetypea):
  mapped session drives are DRIVE_REMOTE. Session-private mapping masks join
  physical slots without exposing another user's mappings or shadowing a
  physical hotplug collision. Volume-space queries still return
  ERROR_NOT_SUPPORTED with a discovery record; the facade can discover the
  drive without treating missing allocation-unit information as valid space.
- Windows 98 Resource Kit `wrkc16_2.htm`, `wrkc18_2.htm`, `wrkc18_4.htm`, and
  `wrkc20_4.htm`, read from the owner's read-only extraction: mapped client
  resources and logon ownership; separate FTP control/data sessions,
  authentication, ASCII/binary transfers and Telnet sessions. The default
  Windows 98 Telnet VT100 UI remains a gap in the new NVT line client.
- [RFC 959](https://www.rfc-editor.org/rfc/rfc959),
  [RFC 2428](https://www.rfc-editor.org/rfc/rfc2428),
  [RFC 854](https://www.rfc-editor.org/rfc/rfc854),
  [RFC 1143](https://www.rfc-editor.org/rfc/rfc1143): FTP multiline replies,
  preliminary/final replies, TYPE and passive data channels; Telnet byte
  escaping, NVT and option state. The Telnet client only accepts peer-initiated
  negotiations (no pending local transitions), suppresses duplicate accepted
  offers, bounds subnegotiation and advertises DUMB.

Repository comparison and decisions:

1. The MPR replacement previously removed required exports. Both A/W variants
   now have implementations and a PE dependency test reads every available
   shipped upper DLL's static and delayed imports. Restore uses the shared
   router and the existing masked-password dialog. The remembered account is
   pre-filled; drive/share/reconnect controls are fixed during credential
   restoration. The actual USER/GDI restore fixture passes, and its reviewed
   frame hash is 324101d142628c3ebd1c98aef56ebe921d798b745a8a4250a32b284f4a7a3b89.
   Passwords are erased.
2. Win32 locks previously used the local identity table, including false
   conflicts between distinct remote files. Native descriptions now call
   `np_lock_ex` through their retained token outside the VFS lock. SMB receives
   shared/exclusive mode. Local FAT locking retains its existing path.
3. Native directory descriptions previously had no provider token. They now
   retain a connection and a captured relative path without requiring a legacy
   server to support NT directory opens. Listing validates and uses that exact
   token under the router lock. Nonforced disconnect is busy; forced removal,
   logoff and transport death retire tokens. Close frees the captured path.
   The defect-class audit also found legacy/Win32/DOS search cursors resolving
   paths again. Their copied records now carry an expiring connection epoch;
   next never reconnects or switches to a replacement connection. DOS search
   records have no close API and therefore retain no allocation or connection.
   Native Files listings already use the descriptor path; MPR enumerations are
   immutable snapshots. Canonical DOS file SFTs already retain provider tokens.
4. Win32 drive discovery now includes the caller's session mappings. The
   adapter copies a DRIVE_REMOTE record even when volume-space information is
   unavailable. GetDriveType/GetLogicalDrives use this record; free-space and
   volume-information calls fail explicitly. No invented capacity is returned.
5. `FTP host [port]` now runs a native Terminal client: login with masked
   password, ASCII/binary, pwd/cd/dir/ls/get/put/delete/mkdir/rmdir/rename/quit,
   multiline replies, short I/O, EPSV with PASV fallback, bounded deadlines,
   cancellation and exclusive local download creation. Data connections use the
   control peer's address, preventing PASV address redirection. An uncertain
   transfer retires the session, never replays STOR, and removes an incomplete
   local download. Commands support Terminal redirected input/scripts.
   `TELNET host [port]` implements NVT line sessions, IAC escaping, bounded
   subnegotiation and peer-driven echo/terminal-type negotiation. It explicitly
   advertises DUMB and is not a VT100 emulator. Terminal masks foreground
   secrets, suppresses their submitted echo, protects clipboard edits through
   the existing secret-edit policy, and clears input buffers.

The new failing-before evidence, exact commands/results, i686 checks and
remaining scope are in `build/codex/fx-bc-nw1-report.md`. Host fixtures establish
these paths only. Independent Windows 98/Samba peers, complete network client
rows and lead-owned guest qualification remain required.

## Review 1435: research and implementation decisions

The complete `fx-bc-nw1-review-1435.md` was read. Its client-completeness
finding is an implementation requirement, without a scope exclusion.

- [lwIP 2.2.1 api_msg.c](https://github.com/lwip-tcpip/lwip/blob/STABLE-2_2_1_RELEASE/src/api/api_msg.c)
  keeps the nonblocking-connect flag set until completion. A successful
  request-deadline check cannot replace the pending-connect result. Test the
  complete production transport with delayed completion on both ports, failed
  and timed-out 445 fallback, ownership, and cancellation. Cancellation and
  caller deadlines must not start another transport.
- Microsoft [FindFirstFileA](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-findfirstfilea)
  accepts directory paths and wildcards. The legacy frontend already expands
  current-drive/current-directory paths in `vn_path`; acquire its epoch using
  that same expansion. Keep the selected mapped letter, including for two
  maps of the same share, and retain invalidation after remap/logoff.
- [RFC 1939](https://www.rfc-editor.org/rfc/rfc1939),
  [RFC 5321](https://www.rfc-editor.org/rfc/rfc5321),
  [RFC 977](https://www.rfc-editor.org/rfc/rfc977) and
  [RFC 3977](https://www.rfc-editor.org/rfc/rfc3977) define POP3 retrieval,
  SMTP delivery and NNTP reading/posting. Add native foreground command
  clients using the existing nonblocking transport and masked-secret input.
  Receive/save full messages without automatic deletion; preserve dot
  transparency and CRLF, never overwrite a local file, and remove incomplete
  downloads. Validate commands, replies and transaction bounds; a failed or
  uncertain send is never replayed. These command clients do not constitute
  the entire Outlook Express/address-book row.
- Read the owner's Resource Kit chapter 19, especially `wrkc19_7.htm`
  (PPP LCP/authentication/NCP and logging) and `wrkc19_9.htm` (dial-up/VPN
  default routes), plus chapter 20's TCP/IP utility description. Upstream
  [lwIP PPP documentation](https://raw.githubusercontent.com/lwip-tcpip/lwip/STABLE-2_2_1_RELEASE/doc/ppp.txt),
  [RFC 1661](https://www.rfc-editor.org/rfc/rfc1661),
  [RFC 1662](https://www.rfc-editor.org/rfc/rfc1662),
  [RFC 1332](https://www.rfc-editor.org/rfc/rfc1332),
  [RFC 2433](https://www.rfc-editor.org/rfc/rfc2433),
  [RFC 2637](https://www.rfc-editor.org/rfc/rfc2637) and
  [RFC 3078](https://www.rfc-editor.org/rfc/rfc3078) distinguish serial PPP,
  IPCP, authentication, PPTP control/GRE and MPPE. The current kernel recipe
  excludes lwIP's PPP sources and enables no PPP provider. Merely adding a
  modem command or an L2TP client cannot satisfy Windows 98's PPTP requirement.

### Review 1435 implementation and evidence

Findings 1 and 3 are fixed. Complete-production transport tests reproduce the
starting delayed-connect failure and now cover immediate/delayed completion,
445 refusal/timeout followed by 139, failed/expired attempts, allocation error,
cancellation and cleanup. The audit found a second fallback-after-interruption
defect in Files' private transport; its new regression failed before that fix.
The POSIX transports' SO_ERROR completion path also has delayed-peer coverage.
The kernel converts VFS cancellation/deadlines to socket errno values so the
provider immediately retires interrupted or timed-out wire contexts.

Legacy searches now acquire the epoch from the expanded parent. Eleven path
cases exercise current-drive/root-relative/drive-relative/per-drive-cwd,
parent/subdirectory, UNC and native mount forms, followed by a remap invalidation
check. Existing native/Win32/DOS locks, directory-token, drive discovery and
search-epoch regressions remain in the 22 successful separate ASan/UBSan binary
replays. Their exact commands and the failing-before logs are in the report.

Finding 2 is still open. Native Terminal POP3/SMTP/NEWS command clients now
provide mailbox list/retrieval/UIDL/TOP/explicit deletion/reset, SMTP envelope
and seven-bit message submission, and NNTP group/list/article/head/body,
AUTHINFO and posting. The shared engine preserves CRLF/dot transparency,
refuses overwrites, handles one-byte local writes and disk-full failures,
removes partial downloads and never resends an uncertain submission. Auth
input uses the existing real-toolkit secret policy. Protocol and actual
Terminal dispatch regressions failed on the starting code. TLS/SMTP auth,
IMAP, MIME composition/rendering and the complete graphical mail/address-book
row remain missing, as do modem/PPP, Direct Cable, PPTP and other client rows.
No completion or scope-exclusion claim is made.

Current i686 compilation passes for ten native and seventeen kernel units;
the final mail refinement also passes a focused i686 compile. The unchanged
ABI oracle passes 3720 checks and its i386 compilation; API generation and its
check pass. The actual i386 runtime probe remains SIGSYS (-31). Repository
leak-enabled suites still fail only at LeakSanitizer's ptrace restriction;
the explicitly accepted separate detect_leaks=0 replays are ASan/UBSan evidence,
without a leak-check claim. Real-toolkit Terminal and USER/MPR/facade checks
pass with their existing policies. All seven network frames match their pins;
the generated Map and masked Terminal password frames were visually reviewed.

The current report is `build/codex/fx-bc-nw1-report.md`; the complete previous
report was preserved as `build/codex/fx-bc-nw1-report-through-1220.md`.
The incomplete client mandate still blocks merge; there is no pending scope
decision. Guest/image/hardware work remains with the lead.
