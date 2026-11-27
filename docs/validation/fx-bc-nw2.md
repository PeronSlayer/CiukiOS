# fx-bc nw2: peer sharing and browsing

## P2 fix round: review 1434 source decisions (2026-11-06)

Read the complete review `fx-bc-nw2-review-1434.md`, directive and launch rules;
checked `date` before recording this section. Re-read Resource Kit
`wrkc18_4.htm`, Peer Resource Sharing, lines 13–63 and 178–196, in the owner's
read-only extraction. The existing share-level security decision is unchanged.

- [MS-FSA pathname traversal](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-fsa/8ada5fbe-db4e-49fd-aef6-20d54b748e40),
  phase 6, requires rejection when an intermediate directory link is deleted.
  The existing exact-target create check misses ancestors. Decision: check
  canonical ancestor components across live handles in all connected peers,
  before path-based namespace effects, including NT relative opens, legacy
  opens, mkdir/rename, TRANS2 path metadata and directory enumeration. Keep
  exact-target standard-information queries available to report pending state;
  include the final component when opening or enumerating a directory.
- [MS-FSCC FileBasicInformation](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-fscc/16023025-8a78-492f-8b96-c873b042ac50)
  scopes the -1 timestamp sentinel to subsequent operations on that handle.
  The old suppression-time snapshot incorrectly overwrites later updates by
  other opens. Decision: unchanged EOF performs no metadata work. Real IO
  preserves only affected suppressed fields from immediately before the
  operation; reads preserve access time, writes/truncates modification time.
  Close/teardown must not replay a stale snapshot. Requests remain serialized
  by the daemon; this is not a new filesystem synchronization contract.

Before production edits, all 25 new independent wire-level cases failed at
the pending-status or latest-timestamp assertion against the current code.
The final audit expands this to 36 cases, all independently failing at those
assertions on the saved actual pre-fix server/header and passing on the fix.
It covers missing deep components, overlapping exports, different trees and
peers, parent-relative NT names, legacy open/create/new, mkdir/rename/delete,
Core and TRANS2 path metadata, directory checks/enumeration, component-boundary
siblings and cancellation. Timestamp cases cover unchanged/changed EOF,
Core/AndX reads/writes, independent access/modification suppression and
explicit/tree/session close after another handle's timestamp update.

Checked native `vfs_close`, `vfs_commit`, `release_description` and
`finish_shrink_locked` in `src/kernel/fs/vfs.c`: they have no saved timestamp
replay. FAT writes and size changes update modification time during the IO;
the server now restores the immediate pre-operation value only when required.
Creation time is unaffected by these existing-file IO operations. Native FAT
still has no separate NT change-time field. This round changes no VFS code.

All seven lane tests pass (80 independent review cases plus server/parser,
browse/transport and seven real-toolkit frame pins); the frames were visually
reviewed. The pinned i686 check compiles 21 TUs and links ELF32/i386; `nm`
finds no duplicate strong external definitions. The ABI gate passes 3,676
checks with its standard fixed-width fallback for the unavailable -m32 probe.
ASan/UBSan use the user's accepted `detect_leaks=0`; leak freedom remains
unverified. No public SDK/ABI changes; no API reference regeneration required.
Exact commands, baseline hashes and remaining integration gates are recorded
in `build/codex/fx-bc-nw2-report.md`. NW-12 remains partial.

## Fix round 3: review 1219 source decisions (2026-11-06)

Read the complete review `fx-bc-nw2-review-1219.md` and rechecked the primary
sources before editing production code. This section supersedes the earlier
claims of complete printer authorization, relative-name and deletion handling.

- [MS-CIFS NT create processing](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cifs/d11800d0-0b44-4966-b951-b103bc252ba0):
  validate the complete nonzero RootDirectoryFID in the current connection and
  tree, require a live disk directory, and resolve inside it before create,
  authorization or truncation. Retain the confined resolver's component and
  protected-path checks; never fall back to the share root on failure.
- [MS-CIFS desired access](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cifs/f2a0f032-7545-41c9-9ceb-aab39852c11a):
  printer NT creates and legacy opens must retain normalized granted rights
  independently from printer selection. Apply the disk privilege/unknown-bit
  checks before spool creation; every print write still requires write/append
  access. MAXIMUM_ALLOWED resolves to the tree's available rights.
- [MS-FSA disposition](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-fsa/386d9ec5-e0f6-4853-b175-c05be01419e0)
  and [standard query](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-fsa/500cb1cb-b980-4a26-b517-459eed2ddc8e):
  disposition is shared by all existing opens of the same canonical link.
  Successful cancellation clears it everywhere, including other connections;
  both FID and path queries report the common state.
  [MS-FSA close](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-fsa/d142c93a-72bc-4b05-9d96-8e00371c3308)
  separately applies the per-open FILE_DELETE_ON_CLOSE option at close. Do not
  confuse that option with an immediate pending disposition.
- [MS-CIFS WRITE_PRINT_FILE](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cifs/1f2768bc-c966-4ca9-b43f-857efa3b725a):
  reject ordinary disk FIDs before any seek or write. The paired close already
  enforces spool identity. Validate the declared print data length as well.
- [MS-CIFS WRITE_ANDX](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cifs/936a4678-5700-4161-acde-02e379669cf4):
  a valid authorized zero-byte request succeeds without data or timestamp
  effects. Skip IO/lock checks only for this command's no-op, keeping Core
  WRITE's distinct zero-byte truncate semantics. Similarly, unchanged-size
  TRANS2 EOF changes no range and must not fail a lock or change mtime.

The final same-class audit also checks nonzero high FID bits, foreign trees
and connections, pending root directories, legacy printer opens, unknown
printer rights, append-only spool IO, read-only close, and cancellation after
state has passed through a closing handle. Printer append-only AndX writes
must resolve EOF; a printer open without write/append rights closes without
publishing a job. TRANS2 disk setters reject print handles independently of
their granted rights. Both behaviors follow the same resource/access rules
above. Positive print submissions retain the configured printer (index 5 in
the fixture) for specific, generic and maximum access grants. No SDK change.

All 24 final round-3 defect cases independently abort at the intended assertion
against the preserved actual pre-round server and private header; they pass
with ASan/UBSan on the fixes using the owner's accepted `detect_leaks=0`.
The 20 earlier review/audit cases remain in the production test runner.

Resource Kit `wrkc18_4.htm` (read-only owner extraction, Peer Resource Sharing,
lines 13–63 and 178–196) confirms that printer and disk access belongs to the
shared resource's read/full/password policy. The lead's explicit beta choice
of share-level security is retained; no domain/privilege grant is inferred.

Regression and final verification details are in
`build/codex/fx-bc-nw2-report.md`. NW-12 remains partial pending integration.

## Fix round 2: source decisions (2026-11-06)

`date` was checked before recording this round. The complete lead review
`/home/peronslayer/Desktop/CiukiOS/build/lead-scratch/fx-bc-nw2-review-0438.md`
is the input. These decisions supersede the earlier audit's conclusion about
destructive opens and lock completeness. All four new independent wire-level
regressions failed against the preserved pre-edit uncommitted implementation.

- [Microsoft create special cases](https://learn.microsoft.com/en-us/windows-hardware/drivers/ifs/checking-for-other-special-cases--on-irp-mj-create)
  requires disposition-implied rights even when absent from DesiredAccess.
  [NtCreateFile](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntifs/nf-ntifs-ntcreatefile)
  distinguishes supersede's DELETE/FILE_SHARE_DELETE from overwrite's
  FILE_WRITE_DATA/FILE_SHARE_WRITE. Decision: expand generic rights and add
  implicit DELETE (supersede) or WRITE_DATA (overwrite/overwrite-if), plus
  WRITE_EA/WRITE_ATTRIBUTES, before share authorization and both directions
  of sharing checks. Retain the effective access on the handle. Backend
  truncation also needs a writable descriptor even for supersede.
- [MS-FSA range-conflict algorithm](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-fsa/124bb289-eeef-4653-b9c6-4fb93dd07a21)
  uses inclusive last-byte comparisons for zero-length ranges and exempts
  only {0,0}. Shared locks block writes even through their own open; owned
  exclusive locks permit IO. Decision: apply this overlap calculation to
  lock acquisition and every IO/EOF conflict check; do not skip an owner's
  shared lock for writes. Keep the MS-CIFS FID-based IO ownership model;
  unlocks still require the acquiring PID.
- [MS-CIFS desired access](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cifs/f2a0f032-7545-41c9-9ceb-aab39852c11a)
  defines generic rights as combinations of specific rights. Decision:
  normalize access once at open, rather than maintaining divergent generic
  masks in handlers; GENERIC_ALL consequently authorizes basic metadata.
  [NT create processing](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cifs/d11800d0-0b44-4966-b951-b103bc252ba0)
  requires both granted access and compatible share modes before effects.

Additional authorization-audit decisions, researched before their edits:

- [MS-CIFS DELETE processing](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cifs/fbac1bf1-8df6-4cde-86b7-d345c9833a2d)
  prohibits deleting read-only files. Check native attributes before unlink.
  [MS-FSA access to existing files](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-fsa/82b364ce-6d7b-422f-8d88-4db32eea809a)
  rejects read-only delete-on-close, and limits MAXIMUM_ALLOWED to available
  rights. Honor those rules within the existing share-level/native-VFS model.
- [MS-FSA sharing checks](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-fsa/8c0e3f4f-0729-49f4-a14d-7f7add593819)
  compares data/execute/delete opens in both directions; metadata-only opens
  do not establish deny modes. Apply that exemption on both sides. Expand
  GENERIC_EXECUTE before checking read sharing.
- MS-CIFS desired access (linked above) requires privilege failure for
  ACCESS_SYSTEM_SECURITY. This peer does not acquire that privilege; fail
  closed. Reject unknown access bits, and treat WRITE_DAC/WRITE_OWNER and
  directory DELETE_CHILD as write rights at the share boundary.
- [MS-CIFS legacy-open mapping, Appendix A, notes 245 and 297](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cifs/4c731754-5e50-4a5a-ba80-85a9a09ead3d)
  defines the access and sharing subfields, including execute access and
  compatibility mode. Reject invalid subfields in Core/OpenAndX consistently;
  preserve the explicit deny modes and use the documented suffix mapping
  for compatibility opens. Unsupported legacy 0xFF reopen is rejected rather
  than silently using a different sharing mode.
- The final namespace audit reproduced deletion of an empty export root by
  Core RMDIR and found that raw configured-path comparisons in the existing
  NT deletion guards do not cover repeated/trailing slash aliases. The
  [MS-CIFS root-relative namespace](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cifs/d11800d0-0b44-4966-b951-b103bc252ba0)
  bounds paths to their tree. Policy inference consistent with those existing
  guards: exporting a directory grants no mutation authority over its parent
  entry outside that namespace. Canonicalize the configured root through the
  existing resolver and protect it in Core namespace deletion, NT
  delete-on-close and TRANS2 disposition. Resolver failure denies deletion.

The Resource Kit share-level security decision remains unchanged. Round-2
implementation, command-by-command audit and exact verification are recorded
in `build/codex/fx-bc-nw2-report.md`; earlier gate claims below are historical.

All four review findings and seven additional audit defects are implemented.
The final eleven regressions also independently abort at their intended assertions
when linked to the preserved actual pre-round source (not reconstructed HEAD).
The 20 current review/audit subprocesses complete their functional assertions,
including an ownership check across all 35 primary commands and wrong-tree
FID checks; both secondary fragment handlers were audited separately. The full
lane completes protocol/parser/transport/browse/spool assertions and seven
unchanged real-toolkit frame pins, but exits 1 at all 24 LSan process exits.
Desktop/Properties/Network and pinned i686 compilation/link pass. Printing,
OWNER (1,080,816 checks, zero live allocations) and ABI (3,676 comparisons)
complete functional assertions and then fail in LSan under the same ptrace
restriction. No sanitizer environment was weakened. These remain failed host
gates, and NW-12 remains partial pending integration and qualification.

No public ABI/SDK header or runtime record layout changed. The current report
contains exact commands/results, primary links, the complete handler audit,
conservative namespace/legacy conformance limits, and lead-owned guest checks.

## Previous review fix round: historical source decisions (2026-11-06)

Checked `date` before recording this round. The review is
`build/lead-scratch/fx-bc-nw2-review-0351.md` in the lead worktree.
The latest fix-round report supersedes earlier verification claims below.
This round retains repository leak-detection settings without invocation overrides.

- [MS-CIFS 3.3.5.7, CLOSE processing](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cifs/99b767e2-8f0e-438b-ace5-4323940f2dc8)
  conditions the optional modification-time update on write/append access.
  Close must still release the handle and its locks. Decision: ignore the
  supplied timestamp unless both tree and handle authorize data writes or
  appends; metadata-only access does not qualify. Preserve 0/FFFFFFFF and
  existing suppression semantics.
- [RFC 1002 4.2.12–13](https://www.rfc-editor.org/rfc/rfc1002.html#section-4.2.12)
  defines matching name queries/responses. The daemon's fixed source-port
  gate is a transport restriction absent from the query parser, and excludes
  CiukiOS's ephemeral-port resolver. Decision: accept queries on UDP/137
  regardless of source port and send each answer to the sender endpoint;
  retain the UDP/137 source requirement for registration replies.
- [RFC 1002 4.2.16](https://www.rfc-editor.org/rfc/rfc1002.html#section-4.2.16)
  gives WACK a two-byte RDATA and a TTL measured in seconds. Decision:
  validate the WACK length independently of six-byte NB address records,
  then use its TTL for the wait deadline while retaining transaction/name/
  server matching and the existing bounded wait policy.
- [MS-RAP NetServerInfo1](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-rap/c5494551-691b-4b94-9217-bf127b2991d6)
  defines a converter-relative 16-bit comment pointer; the high word is
  arbitrary and ignored. Decision: use the low word for both complete-list
  validation and copying for server and workgroup lists.
- [MS-CIFS create access flags](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cifs/f2a0f032-7545-41c9-9ceb-aab39852c11a)
  distinguish data-write, append-only and metadata-write rights. The audit
  found that Core WRITE allowed append-only handles to overwrite existing
  bytes; its AndX counterpart already redirected these writes to EOF.
  Decision: apply append-only enforcement to both commands and deny Core
  zero-length truncation without data-write access. Also require data-write
  access for explicit TRANS2 EOF changes, following
  [MS-FSA FileEndOfFileInformation](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-fsa/5555bcb6-bc29-4f8a-900c-e469b792faab).
  The audit covers Core/AndX IO, path/handle metadata, deletion, directories,
  print submission/administration, transaction reassembly and cleanup.

Resource Kit `wrkc18_4.htm` (Implementing Security), `wrkc18_2.htm`
(System Logon/password lists), and `wrkc15_3.htm` (WINS Technical Notes)
were re-read from the read-only extraction. They retain the existing
share-level read/full password model and B/H-node client registration;
none of these fixes introduces domain authentication or a WINS server.

### Fix-round implementation and authorization audit

All four review findings are fixed, with independent `nbns`, `close`, `wack`
and `rap-comment` subprocess regressions in `netshare_review_test.c`. Each
asserted against the unchanged pre-fix source before production edits. The
same probe also reproduced the Core WRITE append overwrite, Core zero-length
truncate and TRANS2 EOF authorization defects; these three cases are fixed.

The expanded audit checks both read-password/read-only trees and read-only
handles on full-access trees. Core and AndX writes, handle timestamps,
TRANS2 basic/EOF/disposition, path metadata, directory creation/removal,
rename/delete and both create families deny unauthorized mutations. The
existing print fixture now checks every RAP job cancel/pause/resume/title
and queue pause/resume/purge denial through IPC$ after printer write
authorization is removed. Append-only Core writes check locks at EOF before
appending. No additional missing-authorization path was found in the other
implemented commands. Deferred deletion and timestamp restoration derive
their authority from the earlier authorized SET operation; teardown does
not create a new permission grant.

The final lane command, `nice -n 19 python3 -B tests/host/net/test_netshare.py`,
reaches all functional PASS markers and seven unchanged real-toolkit frame
pins, but **exits 1**: all 12 sanitizer processes fail at LeakSanitizer exit
because this sandbox cannot perform its ptrace check. The i686 compile/link,
desktop, Files Properties and Network regressions pass. The ABI oracle reaches
3,676 successful comparisons, and OWNER reaches 1,080,816 checks with zero
live allocations; both processes then fail in LeakSanitizer, as do the
printing suites. No leak settings were overridden or weakened. These are
not green sanitizer gates. Exact commands, results, source links and lead
checks are in `build/codex/fx-bc-nw2-report.md`.

**The fix-round sections above are current. Round 2 and round 1 below are
historical; their leak overrides and green-gate claims do not apply to this
round. NW-12 remains partial pending sanitizer completion and integration.**

Research date: 2026-11-05 (local `date` checked before recording).

The lane owns the SMB server, NetBIOS browsing and Sharing UI of NW-12,
and the server/name-registration portion of NW-13. NW-1 through NW-11
retain their existing evidence and limitations; the SMB client is lane nw1.

## Sources and implementation decisions

- Windows 98 Resource Kit, chapter 18, **Peer Resource Sharing**,
  `wrkc18_4.htm`, read from the owner's read-only extraction at
  `/home/peronslayer/Desktop/CiukiOS/build/rskt/`. Sections *Implementing
  Security*, *Using File and Printer Sharing for Microsoft Networks* and
  *Sharing Resources* specify a protected-mode SMB peer server, share-level
  passwords, read/full access, hidden `$` shares, and optional browse-master
  participation. User-level security delegates validation to a domain
  controller; a local account database is not an equivalent substitute.
- Resource Kit chapter 18, **Logging on to Windows 98**, `wrkc18_2.htm`,
  and chapter 15, **Microsoft TCP/IP Protocol**, `wrkc15_3.htm`: workgroup
  identification and TCP/IP configuration are separate from peer sharing.
- [Microsoft MS-CIFS](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cifs/d416ff7c-c536-406e-a951-4f04b2fd1d2b):
  SMB1 NT LM 0.12 negotiation, share-level encrypted challenge/response,
  sessions, trees, file handles, transaction requests and explicit errors.
  Capabilities must describe the implemented operations; no signing,
  extended security, oplocks or large-file support is advertised.
- [MS-NLMP, NTLM v1 algorithm definitions](https://winprotocoldocs-bhdugrdyduf5h2e4.b02.azurefd.net/MS-NLMP/%5BMS-NLMP%5D-151016.pdf),
  section 3.3.1: LMOWFv1 and DESL define the share-password hash and the
  24-byte challenge response. The existing BearSSL constant-time DES code
  supplies DES. Independent hash and response vectors are in the host test.
- [NT create processing](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cifs/d11800d0-0b44-4966-b951-b103bc252ba0)
  and [request fields](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cifs/f2a0f032-7545-41c9-9ceb-aab39852c11a):
  access/share modes and create disposition are checked before changing a
  file; handles belong to their connection, UID and tree.
- [Set basic information](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cifs/021549da-ef78-4282-ae93-7ae93acaba97)
  and [attribute-setting operations](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cifs/c43492ca-1d6b-4bb9-8a2c-982b9c547815):
  zero FILETIME values leave fields unchanged. Native FAT timestamps and
  attributes use the existing `ciuki_file_info_get/set` service. No extra
  SDK call or independent remote metadata database is introduced.
- [Find First](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cifs/a782468b-56f1-4066-bb6e-e2630f0e8695)
  and [RAP NetShareEnum](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-rap/9aa8f5a9-8c9f-42bc-9254-b8168a38e2f0):
  enumerate long names and published shares through SMB transactions.
- [Print spool open](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cifs/4cce0e9f-ab27-40f7-97cc-6f12b4a9afef):
  closing a completed remote spool file submits it to the existing native
  print queue; a dropped connection cancels the incomplete spool.
- [RFC 1002](https://www.rfc-editor.org/rfc/rfc1002.html), sections 4.1,
  4.2, 4.3 and 4.4: first-level name encoding, UDP 137 registration/query,
  TCP 139 session requests and UDP 138 browser datagrams. Direct-hosted
  SMB also uses TCP 445. Never assume TCP receive boundaries are records.
- [Microsoft MS-BRWS](https://winprotocoldoc.z19.web.core.windows.net/MS-BRWS/%5BMS-BRWS%5D.pdf),
  sections 2.2.1 and 3.2: host announcements have a declared periodicity;
  cached servers expire after three periods. Browser presence is separate
  from name lookup and file access.
- [Election frame](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-brws/6c68cb9e-edfc-4984-81a8-58304a0b1c1d),
  [election processing](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-brws/55725396-5304-455c-af5b-3224e238b2e0)
  and [local master announcements](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-brws/bad3829d-a8e9-4a85-aa21-81d50867a77f):
  compare unsigned criteria, uptime and then the case-insensitive computer
  name. A losing master releases workgroup `<1D>`. Use workstation criteria,
  without claiming domain-controller or domain-master roles. MS-BRWS 2.2.4–5
  defines a one-byte backup count and a four-byte echoed token; the older
  Internet draft has different field widths and is not the wire oracle.

Repository checks found no existing SMB server or browsing implementation.
`sdk/libciuki/names.c` already provides resolver-side NBNS;
`apps/libprint/print.h` provides streamed raw spool submission. The new
service uses those existing process/socket/filesystem facilities, without
extending the public ABI or acquiring SYSTEM credentials. Sharing starts
disabled. Configuration and filesystem permissions remain enforced by the
kernel. Read-only access is also enforced independently by the protocol
dispatcher. Configuration reload revokes existing sessions.

Implementation and verification evidence is recorded in
`build/codex/fx-bc-nw2-report.md`. Remaining protocol and integration limits
are listed explicitly there; host fixtures alone do not qualify an original
Windows 98 client or Samba interoperability.

## Implemented paths

`/Programs/netshare --serve` is a desktop session child, omitted in Safe
Mode and test boots. It polls up to four clients using bounded 16 KiB
records, 32 handles and eight trees/searches per connection. TCP receive
boundaries are independent of record boundaries; pending output is retained
until sent. Slow clients time out. Configuration changes and address changes
revoke sessions. File and printer exports start disabled; workgroup browsing
starts enabled. Browse-only service can expose IPC enumeration without
exporting disks or printers.

The private version-1 configuration at `/system/settings/sharing.cfg`
holds computer/workgroup identification and 16 explicit shares. Saves use a
directory lock, a generation comparison, a synced sibling file and rename.
The existing filesystem policy permits machine-setting writes only to
authorized administrators. The daemon runs with its session's credentials;
it does not bypass the VFS, become SYSTEM or impersonate a remote account.

SMB1 NT LM 0.12 implements session setup, tree connect/disconnect,
NT/Open-AndX file creation, read/write/flush/close, directory create/delete,
rename/delete, find-first/find-next/search-close, filesystem information,
basic file metadata and end-of-file updates. Share passwords use encrypted
LM responses and the read-only/full/depends-on-password access modes.
Cross-connection deny modes are checked before file opens; namespace changes
refuse open files. Paths reject traversal, streams and host symlinks. Printer
trees cannot enter disk path operations. Unsupported operations return errors.
The advertised capabilities omit signing, extended security, raw IO, large
IO, large files and oplocks.

`IPC$` RAP supports NetShareEnum levels 0/1 and NetServerEnum2 levels 0/1.
Hidden `$` shares are omitted. SMB print-open/write/close publishes a raw job
through `cp_submit_file`; disconnect cancels incomplete jobs. Native metadata
uses the existing file-info service. Host metadata fixtures use POSIX timestamps
and mode bits and explicitly refuse unsupported FAT creation/H/S writes.

NBNS answers names and node status; name registration uses B-node broadcast.
Browser mailslots validate envelope lengths, source IP, destination workgroup,
offsets and bounded names. Hosts expire after three advertised periods.
Election comparison, four rounds, stronger-master demotion, workgroup `<1D>`
ownership/release, local-master announcements and backup-list token replies
are implemented. The local browse cache is `/system/settings/browse.cache`.

The real toolkit provides Identification and Services, the share list,
folder/printer Sharing editor and Network Neighborhood. Password inputs draw
stars and do not use clipboard-capable edit fields. Files folder/drive
Properties has a Sharing page; Control Panel's Network page opens the same
editor. The desktop's Network Neighborhood icon opens the browser. Desktop
launch authorization admits only those entry points and a bounded computer
UNC request from the browser to Files.

No public ABI/SDK header changed. Private persisted records have explicit
size/offset assertions; runtime structs containing pointers are not serialized.
Existing BearSSL sources and notices remain intact and the image recipe
installs its license/source notice for the new consumer.

## Host evidence and review

- `nice -n 19 python3 -B tests/host/net/test_netshare.py`: protocol,
  authentication, confinement, metadata, raw spool, malformed input,
  stream fragmentation/coalescing, election and real toolkit assertions
  complete, including all six reviewed frame SHA-256 pins. **The suite is
  not green:** LeakSanitizer fails during all three process exits in this
  restricted ptrace sandbox. Leak detection was not disabled.
- `nice -n 19 python3 -B tests/host/net/netshare_target.py --toolkit
  /home/peronslayer/Desktop/CiukiOS/build/apps/desktop/libdeskui.a`: all
  16 changed native translation units compile under the pinned SDK, including
  stack-frame checks; the static ELF32/i386 application links. The toolkit
  archive is an existing read-only integration artifact, not a new image build.
- `nice -n 19 python3 -B tests/host/desktop/test_desktop.py
  DesktopTests.test_native_production_model`: green, including launch
  authorization and refusal regressions.
- `CIUKI_FONT_REVIEW=build/host/netshare/files-frames nice -n 19 python3 -B
  tests/host/desktop/test_deskui.py DeskuiTests.test_files_properties`: green;
  original frames unchanged, new Sharing frame reviewed and pinned.
- `nice -n 19 python3 -B tests/host/test_devices.py
  DeviceTests.test_network_settings DeviceTests.test_network_worker`: green;
  nine existing applet frames unchanged. Existing desktop/device scripts
  retain their original sanitizer environment.

Reviewed six new 640×500 toolkit frames and the 760×520 Files Sharing sheet:
English labels, readable descriptions, masked password fields, disabled
irrelevant resource controls, unclipped buttons and stable retained/full
redraw comparisons. Pins: `tests/host/net/netshare-frames.json` and
`G6_FRAMES` in the existing Properties runner.

## Qualification and unfinished coverage

NW-12 remains **partial**, not complete-beta evidence. The new sanitizer gate
needs a host where LeakSanitizer can finish. Socket-pair tests use POSIX
`write` for the connected transmit fixture because this sandbox denies
`sendto`, including AF_UNIX; receive/framing and partial-output state are
production code. Loopback bind is also denied, so installed `smbclient`
could not exercise a live server here.

The following require further implementation/integration: domain/DC
pass-through user-level security; WINS; domain-wide/backup-browser list
replication; broad RAP printer administration/driver installation and spoolss;
byte-range locks, delete-on-close, fragmented transactions, broader legacy
SMB dialect/command coverage and full time-update suppression semantics.
The service currently selects the first configured IPv4 interface. Generic
NetBIOS game APIs are separate from its SMB session transport. A crash can
leave the configuration's directory lock requiring recovery. Local LM hashes
use the existing administrator-writable machine settings policy; a stronger
secrets-store/broker policy requires a lead-owned interface decision.

The browser opens Files with one `\\\\COMPUTER` argument; integrating nw1's UNC
provider and mapped drives is still necessary. The complete network inventory
is not closed by this lane's server implementation.

The lead must run the canonical build and image checks, then one allowed
network QEMU at a time: original Windows 98 and Samba NT1 discovery/connect;
read/full/password/hidden shares; copy/rename/delete and timestamps; denied
printer-tree filesystem requests; competing master and duplicate name;
fragmented/slow clients; link/address loss and recovery; remote print close,
paused/offline spool, and disconnect cancellation. Also verify logoff/shutdown
reclaims the daemon and native handles, Safe Mode omits it, and the merged
nw1 browser/UNC flow works. Record the actual image SHA-256 and run the
required acceptance gate before a hardware image. No QEMU, image build,
systemd scope, commit, merge or development-diary edit was performed here.

## Round 2 decisions (2026-11-06)

The lead explicitly selects Windows 98 **share-level** security for the beta:
per-share read-only/full passwords, with no domain pass-through authentication.
Resource Kit `wrkc18_4.htm` distinguishes those models; `wrkc18_2.htm` describes
the per-user password list. Hashes will live in the signed-in user's protected
profile Settings/Security password list, under the existing user-security
profile ownership policy, rather than the publicly readable machine settings.
The machine record binds the password-list owner and generation; unavailable,
wrong-owner or corrupt secrets fail closed. No domain controller is emulated.

Additional primary-source decisions, checked before implementation:

- [MS-CIFS locking processing](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cifs/709a30ab-b9f5-4745-bd8e-86f7212d4bc4):
  validate every unlock and lock before publishing the whole range set. Locks
  belong to the connection/FID/PID and are released on close. Shared locks
  exclude writes; exclusive locks exclude other opens' reads and writes.
- [MS-CIFS transaction secondary](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cifs/da6bf4b0-3a71-4f1f-9c04-8426cf82b892):
  reassemble bounded parameter/data fragments, matching PID/MID/TID/UID;
  reject overlaps or changed totals and defer side effects until complete.
- [MS-CIFS basic information](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cifs/021549da-ef78-4282-ae93-7ae93acaba97):
  zero leaves a field unchanged, -1 suppresses subsequent automatic changes
  for that handle; explicit positive timestamps update it.
- [MS-CIFS setting attributes](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cifs/c43492ca-1d6b-4bb9-8a2c-982b9c547815):
  disposition marks a file for deletion on final close, independently of
  truncate/allocation size. Reject deletion without DELETE permission.
- [RFC 1002](https://www.rfc-editor.org/rfc/rfc1002.html) and Resource Kit
  `wrkc15_3.htm` WINS Technical Notes: Windows 98 is a WINS **client**, using
  H-node unicast-first with broadcast fallback, rather than a WINS database
  server. Registration refresh/release and multiple name servers are required.
- [MS-RAP](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-rap/fb485b22-116d-4b1c-9e94-471c53f907e6):
  Windows 98 queue discovery/control uses RAP print operations. Reuse the
  native spooler and its queue controls; driver binaries must remain installed
  on the client, not fabricated or redistributed by the server.

The user explicitly authorizes `ASAN_OPTIONS=detect_leaks=0` for this ptrace
sandbox's sanitizer executions. Repository scripts will retain their existing
settings; this is an invocation override, not a repository-wide waiver.

### Round 2 source comparison and final implementation

- The Resource Kit's `wrkc18_4.htm`, Tables 18.5/18.6, distinguishes browse
  master participation from optional old LAN Manager announcements. The
  peer retains workstation election criteria, registers local-master `<1D>`
  by broadcast only, demotes after a conflicting registration, and supports
  backup promotion, server-list replication, and `__MSBROWSE__` workgroups.
  Domain-master/PDC pass-through is a distinct Windows NT role, explained in
  [MS-BRWS overview](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-brws/3cfbad92-09b3-4abc-808f-c6f6347d5677).
  The beta does not introduce that role or domain authentication.
- [Samba's upstream negotiation implementation](https://raw.githubusercontent.com/samba-team/samba/master/source3/smbd/smb1_negprot.c)
  was checked for the legacy 13-word response, challenge length, DOS date/time
  fields and supported dialect names. Authored code now negotiates NT LM 0.12
  preferentially and falls back to LANMAN2.1/LM1.2X002. Core open/create/read/
  write/seek, DOS errors, disk capacity and handle metadata supplement AndX.
  This is source research, not vendored Samba code.
- [MS-RAP PrintQueue3](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-rap/606185bd-8f13-4249-82f8-bccb44ebb668),
  [PrintJobInfo1](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-rap/a52af37e-dcd9-42fc-ac67-760a391f7cc6),
  [PrintJobInfo3](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-rap/0bc01990-6061-405a-a7f7-9d47220efe11)
  and the get/set/control request definitions determine field offsets and
  converter-relative pointers. Queue levels 0–5, job levels 0–3, pause/resume/
  cancel, queue pause/resume/purge and document-title changes reuse libprint.
  Mutations require a full-access connection to the corresponding printer
  share, including when invoked through IPC$. Other printers are inaccessible.
- Microsoft KB [203604](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/203/604.HTM)
  and [319939](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/319/939.HTM)
  (original Microsoft articles preserved by the FTP mirror) distinguish NT
  print-server driver distribution from Windows 9x peer sharing. Decision:
  the peer exports RAW printer queues; the connecting machine selects its
  installed/media-supplied printer driver. No NT spoolss or automatic vendor
  driver-distribution service is claimed. That distinction must be checked
  with an original client; the host spool fixture does not prove its wizard.
- [MS-RAP NetShareInfo2](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-rap/01a016b7-b6af-40e5-8b9c-09b0910d6e79)
  explicitly permits an empty password field. Share GetInfo levels 0–2 and
  Server GetInfo levels 0/1 are implemented; no password/hash is returned.

The version-2 machine configuration remains `/system/settings/sharing.cfg`.
Its owner UID and generation bind it to the signed-in user's
`$USERPROFILE/Settings/Security/sharing.{0,1}.pwl`. Those records contain
one-way LM hashes, never plaintext passwords. The existing OWNER/profile
policy supplies user isolation; this is a private CiukiOS format, not an
interoperable Windows PWL file. The daemon has no SYSTEM credential or account
password verifier. Missing, wrong-owner or mismatched records disable serving.
A user without the matching password list cannot silently acquire another
user's configured exports. Public machine records have all hash bytes zero.

A save durably installs the next password-list slot before publishing the
matching machine configuration, then synchronizes the installed file and its
namespace. The preceding slot survives an interrupted save. Removing all
saved passwords removes the old slots after publication. Version-1 records
are migrated before serving. The directory lock records PID plus creation
identity; dead and reused PIDs are recovered, live writers are refused, and
an abandoned pre-owner directory has a 30-second recovery grace period.
Simultaneous stale-lock recovery is still guarded by generation/password-list
consistency; this is not a kernel-provided interprocess advisory lock.

All configured share roots are canonicalized before confinement checks.
Traversal, streams, host symlinks and the machine/profile credential-store
subtrees are denied, including alternate slash/dot spellings. Protocol lock
ownership covers connection/FID/PID, atomic ranges, shared/exclusive conflicts,
large offsets, IO and truncate; waiting locks defer only that connection.
Close/logoff/disconnect release locks. Delete disposition waits for the final
open and denies new opens; close reports filesystem errors. FILETIME -1
preserves the native stored timestamp for subsequent handle IO. FAT has no
independent NT change-time field; it reports the native modification time.

The daemon enumerates up to eight active IPv4 adapters (the native network
service currently exposes fewer), registers/announces on each, and revokes
sessions on address/configuration/name-conflict changes. WINS uses primary,
secondary, then B-node fallback; replies match name, transaction ID and server,
refresh uses half the granted TTL, unique multihomed registrations use the
RFC multi-homed opcode, and shutdown releases registered names. Scope IDs and
DHCP option 44 are not added to the existing native resolver/network ABI by
this lane; the WINS addresses here are explicit sharing-service settings.

Browse replication is a separate incremental TCP/139 state machine. It checks
session handshakes, command/MID, RAP descriptors, converter offsets and complete
list bounds before publishing a cache. It obtains both server and workgroup
lists, supports backup promotion and token-preserving backup replies, and
keeps entries bound to their workgroup so another user's browse selection
cannot change the group served to peers. Network Neighborhood has Entire
Network/Open Workgroup navigation and refreshes its per-user browse cache.
The browser's computer action still hands one bounded UNC to Files; nw1 owns
its client/provider implementation.

### Round 2 verification and qualification boundary

The final lane suite passes all four cases with
`ASAN_OPTIONS=detect_leaks=0 nice -n 19 python3 -B tests/host/net/test_netshare.py`.
ASan and UBSan remain enabled; this explicit invocation override follows the
user's instruction for the sandbox's ptrace limitation. No repository runner
was changed to weaken leak detection. The suite covers the preceding new
protocol/security paths, malformed packets, stream fragmentation and seven
reviewed real-toolkit frame pins. Additional independent browse fixtures cover
foreign converter offsets, byte-at-a-time receive, WINS failover/refresh/release,
multihomed names and separate workgroups with the same computer name.

The pinned i686 target check compiles 14 peer-server and seven integration
translation units with warnings/frame limits enforced and links a static
ELF32/i386 executable. Existing desktop, Files Properties, Network applet and
printing suites pass. The existing OWNER policy suite passes 1,080,816 checks
with zero live allocations. The ABI gate passes 3,676 target/native checks;
the sandbox cannot execute the optional native `-m32` probe, so it uses the
runner's target-JSON/fixed-width fallback. No public SDK/ABI header changed.
The application `nm` check has no duplicate strong external definitions.

Detailed exact commands/results and the final state of every NW-1–NW-13 row
are in `build/codex/fx-bc-nw2-report.md`. The inventory remains partial where
client subsystems or integration/guest evidence are still missing. New code
adds no `panic()` and vendors no new external implementation.

Remaining integration evidence: merge with nw1 and the printing lane; original
Windows 98 and Samba NT1 discovery, authentication, IO/locks/metadata and raw
printing; workgroup/backup elections, WINS failover and multiple adapters;
slow/fragmented clients, address loss, Safe Mode and logoff/shutdown cleanup.
The lead owns the canonical image, its SHA-256, allowed guest tests, acceptance
and hardware qualification. No QEMU, systemd scope or image build ran here.
