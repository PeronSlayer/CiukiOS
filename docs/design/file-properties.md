# File, folder and drive properties (G6)

Directive: `docs/directives/g1-g6-os-gaps-batch-1.md`, section G6.

## Reference behaviour and implementation decisions

Research: Microsoft's [property sheets](https://learn.microsoft.com/en-us/windows/win32/controls/property-sheets)
use tabbed pages and OK, Cancel, Apply: Cancel discards pending edits, Apply
persists without closing, and a failed Apply leaves the sheet open.
The owner's Windows 98 Resource Kit, Appendix G (`wrkappg_1.htm`, keyboard
shortcuts), specifies Alt+Enter for Properties and Ctrl+Tab for page changes.
Chapter 10 (`wrkc10_7.htm`, Long File Names; `wrkc10_8.htm`, Technical Notes)
puts the existing 8.3 alias in General, never a freshly generated alias.
Chapter 10 (`wrkc10_5.htm`, Disk Management) puts disk utilities on Tools.
These local references are read-only in the lead checkout's `build/rskt`.

[File attributes](https://learn.microsoft.com/en-us/windows/win32/fileio/file-attribute-constants)
and [SetFileAttributes](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-setfileattributesa)
make Read-only, Hidden, System and Archive independent bits. Directory is
structural and cannot be changed. Directory Read-only does not deny child
writes. Browser visibility is separate from recursive operations; copies,
deletes and folder totals include hidden files. Hiding a known extension
changes only display text, never the pathname used by an operation.

[File Times](https://learn.microsoft.com/en-us/windows/win32/sysinfo/file-times)
specifies FAT creation resolution 10 ms, last write 2 s and access one day,
all stored as local calendar time (including custom rules with seconds in
the UTC offset). Preserve G1's local-to-UTC rule by date
and add its inverse for metadata writes. Missing stamps show a dash, not a
manufactured epoch. Read-only media expose metadata but refuse changes.

[GetDiskFreeSpaceEx](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-getdiskfreespaceexa)
requires 64-bit byte arithmetic. Reuse fx-17b's MEDIA_GET_SPACE; COUNTING
means unknown free space and must never become a misleading pie chart.
[SetVolumeLabel](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-setvolumelabela)
and Microsoft's [FAT 1.03 specification](https://www.microsoft.com/en-us/download/details.aspx?id=53426)
require at most 11 FAT label bytes, uppercase and validated punctuation.
Write the root volume entry, primary BPB label and FAT32 backup BPB through
the existing FAT publication/flush machinery. Empty input removes a label.

The implementation is additive: syscall 98 follows G1 TIME=97 and
Win32=96; MEDIA_GET_LABEL/SET_LABEL use 0x4d18/0x4d19, after the existing
CD_POSITION=0x4d17 (the inherited 0x4d07/08 proposals are replaced). The 808-byte dirent
keeps its size and all non-reserved field offsets, using one reserved byte for
attributes. A separate versioned 88-byte file-info record avoids changing
stat. ABI oracle coverage and regenerated API reference are mandatory.

## Scope boundaries

General sheets, attributes, metadata, byte totals, drive label and pie,
listing columns, status free space and folder visibility options are G6.
The Tools page must describe unavailable ScanDisk, Backup and Defragmenter
honestly: their engines are inventory G29 and do not exist in this tree.
Sharing requires the absent file-sharing service. PE32 program version resources are parsed as described below; NE/Win16
resources follow the separately deferred Win16 subsystem.

The program Version page reads PE32 RT_VERSION resources without loading or
executing the image. Microsoft's [PE format](https://learn.microsoft.com/en-us/windows/win32/debug/pe-format),
[VS_VERSIONINFO](https://learn.microsoft.com/en-us/windows/win32/menurc/vs-versioninfo)
and [VS_FIXEDFILEINFO](https://learn.microsoft.com/en-us/windows/win32/api/verrsrc/ns-verrsrc-vs_fixedfileinfo)
define the section/RVA mapping, 32-bit alignment and version components.
Bound every read by the file and section sizes, cap sections at 96 and resource
directories at 256 entries, cap the version blob at 65535 bytes and nesting at
four. Display fixed file/product versions plus available string properties;
malformed or absent resources do not produce invented version information.
This is a native read-only parser, independent of the Win32 DLL entry points.

## Delivered behaviour and limitations

File/folder General shows the FAT alias, available creation/access/write
stamps in G1 local time, logical bytes, allocated file bytes and recursive
contents. The existing transfer worker reads property metadata and PE resources, then
counts folders including hidden entries;
drive sheets query space directly, without traversing the drive. R/H/A/S edits
support mixed selections: an indeterminate box is a dash and changing one bit
preserves each item's other bits. Individual directory entries are durable;
a multi-selection can partially complete if a later item fails. Failed Apply
keeps pending edits and the error visible. A volume or file marked read-only
cannot be changed through its disabled controls; the kernel remains authoritative.

The View menu offers the optional Attributes column and Folder Options.
Visibility applies to the listing and tree, including attribute-only refreshes.
Known-extension hiding changes labels only. Options and the optional Attributes column are saved in the bounded, versioned
`/system/settings/files.view` through exclusive creation, sync and replacing
rename. Later Files windows read them on their browser worker during startup. Existing windows keep their
current view until changed; there is no live settings broadcast.
Read-only ISO/NTFS space queries remain unavailable rather than reporting a
fabricated FAT cluster count. Tools has no functioning utility actions until
the G29 engines exist; Sharing needs the file-sharing service. Desktop real
objects route context Properties and Alt+Enter to the same Files sheet using
`--properties=<path>`; virtual system objects and arbitrary shortcuts keep their
existing shell pages. No boot image or runtime hardware evidence is claimed.

## G2 integration

The merge rechecks Microsoft's [property-sheet contract](https://learn.microsoft.com/en-us/windows/win32/controls/property-sheets)
and [SHFILEOPSTRUCT](https://learn.microsoft.com/en-us/windows/win32/api/shellapi/ns-shellapi-shfileopstructa)
against the two existing controllers. Normal filesystem objects retain the G6
transactional sheet; Recycle Bin items retain G2's information dialog because
their original location and deletion date belong to the INFO2 record, whereas
the generic sheet describes the stored filesystem path. Bin policy Properties
remain separate. The normal Attributes column and the bin's Original Location
sort key both use model key 4, interpreted according to the current location;
only the bin accepts deletion-date key 5. Crossing the bin boundary resets
location-specific sort keys to Name. Browser visibility options never
filter the bin's records or recursive operations.

The lead-approved command allocation preserves G2 Recycle Bin commands
305–309 and assigns G6 Folder Options 310 and Attributes column 311.
Microsoft's [WM_COMMAND reference](https://learn.microsoft.com/en-us/windows/win32/menurc/wm-command)
identifies menu commands by their command identifier; the Files controller
likewise dispatches activation events by ID. Distinct IDs therefore preserve
both command routes. Bin dialogs remain 207–210; Insert Disk is 211.

## fx-28 drive presentation

Drive General now shows grouped exact bytes and binary MB together. A blue/purple
elliptical disc with a darker front wall replaces the flat circle; legend squares
use exactly the same two top colours. Counting omits the disc and swatches, keeps
capacity visible and reports calculating for used/free; unknown space remains
unavailable. Free clusters are clamped to total for both numbers and the disc.
See [fx-28's researched contract](screenshot-review-fx-28.md).

## fx-props: inspection routes

Research rechecked on 2026-11-15: Microsoft's [Shell Links](https://learn.microsoft.com/en-us/windows/win32/shell/links),
[IShellPropSheetExt](https://learn.microsoft.com/en-us/windows/win32/api/shobjidl_core/nn-shobjidl_core-ishellpropsheetext),
[property sheets](https://learn.microsoft.com/en-us/windows/win32/controls/property-sheets),
[VS_VERSIONINFO](https://learn.microsoft.com/en-us/windows/win32/menurc/vs-versioninfo) and
[PifMgr_OpenProperties](https://learn.microsoft.com/en-us/windows/win32/api/shlobj_core/nf-shlobj_core-pifmgr_openproperties).
The owner's read-only Windows 98 Resource Kit chapter 25, `wrkc25_3.htm`,
Changing PIF Files / Changing Memory Settings / Setting Paths, remains the
reference for Windows 98 DOS sessions; the modern PifMgr reference does not
establish Windows NT's VM implementation as the model for CiukiDOS.

General uses aligned rows, a file icon, full location, association, exact
logical and allocated byte counts and the existing FAT metadata. Permissions
is an information page only when stat supplies an owner; its UID and octal
mode are real account/filesystem data, not an owner inferred from the path.
The kernel remains the access authority. Missing owner information produces
no fictional permissions page.

Files now extends General with Shortcut for native `.lnk` / `.ciuki` and
supported MS-SHLLINK records. Target and Arguments remain distinct fields,
matching IShellLink; their opaque argument tail is preserved. Comment is the
existing record's IShellLink description (`label`), bounded to 63 UTF-8 bytes;
the shortcut disk format stays unchanged. Saves compare the
original record and publish a synced temporary through replacing rename.
Deleted or changed sources fail rather than being recreated or overwritten.
Change Icon is an owned child with staged path and signed resource index.
Find Target reuses Files' existing native path mapping and asynchronous
folder/selection completion. Desktop and Start filesystem entries use this
same sheet. The existing repair editor remains available after launch failure.

General, Shortcut (when the source is a link), Program, Font, Memory, Screen,
Misc and Ports now share one Files property sheet. The DOS pages reuse DOS
Box's `fields.h` table and profile codec; tab changes retain their draft,
Apply saves it, and Cancel discards unapplied values. Program's Advanced
button opens the existing complete DOS editor for the modelled DOS-mode
configuration and PIF export. Preparing either editor never creates a VM.
An explicitly selected PIF is imported using its executable's profile key.
PE version information includes the StringTable's language identifier.

A bundled game's C: is the private CiukiDOS volume backed by
`/system/dos/UNIFIED.IMG`, distinct from native C:. `PRIVATE_ENTRY` (DOSVM
operation 28) adds read-only stat and one-entry FAT-slot enumeration, using
the caller's captured DOS identity, unified base and namespace-0 journal,
with the same deny-write journal opening as `PRIVATE_FILE`. It neither
creates nor changes a journal and returns EBUSY while a DOS window owns the
writer. Paths are absolute C: paths with at most eight validated 8.3
components. Records are fixed-width, versioned and covered field-by-field
by the ABI oracle. Enumeration omits dot and volume-label records; an empty
name denotes EOF. Unsupported versions fail rather than becoming another
operation. No new panic path or memory-limit policy is introduced.

Files uses a dedicated read-only provider for `/dos-c` and presents it as
`CiukiDOS C:`. Its native provider is never used to interpret a private DOS
C: target. Typed DOS Box command links use Files' existing Windows argument parser,
including quoted commands and launcher options, beyond the bundled catalogue.
Pending target/argument edits are inspected without publishing them.
The Program command and working folder determine DOS Find
Target; guest D: maps to the native system root, as the existing DOS guest
mount model specifies. Native targets keep their normal drive mapping.
The selected folder and filename use Files' asynchronous completion path.
Metadata keeps FAT local creation/write/access fields; conversion follows
[Microsoft File Times](https://learn.microsoft.com/en-us/windows/win32/sysinfo/file-times).
The provider refuses mutation and does not expose another user's journal.
It is an inspection view; opening/copying DOS file contents is outside the
Properties/Find Target operation.

Synthetic native menu entries and game icons acquire an ordinary `.lnk` at
first inspection under `<profile>/Settings/Shell Links` (profile-less system:
`/system/Settings/Shell Links`). The identity uses the original program and
argument tuple, never a translated label or the editable target. Reopening
Properties preserves that source; a changed target, arguments, directory,
run mode or icon remains in the existing link codec. The shortcut worker
scans these records as a distinct internal origin: they participate in
hotkeys and icon extraction without adding duplicate desktop/Programs
entries. Their existing menu/icon consumes the record, and activation
re-reads it through the usual shortcut launch path. This is CiukiOS's
persistence location for the shell objects described by Microsoft's
[Shell Links](https://learn.microsoft.com/en-us/windows/win32/shell/links),
not a new PIF or link format. Existing native and installed Start-menu link
paths retain their physical source identity.


## fx-deskprops: desktop sheets and resident Find Target

Research before implementation: the local Windows 98 Resource Kit
`wrkappg_1.htm` (ALT+ENTER) and `wrkc27_3.htm` (MS-DOS-based Programs)
direct Properties to the selected object's sheet. Microsoft's
[Property Sheets](https://learn.microsoft.com/en-us/windows/win32/controls/property-sheets)
defines that sheet as a dialog, not a folder-open operation.
[IShellLink::GetPath](https://learn.microsoft.com/en-us/windows/win32/api/shobjidl_core/nf-shobjidl_core-ishelllinka-getpath)
retrieves the target separately from arguments; a raw target need not exist.
[IShellLink::Resolve](https://learn.microsoft.com/en-us/windows/win32/api/shobjidl_core/nf-shobjidl_core-ishelllinka-resolve)
distinguishes finding the target from simply reading its stored path.
[SHOpenFolderAndSelectItems](https://learn.microsoft.com/en-us/windows/win32/api/shlobj_core/nf-shlobj_core-shopenfolderandselectitems)
documents opening the parent and selecting the object; that API is XP-era,
so it is a description of the outcome, not a Windows 98 API dependency.
Wine 10.0's upstream [shelllink.c](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/shell32/shelllink.c)
provides the independent IShellLink/target-resolution reference.
ReactOS's upstream [CShellLink::OnCommand, IDC_SHORTCUT_FIND](https://github.com/reactos/reactos/blob/master/dll/win32/shell32/CShellLink.cpp)
calls folder-and-selection opening directly; its DoOpenFileLocation route
uses Explorer's `/select` argument. These are implementation references,
not evidence for the exact Windows 98 error text. No upstream code is imported.

Repository comparison: desktop resident admission already excludes
`--properties=`, `--find-target=`, Find and Recycle Bin policy requests.
Files nevertheless creates a normal folder window for standalone sheets.
Its Find Target callback sends `files --select=<absolute target>` but the
desktop's Files-client allowlist omits that request. DOS property page
switches also reuse controls, so Find Target must read the stored draft
unless the Shortcut page is actually active.

Use the existing detached-owner mechanism for standalone Properties:
only the owned sheet is visible and listed, and its process exits after
the sheet and any child error close. Keep folder requests on the resident
route and special requests on their existing independent route. Admit only
Files' absolute `--select=/...` request. Check target existence on the
existing Files worker before requesting the new window; errors retain the
sheet and its draft. No shortcut repair, deletion or program execution is
implied by Find Target.

## fx-u13deskprops: asynchronous ownership and fallback

The primary sources above were rechecked against the integrated implementation:
Microsoft's Resolve documentation explicitly gives the shell an owner for any
resolution prompt, Property Sheets describes editable dialog pages, and ReactOS
`CShellLink::OnCommand(IDC_SHORTCUT_FIND)` opens the folder with selection.
The local Windows 98 Resource Kit `wrkappg_1.htm` (ALT+ENTER),
`wrkc27_3.htm` (Program properties) and `wrkc25_1.htm` (Start In) retain
the same sheet/target distinction. Exact Windows 98 missing-target wording
remains unmeasured; the modern SHOpenFolderAndSelectItems API is outcome
documentation, not a claimed Windows 98 dependency.

The queued launch is not acceptance. Keep the sheet serial and launch serial
until TASK_RESULT, retain drafts on failure, and close a temporary context
sheet only after acceptance. A sheet below Change Icon is still alive: defer
worker and launch completion until it becomes current. A cancelled/replaced
sheet cannot consume a completion or open a late target.

Use a Files-only FOLDER_SELECT request with FOLDER_OPEN's ordered canonical-path
chunks and TASK_RESULT ownership. The desktop constructs the selection argument
after assembly and passes it through the ordinary authorized resident launcher;
it never permits arbitrary programs or arguments through this request. Keep the
existing short --select allowlist and every other lane's authorization intact.

Standalone Properties opts into dialog-only rendering. If a separate owned
window cannot be created or the desktop refuses it, show the transport owner
with only its embedded sheet and child dialogs, no Files browser controls.
Retry visibility publication under queue pressure. Ordinary Files and detached
progress windows retain their existing fallback behavior.
