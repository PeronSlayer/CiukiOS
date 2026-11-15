# Native layout implementation handoff

This record concerns the host-only implementation in `wt/fx-layout`. It is
**not a completed L1–L6 migration** and does not qualify a hardware image.
The source merge is reconciled; the Git index remains unmerged for the lead
to stage. No public ABI or public SDK header was changed by this work.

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
its mandatory bridge hooks and enumeration integration remain unfinished.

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
were not relaxed. This is a schema/binding layer, **not** the missing measured
FAT scanner, durable maintenance coordinator or verified bridge installation.
The five-word timestamp array used by the host validator needs lead schema
review before any real scanner depends on it.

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
- Implement the measured read-only planner, Setup/builder native mapping,
  SFC/repair/boot floor handling and authenticated cup=3 maintenance service;
  drain/fence all writers and publish detached generations coherently.
- Finish common folders, environment/passwd/SSH, registry redirects, folder
  facades, INI/DAT/module views, device services, structured links/PIF/MRU and
  current-user-data rollback/finalization.
- Build populated redistributable img50/img52-style fixture media with all
  required accounts, desktop/Start entries, games/foreign drive data,
  Telegram/settings and every-step forward/inverse power cuts. L2's real FAT
  fault injection is narrower evidence and does not complete these cases.
- Lead cross-review and the authorized integration/activation gates remain.
  No QEMU, systemd scope, canonical image build, Git mutation or diary edit
  was performed here. See `build/codex/fx-layout-report.md` for exact commands
  and results, including sanitizer limitations and any actual test failures.
