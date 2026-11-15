# DOS consumers of layout 1

Research before implementation (2026-11-15):

- [Microsoft FAT specification, sections 6–7](https://academy.cba.mit.edu/classes/networking_communications/SD/FAT.pdf):
  directories have one owning short entry; compatibility directories must not
  be additional FAT owners of the same cluster chain.
- [Microsoft path naming](https://learn.microsoft.com/en-us/windows/win32/fileio/naming-a-file):
  DOS names are 8.3 components; use recorded short names rather than predicting
  aliases. Match complete components and preserve the logical parent.
- [GetShortPathNameA](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-getshortpathnamea):
  determining a short component can require access to its parent. The native
  projection uses the existing, permission-checked file-info API for each
  physical component and propagates access errors.
- [Microsoft MS-DOS Encyclopedia, system calls](https://www.pcjs.org/documents/books/mspl13/msdos/encyclopedia/section5/),
  original Microsoft publication mirrored by PCjs: pathname calls, directory
  searches, FCB calls and EXEC use DOS's directory and environment machinery.
- [FreeDOS FAT walker](https://github.com/FDOS/kernel/blob/master/kernel/fatdir.c)
  and the repository's pinned K2043 source: `dir_open` receives an already
  qualified logical path; `DosChangeDir` stores that logical path in the CDS.
  Put physical expansion below that boundary, including the FCB callers.
- [GetTempPathA](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-gettemppatha):
  a returned temporary path does not establish that its directory exists.
  Provision the guest directory before publishing TEMP/TMP and starting children.
- Windows 98 Resource Kit, read in place in the supplied read-only extraction:
  `wrkc07_3.htm` (profile contents), `wrkc10_7.htm` (actual short aliases and
  case-insensitive path lookup), `wrkc25_5.htm` (DOS VMs versus exclusive
  MS-DOS mode). No private text is copied here. Windows NT NTVDM is unrelated.

The VMM already resolves native views in the shared VFS, but real mode has
only K2043's local FAT walker. The real-mode launcher therefore projects the
shared built-in views and sealed `NATIVE.LAY` rows to private `CIUKIVIEW`
CONFIG records. Targets use actual component SFNs from the existing file-info
API. Long logical components require explicit retained short-name rows; they
are not truncated or assigned guessed aliases. Session-relative targets use
the launching profile, whose access is checked by the normal file API.
This is a location projection, not a new security authority. Real mode has
the existing offline-FAT security boundary.

K2043 expands the longest complete-component view once at `dir_open`, after
logical qualification. Search patterns retain their final component. Root
searches add WINDOWS and PROGRA~1 once and hide the bootstrap anchor. View
entries retain the target's real directory metadata, including its cluster
for FCB search results. Logical/physical anchors and their ancestors cannot
be removed or renamed. CONFIG records are inert in VMs and
on an unconfigured layout-0 boot; no global redirector is installed.

Layout-1 interactive DOS VMs without a committed profile are refused. This
preserves old profile-less saves in the sealed anchor without assigning them
to another identity. Kernel-internal diagnostics use System/Temp/DOS and
never write their overlays in System/DOS. Layout 0 retains its old roots.
VM TEMP/TMP name C:\TEMP on the private guest volume, independent of the
host's C: and of the host profile's spelling.

The existing real-mode interface remains 8.3; the VMM retains its existing
LFN interface. Producers must retain historical SFN rows in NATIVE.LAY,
including old long profile names. A missing target is omitted; failure to
resolve either root compatibility view or the private Temp refuses startup.
No alias is guessed. The projection permits 320 records, 128-byte DOS paths
including NUL, and 16 KiB of paragraph-rounded DOS allocations including
sub-MCBs. K2043's existing cwd limit is unchanged. The app checks these bounds
before publication and the fork checks actual free DOS arena space before
allocation. These bounds and the 7-byte packed header need the pinned target
compiler gate; host pointer sizes are not target memory measurements.

Verification commands, measured bounds and remaining integration evidence
are recorded in `build/codex/fx-layout-dos-report.md`.
