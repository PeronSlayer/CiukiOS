# Native layout implementation handoff

## Round 2 implementation basis

The lead amendments approve the five FAT timestamp words and identify this
integrated build as the bridge. Its qualified version/image digest are filled
by the lead at build time; host fixtures use explicit placeholder identities.
Activation is a separate signed migration-only package. Naming and bridge
identity no longer require a design decision.

The primary sources linked below were rechecked before round 2 changes, with
the read-only Resource Kit profile and actual-SFN passages cited below. The
maintenance coordinator uses L2's immutable intents and receipts. Inverse
operations are prepared from current live objects in reverse durable forward
order; a checkpoint never authorizes restoring old personal-file snapshots.
Signature verification precedes cup=3 parsing and independent bridge/version,
image, plan, volume and generation binding. Authentication failures publish no
request and perform no reservations. A repeated step after selector-write
failure must reselect its durable checkpoint before admitting clients.

These are implementation boundaries, not activation evidence. Production
callers must supply the qualified authorization, drain, reservation, current
FAT preparation and detached metadata callbacks; absent callbacks refuse.

Round 2 adds a generation-bound physical/CALI directory merge, with bounded
skips, logical parents, permission checks and stale-iterator refusal. Cursors
bind the retained subject, UID and session, recheck logical source anchors on
relative operations, and never skip a failing enumeration candidate on retry.
SYSTEM's credential-bound Windows Temp view resolves to the machine Temp;
it acquires no personal profile. The resolver still
needs the production namespace installer: the existing POSIX/VFS/DOS/Win16/
Win32/remote entry points do not install the detached walker by themselves.

The read-only FAT measurement primitives count every FAT mirror instead of
trusting FSInfo. A borrowed `ceil(clusters/8)` bitmap rejects repeated chains;
the directory work stack is 384 heap bytes (32 entries of 12 bytes), with no
volume-sized allocation by the reader. They fingerprint current bytes, names,
aliases, attributes, raw times and chains; outputs publish only on success.
The i686 compiler measured 1096 bytes for the tree walker and 1244 for its
fingerprint helper. This is measured input for the planner, not a complete
FAT/ACCOUNT/OWNER-to-nlplan serializer or permission to change memory limits.

The builder stages an inactive typed payload map of final installed bytes,
after stripping/provisioning and before SFC/BUILD/SETUP derived metadata.
Including those generated records would make a hash cycle. Pinned NLAY
anchors stay physical; personal payloads need committed allocations; ordinary
Programs entries stay unless the builder explicitly identifies a bundled
native program. Setup can project a detached catalogue only after checking
canonical map bytes, typed destinations, size/hash agreement and collisions.
It stages the detached native catalogue beside the inactive map while its
legacy catalogue stays active. Private-build entries are omitted from the
map, including their paths and hashes.
No fresh-install generation switch is introduced here.

Native shell common Desktop/Programs and child environment projections now
use the private machine-folder table, checked against the normative folder
definitions. Account syntax accepts native allocations and DOS save import
checks a padded committed root. Win32 supports current/default lookup,
authorized Default User lookup, common redirects, missing-folder S_FALSE and
cleared error output. The eight implemented GUIDs use the same facade and
the COM task allocator required by [SHGetKnownFolderPath](https://learn.microsoft.com/en-us/windows/win32/api/shlobj_core/nf-shlobj_core-shgetknownfolderpath);
their values were checked against [Microsoft KNOWNFOLDERID](https://learn.microsoft.com/en-us/windows/win32/shell/knownfolderid).
Other GUIDs and unsupported tokens/flags fail explicitly; this is not complete
GUID coverage. The public addition is an export/prototype, with no new wire
record, field or public numeric constant. The ABI export oracle was updated.

The populated FAT fixtures cover both hexadecimal and decimal legacy roots
for CiukiAdministrator, Guest and CiukiUser, personal Desktop/Start contents,
local/external game links and saves, Telegram data and preferences. E: is a
separate FAT16 fixture whose whole-image digest must remain unchanged. All
data are authored redistributable fixtures: the link payloads are retained
text fixtures, not real Shell Link/PIF/MRU rewrite evidence; ACCOUNT/OWNER in
the L2 storage harness remain placeholder metadata, independently distinct
from L1's real codec fixtures. These cases exercise relocation/journal/state
machinery and current-data inverse moves, not a complete native migration.

The stock host filesystem runner passed all 82 groups with its existing
ASan/UBSan policy (LSan disabled by that script). Each of the six populated
profiles passed 1056 forward events, 1053 inverse events and 1065 bridge
publication/device cuts. The generation-2 path also covers native
confirmation/finalization and rollback before any move. Every external E:
image retained its whole-image digest. Confirmation/finalization themselves
are functional cases, not separately exhaustive power-cut matrices.

The source classification gate reports no unclassified or stale hits. The
payload/Setup fixture also links the actual platform shell PE and checks its
new export. Separately, the Win32 facade reaches 378 checks and the ABI
oracle reaches 4241 checks, but their commands exit nonzero because LSan
cannot operate under sandbox ptrace restrictions. The ABI script also
reports its 32-bit execution probe as SIGSYS. These are not green sanitizer
or native 32-bit execution results. Exact commands and exit statuses are in
the required implementer report; no leak-detection setting was changed.

This record concerns the host-only implementation in `wt/fx-layout`. It is
**not a completed L1–L6 migration** and does not qualify a hardware image.
Round 1 is committed. Round 2 leaves file edits for lead review and includes
public Win32 shell prototypes/exports; `abi.h` and public records/constants
are unchanged. Its export oracle, ABI check and API-reference generation are
recorded separately from functional tests.

## Primary-source checks and implementation decisions

The following original-author sources were opened and checked before code
changes. Microsoft publications hosted by PCjs/MIT are identified as mirrors.

- [Microsoft FAT specification, sections 6–7 (MIT mirror)](https://academy.cba.mit.edu/classes/networking_communications/SD/FAT.pdf):
  FAT directory ownership is the short entry; long entries and parent links
  need coherent recovery. Keep the L2 bounded sector protocol and physical
  journal anchors; never substitute ordinary `fat_rename` for migration.
- [Microsoft path naming](https://learn.microsoft.com/en-us/windows/win32/fileio/naming-a-file):
  match complete folded components and actual short names. The detached
  walker checks each real traversal before processing `..`; it retains a
  separate logical ancestry for view roots. Missing physical SFNs require
  explicit retained alias records, not a guessed `~1` spelling.
- [Microsoft CSIDL](https://learn.microsoft.com/en-us/windows/win32/shell/csidl),
  [SHGetFolderPathA](https://learn.microsoft.com/en-us/windows/win32/api/shlobj_core/nf-shlobj_core-shgetfolderpatha),
  [Known Folders](https://learn.microsoft.com/en-us/windows/win32/shell/known-folders):
  personal/common identities and physical/virtual folders are distinct.
  Native personal suffixes now have one private folder-ID table, shared by
  the folder reader and updated consumers. Existing registry overrides
  retain precedence. A complete GUID/token/default/create facade is still
  required before L5 acceptance.
- [Microsoft Shell Folders history](https://devblogs.microsoft.com/oldnewthing/20031103-00/?p=41973/):
  registry strings are projections, not ownership authority. New native
  profile provisioning emits expanded `Shell Folders` and expandable
  `User Shell Folders` values; generation-wide broker publication and
  validated redirection preservation remain integration gates.
- [Windows 3.0 SDK GetWindowsDirectory (PCjs mirror)](https://www.pcjs.org/documents/books/mspl13/win/w3sdkr1/#getwindowsdirectory),
  [GetWindowsDirectoryA](https://learn.microsoft.com/en-us/windows/win32/api/sysinfoapi/nf-sysinfoapi-getwindowsdirectorya),
  [GetSystemDirectoryA](https://learn.microsoft.com/en-us/windows/win32/api/sysinfoapi/nf-sysinfoapi-getsystemdirectorya):
  preserve usable Windows compatibility paths and the existing Win16/A/W
  width and buffer contracts. No directory API was redirected to native
  engine storage. This does not qualify NE/PE collision routing or DAT files.
- [Microsoft INI lookup](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-getprivateprofilestringa),
  [WindowsFolder](https://learn.microsoft.com/en-us/windows/win32/msi/windowsfolder),
  [SystemFolder](https://learn.microsoft.com/en-us/windows/win32/msi/systemfolder):
  compatibility directory results must support direct file operations,
  relative INI lookup and installer persistence. The existing compatibility
  entry points remain in place; installer lifecycle acceptance remains open.
- [Microsoft desktop.ini](https://learn.microsoft.com/en-us/windows/win32/shell/how-to-customize-folders-with-desktop-ini):
  localization is presentation. Native path components and the approved
  Ciuki identity are unchanged by display resources.
- [id Software WinQuake sys_win.c](https://github.com/id-Software/Quake/blob/master/WinQuake/sys_win.c):
  game resource lookup depends on the working directory. No opaque link,
  MRU or application database rewrite is claimed by this patch.

The supplied Resource Kit was read in place, read-only: `wrkc07_3.htm:12–52`,
`wrkc10_7.htm:57–96`, and the profile/special-folder passages in
`wrkc07_4.htm`/`wrkc08_6.htm`. Profile contents, preserved case, unique SFNs
and path limits agree with the decisions above. No text/media was vendored.
No NTVDM behavior was substituted for Windows 95/98 DOS sessions.

The full filesystem run exposed a loader-model disassembly boundary missing
from the boot-conversion fixture. [NASM NDISASM B.2.2](https://www.nasm.us/doc/nasmab.html#section-B.2.2)
requires explicit synchronization for code following embedded data. The new
`layout_floor_check` follows ELF error strings; add it to the fixture's symbol
sync set so the actual recovery guard executes. Do not hook out or bypass the
guard. The focused floor test already exercises its four admission cases.

## Implemented boundaries

L1 and L2 retain separate private metadata/storage discriminators, with one
byte encoder. The FAT adapter has a separate private storage definition so
including the metadata declarations does not import host time headers or
redefine ABI clock macros. Both independent harnesses can link unchanged
wire formats without duplicate external encoders.

L3 now has a detached immutable CALI walker with mandatory physical admission
and source traversal hooks; logical parent/cwd cursors, complete component
matching, actual SFN lookup, bounded depth/expansion, cycle and shadow refusal,
session substitution from validated allocations, and stale cursor refusal.
CPOL exceptions use retained key/generation/proof, scan borrowed records,
refuse stale replacement proof and cannot weaken protected anchors or
SECRET/SEALED/PROFILE labels. Native System/Settings and compatibility
Windows depth checks preserve semantic boot/hive protection. The walker is
**not installed** in the production POSIX/VFS/DOS/Win16/Win32/remote routes;
its mandatory bridge hooks and production enumeration integration remain unfinished.

The private policy volume gains one native-layout flag. i686 size is
`44 + 68 * POLICY_RULES` (4396 bytes at 64), four bytes above L1; host x86-64
is measured by the contract test. The exception lookup adds no resident
4096-element array. Caller-owned view cursors and bounded temporary lookup
allocations still need integrated lifetime/caching qualification.

L4 now validates canonical `nlplan-1` snapshots, exact forward/inverse journal
reservation arithmetic, dependency ordering and typed destinations. It signs
payload-free migration requests through `make_update.py build-migration`;
inspect and an independent C parser enforce exact ordered cup=3 fields.
Existing cup=1/2 parsers reject these bytes; allowlists/capability advertisements
were not relaxed. Round 2 adds FAT measurement primitives and a durable
maintenance coordinator with mandatory backend callbacks. The measured
FAT/ACCOUNT/OWNER-to-plan serializer and production maintenance backend are
still missing. The lead approved the five-word timestamp array; bridge
qualification uses the integrated build identity described above.

L5 updates personal Desktop/AppData/Temp locations, native child TEMP/PATH,
Win32 startup/folder defaults, initial registry projections, committed-root
syntax, DOS identity and joystick storage. Root syntax alone never grants a
session: the existing OWNER verifier must still authorize its descriptor.
Layout-zero locations and compatibility directory API spellings remain.
This is consumer preparation, not complete shell/service migration.
Shared location facts and the new syntax helper live in the private MIT
`src/shared/native_locations.h`; MIT/LGPL applications do not include the
GPL kernel helper header. Kernel declarations keep their original license.

The OWNER codec audit distinguishes an individual binding generation from
the store's current generation (`owner_layout.c:record_valid`). Existing
bindings may predate later account transactions. The view and plan readers
accept a nonzero binding stamp no newer than the committed store; fixed
aliases and object exceptions still require the exact retained binding stamp.
The host fixtures include an older retained binding to prevent accidental
equality checks from rejecting previously enrolled accounts.

## Acceptance still open

- Bind the common walker and durable generation to all real path routes,
  enumeration, held cwd/handles, source-anchor policy and generation caches;
  qualify persisted object exceptions and all native OWNER writers.
- Finish the measured read-only planner, Setup/builder generation staging,
  SFC/repair/boot floor handling and authenticated cup=3 maintenance service;
  drain/fence all writers and publish detached generations coherently.
- Finish common folders, environment/passwd/SSH, registry redirects, folder
  facades, INI/DAT/module views, device services, structured links/PIF/MRU and
  current-user-data rollback/finalization.
- Integrate real ACCOUNT/OWNER records and structured links into combined
  populated img50/img52 fixtures. The six separate populated FAT profile
  cases and their unchanged E: fixture are narrower evidence; they do not
  complete the installed-system matrix or link/PIF/MRU fix-ups.
- Lead cross-review and the authorized integration/activation gates remain.
  No QEMU, systemd scope, canonical image build, Git mutation or diary edit
  was performed here. See `build/codex/fx-layout-report.md` for exact commands
  and results, including sanitizer limitations and any actual test failures.
