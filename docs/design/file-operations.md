# File operations and launching (G8)

## Selection and folder-window modifiers (fx-shell-gaps1, part A)

The current tree already implements desktop/Files marquee selection, Ctrl
toggles, Shift ranges, Ctrl+A, selection-wide operations and Files drag
scrolling. DT-4 and FM-19 inventory descriptions predate that implementation.
This audit retains those paths and adds Space toggling, modifier-aware desktop
Home/End, desktop marquee scrolling across overflowing columns and FM-38.
The desktop wait policy schedules the 50 ms scroll deadline only while an
active marquee can scroll at an edge; stationary bands elsewhere stay idle.

Primary references checked before implementation:

- The owner's Windows 98 Resource Kit, local `wrkappg_1.htm`, keyboard/mouse
  tables: Ctrl+A, Ctrl+arrows and Shift+Close (folder plus parents). Its
  Ctrl+double-click paragraph describes toggling the window-opening behavior;
  the directive explicitly requires always opening a new window instead.
- Microsoft's [List-View overview](https://learn.microsoft.com/en-us/windows/win32/controls/list-view-controls-overview)
  separates focus and selection state, and describes the view layouts.
  [List-view interaction](https://learn.microsoft.com/en-us/windows/win32/uxguide/ctrl-list-views)
  describes extended selection. Modern platform listings are not evidence of
  Windows 98 availability.
- Palle Gronbek, *Get going with Windows 98* (KnowWare, 1999),
  [publisher's manual](https://knowware.dk/down/get-going-with-windows-98.pdf),
  printed pp. 42–43: empty-space marquee, Shift range, Ctrl+A and Ctrl-click.
- Microsoft's [DoDragDrop](https://learn.microsoft.com/en-us/windows/win32/api/ole2/nf-ole2-dodragdrop),
  [IDropTarget](https://learn.microsoft.com/en-us/windows/win32/api/oleidl/nn-oleidl-idroptarget)
  and [image dragging](https://learn.microsoft.com/en-us/windows/win32/controls/drag-an-image)
  were checked for the boundary with the existing drag code. Part A retains
  the existing drag protocol and selection snapshots; part B owns drag changes.

Folder identity is independent of the translated/truncated window caption.
Files publishes its canonical folder in bounded, ordered v2 path chunks;
only a desktop-launched Files client may publish or request a new folder window.
An incomplete publication has no valid identity. Search and Recycle Bin windows
clear that identity.
Shift+caption-Close requests ordinary asynchronous closes for the current
window and strict ancestor-folder windows, including Computer. Siblings,
descendants, duplicate windows of the current folder and unrelated programs
remain open. Every window keeps its own cancellation/cleanup contract.
Ctrl+double-click sends the same bounded path chunks to the ordinary Files
launcher, preserving the current window and reporting immediate/deferred launch
errors through the existing Files dialog. This avoids the older single-message
LAUNCH argument limit without truncating paths. Folder identity and pending
open requests use separate storage; a partial open cannot change that identity.
No kernel ABI or new panic path is needed.

## Files navigation and views (fx-files-nav)

Research checked against the current Files controller before implementation:

- The owner's Windows 98 Resource Kit `wrkappg_1.htm`, “Shortcuts in
  Windows Explorer”, specifies F4 for the address combo, Backspace for the
  parent folder and Ctrl+Z for Undo. `wrkc25_3.htm` describes extension-based
  file associations. These local reference texts are not redistributed.
- Microsoft's [history versus autocomplete explanation](https://devblogs.microsoft.com/oldnewthing/20050620-36/?p=35273)
  distinguishes previously entered locations from filesystem suggestions.
  Use separate lists: a per-user, 25-location MRU and prefix-filtered paths.
- Microsoft [ITravelLog::GetTravelEntry](https://learn.microsoft.com/en-us/windows/win32/api/shdeprecated/nf-shdeprecated-itravellog-gettravelentry)
  and [ITravelLog::Travel](https://learn.microsoft.com/en-us/windows/win32/api/shdeprecated/nf-shdeprecated-itravellog-travel)
  describe relative history entries and signed-distance navigation. Reuse the
  model's history cursor rather than replaying visits as new navigations.
- Microsoft [FOLDERFLAGS](https://learn.microsoft.com/en-us/windows/win32/api/shobjidl_core/ne-shobjidl_core-folderflags)
  describes automatic arrangement; [LVM_ARRANGE](https://learn.microsoft.com/en-us/windows/win32/controls/lvm-arrange)
  specifies snapping icons to the nearest grid position. Auto Arrange is a
  saved folder preference; Line Up is a one-shot command in icon views.
- Microsoft [HDN_DIVIDERDBLCLICK](https://learn.microsoft.com/en-us/windows/win32/controls/hdn-dividerdblclick)
  and [LVM_SETCOLUMNWIDTH](https://learn.microsoft.com/en-us/windows/win32/controls/lvm-setcolumnwidth)
  specify divider double-click notification and content auto-sizing. Measure
  all entries in the current filtered listing, including icon/name padding.
- Palle Gronbek's contemporary *Get going with Windows 98* (KnowWare,
  1999), [publisher's manual](https://knowware.dk/down/get-going-with-windows-98.pdf),
  pp. 14, 36 and 39, describes Line Up's invisible grid, column-heading
  sorting and Undo. The publisher's full PDF was consulted.

Current Microsoft API pages document modern supported platforms; they are
used for control semantics, not as proof of Windows 98 platform availability.
Back/Forward list selection moves the existing history cursor by the chosen
distance without appending a new visit or discarding forward entries. A new
navigation after Back still truncates the forward stack. Extension changes
require Yes/No confirmation only for a file whose extension is displayed;
case-only extension changes do not prompt. The directive supplies the warning
wording. No kernel ABI or desktop message is added. The public toolkit gains
`du_icon_position` and two appended `du_widget` members (icon positions and
editable-combo suggestion mode); the ABI oracle checks their layout and the
generated SDK reference includes them. Native toolkit clients are rebuilt
with the updated header and library.

The existing toolkit has no cascading submenus: View / Arrange Icons opens
the same kind of second popup used by the existing shell operations. It offers
Name, Type, Size, Date and Auto Arrange. Details widths and Auto Arrange are
kept separately for each canonical folder and search view, bounded to 64
views. History is newest first with case-insensitive deduplication. State
lives in the active profile's `Application Data/CiukiOS/Files/navigation.dat`;
profile-less sessions use `/system/settings/files.navigation`. Publication
uses exclusive temporary creation, complete writes, sync, close and rename;
malformed records are rejected before changing the loaded state. Read-only
storage keeps the current window's state and reports that it was not saved.
Filesystem suggestions include folders and files. Accepting a file uses the
existing shell/document launcher while retaining the current folder; an
unselected suggestion never overrides an explicitly typed folder on Enter.
Close waits asynchronously for outstanding preference publication.
Storage, completion enumeration and Undo availability reads run on the Files
worker, with revision checks before publication. No new worker thread or
kernel service is added.

Manual icon coordinates belong to the current listing. Turning Auto Arrange
on compacts them in sort order; Line Up snaps them once without changing the
toggle. The saved preference survives navigation and reopening; manual pixel
coordinates are not a new persistent desktop-layout format. Map Network
Drive and Disconnect remain absent: no mapping/file-sharing service exists in
this source state (FM-36 / NW-12).

## Navigation/desktop merge integration (fx-files-nav-merge)

The merge retains the Microsoft [list-view ordering and placement distinction](https://learn.microsoft.com/en-us/windows/win32/controls/list-view-window-styles):
Files and desktop share the stable merge sort and ordinary entry-key comparator in
`apps/files/entry_order.h` (name, size, registered type, modification date,
then case-sensitive name for a deterministic tie). Files keeps its Details
column numbering; desktop maps its persisted Name/Type/Size/Date keys to it.
The same sorter orders desktop placement indices while preserving their action
and filesystem identities. The desktop retains fixed system-icon precedence
and column-major placement;
Files retains row-major placement and its search/Recycle Bin keys. Their
placement and persistence operate on different view records and stay local.
The shared comparator performs no allocation or I/O. The shared sort allocates
its temporary buffer before changing the array; allocation failure is
recoverable and leaves the array untouched. No ABI record is added.
Microsoft's [Line Up contract](https://learn.microsoft.com/en-us/windows/win32/controls/lvm-arrange)
still distinguishes one-shot grid snapping from persistent Auto Arrange.

The worker snapshot carries both namespace display names and navigation
preferences. Publishing either must preserve the other. Typed addresses and
combo selections both resolve the current Computer/Documents display names
to their stable namespace paths before address resolution; the MRU stores
paths, so a later caption rename cannot invalidate a history entry. File
addresses continue through the existing file launcher and Back/Forward keeps
the signed history movement described by [ITravelLog::Travel](https://learn.microsoft.com/en-us/windows/win32/api/shdeprecated/nf-shdeprecated-itravellog-travel).
The local Resource Kit `wrkappg_1.htm` confirms F2, F4 and Ctrl+Z; namespace
labels continue to follow [SetNameOf capability semantics](https://learn.microsoft.com/en-us/windows/win32/api/shobjidl_core/nf-shobjidl_core-ishellfolder-setnameof).

## Reference behaviour and implementation decision

The Windows 98 Resource Kit, `wrkc25_3.htm` (Associating File Types with
Applications; Customizing the New Shortcut Menu), describes extension →
ProgID associations in HKCR, editable verb commands and registry ShellNew
templates. `wrkappg_1.htm` specifies Ctrl+Z Undo and Ctrl+Shift drag to create
a shortcut. `wrkc19_10.htm` describes extending Send To by adding an object
to the user's SendTo folder. `wrkc10_5.htm` describes restoring deleted
objects from the Recycle Bin. These pages were consulted in the owner's
read-only Resource Kit extraction; their contents are not redistributed.

Primary online references consulted before implementation:

- [Shell Links](https://learn.microsoft.com/en-us/windows/win32/shell/links)
  specifies Create Shortcut, folder/document targets and link activation.
- [MS-SHLLINK structures](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-shllink/747629b3-b5be-452a-8101-b9a2ec49978c)
  defines the header, optional ID list, LinkInfo and counted StringData.
- [Wine upstream PIF structures and reader](https://github.com/wine-mirror/wine/blob/master/programs/winevdm/winevdm.c)
  documents the standard PIF fields and the WINDOWS 386 argument override.
  Only its file-layout definitions inform this parser; DOS sessions continue
  to use CiukiOS V86, not Windows NT NTVDM. No Wine code is copied.
- [File Types](https://learn.microsoft.com/en-us/windows/win32/shell/fa-file-types)
  defines extension keys, ProgIDs, descriptions and their common registry.
- [File Types and File Associations](https://learn.microsoft.com/en-us/windows/win32/shell/fa-intro)
  and [Context Menu Handlers](https://learn.microsoft.com/en-us/windows/win32/shell/context-menu-handlers)
  describe verbs and the default action.
- [FILETYPEATTRIBUTEFLAGS](https://learn.microsoft.com/en-us/windows/win32/api/shlwapi/ne-shlwapi-filetypeattributeflags)
  defines EditFlags and FTA_OpenIsSafe (0x10000); the download confirmation
  checkbox preserves every other flag and edits this bit in shared HKCR.
- [Managing the File System](https://learn.microsoft.com/en-us/windows/win32/shell/manage)
  and [SHFILEOPSTRUCT](https://learn.microsoft.com/en-us/windows/win32/api/shellapi/ns-shellapi-shfileopstructa)
  describe copy/move/rename/delete and FOF_ALLOWUNDO.
- [SHBrowseForFolder](https://learn.microsoft.com/en-us/windows/win32/api/shlobj_core/nf-shlobj_core-shbrowseforfoldera)
  describes choosing a destination folder and cancellation without an operation.

CiukiOS already writes CIUKLNK3 through IShellLink and already has a per-volume
Recycle Bin. G8 reuses these formats and the existing transfer worker. No
kernel syscall, SDK record or desktop message number is needed. Native file
associations use the existing w32srv HKCR RPC, not a second native registry.
The catalogue remains a fallback for built-in accessories when no extension
registration exists. A registered but invalid command is an error, not a
reason to silently choose another application.

Expected behaviour:

- One shared, persistent last-operation Undo covers rename, completed copy,
  move and recycled delete, including multiple selected items and operations
  started from either Files or the desktop. Permanent deletion is not undoable.
  A conflicting destination or changed copied object is refused. Replacement
  and merged-directory transfers must never make Undo remove pre-existing data.
- Copy To and Move To choose a directory, then use the ordinary progress,
  replacement, cancellation and error handling. Send To copies to folders,
  creates a desktop shortcut, or opens a selected user SendTo application with
  the source as an argument. Unavailable mail/Briefcase providers are reported.
- Create Shortcut, Paste Shortcut, New Shortcut and link drops write the same
  bounded CIUKLNK3 records that the existing Win32 IShellLink writer uses.
  New Bitmap writes a valid white 24-bit BMP. Native links can target programs,
  documents and folders. Bounded MS-SHLLINK parsing accepts local LinkInfo and
  relative-path StringData; unsupported network/PIDL-only targets are errors.
- Folder Options / File Types edits the shared HKCR description, icon, verbs,
  default verb and download-confirmation attribute. Open With can be used once
  or persist the extension association with Always use this program. ShellNew
  registered templates appear alongside Folder, Text, Bitmap and Shortcut.
- One resolver handles native ELF, PE, DOS EXE/COM/BAT, PIF targets, links,
  folders and associated documents. Existing DOS VM and native launcher
  authority stay with the desktop. G9 can call the same shell entry point.
  Link recursion, command expansion, file sizes and arguments are bounded;
  malformed data produces a normal error, never a panic.

Host evidence and exact implementation limits are recorded in
`build/codex/g8-report.md`. Rendering events are listed in the fx-15 table.

## Integration boundaries

The G6/G8 merge retains the separate View / Folder Options preferences and
File Types editor, and selects the Properties worker callback without
overwriting the Undo worker callback. Both operate on the existing transfer
worker. The merge rechecked the Microsoft
[file-management reference](https://learn.microsoft.com/en-us/windows/win32/shell/manage)
and [file-type registration reference](https://learn.microsoft.com/en-us/windows/win32/shell/fa-file-types):
G8 keeps its existing transfer inverses and shared HKCR associations alongside
G6 metadata and display preferences; no additional syscall or message is needed.

The shared resolver is `fm_launch_resolve(fs, path, verb, record)` in
`apps/files/model.c` (`operations.inc`). The desktop's `open_path` callback
queues it on the existing shortcut worker and also accepts HTTP(S) URLs.
G9 can use this entry point; Run UI/history/Browse remain G9 work. Files
uses the existing DESK_LAUNCH envelope with the internal name `shell-open`.
An unassociated document opens the same Files Open With dialog; a shortcut
uses its resolved document target. Only a desktop-authenticated Files client
may send this request, and shutdown
rejects it. No opcode or syscall is added. Per-launch records with arguments
use a private, exclusive CIUKLNK3 hand-off, consumed by the same worker.

Copy/Move/Send To from multiple desktop icons use exclusive CIUKSEL1 selection
files. They do not overwrite either clipboard or drag data, and Files removes
the manifest after reading it. The selected names are applied only after its
initial directory scan publishes. A failed process launch can leave a small
handoff file under `/system/settings`; automatic orphan cleanup is not supplied.

Fresh Win32 hives register native text, image and audio types through the same
HKCR entries Windows applications read. Existing hives keep their application
changes. The old exact `txtfile` default `ciuknote.exe "%1"` resolves to the
native CiukNote launcher; arbitrary relative or malformed commands are errors.
The download checkbox stores shared HKCR EditFlags. The browser now reads
FTA_OpenIsSafe and FTA_AlwaysUnsafe before activating a completed download;
unknown registrations and registry errors retain confirmation.

The user SendTo folder is `<USERPROFILE>/SendTo` in an authenticated profile
session, matching Win32 CSIDL_SENDTO, with `/Documents/SendTo` as the historical
fallback. Native folder, application and
shortcut destinations work, as do Desktop (shortcut), My Documents and A:.
Installed `Mail Recipient.lnk` and `Briefcase.lnk` replace those built-in
provider items and receive the entire selected path list. The built-in Mail
Recipient uses the registered default mail client: a native compose command
receives an unsent MIME draft, or its Windows Simple MAPI DLL receives actual
attachment descriptors through the private PE helper. Briefcase retains real
source/copy relationships and reconciles them as described below. Missing mail
clients report an optional-provider error. Shortcut suffixes are hidden
in the menu; the active profile never enumerates the historical shared folder.

fx-bc fm2 also adds Remove to File Types. It removes only an extension's
default mapping, keeping its ShellNew values and a ProgID shared with other
extensions. Editing a different extension starts an independent ProgID and
does not overwrite the previously loaded type. Next Type skips extensions
whose association has been removed. The UI rejects oversized extensions and
commands instead of silently truncating them.

Undo is one shared last-operation journal. Replacements, directory merges,
permanent deletion, and skipped/kept or partial trees have no inverse; complete
independent roots in the same batch can still be undone. Undo Copy checks descendants and contents
on the transfer worker before removing anything; changed copies are refused.
Rename, move and restore check identity, allowing edits to travel with the item.
The fx-os-session launch path snapshots an explicit native child cwd without
changing the desktop cwd and accepts the native argument-vector bound. DOS
shortcuts carry executable, argument tail and cwd separately, resolve actual
FAT short aliases, map host C: to guest D: and the first mounted removable
volume to guest E:, and verify the guest CDS before typing the executable.
The native profile identity is the original executable path, including spaces,
separate from both FAT aliases and the mapped guest executable. Files Properties
and DOS startup share that key. Alias/cwd/media metadata is prepared on the
worker before it publishes startup values to the desktop thread.
The guest shell's 254-character input and 126-byte external tail (including
its leading space) remain real limits. Older command/profile launches retain
their own bounds. See [session validation](../validation/fx-os-session.md).
CIUKLNK4 stores local target identity alongside the existing name; CIUKLNK3
remains readable. The worker's local search is bounded and cancellable.
Explicit records naming a nested link use that same worker and repair UI.
Missing, ambiguous and incomplete searches refuse execution. A repaired path
requires user acceptance in a Repair Shortcut question. Acceptance re-reads the
shortcut to reject stale edits, then persists the repaired target and refreshed
identity through a synced temporary file and atomic rename before launching.
Cancellation, ambiguity and incomplete searches leave it untouched. Search stays
on the original volume; NTFS distributed tracking is outside this contract.
PIF memory/video policy is applied by the program-profile subsystem. Non-ASCII
ANSI-link code pages remain outside G8.

## fx-bc fm2 round 2 object contracts

Recycle Restore and drag-out now retain each root's complete 280-byte INFO2
record in the private CIUKUND3 ten-level Undo journal. Their inverse moves the item back
and restores its original path, index, drive, deletion FILETIME and recorded
size. Both former CIUKUND2 layouts (fm1 stack and fm2 metadata-bearing single
level) and legacy CIUKUNDO remain readable. Partial inverses replace only the
newest level with unfinished entries; earlier levels remain available.
The inverse worker retains its journal
while it runs; failed, skipped and replacement transfers preserve existing
data and do not claim a successful inverse.

File Types edits Open/Edit/Print DDE command, application, topic and ifexec
through shared HKCR. The native resolver launches the private assocopen.exe
helper, which uses the same Win32 ShellExecute implementation as Windows
applications. An existing server receives DDE execution before any process
launch; a new server receives ifexec after bounded discovery. Generic DDEML
and raw WM_DDE servers execute in the receiving process with local handles.
Original PROGMAN behavior remains. Default verb lookup uses the registered
default, Open, then the first registered verb. Native and Win32 file icons
use extension DefaultIcon overrides before ProgID DefaultIcon, including
quoted paths, resource indices and %1. Save/Remove/Refresh invalidate the
native cache while retaining pixels still used by a painting reader.

Briefcase stores a bounded .ciuki-briefcase manifest of relative members,
original paths and content fingerprints. Status, Update, Update All, Find
Original, Open Original and Split operate on these relationships. Update
copies the changed version only when its counterpart is unchanged; both
changed requires an explicit Use Original or Use Briefcase choice. Missing
and inaccessible partners remain relationships, and deletion never silently
propagates. Recursive updates discover new descendants on either side.
Updating a selected folder covers its existing and newly discovered subtree,
with path-component boundaries preserving unrelated selections. Unresolved
descendants retain their status while other eligible descendants update.
Split removes relationships while preserving both copies. Publication uses
the existing worker, synced temporary files, destination rechecks and rename.
The source and destination content fingerprints (including a missing target)
used for classification remain the expected values through publication;
later reads only validate them. Already-current pairs revalidate both sides
before saving that classified baseline. Imports and new descendants retain
their initial missing-target observation, and failed import metadata saves
remove only an unchanged published copy.
An owner-identity lock serializes updates of the same Briefcase. The VFS has
no conditional rename, so the final check and rename retain the same small
concurrent-editor window as ordinary file replacements.
Row actions pass an owned copy of the displayed relationship's relative
member, original path and file/directory kind to the worker. After acquiring
the owner lock and reloading the manifest, the worker resolves that identity
again; a removed or rebound relationship returns EBUSY before discovery,
copying or metadata publication. A relationship shifted by another window's
Split still resolves to itself. UI row numbers never identify worker targets.
Update All deliberately selects all current relationships under the lock.
Find Original retains the displayed original path; Open Briefcase retains
the displayed folder. Changing that folder first loads its status sheet.

Mail Recipient resolves HKCU then HKLM Software\\Clients\\Mail. Native
compose/open commands containing a draft placeholder receive multipart MIME
with actual base64 bytes, X-Unsent and RFC 2231 UTF-8 filenames. DLLPath-only
Windows clients receive the private sendmail.exe helper's Simple MAPI
MAPISendMail invocation with MAPI_DIALOG | MAPI_LOGON_UI and all selected
file paths. The provider owns composition, logon and transmission. The
helper bounds and consumes the selection manifest, verifies PE32 descriptor
layouts, maps native mounted paths to DOS drives, and refuses lossy ANSI
conversion rather than attaching another file. Cancel, missing provider,
unsupported API and attachment errors remain distinct. No send is claimed
merely because the handoff succeeded.
Draft/selection creators return an empty output on every failure; only a
completed exclusive creation transfers ownership to the worker. The worker
cleans that output on subsequent cancellation, provider-route change or
launch failure. It never unlinks a failed exclusive-create candidate or
repeats the creator's partial-output cleanup. Recycle policy/INFO2 publication
also preserves occupied temporary names and tries bounded exclusive alternates.

Research and host evidence: [fx-bc fm2 validation](../validation/fx-bc-fm2.md).
An exclusive journal file lock serializes recording jobs, rename publication
and inverse execution across processes. Destroying a cancelled worker releases
its lock. `files.undo.lck` records the owner's PID and 64-bit process start
tick from the existing `PROC_LIST` ABI. A missing/zombie owner or a different
start tick is stale; recovery discards the journal before removing the lock,
so an interrupted batch is never replayed. Live and stopping owners retain
their lock regardless of age. Failed process queries refuse recovery.
The existing broker `PROFILE_ACQUIRE`/`PROFILE_RELEASE` lease guards only the
short inspect/recover/create transaction; it prevents competing stale-lock
removers and partially published owner records. It is released before any
transfer or Recycle Bin locking and is itself released on client death.
At desktop bootstrap the existing links worker checks Undo and Recycle Bin
locks before discovery; storage and process-owner queries never run on the
desktop event loop. Desktop crash recovery can preserve clients, so bootstrap
uses the contenders' PID and full 64-bit start-tick check. It removes a lock
only after proving its recorded owner dead (absent/zombie or a different start
identity). Live and stopping owners keep their locks, and an owned Undo journal
is preserved with its lock. Failed owner queries preserve both. Bootstrap also
leaves incomplete or unidentifiable owner records for contender-side recovery;
it does not infer death from their age or from desktop restart. Without a lock,
bootstrap clears the previous Undo journal under the broker guard. Linux model
replays use a process-local atomic guard; the target adapter and broker guard
have a separate host fixture.

The lead's fx-os-fileops follow-up specifies Windows 98 Explorer's
session-lifetime Undo and its loss when Explorer dies. This is the recovery
policy authority; the Resource Kit `wrkappg_1.htm` only establishes Ctrl+Z
as Undo. Rechecked primary sources are the owner's read-only
`wrkc10_5.htm` (per-drive percentage capacity), Microsoft's
[File Types](https://learn.microsoft.com/en-us/windows/win32/shell/fa-file-types)
and [Shell verbs](https://learn.microsoft.com/en-us/windows/win32/shell/context).
The existing kernel implementation publishes `ciuki_proc_record.start_tick`
in `proc_list_snapshot`; it does not recycle PIDs within a boot. No ABI change
is needed. The start tick distinguishes a reused PID within a session.
Bootstrap cannot assume that a matching owner identity belongs to a previous
boot; it preserves that lock until the shared owner check proves death.
The existing native launcher retains its six-argument and working-directory
restrictions. DOS autorun retains its 96-character printable command bound;
DOS cwd differing from the executable's folder is rejected. PIF memory/video
policy and non-ASCII ANSI-link code pages are not implemented by G8.

### Known limitation for 1.0.0-beta.1: broker restart during stale takeover

The lead accepts review P1 #2 as a known limitation for 1.0.0-beta.1. If
`w32srv` restarts after contender A proves an owner dead but before A unlinks
that lock, its in-memory guard lease disappears. Contender B can acquire the
replacement broker's guard and publish a live lock; A can then unlink B's lock
and allow simultaneous INFO2 writers, losing restore records. This affects
native and Win32 stale-lock takeover, including the startup recovery check.
The host `flock` guard retains exclusion across broker restart and does not
qualify this boundary. This follow-up changes no broker, ABI, syscall or
filesystem write path; closing this race requires a separate directive.

The bootstrap policy follows the lead's surviving-client crash-restart
contract. The Resource Kit and Microsoft sources cited above establish the
Recycle Bin, Undo and registered-command behavior; they do not specify
CiukiOS lock ownership or broker-restart atomicity. Host regression evidence
checks a surviving Win32 client paused during a bin scan: bootstrap preserves
the exact owner record and INFO2, excludes a contender, and both later deletes
retain usable restore records and original file bytes. A separate worker
replay blocks startup storage while event-loop snapshot reads remain bounded.

## G7/G8 results-view integration

The integration rechecked Microsoft's [Windows 95/98 Find instructions
(Q133717)](https://jeffpar.github.io/kbarchive/kb/133/Q133717/),
[Managing the File System](https://learn.microsoft.com/en-us/windows/win32/shell/manage)
and [File Types](https://learn.microsoft.com/en-us/windows/win32/shell/fa-file-types).
Find results identify objects in their original directories; association and
file-operation services remain the shared G8 services. Tools > Find, F3 and
In Folder coexist with Undo, Copy To / Move To, Send To and Open With.
Rename Undo records the result's actual parent. Create Shortcut beside a
selected result uses that result's parent, including selections spanning
folders. New and background Paste Shortcut are disabled in results because
there is no destination directory. Registered type descriptions are populated
before sorting search results. The combined `files_search_test.c` exercises
these boundaries, including duplicate basenames, without changing public ABI.
G7 retains its shell action number and G8's Files action follows it.


## Drag and drop audit (fx-shell-gaps1 part B, 2026-10-29)

Primary references checked before implementation:

- The local Windows 98 Resource Kit `wrkappg_1.htm`, “Shortcuts for Objects,
  Folders, and Windows Explorer”, specifies Ctrl for copy and Ctrl+Shift for
  a shortcut while dragging. The private extraction is read only and is not
  redistributed.
- Palle Gronbek, *Get going with Windows 98* (KnowWare, 1999),
  [publisher's manual](https://knowware.dk/down/get-going-with-windows-98.pdf),
  printed pp. 26, 40 and 51: right dragging offers Copy Here and Create
  Shortcut(s) Here; moving within a drive is the ordinary left-drag default.
- Microsoft [DoDragDrop](https://learn.microsoft.com/en-us/windows/win32/api/ole2/nf-ole2-dodragdrop)
  and [IDropTarget::DragEnter](https://learn.microsoft.com/en-us/windows/win32/api/oleidl/nf-oleidl-idroptarget-dragenter)
  specify source-allowed effects, target negotiation, feedback and cancellation.
- Microsoft [List-View Controls](https://learn.microsoft.com/en-us/windows/win32/controls/list-view-controls-overview)
  and [How to Drag an Image](https://learn.microsoft.com/en-us/windows/win32/controls/drag-an-image)
  describe drag notifications, target feedback, scrolling and drag images.
- Microsoft [Handling Shell Data Transfer Scenarios](https://learn.microsoft.com/en-us/windows/win32/shell/datascenarios)
  describes conventional moves as copy followed by source deletion, including
  the special Recycle Bin target. Modern API support tables are not evidence
  of Windows 98 availability.

The current implementation already has the fx-19 right-drag menu, ghosted
Tango images, copy/link/forbidden cursors, target highlights, timed Files
edge scrolling, tree expansion and Esc cancellation. DD-3/DD-4/DD-7 inventory
entries were stale. Extend these paths rather than introduce another drag
loop or change Win32 DoDragDrop. Right drags negotiate the unmodified effect
through the actual target, including Files on another volume and the Recycle
Bin; the desktop must not infer the destination volume from its own root.

After one second over an accepted folder, Files navigates into a list/Places
folder and expands a tree folder; hovering a desktop folder opens Files once
per hover. A refused target never opens. Hover identity includes the widget
and destination path, so refreshed row numbers cannot open another folder.

A published move copy is retained if source deletion fails. Preserve the
existing transfer semantics and clipboard/Undo safeguards. Record each kept
original and show a separate named warning when the previous warning is
acknowledged, so bounded dialogs do not silently omit later names. Allocation
failure preserves both copies and the existing first-item/count warning.

## FM-1: Files thumbnails

Research for fx-thumbnails (2026-10-29): the Windows 98 Resource Kit,
`wrkc06_2.htm` (Office 97 integration), describes enabling thumbnail view
through a folder's Properties; `wrkc20_3.htm` (Favorites) documents the
background View > Thumbnails command. Microsoft's
[Explorer extension article](https://learn.microsoft.com/en-us/archive/msdn-magazine/2000/june/more-windows-2000-ui-goodies-extending-explorer-views-by-customizing-hypertext-template-files)
confirms IExtractImage thumbnail extensions also work on Windows 98 and
explains the later IExtractImage2 timestamp invalidation improvement.
The [IThumbnailCache documentation](https://learn.microsoft.com/en-us/windows/win32/api/thumbcache/nn-thumbcache-ithumbnailcache)
explicitly describes XP's per-folder Thumbs.db and Vista's global cache;
it does not establish Windows 98's exact cache implementation. Neither
Resource Kit passage establishes the 96 px default. The 96 x 96 cell size
and memory-only cache are therefore the directive's product requirements,
not measurements inferred from those later APIs. Web view stays out of scope.

Files appends DU_THUMBS to the existing view enum. Each 96 x 96 cell has a
centred, aspect-preserving preview within a 64 x 64 area and two label lines
below it; a pending/failed picture uses its existing 32 px file icon. Program
icons continue through the existing extracted-icon path. Grid selection,
arrows, dragging, marquee and scrolling use the Large Icons machinery.

Image reads and decoding run as low-priority work on the existing scan worker,
after directory publication. The UI owns a 64-entry memory cache (including
negative results), keyed by resolved entry path, file size and modification
time. Only visible pictures are requested, one outstanding request per window;
LRU eviction preserves entries in the current visible working set. Results
carry their original key, so a stale completion cannot replace another file's
preview. No Thumbs.db is read or written. Closing joins the worker before
freeing either pending results or cached pixels.

The already-vendored [stb_image 2.30 source](https://github.com/nothings/stb/blob/master/stb_image.h)
supports PNG, JPEG, BMP and GIF (first frame). A private static instance avoids
exporting stb symbols. Files accepts at most 4 MiB compressed input, 2,097,152
decoded pixels (a 1600 x 1200 photograph or the 1448 x 1086 wallpapers; raised
from 1,048,576 after the 2026-10-29 QEMU session showed no wallpaper previews),
4096 pixels per side and 8 MiB plus 64 KiB per decoder allocation (the RGBA
image, including PNG inflate growth). Short reads, errors, changed metadata and malformed or
oversized images retain the placeholder. These are preview limits, not limits
on opening the file in its associated application. The scan worker's existing
1 MiB default stack accommodates stb's GIF state; the decoder runs at shallow
depth. Host tests cover bounds and asynchronous publication; guest/hardware
qualification belongs to the lead.

## fx-os-fileops policy and safety

Primary sources checked before implementation:

- Windows 98 Resource Kit, local `wrkc10_5.htm`, “Managing the Recycle Bin
  to Free Disk Space”: recycled objects still occupy disk space; the percentage
  limit can be configured independently for each drive. `wrkappg_1.htm`
  identifies Ctrl+Z as Undo. These passages do not establish overwrite recovery.
- Microsoft [File Types](https://learn.microsoft.com/en-us/windows/win32/shell/fa-file-types)
  and [Shell verbs](https://learn.microsoft.com/en-us/windows/win32/shell/context):
  extension-to-ProgID registration and verb command strings, including quoted `%1`.
- [Registry value types](https://learn.microsoft.com/en-us/windows/win32/sysinfo/registry-value-types)
  and [ExpandEnvironmentStrings](https://learn.microsoft.com/en-us/windows/win32/api/processenv/nf-processenv-expandenvironmentstringsa):
  expand REG_EXPAND_SZ using the current user's environment, case-insensitively;
  preserve unknown variables. Expand before substituting file arguments.
- [GetDiskFreeSpaceEx](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-getdiskfreespaceexa):
  preserve the full 64-bit capacity; free space is not volume capacity.

Implementation decisions: query the existing disk transport instead of assuming
512 MiB. Refuse an individually oversized object without deleting it. Trim by
oldest deletion time, then lowest INFO2 index, on both native and Win32 paths.
Journal publication and inverse execution share an exclusive filesystem lock.
Only complete independent roots without replacements, merges, skipped descendants
or kept originals contribute inverses. Permanent deletion and overwritten content
remain non-undoable. Changed copies and conflicting original paths still refuse
Undo. DDE and overwritten-content recovery remain outside this contract.
## Explorer navigation surface (fx-os-filesnav)

Research before implementation: the owner's Windows 98 Resource Kit,
`wrkappg_1.htm` lines 213, 244–253, specifies F6 pane cycling, keypad +
(expand selection), minus (collapse selection), and * (expand descendants).
`wrkc06_2.htm`, Configuring the Active Desktop, describes configurable
toolbars and shared Favorites customization. These local texts are not copied.
Microsoft's [Shell launching documentation](https://learn.microsoft.com/en-us/windows/win32/shell/launch)
and [canonical verbs](https://github.com/MicrosoftDocs/win32/blob/docs/desktop-src/shell/context.md)
distinguish open and explore. Modern documentation supports verb semantics,
not Windows 98 availability.

Use the existing Files worker and cancellation adapter for bounded tree
expansion. Open hides the folder pane; Explore shows it. Explicit launch
parameters override the saved pane choice. Toolbar, address, status and
Explorer Bar visibility share the per-user navigation record; old records
retain the approved default layout. F6 visits only visible content panes.
Favorites uses the shell's existing Favorites directory and native shortcut
format, with the existing profile Favorites directory for logged-on users.
Organize and Open Favorites Folder open that directory in Files. Computer's
system launchers have no filesystem identity and cannot become file jobs.

The original Windows 98 UI captures of [Find: All Files](https://guidebookgallery.org/pics/gui/system/features/search/win98-1-1.png)
and [Windows Explorer](https://guidebookgallery.org/pics/gui/system/managers/filemanager/win98.png)
show distinct menu bars. Find results use File, Edit, View, Options, Help;
folder/Computer/Recycle Bin views use File, Edit, View, Go, Favorites, Help.
Keep separate menu arrays sharing the existing action records, and switch
when a published listing enters or leaves search mode. Close an open menu
before switching so its index cannot refer to a different menu. Favorites
refresh and resize update only the Explorer menu. The old shared Tools menu
was incorrect for both bars; retain Find/Stop actions under Find's Options
and expose Find from Explorer's File menu and F3. The Resource Kit chapter 6
also places Folder Options under View, as the existing controller does.

Expansion publishes at most 256 visible nodes, enumerates at most 256 child
names per directory, and stops descending at the existing `FM_DEPTH` (32).
All directory I/O remains on the existing worker. Escape, collapse, another
navigation and hiding the folder pane supersede stale expansion results via
the worker revision. Expanded/collapsed/leaf caches are bounded to the visible
node limit. F6 and Shift+F6 skip hidden panes; hidden focus returns to contents.
The private `CIUKNAV2` record adds the visibility mask; `CIUKNAV1` remains
readable with all bars visible. A switch made during the initial read wins
over the stored mask when that read completes.

Computer launches Control Panel (`--panel=home`), Printers and Scheduled Tasks
through the existing desktop launch channel, including argument-free wire
messages for the latter two. The desktop accepts exactly those requests from
a Files client; it does not grant arbitrary system-program launches or
Scheduled Tasks `run:` requests. This also repairs the old Control Panel
button's missing dispatcher permission. No public SDK/ABI record changes.
Favorites Add uses the existing shortcut writer; the menu re-resolves links
on use and reports missing targets. Organize uses ordinary Files rename,
delete, folder and shortcut operations on the same Favorites directory.

The fx-os-filesnav follow-up rechecked the Resource Kit passages above and
Microsoft's [tree-view item state documentation](https://learn.microsoft.com/en-us/windows/win32/controls/tree-view-controls).
Collapse is an explicit request even when asynchronous expansion has not yet
published an expanded item. The toolkit forwards minus on a collapsed item
to its owner as a key event; Files cancels the pending revision and rebuilds
with that branch explicitly collapsed. Other tree owners retain their toggle
events only when the displayed state changes.

Favorites commands issued during a folder load wait for its publication,
using the existing deferred-command mechanism rather than replacing the
listing's worker revision. An open-favorite request retains the chosen link's
path, since publication can reorder the Favorites menu. A new navigation or a
failed listing discards deferred commands, as it already does for Paste.
This scheduling choice is CiukiOS implementation policy; the Resource Kit
defines the navigation surface, not asynchronous worker scheduling.
