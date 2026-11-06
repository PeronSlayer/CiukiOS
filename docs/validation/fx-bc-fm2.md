# fx-bc fm2: Explorer objects

This lane implements and verifies the Explorer-object requirements in
`docs/directives/fx-bc.md`. Host evidence is separate from guest qualification.

## P2 round: Recycle Bin metadata audit

Rechecked the read-only Windows 98 Resource Kit `wrkc10_5.htm`, section
“Managing the Recycle Bin to Free Disk Space”: deleted files remain on disk;
a per-drive capacity percentage controls the bin. Rechecked Microsoft's
[SHFILEOPSTRUCTA](https://learn.microsoft.com/en-us/windows/win32/api/shellapi/ns-shellapi-shfileopstructa)
for fully qualified `FOF_ALLOWUNDO` deletion and
[CreateFileA](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-createfilea)
for exclusive `CREATE_NEW` failure on occupied names. These sources describe
the user/API contract, not CiukiOS's private temporary filenames.

Repository audit: native `rb_publish` writes `INFO2.tmp` or exactly
`INFO2.tmp.1` through `.31`; `rb_save` publishes `INFO2`; native/Win32 lock
operations use `INFO2.lck`; Win32 publication/recovery uses `INFO2.bak`.
`desktop.ini` is the existing shell folder metadata exclusion. Native policy
temporaries (`recycle.cfg.new` and `.1` through `.31`) live in
`/system/settings`, outside every RECYCLED directory. No other metadata name
is produced by either Recycle Bin service. Both readers already exclude the
five unnumbered names; neither excludes the numbered native temporaries.

Decision before implementation: both readers must reserve the same exact
case-insensitive numbered family, including when it names a directory, and
must keep unrelated names as recoverable orphans. Metadata must not appear in
native listing, usage, full/empty detection, Empty or stored-path exports, or
Win32 orphan quota/trimming. Classification grants no cleanup ownership;
occupied alternates remain untouched. Recovery tests cover missing INFO2 and
quota preservation in both APIs. No ABI or persistent format changes.

Host evidence: the new model test fails on the reviewed code when alternates
become bin content. An injected failed write and failed cleanup leave a real
100-byte `INFO2.tmp.1`; the next delete loses a user file before the fix and
preserves both 37-byte files after it. Independent native and Win32 probes
also fail before the fix by losing the older payload. After the fix, both
APIs preserve all 31 alternates byte-for-byte with valid or missing INFO2,
retain 74 user bytes under a 100-byte quota, and preserve metadata through
Empty. Thirteen unrelated/prefix-lookalike names remain charged and trimmed.
Native tests also cover a metadata-named directory, stored-path rejection,
listing, usage, description and empty/full detection.

`tests.host.desktop.test_recycle` passes all three ASan/UBSan tests under its
unchanged repository LSan-off policy. All ten UI goldens remain unchanged
when 31 alternates are present; the populated and empty real-toolkit frames
were visually reviewed. `tests.host.win32.installers.test_installers` passes
seven tests (including UBSan interop and i386 PE qualification); its two
leak-enabled tests retain their explicit sandbox skips. The full four-test
File Operations suite reaches all model/mail/UI success markers, then fails
each LeakSanitizer exit scan under sandbox restrictions; it is not a full
pass. Leak detection was not disabled there. Both changed production units
compile for i686 with warnings as errors and a 4 KiB frame limit (maximum
reported stack usage: native 3,644 bytes; Win32 3,964 bytes). Exact commands
and logs are in the P2 section of `build/codex/fx-bc-fm2-report.md`.

## Round 1 research record (superseded where noted below)

- Windows 98 Resource Kit, chapter 10, `wrkc10_5.htm`, “Managing the Recycle
  Bin to Free Disk Space”: deletion retains disk usage; Shift+Delete bypasses
  the bin; independent drive policies and a capacity percentage control it.
  The existing native and Win32 writers already share INFO2 records, actual
  capacity and oldest-first trimming. Dragging an item out must retain its
  original filename and remove its journal record only when the stored source
  has actually left. Failed, cancelled or partly skipped moves retain it.
  The path-only Undo journal cannot recreate a removed INFO2 record. Undo of
  Restore/drag-out is therefore withheld rather than returning an unrestorable
  orphan. The fm1 journal needs to retain original record metadata to add that
  inverse; ordinary recycled-delete Undo remains available.
- [Microsoft SHFILEOPSTRUCTA](https://learn.microsoft.com/en-us/windows/win32/api/shellapi/ns-shellapi-shfileopstructa):
  `FOF_ALLOWUNDO` requires fully qualified sources; copy, move and delete have
  distinct semantics. Reuse the existing transfer worker and replacement
  prompts for Recycle Bin exports.
- Windows 98 Resource Kit, chapter 10, `wrkc10_7.htm`, describes creation,
  last access and modification dates; Appendix G, `wrkappg_1.htm`, identifies
  F3 as Find. [Microsoft File Times](https://learn.microsoft.com/en-us/windows/win32/sysinfo/file-times)
  specifies FAT creation/write/access resolutions (10 ms, 2 s, one day).
  Find must select the actual requested timestamp, never substitute inode
  change time for creation time. Keep inclusive local-calendar date bounds
  and existing daylight-saving handling. Unsupported timestamps are explicit
  incomplete-search errors, not invented matches.
- Windows 98 Resource Kit, chapter 25, `wrkc25_3.htm`, describes HKCR file
  associations and Open/Print/DDE actions. [Microsoft File Types](https://learn.microsoft.com/en-us/windows/win32/shell/fa-file-types)
  and [Verbs and File Associations](https://learn.microsoft.com/en-us/windows/win32/shell/fa-verbs)
  describe extension/ProgID/verb registration. REG_EXPAND_SZ command expansion
  already exists in both the native model and Win32 ShellExecute path; retain
  its placeholder escaping and shared registry transport.
  Removing an extension association must preserve the ProgID, which can be
  shared by other extensions. Editing a different extension must not silently
  overwrite the previously loaded type. Native Send To must read the same
  profile-root SendTo folder exposed by Win32 CSIDL_SENDTO; registered Mail
  Recipient/Briefcase links replace their built-in provider entries. They
  launch real providers with the selected paths, never substitute a plain
  folder copy for synchronization or claim that a mail transport is installed.
- [Microsoft Shell Links](https://learn.microsoft.com/en-us/windows/win32/shell/links)
  describes target, arguments, working directory and resolution. Preserve the
  existing shared link/launcher implementation rather than adding another
  executable classifier.
- Windows 98 Resource Kit, chapter 10, `wrkc10_3.htm`, describes ScanDisk,
  Defragmenter and disk utility entry points. Drive Tools already invokes the
  existing ScanDisk/Backup/Defragmenter implementations.
  Removable Format now has generation-checked copied status/cancel operations
  at 0x4d23/0x4d24; the record has a complete ABI oracle and generated API
  reference. Per-phase progress, the atomic commit/cancel boundary, unchanged
  file preservation during a surface-only cancellation, destructive-cancel
  invalidation/retry and invalidation I/O failure are covered by the production
  formatter harness and independent fsck. See
  [the format contract](../design/removable-format.md#fx-bc-fm2-progress-and-cancellation).
- Windows 98 Resource Kit, chapter 19, `wrkc19_10.htm`, describes Briefcase's
  source/copy relationships, bidirectional updates and conflict reconciliation.
  A plain copy destination cannot be claimed as Briefcase synchronization.

The Resource Kit files were read in place under
`/home/peronslayer/Desktop/CiukiOS/build/rskt`; no private book content is
copied or redistributed. Findings, commands, results, dependencies and the
lead's guest checks are recorded in `build/codex/fx-bc-fm2-report.md`.

## Round 1 host evidence and limits

The Files/Recycling model, real toolkit, Find, Properties/Tools, Computer and
navigation replays pass; the new Date and Recycle Bin export frames are pinned.
The Format progress/cancel and File Types sheets were rendered and visually
reviewed. Eight changed production translation units compile for i686 with
the canonical SDK/kernel flags. Before/after probes fail behaviorally on the
original creation-date search/export and pass on the implementation.

The native/Win32 interop suite passes its independent eviction, INFO2,
contention, owner-death and restored-byte checks; its leak-enabled case is an
explicit sandbox skip. File Operations (including 94 redraw-equivalent UI
frames), device authorization (1,317 assertions) and 3,702 ABI layout assertions
reach their successful assertions, then LeakSanitizer fails its exit scan
because this sandbox denies ptrace. Leak detection was not disabled. These
commands must pass unchanged on the lead's unrestricted host before claiming
leak qualification. The filesystem runner retains its existing explicit
ASan/UBSan-on, LSan-off sandbox policy.

Remaining: Dial-Up Networking; network discovery/UNC and drive Sharing;
non-FAT capacity accounting; general association DDE, association icon and
browser download-policy integration; actual mail and Briefcase reconciliation
providers; fm1 metadata-aware Undo of Restore/export; DOS/PIF integration; the
approved unified floppy boot payload for Copy system files. The eight inventory
rows and handoff report retain those limits. No QEMU/image/hardware evidence
is claimed.

## Round 2 decisions and implementation

Windows 98 behavior remains the rule for the remaining inventory gaps. The
Resource Kit `wrkc25_3.htm` requires editable Open/Print/DDE association actions;
`wrkc19_10.htm` requires Briefcase relationships, status, bidirectional updates
and splitting a relationship, with explicit reconciliation when both copies
change. The implementation retains both changed copies until the user
chooses a direction. Mail Recipient requires a registered mail client and
actual attachment bytes; opening a text editor is not mail delivery.

For drive Properties, ISO capacity is the validated logical-volume size and
writable free space is zero. NTFS free space is the count of unallocated
clusters in the actual `$Bitmap`, excluding padding bits; the existing
read-only parser and shared cache must perform the reads. No FAT estimate or
partition-size guess is used for these providers. The existing 32-bit cluster
count ABI must reject an unrepresentable count rather than wrap it.

For Copy system files, use the same qualified CiukiDOS K2043 fork, FreeCOM and
upstream FAT12 bootstrap as the canonical DOS image, with the documented
CIUKIDF `/LOCAL` policy. A standalone diskette uses local FAT rather than
pretending that the VMM is present. Preserve the historical floppy profile and
never use `src/boot/floppy_stage1.asm`. Copying files alone is insufficient:
install a BPB-preserving bootstrap only after the files are durable. The
existing exclusive, generation-checked whole-diskette copy service provides
the final boot-sector publication and read-back.

Additional primary references:

- [Microsoft DdeClientTransaction](https://learn.microsoft.com/en-us/windows/win32/api/ddeml/nf-ddeml-ddeclienttransaction): establish a conversation before executing a command; preserve timeout and acknowledgement behavior.
- [Microsoft MAPISendMail](https://learn.microsoft.com/en-us/windows/win32/api/mapi/nc-mapi-mapisendmail): a mail message carries real attachments and a compose UI belongs to its mail provider.
- [FreeDOS kernel 2043 source](https://github.com/FDOS/kernel/releases/tag/ke2043), the pinned source archive already in `third_party/freedos/unified/`: `boot/boot.asm` and the qualified Ciuki fork are the executable boot contract.
- [Microsoft File Types](https://learn.microsoft.com/en-us/windows/win32/shell/fa-file-types), [Verbs and File Associations](https://learn.microsoft.com/en-us/windows/win32/shell/fa-verbs), [Managing the File System](https://learn.microsoft.com/en-us/windows/win32/shell/manage), [Shell Links](https://learn.microsoft.com/en-us/windows/win32/shell/links), and [SHFormatDrive](https://learn.microsoft.com/en-us/windows/win32/api/shlobj_core/nf-shlobj_core-shformatdrive) were rechecked online for Round 2.

### Network objects and optional providers

The Resource Kit `wrkc19_5.htm` describes the My Computer connection folder and
Make New Connection; `wrkc18_3.htm`/`wrkc18_4.htm` describe browse lists and
resource Sharing; `wrkc15_3.htm` describes broadcast NetBIOS name resolution.
Additional primary sources are [phone-book entries](https://learn.microsoft.com/en-us/windows/win32/rras/phone-book-entries),
[NetServerEnum](https://learn.microsoft.com/en-us/windows/win32/api/lmserver/nf-lmserver-netserverenum),
and [RFC 1002](https://www.rfc-editor.org/rfc/rfc1002).

Find Computer now uses the existing LMHOSTS parser, live local-subnet NBNS
queries over all enabled adapters and the nw2 provider's expiring browser
cache. Replies must match the complete encoded service name, transaction,
record format and queried subnet; malformed/truncated replies are discarded.
Open sends a bounded UNC computer name to the nw1 Files provider. Sharing
opens the nw2 `netshare folder:/absolute/path` editor. These endpoints match
the real providers in their respective worktrees; their integration is a
separate requirement, not fabricated host network evidence.

Dial-Up Networking now owns actual modem/PPP connection objects. This
supersedes the earlier terminal-only Round 2 implementation. General, Server
Types and TCP/IP pages persist telephone, COM/rate/flow, authentication,
credentials, VJ, address, DNS and default-gateway settings. Password saving is
optional in a mode-0600 profile file; its encoding is not encryption. The
worker performs bounded Hayes initialization/dialing and relays partial serial
I/O through copied COM_PPP records into the existing native lwIP stack.
Connect, authenticated Connected, Disconnect, BUSY, authentication refusal,
cancellation and link loss have distinct outcomes. Closing the folder hides
an active connection; reopening reuses its authenticated window and session
shutdown releases its COM lease. Unchanged status does not wake/redraw the UI.

The already pinned lwIP 2.2.1 import supplies PPPoS/LCP, PAP, CHAP/MS-CHAP,
IPCP and VJ. Only the existing native tcpip_thread mutates its PCB, output ring
and netif. COM owns authorization and cleanup; every command rechecks the
subject and lease around pinned user copies. Credential buffers are erased.
One exclusive serial link uses bounded queues and a 90-second establishment
timeout. Its negotiated interface carries native sockets, rather than a
terminal-private network stack. Default route and DNS change after IPCP;
disconnect restores the current physical-interface configuration, including
intervening reconfiguration. Deferred PCB destruction runs outside callbacks.
Safe Mode, stale tokens, dead owners and invalid copies refuse normal errors.

Primary protocol sources are [RFC 1661](https://www.rfc-editor.org/rfc/rfc1661)
(LCP lifecycle), [RFC 1662](https://www.rfc-editor.org/rfc/rfc1662) (serial
framing), [RFC 1332](https://www.rfc-editor.org/rfc/rfc1332) (IPCP/VJ),
[RFC 1334](https://www.rfc-editor.org/rfc/rfc1334) (PAP),
[RFC 1994](https://www.rfc-editor.org/rfc/rfc1994) (CHAP), and the
[upstream PPP port](https://github.com/lwip-tcpip/lwip/tree/STABLE-2_2_1_RELEASE/src/netif/ppp).
The local Resource Kit `wrkc19_5.htm` requires connection objects, credentials,
server types, TCP/IP settings and connection status; these guide the UI.
The existing four-MiB network allocation bound was measured before adding
PPP and remains unchanged: final target accounting is 3,424,256 bytes.
The final SDK compile also enforces its existing 4-KiB native frame bound.
Connection lookup/read/change retain separate buffered frames; profile
serialization uses an owned 1-KiB heap buffer, erased before free. Allocation
failure closes/unlinks the temporary profile and leaves the old file intact.
Target partial linking and nm find no duplicate strong PPP/crypto symbols
against the other network objects or installed SDK libraries. The PPP source
notices remain in `docs/licenses/lwip-2.2.1-NOTICES.txt`.

### Storage sources

[Microsoft's MFT notes](https://learn.microsoft.com/en-us/windows/win32/devnotes/master-file-table)
identify record 6 as the volume `$Bitmap`; [VOLUME_BITMAP_BUFFER](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntifs/ns-ntifs-volume_bitmap_buffer)
identifies allocated bits. [ECMA-119](https://ecma-international.org/publications-and-standards/standards/ecma-119/)
defines the logical volume size. NTFS bitmap reads use the existing shared
cache with the drive reserved and the namespace released for I/O; generation
is rechecked before returning a space result. ISO space comes from the
validated descriptor size and exposes zero writable free clusters.

### Associations, Recycle Undo and download activation

Round 2 supersedes the Round 1 omissions for DDE, association icons, download
policy and metadata-aware Restore/export Undo. File Types retains every
Open/Edit/Print DDE field in shared HKCR. The native helper invokes production
Win32 ShellExecute, which first connects to an existing server, otherwise
starts the command and discovers it within a bounded timeout. Generic DDEML
and raw WM_DDE conversations execute in the receiving process with local
handles; cross-process tests cover ANSI/Unicode, acknowledgement, refusal,
busy, reentrancy, disconnect and teardown. The original PROGMAN path remains.

[XTYP_CONNECT](https://learn.microsoft.com/en-us/windows/win32/dataxchg/xtyp-connect)
and [XTYP_EXECUTE](https://learn.microsoft.com/en-us/windows/win32/dataxchg/xtyp-execute)
define server acceptance and execution acknowledgements. The fallback verb is
the registered default, Open, then the first registered verb, consistently in
native and Win32 resolution. [Custom file-type icons](https://learn.microsoft.com/en-us/windows/win32/shell/how-to-assign-a-custom-icon-to-a-file-type)
places an extension override before the ProgID icon. Both renderers now follow
that rule, resource indices, quoted paths and %1. Explicit refresh and edits
invalidate the native cache while already returned pixels remain usable.

[FILETYPEATTRIBUTEFLAGS](https://learn.microsoft.com/en-us/windows/win32/api/shlwapi/ne-shlwapi-filetypeattributeflags)
defines FTA_OpenIsSafe and FTA_AlwaysUnsafe. The browser's existing save worker
queries the actual shared registry after a durable save; the UI consumes its
copied decision. Registry failure, an unknown class or AlwaysUnsafe preserves
confirmation. No registry RPC is performed by the completion UI thread.

The private Undo journal is now CIUKUND2 and still reads CIUKUNDO. It carries
the exact original 280-byte INFO2 record, including deletion time and original
location, for Restore and drag-out. This supersedes Round 1's withheld inverse.
The inverse must preserve the named source and retryable journal if metadata
publication fails; copying back precedes INFO2 publication and source removal.

### Briefcase and Mail Recipient

Round 2 supplies a real native Briefcase provider. Its persistent relationships
use content fingerprints and relative Briefcase members with absolute original
paths, so copying the Briefcase preserves relationships. Update/Update All
work in both directions and discover new descendants. Conflicts retain both
versions until Use Original or Use Briefcase; missing, orphaned and inaccessible
partners have explicit states. Split preserves files. No application-specific
byte-level reconciler is invented when one is not registered. Operations run
on the existing transfer worker under a per-Briefcase owner-identity lock.
The classified source and destination fingerprints, including absence, are
retained through the copy and final rechecks. Selected-folder updates include
existing and newly discovered descendants, with component-boundary selection.
The final destination recheck precedes rename; the VFS has no atomic
compare-and-replace primitive, as with ordinary file jobs.

Mail Recipient supplies both native draft and Windows Simple MAPI routes.
Default-client resolution uses shared HKCU/HKLM Software\\Clients\\Mail;
a user's verb masks the corresponding machine verb. A compose/open command
with a draft placeholder receives an unsent MIME message containing actual
base64 attachments. DLLPath-only clients are loaded by private sendmail.exe,
which builds actual PE32 MapiMessage/MapiFileDesc records and calls MAPISendMail
with MAPI_DIALOG | MAPI_LOGON_UI. Selection manifests are bounded, consumed and
cleaned up; native C:/mounted-drive paths are converted without lossy ANSI
substitution. The client owns logon, compose UI and actual transmission.
Missing/unsupported clients, cancellation and attachment failures remain
normal provider errors. Existing user SendTo shortcut overrides still work.

Primary references checked:

- [Adding a mail client to File/Send](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/windowsmapi/adding-your-mail-client-to-the-file-send-menu).
- [Mapi32 stub registry settings](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/windowsmapi/mapi32-dll-stub-registry-settings): DLLPath identifies the Simple MAPI provider.
- [MapiMessage](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/api/mapi/ns-mapi-mapimessage) and [MAPISendMail](https://learn.microsoft.com/en-us/windows/win32/api/mapi/nc-mapi-mapisendmail): attachment arrays, compose flags and results.
- [RFC 2045](https://www.rfc-editor.org/rfc/rfc2045), [RFC 2046](https://www.rfc-editor.org/rfc/rfc2046) and [RFC 2231](https://www.rfc-editor.org/rfc/rfc2231): multipart/base64 and UTF-8 filename continuations.
- Local read-only Resource Kit `wrkc19_10.htm`: Briefcase status, updates in both directions, conflict reconciliation, Split and Find Original.

### Standalone system-disk transaction safety

Copy system files installs the qualified unified kernel/FreeCOM/CIUKIDF,
upstream FAT12 bootstrap and all GPL/FreeCOM/SUPPL notices. It retains existing
configuration and unrelated file bytes. Before freeing any system-file chain,
the worker validates ownership across the entire FAT12 tree: cross-links,
cycles, lost chains and size/chain inconsistencies refuse the transaction.
Mirrored FAT equality alone is insufficient. Independent mtype/fsck verifies
successful installation and reinstallation; corrupt fixtures remain unchanged.

The original snapshot follows the replacement image when the new
CIUKI_FLOPPY_COMPARE flag is used. The kernel reserves and detaches the drive,
compares all original bytes before its first write and returns EAGAIN on an
intervening change. It restores the current unchanged mount on comparison
failure; generation changes and open handles refuse publication. Verified
replacement data is durable before sector zero is published. The ABI record
remains 32 bytes, the new flag is in the oracle, and raw-destination remounts
must requalify the write gate before exposing a writable FAT.

[Microsoft's FAT specification](https://academy.cba.mit.edu/classes/networking_communications/SD/FAT.pdf)
defines chains, bad/EOC entries and directory sizes. [Volume locking](https://learn.microsoft.com/en-us/windows/win32/api/winioctl/ni-winioctl-fsctl_lock_volume)
documents exclusive access, open-file refusal and cache flushing; its modern
platform list is not evidence of Windows 98 API availability. CiukiOS uses its
existing reservation/durability contract with the added comparison.
The canonical builder still refuses stale unified-fork qualification. This
worktree's existing qualification does not match the tracked fork, so the
host staging test uses explicit fixture kernel bytes and does not claim a
qualified standalone boot. The lead must refresh qualification through the
authorized canonical build; no bypass or old floppy-profile build is used.

### Final host evidence and integration boundary

All eight assigned inventory rows are implemented as `done (host)`. There is
no pending behavior/scope decision. Full command/result tables, including
failed environment-limited invocations and direct sanitizer replays, are in
`build/codex/fx-bc-fm2-report.md`; the original Round 1 report is retained there.
The repository's leak-enabled runners were not changed or overridden. Direct
ASan/UBSan replays use `ASAN_OPTIONS=detect_leaks=0` because ptrace prevents
LSan's exit scan in this sandbox; leak qualification remains an unrestricted
host check. The final ABI oracle checks 3,756 target/native contracts, including
all PPP record fields/constants and the original-snapshot comparison flag;
the API reference was regenerated.

New real-toolkit frames cover DDE, Briefcase, date choices, Sharing, Computer
and PPP General/Server Types/TCP/IP/status. Passwords are masked and the active
Disconnect/disabled-edit states are checked; reviewed network frame hashes are
pinned. File operations retain 125 redraw-equivalent UI frames. Formatter
transactions pass 48,825 checks and independent fsck, with system-disk fixtures
also checked independently by mtype and fsck. NTFS allocation counts are
compared against an independent ntfscat bitmap, not against the parser itself.

The host-only lane does not qualify an integrated image. The lead still merges
nw1/nw2 UNC/Sharing/browse providers, the fm1 journal and other lane changes,
runs unrestricted leak checks and the full browser download callback replay,
refreshes the stale unified-fork qualification through the canonical pipeline,
and runs the permitted guest acceptance/physical checks. Physical modem/ISP,
standalone DOS boot, actual installed mail providers, cross-lane LAN services
and disk durability are not inferred from host fixtures. No QEMU, systemd
scope, OS image build, commit or diary edit was used for this work.

## Review fix: Briefcase publication and selected folders

The lead's `fx-bc-fm2-review-0424.md` P1 and P2 were each reproduced by a
new regression before changing production code. The P1 injection edits the
destination after its classification read, retaining file size and timestamp.
The P2 fixture changes a nested child and invokes Update on its folder row.
Both failed at the expected assertions on the reviewed working code.

Primary-source checks were repeated against the owner's read-only Resource
Kit `wrkc19_10.htm`, sections “Using Briefcase to Synchronize Files” and
“Updating Files with Briefcase”: automatic updates replace the unchanged
counterpart, while independently changed versions require reconciliation.
The implementation must preserve the observations that established that
counterpart as unchanged. A selected directory identifies its subtree;
discovering new members must preserve that selection boundary. Microsoft's
[SHFILEOPSTRUCTA](https://learn.microsoft.com/en-us/windows/win32/api/shellapi/ns-shellapi-shfileopstructa)
also specifies recursive folder operations as the default. These are behavior
references; they do not establish historical availability of modern APIs.

`bc_inspect` now returns the same source/copy fingerprints and missing-path
states that determine status. Update and explicit conflict choices pass those
values to `bc_copy`, which validates them before staging, checks the streamed
source bytes, and validates both sides again before rename. Already-current
pairs validate both observations and save the classified baseline, rather
than accepting a new source read as a new baseline. Changed observations
return EBUSY with both user files and the persisted baseline intact.

Folder Update captures its relative member before discovery can reallocate
records. Discovery and processing cover only that member and its descendants,
including newly appended nested directories in either direction. A similarly
prefixed sibling remains outside the selection. Unresolved descendants retain
their state while eligible descendants update, matching Update All. Explicit
Use Original/Use Briefcase choices and Split cover the selected subtree.

The related-path audit covered:

| Path | Finding and result |
| --- | --- |
| Automatic Update/All, explicit choices, missing-copy restoration | Fixed: classification fingerprints/absence remain the publication expectations. Regressions cover both directions, source and destination edits, unchanged FAT timestamps, no-op baseline advancement, missing targets and edits during staging. |
| Initial import and new descendants | Fixed the same stale-absence defect: copy publication expects the initial ENOENT; a concurrently created target is preserved. Regressions cover import and descendant discovery in both directions, with unchanged manifests. |
| Import rollback after metadata-save failure | Fixed an analogous stale-cleanup defect: unlink the published file only if its content still matches the published fingerprint. A concurrent editor's new bytes remain as an untracked file, with the original metadata-save error reported. A regression injects the edit while manifest publication fails. Directory rollback uses rmdir, which refuses nonempty directories. |
| Briefcase metadata and Split | Existing owner lock, guarded stale-owner recovery and reload serialize cooperating Briefcase writers. Split removes relationships and never deletes either user copy. No additional content-classification snapshot is consumed. |
| Desktop shortcut and extensible SendTo links | Rechecked against [Microsoft Shell Links](https://learn.microsoft.com/en-us/windows/win32/shell/links). Shortcuts use exclusive new-file creation; providers are resolved for dispatch. There is no automatic Briefcase baseline to refresh from a later observation. |
| Documents, A: and folder-link copies | Reuse ordinary copy jobs and their replacement consent/new-collision prompt. These remain ordinary overwrite operations, not automatic unchanged-counterpart classification. Their existing final check/rename limitation is retained. |
| Native mail draft, selection manifest and Simple MAPI | Rechecked [mail-client registration](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/windowsmapi/adding-your-mail-client-to-the-file-send-menu), [MAPI stub registry settings](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/windowsmapi/mapi32-dll-stub-registry-settings) and [MAPISendMail](https://learn.microsoft.com/en-us/windows/win32/api/mapi/nc-mapi-mapisendmail). New manifests/drafts use exclusive creation; failed drafts are removed, source attachments are never overwritten, native reads retain their metadata/length recheck, and the selected MAPI/native route is revalidated before dispatch. Provider attachment reads remain the provider's responsibility. No Briefcase conflict decision is reused in these paths. |

The VFS still has no atomic compare-and-rename or compare-and-unlink. A
noncooperating writer can race after the final validation and before the
namespace operation; these fixes do not claim to close that existing VFS
window. Native mail's metadata recheck does not promise a multi-file content
snapshot against simultaneous in-place editors.

All new model assertions pass under ASan/UBSan, including temporary-file and
lock cleanup. The real dialog/worker regression updates a selected folder and
discovers its nested child; 131 frames match full redraws and the retained
Briefcase status frame was visually reviewed. The unchanged File Operations
runner then fails at LeakSanitizer's restricted ptrace exit scan. Leak
detection was not disabled. Files model/navigation tests pass; the ABI runner
passes all 3,756 assertions before the same LSan restriction. Native/kernel
i686 compilation and API reference generation pass. Exact commands, logs and
lead follow-ups are in `build/codex/fx-bc-fm2-report.md`.

## Fix round 2: stable Briefcase relationship selection

The P1 in the lead's `fx-bc-fm2-review-0929.md` was reproduced through the
real toolkit and transfer worker before production changes: the sheet showed
`a.txt`, then `b.txt`; another window split `a.txt`; Use Original on the old
`a.txt` row overwrote Briefcase `b.txt` (99 became 55). The retained pre-fix
log is `build/codex/fm2-fix2-p1-before.log`.

The read-only Resource Kit `wrkc19_10.htm`, “Using Briefcase to Synchronize
Files”, “Updating Files with Briefcase” and “Find Original”, was rechecked.
It identifies actions with related files, rather than with list positions.
Decision: retain the displayed relative member, absolute original and
file/directory kind. Copy that relationship into worker-owned operation
storage before dispatch. Under the existing owner lock, reload the manifest
and resolve the same pair; return EBUSY if absent, rebound to another original
or changed in kind. Do this before discovery, content writes or manifest
publication. Compaction can change a pair's row without invalidating it.
The existing baseline is mutable synchronization state, not a relationship
identifier. No persistent format or public ABI change is needed.

The complete row-index audit covered:

| Action | Selection ownership and reload boundary |
| --- | --- |
| Update, Use Original, Use Briefcase, Split | Fixed together: private model API accepts a displayed record instead of an index; worker validates member/original/kind under the lock. Twenty model cases cover removed pairs, source rebinding, kind changes, shifted surviving rows and a manifest change at lock acquisition for all four actions. Files, manifests and lock cleanup are checked. |
| Selected folder and descendant discovery | Selected member is copied before discovery can reallocate records. Import/discovery indices belong to the current locked manifest only; no UI index enters them. Existing recursive and publication-race regressions remain green through their behavior assertions. |
| Update All | Explicit NULL selection processes the current locked manifest; no displayed row is consumed. Existing all/missing/conflict tests remain covered. |
| Status, selection change, Close | List indices address only the owned displayed manifest. The sheet closes before a worker replaces it; Close starts no mutation. |
| Find Original | Uses the copied displayed original path; navigation receives a path before asynchronous listing. A manifest reload cannot substitute another original. |
| Open Briefcase and changed folder field | Uses the captured absolute root, with no row lookup. Editing the root first publishes its own status sheet; it cannot apply the previous sheet's row. |
| Send To > Briefcase / Mail Recipient | `selection_paths` allocates full source paths before worker launch; they remain owned until completion. Add reloads under the Briefcase lock and uses member names; mail drafts/MAPI selection records carry paths, never model row indices. |
| Desktop shortcut, Documents, A: | Source paths are copied; Desktop consumes them synchronously and ordinary jobs own source/destination copies before menu storage is freed. No list reload reinterprets a row. |
| Custom SendTo folder/shortcut/application and provider overrides | Menu IDs address the owned `targets` table, frozen until the popup is dismissed/rebuilt. Destination paths or resolved launch records are consumed synchronously/copied into jobs. Profile/provider names and all attachment/source paths are strings, independent of later directory enumeration. |

Primary online references rechecked for this audit:
[Microsoft Shell Links](https://learn.microsoft.com/en-us/windows/win32/shell/links)
for stored/resolved targets,
[SHFILEOPSTRUCTA](https://learn.microsoft.com/en-us/windows/win32/api/shellapi/ns-shellapi-shfileopstructa)
for path-based source/destination operations, and
[MAPISendMail](https://learn.microsoft.com/en-us/windows/win32/api/mapi/nc-mapi-mapisendmail)
for explicit message/attachment handoff. These support path/relationship
ownership; stable-row validation is the repository decision above, not a
claim that these documents prescribe the implementation.

Final model and real-worker regression assertions pass under ASan/UBSan.
The toolkit replay validates 137 redraw-equivalent frames; the Briefcase
frame was visually reviewed. Their unchanged leak-enabled runners still
exit unsuccessfully at this sandbox's restricted LeakSanitizer thread scan.
Five related Files/Recycle tests pass; the unchanged Simple MAPI helper test
also stops at that scan. ABI verification reports all 3,756 checks passing
before the same failure. No leak detection override was used.

All eight changed `apps/**/*.c` units, three dependency units and native
browser chrome compile with the installed i686/newlib SDK and explicit
`-Wframe-larger-than=4096`, `-Werror`; the SDK preprocessor confirms that
neither ESTALE nor ENOMEDIUM is defined. Stack-usage records confirm every
non-vendored emitted function is at most 3,976 bytes. Existing suppressed
stb decoder functions remain exceptions: PNG parsing 7,712 bytes in app and
fileicon, and thumbnail load 35,096 bytes in app. No exception was added or
expanded here; this does not establish a universal 4 KiB bound for vendored
decoding. Exact commands, stack evidence and remaining lead checks are in
`build/codex/fx-bc-fm2-report.md`. No QEMU or image build was run.

## Fix round 3: creation owns cleanup

The lead's `fx-bc-fm2-review-1036.md` P1 is reproduced separately for native
Mail Recipient and Simple MAPI by fresh-process real-toolkit/worker tests.
Each creates all 128 candidate files with distinct bytes before Send To.
Both reviewed implementations delete candidate 128 and fail the preservation
assertion. Direct creator regressions also fail because errors return a
nonempty output path. Logs are retained under `build/codex/fm2-fix3-*`.

Rechecked the read-only Resource Kit `wrkc19_10.htm` mobile/mail and Briefcase
sections and the directive's Microsoft sources:
[mail-client registration](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/windowsmapi/adding-your-mail-client-to-the-file-send-menu),
[MAPI stub registry settings](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/windowsmapi/mapi32-dll-stub-registry-settings),
[MAPISendMail](https://learn.microsoft.com/en-us/windows/win32/api/mapi/nc-mapi-mapisendmail)
and [Shell Links](https://learn.microsoft.com/en-us/windows/win32/shell/links).
Those establish the existing provider handoff and path-based shell context.
Microsoft's [CreateFile CREATE_NEW contract](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-createfilea)
explicitly fails when a file exists. The native adapter uses O_CREAT|O_EXCL.
Decision from comparing that contract with the repository: a failed exclusive
create confers no ownership, even when its attempted pathname is nonempty.
The modern API reference is not evidence of a historical Win98 algorithm.

Both mail creators must initialize their output to empty and clear it on
all failures. Only a successfully completed exclusive creation transfers a
path to the caller. The worker separately records successful creation before
provider-route revalidation/cancellation; only that success authorizes worker
cleanup. Internal write/sync/close/cancellation failures remain the creator's
cleanup responsibility. A dispatch failure cleans its successfully created
handoff. This supersedes the earlier audit's incomplete assertion that
exclusive creation alone made the mail failure cleanup safe.

The Files-wide create/cleanup audit used rg over all `apps/files` C/header/inc
files and inspected each creation and deletion boundary:

| Paths | Ownership / result |
| --- | --- |
| `fm_mail_draft`, `fm_shell_selection_write`, mail prepare/completion | Fixed output ownership and worker success guard together; failures before creation never unlink a candidate. Creators remove their own partial output once. |
| `fm_write_new`, `op_publish`; Bitmap, shortcut, ShellNew, selection producers | `fm_write_new` returns before unlink if open fails. Publication cleans only after successful write/create. Shortcut and ShellNew callers do not clean error outputs; `files.c` shell-record launch cleanup is guarded by successful write. |
| Ordinary copy/move `begin_file` and job cleanup | Failed exclusive attempts clear `j->temporary`; cleanup sees only successfully opened temporaries. Failed mkdir never reaches Undo's creation marker. |
| `fm_clipboard_save`, `fm_drag_save`, `fm_view_save`, `fm_navigation_save` | Negative descriptor returns or branches bypass cleanup. Successful creation owns the temporary until rename; no error-output cleanup caller. |
| Backup create/restore | Temporary creation returns a descriptor; every cleanup requires fd/output >= 0. Failed mkdir leaves existing directories untouched. |
| Briefcase copy/import/discovery and manifests | Copy returns before cleanup on failed exclusive open; rename follows that owned temporary. Directory rollback runs only after successful mkdir; file import rollback also checks the published fingerprint. Discovery does not remove failed creations. `bc_save` uses `op_publish`. |
| Recycle policy and INFO2 publication | Found another ownership violation: `rb_publish` deleted the reserved temporary before trying exclusive creation. Policy publication is not protected by the bin owner lock. Replace this blind crash-leftover deletion with bounded exclusive alternate names, preserving occupied candidates. A regression with existing policy and INFO2 temporaries fails on reviewed code. |
| Recycle/Undo/Briefcase locks | Release requires acquired/locked state or follows successful lock acquisition. Stale-owner recovery is a separate explicit guarded operation after owner validation; it is not failed-create cleanup. Invalid/incomplete recovery records follow the existing broker recovery contract. |
| Recycle legacy migration, quota eviction, permanent delete and Disk Cleanup | Explicit removal/migration operations on selected or validated records, not rollback of a failed creation. |
| Recycle Undo return | Creation marker follows successful publication/mkdir; abort validates captured dev/ino when available. No failed exclusive attempt sets the marker. The previously documented final namespace race remains. |
| Find People and Dial-Up connection publication | mkstemp failure returns/bypasses unlink; write/sync/close/rename cleanup occurs only inside successful descriptor scope. Profile locks retain their existing library contract. |
| System-disk preparation, format and disk copy | Sector/image-buffer operations have no pathname creation/unlink rollback. Cancellation uses the existing medium-generation and format ownership contracts. |
| Search, thumbnails, properties and VFS adapter | Read-only opens or pass-through callbacks; no additional create-then-cleanup path. |

No public ABI/SDK declaration, vendor component or panic path is introduced.
Existing noncooperating-writer races between a final check and namespace
mutation remain; exclusive-create ownership is not an atomic compare/unlink.

Final Round 3 model checks pass under ASan/UBSan, including 32 occupied
Recycle publication candidates and alternate-write cleanup. Both final
native/MAPI worker replays preserve all 128 actual occupied candidates,
retry at candidate 129, preserve a competing file created during failed
partial cleanup (one unlink only), and remove their owned output on launch
failure. Each validates 23 frames against a full redraw; six new error
frames were visually reviewed. The existing full Files UI replay validates
137 frames. The unchanged leak-enabled runners then fail at this sandbox's
restricted LeakSanitizer thread scan, so full leak qualification is pending.

The related ten-test run gives eight passes, one existing explicit sanitizer
sandbox skip and one Simple MAPI helper failure at the same LSan scan.
Recycle service/UI/capacity and golden frames, Files model/navigation/transfer,
Backup and native/Win32 interop pass. All 3,756 ABI assertions pass before
the restricted scan; API regeneration succeeds. Twelve native and six kernel
units compile as ELF32/i386 using the installed i686/newlib SDK, including
explicit 4 KiB frame diagnostics for native code. Emitted non-vendored native
frames are at most 3,976 bytes; the previously documented stb exemptions are
unchanged. Exact commands, retained pre-fix failures, final logs and lead
follow-ups are in `build/codex/fx-bc-fm2-report.md`. No ABI/public SDK record
was added in this round, no sanitizer policy was weakened, and no guest or
image work was run.
