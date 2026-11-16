# Classic installer directory browsing

Research checked on 2026-11-16 (`date -Is` before this record).

## Sources and implementation decisions

- Microsoft [DlgDirList](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-dlgdirlista),
  [DlgDirListComboBox](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-dlgdirlistcomboboxa),
  [LB_DIR](https://learn.microsoft.com/en-us/windows/win32/controls/lb-dir),
  [CB_DIR](https://learn.microsoft.com/en-us/windows/win32/controls/cb-dir), and
  [DlgDirSelectEx](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-dlgdirselectexa):
  retain the `[directory]` / `[-x-]` API strings. Icons, indentation and
  volume labels belong to the caller's owner-draw handler, not those strings.
  Filter hidden/system directories as well as files, including the separate
  all-directories pass. Selection without a selected item leaves the output
  untouched; bounded A/W output must always terminate.
- Microsoft [DRAWITEMSTRUCT](https://learn.microsoft.com/en-us/windows/win32/api/winuser/ns-winuser-drawitemstruct)
  requires automatic clipping for owner-drawn list/combo controls. Compare
  Wine's [listbox implementation](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/user32/listbox.c)
  and [combo implementation](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/user32/combo.c):
  constrain the callback DC and restore it afterwards; report focus,
  selection, disabled state and ODS_COMBOBOXEDIT separately. Even an empty
  owner-drawn combo selection field receives itemID -1.
- Microsoft [Changing the Current Directory](https://learn.microsoft.com/en-us/windows/win32/fileio/changing-the-current-directory),
  [GetDriveType](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-getdrivetypea),
  [GetLogicalDrives](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-getlogicaldrives),
  and [GetVolumeInformation](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-getvolumeinformationa):
  retain the existing kernel per-drive current directories and mounted-drive
  service. Use complete roots for type/label queries. Enumerating the CD
  device must not require readable media or hide the fixed disks.
- Wine 10.0 [filedlg31.c](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/comdlg32/filedlg31.c),
  pinned in `build/downloads/wine-10.0.tar.xz`, currently draws `[-x-]`
  literally and ignores a path in lpstrFile when lpstrInitialDir is null.
  Keep the existing 0023 path-tree implementation; add readable drive labels
  in the draw handler. Initialize the folder view from the requested path,
  keeping an uncreated destination in the edit field. Browsing a missing
  destination uses its existing ancestors; it must not create directories.
- Microsoft [OPENFILENAME](https://learn.microsoft.com/en-us/windows/win32/api/commdlg/ns-commdlg-openfilenamea)
  and [GetOpenFileName](https://learn.microsoft.com/en-us/windows/win32/api/commdlg/nf-commdlg-getopenfilenamea):
  keep explicit initial-directory precedence for the Windows 98 model.
  OFN_NOVALIDATE delegates validation to the application hook; a typed
  destination with missing parents must reach that hook unchanged. Do not
  turn DlgDirList or SetCurrentDirectory into directory-creation APIs.
  Drive changes must send the directory-selection hook notification after
  navigation; routing a successful chdir through file validation previously
  returned before that callback, preventing the installer from syncing its
  edit field. Ancestor fallback stops at drive and UNC share roots.
- Microsoft [SHBrowseForFolder](https://learn.microsoft.com/en-us/windows/win32/api/shlobj_core/nf-shlobj_core-shbrowseforfoldera):
  the shell browser is a separate PIDL/COM/tree-view path, not an alias for
  the classic directory list API. Audit and exercise its existing fixture
  coverage separately; no claim that a generic dialog reproduces every
  InstallShield, Wise, Inno, NSIS or MSI version.

The current Microsoft OPENFILENAME page describes newer systems; the initial
folder ancestor fallback follows the owner's specified installer behavior,
not a claim about undocumented NT internals. The Resource Kit's local
`wrkc26_4.htm:112-114` describes VFAT path/name caches, not USER dialog policy;
no memory limits, cache policy or storage ownership change is needed here.
No upstream C source is newly imported: the Wine change is a patch to the
already pinned LGPL-2.1-or-later file.

## Host evidence and qualification limits

The authored English/Italian Win32 picker runs over production USER/GDI,
with reviewed frames under `build/codex/fx-dlgdir-frames/`. Its checks cover
C:/D:/CD enumeration, icons and labels, fixed-height measurement, keyboard
drive changes, double-click navigation, edit synchronization, A/W selection
and truncation, no-selection preservation, hidden/system filtering, empty
and disabled owner-draw states, item DC clipping, the scrollbar and combo
arrow. A separate native unit compiles the pinned, patched Wine file dialog
and checks its initial path, missing ancestors, raw FILEOK path, drive labels
and drive-change hook. Production VFS tests cover bare C:/D: current-directory
switches and lexical full-path queries independently of the GUI file adapter.

The dialog suite passes 35 of 38 tests. Three existing frame-golden tests
fail: `test_mpr_network_dialogs`, `test_pinned_frames`, and
`test_pinned_dialog_frames_through_the_bridge`. A controlled relink with the
original HEAD versions of both modified USER files yields exactly the same
pixels for all 22 ordinary frames, 22 bridge frames and 6 MPR frames. No
golden images or hashes were changed to mask that baseline discrepancy.

The extended i686 installer fixture includes SHBrowseForFolder A/W selection,
PIDL-to-path results and cancellation. Its compile and complete import
resolution succeed using the host loader test's production core DLLs. H1
execution and GetOpenFileName fixture execution remain unqualified because
the available reused PEs do not match the qualified record; the conformance
binary and original Half-Life CD are also absent. No qualification guard was
bypassed. LeakSanitizer is blocked by sandbox thread inspection;
its detection remains enabled for the Wine and IS5 unit checks. The existing
production-dialog harness retains its own sanitizer settings unchanged.

Patch 0039 changes the canonical Wine recipe. The lead must rebuild twice,
review imports/results and refresh `config/wine-upper.json` before an image
can pass the recipe/hash gate; the existing record deliberately still names
the previously qualified PEs. Detailed commands, outcomes and remaining
integration work are in `build/codex/fx-dlgdir-report.md`.
